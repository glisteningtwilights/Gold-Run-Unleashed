#include "gru/country.h"
#include "gru/gles.h"
#include <algorithm>
// Stand-ins for the Android framework and Unity Java classes the engine calls into.
#include "gru/android_java.h"
#include "gru/events.h"
#include "offers.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <deque>
#include <iterator>
#include <memory>
#include <map>
#include <filesystem>
#include <functional>
#include <cstdlib>

namespace gru {
std::atomic<float> g_game_progress{0.0f}; TextInput g_text_input;
std::atomic<bool> g_loading_hidden{false}; std::atomic<bool> g_ui_settled{false};
static int g_display_w = 540, g_display_h = 960;
void set_display_size(int w, int h) { g_display_w = w; g_display_h = h; }


void install_android_java(Jvm& jvm, const std::string& data_dir) {
    using V = Jvm::Value; using Args = std::vector<Jvm::Value>;
    auto str = [](Jvm& j, uint64_t h) { auto* o = j.get(h); return o ? o->s : std::string(); };
    auto reg = [&jvm](const char* cls, const char* name, const char* sig, Jvm::Method fn) { jvm.register_method(cls, name, sig, std::move(fn)); };
    auto none = [](Jvm&, uint64_t, Args&) { return V{}; };
    auto yes = [](Jvm&, uint64_t, Args&) { V v; v.i = 1; return v; };
    auto obj = [](const char* cls) { return [cls](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance(cls); return v; }; };
    auto string = [](std::string s) { return [s](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_string(s); return v; }; };

    // class loading: every requested class resolves to a class object
    reg("com/unity3d/player/UnityPlayer", "getClassLoader", "()Ljava/lang/ClassLoader;", obj("java/lang/ClassLoader"));
    auto for_name = [str](Jvm& j, uint64_t, Args& a) { V v; Jvm::Object o; std::string n = str(j, a[0].i); for (auto& c : n) if (c == '.') c = '/'; v.i = j.new_class(n); return v; };
    reg("java/lang/Class", "forName", "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;", for_name);
    reg("java/lang/Class", "forName", "(Ljava/lang/String;)Ljava/lang/Class;", for_name);
    reg("java/lang/ClassLoader", "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;", [str](Jvm& j, uint64_t, Args& a) { V v; std::string n = str(j, a[0].i); for (auto& c : n) if (c == '.') c = '/'; v.i = j.new_class(n); return v; });

    // Unity's reflection helper: the engine asks it for Method/Field/Constructor objects, then converts them to JNI ids with FromReflected*
    auto reflected = [str](const char* kind, bool ctor, bool has_sig) { return [str, kind, ctor, has_sig](Jvm& j, uint64_t, Args& a) {
        V v; std::string cls = str(j, a[0].i), name = ctor ? "<init>" : str(j, a[1].i), sig = ctor ? str(j, a[1].i) : (has_sig ? str(j, a[2].i) : "");
        v.i = j.new_instance(kind); auto* o = j.get(v.i); o->s = cls + "|" + name + "|" + sig; o->fields["static"] = (!ctor && a.size() > 3) ? uint64_t(a[3].i & 0xff) : 0; return v; }; };
    reg("com/unity3d/player/ReflectionHelper", "getMethodID", "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Method;", reflected("java/lang/reflect/Method", false, true));
    reg("com/unity3d/player/ReflectionHelper", "getFieldID", "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Field;", reflected("java/lang/reflect/Field", false, true));
    reg("com/unity3d/player/ReflectionHelper", "getConstructorID", "(Ljava/lang/Class;Ljava/lang/String;)Ljava/lang/reflect/Constructor;", reflected("java/lang/reflect/Constructor", true, false));
    // the game's own activity methods that its C# plugin layer calls through Unity's AndroidJavaObject
    {   // platform bindings handed out by the game's activity; each one is its own stand-in object so later calls resolve against the right class
        static const char* bindings[][2] = {
            {"getLoadingScreen", "com/outfit7/engine/loadingscreen/LoadingScreenBinding"}, {"getPurchaseManagerWrapper", "com/outfit7/engine/billing/BillingBinding"},
            {"getAdManager", "com/outfit7/engine/inventory/InventoryBinding"}, {"getAudioManager", "com/outfit7/engine/talkback/TalkbackBinding"},
            {"getAuthentication", "com/outfit7/engine/authentication/AuthenticationBinding"}, {"getChangeableIcon", "com/outfit7/engine/changeableicon/ChangeableIconBinding"},
            {"getComplianceManagerWrapper", "com/outfit7/engine/compliance/ComplianceBinding"}, {"getDreamBubble", "com/outfit7/engine/dreambubble/DreamBubbleBinding"},
            {"getFileManager", "com/outfit7/engine/filemanager/FileManagerBinding"}, {"getGameCenter", "com/outfit7/engine/gamecenter/GameCenterBinding"},
            {"getHubMapPlugin", "com/outfit7/engine/crosspromo/CrossPromoBinding"}, {"getPermissions", "com/outfit7/engine/permissions/PermissionsBinding"},
            {"getPromoNewsManager", "com/outfit7/engine/inventory/InventoryBinding$PromoNewsBinding"}, {"getUserStateBinding", "com/outfit7/engine/userstate/UserStateBinding"},
            {"getUserSupportBinding", "com/outfit7/engine/usersupport/UserSupportBinding"}};
        for (auto& b : bindings) reg("android/app/Activity", b[0], "()Ljava/lang/Object;", obj(b[1]));
    }
    // plain configuration values the C# asks the platform layer for (compatibility constants, not game content)
    reg("android/app/Activity", "getStoreGroup", "()Ljava/lang/String;", string("googleplay"));
    reg("android/app/Activity", "getAppLanguage", "()Ljava/lang/String;", string("en"));
    reg("android/app/Activity", "getAppLocale", "()Ljava/lang/String;", string("en_US"));
    reg("android/app/Activity", "getDisplayObstructionsInfo", "()Ljava/lang/String;", string("{\"safeArea\":{\"top\":0,\"bottom\":0,\"left\":0,\"right\":0},\"obstructions\":[]}"));
    reg("android/app/Activity", "getPlatform", "()Ljava/lang/String;", string("android"));
    reg("android/app/Activity", "getAndroidApiVersion", "()I", [](Jvm&, uint64_t, Args&) { V v; v.i = 34; return v; });
    reg("android/app/Activity", "getInternetConnectionType", "()I", [](Jvm&, uint64_t, Args&) { V v; v.i = 1; return v; });
    reg("android/app/Activity", "getGplay", "()Z", none);
    reg("android/app/Activity", "getAppVersion", "()Ljava/lang/String;", string("26.6.5"));
    reg("android/app/Activity", "loadGridData", "()Ljava/lang/String;", [](Jvm& j, uint64_t, Args&) { V v; if (!active_event_settings().empty()) v.i = j.new_string(active_event_settings()); return v; });   // the settings that switch events on
    reg("android/app/Activity", "getUid", "()Ljava/lang/String;", string("00000000-0000-4000-8000-000000000001"));
    reg("android/app/Activity", "getUserAgentName", "()Ljava/lang/String;", string("TalkingTomGoldRun"));
    reg("com/outfit7/engine/compliance/ComplianceBinding", "isCompliant", "(Ljava/lang/String;Ljava/lang/String;)Z", yes);
    for (const char* report : {"dispatchException", "reportNonFatalError"}) reg("android/app/Activity", report, "(Ljava/lang/String;[Ljava/lang/String;)V", [str](Jvm& j, uint64_t, Args& a) { std::fprintf(stderr, "[game] managed exception dispatched to Java: %s\n", str(j, a[0].i).c_str());
        if (auto* arr = j.get(a[1].i)) for (uint64_t it : arr->items) { std::string line = str(j, it); if (!line.empty()) std::fprintf(stderr, "[game]   %s\n", line.c_str()); }
        j.machine().print_stack("game exception raised"); j.machine().dump_nested_label_ = nullptr;
        return V{}; });
    reg("com/unity3d/player/UnityPlayer", "forName", "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;", for_name);

    // Intent / Bundle: no launch extras
    reg("android/app/Activity", "getIntent", "()Landroid/content/Intent;", obj("android/content/Intent"));
    reg("android/content/Intent", "getExtras", "()Landroid/os/Bundle;", none);
    reg("android/os/Bundle", "containsKey", "(Ljava/lang/String;)Z", none);

    // Assets: bin/Data/... is served from the player's extracted data directory
    reg("android/content/Context", "getAssets", "()Landroid/content/res/AssetManager;", obj("android/content/res/AssetManager"));
    reg("android/content/res/AssetManager", "open", "(Ljava/lang/String;)Ljava/io/InputStream;", [str, data_dir](Jvm& j, uint64_t, Args& a) {
        std::string p = str(j, a[0].i); const std::string pre = "bin/Data/"; V v;
        if (p.compare(0, pre.size(), pre) == 0) {
            std::ifstream f(data_dir + "/" + p.substr(pre.size()), std::ios::binary);
            if (f) { v.i = j.new_instance("java/io/InputStream"); j.get(v.i)->s.assign(std::istreambuf_iterator<char>(f), {}); return v; }
        }
        j.throw_new("java/io/IOException"); return v; });
    reg("java/util/Scanner", "<init>", "(Ljava/io/InputStream;Ljava/lang/String;)V", [](Jvm& j, uint64_t thiz, Args& a) { auto* in = j.get(a[0].i); if (in) j.get(thiz)->s = in->s; return V{}; });
    reg("java/util/Scanner", "useDelimiter", "(Ljava/lang/String;)Ljava/util/Scanner;", [](Jvm&, uint64_t thiz, Args&) { V v; v.i = thiz; return v; });
    reg("java/util/Scanner", "next", "()Ljava/lang/String;", [](Jvm& j, uint64_t thiz, Args&) { V v; v.i = j.new_string(j.get(thiz)->s); return v; });
    reg("java/io/InputStream", "close", "()V", none);

    // Process, files
    reg("android/os/Process", "setThreadPriority", "(II)V", none);
    reg("android/content/Context", "getExternalFilesDir", "(Ljava/lang/String;)Ljava/io/File;", [](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("java/io/File"); j.get(v.i)->s = "/data/user/0/com.example.game/files"; return v; });
    for (const char* n : {"getPath", "getAbsolutePath"}) reg("java/io/File", n, "()Ljava/lang/String;", [](Jvm& j, uint64_t thiz, Args&) { V v; v.i = j.new_string(j.get(thiz)->s); return v; });

    // UnityPlayer

    // Package, storage and environment
    const std::string apk_guest = "/data/app/base.apk";
    reg("android/content/Context", "getPackageCodePath", "()Ljava/lang/String;", string(apk_guest));
    reg("android/content/Context", "getPackageName", "()Ljava/lang/String;", string("com.example.game"));
    auto file = [](std::string path) { return [path](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("java/io/File"); j.get(v.i)->s = path; return v; }; };
    reg("android/content/Context", "getCacheDir", "()Ljava/io/File;", file("/data/user/0/com.example.game/cache"));
    reg("android/content/Context", "getExternalCacheDir", "()Ljava/io/File;", file("/data/user/0/com.example.game/cache"));
    reg("android/content/Context", "getFilesDir", "()Ljava/io/File;", file("/data/user/0/com.example.game/files"));
    reg("android/content/Context", "getObbDir", "()Ljava/io/File;", file("/data/user/0/com.example.game/obb"));
    reg("android/content/Context", "getObbDirs", "()[Ljava/io/File;", [](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("[Ljava/io/File;"); auto* o = j.get(v.i); o->kind = Jvm::Object::Array; uint64_t f = j.new_instance("java/io/File"); j.get(f)->s = "/data/Data/obb"; o->items.push_back(f); return v; });
    reg("android/os/Environment", "getExternalStorageState", "()Ljava/lang/String;", string("mounted"));
    for (const char* sig : {"([BLjava/lang/String;)V", "([BLjava/nio/charset/Charset;)V", "([B)V"}) reg("java/lang/String", "<init>", sig, [](Jvm& j, uint64_t thiz, Args& a) {   // the engine hands over texts as UTF-8 bytes
        auto *to = j.get(thiz), *from = a.empty() ? nullptr : j.get(a[0].i); if (!to) return V{}; std::string s; if (from) for (uint64_t b : from->items) s += char(b); to->s = s; to->kind = Jvm::Object::String; return V{}; });
    reg("java/lang/String", "equals", "(Ljava/lang/Object;)Z", [str](Jvm& j, uint64_t thiz, Args& a) { V v; v.i = str(j, thiz) == str(j, a[0].i); return v; });
    reg("java/io/File", "toString", "()Ljava/lang/String;", [](Jvm& j, uint64_t thiz, Args&) { V v; v.i = j.new_string(j.get(thiz)->s); return v; });
    reg("java/io/File", "<init>", "(Ljava/lang/String;)V", [str](Jvm& j, uint64_t thiz, Args& a) { j.get(thiz)->s = str(j, a[0].i); return V{}; });
    reg("java/io/File", "<init>", "(Ljava/io/File;Ljava/lang/String;)V", [str](Jvm& j, uint64_t thiz, Args& a) { j.get(thiz)->s = str(j, a[0].i) + "/" + str(j, a[1].i); return V{}; });
    reg("java/io/File", "exists", "()Z", yes);
    reg("android/content/pm/PackageManager", "getPackageInfo", "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;", [](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("android/content/pm/PackageInfo"); j.get(v.i)->fields["versionName"] = j.new_string("26.6.5.21458"); return v; });
    reg("android/content/Context", "getPackageManager", "()Landroid/content/pm/PackageManager;", obj("android/content/pm/PackageManager"));
    reg("android/content/Context", "getApplicationInfo", "()Landroid/content/pm/ApplicationInfo;", [](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("android/content/pm/ApplicationInfo"); auto* o = j.get(v.i); o->fields["targetSdkVersion"] = 34; o->fields["sourceDir"] = j.new_string("/data/app/base.apk"); o->fields["nativeLibraryDir"] = j.new_string("/data/app/lib"); o->fields["dataDir"] = j.new_string("/data/Data"); return v; });
    reg("java/lang/ClassLoader", "findLibrary", "(Ljava/lang/String;)Ljava/lang/String;", [str](Jvm& j, uint64_t, Args& a) { V v; v.i = j.new_string("/data/app/lib/lib" + str(j, a[0].i) + ".so"); return v; });
    reg("com/google/androidgamesdk/PlayAssetDeliveryUnityWrapper", "init", "(Lcom/unity3d/player/UnityPlayer;Landroid/content/Context;)Lcom/unity3d/player/PlayAssetDeliveryUnityWrapper;", none);
    reg("com/unity3d/player/PlayAssetDeliveryUnityWrapper", "init", "(Lcom/unity3d/player/UnityPlayer;Landroid/content/Context;)Lcom/unity3d/player/PlayAssetDeliveryUnityWrapper;", none);
    reg("com/unity3d/player/PlayAssetDeliveryUnityWrapper", "playCoreApiMissing", "()Z", yes);
    jvm.set_static("com/unity3d/player/UnityPlayer", "currentActivity", jvm.new_instance("android/app/Activity"));
    jvm.set_static("android/os/Build$VERSION", "SDK_INT", 34);
    jvm.set_static("android/os/Build$VERSION", "RELEASE", jvm.new_string("14"));
    jvm.set_static("android/os/Build", "MANUFACTURER", jvm.new_string("Generic"));
    jvm.set_static("android/os/Build", "MODEL", jvm.new_string("PC"));
    jvm.set_static("android/content/Context", "DISPLAY_SERVICE", jvm.new_string("display"));
    // Display
    reg("android/content/Context", "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;", obj("android/hardware/display/DisplayManager"));
    reg("android/hardware/display/DisplayManager", "getDisplay", "(I)Landroid/view/Display;", obj("android/view/Display"));
    reg("android/view/Display", "getDisplayId", "()I", none);
    reg("android/view/Display", "getRotation", "()I", none);
    reg("android/view/Display", "getWidth", "()I", [](Jvm&, uint64_t, Args&) { V v; v.i = g_display_w; return v; });
    reg("android/view/Display", "getHeight", "()I", [](Jvm&, uint64_t, Args&) { V v; v.i = g_display_h; return v; });
    reg("android/view/Display", "getRealMetrics", "(Landroid/util/DisplayMetrics;)V", [](Jvm& j, uint64_t, Args& a) { auto* o = j.get(a[0].i); if (o) { o->fields["widthPixels"] = g_display_w; o->fields["heightPixels"] = g_display_h; const double dpi = 420.0 * g_display_h / 1920.0; auto fl = [](double d) { float f = float(d); uint32_t b; std::memcpy(&b, &f, 4); return uint64_t(b); };   // the same physical size at any render size: a 420 dpi phone is 1920 pixels tall
        o->fields["densityDpi"] = uint64_t(dpi + 0.5); o->fields["density"] = fl(dpi / 160.0); o->fields["scaledDensity"] = fl(dpi / 160.0); o->fields["xdpi"] = fl(dpi); o->fields["ydpi"] = fl(dpi); } return V{}; });
    // window size (the engine maps touch coordinates through these): the full 540x960 surface
    reg("android/view/WindowManager", "getMaximumWindowMetrics", "()Landroid/view/WindowMetrics;", obj("android/view/WindowMetrics"));
    reg("android/view/WindowManager", "getCurrentWindowMetrics", "()Landroid/view/WindowMetrics;", obj("android/view/WindowMetrics"));
    reg("android/view/WindowMetrics", "getBounds", "()Landroid/graphics/Rect;", [](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("android/graphics/Rect"); auto* o = j.get(v.i); o->fields["left"] = 0; o->fields["top"] = 0; o->fields["right"] = g_display_w; o->fields["bottom"] = g_display_h; return v; });
    reg("android/graphics/Rect", "width", "()I", [](Jvm& j, uint64_t t, Args&) { V v; auto* o = j.get(t); v.i = o ? o->fields["right"] - o->fields["left"] : 0; return v; });
    reg("android/graphics/Rect", "height", "()I", [](Jvm& j, uint64_t t, Args&) { V v; auto* o = j.get(t); v.i = o ? o->fields["bottom"] - o->fields["top"] : 0; return v; });
    reg("android/view/Display", "getRefreshRate", "()F", [](Jvm&, uint64_t, Args&) { V v; v.d = double(std::max(60, g_display_hz.load())); return v; });
    reg("android/content/res/Resources", "getIdentifier", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)I", none);
    {   // screen density: the engine derives Screen.dpi (and the game its UI sizes) from these; a phone's 420 dpi is scaled to the render height so the UI is the same physical size at any render quality
        auto fl = [](double d) { float f = float(d); uint32_t b; std::memcpy(&b, &f, 4); return uint64_t(b); };
        auto fill = [fl](Jvm::Object* o) { const double dpi = 420.0 * g_display_h / 1920.0; o->fields["widthPixels"] = g_display_w; o->fields["heightPixels"] = g_display_h; o->fields["densityDpi"] = uint64_t(dpi + 0.5);
            o->fields["density"] = fl(dpi / 160.0); o->fields["scaledDensity"] = fl(dpi / 160.0); o->fields["xdpi"] = fl(dpi); o->fields["ydpi"] = fl(dpi); };
        reg("android/content/Context", "getResources", "()Landroid/content/res/Resources;", obj("android/content/res/Resources"));
        reg("android/app/Activity", "getResources", "()Ljava/lang/Object;", obj("android/content/res/Resources"));
        reg("android/content/res/Resources", "getDisplayMetrics", "()Landroid/util/DisplayMetrics;", [fill](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("android/util/DisplayMetrics"); fill(j.get(v.i)); return v; });
        reg("android/content/res/Resources", "getConfiguration", "()Landroid/content/res/Configuration;", [fill, fl](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("android/content/res/Configuration"); auto* o = j.get(v.i); fill(o); o->fields["fontScale"] = fl(1.0); return v; });
    }
    reg("android/view/ContextThemeWrapper", "getResources", "()Landroid/content/res/Resources;", obj("android/content/res/Resources"));

    // ---- Java message loop: callbacks the engine registered (Handler, Runnable, Choreographer) run when the guest is idle
    struct Task { int64_t at; std::function<void()> fn; };
    auto tasks = std::make_shared<std::deque<Task>>();
    auto java_thread = std::make_shared<int>(-1);
    auto invoke_proxy = [&jvm, java_thread](uint64_t proxy, const char* method, const char* sig, std::vector<uint64_t> args) {
        auto* p = jvm.get(proxy); if (!p || !p->fields.count("ptr")) { if (jvm.machine().trace) std::fprintf(stderr, "[gru] callback %s skipped: 0x%llx is not a proxy (%s)\n", method, (unsigned long long)proxy, p ? p->s.c_str() : "unknown handle"); return; }
        Machine& m = jvm.machine(); uint64_t fn = 0;
        for (auto& [k, v] : jvm.natives) if (k.rfind("bitter/jnibridge/JNIBridge.invoke", 0) == 0) fn = v;
        if (!fn) { std::fprintf(stderr, "[gru] JNIBridge.invoke is not registered\n"); return; }
        if (m.trace) { auto* ic0 = jvm.get(p->fields["iface"]); std::fprintf(stderr, "[gru] callback %s on proxy 0x%llx iface=0x%llx (%s)\n", method, (unsigned long long)proxy, (unsigned long long)p->fields["iface"], ic0 ? ic0->s.c_str() : "?"); }
        if (*java_thread < 0) *java_thread = m.create_parked_thread();
        uint64_t mo = jvm.new_instance("java/lang/reflect/Method"); uint64_t want = p->fields["iface"]; std::string wname = std::string(method) == "doFrame" ? "android/view/Choreographer$FrameCallback" : std::string(method) == "handleMessage" ? "android/os/Handler$Callback" : std::string(method) == "run" ? "java/lang/Runnable" : "";
        for (uint64_t it : p->items) { auto* c = jvm.get(it); if (c && c->s == wname) want = it; }
        p->fields["iface"] = want; auto* ic = jvm.get(want); jvm.get(mo)->s = (ic ? ic->s : std::string("?")) + "|" + method + "|" + sig;
        uint64_t arr = jvm.new_instance("[Ljava/lang/Object;"); auto* ao = jvm.get(arr); ao->kind = Jvm::Object::Array; ao->items = args;
        uint64_t cls = jvm.new_class("bitter/jnibridge/JNIBridge");
        m.call_on_thread(*java_thread, fn, {jvm.env(), cls, p->fields["ptr"], p->fields["iface"], mo, arr});
    };
    auto post = [tasks](int64_t delay_ns, std::function<void()> fn) { tasks->push_back({Machine::now_ns() + delay_ns, std::move(fn)}); };
    bool jvm_trace = jvm.machine().trace;
    jvm.machine().idle_hook = [tasks, jvm_trace]() -> int64_t {
        if (tasks->empty()) return -1;
        auto best = tasks->begin(); for (auto it = tasks->begin(); it != tasks->end(); ++it) if (it->at < best->at) best = it;
        int64_t now = Machine::now_ns(); if (best->at > now) return best->at - now;
        auto fn = std::move(best->fn); tasks->erase(best); if (jvm_trace) std::fprintf(stderr, "[gru] running a queued Java callback\n"); fn(); return 0; };

    // messages the game's Java layer sends to its C# side (UnitySendMessage): the post-loading dialog has nothing to show here, so it reports itself closed
    auto send_message = [&jvm, java_thread](const char* obj, const char* method, const char* payload) {
        Machine& m = jvm.machine(); uint64_t fn = 0;
        for (auto& [k, v] : jvm.natives) if (k.rfind("com/unity3d/player/UnityPlayer.nativeUnitySendMessage", 0) == 0) fn = v;
        if (!fn) return;
        if (*java_thread < 0) *java_thread = m.create_parked_thread();
        uint64_t pa = jvm.new_byte_array(payload);
        m.call_on_thread(*java_thread, fn, {jvm.env(), jvm.new_class("com/unity3d/player/UnityPlayer"), jvm.new_string(obj), jvm.new_string(method), pa}); };
    install_offers(jvm, post, send_message);
    jvm.register_method("com/unity3d/player/UnityPlayer", "showSoftInput", "(Ljava/lang/String;IZZZZLjava/lang/String;IZZ)V", [str](Jvm& j, uint64_t, std::vector<Jvm::Value>& a) {
        g_text_input = {true, a.empty() ? std::string() : str(j, a[0].i), a.size() > 7 ? int(int32_t(a[7].i)) : 0}; return Jvm::Value{}; });
    jvm.register_method("com/unity3d/player/UnityPlayer", "hideSoftInput", "()V", [](Jvm&, uint64_t, std::vector<Jvm::Value>&) { g_text_input.open = false; return Jvm::Value{}; });
    jvm.register_method("com/unity3d/player/UnityPlayer", "setSoftInputStr", "(Ljava/lang/String;)V", [str](Jvm& j, uint64_t, std::vector<Jvm::Value>& a) { if (!a.empty()) g_text_input.text = str(j, a[0].i); return Jvm::Value{}; });
    // The game's saves. Its C# layer keeps everything (progress, coins, settings) in Android SharedPreferences through its own Preferences class, and Unity keeps
    // PlayerPrefs in another one. Each named preference file lives in the saves folder as <name>.prefs: one "type<TAB>key<TAB>value" line per entry.
    {
        struct Store { std::map<std::string, std::pair<char, std::string>> v; bool loaded = false; };
        auto stores = std::make_shared<std::map<std::string, Store>>();
        std::string dir = jvm.machine().user_dir + "/preferences";
        auto esc = [](const std::string& x) { std::string o; for (char c : x) { if (c == '\\') o += "\\\\"; else if (c == '\n') o += "\\n"; else if (c == '\t') o += "\\t"; else if (c == '\r') o += "\\r"; else o += c; } return o; };
        auto unesc = [](const std::string& x) { std::string o; for (size_t i = 0; i < x.size(); i++) { if (x[i] == '\\' && i + 1 < x.size()) { char c = x[++i]; o += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c; } else o += x[i]; } return o; };
        // The game averages your last race placings from this list, and one entry it cannot read (an empty one is enough) throws in the middle of starting a
        // run, which leaves the run with no HUD. Such entries are dropped; with none left the key goes, and the game starts the list again.
        auto tidy = [](Store& st) {
            auto it = st.v.find("GameController.AverageRunRankList");
            if (it == st.v.end()) return;
            const std::string was = it->second.second; std::string kept; bool dropped = false;
            for (size_t from = 0; from <= was.size();) {
                size_t to = was.find(',', from); if (to == std::string::npos) to = was.size();
                const std::string one = was.substr(from, to - from); char* end = nullptr; std::strtof(one.c_str(), &end);
                if (!one.empty() && end == one.c_str() + one.size()) { if (!kept.empty()) kept += ','; kept += one; } else dropped = true;
                from = to + 1;
            }
            if (!dropped) return;
            std::fprintf(stderr, "[save] dropped unreadable race placings from the save: it held '%s'\n", was.substr(0, 200).c_str());
            if (kept.empty()) st.v.erase(it); else it->second.second = kept;
        };
        auto get = [stores, dir, unesc, tidy](const std::string& name) -> Store& {
            Store& st = (*stores)[name];
            if (!st.loaded) { st.loaded = true; std::ifstream f(dir + "/" + name + ".prefs", std::ios::binary); std::string line;
                while (std::getline(f, line)) { if (!line.empty() && line.back() == '\r') line.pop_back(); size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1); if (b == std::string::npos || a != 1) continue; st.v[unesc(line.substr(a + 1, b - a - 1))] = {line[0], unesc(line.substr(b + 1))}; }
                tidy(st); }
            return st; };
        auto save = [dir, esc](const std::string& name, Store& st) {
            std::error_code ec; std::filesystem::create_directories(dir, ec);
            const std::string path = dir + "/" + name + ".prefs", tmp = path + ".tmp";
            { std::ofstream f(tmp, std::ios::binary | std::ios::trunc); for (auto& [k, e] : st.v) f << e.first << '\t' << esc(k) << '\t' << esc(e.second) << '\n'; }
            std::filesystem::rename(tmp, path, ec); };   // written whole and then renamed, so a crash never leaves half a save
        using Fn = std::function<V(Jvm&, uint64_t, Args&)>;
        // The country picked in the game's settings. The game only offers the choice where the Java side says it must; it is the flag shown in races.
        auto country = [=]() -> std::string { const auto& v = get("unleashed").v; const auto it = v.find("country"); return it == v.end() || it->second.second.empty() ? system_country() : it->second.second; };
        set_country(country());
        reg("android/app/Activity", "mustShowCountryCodeOverride", "()Z", yes);
        for (const char* n : {"getUserCountryCodeOverride", "getCountryCode"}) reg("android/app/Activity", n, "()Ljava/lang/String;", [country](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_string(country()); return v; });
        reg("android/app/Activity", "setUserCountryCodeOverride", "(Ljava/lang/String;)V", [=](Jvm& j, uint64_t, Args& a) { Store& st = get("unleashed"); st.v["country"] = {'s', str(j, a[0].i)}; save("unleashed", st); set_country(country()); return V{}; });
        // the game's Preferences class (string values only)
        reg("com/outfit7/enterprise/sharedpreferences/Preferences", "init", "(Landroid/content/Context;)V", none);
        reg("com/outfit7/enterprise/sharedpreferences/Preferences", "set", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V", [=](Jvm& j, uint64_t, Args& a) { std::string n = str(j, a[0].i); Store& st = get(n); const std::string key = str(j, a[1].i); st.v[key] = {'s', str(j, a[2].i)};
            if (key == "FloorIsLavaManager.LavaPassBought" && st.v[key].second == "True") st.v["Unleashed.PassEvent"] = {'s', pass_event_id()};
            tidy(st); save(n, st); return V{}; });
        reg("com/outfit7/enterprise/sharedpreferences/Preferences", "remove", "(Ljava/lang/String;Ljava/lang/String;)V", [=](Jvm& j, uint64_t, Args& a) { std::string n = str(j, a[0].i); Store& st = get(n); if (st.v.erase(str(j, a[1].i))) save(n, st); return V{}; });
        reg("com/outfit7/enterprise/sharedpreferences/Preferences", "clear", "(Ljava/lang/String;)V", [=](Jvm& j, uint64_t, Args& a) { std::string n = str(j, a[0].i); Store& st = get(n); st.v.clear(); save(n, st); return V{}; });
        reg("com/outfit7/enterprise/sharedpreferences/Preferences", "loadPreferences", "(Ljava/lang/String;)Ljava/lang/String;", [=](Jvm& j, uint64_t, Args& a) {
            Store& st = get(str(j, a[0].i)); std::string o = "{"; bool first = true;
            // The game never forgets that a Lava or Relic pass was bought, so the next event's pass stays out of the shop. It only counts for the event it was bought in.
            if (auto pass = st.v.find("FloorIsLavaManager.LavaPassBought"); pass != st.v.end() && !pass_event_id().empty()) {
                const auto bought = st.v.find("Unleashed.PassEvent"); if (bought == st.v.end() || bought->second.second != pass_event_id()) pass->second.second = "False"; }
            for (auto& [k, e] : st.v) { auto q = [](const std::string& x) { std::string r = "\""; for (unsigned char c : x) { if (c == '"' || c == '\\') { r += '\\'; r += char(c); } else if (c == '\n') r += "\\n"; else if (c == '\r') r += "\\r"; else if (c == '\t') r += "\\t"; else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); r += b; } else r += char(c); } return r + "\""; };
                if (!first) o += ","; first = false; o += q(k) + ":" + q(e.second); }
            V v; v.i = j.new_string(o + "}"); return v; });
        // Android SharedPreferences itself (Unity's PlayerPrefs and a few engine settings)
        reg("android/content/Context", "getSharedPreferences", "(Ljava/lang/String;I)Landroid/content/SharedPreferences;", [str](Jvm& j, uint64_t, Args& a) { V v; v.i = j.new_instance("android/content/SharedPreferences"); j.get(v.i)->s = str(j, a[0].i); return v; });
        const char* SP = "android/content/SharedPreferences"; const char* ED = "android/content/SharedPreferences$Editor";
        reg(SP, "contains", "(Ljava/lang/String;)Z", [=](Jvm& j, uint64_t t, Args& a) { V v; v.i = get(j.get(t)->s).v.count(str(j, a[0].i)) ? 1 : 0; return v; });
        reg(SP, "edit", "()Landroid/content/SharedPreferences$Editor;", [](Jvm& j, uint64_t t, Args&) { V v; v.i = j.new_instance("android/content/SharedPreferences$Editor"); j.get(v.i)->s = j.get(t)->s; return v; });
        auto getter = [=](char type) -> Fn { return [=](Jvm& j, uint64_t t, Args& a) { V v; Store& st = get(j.get(t)->s); auto it = st.v.find(str(j, a[0].i));
            if (type == 's') { if (it == st.v.end()) v.i = a[1].i; else v.i = j.new_string(it->second.second); return v; }
            if (it == st.v.end()) { if (type == 'f') v.d = a[1].d; else v.i = a[1].i; return v; }
            const std::string& x = it->second.second;
            if (type == 'f') v.d = std::atof(x.c_str()); else if (type == 'b') v.i = x == "true" ? 1 : 0; else v.i = uint64_t(std::strtoll(x.c_str(), nullptr, 10));
            return v; }; };
        reg(SP, "getString", "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;", getter('s'));
        reg(SP, "getInt", "(Ljava/lang/String;I)I", getter('i'));
        reg(SP, "getLong", "(Ljava/lang/String;J)J", getter('l'));
        reg(SP, "getFloat", "(Ljava/lang/String;F)F", getter('f'));
        reg(SP, "getBoolean", "(Ljava/lang/String;Z)Z", getter('b'));
        auto putter = [=](char type) -> Fn { return [=](Jvm& j, uint64_t t, Args& a) { Store& st = get(j.get(t)->s); std::string x;
            if (type == 's') x = a[1].i ? str(j, a[1].i) : std::string(); else if (type == 'f') { char b[40]; std::snprintf(b, sizeof b, "%.9g", a[1].d); x = b; }
            else if (type == 'b') x = a[1].i & 0xff ? "true" : "false"; else if (type == 'i') x = std::to_string(int32_t(a[1].i)); else x = std::to_string(int64_t(a[1].i));
            st.v[str(j, a[0].i)] = {type, x}; V v; v.i = t; return v; }; };
        reg(ED, "putString", "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/SharedPreferences$Editor;", putter('s'));
        reg(ED, "putInt", "(Ljava/lang/String;I)Landroid/content/SharedPreferences$Editor;", putter('i'));
        reg(ED, "putLong", "(Ljava/lang/String;J)Landroid/content/SharedPreferences$Editor;", putter('l'));
        reg(ED, "putFloat", "(Ljava/lang/String;F)Landroid/content/SharedPreferences$Editor;", putter('f'));
        reg(ED, "putBoolean", "(Ljava/lang/String;Z)Landroid/content/SharedPreferences$Editor;", putter('b'));
        reg(ED, "remove", "(Ljava/lang/String;)Landroid/content/SharedPreferences$Editor;", [=](Jvm& j, uint64_t t, Args& a) { get(j.get(t)->s).v.erase(str(j, a[0].i)); V v; v.i = t; return v; });
        reg(ED, "clear", "()Landroid/content/SharedPreferences$Editor;", [=](Jvm& j, uint64_t t, Args&) { get(j.get(t)->s).v.clear(); V v; v.i = t; return v; });
        reg(ED, "apply", "()V", [=](Jvm& j, uint64_t t, Args&) { const std::string n = j.get(t)->s; save(n, get(n)); return V{}; });
        reg(ED, "commit", "()Z", [=](Jvm& j, uint64_t t, Args&) { const std::string n = j.get(t)->s; save(n, get(n)); V v; v.i = 1; return v; });
    }
    // the loading screen's progress comes from the game itself
    reg("com/outfit7/engine/loadingscreen/LoadingScreenBinding", "setProgress", "(F)V", [](Jvm&, uint64_t, Args& a) { g_game_progress = float(a[0].d); static int last = -1; const int step = int(g_game_progress.load() * 10); if (step != last) { last = step; std::fprintf(stderr, "[loading] game progress %.0f%%\n", double(g_game_progress.load()) * 100); } return V{}; });
    reg("com/outfit7/engine/loadingscreen/LoadingScreenBinding", "hide", "()V", [](Jvm&, uint64_t, Args&) { g_game_progress = 1.0f; g_loading_hidden = true; std::fprintf(stderr, "[loading] the game hid its loading screen\n"); return V{}; });
    reg("com/outfit7/engine/loadingscreen/LoadingScreenBinding", "showPostLoadingDialog", "()V", [post, send_message](Jvm&, uint64_t, Args&) { post(0, [send_message] { send_message("NativeInterface", "_OnPostLoadingDialogClosed", ""); }); return V{}; });
    reg("bitter/jnibridge/JNIBridge", "newInterfaceProxy", "(J[Ljava/lang/Class;)Ljava/lang/Object;", [](Jvm& j, uint64_t, Args& a) {
        V v; v.i = j.new_instance("java/lang/reflect/Proxy"); auto* o = j.get(v.i); o->fields["ptr"] = a[0].i;
        auto* arr = j.get(a[1].i); if (arr && !arr->items.empty()) { o->fields["iface"] = arr->items[0]; o->items = arr->items; } return v; });
    reg("java/lang/reflect/Method", "getName", "()Ljava/lang/String;", [](Jvm& j, uint64_t thiz, Args&) { V v; v.i = j.new_string(j.get(thiz)->s); return v; });
    reg("android/os/Handler", "<init>", "(Landroid/os/Looper;Landroid/os/Handler$Callback;)V", [](Jvm& j, uint64_t thiz, Args& a) { j.get(thiz)->fields["cb"] = a[1].i; return V{}; });
    reg("android/os/Handler", "obtainMessage", "(I)Landroid/os/Message;", [](Jvm& j, uint64_t thiz, Args& a) { V v; v.i = j.new_instance("android/os/Message"); auto* o = j.get(v.i); o->fields["target"] = thiz; o->fields["what"] = a[0].i; return v; });
    reg("android/os/Message", "sendToTarget", "()V", [&jvm, post, invoke_proxy](Jvm&, uint64_t thiz, Args&) {
        Jvm* jp = &jvm; post(0, [jp, invoke_proxy, thiz] { auto* msg = jp->get(thiz); if (!msg) return; auto* h = jp->get(msg->fields["target"]); if (h && h->fields.count("cb")) invoke_proxy(h->fields["cb"], "handleMessage", "(Landroid/os/Message;)Z", {thiz}); });
        return V{}; });
    reg("android/os/Handler", "post", "(Ljava/lang/Runnable;)Z", [post, invoke_proxy](Jvm&, uint64_t, Args& a) { uint64_t r = a[0].i; post(0, [invoke_proxy, r] { invoke_proxy(r, "run", "()V", {}); }); V v; v.i = 1; return v; });
    reg("android/os/Handler", "postDelayed", "(Ljava/lang/Runnable;J)Z", [post, invoke_proxy](Jvm&, uint64_t, Args& a) { uint64_t r = a[0].i; int64_t ms = int64_t(a[1].i); post(ms * 1000000, [invoke_proxy, r] { invoke_proxy(r, "run", "()V", {}); }); V v; v.i = 1; return v; });
    reg("android/app/Activity", "runOnUiThread", "(Ljava/lang/Runnable;)V", [post, invoke_proxy](Jvm&, uint64_t, Args& a) { uint64_t r = a[0].i; post(0, [invoke_proxy, r] { invoke_proxy(r, "run", "()V", {}); }); return V{}; });
    reg("android/view/Choreographer", "getInstance", "()Landroid/view/Choreographer;", obj("android/view/Choreographer"));
    reg("android/view/Choreographer", "postFrameCallback", "(Landroid/view/Choreographer$FrameCallback;)V", [post, invoke_proxy](Jvm& j, uint64_t, Args& a) {
        uint64_t cb = a[0].i; Jvm* jp = &j; post(1'000'000'000 / std::max(60, g_display_hz.load()), [invoke_proxy, cb, jp] {
            uint64_t box = jp->new_instance("java/lang/Long"); jp->get(box)->fields["value"] = uint64_t(Machine::now_ns());
            invoke_proxy(cb, "doFrame", "(J)V", {box}); }); return V{}; });
    reg("java/lang/Long", "longValue", "()J", [](Jvm& j, uint64_t thiz, Args&) { V v; v.i = j.get(thiz)->fields["value"]; return v; });
    reg("java/lang/Boolean", "<init>", "(Z)V", [](Jvm& j, uint64_t thiz, Args& a) { j.get(thiz)->fields["value"] = a[0].i; return V{}; });
    reg("java/lang/Boolean", "booleanValue", "()Z", [](Jvm& j, uint64_t thiz, Args&) { V v; v.i = j.get(thiz)->fields["value"]; return v; });
    reg("com/unity3d/player/UnityPlayer", "executeMainThreadJobs", "()V", none);
    reg("com/unity3d/player/UnityPlayer", "initializeGoogleAr", "()Z", none);
    reg("com/unity3d/player/UnityPlayer", "shouldSetGameState", "()Z", none);
    reg("com/unity3d/player/UnityPlayer", "kill", "()V", none);
    // MotionEvent: the engine reads touches back out of the event object with these getters (values live in the instance's fields)
    auto mfloat = [](float f) { uint32_t b; std::memcpy(&b, &f, 4); return uint64_t(b); };
    auto field_i = [](const char* name) { return [name](Jvm& j, uint64_t t, Args&) { V v; v.i = j.get(t)->fields[name]; return v; }; };
    reg("android/view/MotionEvent", "getAction", "()I", field_i("action"));
    reg("android/view/MotionEvent", "getActionMasked", "()I", [](Jvm& j, uint64_t t, Args&) { V v; v.i = j.get(t)->fields["action"] & 0xff; return v; });
    reg("android/view/MotionEvent", "getActionIndex", "()I", [](Jvm& j, uint64_t t, Args&) { V v; v.i = (j.get(t)->fields["action"] >> 8) & 0xff; return v; });
    reg("android/view/MotionEvent", "getPointerCount", "()I", field_i("count"));
    reg("android/view/MotionEvent", "getSource", "()I", field_i("source"));
    reg("android/view/MotionEvent", "getDeviceId", "()I", field_i("device"));
    reg("android/view/MotionEvent", "getEventTime", "()J", field_i("time"));
    reg("android/view/MotionEvent", "getDownTime", "()J", field_i("down"));
    reg("android/view/MotionEvent", "getHistorySize", "()I", none);
    reg("android/view/MotionEvent", "getPointerId", "(I)I", [](Jvm& j, uint64_t t, Args& a) { V v; v.i = j.get(t)->fields["id" + std::to_string(a[0].i)]; return v; });
    reg("android/view/MotionEvent", "findPointerIndex", "(I)I", [](Jvm& j, uint64_t t, Args& a) { V v; auto* o = j.get(t); v.i = uint64_t(-1); for (uint64_t i = 0; i < o->fields["count"]; i++) if (o->fields["id" + std::to_string(i)] == a[0].i) v.i = i; return v; });
    auto axis = [mfloat](const char* base) { return [base](Jvm& j, uint64_t t, Args& a) { V v; uint32_t b = uint32_t(j.get(t)->fields[base + std::to_string(a[0].i)]); float f; std::memcpy(&f, &b, 4); v.d = f; return v; }; };
    reg("android/view/MotionEvent", "getX", "(I)F", axis("x")); reg("android/view/MotionEvent", "getY", "(I)F", axis("y"));
    reg("android/view/MotionEvent", "getRawX", "()F", [](Jvm& j, uint64_t t, Args&) { V v; uint32_t b = uint32_t(j.get(t)->fields["x0"]); float f; std::memcpy(&f, &b, 4); v.d = f; return v; });
    reg("android/view/MotionEvent", "getRawY", "()F", [](Jvm& j, uint64_t t, Args&) { V v; uint32_t b = uint32_t(j.get(t)->fields["y0"]); float f; std::memcpy(&f, &b, 4); v.d = f; return v; });
    reg("android/view/MotionEvent", "getPressure", "(I)F", [](Jvm&, uint64_t, Args&) { V v; v.d = 1.0; return v; });
    reg("android/view/MotionEvent", "getSize", "(I)F", [](Jvm&, uint64_t, Args&) { V v; v.d = 0.1; return v; });
    reg("android/view/MotionEvent", "getToolType", "(I)I", [](Jvm& j, uint64_t t, Args&) { V v; auto it = j.get(t)->fields.find("tool"); v.i = it == j.get(t)->fields.end() ? 1 : it->second; return v; });   // finger unless the event says mouse (3)
    reg("android/view/MotionEvent", "getButtonState", "()I", field_i("buttons"));
    reg("android/view/MotionEvent", "getActionButton", "()I", field_i("action_button"));
    reg("android/view/MotionEvent", "getFlags", "()I", none);
    reg("android/view/MotionEvent", "getMetaState", "()I", field_i("meta"));
    reg("android/view/MotionEvent", "getAxisValue", "(I)F", [](Jvm& j, uint64_t t, Args& a) { V v; auto* o = j.get(t); auto it = o->fields.find("axis" + std::to_string(a[0].i)); uint32_t b = it == o->fields.end() ? 0 : uint32_t(it->second); float f; std::memcpy(&f, &b, 4); v.d = f; return v; });
    reg("android/view/MotionEvent", "getAxisValue", "(II)F", [](Jvm& j, uint64_t t, Args& a) { V v; auto* o = j.get(t); auto it = o->fields.find("axis" + std::to_string(a[0].i)); uint32_t b = it == o->fields.end() ? 0 : uint32_t(it->second); float f; std::memcpy(&f, &b, 4); v.d = f; return v; });
    // KeyEvent: what a physical keyboard sends (values live in the instance's fields)
    for (const char* cls : {"android/view/KeyEvent"}) {
        reg(cls, "getAction", "()I", field_i("action")); reg(cls, "getKeyCode", "()I", field_i("key")); reg(cls, "getScanCode", "()I", field_i("scan"));
        reg(cls, "getRepeatCount", "()I", field_i("repeat")); reg(cls, "getMetaState", "()I", field_i("meta")); reg(cls, "getModifiers", "()I", field_i("meta"));
        reg(cls, "getDeviceId", "()I", field_i("device")); reg(cls, "getSource", "()I", field_i("source")); reg(cls, "getEventTime", "()J", field_i("time")); reg(cls, "getDownTime", "()J", field_i("down"));
        reg(cls, "getFlags", "()I", none); reg(cls, "getUnicodeChar", "()I", field_i("unicode")); reg(cls, "getUnicodeChar", "(I)I", field_i("unicode"));
        reg(cls, "isShiftPressed", "()Z", [](Jvm& j, uint64_t t, Args&) { V v; v.i = (j.get(t)->fields["meta"] & 1) != 0; return v; });
        reg(cls, "isCtrlPressed", "()Z", [](Jvm& j, uint64_t t, Args&) { V v; v.i = (j.get(t)->fields["meta"] & 0x1000) != 0; return v; });
        reg(cls, "isAltPressed", "()Z", [](Jvm& j, uint64_t t, Args&) { V v; v.i = (j.get(t)->fields["meta"] & 2) != 0; return v; });
        reg(cls, "isCapsLockOn", "()Z", none); reg(cls, "isNumLockOn", "()Z", none); reg(cls, "isCanceled", "()Z", none); reg(cls, "isLongPress", "()Z", none);
        reg(cls, "getCharacters", "()Ljava/lang/String;", none);
    }
    // three input devices, as on a PC: a touchscreen (id 1), a keyboard (id 2) and a mouse (id 3)
    auto device_of = [](Jvm& j, int id) { uint64_t h = j.new_instance("android/view/InputDevice"); j.get(h)->fields["id"] = uint64_t(id); return h; };
    auto dev_id = [](Jvm& j, uint64_t t) { auto it = j.get(t)->fields.find("id"); return it == j.get(t)->fields.end() ? 1 : int(it->second); };
    reg("android/hardware/input/InputManager", "getInputDeviceIds", "()[I", [](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_int_array({1, 2, 3, 4}); return v; });
    reg("android/hardware/input/InputManager", "getInputDevice", "(I)Landroid/view/InputDevice;", [device_of](Jvm& j, uint64_t, Args& a) { V v; v.i = device_of(j, int(a[0].i)); return v; });
    reg("android/view/InputDevice", "getDevice", "(I)Landroid/view/InputDevice;", [device_of](Jvm& j, uint64_t, Args& a) { V v; v.i = device_of(j, int(a[0].i)); return v; });
    reg("android/view/InputDevice", "getDeviceIds", "()[I", [](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_int_array({1, 2, 3, 4}); return v; });
    for (const char* cls : {"android/view/InputEvent", "android/view/MotionEvent", "android/view/KeyEvent"})
        reg(cls, "getDevice", "()Landroid/view/InputDevice;", [device_of](Jvm& j, uint64_t t, Args&) { V v; auto it = j.get(t)->fields.find("device"); v.i = device_of(j, it == j.get(t)->fields.end() ? 1 : int(it->second)); return v; });
    reg("android/view/InputDevice", "getId", "()I", [dev_id](Jvm& j, uint64_t t, Args&) { V v; v.i = uint64_t(dev_id(j, t)); return v; });
    reg("android/view/InputDevice", "getSources", "()I", [dev_id](Jvm& j, uint64_t t, Args&) { V v; int id = dev_id(j, t); v.i = id == 2 ? 0x101 : id == 3 ? 0x2002 : id == 4 ? 0x1000611 : 0x1002; return v; });   // keyboard / mouse / game controller / touchscreen
    reg("android/view/InputDevice", "getName", "()Ljava/lang/String;", [dev_id](Jvm& j, uint64_t t, Args&) { int id = dev_id(j, t); V v; v.i = j.new_string(id == 2 ? "keyboard" : id == 3 ? "mouse" : id == 4 ? "Xbox 360 Controller" : "touchscreen"); return v; });
    reg("android/view/InputDevice", "getDescriptor", "()Ljava/lang/String;", [dev_id](Jvm& j, uint64_t t, Args&) { int id = dev_id(j, t); V v; v.i = j.new_string(id == 2 ? "keyboard-0" : id == 3 ? "mouse-0" : id == 4 ? "gamepad-0" : "touchscreen-0"); return v; });
    reg("android/view/InputDevice", "getKeyboardType", "()I", [dev_id](Jvm& j, uint64_t t, Args&) { V v; v.i = dev_id(j, t) == 2 ? 2 : 0; return v; });   // alphabetic
    reg("android/view/InputDevice", "isVirtual", "()Z", none);
    reg("android/view/InputDevice", "getVendorId", "()I", [dev_id](Jvm& j, uint64_t t, Args&) { V v; v.i = dev_id(j, t) == 4 ? 0x45e : 0; return v; });
    reg("android/view/InputDevice", "getProductId", "()I", [dev_id](Jvm& j, uint64_t t, Args&) { V v; v.i = dev_id(j, t) == 4 ? 0x28e : 0; return v; });
    reg("android/view/InputDevice", "getMotionRanges", "()Ljava/util/List;", obj("java/util/ArrayList"));
    reg("android/view/MotionEvent", "obtain", "(Landroid/view/MotionEvent;)Landroid/view/MotionEvent;", [](Jvm& j, uint64_t, Args& a) { V v; auto* src = j.get(a[0].i); v.i = j.new_instance("android/view/MotionEvent"); if (src) j.get(v.i)->fields = src->fields; return v; });
    reg("android/view/MotionEvent", "recycle", "()V", none);
    (void)mfloat;
    (void)data_dir; (void)yes; (void)string;
}

