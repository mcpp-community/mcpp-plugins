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
// package's own metadata files installed. The staged package's declared
// files drive the layout: each file's `role` and `leg` in `mcpp-package.json`
// say where it installs, and an unlisted regular file is refused rather than
// placed by a path guess. The package's runtime lower bounds are translated
// into each distribution's package names when they are known (`glibc` to
// `libc6 (>= X)` or `glibc >= X`, `gcc-runtime` to `libstdc++6` or `libstdc++`
// without a version); a project supplements or replaces them with
// `options::depends` and can turn the automatic entries off with
// `options::runtime_depends = false`.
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
    // left to the machine is listed in the staged `mcpp-package.json`, and a
    // library package translates the runtime lower bounds it states into the
    // distribution's names. An entry here whose package name matches an
    // automatic one replaces it.
    std::vector<std::string> depends;

    // Whether a library package adds the runtime dependencies its staged
    // `mcpp-package.json` states (`glibc`, `gcc-runtime`) under the target
    // distribution's package names. False leaves only `options::depends`, for
    // a project that states the complete list itself.
    bool runtime_depends = true;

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

inline std::string triple_arch(std::string_view triple) {
    const auto dash = triple.find('-');
    return std::string(triple.substr(0, dash == std::string_view::npos ? triple.size() : dash));
}

// Debian's architecture name for a target triple. The common GNU names agree;
// `i686` is Debian's `i386`, `aarch64` its `arm64`, a hard-float ARM target
// its `armhf` and `powerpc64le` its `ppc64el`. The same name is written to the
// package control and its file name.
inline std::string debian_arch_for(std::string_view triple) {
    const std::string arch = triple_arch(triple);
    if (arch == "x86_64" || arch == "amd64") return "amd64";
    if (arch == "i386" || arch == "i486" || arch == "i586" || arch == "i686" || arch == "x86") return "i386";
    if (arch == "aarch64" || arch == "arm64") return "arm64";
    if (arch == "arm" || arch.starts_with("armv")) {
        if (triple.find("eabihf") != std::string_view::npos) return "armhf";
        if (triple.find("eabi") != std::string_view::npos) return "armel";
        return "arm";
    }
    if (arch == "powerpc64le" || arch == "ppc64le") return "ppc64el";
    if (arch == "powerpc64" || arch == "ppc64") return "ppc64";
    if (arch == "powerpc" || arch == "ppc") return "powerpc";
    if (arch == "loongarch64" || arch == "loong64") return "loong64";
    return arch;
}

// RPM's architecture name for a target triple, as the RPM header states it.
inline std::string rpm_arch_for(std::string_view triple) {
    const std::string arch = triple_arch(triple);
    if (arch == "x86_64" || arch == "amd64") return "x86_64";
    if (arch == "i386" || arch == "i486" || arch == "i586") return "i386";
    if (arch == "i686" || arch == "x86") return "i686";
    if (arch == "aarch64" || arch == "arm64") return "aarch64";
    if (arch == "powerpc64le" || arch == "ppc64le") return "ppc64le";
    if (arch == "powerpc64" || arch == "ppc64") return "ppc64";
    if (arch == "loongarch64" || arch == "loong64") return "loongarch64";
    if (arch == "arm" || arch.starts_with("armv")) {
        if (triple.find("eabihf") != std::string_view::npos) return "armv7hl";
        return arch == "arm" ? "armv7l" : arch;
    }
    return arch;
}

