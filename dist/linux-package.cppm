// mcpp.dist.linux_package -- a staged program or library becomes a deb or an rpm.
//
// ONE MODULE FOR TWO FORMATS, BECAUSE THE TWO DIFFER ONLY IN THE WRITER.
// `dist-deb` and `dist-rpm` place the same files at the same paths; what a
// Debian package and an RPM package disagree about -- the archive layout, the
// control fields' spelling, the architecture's name -- is the packaging
// tool's business, not the member's. The tool is nfpm, which writes both from
// one description, so neither member depends on the host's `dpkg-deb` or
// `rpmbuild` and both run on every host the `xim:nfpm` payload exists for.
//
// TWO STAGED TREES, TWO STANDARD LAYOUTS. `mcpp pack` stages a program as one
// relocatable tree with its closure and launcher, and stages a library as the
// interface, headers, shared library and metadata a distribution's library
// package carries. The format is chosen from the staged package's own
// metadata, not an option: a program's tree goes under `/opt/<package>` with
// `/usr/bin/<package>`, a desktop entry and an icon; a library's tree goes to
// the distribution's library directories -- `/usr/lib/<multiarch>/` for a deb
// (`/usr/lib64/` for an rpm) with `pkgconfig` and `cps` beside the library,
// `/usr/include/` for headers, and `/usr/include/<name>/` for module
// interfaces -- with no launcher, desktop entry or icon, and none of the
// package's own metadata files installed. A distribution-style package needs
// a mapping from each staged library to the package that provides it on each
// distribution, which nothing here can know; the project states the packages
// it relies on in `options::depends` instead.
//
// EVERY FILE IS LISTED, WITH ITS MODE AND TIME STATED. nfpm's `tree` entry
// keeps each source file's mtime and permissions, and measured on nfpm
// 2.49.0 its top-level `mtime` does not reach a tree's files, so a package
// built from a re-staged tree differs byte for byte from the last one. The
// member therefore writes one entry per staged file with an explicit mode and
// `SOURCE_DATE_EPOCH` (or a fixed time), and the same tree gives the same
// package.

export module mcpp.dist.linux_package;

import std;
import mcpp;
import mcpp.plugins;
import mcpp.plugins.tool;

export namespace mcpp::dist::linux_package {

// ─── Options ───────────────────────────────────────────────────────────────

struct options {
    // The program or library target the package installs. Empty means the
    // package name.
    std::string target;

    // The package's own name. For a program it is also `/opt/<name>`,
    // `/usr/bin/<name>`, and the desktop entry's file name; for a library it
    // names the directory module interfaces install under `/usr/include/<name>/`.
    // Empty derives it from `[package] name`: lowercase, with every character
    // a Debian package name cannot carry replaced by `-`.
    std::string name;

    // Control fields. Each empty one comes from `[package]`.
    std::string version;      // default: `[package] version`
    std::string description;  // default: `[package] description`
    std::string maintainer;   // default: the first of `[package] authors`
    std::string license;      // default: `[package] license`
    std::string homepage;     // default: `[package] repo`

    // Packages the machine provides and the program needs, by the name the
    // target distribution gives them, such as `libgtk-4-1` for a deb or
    // `gtk4` for an rpm. The staged closure carries what it vendored; what it
    // left to the machine is listed in the staged `mcpp-package.json`.
    std::vector<std::string> depends;

    // The desktop entry. `desktop = false` installs none, for a program that
    // is not started from a desktop. A library package installs no desktop
    // entry or icon, so these fields apply only to a program.
    bool desktop = true;
    std::string app_name;                 // `Name=`; default: the package name
    std::vector<std::string> categories;  // default: `Utility`
    bool terminal = false;
    // A PNG or SVG. Empty installs no icon file and the entry names the
    // package, which a desktop resolves to its generic icon.
    std::string icon;

    // The install prefix of a program's staged tree. Empty means `/opt/<name>`.
    // A library package installs into the distribution's directory layout, so
    // this field applies only to a program.
    std::string prefix;

    // `nfpm`. Default: the `xim:nfpm` payload this feature declares.
    mcpp::plugins::tool::choice tool;

