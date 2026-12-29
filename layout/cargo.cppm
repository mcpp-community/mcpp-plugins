// mcpp.layout.cargo -- the products of a build in the directories Cargo writes
// them to: `target/debug/<name>` and `target/release/<name>`, and
// `target/<target>/debug/<name>` for a target other than this machine.
//
// The engine places the files (`mcpp::place_products`, protocol 23): after a
// build that succeeded, by replacement, and `mcpp clean` removes them. This
// member states the directory and nothing else; the engine's own path,
// `target/<target>/<profile>/bin/`, stays.
export module mcpp.layout.cargo;

import std;
import mcpp;

export namespace mcpp::layout::cargo {

// The directory of one build, relative to the project's root. The profile `dev`
// has Cargo's name for it, `debug`; every other profile has its own.
std::string directory(std::string_view target, std::string_view host, std::string_view profile) {
    std::string dir = "target/";
    if (!target.empty() && target != host) dir += std::string(target) + "/";
    return dir + std::string(profile == "dev" ? "debug" : profile);
}

// What the feature `layout-cargo` does in a project without a `build.mcpp`; a
// project with one calls it there.
bool apply() {
    mcpp::place_products(directory(mcpp::target(), mcpp::host(), mcpp::profile()).c_str());
    return true;
}

} // namespace mcpp::layout::cargo
