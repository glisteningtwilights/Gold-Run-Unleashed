// The debug menu itself, and its OpenGL renderer (both the ANGLE/Direct3D 11 path and native OpenGL present through it).
#include "gru/overlay.h"
#include "gru/gles.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_opengl3_loader.h"

namespace gru::overlay {
namespace {
constexpr int kCount = int(kCheatItems.size());
std::atomic<bool> g_open{false}, g_wants_text{false};
std::mutex g_mu;
struct Event { int type; float x, y; uint32_t code; };   // 0 move, 1 button, 2 wheel, 3 character, 4 key
std::vector<Event> g_events; std::vector<Change> g_changes; CheatValues g_values;
SummonState g_summon; std::vector<SummonRequest> g_asked;
ItemState g_items; std::vector<ItemRequest> g_gifts;
MiscSettings g_misc;
float g_rect[4] = {0, 0, 0, 0};
long long g_amount[kCount];
float g_scale = 0; int g_font_px = 0; std::atomic<float> g_render_scale{1.0f};

void push(Event e) { if (!g_open) return; std::lock_guard<std::mutex> l(g_mu); if (g_events.size() < 256) g_events.push_back(e); }
void ask(int item, bool set) { std::lock_guard<std::mutex> l(g_mu); g_changes.push_back({item, g_amount[item], set}); }

std::string number(long long v) {   // 1234567 -> 1,234,567
    if (v < 0) return "-";
    std::string s = std::to_string(v); for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), ","); return s;
}

void statistics_tab() {
    CheatValues now; { std::lock_guard<std::mutex> l(g_mu); now = g_values; }
    const float em = ImGui::GetFontSize();
    for (const CheatGroup& group : kCheatGroups) {
    ImGui::SeparatorText(group.name);
    if (!ImGui::BeginTable(group.name, 5, ImGuiTableFlags_SizingFixedFit)) continue;
    ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed, 9.0f * em); ImGui::TableSetupColumn("now", ImGuiTableColumnFlags_WidthFixed, 5.5f * em);
    ImGui::TableSetupColumn("amount", ImGuiTableColumnFlags_WidthFixed, 6.0f * em); ImGui::TableSetupColumn("add"); ImGui::TableSetupColumn("set");
    for (int i = group.first; i < group.first + group.count; i++) {
        const CheatItem& item = kCheatItems[size_t(i)];
        ImGui::PushID(i); ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(kCheatItems[size_t(i)].name);
        ImGui::TableNextColumn(); const std::string value = number(now[size_t(i)]);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(value.c_str()).x)); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(value.c_str());
        ImGui::TableNextColumn(); ImGui::SetNextItemWidth(-1);
        ImGui::InputScalar("##amount", ImGuiDataType_S64, &g_amount[i], nullptr, nullptr, "%lld", ImGuiInputTextFlags_CharsDecimal);   // the number is kept as it is typed, so the buttons use it
        const bool entered = ImGui::IsItemDeactivatedAfterEdit() && ImGui::IsKeyPressed(ImGuiKey_Enter);
        g_amount[i] = std::clamp(g_amount[i], 0LL, item.most);
        if (entered) ask(i, item.id_field == nullptr);   // Enter: add to a balance, or set the multiplier or high score
        ImGui::TableNextColumn(); if (ImGui::Button("添加")) ask(i, false);
        ImGui::TableNextColumn(); if (ImGui::Button("设为")) ask(i, true);
        ImGui::PopID();
    }
    ImGui::EndTable();
    }
}

void summon(Summon what, int world) {
    { std::lock_guard<std::mutex> l(g_mu); g_asked.push_back({what, world}); }
    set_open(false);   // back to the run, to see it arrive
}

