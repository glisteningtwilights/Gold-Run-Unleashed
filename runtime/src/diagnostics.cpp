// The debug menu's Diagnostics tab: how fast frames are coming, what draws them, and what the game is using.
#include "gru/overlay.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
#include "imgui.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace gru::overlay::detail {
namespace {
using Clock = std::chrono::steady_clock;
double seconds(Clock::duration d) { return std::chrono::duration<double>(d).count(); }

// Frame times in milliseconds, newest last. Only gathered while the menu is open.
constexpr int kGraph = 240;
std::array<float, 3000> g_frames{};   // enough for the 1% low to mean something: most of a minute at 60 FPS
int g_window_w = 0, g_window_h = 0;
int g_count = 0; Clock::time_point g_last;
std::string g_gpu = "Unknown", g_api = "Unknown";

// What the game is using, read once a second while the tab is shown. Below 0: not available here.
struct Usage { double cpu = -1, gpu = -1, memory_mb = -1, video_mb = -1, used_gb = -1, total_gb = -1; };

#ifdef _WIN32
std::vector<double> counter_values(PDH_HCOUNTER counter, std::vector<std::wstring>* names = nullptr) {
    DWORD bytes = 0, count = 0;
    if (!counter || PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != PDH_STATUS(PDH_MORE_DATA)) return {};
    std::vector<unsigned char> buffer(bytes); auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, items) != ERROR_SUCCESS) return {};
    std::vector<double> out;
    for (DWORD i = 0; i < count; i++) { out.push_back(items[i].FmtValue.doubleValue); if (names) names->push_back(items[i].szName); }
    return out;
}

double process_seconds() {
    FILETIME created, exited, kernel, user; if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return 0;
    auto value = [](const FILETIME& t) { return double(uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 1e7; };
    return value(kernel) + value(user);
}

void read_platform(Usage& u) {
    PROCESS_MEMORY_COUNTERS memory{}; if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof memory)) u.memory_mb = double(memory.WorkingSetSize) / 1048576;
    MEMORYSTATUSEX all{}; all.dwLength = sizeof all; if (GlobalMemoryStatusEx(&all)) { u.total_gb = double(all.ullTotalPhys) / 1073741824; u.used_gb = u.total_gb - double(all.ullAvailPhys) / 1073741824; }
    // Windows' own GPU counters for this process, the ones Task Manager reads. Setting them up and reading them takes a while,
    // so a thread of its own does that, about once a second while the tab is being shown.
    static std::atomic<bool> wanted{false}; static std::atomic<double> gpu{-1}, video_mb{-1};
    wanted = true;
    static const bool started = [] {
        std::thread([] {
            PDH_HQUERY query = nullptr; PDH_HCOUNTER engines = nullptr, video = nullptr;
            if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS) return;
            // every process's counters; ours are picked out by name below (a wildcard for part of a name is not relied on)
            if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &engines) != ERROR_SUCCESS) return;
            if (PdhAddEnglishCounterW(query, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &video) != ERROR_SUCCESS) video = nullptr;
            PdhCollectQueryData(query);
            const std::wstring mine = L"pid_" + std::to_wstring(GetCurrentProcessId()) + L"_";
            auto ours = [&](PDH_HCOUNTER counter) {
                std::vector<std::wstring> names; const std::vector<double> all = counter_values(counter, &names); std::vector<double> out;
                for (size_t i = 0; i < all.size(); i++) if (names[i].compare(0, mine.size(), mine) == 0) out.push_back(all[i]);
                return out;
            };
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                if (!wanted.exchange(false) || PdhCollectQueryData(query) != ERROR_SUCCESS) continue;
                // one instance for each engine of the GPU; like Task Manager, the busiest one counts
                double load = -1; for (double l : ours(engines)) load = std::max(load, std::min(l, 100.0));
                gpu = load;
                const std::vector<double> bytes = ours(video);
                double total = bytes.empty() ? -1 : 0; for (double b : bytes) total += b / 1048576;
                video_mb = total;
            }
        }).detach();
        return true;
    }();
    (void)started;
    u.gpu = gpu; u.video_mb = video_mb;
}
unsigned cores() { return std::max(1u, std::thread::hardware_concurrency()); }
#else
double process_seconds() {
    rusage r{}; getrusage(RUSAGE_SELF, &r);
    return double(r.ru_utime.tv_sec + r.ru_stime.tv_sec) + double(r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e6;
}
void read_platform(Usage& u) {
    long size = 0, resident = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) { if (std::fscanf(f, "%ld %ld", &size, &resident) == 2) u.memory_mb = double(resident) * double(sysconf(_SC_PAGESIZE)) / 1048576; std::fclose(f); }
}
unsigned cores() { return std::max(1u, std::thread::hardware_concurrency()); }
#endif

