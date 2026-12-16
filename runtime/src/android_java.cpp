// Stand-ins for the Android framework and Unity Java classes the engine calls into.
#include "gru/android_java.h"
#include <cstdio>
#include <fstream>
#include <deque>
#include <iterator>
#include <memory>

namespace gru {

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
    reg("android/content/Context", "getExternalFilesDir", "(Ljava/lang/String;)Ljava/io/File;", [](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("java/io/File"); j.get(v.i)->s = "/data/Data/files"; return v; });
    for (const char* n : {"getPath", "getAbsolutePath"}) reg("java/io/File", n, "()Ljava/lang/String;", [](Jvm& j, uint64_t thiz, Args&) { V v; v.i = j.new_string(j.get(thiz)->s); return v; });

    // UnityPlayer

    // Package, storage and environment
    const std::string apk_guest = "/data/app/base.apk";
    reg("android/content/Context", "getPackageCodePath", "()Ljava/lang/String;", string(apk_guest));
    reg("android/content/Context", "getPackageName", "()Ljava/lang/String;", string("com.example.game"));
    auto file = [](std::string path) { return [path](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("java/io/File"); j.get(v.i)->s = path; return v; }; };
    reg("android/content/Context", "getFilesDir", "()Ljava/io/File;", file("/data/Data/files"));
    reg("android/content/Context", "getObbDir", "()Ljava/io/File;", file("/data/Data/obb"));
    reg("android/content/Context", "getObbDirs", "()[Ljava/io/File;", [](Jvm& j, uint64_t, Args&) { V v; v.i = j.new_instance("[Ljava/io/File;"); auto* o = j.get(v.i); o->kind = Jvm::Object::Array; uint64_t f = j.new_instance("java/io/File"); j.get(f)->s = "/data/Data/obb"; o->items.push_back(f); return v; });
    reg("android/os/Environment", "getExternalStorageState", "()Ljava/lang/String;", string("mounted"));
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
    reg("android/view/Display", "getWidth", "()I", [](Jvm&, uint64_t, Args&) { V v; v.i = 540; return v; });
    reg("android/view/Display", "getHeight", "()I", [](Jvm&, uint64_t, Args&) { V v; v.i = 960; return v; });
    reg("android/view/Display", "getRealMetrics", "(Landroid/util/DisplayMetrics;)V", [](Jvm& j, uint64_t, Args& a) { auto* o = j.get(a[0].i); if (o) { o->fields["widthPixels"] = 540; o->fields["heightPixels"] = 960; o->fields["densityDpi"] = 320; } return V{}; });
    reg("android/view/Display", "getRefreshRate", "()F", [](Jvm&, uint64_t, Args&) { V v; v.d = 60.0; return v; });
    reg("android/content/res/Resources", "getIdentifier", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)I", none);
    reg("android/view/ContextThemeWrapper", "getResources", "()Landroid/content/res/Resources;", obj("android/content/res/Resources"));

    // ---- Java message loop: callbacks the engine registered (Handler, Runnable, Choreographer) run when the guest is idle
    struct Task { int64_t at; std::function<void()> fn; };
    auto tasks = std::make_shared<std::deque<Task>>();
    auto java_thread = std::make_shared<int>(-1);
    auto invoke_proxy = [&jvm, java_thread](uint64_t proxy, const char* method, const char* sig, std::vector<uint64_t> args) {
        auto* p = jvm.get(proxy); if (!p || !p->fields.count("ptr")) return;
        Machine& m = jvm.machine(); uint64_t fn = 0;
        for (auto& [k, v] : jvm.natives) if (k.rfind("bitter/jnibridge/JNIBridge.invoke", 0) == 0) fn = v;
        if (!fn) { std::fprintf(stderr, "[gru] JNIBridge.invoke is not registered\n"); return; }
        if (*java_thread < 0) *java_thread = m.create_parked_thread();
        uint64_t mo = jvm.new_instance("java/lang/reflect/Method"); auto* ic = jvm.get(p->fields["iface"]); jvm.get(mo)->s = (ic ? ic->s : std::string("?")) + "|" + method + "|" + sig;
        uint64_t arr = jvm.new_instance("[Ljava/lang/Object;"); auto* ao = jvm.get(arr); ao->kind = Jvm::Object::Array; ao->items = args;
        uint64_t cls = jvm.new_class("bitter/jnibridge/JNIBridge");
        m.call_on_thread(*java_thread, fn, {jvm.env(), cls, p->fields["ptr"], p->fields["iface"], mo, arr});
    };
    auto post = [tasks](int64_t delay_ns, std::function<void()> fn) { tasks->push_back({Machine::now_ns() + delay_ns, std::move(fn)}); };
    jvm.machine().idle_hook = [tasks]() -> int64_t {
        if (tasks->empty()) return -1;
        auto best = tasks->begin(); for (auto it = tasks->begin(); it != tasks->end(); ++it) if (it->at < best->at) best = it;
        int64_t now = Machine::now_ns(); if (best->at > now) return best->at - now;
        auto fn = std::move(best->fn); tasks->erase(best); fn(); return 0; };

