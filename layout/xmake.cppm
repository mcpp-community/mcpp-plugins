// mcpp.layout.xmake -- the products of a build in the directories xmake writes
// them to: `build/<platform>/<architecture>/<mode>/<name>`.
//
// The engine places the files (`mcpp::place_products`, protocol 23): after a
// build that succeeded, by replacement, and `mcpp clean` removes them, `build/`
// being outside `target/`. This member states the directory and nothing else.
export module mcpp.layout.xmake;

import std;
import mcpp;

export namespace mcpp::layout::xmake {

// xmake's word for the platform: Windows with the GNU ABI is `mingw`, macOS is
// `macosx`, iOS `iphoneos`, Emscripten `wasm`, and Android a platform of its
// own; every other system has one name in both.
std::string platform(std::string_view os, std::string_view env) {
    if (env == "android") return "android";
    if (os == "windows" && env == "gnu") return "mingw";
    if (os == "emscripten") return "wasm";
    if (os == "macos") return "macosx";
    if (os == "ios") return "iphoneos";
    return std::string(os);
}

// xmake's word for the architecture on that platform.
std::string architecture(std::string_view arch, std::string_view os, std::string_view env) {
    if (os == "windows" && env != "gnu" && arch == "x86_64") return "x64";
    if (arch == "aarch64") return env == "android" ? "arm64-v8a" : "arm64";
    return std::string(arch);
}

// The directory of one build, relative to the project's root. The profile `dev`
// has xmake's name for it, `debug`; every other profile has its own.
std::string directory(std::string_view arch, std::string_view os, std::string_view env, std::string_view profile) {
    return std::format("build/{}/{}/{}", platform(os, env), architecture(arch, os, env),
                       profile == "dev" ? std::string_view("debug") : profile);
}

// What the feature `layout-xmake` does in a project without a `build.mcpp`; a
// project with one calls it there.
bool apply() {
    mcpp::place_products(directory(mcpp::target_arch(), mcpp::target_os(), mcpp::target_env(), mcpp::profile()).c_str());
    return true;
}

} // namespace mcpp::layout::xmake