const Usage& usage() {
    static Usage now; static Clock::time_point read; static double spent = 0;
    const Clock::time_point t = Clock::now();
    if (read != Clock::time_point{} && seconds(t - read) < 1.0) return now;
    Usage next; read_platform(next);
    const double total = process_seconds();
    if (read != Clock::time_point{} && seconds(t - read) < 5.0) next.cpu = std::min(100.0, 100.0 * (total - spent) / seconds(t - read) / cores());
    spent = total; read = t; now = next;
    return now;
}

void row(const char* name, const char* format, double value) {
    ImGui::TextUnformatted(name); ImGui::SameLine(11 * ImGui::GetFontSize());
    if (value < 0) ImGui::TextDisabled("-"); else ImGui::Text(format, value);
}
void row(const char* name, const std::string& value) { ImGui::TextUnformatted(name); ImGui::SameLine(11 * ImGui::GetFontSize()); ImGui::TextUnformatted(value.c_str()); }
}  // namespace

void diagnostics_window(int width, int height) { g_window_w = width; g_window_h = height; }
void diagnostics_renderer(const std::string& gpu, const std::string& api) { g_gpu = gpu; g_api = api; }

void diagnostics_frame() {
    const Clock::time_point t = Clock::now(); const double since = seconds(t - g_last); g_last = t;
    if (since > 1.0) { g_count = 0; return; }   // the menu was closed: start over
    std::rotate(g_frames.begin(), g_frames.begin() + 1, g_frames.end()); g_frames.back() = float(since * 1000);
    g_count = std::min(g_count + 1, int(g_frames.size()));
}

void diagnostics_tab() {
    const float em = ImGui::GetFontSize();
    // the average is over the last second, so it can be read; the slowest frame is the worst of all those in the graph
    double sum = 0, worst = -1; int n = 0;
    for (int i = 0; i < g_count; i++) {
        const float ms = g_frames[g_frames.size() - 1 - size_t(i)];
        if (i < kGraph) worst = std::max(worst, double(ms));
        if (sum < 1000) { sum += ms; n++; }
    }
    // 1% low: the frame rate of the slowest hundredth of the frames kept
    double low = -1;
    if (g_count >= 100) {
        std::vector<float> times(g_frames.end() - g_count, g_frames.end());
        const int slowest = g_count / 100;
        std::nth_element(times.begin(), times.begin() + slowest, times.end(), [](float a, float b) { return a > b; });
        double total = 0; for (int i = 0; i < slowest; i++) total += times[size_t(i)];
        low = 1000.0 * slowest / total;
    }
    ImGui::SeparatorText("Performance");
    row("FPS", "%.0f", sum > 0 ? 1000.0 * n / sum : -1);
    row("1% low", "%.0f", low);
    row("Frame time", "%.1f ms", n ? sum / n : -1);
    row("Slowest frame", "%.1f ms", worst);
    ImGui::PlotLines("##frames", g_frames.data() + g_frames.size() - kGraph, kGraph, 0, nullptr, 0.0f, 50.0f, {26 * em, 4 * em});
    const Usage& u = usage();
    ImGui::SeparatorText("Graphics");
    row("GPU", g_gpu);
    row("Renderer", g_api);
    // the window is what you see; with render quality above 1x the game draws a larger picture and shrinks it into it
    const int drawn_w = int(ImGui::GetIO().DisplaySize.x), drawn_h = int(ImGui::GetIO().DisplaySize.y);
    const int window_w = g_window_w ? g_window_w : drawn_w, window_h = g_window_h ? g_window_h : drawn_h;
    char size[64]; std::snprintf(size, sizeof size, "%d x %d", window_w, window_h); row("Resolution", size);
    if (drawn_w != window_w || drawn_h != window_h) { std::snprintf(size, sizeof size, "%d x %d", drawn_w, drawn_h); row("Rendered at", size); }
    row("GPU usage", "%.0f%%", u.gpu);
    row("Video memory", "%.0f MB", u.video_mb);
    ImGui::SeparatorText("System");
    row("CPU usage", "%.0f%%", u.cpu);
    row("Memory", "%.0f MB", u.memory_mb);
    if (u.total_gb > 0) { char t[64]; std::snprintf(t, sizeof t, "%.1f of %.1f GB", u.used_gb, u.total_gb); row("All programs", t); }
    ImGui::Spacing(); ImGui::TextDisabled("Resume with the menu open to see these during a run.");
}
}  // namespace gru::overlay::detail