// A dropdown of the worlds from `first` to `end`, with the button that asks for the chosen one.
void world_row(const char* title, const std::vector<std::string>& worlds, int first, int end, int& chosen) {
    const float em = ImGui::GetFontSize();
    chosen = std::clamp(chosen, 0, std::max(0, end - first - 1));
    ImGui::PushID(title);
    ImGui::BeginDisabled(end <= first);
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(title);
    ImGui::SameLine(8 * em); ImGui::SetNextItemWidth(12 * em);
    if (ImGui::BeginCombo("##world", end > first ? worlds[size_t(first + chosen)].c_str() : "无", ImGuiComboFlags_HeightLargest)) {
        for (int i = first; i < end; i++) {
            ImGui::PushID(i);
            if (ImGui::Selectable(worlds[size_t(i)].c_str(), i - first == chosen)) chosen = i - first;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("召唤", {6 * em, 0})) summon(Summon::SideWorld, first + chosen);
    ImGui::EndDisabled();
    ImGui::PopID();
}

void summon_tab() {
    SummonState now; { std::lock_guard<std::mutex> l(g_mu); now = g_summon; }
    const float em = ImGui::GetFontSize();
    if (!now.in_run) { ImGui::TextUnformatted("请先开始一局游戏，然后再按 F1。"); return; }
    ImGui::SeparatorText("道具增益");
    ImGui::BeginDisabled(!now.main_road || now.boss);
    static const char* const boosts[] = {"喷气背包", "头盔", "磁铁", "分数倍率", "双倍金条", "激光枪"};
    for (int i = 0; i < 6; i++) {
        if (i % 3) ImGui::SameLine();
        if (ImGui::Button(boosts[i], {10 * em, 0})) summon(Summon::Boost, i);
    }
    ImGui::EndDisabled();
    { std::lock_guard<std::mutex> l(g_mu); ImGui::Checkbox("无限时长", &g_misc.infinite_boosts); }
    ImGui::SameLine(); ImGui::TextDisabled("从这里获得的增益不会到期。");
    ImGui::SeparatorText("浣熊");
    ImGui::BeginDisabled(!now.main_road);
    if (ImGui::Button("浣熊追逐", {10 * em, 0})) summon(Summon::RaccoonChase, 0);
    ImGui::SameLine(); if (ImGui::Button("Boss 战", {10 * em, 0})) summon(Summon::BossFight, 0);
    ImGui::EndDisabled();
    ImGui::SameLine(); ImGui::BeginDisabled(!now.boss); if (ImGui::Button("跳到飞机关卡", {10 * em, 0})) summon(Summon::Plane, 0); ImGui::EndDisabled();
    ImGui::SeparatorText("支线世界隧道");
    ImGui::BeginDisabled(!now.main_road);
    static int home = 0, side = 0;
    const int count = int(now.worlds.size()), homes = std::min(now.homes, count);
    world_row("主世界", now.worlds, 0, homes, home);
    world_row("支线世界", now.worlds, homes, count, side);
    ImGui::EndDisabled();
    ImGui::Spacing();
    ImGui::TextUnformatted(now.main_road ? "恢复游戏继续奔跑，然后冲进世界的入口。" : "请在主路奔跑时使用。飞机：在卡车战期间使用。");
}

void item_row(int kind, const std::vector<Item>& items, std::string& chosen) {
    const float em = ImGui::GetFontSize();
    const Item* picked = nullptr;
    for (const auto& item : items) if (item.id == chosen && !item.owned) picked = &item;
    ImGui::PushID(kind);
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(kItemKindNames[kind]); ImGui::SameLine(8 * em);
    ImGui::SetNextItemWidth(14 * em);
    if (ImGui::BeginCombo("##item", picked ? picked->name.c_str() : "无", ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("无", !picked)) chosen.clear();
        for (const auto& item : items) {
            ImGui::PushID(item.id.c_str());
            ImGui::BeginDisabled(item.owned);
            if (ImGui::Selectable(item.name.c_str(), picked == &item)) chosen = item.id;
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!picked);
    if (ImGui::Button("给予", {6 * em, 0})) { std::lock_guard<std::mutex> l(g_mu); g_gifts.push_back({kind, chosen}); chosen.clear(); }
    ImGui::EndDisabled();
    ImGui::PopID();
}

void items_tab() {
    static std::array<std::string, kItemKinds> chosen;
    ItemState now; { std::lock_guard<std::mutex> l(g_mu); now = g_items; }
    if (now[0].empty()) { ImGui::TextDisabled("正在等待游戏加载。"); return; }
    for (int kind = 0; kind < kItemKinds; kind++) item_row(kind, now[size_t(kind)], chosen[size_t(kind)]);
    ImGui::Spacing(); ImGui::TextDisabled("灰色表示你已经拥有。");
}

// The game's waits: one is chosen from the list and ended early.
void timer_row() {
    static const char* const names[] = {"无", "保险库", "岩浆地板尝试次数", "每日竞速赛", "每日任务"};
    static int chosen = 0;
    bool in_run; { std::lock_guard<std::mutex> l(g_mu); in_run = g_summon.in_run; }
    ImGui::SeparatorText("跳过计时器");
    ImGui::BeginDisabled(in_run);
    ImGui::SetNextItemWidth(12 * ImGui::GetFontSize());
    ImGui::Combo("##timer", &chosen, names, 5);
    ImGui::SameLine(); ImGui::BeginDisabled(chosen == 0);
    if (ImGui::Button("跳过")) { std::lock_guard<std::mutex> l(g_mu); g_asked.push_back({Summon::SkipTimer, chosen - 1}); }
    ImGui::EndDisabled(); ImGui::EndDisabled();
    ImGui::TextDisabled(chosen == 4 ? "用新任务替换今天的任务。" : "游戏进行中不可用。");
}

void misc_tab() {
    MiscSettings now; { std::lock_guard<std::mutex> l(g_mu); now = g_misc; }
    bool changed = ImGui::Checkbox("无敌模式", &now.god);
    ImGui::SameLine(); ImGui::TextDisabled("撞车不会结束本局。");
    ImGui::SetNextItemWidth(12 * ImGui::GetFontSize());
    changed |= ImGui::SliderFloat("奔跑速度", &now.run_speed, 0.5f, 3.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine(); if (ImGui::Button("重置")) { now.run_speed = 1.0f; changed = true; }
    changed |= ImGui::Checkbox("冻结速度", &now.freeze_speed);
    ImGui::SameLine(); ImGui::TextDisabled("奔跑速度不再提升。");
    ImGui::Spacing(); ImGui::SetNextItemWidth(12 * ImGui::GetFontSize());
    changed |= ImGui::SliderFloat("游戏速度", &now.game_speed, 0.25f, 3.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine(); if (ImGui::Button("重置##game")) { now.game_speed = 1.0f; changed = true; }
    timer_row();
    if (changed) { std::lock_guard<std::mutex> l(g_mu); g_misc = now; }
}

void menu() {
    bool changes_things = true;
    ImGui::SetNextWindowPos({16 * g_scale, 48 * g_scale}, ImGuiCond_FirstUseEver);
    bool keep = true;
    ImGui::Begin("调试菜单 (F1)", &keep, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
    if (ImGui::BeginTabBar("tabs")) {
        if (ImGui::BeginTabItem("统计")) { statistics_tab(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("道具")) { items_tab(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("召唤")) { summon_tab(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("杂项")) { misc_tab(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("诊断")) { detail::diagnostics_tab(); ImGui::EndTabItem(); changes_things = false; }
        ImGui::EndTabBar();
    }
    if (changes_things) {
        ImGui::Spacing(); ImGui::Separator();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.35f, 0.35f, 1.0f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 26 * ImGui::GetFontSize());   // the window sizes itself, so the wrap cannot follow its width
        ImGui::TextUnformatted("此菜单中的更改无法撤销，如有需要请先备份。");
        ImGui::PopTextWrapPos(); ImGui::PopStyleColor();
    }
    const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    const bool dropped = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);   // it can reach past the window
    { std::lock_guard<std::mutex> l(g_mu);
      g_rect[0] = dropped ? 0 : at.x; g_rect[1] = dropped ? 0 : at.y;
      g_rect[2] = dropped ? ImGui::GetIO().DisplaySize.x : at.x + size.x; g_rect[3] = dropped ? ImGui::GetIO().DisplaySize.y : at.y + size.y; }
    ImGui::End();
    if (!keep) set_open(false);
}
}  // namespace

void set_open(bool o) {
    g_open = o; g_wants_text = false;
    std::lock_guard<std::mutex> l(g_mu); g_events.clear(); g_rect[2] = g_rect[0] = 0;
}
bool open() { return g_open; }
void mouse_move(float x, float y) { push({0, x, y, 0}); }
void mouse_button(bool down) { push({1, 0, 0, down ? 1u : 0u}); }
void wheel(float steps) { push({2, 0, steps, 0}); }
void character(uint32_t c) { push({3, 0, 0, c}); }
void key(Key k) { push({4, 0, 0, uint32_t(k)}); }
void set_render_scale(float scale) { g_render_scale = std::max(1.0f, scale); }
bool over(float x, float y) { std::lock_guard<std::mutex> l(g_mu); return g_open && x >= g_rect[0] && x < g_rect[2] && y >= g_rect[1] && y < g_rect[3]; }
bool wants_text() { return g_open && g_wants_text; }
std::vector<Change> changes() { std::vector<Change> out; std::lock_guard<std::mutex> l(g_mu); out.swap(g_changes); return out; }
void show(const CheatValues& now) { std::lock_guard<std::mutex> l(g_mu); g_values = now; }
std::vector<SummonRequest> summons() { std::vector<SummonRequest> out; std::lock_guard<std::mutex> l(g_mu); out.swap(g_asked); return out; }
void show_summon(const SummonState& now) { std::lock_guard<std::mutex> l(g_mu); g_summon = now; }
std::vector<ItemRequest> gifts() { std::vector<ItemRequest> out; std::lock_guard<std::mutex> l(g_mu); out.swap(g_gifts); return out; }
void show_items(const ItemState& now) { std::lock_guard<std::mutex> l(g_mu); g_items = now; }
MiscSettings misc() { std::lock_guard<std::mutex> l(g_mu); return g_misc; }

namespace detail {
void init_context() {
    if (ImGui::GetCurrentContext()) return;
    IMGUI_CHECKVERSION(); ImGui::CreateContext(); ImGuiIO& io = ImGui::GetIO(); io.IniFilename = nullptr; io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    for (int i = 0; i < kCount; i++) g_amount[i] = kCheatItems[size_t(i)].id_field ? 1000 : kCheatItems[size_t(i)].wide ? 100000 : 10;
}

bool prepare(int width, int height) {
    // Sized by what ends up on screen: with render quality above 1x the surface is larger than the window and is shrunk to fit it, the menu with it.
    const float rs = g_render_scale, scale = std::clamp(float(std::min(width, height)) / rs / 800.0f, 0.8f, 3.0f) * rs;
    if (scale == g_scale) return false;
    g_scale = scale; ImGui::GetStyle() = ImGuiStyle(); ImGui::StyleColorsDark(); ImGui::GetStyle().ScaleAllSizes(scale * 0.9f); ImGui::GetStyle().WindowRounding = 6 * scale;
    const int px = int(15.0f * scale + 0.5f);
    if (px == g_font_px) return false;
    g_font_px = px;   // the font is drawn at exactly this size: stretching one size to another blurs it
    ImGuiIO& io = ImGui::GetIO(); io.Fonts->Clear();
    const char* windows = std::getenv("WINDIR"); const std::string dir = std::string(windows ? windows : "C:\\Windows") + "\\Fonts\\";
    ImFontConfig cjk; cjk.FontNo = 0;   // .ttc collections: the first face (Microsoft YaHei)
    static ImVector<ImWchar> ui_ranges;
    if (ui_ranges.empty()) { ImFontGlyphRangesBuilder b; b.AddRanges(io.Fonts->GetGlyphRangesDefault()); b.AddText("。一上不世中为主乐予些人今从他代任份会低你使保倍先光入关其具内再冲冻分到加务动包升单博占卡即双口古召可后唤喷器园圣在地增备复外天太头奔奥如始威存尝尼局岩已币市帧库底度开式待得性恢慢戏战打拥按换据提撞撤支改敌数断斯新无日时星显更替最有期未本机杂村束条板果枪染模次正此每气水河法活浆浣海添渲游滑激灰炸然熊狂率球用画界疯的益盔看知石磁示空竞等糖系级纪线经结给统继续置老背能自色药获菜行表西要角计设诊试诞请调货赛跑路跳车载辨过运这进远追逐速道部都里重野金钻铁销长间限险隧需面项飞高，："); b.BuildRanges(&ui_ranges); }
    ImFont* loaded = nullptr;
    for (const char* name : {"msyh.ttc", "Deng.ttf", "simhei.ttf", "SourceHanSansCN-Normal.ttf", "NotoSansSC-Regular.ttf"}) {
        const std::string font = dir + name; if (FILE* f = std::fopen(font.c_str(), "rb")) { std::fclose(f); loaded = io.Fonts->AddFontFromFileTTF(font.c_str(), float(px), &cjk, ui_ranges.Data); if (loaded) break; }
    }
    if (!loaded) { const std::string font = dir + "segoeui.ttf"; if (FILE* f = std::fopen(font.c_str(), "rb")) { std::fclose(f); loaded = io.Fonts->AddFontFromFileTTF(font.c_str(), float(px)); } }
    if (!loaded) { ImFontConfig c; c.SizePixels = float(px); io.Fonts->AddFontDefault(&c); }
    io.Fonts->Build();
    return true;
}

void begin_frame(int width, int height) {
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = {float(width), float(height)};
    static std::chrono::steady_clock::time_point last; const auto now = std::chrono::steady_clock::now();
    io.DeltaTime = std::clamp(std::chrono::duration<float>(now - last).count(), 1.0f / 1000, 0.1f); last = now;
    std::vector<Event> events; { std::lock_guard<std::mutex> l(g_mu); events.swap(g_events); }
    for (const Event& e : events) {
        if (e.type == 0) io.AddMousePosEvent(e.x, e.y);
        else if (e.type == 1) io.AddMouseButtonEvent(0, e.code != 0);
        else if (e.type == 2) io.AddMouseWheelEvent(0, e.y);
        else if (e.type == 3) { if (e.code >= 32 && e.code != 127) io.AddInputCharacter(e.code); }
        else { static const ImGuiKey keys[] = {ImGuiKey_Backspace, ImGuiKey_Delete, ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_Home, ImGuiKey_End, ImGuiKey_Enter, ImGuiKey_Tab};
            if (e.code < 8) { io.AddKeyEvent(keys[e.code], true); io.AddKeyEvent(keys[e.code], false); } }
    }
    diagnostics_frame();
    ImGui::NewFrame(); menu(); ImGui::Render();
    g_wants_text = io.WantTextInput;
}
}  // namespace detail

namespace {
GlHost* g_gl = nullptr;
}

void draw_gl(GlHost& host, int width, int height) {
    if (!g_open || width <= 0 || height <= 0) return;
    using Bind = void (*)(unsigned, unsigned); using Get = void (*)(unsigned, int*);
    auto bind = reinterpret_cast<Bind>(host.proc("glBindFramebuffer")); auto get = reinterpret_cast<Get>(host.proc("glGetIntegerv"));
    if (!bind || !get) return;
    detail::init_context();
    static bool ready = false, failed = false;
    if (failed) return;
    if (!ready) {   // the game's context is current here
        g_gl = &host;
        if (imgl3wInit2([](const char* n) { return reinterpret_cast<GL3WglProc>(g_gl->proc(n)); }) != 0 || !ImGui_ImplOpenGL3_Init(host.desktop() ? "#version 130" : "#version 300 es")) {
            std::fprintf(stderr, "[debug menu] OpenGL could not be set up for it\n"); failed = true; return; }
        ready = true;
        auto text = reinterpret_cast<const char* (*)(unsigned)>(host.proc("glGetString"));
        const char* name = text ? text(0x1F01 /* GL_RENDERER */) : nullptr;
        const std::string gpu = name ? name : "Unknown";
        detail::diagnostics_renderer(gpu, host.desktop() ? "OpenGL" : gpu.find("Direct3D11") != std::string::npos ? "Direct3D 11" : "OpenGL ES");
    }
    int draw_fb = 0; get(0x8CA6 /* DRAW_FRAMEBUFFER_BINDING */, &draw_fb);
    bind(0x8CA9 /* DRAW_FRAMEBUFFER */, 0);
    if (detail::prepare(width, height)) { ImGui_ImplOpenGL3_DestroyFontsTexture(); ImGui_ImplOpenGL3_CreateFontsTexture(); }
    ImGui_ImplOpenGL3_NewFrame(); detail::begin_frame(width, height);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    bind(0x8CA9, unsigned(draw_fb));
}
}  // namespace gru::overlay