    // Where the produced package lands. Empty means
    // `<out_dir>/<name>_<version>_<arch>.deb` or
    // `<out_dir>/<name>-<version>-1.<arch>.rpm`.
    std::string output;
    std::string out_dir = std::string(mcpp::out_dir());
};

// What the member would submit, without submitting it: `generate()` is
// exactly `submit(plan_for())`, so a project-specific edit is an edit to the
// plan rather than a copy of this member.
struct plan {
    bool                     applies = false;
    std::string              reason;
    std::string              format;
    std::string              output;
    std::string              config;
    std::vector<std::string> argv;
    std::vector<std::string> inputs;
    explicit operator bool() const { return applies; }
};

// ─── Internals ─────────────────────────────────────────────────────────────

inline bool is_file(const std::string& p) {
    std::error_code ec;
    return !p.empty() && std::filesystem::is_regular_file(p, ec);
}

// Written only when the bytes differ, so an unchanged pack leaves the
// declared inputs' mtimes alone and the action stays up to date.
inline bool write_if_different(const std::filesystem::path& path, std::string_view bytes) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (std::ifstream in(path, std::ios::binary); in) {
        std::string old((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (old == bytes) return true;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

inline std::string text_or(const std::string& value, const char* fallback) {
    if (!value.empty()) return value;
    return (fallback && *fallback) ? std::string(fallback) : std::string();
}

inline std::string target_for(const options& opt) {
    return text_or(opt.target, mcpp::package_name());
}

// A Debian package name: lowercase letters, digits, `+`, `-`, `.`, starting
// with a letter or digit. RPM accepts every such name, so one rule serves both.
inline std::string package_name_for(const options& opt) {
    const std::string source = text_or(opt.name, mcpp::package_name());
    std::string name;
    for (char c : source) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u)) name += static_cast<char>(std::tolower(u));
        else if (c == '+' || c == '.' || c == '-') name += c;
        else name += '-';
    }
    while (!name.empty() && !std::isalnum(static_cast<unsigned char>(name.front()))) name.erase(0, 1);
    return name;
}

inline std::string maintainer_for(const options& opt) {
    if (!opt.maintainer.empty()) return opt.maintainer;
    if (const char* authors = mcpp::package_authors(); authors && *authors) {
        std::string first(authors);
        first = first.substr(0, first.find(';'));
        if (!first.empty()) return first;
    }
    return {};
}

// nfpm's architecture vocabulary is Go's; it renames for each format itself.
inline std::string nfpm_arch_for() {
    const std::string arch = mcpp::target_arch();
    if (arch == "x86_64") return "amd64";
    if (arch == "aarch64") return "arm64";
    return arch;
}

inline std::string file_arch_for(std::string_view format) {
    const std::string arch = mcpp::target_arch();
    if (format == "deb") return arch == "x86_64" ? "amd64" : arch == "aarch64" ? "arm64" : arch;
    return arch;
}

// A YAML double-quoted scalar.
inline std::string yaml_string(std::string_view value) {
    std::string out = "\"";
    for (char c : value) {
        if (c == '\\' || c == '"') out += '\\';
        if (c == '\n') { out += "\\n"; continue; }
        out += c;
    }
    return out + "\"";
}

// The time every file in the package carries: `SOURCE_DATE_EPOCH` when the
// build states one, otherwise a fixed time, so two packs of one tree agree.
inline std::string mtime_for() {
    long long seconds = 946684800;  // 2000-01-01T00:00:00Z
    if (const char* epoch = std::getenv("SOURCE_DATE_EPOCH"); epoch && *epoch) {
        long long parsed = 0;
        const std::string_view text(epoch);
        if (std::from_chars(text.data(), text.data() + text.size(), parsed).ec == std::errc{}) seconds = parsed;
    }
    const std::chrono::sys_seconds at{std::chrono::seconds{seconds}};
    return std::format("{:%Y-%m-%dT%H:%M:%SZ}", at);
}

inline const mcpp::plugins::tool::spec& nfpm_spec() {
    static const mcpp::plugins::tool::spec s{
        .who = "mcpp.dist.linux_package", .package = "nfpm",
        .programs = {"nfpm"}, .bin_dirs = {"", "bin"}, .option = "options::tool" };
    return s;
}

// The staged tree's launcher, which `/usr/bin/<name>` execs. `mcpp pack`
// names it after the program; under `--mode static` it is the program itself.
inline std::string launcher_in(const std::string& stage, const std::string& target) {
    for (auto candidate : {stage + "/" + target, stage + "/bin/" + target, stage + "/run.sh"})
        if (is_file(candidate)) return candidate;
    return {};
}

// What the staged tree says it is. A library package is recognised from
// `mcpp-package.json` (kind or mode is `library`), so the same build program
// packs a program and a library without a mode option.
struct staged_package {
    bool                           present = false;
    bool                           library = false;
    std::string                    leg;
    mcpp::plugins::package::info   info;
};

inline staged_package read_staged(const std::string& stage) {
    staged_package out;
    auto read = mcpp::plugins::package::read(stage);
    if (!read) return out;
    out.present = true;
    out.info    = std::move(*read);
    out.library = out.info.kind == "library" || out.info.mode == "library";
    if (!out.info.legs.empty()) out.leg = out.info.legs.front();
    return out;
}

// Debian's multiarch tuple for a target triple, which is also the directory
// under `/usr/lib`. The common GNU triples already agree; the mismatched ones
// (`i686`, `powerpc64le`, `arm`) are translated to the name Debian uses.
inline std::string debian_multiarch(std::string_view triple) {
    if (triple == "i686-linux-gnu" || triple == "i386-linux-gnu") return "i386-linux-gnu";
    if (triple == "arm-linux-gnueabihf" || triple == "armv7-linux-gnueabihf" || triple == "armv7a-linux-gnueabihf")
        return "arm-linux-gnueabihf";
    if (triple == "powerpc64le-linux-gnu") return "ppc64el-linux-gnu";
    return std::string(triple);
}

// Red Hat's library directory: 64-bit architectures carry libraries under
// `/usr/lib64`, 32-bit ones under `/usr/lib`.
inline std::string rpm_libdir(std::string_view triple) {
    const std::string_view arch = triple.substr(0, triple.find('-'));
    if (arch == "x86_64" || arch == "aarch64" || arch == "riscv64" || arch == "s390x"
        || arch == "loongarch64" || arch == "powerpc64le" || arch == "ppc64le")
        return "/usr/lib64";
    return "/usr/lib";
}

inline std::string library_libdir(std::string_view format, std::string_view triple) {
    if (format == "deb") return "/usr/lib/" + debian_multiarch(triple);
    return rpm_libdir(triple);
}

// Where one file of a staged library tree installs. `keep = false` with an
// empty `error` omits a package metadata file a distribution does not install;
// a non-empty `error` states a staged file the layout has no place for.
struct placement {
    bool        keep = false;
    std::string destination;
    std::string error;
};

inline bool is_license_name(std::string_view filename) {
    return filename == "LICENSE" || filename == "COPYING"
        || filename.starts_with("LICENSE.") || filename.starts_with("COPYING.");
}

inline placement place_library_file(std::string_view format, std::string_view relative,
                                    const std::string& leg, const std::string& name,
                                    const std::string& libdir) {
    if (relative == "mcpp.toml" || relative == "mcpp-package.json") return {};
    if (relative.starts_with("include/"))
        return {true, "/usr/include/" + std::string(relative.substr(8)), {}};
    if (relative.starts_with("interface/"))
        return {true, "/usr/include/" + name + "/" + std::string(relative.substr(10)), {}};
    if (relative.starts_with("lib/")) {
        std::string rest(relative.substr(4));
        const std::string prefix = leg + "/";
        if (!leg.empty() && rest.starts_with(prefix)) rest.erase(0, prefix.size());
        else {
            const auto slash = rest.find('/');
            if (slash == std::string::npos)
                return {false, {}, std::format("library file '{}' is not under lib/<triple>/", relative)};
            rest.erase(0, slash + 1);
        }
        const auto slash = rest.find('/');
        if (slash == std::string::npos) return {true, libdir + "/" + rest, {}};
        const std::string_view top = std::string_view(rest).substr(0, slash);
        if (top == "pkgconfig" || top == "cps") return {true, libdir + "/" + rest, {}};
        return {false, {}, std::format("the library staged '{}', which has no place in a distribution library layout",
                                       relative)};
    }
    // Root extras (README, LICENSE, project documentation): the license file
    // goes where each distribution looks for it, and the rest under the
    // distribution's documentation directory.
    const std::string_view base = std::string_view(relative).substr(relative.rfind('/') + 1);
    if (is_license_name(base)) {
        if (format == "deb") return {true, "/usr/share/doc/" + name + "/copyright", {}};
        return {true, "/usr/share/licenses/" + name + "/" + std::string(base), {}};
    }
    return {true, "/usr/share/doc/" + name + "/" + std::string(relative), {}};
}

inline std::string desktop_entry(const options& opt, const std::string& name) {
    std::string categories;
    if (opt.categories.empty()) categories = "Utility;";
    else for (auto const& c : opt.categories) categories += c + ";";
    const std::string comment = text_or(opt.description, mcpp::package_description());
    std::string text = "[Desktop Entry]\nType=Application\n";
    text += std::format("Name={}\n", opt.app_name.empty() ? name : opt.app_name);
    if (!comment.empty()) text += std::format("Comment={}\n", comment);
    text += std::format("Exec={}\n", name);
    text += std::format("Icon={}\n", name);
    text += std::format("Categories={}\n", categories);
    text += std::format("Terminal={}\n", opt.terminal ? "true" : "false");
    return text;
}

inline std::string read_text_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

inline void replace_all(std::string& text, std::string_view from, std::string_view to) {
    if (from.empty()) return;
    for (auto at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
        text.replace(at, from.size(), to);
}

// Whether a staged path is a package description (`.pc` or `.cps`) rather than
// a binary or a header. Those descriptions spell the staging tree's
// `lib/<triple>/` paths, which a distribution layout changes.
inline bool is_library_description(std::string_view relative) {
    return relative.find("/pkgconfig/") != std::string_view::npos
        || relative.find("/cps/") != std::string_view::npos;
}

// Rewrite a staged `.pc` or `.cps` for the installed library directory. The
// engine writes its descriptions relative to a tree whose library is at
// `lib/<triple>/`; Debian's multiarch directory has the same depth under
// `/usr` (`lib/<multiarch>/`), while Red Hat's `lib64/` does not. The prefix
// derivation and the library path are updated so `pkg-config` and CPS readers
// name the directory the package installs into.
inline std::string rewrite_library_description(std::string text, const std::string& leg,
                                               const std::string& libdir) {
    if (libdir == "/usr/lib/" + leg) return text;
    const std::string installed = libdir.starts_with("/usr/") ? libdir.substr(5) : libdir;
    const std::size_t slashes = static_cast<std::size_t>(std::count(libdir.begin(), libdir.end(), '/'));
    std::string up = "..";
    for (std::size_t i = 1; i < slashes; ++i) up += "/..";
    replace_all(text, "${pcfiledir}/../../..", "${pcfiledir}/" + up);
    replace_all(text, "lib/" + leg, installed);
    return text;
}

inline std::string file_entry(const std::string& src, const std::string& dst, std::string_view mode,
                              const std::string& mtime) {
    return std::format("  - src: {}\n    dst: {}\n    file_info: {{ mode: {}, mtime: {} }}\n",
                       yaml_string(src), yaml_string(dst), mode, yaml_string(mtime));
}

// ─── Plan ──────────────────────────────────────────────────────────────────

inline plan plan_for(std::string_view format, options opt = {}) {
    plan p;
    p.format = std::string(format);
    const std::string who = std::format("mcpp.dist.{}", format);

    const std::string requested = mcpp::pack_format();
    if (requested != format) {
        p.reason = requested.empty() ? "this build is not packaging"
                                     : std::format("--format {} was requested, not {}", requested, format);
        return p;
    }
    if (const std::string os = mcpp::target_os(); os != "linux") {
        std::cerr << std::format("{}: a {} package installs on Linux, and this build targets '{}'.\n"
                                 "  use: --format tar, or build for a Linux target",
                                 who, format, os.empty() ? "unknown" : os) << '\n';
        p.reason = "not a Linux target";
        return p;
    }
    const std::string stage = mcpp::pack_stage_dir();
    if (stage.empty()) {
        std::cerr << who << ": mcpp reported no staged tree.\n";
        p.reason = "no staged tree";
        return p;
    }
    const std::string target = target_for(opt);
    const std::string name = package_name_for(opt);
    if (target.empty() || name.empty()) {
        std::cerr << who << ": no package name. Set `options::target` and `options::name`.\n";
        p.reason = "no name";
        return p;
    }
    const std::string version = text_or(opt.version, mcpp::package_version());
    if (version.empty() || !std::isdigit(static_cast<unsigned char>(version.front()))) {
        std::cerr << std::format("{}: the package version '{}' does not start with a digit, which both formats "
                                 "require. Set `[package] version` or `options::version`.", who, version) << '\n';
        p.reason = "version";
        return p;
    }
    const std::string maintainer = maintainer_for(opt);
    if (maintainer.empty()) {
        std::cerr << who << ": no maintainer. Set `[package] authors` or `options::maintainer`; a deb requires "
                            "the field and a guessed one would publish someone else's name.\n";
        p.reason = "no maintainer";
        return p;
    }

    const staged_package package_info = read_staged(stage);
    const bool library = package_info.library;
    std::string leg;
    if (library) {
        if (package_info.info.legs.size() > 1) {
            std::cerr << std::format("{}: the library package in {} carries {} architectures ({}); a distribution "
                                     "library package is built for one architecture.\n"
                                     "  pack a single target leg, or use --pkg-format tar to ship a multi-leg archive.",
                                     who, stage, package_info.info.legs.size(), package_info.info.legs.front()) << '\n';
            p.reason = "several architectures";
            return p;
        }
        leg = !package_info.leg.empty() ? package_info.leg : std::string(mcpp::target());
        if (leg.empty()) {
            std::cerr << std::format("{}: the library package in {} states no target triple.\n", who, stage) << '\n';
            p.reason = "no target triple";
            return p;
        }
    }

    const auto found = mcpp::plugins::tool::resolve(nfpm_spec(), opt.tool);
    if (found.program.empty()) {
        if (!found.pending()) std::cerr << mcpp::plugins::tool::describe_missing(nfpm_spec(), found) << '\n';
        p.reason = found.pending() ? "nfpm requested" : "nfpm not found";
        return p;
    }

    std::string launcher;
    if (!library) {
        launcher = launcher_in(stage, target);
        if (launcher.empty()) {
            std::cerr << std::format("{0}: the staged tree at {1} carries no launcher for target '{2}'.\n"
                                     "  expected one of: {1}/{2}, {1}/bin/{2}, {1}/run.sh",
                                     who, stage, target) << '\n';
            p.reason = "no launcher in the staged tree";
            return p;
        }
    }
    const std::string prefix = opt.prefix.empty() ? "/opt/" + name : opt.prefix;
    const std::string libdir = library ? library_libdir(format, leg) : std::string();
    const std::string mtime = mtime_for();
    const auto work = std::filesystem::path(opt.out_dir) / "linux-package" / p.format;

    // The staged tree, one entry per file, in a stable order.
    std::vector<std::string> staged;
    std::error_code ec;
    for (auto const& entry : std::filesystem::recursive_directory_iterator(stage, ec)) {
        if (ec) break;
        if (entry.is_regular_file(ec) || entry.is_symlink(ec)) staged.push_back(entry.path().string());
    }
    std::ranges::sort(staged);
    if (staged.empty()) {
        std::cerr << std::format("{}: the staged tree at {} is empty", who, stage) << '\n';
        p.reason = "empty staged tree";
        return p;
    }

    std::string contents;
    bool wrote = true;
    for (auto const& file : staged) {
        const std::string relative = mcpp::plugins::names::relative_to(file, stage);
        std::string destination;
        if (library) {
            auto placed = place_library_file(format, relative, leg, name, libdir);
            if (!placed.error.empty()) {
                std::cerr << std::format("{}: {}\n", who, placed.error) << '\n';
                p.reason = "cannot place staged file";
                return p;
            }
            if (!placed.keep) continue;
            destination = std::move(placed.destination);
        } else {
            destination = prefix + "/" + relative;
        }
        std::string source = file;
        if (library && is_library_description(relative) && libdir != "/usr/lib/" + leg) {
            const auto adjusted = work / "library" / relative;
            wrote = wrote && write_if_different(adjusted,
                rewrite_library_description(read_text_file(file), leg, libdir));
            source = adjusted.string();
            p.inputs.push_back(source);
        }
        if (std::filesystem::is_symlink(file, ec)) {
            contents += std::format("  - src: {}\n    dst: {}\n    type: symlink\n",
                                    yaml_string(std::filesystem::read_symlink(file, ec).string()), yaml_string(destination));
            continue;
        }
        const auto perms = std::filesystem::status(file, ec).permissions();
        const bool executable = (perms & std::filesystem::perms::owner_exec) != std::filesystem::perms::none;
        const bool documentation = destination.starts_with("/usr/share/doc/")
                                || destination.starts_with("/usr/share/licenses/");
        contents += file_entry(source, destination, (!documentation && executable) ? "0755" : "0644", mtime);
    }

    const auto launcher_file = work / "launcher";
    if (!library) {
        const std::string launcher_rel = mcpp::plugins::names::relative_to(launcher, stage);
        wrote = write_if_different(launcher_file,
            std::format("#!/bin/sh\n# Generated by mcpp.dist.{}. Do not edit.\nexec {} \"$@\"\n",
                        format, yaml_string(prefix + "/" + launcher_rel)));
        contents += file_entry(launcher_file.string(), "/usr/bin/" + name, "0755", mtime);
        p.inputs.push_back(launcher_file.string());
    }

    if (!library && opt.desktop) {
        const auto desktop_file = work / (name + ".desktop");
        wrote = wrote && write_if_different(desktop_file, desktop_entry(opt, name));
        contents += file_entry(desktop_file.string(), "/usr/share/applications/" + name + ".desktop", "0644", mtime);
        p.inputs.push_back(desktop_file.string());
        if (!opt.icon.empty()) {
            std::string extension = std::filesystem::path(opt.icon).extension().string();
            for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (extension != ".png" && extension != ".svg") {
                const std::string message = std::format(
                    "{}: the icon {} is neither a .png nor an .svg, the two formats a desktop reads.", who, opt.icon);
                std::cerr << message << '\n';
                mcpp::warning(message.c_str());
                p.reason = "icon format";
                return p;
            }
            if (!is_file(opt.icon)) {
                std::cerr << std::format("{}: cannot read the icon {}", who, opt.icon) << '\n';
                p.reason = "icon unreadable";
                return p;
            }
            // An SVG scales; a PNG of unknown size belongs in the unsized location.
            const std::string destination = extension == ".svg"
                ? "/usr/share/icons/hicolor/scalable/apps/" + name + ".svg"
                : "/usr/share/pixmaps/" + name + ".png";
            contents += file_entry(std::filesystem::absolute(opt.icon, ec).string(), destination, "0644", mtime);
            p.inputs.push_back(opt.icon);
        }
    }

    std::string config = std::format(
        "# Generated by mcpp.dist.{}. Do not edit.\n"
        "name: {}\narch: {}\nplatform: linux\nversion: {}\nrelease: \"1\"\nmaintainer: {}\ndescription: {}\n",
        format, yaml_string(name), yaml_string(nfpm_arch_for()), yaml_string(version), yaml_string(maintainer),
        yaml_string(text_or(opt.description, mcpp::package_description())));
    if (const std::string license = text_or(opt.license, mcpp::package_license()); !license.empty())
        config += std::format("license: {}\n", yaml_string(license));
    if (const std::string homepage = text_or(opt.homepage, mcpp::package_repo()); !homepage.empty())
        config += std::format("homepage: {}\n", yaml_string(homepage));
    if (!opt.depends.empty()) {
        config += "depends:\n";
        for (auto const& dependency : opt.depends) config += std::format("  - {}\n", yaml_string(dependency));
    }
    config += std::format("mtime: {}\ncontents:\n", yaml_string(mtime)) + contents;

    const auto config_file = work / "nfpm.yaml";
    if (!(wrote && write_if_different(config_file, config))) {
        std::cerr << std::format("{}: cannot write the package description into {}", who, work.string()) << '\n';
        p.reason = "cannot write the package description";
        return p;
    }
    if (!library)
        std::filesystem::permissions(launcher_file,
            std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec,
            std::filesystem::perm_options::add, ec);

    p.output = !opt.output.empty() ? opt.output
             : (std::filesystem::path(opt.out_dir) /
                (format == "deb" ? std::format("{}_{}_{}.deb", name, version, file_arch_for(format))
                                 : std::format("{}-{}-1.{}.rpm", name, version, file_arch_for(format)))).string();
    p.config = config_file.string();
    p.argv = {found.program, "package", "--config", p.config, "--packager", p.format, "--target", p.output};
    if (library) p.inputs.push_back("${mcpp.stage_dir}");
    else p.inputs.push_back(std::format("${{mcpp.target_file:{}}}", target));
    p.inputs.push_back(p.config);
    p.applies = true;
    return p;
}

// ─── Submit ────────────────────────────────────────────────────────────────

inline bool submit(const plan& p) {
    if (!p.applies) return true;
    mcpp::action a;
    const std::string id = "mcpp.dist." + p.format;
    std::string description = p.format;
    for (char& c : description) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    a.id          = id.c_str();
    a.role        = "artifact";
    a.description = description.c_str();
    for (auto const& token : p.argv) a.arg(token.c_str());
    for (auto const& input : p.inputs) a.input(input.c_str());
    a.output(p.output.c_str());
    a.submit();
    return true;
}

// Declare unconditionally, submit conditionally: the declaration is what lets
// `mcpp pack --format` name the formats a graph provides.
inline bool generate(std::string_view format, options opt = {}) {
    mcpp::provides_pack_format(std::string(format).c_str());
    return submit(plan_for(format, std::move(opt)));
}

} // namespace mcpp::dist::linux_package
