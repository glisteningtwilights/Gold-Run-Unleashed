// Dev check: installs from an APK bundle into a scratch folder and prints the result. usage: launcher_core_check <bundle> <folder>
#include "installer.h"
#include "settings.h"
#include <cstdio>
using namespace gru_launcher;
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    Layout l{argv[2]}; std::string err;
    if (!install_game(l, argv[1], [](const std::string& s, double f) { std::printf("[%3.0f%%] %s\n", f * 100, s.c_str()); }, err)) { std::printf("install failed: %s\n", err.c_str()); return 1; }
    auto st = check_install(l); std::printf("installed=%d version=%s package=%s\n", st.installed, st.version.c_str(), st.package.c_str());
    Graphics g = load_graphics(l); g.aspect = Aspect::Tablet; std::string e2; save_graphics(l, g, e2);
    auto w = window_size(load_graphics(l)); std::printf("tablet window %dx%d\n", w.width, w.height);
    return st.installed ? 0 : 1;
}