    reg("bitter/jnibridge/JNIBridge", "newInterfaceProxy", "(J[Ljava/lang/Class;)Ljava/lang/Object;", [](Jvm& j, uint64_t, Args& a) {
        V v; v.i = j.new_instance("java/lang/reflect/Proxy"); auto* o = j.get(v.i); o->fields["ptr"] = a[0].i;
        auto* arr = j.get(a[1].i); if (arr && !arr->items.empty()) o->fields["iface"] = arr->items[0]; return v; });
    reg("java/lang/reflect/Method", "getName", "()Ljava/lang/String;", [](Jvm& j, uint64_t thiz, Args&) { V v; v.i = j.new_string(j.get(thiz)->s); return v; });
    reg("android/os/Handler", "<init>", "(Landroid/os/Looper;Landroid/os/Handler$Callback;)V", [](Jvm& j, uint64_t thiz, Args& a) { j.get(thiz)->fields["cb"] = a[1].i; return V{}; });
    reg("android/os/Handler", "obtainMessage", "(I)Landroid/os/Message;", [](Jvm& j, uint64_t thiz, Args& a) { V v; v.i = j.new_instance("android/os/Message"); auto* o = j.get(v.i); o->fields["target"] = thiz; o->fields["what"] = a[0].i; return v; });
    reg("android/os/Message", "sendToTarget", "()V", [&jvm, post, invoke_proxy](Jvm&, uint64_t thiz, Args&) {
        Jvm* jp = &jvm; post(0, [jp, invoke_proxy, thiz] { auto* msg = jp->get(thiz); if (!msg) return; auto* h = jp->get(msg->fields["target"]); if (h && h->fields.count("cb")) invoke_proxy(h->fields["cb"], "handleMessage", "(Landroid/os/Message;)Z", {thiz}); });
        return V{}; });
    reg("android/os/Handler", "post", "(Ljava/lang/Runnable;)Z", [post, invoke_proxy](Jvm&, uint64_t, Args& a) { uint64_t r = a[0].i; post(0, [invoke_proxy, r] { invoke_proxy(r, "run", "()V", {}); }); V v; v.i = 1; return v; });
    reg("android/os/Handler", "postDelayed", "(Ljava/lang/Runnable;J)Z", [post, invoke_proxy](Jvm&, uint64_t, Args& a) { uint64_t r = a[0].i; int64_t ms = int64_t(a[1].i); post(ms * 1000000, [invoke_proxy, r] { invoke_proxy(r, "run", "()V", {}); }); V v; v.i = 1; return v; });
    reg("android/view/Choreographer", "getInstance", "()Landroid/view/Choreographer;", obj("android/view/Choreographer"));
    reg("android/view/Choreographer", "postFrameCallback", "(Landroid/view/Choreographer$FrameCallback;)V", [post, invoke_proxy](Jvm& j, uint64_t, Args& a) {
        uint64_t cb = a[0].i; Jvm* jp = &j; post(16'000'000, [invoke_proxy, cb, jp] { (void)jp; invoke_proxy(cb, "doFrame", "(J)V", {}); }); return V{}; });
    reg("com/unity3d/player/UnityPlayer", "executeMainThreadJobs", "()V", none);
    reg("com/unity3d/player/UnityPlayer", "initializeGoogleAr", "()Z", none);
    reg("com/unity3d/player/UnityPlayer", "shouldSetGameState", "()Z", none);
    reg("com/unity3d/player/UnityPlayer", "kill", "()V", [](Jvm&, uint64_t, Args&) { std::fprintf(stderr, "[gru] the engine asked to quit (UnityPlayer.kill)\n"); return V{}; });
    (void)data_dir; (void)yes; (void)string;
}

}  // namespace gru