uint64_t new_key_event(Jvm& jvm, int action, int keycode, int scancode, int meta, int repeat, int unicode, int64_t down_time_ns, int64_t event_time_ns, bool gamepad) {
    uint64_t h = jvm.new_instance("android/view/KeyEvent"); auto* o = jvm.get(h);
    o->fields["action"] = uint64_t(action); o->fields["key"] = uint64_t(keycode); o->fields["scan"] = uint64_t(scancode); o->fields["meta"] = uint64_t(meta); o->fields["repeat"] = uint64_t(repeat);
    o->fields["unicode"] = uint64_t(unicode); o->fields["source"] = gamepad ? 0x1000611 : 0x101; /* game controller or keyboard */ o->fields["device"] = gamepad ? 4 : 2;
    o->fields["time"] = uint64_t(event_time_ns / 1000000); o->fields["down"] = uint64_t(down_time_ns / 1000000); return h;
}

uint64_t new_mouse_event(Jvm& jvm, int action, float x, float y, int buttons, int action_button, float vscroll, float hscroll, int64_t down_time_ns, int64_t event_time_ns) {
    uint64_t h = new_motion_event(jvm, action, {TouchPointer{0, x, y}}, down_time_ns, event_time_ns); auto* o = jvm.get(h);
    o->fields["source"] = 0x2002; /* SOURCE_MOUSE */ o->fields["device"] = 3; o->fields["tool"] = 3; /* TOOL_TYPE_MOUSE */ o->fields["buttons"] = uint64_t(buttons); o->fields["action_button"] = uint64_t(action_button);
    auto bits = [](float f) { uint32_t b; std::memcpy(&b, &f, 4); return uint64_t(b); }; o->fields["axis9"] = bits(vscroll); o->fields["axis10"] = bits(hscroll); return h;
}

uint64_t new_motion_event(Jvm& jvm, int action, const std::vector<TouchPointer>& pointers, int64_t down_time_ns, int64_t event_time_ns) {
    uint64_t h = jvm.new_instance("android/view/MotionEvent"); auto* o = jvm.get(h);
    o->fields["action"] = uint64_t(action); o->fields["count"] = pointers.size(); o->fields["source"] = 0x1002; /* SOURCE_TOUCHSCREEN */ o->fields["device"] = 1;
    o->fields["time"] = uint64_t(event_time_ns / 1000000); o->fields["down"] = uint64_t(down_time_ns / 1000000);
    for (size_t i = 0; i < pointers.size(); i++) {
        uint32_t bx, by; std::memcpy(&bx, &pointers[i].x, 4); std::memcpy(&by, &pointers[i].y, 4);
        o->fields["id" + std::to_string(i)] = uint64_t(pointers[i].id); o->fields["x" + std::to_string(i)] = bx; o->fields["y" + std::to_string(i)] = by; }
    return h;
}

}  // namespace gru