inline std::string package_arch_for(std::string_view format, std::string_view triple) {
    return format == "deb" ? debian_arch_for(triple) : rpm_arch_for(triple);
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
// packs a program and a library without a mode option. A tree with no
// `mcpp-package.json` is a program staged before the metadata existed; one
// whose document is present but unreadable is an error, not a program.
struct staged_package {
    bool                           present = false;
    bool                           library = false;
    std::string                    leg;
    std::string                    error;
    mcpp::plugins::package::info   info;
};

inline staged_package read_staged(const std::string& stage) {
    staged_package out;
    std::error_code ec;
    const auto metadata = std::filesystem::path(stage) / "mcpp-package.json";
    if (!std::filesystem::exists(metadata, ec)) {
        if (ec)
            out.error = std::format("{} cannot be read: {}", metadata.string(), ec.message());
        return out;
    }
    auto read = mcpp::plugins::package::read(stage);
    if (!read) {
        out.error = read.error();
        return out;
    }
    out.present = true;
    out.info    = std::move(*read);
    out.library = out.info.kind == "library" || out.info.mode == "library";
    if (!out.info.legs.empty()) out.leg = out.info.legs.front();
    return out;
}

// Debian's multiarch tuple for a target triple, which is also the directory
// under `/usr/lib`. The common GNU triples already agree; the mismatched ones
// (`i686`, `arm`) are translated to the name Debian uses. The tuple is not the
// architecture name: `ppc64el` is the architecture, and its tuple is
// `powerpc64le-linux-gnu`, which the triple already is (`dpkg-architecture
// -appc64el -qDEB_HOST_MULTIARCH`).
inline std::string debian_multiarch(std::string_view triple) {
    const std::string arch = triple_arch(triple);
    if (arch == "i386" || arch == "i486" || arch == "i586" || arch == "i686" || arch == "x86") {
        const auto dash = triple.find('-');
        return dash == std::string_view::npos ? std::string("i386-linux-gnu")
                                              : "i386" + std::string(triple.substr(dash));
    }
    if (arch == "arm" || arch.starts_with("armv")) {
        if (triple.find("eabihf") != std::string_view::npos) return "arm-linux-gnueabihf";
        if (triple.find("eabi") != std::string_view::npos) return "arm-linux-gnueabi";
    }
    if (triple == "ppc64le-linux-gnu") return "powerpc64le-linux-gnu";
    return std::string(triple);
}

// Red Hat's library directory: 64-bit architectures carry libraries under
// `/usr/lib64`, 32-bit ones under `/usr/lib`.
inline std::string rpm_libdir(std::string_view triple) {
    const std::string arch = triple_arch(triple);
    if (arch == "x86_64" || arch == "aarch64" || arch == "riscv64" || arch == "s390x"
        || arch == "loongarch64" || arch == "loong64" || arch == "powerpc64le" || arch == "ppc64le"
        || arch == "powerpc64" || arch == "ppc64")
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

inline bool valid_staged_path(std::string_view path) {
    if (path.empty() || path.front() == '/' || path.find('\\') != std::string_view::npos) return false;
    if (path.size() >= 2 && path[1] == ':') return false;
    std::size_t start = 0;
    while (true) {
        const auto slash = path.find('/', start);
        const auto part = path.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return true;
}

inline std::string basename_of(std::string_view relative) {
    const auto slash = relative.rfind('/');
    return std::string(relative.substr(slash == std::string_view::npos ? 0 : slash + 1));
}

// The default license names of SPEC-014 §4.5.1: LICENSE, LICENCE, COPYING and
// NOTICE, each with any suffix (`LICENSE.txt`, `COPYING.LESSER`).
inline bool is_license_name(std::string_view filename) {
    return filename.starts_with("LICENSE") || filename.starts_with("LICENCE")
        || filename.starts_with("COPYING") || filename.starts_with("NOTICE");
}

// A license file the engine stages under `share/licenses/<package>/` (SPEC-014
// §4.5.1), with the name it carries inside that directory; nothing for any
// other path. A file there is a license whatever its name, because
// `[package] license_files` may select `LEGAL/THIRD-PARTY.md`.
inline std::optional<std::string_view> staged_license_relative(std::string_view relative) {
    constexpr std::string_view prefix = "share/licenses/";
    if (!relative.starts_with(prefix)) return std::nullopt;
    auto rest = relative.substr(prefix.size());
    const auto slash = rest.find('/');
    if (slash == std::string_view::npos || slash == 0 || slash + 1 == rest.size()) return std::nullopt;
    return rest.substr(slash + 1);
}

// Whether a staged metadata-path file is a license file: either under the
// engine's `share/licenses/<package>/`, or a legacy root file named by the
// default license set.
inline bool is_staged_license(std::string_view relative) {
    return staged_license_relative(relative).has_value() || is_license_name(basename_of(relative));
}

// The path a license file keeps inside a distribution's license or copyright
// directory: its place below `share/licenses/<package>/`, or its own root
// path for the legacy names.
inline std::string_view license_relative(std::string_view relative) {
    if (auto r = staged_license_relative(relative)) return *r;
    return relative;
}

inline int license_priority(std::string_view relative) {
    const std::string base = basename_of(relative);
    if (base == "LICENSE") return 0;
    if (base == "LICENCE") return 1;
    if (base == "COPYING") return 2;
    if (base == "NOTICE") return 3;
    return 4;
}

struct library_layout {
    std::string format;
    std::string leg;
    std::string name;
    std::string libdir;
    // The one license file a deb copies to `/usr/share/doc/<name>/copyright`;
    // every other selected license file keeps its own path under the docs.
    std::string primary_license;
};

inline std::string library_metadata_destination(const library_layout& l, std::string_view relative) {
    if (is_staged_license(relative)) {
        const std::string_view rel = license_relative(relative);
        if (l.format == "deb")
            return relative == l.primary_license
                ? "/usr/share/doc/" + l.name + "/copyright"
                : "/usr/share/doc/" + l.name + "/" + std::string(rel);
        return "/usr/share/licenses/" + l.name + "/" + std::string(rel);
    }
    return "/usr/share/doc/" + l.name + "/" + std::string(relative);
}

inline placement place_library_file(const library_layout& l, const mcpp::plugins::package::file& f) {
    const std::string& relative = f.path;
    if (relative == "mcpp.toml" || relative == "mcpp-package.json") return {};
    if (!f.leg.empty() && f.leg != l.leg)
        return {false, {}, std::format("mcpp-package.json lists '{}' for leg '{}', and the package installs leg '{}'",
                                       relative, f.leg, l.leg)};
    if (f.role == "interface") {
        if (relative.starts_with("include/"))
            return {true, "/usr/include/" + relative.substr(8), {}};
        if (relative.starts_with("interface/"))
            return {true, "/usr/include/" + l.name + "/" + relative.substr(10), {}};
        return {false, {}, std::format("mcpp-package.json lists '{}' with role interface outside include/ or interface/",
                                       relative)};
    }
    if (f.role == "library") {
        if (!relative.starts_with("lib/"))
            return {false, {}, std::format("library file '{}' is not under lib/<leg>/", relative)};
        std::string rest(relative.substr(4));
        const std::string prefix = l.leg + "/";
        if (!rest.starts_with(prefix))
            return {false, {}, std::format("library file '{}' is not under lib/{}/", relative, l.leg)};
        rest.erase(0, prefix.size());
        if (rest.empty() || rest.find('/') != std::string::npos)
            return {false, {}, std::format("library file '{}' is not directly under lib/{}/", relative, l.leg)};
        return {true, l.libdir + "/" + rest, {}};
    }
    if (f.role == "metadata") {
        if (relative.starts_with("lib/")) {
            std::string rest(relative.substr(4));
            const std::string prefix = l.leg + "/";
            if (!rest.starts_with(prefix))
                return {false, {}, std::format("library metadata '{}' is not under lib/{}/", relative, l.leg)};
            rest.erase(0, prefix.size());
            if (rest.starts_with("pkgconfig/") || rest.starts_with("cps/"))
                return {true, l.libdir + "/" + rest, {}};
            return {false, {}, std::format("library metadata '{}' has no place in a distribution library layout",
                                           relative)};
        }
        if (relative.starts_with("include/") || relative.starts_with("interface/"))
            return {false, {}, std::format("mcpp-package.json lists '{}' with role metadata under an interface path",
                                           relative)};
        return {true, library_metadata_destination(l, relative), {}};
    }
    return {false, {}, std::format("mcpp-package.json lists '{}' with role '{}', which a distribution library layout "
                                   "does not install", relative, f.role.empty() ? std::string("(none)") : f.role)};
}

// The package metadata does not list symlinks (SPEC-014 §4.5), so the tree's
// symlinks are read from the filesystem and placed by the same path rules.
inline placement place_library_symlink(const library_layout& l, std::string_view relative) {
    if (!valid_staged_path(relative))
        return {false, {}, std::format("the staged tree carries '{}', which is not a normalised path inside the package",
                                       relative)};
    if (relative == "mcpp.toml" || relative == "mcpp-package.json") return {};
    if (relative.starts_with("lib/")) {
        std::string rest(relative.substr(4));
        const std::string prefix = l.leg + "/";
        if (!rest.starts_with(prefix))
            return {false, {}, std::format("symlink '{}' is not under lib/{}/", relative, l.leg)};
        rest.erase(0, prefix.size());
        if (rest.empty())
            return {false, {}, std::format("symlink '{}' has no place in a distribution library layout", relative)};
        if (rest.find('/') == std::string::npos || rest.starts_with("pkgconfig/") || rest.starts_with("cps/"))
            return {true, l.libdir + "/" + rest, {}};
        return {false, {}, std::format("symlink '{}' has no place in a distribution library layout", relative)};
    }
    if (relative.starts_with("include/"))
        return {true, "/usr/include/" + std::string(relative.substr(8)), {}};
    if (relative.starts_with("interface/"))
        return {true, "/usr/include/" + l.name + "/" + std::string(relative.substr(10)), {}};
    return {true, library_metadata_destination(l, relative), {}};
}

struct library_entry {
    std::string relative;
    std::string source;
    std::string destination;
    bool        symlink = false;
    std::string symlink_target;
};

// The files a library package installs, driven by the staged metadata's
// `files` roles and legs. A listed file missing from the tree, a listed
// symlink, a leg that is not the package's one, or a regular file the
// metadata does not list is refused rather than guessed at.
inline std::expected<std::vector<library_entry>, std::string>
library_entries_of(const std::string& stage, std::string_view format,
                   const mcpp::plugins::package::info& info, const std::string& leg,
                   const std::string& name, const std::string& libdir) {
    std::string primary_license;
    int primary_rank = 5;
    for (auto const& f : info.files) {
        if (f.role != "metadata" || !valid_staged_path(f.path)) continue;
        if (f.path.starts_with("lib/") || f.path.starts_with("include/") || f.path.starts_with("interface/")) continue;
        if (!is_staged_license(f.path)) continue;
        const int rank = license_priority(f.path);
        if (primary_license.empty() || rank < primary_rank || (rank == primary_rank && f.path < primary_license)) {
            primary_license = f.path;
            primary_rank = rank;
        }
    }
    const library_layout layout{std::string(format), leg, name, libdir, primary_license};
    std::set<std::string> listed;
    std::map<std::string, std::string> destinations;
    std::vector<library_entry> entries;
    auto add = [&](library_entry e) -> std::optional<std::string> {
        auto [it, inserted] = destinations.emplace(e.destination, e.relative);
        if (!inserted)
            return std::format("'{}' and '{}' both install to {}", it->second, e.relative, e.destination);
        entries.push_back(std::move(e));
        return std::nullopt;
    };

    for (auto const& f : info.files) {
        if (!valid_staged_path(f.path))
            return std::unexpected(std::format(
                "mcpp-package.json lists '{}', which is not a normalised path inside the package", f.path));
        if (!listed.insert(f.path).second)
            return std::unexpected(std::format("mcpp-package.json lists '{}' more than once", f.path));
        std::error_code ec;
        const auto full = std::filesystem::path(stage) / std::filesystem::path(f.path);
        const auto st = std::filesystem::symlink_status(full, ec);
        if (ec || !std::filesystem::exists(st))
            return std::unexpected(std::format("mcpp-package.json lists '{}', which the staged tree does not contain",
                                               f.path));
        if (std::filesystem::is_symlink(st))
            return std::unexpected(std::format("mcpp-package.json lists '{}' as a file, but it is a symbolic link",
                                               f.path));
        if (!std::filesystem::is_regular_file(st))
            return std::unexpected(std::format("mcpp-package.json lists '{}', which is not a regular file", f.path));
        auto placed = place_library_file(layout, f);
        if (!placed.error.empty()) return std::unexpected(placed.error);
        if (!placed.keep) continue;
        if (auto duplicate = add({f.path, full.string(), std::move(placed.destination), false, {}}))
            return std::unexpected(*duplicate);
    }

    std::vector<std::string> links;
    std::vector<std::string> tree_files;
    std::error_code walk_ec;
    const auto end = std::filesystem::recursive_directory_iterator();
    for (auto it = std::filesystem::recursive_directory_iterator(stage, walk_ec); !walk_ec && it != end;
         it.increment(walk_ec)) {
        const std::string relative = mcpp::plugins::names::relative_to(it->path().string(), stage);
        std::error_code entry_ec;
        if (it->is_symlink(entry_ec)) {
            links.push_back(relative);
            continue;
        }
        entry_ec.clear();
        if (it->is_regular_file(entry_ec)) tree_files.push_back(relative);
    }
    if (walk_ec)
        return std::unexpected(std::format("cannot walk the staged tree {}: {}", stage, walk_ec.message()));
    std::ranges::sort(links);
    for (auto const& relative : links) {
        if (relative == "mcpp.toml" || relative == "mcpp-package.json") continue;
        auto placed = place_library_symlink(layout, relative);
        if (!placed.error.empty()) return std::unexpected(placed.error);
        if (!placed.keep) continue;
        std::error_code ec;
        const auto source = std::filesystem::path(stage) / std::filesystem::path(relative);
        const auto target = std::filesystem::read_symlink(source, ec);
        if (ec) return std::unexpected(std::format("cannot read the symlink {}: {}", source.string(), ec.message()));
        if (auto duplicate = add({relative, source.string(), std::move(placed.destination), true, target.string()}))
            return std::unexpected(*duplicate);
    }
    for (auto const& relative : tree_files) {
        if (relative == "mcpp-package.json") continue;
        if (!listed.contains(relative))
            return std::unexpected(std::format("the staged tree carries '{}', which mcpp-package.json does not list",
                                               relative));
    }
    if (entries.empty())
        return std::unexpected(std::format("the library package in {} lists no installable file", stage));
    std::ranges::sort(entries, [](auto const& a, auto const& b) { return a.relative < b.relative; });
    return entries;
}

struct xim_dependency {
    std::string name;
    std::string version;
};

inline std::optional<xim_dependency> parse_xim_dependency(std::string_view dep) {
    if (!dep.starts_with("xim:")) return std::nullopt;
    dep.remove_prefix(4);
    const auto at = dep.find('@');
    if (at == std::string_view::npos || at == 0 || at + 1 >= dep.size()) return std::nullopt;
    xim_dependency d;
    d.name = std::string(dep.substr(0, at));
    auto version = dep.substr(at + 1);
    if (version.starts_with(">=")) version.remove_prefix(2);
    else if (version.starts_with("=") || version.starts_with(">")) version.remove_prefix(1);
    // A version the target's relation syntax can carry: the engine writes a
    // lower bound (`>=2.38`); a caret, tilde or wildcard has no equal there.
    if (version.empty() || !std::isdigit(static_cast<unsigned char>(version.front()))) return std::nullopt;
    d.version = std::string(version);
    return d;
}

inline std::optional<std::pair<std::string, std::string>>
map_xim_dependency(std::string_view format, const xim_dependency& d) {
    if (d.name == "glibc") {
        if (format == "deb") return std::pair{std::string("libc6"), std::format("libc6 (>= {})", d.version)};
        return std::pair{std::string("glibc"), std::format("glibc >= {}", d.version)};
    }
    // THE C++ RUNTIME IS NAMED, NOT VERSIONED. The engine states the builder's
    // GCC major as the bound (`xim:gcc-runtime@>=16`), which says what compiled
    // the library, not what it needs: the library measured in
    // tests/library-package-consumer needs only `GLIBCXX_3.4.32` (GCC 13.2's
    // libstdc++) and runs on a GCC 14 one, while a distribution's `libstdc++6`
    // is numbered by its own GCC, so `libstdc++6 (>= 16)` would refuse an
    // install on Debian 13 and Ubuntu 24.04. A project that knows its need
    // states it in `options::depends` (`libstdc++6 (>= 13.2)`), which replaces
    // this entry. glibc is different: its bound is the highest symbol version
    // the library references, which is exactly what `libc6 (>= X)` says.
    if (d.name == "gcc-runtime")
        return format == "deb" ? std::pair{std::string("libstdc++6"), std::string("libstdc++6")}
                               : std::pair{std::string("libstdc++"), std::string("libstdc++")};
    return std::nullopt;
}

inline std::string dependency_base(std::string_view dep) {
    const auto end = dep.find_first_of(" (<");
    return std::string(dep.substr(0, end));
}

inline std::vector<std::string> effective_depends(const options& opt, std::string_view format, bool library,
                                                  const mcpp::plugins::package::info& info,
                                                  const std::string& leg, const std::string& who) {
    std::vector<std::string> out = opt.depends;
    if (!library || !opt.runtime_depends) return out;
    std::set<std::string> bases;
    for (auto const& dependency : out) bases.insert(dependency_base(dependency));
    const auto it = info.deps.find(leg);
    if (it == info.deps.end()) return out;
    for (auto const& raw : it->second) {
        auto parsed = parse_xim_dependency(raw);
        if (!parsed) {
            const std::string message = std::format(
                "{}: the staged package states dependency '{}', which is not a xim dependency expression", who, raw);
            std::cerr << message << '\n';
            mcpp::warning(message.c_str());
            continue;
        }
        auto mapped = map_xim_dependency(format, *parsed);
        if (!mapped) {
            const std::string message = std::format(
                "{}: the staged package asks for runtime dependency '{}', which has no {} package mapping; add the "
                "distribution package name to options::depends", who, raw, format == "deb" ? "Debian" : "RPM");
            std::cerr << message << '\n';
            mcpp::warning(message.c_str());
            continue;
        }
        if (!bases.insert(mapped->first).second) continue;
        if (std::ranges::find(out, mapped->second) != out.end()) continue;
        out.push_back(mapped->second);
    }
    return out;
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
// `lib/<triple>/` and `interface/` paths, which a distribution layout changes.
inline bool is_library_description(std::string_view relative) {
    return relative.find("/pkgconfig/") != std::string_view::npos
        || relative.find("/cps/") != std::string_view::npos;
}

inline bool has_exact_line(std::string_view text, std::string_view wanted) {
    std::size_t start = 0;
    while (start <= text.size()) {
        const auto newline = text.find('\n', start);
        auto line = text.substr(start, newline == std::string_view::npos ? std::string_view::npos : newline - start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line == wanted) return true;
        if (newline == std::string_view::npos) break;
        start = newline + 1;
    }
    return false;
}

// Rewrite a staged `.pc` or `.cps` for the installed directories: `libdir`, and
// `/usr/include/<name>/` for the module interfaces. A `.cps` names the list of
// the package's module units, which lies beside the units and names each by its
// file name (mcpp 2026.12.31.1+), so the one path to it is what changes.
//
// THE SHAPES ARE A CONTRACT WITH THE ENGINE, CHECKED NOT ASSUMED. The engine
// writes a `.pc` with the lines `prefix=${pcfiledir}/../../..` and
// `libdir=${prefix}/lib/<triple>`, and a `.cps` whose paths begin
// `@prefix@/lib/<triple>`. A description that carries neither shape is refused
// instead of being installed with paths still naming the staging layout.
inline std::expected<std::string, std::string>
rewrite_library_description(std::string text, std::string_view relative, const std::string& leg,
                            const std::string& name, const std::string& libdir) {
    const std::string staged_lib = "lib/" + leg;
    const bool pc = relative.ends_with(".pc");
    const bool cps = relative.ends_with(".cps");
    if (!pc && !cps)
        return std::unexpected(std::format("the library description '{}' is neither a .pc nor a .cps", relative));
    if (pc) {
        if (!has_exact_line(text, "prefix=${pcfiledir}/../../.."))
            return std::unexpected(std::format(
                "{} does not carry the staged line 'prefix=${{pcfiledir}}/../../..', so its installed prefix cannot "
                "be rewritten", relative));
        if (!has_exact_line(text, "libdir=${prefix}/" + staged_lib))
            return std::unexpected(std::format(
                "{} does not carry the staged line 'libdir=${{prefix}}/{}', so its installed library directory "
                "cannot be rewritten", relative, staged_lib));
    } else if (text.find("@prefix@/" + staged_lib) == std::string::npos) {
        return std::unexpected(std::format(
            "{} does not carry the staged path '@prefix@/{}', so its installed library directory cannot be rewritten",
            relative, staged_lib));
    }
    if (cps) replace_all(text, "@prefix@/interface/", "@prefix@/include/" + name + "/");
    if (libdir == "/usr/lib/" + leg) return text;
    const std::string installed = libdir.starts_with("/usr/") ? libdir.substr(5) : libdir;
    const std::size_t slashes = static_cast<std::size_t>(std::count(libdir.begin(), libdir.end(), '/'));
    std::string up = "..";
    for (std::size_t i = 1; i < slashes; ++i) up += "/..";
    if (pc) {
        replace_all(text, "prefix=${pcfiledir}/../../..", "prefix=${pcfiledir}/" + up);
        replace_all(text, "libdir=${prefix}/" + staged_lib, "libdir=${prefix}/" + installed);
    } else {
        replace_all(text, "@prefix@/" + staged_lib, "@prefix@/" + installed);
    }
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
    if (!package_info.error.empty()) {
        std::cerr << std::format("{}: cannot read the staged package metadata: {}\n", who, package_info.error);
        p.reason = "staged package metadata unreadable";
        return p;
    }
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
    std::string arch_triple = library ? leg : std::string(mcpp::target());
    if (arch_triple.empty()) arch_triple = mcpp::target_arch();
    const std::string package_arch = package_arch_for(format, arch_triple);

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

    // The staged tree, one entry per installable file, in a stable order.
    std::vector<library_entry> entries;
    std::error_code ec;
    if (library) {
        auto built = library_entries_of(stage, format, package_info.info, leg, name, libdir);
        if (!built) {
            std::cerr << std::format("{}: {}\n", who, built.error()) << '\n';
            p.reason = "cannot place staged file";
            return p;
        }
        entries = std::move(*built);
    } else {
        std::vector<std::string> staged;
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
        for (auto const& file : staged) {
            library_entry entry;
            entry.relative = mcpp::plugins::names::relative_to(file, stage);
            entry.source = file;
            entry.destination = prefix + "/" + entry.relative;
            if (std::filesystem::is_symlink(file, ec)) {
                entry.symlink = true;
                entry.symlink_target = std::filesystem::read_symlink(file, ec).string();
                if (ec) {
                    std::cerr << std::format("{}: cannot read the symlink {}: {}\n", who, file, ec.message()) << '\n';
                    p.reason = "cannot read staged symlink";
                    return p;
                }
            }
            entries.push_back(std::move(entry));
        }
    }

    std::string contents;
    bool wrote = true;
    for (auto const& entry : entries) {
        if (entry.symlink) {
            contents += std::format("  - src: {}\n    dst: {}\n    type: symlink\n",
                                    yaml_string(entry.symlink_target), yaml_string(entry.destination));
            continue;
        }
        std::string source = entry.source;
        if (library && is_library_description(entry.relative)) {
            const auto staged = read_text_file(entry.source);
            auto rewritten = rewrite_library_description(staged, entry.relative, leg, name, libdir);
            if (!rewritten) {
                std::cerr << std::format("{}: {}\n", who, rewritten.error()) << '\n';
                p.reason = "unrecognized library description";
                return p;
            }
            if (*rewritten != staged) {
                const auto adjusted = work / "library" / entry.relative;
                wrote = wrote && write_if_different(adjusted, *rewritten);
                source = adjusted.string();
                p.inputs.push_back(source);
            }
        }
        const auto perms = std::filesystem::status(entry.source, ec).permissions();
        const bool executable = (perms & std::filesystem::perms::owner_exec) != std::filesystem::perms::none;
        const bool documentation = entry.destination.starts_with("/usr/share/doc/")
                                || entry.destination.starts_with("/usr/share/licenses/");
        contents += file_entry(source, entry.destination, (!documentation && executable) ? "0755" : "0644", mtime);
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

    const std::vector<std::string> depends =
        effective_depends(opt, format, library, package_info.info, leg, who);
    std::string config = std::format(
        "# Generated by mcpp.dist.{}. Do not edit.\n"
        "name: {}\narch: {}\nplatform: linux\nversion: {}\nrelease: \"1\"\nmaintainer: {}\ndescription: {}\n",
        format, yaml_string(name), yaml_string(package_arch), yaml_string(version), yaml_string(maintainer),
        yaml_string(text_or(opt.description, mcpp::package_description())));
    if (const std::string license = text_or(opt.license, mcpp::package_license()); !license.empty())
        config += std::format("license: {}\n", yaml_string(license));
    if (const std::string homepage = text_or(opt.homepage, mcpp::package_repo()); !homepage.empty())
        config += std::format("homepage: {}\n", yaml_string(homepage));
    if (!depends.empty()) {
        config += "depends:\n";
        for (auto const& dependency : depends) config += std::format("  - {}\n", yaml_string(dependency));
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
                (format == "deb" ? std::format("{}_{}_{}.deb", name, version, package_arch)
                                 : std::format("{}-{}-1.{}.rpm", name, version, package_arch))).string();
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
