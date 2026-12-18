// How busy the GPU really is, measured by the GPU itself (debug mode only; the game's own overlay or Task Manager number is whole-GPU and counts other programs too).
// Native Vulkan: two timestamps per frame on the game's queue. Native OpenGL: a GL_TIME_ELAPSED query around each frame. Printed every 300 frames as a [gpu] line.
// What is counted: the game's own drawing. The final shrink into the window (and the anti-aliasing filter on OpenGL) is not.
#include "gru/vk.h"
#include "gru/gles.h"
#include "gru/prof.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#endif

namespace gru {
namespace {
struct Stats { int n = 0; double sum_ms = 0, worst_ms = 0; std::chrono::steady_clock::time_point t0{}; };
void note(Stats& s, const char* api, double ms) {
    const auto now = std::chrono::steady_clock::now(); if (s.n == 0) s.t0 = now;
    s.n++; s.sum_ms += ms; if (ms > s.worst_ms) s.worst_ms = ms;
    if (s.n >= 300) {
        const double wall = std::chrono::duration<double, std::milli>(now - s.t0).count();
        std::fprintf(stderr, "[gpu] %s: %d frames, the game's drawing kept the GPU busy %.2f ms per frame on average (%.1f%% of the time), worst frame %.2f ms\n", api, s.n, s.sum_ms / s.n, wall > 0 ? 100.0 * s.sum_ms / wall : 0.0, s.worst_ms);
        s = Stats{};
    }
}

// ---- Vulkan
constexpr int kSlots = 4;
struct VkTimer {
    bool tried = false, ok = false, open = false; VkQueue queue = VK_NULL_HANDLE; uint32_t family = 0; double period_ms = 0;
    VkQueryPool pool = VK_NULL_HANDLE; VkCommandBuffer start[kSlots]{}, end[kSlots]{}; bool pending[kSlots]{}; int slot = 0; Stats stats;
    VkProc<PFN_vkQueueSubmit> submit; VkProc<PFN_vkGetQueryPoolResults> results;
};
VkTimer g_vk;

void submit_one(VkCommandBuffer cb) { VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb; g_vk.submit.f(g_vk.queue, 1, &si, VK_NULL_HANDLE); }

void vk_setup() {
    VkTimer& T = g_vk; T.tried = true; VkDevice dev = vk_device(); VkPhysicalDevice phys = vk_physical_device(); if (!dev || !phys || !T.queue) return;
    VkProc<PFN_vkGetPhysicalDeviceProperties> gp; VkProc<PFN_vkGetPhysicalDeviceQueueFamilyProperties> gq; VkProc<PFN_vkCreateQueryPool> cq; VkProc<PFN_vkCreateCommandPool> cp; VkProc<PFN_vkAllocateCommandBuffers> ac;
    VkProc<PFN_vkBeginCommandBuffer> bg; VkProc<PFN_vkEndCommandBuffer> en; VkProc<PFN_vkCmdResetQueryPool> rq; VkProc<PFN_vkCmdWriteTimestamp> wt;
    if (!(gp.get("vkGetPhysicalDeviceProperties") && gq.get("vkGetPhysicalDeviceQueueFamilyProperties") && cq.get("vkCreateQueryPool") && cp.get("vkCreateCommandPool") && ac.get("vkAllocateCommandBuffers") &&
          bg.get("vkBeginCommandBuffer") && en.get("vkEndCommandBuffer") && rq.get("vkCmdResetQueryPool") && wt.get("vkCmdWriteTimestamp") && T.submit.get("vkQueueSubmit") && T.results.get("vkGetQueryPoolResults"))) return;
    VkPhysicalDeviceProperties pr{}; gp.f(phys, &pr); uint32_t n = 0; gq.f(phys, &n, nullptr); std::vector<VkQueueFamilyProperties> fam(n); gq.f(phys, &n, fam.data());
    if (T.family >= n || fam[T.family].timestampValidBits == 0 || pr.limits.timestampPeriod <= 0) { std::fprintf(stderr, "[gpu] this queue cannot take timestamps; GPU time is not measured\n"); return; }
    T.period_ms = double(pr.limits.timestampPeriod) / 1e6;
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; qi.queryType = VK_QUERY_TYPE_TIMESTAMP; qi.queryCount = kSlots * 2; if (cq.f(dev, &qi, nullptr, &T.pool) != VK_SUCCESS) return;
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.queueFamilyIndex = T.family; VkCommandPool pool = VK_NULL_HANDLE; if (cp.f(dev, &pi, nullptr, &pool) != VK_SUCCESS) return;
    VkCommandBuffer all[kSlots * 2]; VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ai.commandPool = pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = kSlots * 2;
    if (ac.f(dev, &ai, all) != VK_SUCCESS) return;
    for (int i = 0; i < kSlots; i++) {
        T.start[i] = all[i * 2]; T.end[i] = all[i * 2 + 1]; VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bg.f(T.start[i], &bi); rq.f(T.start[i], T.pool, uint32_t(i * 2), 2); wt.f(T.start[i], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, T.pool, uint32_t(i * 2)); en.f(T.start[i]);
        bg.f(T.end[i], &bi); wt.f(T.end[i], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, T.pool, uint32_t(i * 2 + 1)); en.f(T.end[i]);
    }
    T.ok = true; std::fprintf(stderr, "[gpu] measuring GPU time per frame (native Vulkan)\n");
}

void vk_poll() {
    VkTimer& T = g_vk;
    for (int i = 0; i < kSlots; i++) if (T.pending[i]) {
        uint64_t r[4] = {0, 0, 0, 0};   // value, availability, value, availability
        T.results.f(vk_device(), T.pool, uint32_t(i * 2), 2, sizeof r, r, 16, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        if (r[1] && r[3]) { T.pending[i] = false; note(T.stats, "native Vulkan", double(r[2] - r[0]) * T.period_ms); }
    }
}

// ---- OpenGL
struct GlTimer { bool ok = false, tried = false, active = false; unsigned q[kSlots]{}; bool pending[kSlots]{}; int slot = 0; Stats stats; };
GlTimer g_gl;
}  // namespace

void install_gpu_time_vk(Machine& M) {
    if (!g_prof.on) return;
    auto get_queue = M.shim("vkGetDeviceQueue");
    if (get_queue) M.add_shim("vkGetDeviceQueue", [get_queue](Machine& m, const uint64_t* a) -> uint64_t { uint64_t r = get_queue(m, a);
        if (!g_vk.queue) { g_vk.queue = reinterpret_cast<VkQueue>(m.mem().read<uint64_t>(a[3])); g_vk.family = uint32_t(a[1]); } return r; });
    auto submit = M.shim("vkQueueSubmit");
    if (submit) M.add_shim("vkQueueSubmit", [submit](Machine& m, const uint64_t* a) -> uint64_t {
        VkTimer& T = g_vk;
        if (!T.tried && T.queue) vk_setup();
        if (T.ok && !T.open && reinterpret_cast<VkQueue>(a[0]) == T.queue && !T.pending[T.slot]) { submit_one(T.start[T.slot]); T.open = true; }
        return submit(m, a); });
    auto present = M.shim("vkQueuePresentKHR");
    if (present) M.add_shim("vkQueuePresentKHR", [present](Machine& m, const uint64_t* a) -> uint64_t {
        uint64_t r = present(m, a); VkTimer& T = g_vk;
        if (T.ok) { if (T.open) { submit_one(T.end[T.slot]); T.pending[T.slot] = true; T.open = false; T.slot = (T.slot + 1) % kSlots; } vk_poll(); }
        return r; });
}

// Called at the start of every eglSwapBuffers of the native OpenGL path (the frame the game just drew is closed, the next one opened).
void gpu_time_gl_frame(GlHost& host) {
    if (!g_prof.on) return; GlTimer& T = g_gl;
    using Gen = void (*)(int, unsigned*); using Be = void (*)(unsigned, unsigned); using En = void (*)(unsigned); using Gi = void (*)(unsigned, unsigned, int*); using G64 = void (*)(unsigned, unsigned, uint64_t*);
    static auto gen = reinterpret_cast<Gen>(host.proc("glGenQueries")); static auto be = reinterpret_cast<Be>(host.proc("glBeginQuery")); static auto en = reinterpret_cast<En>(host.proc("glEndQuery"));
    static auto gi = reinterpret_cast<Gi>(host.proc("glGetQueryObjectiv")); static auto g64 = reinterpret_cast<G64>(host.proc("glGetQueryObjectui64v"));
    if (!T.tried) { T.tried = true; T.ok = gen && be && en && gi && g64; if (T.ok) { gen(kSlots, T.q); std::fprintf(stderr, "[gpu] measuring GPU time per frame (native OpenGL)\n"); } }
    if (!T.ok) return;
    if (T.active) { en(0x88BF /*GL_TIME_ELAPSED*/); T.pending[T.slot] = true; T.slot = (T.slot + 1) % kSlots; T.active = false; }
    for (int i = 0; i < kSlots; i++) if (T.pending[i]) { int avail = 0; gi(T.q[i], 0x8867 /*GL_QUERY_RESULT_AVAILABLE*/, &avail);
        if (avail) { uint64_t ns = 0; g64(T.q[i], 0x8866 /*GL_QUERY_RESULT*/, &ns); T.pending[i] = false; note(T.stats, "native OpenGL", double(ns) / 1e6); } }
    if (!T.pending[T.slot]) { be(0x88BF, T.q[T.slot]); T.active = true; }
}

// ---- what Windows itself reports (the same counters Task Manager reads), debug mode only
// Every few seconds: the GPU use Windows attributes to this process on each of the GPU's engines, and the busiest engine of the whole GPU. If Windows says
// almost nothing for this process while the timestamps above show work, the low number in Task Manager comes from Windows's own accounting.
void gpu_time_start_os_counters() {
#ifdef _WIN32
    if (!g_prof.on) return;
    std::thread([] {
        PDH_HQUERY q = nullptr; PDH_HCOUNTER c = nullptr;
        if (PdhOpenQueryW(nullptr, 0, &q) != ERROR_SUCCESS) return;
        if (PdhAddEnglishCounterW(q, L"\\GPU Engine(*)\\Utilization Percentage", 0, &c) != ERROR_SUCCESS) { std::fprintf(stderr, "[gpu-os] this Windows has no GPU engine counters\n"); PdhCloseQuery(q); return; }
        std::fprintf(stderr, "[gpu-os] reading the GPU engine counters Windows keeps (the ones Task Manager shows)\n");
        const unsigned long pid = GetCurrentProcessId(); PdhCollectQueryData(q);
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(5)); PdhCollectQueryData(q);
            DWORD bytes = 0, count = 0; PDH_STATUS st = PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &bytes, &count, nullptr); if (st != PDH_MORE_DATA || !bytes) continue;
            std::vector<unsigned char> buf(bytes); auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
            if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &bytes, &count, items) != ERROR_SUCCESS) continue;
            std::map<std::string, double> mine, whole;   // engine (without the process id) -> percent: this process, and every process added up
            for (DWORD i = 0; i < count; i++) {
                std::wstring w = items[i].szName ? items[i].szName : L""; std::string n(w.begin(), w.end()); const size_t p = n.find("pid_"); if (p == std::string::npos) continue;
                const unsigned long ipid = std::strtoul(n.c_str() + p + 4, nullptr, 10); const size_t us = n.find('_', p + 4); const std::string engine = us == std::string::npos ? n : n.substr(us + 1);
                const double v = items[i].FmtValue.doubleValue; whole[engine] += v; if (ipid == pid) mine[engine] += v;
            }
            double my_top = 0, all_top = 0; std::string my_name, all_name, detail;
            for (auto& kv : mine) { if (kv.second > my_top) { my_top = kv.second; my_name = kv.first; } if (kv.second >= 0.05) { char t[160]; std::snprintf(t, sizeof t, " [%s %.1f%%]", kv.first.c_str(), kv.second); detail += t; } }
            for (auto& kv : whole) if (kv.second > all_top) { all_top = kv.second; all_name = kv.first; }
            std::fprintf(stderr, "[gpu-os] Windows counts %.1f%% GPU for this process (its busiest engine: %s)%s; the busiest engine of the whole GPU is at %.1f%% (%s)\n",
                         my_top, my_name.empty() ? "none" : my_name.c_str(), detail.empty() ? "" : (" engines in use:" + detail).c_str(), all_top, all_name.empty() ? "none" : all_name.c_str());
        }
    }).detach();
#endif
}
}  // namespace gru
