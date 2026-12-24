// mcpp.rules.amc -- the AMC interface compiler as an mcpp rule plugin.
//
// AMC turns a C++ (or Rust) interface surface into ABIX IR: one `.abix`
// artifact that records layout, signatures and the linker symbol of every
// declaration in the surface. From that artifact `amc generate` projects the
// surface into C++ headers and modules, Rust, Zig, Lua or WASM bindings.
//
// The rule makes that path part of `mcpp build` without copying AMC's rules
// into every project:
//
//   [build-dependencies.mcpp]
//   plugins = { version = "...", features = ["rules-amc"] }
//
//   import mcpp;
//   import mcpp.rules.amc;
//   int main() {
//       mcpp::rules::amc::options o;
//       o.input.files   = { "include/math_api.hpp" };
//       o.input.symbols = { "math::add", "math::Point" };
//       o.projections   = { { .language = "rust" } };
//       return mcpp::rules::amc::configure(o) ? 0 : 1;
//   }
//
// Three shapes are available, each a composition of the one below it:
//
//   configure(options)          plan + submit
//   make_plan(options)          the edges as data, for a caller that edits them
//   submit(plan)                the edges as mcpp actions
//
// `make_plan` writes nothing and reads only declared inputs. `configure` is
// what a build.mcpp usually calls. An existing `.abic.toml` can be used as-is
// (`options::manifest`); otherwise the plugin emits a managed manifest as a
// build edge, so planning never constructs files while `build.mcpp` runs.
//
// The plugin is a *tool*: it declares `amc build` / `amc generate` /
// `amc verify` edges and lets mcpp schedule them. It never links AMC, so a
// project needs only the `amc` executable and its providers.

export module mcpp.rules.amc;

import std;
import mcpp;
import mcpp.plugins;
import mcpp.plugins.tool;

export namespace mcpp::rules::amc {

// The interface surface AMC imports in managed mode. Every name is a contract:
// AMC fails when one does not resolve, rather than shipping a smaller artifact.
struct surface {
    std::string language = "cpp";            // "cpp" or "rust"
    std::vector<std::string> files;          // package-relative or absolute
    std::vector<std::string> symbols;        // types and functions to project
    std::vector<std::string> flags;          // AMC frontend flags
    std::vector<std::string> include_dirs;   // appended as -I<dir>
    std::string standard = "c++23";          // emitted as -std=<value> when no -std= is in `flags`
    std::string triple;                      // empty: the mcpp target triple
};

// One `amc generate` edge. `language` is cpp, rust, zig or lua.
struct projection {
    std::string language;
    std::string artifact;               // an entry of options::artifacts; empty: the first
    std::string directory;              // empty: <out_dir>/amc/<artifact-stem>/<language>
    std::vector<std::string> args;      // extra amc generate arguments
    std::vector<std::string> outputs;   // empty: derived from `language`
    // C++ projection: expose `amc_generated.cppm` as a module a consumer can
    // import. Off by default, because a header-only consumer need not depend
    // on the ABIX modules the generated interface re-exports. When set, the
    // consumer sets `modules = true` and depends on the ABIX packages.
    bool expose_module = false;
    std::string module_name;            // empty: skl.amc.generated.<package>
    // Modules the generated interface imports. AMC's C++ module projection
    // always re-exports model/metadata/runtime; add "skl.abix.std" when the
    // surface uses strings or spans, or "skl.abix.interface" / "skl.mics"
    // when it declares interfaces. The engine checks this list against the
    // compiler's P1689 scan, so it must be exactly what the projection emits.
    std::vector<std::string> module_imports = {
        "skl.abix.model", "skl.abix.metadata", "skl.abix.runtime",
    };
    // Place this projection's files beside the program (`mcpp::deploy`).
    // Empty: leave them under the output directory.
    std::string deploy_to;
    // WASM TypeScript helper: type-check `amc_wasm.d.ts` with `tsc` when the
    // TypeScript tool is active (feature `rules-amc-wasm-ts` or an explicit
    // `options::typescript`). Set false to generate without the check.
    bool typecheck_typescript = true;
};

struct options {
    // Tool and environment. The official source is the `xim:amc` payload
    // this rule declares; a build program may name a program, `$AMC` may name
    // one, and a manually installed `amc` on PATH is used when no payload is
    // installed. `options::tool` = `mcpp::plugins::tool::on_path()` also works.
    mcpp::plugins::tool::choice tool;
    mcpp::plugins::tool::choice typescript;   // tsc for WASM TypeScript checks
    std::string providers;   // AMC_PROVIDERS_FILE; empty: beside the tool
    std::vector<std::pair<std::string, std::string>> environment;

    // Contract source. `manifest` selects full-manifest mode: the file is used
    // as written and `input` is ignored.
    std::string manifest;
    surface input;

    // Managed mode. `package_name`/`package_version` default to the package
    // being built (MCPP_PKG_NAME/MCPP_PKG_VERSION).
    std::string package_name;
    std::string package_version;
    std::string artifact;   // export output; default <package>.abix

    // Where `amc build` writes. Each export output is relative to this
    // directory, exactly as `.abic.toml` states it.
    std::string build_dir;   // default <out_dir>/abix
    bool cache = true;
    std::string cache_dir;   // default <out_dir>/amc-cache

    // Edges. `artifacts` overrides the exports parsed from a full manifest;
    // `inputs` adds files (transitive headers) the action must watch.
    std::vector<std::string> artifacts;
    std::vector<std::string> inputs;
    std::vector<std::string> dependencies;   // amc build --deps
    std::vector<std::string> args;           // extra amc build arguments

    // Projections and verification.
    std::vector<projection> projections;
    std::string projection_dir;     // default <out_dir>/amc
    std::string verify;             // frozen .abix; empty: no check edge
    std::string verify_artifact;    // which artifact to verify; empty: the first
    std::vector<std::string> verify_args;   // extra amc verify arguments
    bool verify_blocking = false;   // gate compilation on the check

    // Optional `amc metadata` edge. Empty `metadata_output` derives
    // <out_dir>/amc/<artifact-stem>/metadata.abixmeta when enabled.
    bool metadata = false;
    std::string metadata_artifact;  // empty: the first artifact
    std::string metadata_output;    // empty: derived from the artifact name
    std::vector<std::string> metadata_args;

    // Watch the headers the interface files include, transitively. AMC reads
    // them through Clang; without this an edited transitive header would not
    // re-run the edge. Turn it off when a header is generated by another edge.
    bool scan_includes = true;
    // Watch C++ module interfaces imported by `.cppm` inputs. A module named
    // by an `import` line is resolved against the other declared interface
    // files and then against the include directories (`<last-segment>.cppm`,
    // `<name/path>.cppm` and `.ixx`/`.cxxm` variants). Turn it off when the
    // imported interface is generated by another action.
    bool scan_modules = true;
};

// One declarative build edge. Kept as data so a caller can add, remove or
// rewrite an edge before submitting the plan.
struct plan_edge {
    std::string id;
    std::string role;   // "source" or "check"
    std::string description;
    std::vector<std::string> command;
    std::vector<std::string> inputs;
    std::vector<std::string> outputs;
    std::vector<std::pair<std::string, std::string>> env;
    bool blocking = false;
    std::string provides;   // module name for a generated `.cppm` output
    std::vector<std::string> imports;   // modules a generated `.cppm` imports
};

struct projection_result {
    std::string language;
    std::string directory;
    std::vector<std::string> files;   // absolute
    std::string deploy_to;
};

struct plan {
    std::string tool;
    std::string tool_source;   // choice, env, override, payload, path or pending
    bool pending = false;      // `xim:amc` was requested; the build will re-plan
    std::string manifest;
    std::string build_dir;
    std::string cache_dir;
    std::vector<std::string> artifacts;   // absolute
    std::vector<projection_result> projections;
    std::vector<plan_edge> edges;
};

// Plan without writing anything. An empty optional carries the reason.
std::optional<plan> make_plan(const options &o, std::string &error);

// Submit every edge of a plan as an mcpp action.
void submit(const plan &p);

// make_plan + submit. Prints the reason and returns false on a planning error.
bool configure(const options &o);

namespace detail {

namespace fs = std::filesystem;

inline std::string text(const fs::path &p) { return p.generic_string(); }

inline fs::path absolute_from(const fs::path &root, const std::string &value) {
    fs::path p(value);
    return p.is_absolute() ? p : root / p;
}

// One spelling per file: a manifest may write `include/../include/x.hpp` and a
// scan resolves the canonical path, and both are the same input.
inline fs::path normalized(const fs::path &p) {
    std::error_code ec;
    const fs::path canonical = fs::weakly_canonical(p, ec);
    return ec ? p.lexically_normal() : canonical;
}

inline bool regular_file(const fs::path &p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

inline std::string read_file(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

inline std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

inline bool starts_with(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

inline std::string sanitized(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (char c : value)
        out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
    return out.empty() ? "amc" : out;
}

// AMC's C++ backend spells the generated module's package segment this way:
// non-identifiers become `_`, and a leading digit gets the `p_` prefix. A
// module name is derived from the package in the artifact, not from the
// artifact file name, so a full manifest's `[package] name` is read below.
inline std::string package_namespace(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (char c : value)
        out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
    if (out.empty()) out = "package";
    if (!(std::isalpha(static_cast<unsigned char>(out[0])) || out[0] == '_')) out = "p_" + out;
    return out;
}

inline std::string toml_quote(const std::string &value) {
    std::string out = "\"";
    for (char c : value) {
        if (c == '\\' || c == '"') out += '\\';
        out += c;
    }
    out += '"';
    return out;
}

inline std::string toml_array(const std::vector<std::string> &items) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i) out += ", ";
        out += toml_quote(items[i]);
    }
    out += "]";
    return out;
}

// ── a tiny reader for the two `.abic.toml` fields a planner needs ─────────
//
// The planner must name the action's inputs and outputs before `amc build`
// runs. It reads only `[[import]].files` and `[[export]].output`; everything
// else in the manifest stays AMC's business. This is deliberately not a TOML
// library: an unknown or malformed field is left to AMC's own reader, which
// reports it with the file and line.

inline std::string strip_comment(const std::string &line) {
    std::string out;
    char quote = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (quote) {
            out += c;
            if (c == '\\' && quote == '"' && i + 1 < line.size())
                out += line[++i];
            else if (c == quote)
                quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
            out += c;
            continue;
        }
        if (c == '#') break;
        out += c;
    }
    return out;
}

inline std::string string_at(const std::string &text, std::size_t start) {
    if (start >= text.size()) return {};
    const char quote = text[start];
    if (quote != '"' && quote != '\'') return {};
    std::string out;
    for (std::size_t i = start + 1; i < text.size(); ++i) {
        char c = text[i];
        if (c == quote) return out;
        if (c == '\\' && quote == '"' && i + 1 < text.size()) {
            char next = text[++i];
            out += next == 'n' ? '\n' : next == 't' ? '\t' : next;
            continue;
        }
        out += c;
    }
    return out;
}

inline std::vector<std::string> array_at(const std::string &text) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i < text.size() && text[i] != '[')
        ++i;
    if (i == text.size()) return out;
    ++i;
    while (i < text.size()) {
        while (i < text.size() && (std::isspace(static_cast<unsigned char>(text[i])) || text[i] == ','))
            ++i;
        if (i >= text.size() || text[i] == ']') break;
        if (text[i] == '"' || text[i] == '\'') {
            out.push_back(string_at(text, i));
            std::size_t j = i + 1;
            const char quote = text[i];
            while (j < text.size()) {
                if (text[j] == '\\' && quote == '"')
                    j += 2;
                else if (text[j] == quote) {
                    ++j;
                    break;
                } else
                    ++j;
            }
            i = j;
            continue;
        }
        std::size_t j = i;
        while (j < text.size() && text[j] != ',' && text[j] != ']')
            ++j;
        out.push_back(trim(text.substr(i, j - i)));
        i = j;
    }
    return out;
}

struct manifest_facts {
    std::string package_name;
    std::vector<std::string> files;
    std::vector<std::string> outputs;
    std::vector<std::string> flags;
};

inline manifest_facts inspect_manifest(const fs::path &path) {
    manifest_facts facts;
    std::istringstream stream(read_file(path));
    std::string section;
    std::string pending;
    bool collecting_files = false;
    std::string line;
    while (std::getline(stream, line)) {
        line = strip_comment(line);
        const std::string stripped = trim(line);
        if (stripped.empty()) continue;

        if (!collecting_files) {
            if (starts_with(stripped, "[[")) {
                const auto end = stripped.find("]]");
                section = end == std::string::npos ? std::string{} : stripped.substr(2, end - 2);
                continue;
            }
            if (stripped[0] == '[') {
                const auto end = stripped.find(']');
                section = end == std::string::npos ? std::string{} : stripped.substr(1, end - 1);
                continue;
            }
        } else {
            // An array that spans lines: the closing bracket is a line of its
            // own, so it has no `=` for the key/value split below.
            pending += "\n" + stripped;
            if (stripped.find(']') != std::string::npos) {
                for (auto &file : array_at(pending))
                    facts.files.push_back(file);
                pending.clear();
                collecting_files = false;
            }
            continue;
        }

        const auto equals = stripped.find('=');
        if (equals == std::string::npos) continue;
        const std::string key = trim(stripped.substr(0, equals));
        std::string value = trim(stripped.substr(equals + 1));

        if (section == "package" && key == "name") {
            const auto quote = value.find_first_of("\"'");
            if (quote != std::string::npos) facts.package_name = string_at(value, quote);
            continue;
        }
        if (section == "import" && key == "files") {
            pending = value;
            collecting_files = value.find(']') == std::string::npos;
            if (!collecting_files) {
                for (auto &file : array_at(pending))
                    facts.files.push_back(file);
                pending.clear();
            }
            continue;
        }
        if (section == "import" && key == "flags") {
            for (auto &flag : array_at(value))
                facts.flags.push_back(flag);
            continue;
        }
        if (section == "export" && key == "output") {
            const auto quote = value.find_first_of("\"'");
            if (quote != std::string::npos) facts.outputs.push_back(string_at(value, quote));
        }
    }
    return facts;
}

// ── transitive headers ───────────────────────────────────────────────────
//
// An action's re-run set is fixed when `build.mcpp` runs, and AMC learns its
// include graph from Clang at build time. Scanning the quoted and angle
// includes the interface files name, inside the directories the surface
// declares, is the conservative half: a header found here re-runs the edge,
// and one that is not found is left to AMC's own diagnostics.

inline std::vector<fs::path> include_dirs_from(const std::vector<std::string> &flags, const fs::path &base) {
    std::vector<fs::path> out;
    for (std::size_t i = 0; i < flags.size(); ++i) {
        const std::string &flag = flags[i];
        std::string value;
        if (starts_with(flag, "-isystem") && flag.size() > 8)
            value = flag.substr(8);
        else if (starts_with(flag, "-I") && flag.size() > 2)
            value = flag.substr(2);
        else if ((flag == "-isystem" || flag == "-I") && i + 1 < flags.size())
            value = flags[++i];
        if (!value.empty()) out.push_back(absolute_from(base, value));
    }
    return out;
}

inline std::optional<std::pair<std::string, bool>> include_name(const std::string &line) {
    const auto hash = line.find('#');
    if (hash == std::string::npos) return std::nullopt;
    const auto include = line.find("include", hash);
    if (include == std::string::npos) return std::nullopt;
    if (!trim(line.substr(hash + 1, include - hash - 1)).empty()) return std::nullopt;
    const auto quote = line.find_first_of("\"<", include);
    if (quote == std::string::npos) return std::nullopt;
    const bool directly_quoted = line[quote] == '"';
    const char close = directly_quoted ? '"' : '>';
    const auto end = line.find(close, quote + 1);
    if (end == std::string::npos) return std::nullopt;
    return std::pair{line.substr(quote + 1, end - quote - 1), directly_quoted};
}

inline void scan_includes(
    const fs::path &file, const std::vector<fs::path> &include_dirs, std::vector<fs::path> &seen, unsigned depth) {
    if (depth > 32) return;
    std::error_code ec;
    const fs::path canonical = fs::weakly_canonical(file, ec);
    const fs::path identity = ec ? file : canonical;
    if (std::find(seen.begin(), seen.end(), identity) != seen.end()) return;
    seen.push_back(identity);

    std::istringstream stream(read_file(identity));
    std::string line;
    while (std::getline(stream, line)) {
        const auto found = include_name(line);
        if (!found) continue;
        const auto &[name, quoted] = *found;
        std::vector<fs::path> candidates;
        if (quoted) candidates.push_back(identity.parent_path() / name);
        for (const auto &dir : include_dirs)
            candidates.push_back(dir / name);
        for (const auto &candidate : candidates) {
            if (!regular_file(candidate)) continue;
            scan_includes(candidate, include_dirs, seen, depth + 1);
            break;
        }
    }
}

inline void dedupe(std::vector<fs::path> &paths) {
    std::vector<fs::path> unique;
    for (const auto &path : paths) {
        if (std::find(unique.begin(), unique.end(), path) == unique.end()) unique.push_back(path);
    }
    paths = std::move(unique);
}

// ── transitive module interfaces ─────────────────────────────────────────
//
// The include scanner covers headers; a `.cppm` interface reaches other
// modules through `import` / `export import`. Watching only the listed
// interface files leaves an imported module's source out of the build edge,
// so editing it would not re-run AMC. These helpers add imported module
// sources when they can be named from the declared interface list or an
// include directory; an import that is already a prebuilt BMI (for example
// `std` or `skl.abix.model`) simply finds no source and is left to Clang.

inline bool module_source_file(const fs::path &p) {
    const std::string extension = p.extension().string();
    return extension == ".cppm" || extension == ".ixx" || extension == ".cxxm";
}

inline bool module_identifier_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.';
}

inline std::optional<std::string> declared_module_name(const fs::path &p) {
    std::istringstream stream(read_file(p));
    std::string line;
    while (std::getline(stream, line)) {
        std::string stripped = trim(strip_comment(line));
        std::string_view rest(stripped);
        if (starts_with(rest, "export ")) rest.remove_prefix(7);
        if (!starts_with(rest, "module ")) continue;
        rest.remove_prefix(7);
        while (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.front()))) rest.remove_prefix(1);
        std::string name;
        for (char c : rest) {
            if (c == ';' || c == ':') break;
            if (!module_identifier_char(c)) break;
            name += c;
        }
        if (!name.empty()) return name;
    }
    return std::nullopt;
}

inline std::optional<std::string> imported_module_name(const std::string &line) {
    std::string stripped = trim(strip_comment(line));
    if (starts_with(stripped, "export ")) stripped.erase(0, 7);
    if (!starts_with(stripped, "import ")) return std::nullopt;
    std::string_view rest(stripped);
    rest.remove_prefix(7);
    while (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.front()))) rest.remove_prefix(1);
    if (rest.empty() || rest.front() == ':' || rest.front() == '<' || rest.front() == '"') return std::nullopt;
    std::string name;
    for (char c : rest) {
        if (c == ';') break;
        if (!module_identifier_char(c)) return std::nullopt;
        name += c;
    }
    return name.empty() ? std::nullopt : std::optional<std::string>(name);
}

inline std::vector<fs::path> module_candidates(const std::string &name, const std::vector<fs::path> &dirs) {
    std::vector<fs::path> out;
    std::string relative = name;
    for (std::size_t i = 0; i < relative.size(); ++i)
        if (relative[i] == '.') relative[i] = '/';
    std::string last = name;
    if (const auto dot = last.rfind('.'); dot != std::string::npos) last = last.substr(dot + 1);
    for (const auto &dir : dirs) {
        for (const char *extension : {".cppm", ".ixx", ".cxxm"}) {
            out.push_back(dir / (last + extension));
            out.push_back(dir / (relative + extension));
        }
    }
    return out;
}

inline void scan_module_imports(const fs::path &file, const std::vector<fs::path> &include_dirs,
    const std::vector<std::pair<std::string, fs::path>> &declared, std::vector<fs::path> &seen,
    std::vector<fs::path> &discovered, unsigned depth) {
    if (depth > 32 || !module_source_file(file)) return;
    const fs::path identity = normalized(file);
    if (std::find(seen.begin(), seen.end(), identity) != seen.end()) return;
    seen.push_back(identity);

    std::istringstream stream(read_file(identity));
    std::string line;
    while (std::getline(stream, line)) {
        const auto imported = imported_module_name(line);
        if (!imported) continue;
        fs::path target;
        for (const auto &[module, path] : declared)
            if (module == *imported) {
                target = path;
                break;
            }
        if (target.empty()) {
            std::vector<fs::path> dirs = include_dirs;
            dirs.push_back(identity.parent_path());
            for (const auto &candidate : module_candidates(*imported, dirs))
                if (regular_file(candidate)) {
                    target = normalized(candidate);
                    break;
                }
        }
        if (target.empty()) continue;
        if (std::find(discovered.begin(), discovered.end(), target) == discovered.end())
            discovered.push_back(target);
        scan_module_imports(target, include_dirs, declared, seen, discovered, depth + 1);
    }
}

// ── tool resolution ──────────────────────────────────────────────────────

inline const mcpp::plugins::tool::spec &amc_spec() {
    static const mcpp::plugins::tool::spec s{
        .who = "mcpp.rules.amc",
        .ns = "xim",
        .package = "amc",
        .programs = {"amc"},
        .bin_dirs = {"bin", ""},
        .option = "options::tool",
        .legacy_env = "AMC",
        .request = false,
    };
    return s;
}

// Defined without inline: it calls `mcpp.plugins.tool::capture`, which reaches
// mcpplibs.os, and GCC 16 cannot read such an inline body back through a BMI.
std::string amc_version(const std::string &program) {
    const auto captured = mcpp::plugins::tool::capture({program, "--version"});
    if (captured.status != 0) return {};
    std::string line = captured.out;
    if (const auto newline = line.find('\n'); newline != std::string::npos) line.resize(newline);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    const auto first = line.find_first_not_of(" \t");
    return first == std::string::npos ? std::string{} : line.substr(first);
}

struct tool_choice {
    fs::path path;
    std::string source;
    bool pending = false;
};

inline tool_choice find_tool(const options &o, std::string &error) {
    using mcpp::plugins::tool::resolve;
    const auto &base = amc_spec();

    // A choice the build program stated is never replaced by another source:
    // if it fails, the reason names what was consulted.
    if (!o.tool.is_default()) {
        const auto found = resolve(base, o.tool);
        if (found) return {fs::path(found.program), std::string(mcpp::plugins::tool::name(found.source))};
        error = mcpp::plugins::tool::describe_missing(base, found);
        return {};
    }

    // The engine's override, $AMC and an installed `xim:amc` payload. A
    // payload declared `provision = "on-request"` is only asked for after the
    // manual PATH fallback below, so an existing manual installation is not
    // displaced by a download.
    auto spec = base;
    auto found = resolve(spec, o.tool);
    if (found) return {fs::path(found.program), std::string(mcpp::plugins::tool::name(found.source))};

    // An override that pointed at nothing is a stated answer that failed, not
    // an invitation to inspect PATH.
    if (mcpp::xpkg_source("xim", "amc") == "override") {
        error = mcpp::plugins::tool::describe_missing(spec, found);
        return {};
    }

    // Manual installation: `amc` and its providers on PATH. `on_path()` also
    // records the path in the tool decision.
    auto on_path = resolve(spec, mcpp::plugins::tool::on_path("amc"));
    if (on_path) return {fs::path(on_path.program), std::string(mcpp::plugins::tool::name(on_path.source))};

    // Official source: ask for the declared `xim:amc` payload. The engine
    // installs it and re-runs this program; planning stops here with no edges.
    spec.request = true;
    auto requested = resolve(spec, o.tool);
    if (requested.pending()) return {{}, "pending", true};
    if (requested) return {fs::path(requested.program), std::string(mcpp::plugins::tool::name(requested.source))};

    error = mcpp::plugins::tool::describe_missing(spec, requested);
    return {};
}

// ── projection outputs ───────────────────────────────────────────────────

inline std::vector<std::string> derived_outputs(const projection &p) {
    if (p.language == "cpp") {
        std::vector<std::string> out = {"amc_generated.hpp", "amc_abi_check.hpp"};
        if (p.expose_module) out.push_back("amc_generated.cppm");
        return out;
    }
    if (p.language == "rust") return {"amc_generated.rs"};
    if (p.language == "zig") return {"amc_generated.zig", "amc_signature_check.zig", "build.zig", "build.zig.zon"};
    if (p.language == "lua") {
        const bool ffi = std::find(p.args.begin(), p.args.end(), "--lua-ffi") != p.args.end();
        return {ffi ? "amc_lua_ffi.lua" : "amc_lua_contract.hpp"};
    }
    return {};
}

inline bool has_flag(const std::vector<std::string> &args, std::string_view flag) {
    for (const auto &arg : args)
        if (arg == flag || starts_with(arg, std::string(flag) + "=")) return true;
    return false;
}

inline std::vector<std::string> flag_values(const std::vector<std::string> &args, std::string_view flag) {
    std::vector<std::string> out;
    const std::string prefix = std::string(flag) + "=";
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == flag && i + 1 < args.size()) out.push_back(args[++i]);
        else if (starts_with(args[i], prefix)) out.push_back(args[i].substr(prefix.size()));
    }
    return out;
}

inline std::string flag_value(const std::vector<std::string> &args, std::string_view flag) {
    const auto values = flag_values(args, flag);
    return values.empty() ? std::string{} : values.front();
}

inline bool wasm_wants_typescript_guest(const std::vector<std::string> &args) {
    const auto guests = flag_values(args, "--wasm-guest");
    if (guests.empty()) return false;
    for (const auto &guest : guests)
        if (guest == "typescript" || guest == "all") return true;
    return false;
}

inline std::vector<std::string> derived_wasm_outputs(const projection &p, const fs::path &artifact) {
    std::vector<std::string> out;
    out.push_back(artifact.stem().string() + ".wasmcontract.json");
    if (has_flag(p.args, "--wasm-contract-only")) return out;
    const std::string runtime = flag_value(p.args, "--wasm-runtime");
    if (!has_flag(p.args, "--wasm-no-bridge")) {
        out.push_back("bridge/amc_wasm_bridge.h");
        out.push_back("bridge/amc_wasm_bridge.cpp");
        out.push_back("bridge/amc_wasm_runtime.h");
        out.push_back("bridge/amc_wasm_runtime.md");
        out.push_back("bridge/amc_wasm_manifest.json");
        if (runtime == "wamr") out.push_back("bridge/amc_wasm_wamr.cpp");
    }
    std::vector<std::string> guests = flag_values(p.args, "--wasm-guest");
    if (guests.empty()) guests.push_back("rust");
    bool rust = false, c = false, assemblyscript = false, typescript = false;
    for (const auto &guest : guests) {
        if (guest == "all") rust = c = assemblyscript = typescript = true;
        else if (guest == "rust") rust = true;
        else if (guest == "c") c = true;
        else if (guest == "assemblyscript") assemblyscript = true;
        else if (guest == "typescript") typescript = true;
    }
    if (rust) {
        out.push_back("guest/rust/amc_wasm.rs");
        out.push_back("guest/rust/Cargo.toml");
    }
    if (c) {
        out.push_back("guest/c/amc_wasm.h");
        out.push_back("guest/c/amc_wasm.c");
    }
    if (assemblyscript) {
        out.push_back("guest/assemblyscript/amc_wasm.ts");
        out.push_back("guest/assemblyscript/asconfig.json");
        out.push_back("guest/assemblyscript/package.json");
    }
    if (typescript) {
        out.push_back("guest/typescript/amc_wasm.d.ts");
        out.push_back("guest/typescript/amc_wasm.js");
        out.push_back("guest/typescript/package.json");
    }
    return out;
}

inline const mcpp::plugins::tool::spec &tsc_spec() {
    static const mcpp::plugins::tool::spec s{
        .who = "mcpp.rules.amc",
        .ns = "xim",
        .package = "typescript",
        .programs = {"tsc"},
        .bin_dirs = {"lib", "bin", ""},
        .option = "options::typescript",
        .legacy_env = "",
        .request = true,
    };
    return s;
}

inline void append_all(std::vector<std::string> &to, const std::vector<std::string> &from) {
    to.insert(to.end(), from.begin(), from.end());
}

}   // namespace detail

inline std::optional<plan> make_plan(const options &o, std::string &error) {
    using namespace detail;

    const fs::path root = mcpp::manifest_dir()[0] ? fs::path(mcpp::manifest_dir()) : fs::current_path();
    const fs::path out = mcpp::out_dir()[0] ? fs::path(mcpp::out_dir()) : root / "target" / "amc";
    const std::string package = !o.package_name.empty() ? o.package_name
                              : mcpp::package_name()[0] ? mcpp::package_name()
                                                        : "amc";
    std::string module_package = package;

    plan p;
    const tool_choice tool = find_tool(o, error);
    if (tool.pending) {
        p.pending = true;
        p.tool_source = tool.source;
        return p;
    }
    if (tool.path.empty()) return std::nullopt;
    p.tool = text(tool.path);
    p.tool_source = tool.source;
    p.build_dir = text(o.build_dir.empty() ? out / "abix" : absolute_from(root, o.build_dir));
    p.cache_dir = text(o.cache_dir.empty() ? out / "amc-cache" : absolute_from(root, o.cache_dir));

    std::vector<std::pair<std::string, std::string>> environment = o.environment;
    if (!o.providers.empty()) {
        environment.emplace_back("AMC_PROVIDERS_FILE", text(absolute_from(root, o.providers)));
    } else {
        // A staged AMC keeps its providers beside the driver; say so
        // explicitly so a build program does not depend on the process CWD.
        const fs::path beside = tool.path.parent_path() / "amc-providers.toml";
        if (regular_file(beside)) environment.emplace_back("AMC_PROVIDERS_FILE", text(beside));
    }

    std::vector<fs::path> interface_files;
    std::vector<fs::path> include_dirs;
    std::vector<fs::path> artifacts;

    if (!o.manifest.empty()) {
        // Full-manifest mode: the file is AMC's, and the plugin reads only the
        // names it must put in the graph.
        const fs::path manifest = absolute_from(root, o.manifest);
        if (!regular_file(manifest)) {
            error = "amc: manifest '" + text(manifest) + "' does not exist";
            return std::nullopt;
        }
        p.manifest = text(manifest);
        const manifest_facts facts = inspect_manifest(manifest);
        if (!facts.package_name.empty()) module_package = facts.package_name;
        for (const auto &file : facts.files)
            interface_files.push_back(normalized(absolute_from(manifest.parent_path(), file)));
        include_dirs = include_dirs_from(facts.flags, manifest.parent_path());

        std::vector<std::string> outputs = o.artifacts;
        if (outputs.empty()) outputs = facts.outputs;
        if (outputs.empty() && !o.artifact.empty()) outputs.push_back(o.artifact);
        if (outputs.empty()) {
            error = "amc: '"
                  + text(manifest)
                  + "' states no [[export]].output; "
                    "name one in options::artifacts or options::artifact";
            return std::nullopt;
        }
        for (const auto &output : outputs)
            artifacts.push_back(absolute_from(p.build_dir, output));
    } else {
        // Managed mode: the manifest is a build edge of its own, emitted with
        // `mcpp::self write` so planning never writes the file itself.
        if (o.input.files.empty()) {
            error = "amc: managed mode needs options::input.files (or set options::manifest)";
            return std::nullopt;
        }
        if (o.input.symbols.empty()) {
            error = "amc: managed mode needs options::input.symbols: AMC treats the list as a contract";
            return std::nullopt;
        }

        const fs::path manifest = out / (sanitized(package) + ".abic.toml");
        p.manifest = text(manifest);
        for (const auto &file : o.input.files) {
            const fs::path path = normalized(absolute_from(root, file));
            if (!regular_file(path)) {
                error = "amc: interface file '" + text(path) + "' does not exist";
                return std::nullopt;
            }
            interface_files.push_back(path);
        }

        std::vector<std::string> flags = o.input.flags;
        const bool has_standard =
            std::any_of(flags.begin(), flags.end(), [](const std::string &flag) { return starts_with(flag, "-std="); });
        if (!has_standard && !o.input.standard.empty()) flags.insert(flags.begin(), "-std=" + o.input.standard);
        for (const auto &dir : o.input.include_dirs)
            flags.push_back("-I" + text(absolute_from(root, dir)));
        include_dirs = include_dirs_from(flags, root);

        std::vector<std::string> files;
        for (const auto &file : interface_files)
            files.push_back(text(file));

        const std::string triple = !o.input.triple.empty() ? o.input.triple
                                 : mcpp::target()[0]       ? mcpp::target()
                                                           : "host";
        const std::string version = !o.package_version.empty() ? o.package_version
                                  : mcpp::package_version()[0] ? mcpp::package_version()
                                                               : "0.1.0";
        const std::string output = !o.artifact.empty() ? o.artifact : package + ".abix";

        std::vector<std::string> lines = {
            "[package]",
            "name = " + toml_quote(package),
            "version = " + toml_quote(version),
            "",
            "[[import]]",
            "language = " + toml_quote(o.input.language),
            "triple = " + toml_quote(triple),
            "flags = " + toml_array(flags),
            "files = " + toml_array(files),
            "symbols = " + toml_array(o.input.symbols),
            "",
            "[[export]]",
            "output = " + toml_quote(output),
        };

        plan_edge emit;
        emit.id = sanitized(package) + ":amc:manifest";
        emit.role = mcpp::roles::source;
        emit.description = "amc manifest " + text(manifest);
        emit.command.push_back("${mcpp.self}");
        emit.command.push_back("write");
        emit.command.push_back("--output");
        emit.command.push_back(p.manifest);
        emit.command.push_back("--");
        append_all(emit.command, lines);
        emit.outputs.push_back(p.manifest);
        emit.env = environment;
        p.edges.push_back(std::move(emit));

        artifacts.push_back(absolute_from(p.build_dir, output));
    }

    if (o.scan_modules && !interface_files.empty()) {
        std::vector<std::pair<std::string, fs::path>> declared;
        for (const auto &file : interface_files) {
            if (!module_source_file(file)) continue;
            if (const auto name = declared_module_name(file)) declared.emplace_back(*name, normalized(file));
        }
        std::vector<fs::path> seen;
        std::vector<fs::path> discovered;
        for (const auto &file : interface_files)
            scan_module_imports(file, include_dirs, declared, seen, discovered, 0);
        for (const auto &file : discovered)
            if (std::find(interface_files.begin(), interface_files.end(), file) == interface_files.end())
                interface_files.push_back(file);
        dedupe(interface_files);
    }

    if (o.scan_includes && !interface_files.empty()) {
        std::vector<fs::path> seen;
        for (const auto &file : interface_files)
            scan_includes(file, include_dirs, seen, 0);
        for (const auto &file : seen)
            interface_files.push_back(file);
        dedupe(interface_files);
    }

    // Every artifact is an output of the build edge, and the edge watches the
    // manifest, the interface files the manifest names and the caller's extra
    // inputs. AMC's own depfile equivalent does not exist yet, so transitive
    // headers belong in options::inputs.
    plan_edge build;
    build.id = sanitized(package) + ":amc:build";
    build.role = mcpp::roles::source;
    build.description = "amc build " + p.manifest;
    build.command = {p.tool, "build", "-c", p.manifest, "-B", p.build_dir};
    if (o.cache) {
        build.command.insert(build.command.end(), {"--cache", p.cache_dir});
    }
    if (!o.dependencies.empty()) {
        std::string joined;
        for (const auto &dependency : o.dependencies) {
            if (!joined.empty()) joined += ",";
            joined += text(absolute_from(root, dependency));
        }
        build.command.insert(build.command.end(), {"--deps", joined});
    }
    append_all(build.command, o.args);
    build.inputs.push_back(p.manifest);
    for (const auto &file : interface_files)
        build.inputs.push_back(text(file));
    for (const auto &input : o.inputs)
        build.inputs.push_back(text(absolute_from(root, input)));
    for (const auto &artifact : artifacts)
        build.outputs.push_back(text(artifact));
    build.env = environment;
    p.edges.push_back(std::move(build));

    for (const auto &artifact : artifacts)
        p.artifacts.push_back(text(artifact));

    if (artifacts.empty()) {
        error = "amc: the plan has no artifact; set options::artifacts or [[export]].output";
        return std::nullopt;
    }

    // A projection consumes one artifact. Its files are the outputs of a
    // second edge, so an edited surface regenerates exactly that projection.
    for (const auto &projection : o.projections) {
        if (projection.language.empty()) {
            error = "amc: a projection needs a language (cpp, rust, zig or lua)";
            return std::nullopt;
        }
        fs::path artifact = artifacts.front();
        if (!projection.artifact.empty()) {
            const auto found = std::find_if(artifacts.begin(), artifacts.end(), [&](const fs::path &candidate) {
                return text(candidate) == projection.artifact || candidate.filename() == projection.artifact;
            });
            if (found == artifacts.end()) {
                error = "amc: projection language '"
                      + projection.language
                      + "' names artifact '"
                      + projection.artifact
                      + "', which the plan does not produce";
                return std::nullopt;
            }
            artifact = *found;
        }

        if (projection.expose_module && projection.language != "cpp") {
            error = "amc: expose_module is only valid for a C++ projection";
            return std::nullopt;
        }
        if (projection.expose_module && projection.module_name.empty() && module_package.empty()) {
            error = "amc: expose_module needs a package name to derive the generated module name";
            return std::nullopt;
        }

        fs::path directory;
        if (!projection.directory.empty()) {
            directory = absolute_from(root, projection.directory);
        } else if (!o.projection_dir.empty()) {
            directory = absolute_from(root, o.projection_dir) / artifact.stem() / projection.language;
        } else {
            directory = out / "amc" / artifact.stem() / projection.language;
        }

        std::vector<std::string> outputs = projection.outputs;
        if (outputs.empty()) {
            if (projection.language == "wasm") outputs = derived_wasm_outputs(projection, artifact);
            else outputs = derived_outputs(projection);
        }
        if (outputs.empty()) {
            error = "amc: projection language '"
                  + projection.language
                  + "' has no known output names; declare projection::outputs";
            return std::nullopt;
        }

        const bool wasm_typescript =
            projection.language == "wasm" && wasm_wants_typescript_guest(projection.args);
        if (wasm_typescript) {
            // The generated JS/TS helper is host-side and runs on a V8 runtime.
            // With `rules-amc-wasm-js` active the payload is declared
            // on-request; asking here installs it only for a projection that
            // actually emits the TypeScript guest. Without the feature this is
            // a no-op.
            if (const std::string source = mcpp::xpkg_source("xim", "deno"); source == "pending") {
                (void)mcpp::xpkg_request("xim", "deno");
                p.pending = true;
            }
        }

        plan_edge generate;
        generate.id = sanitized(package) + ":amc:generate:" + projection.language;
        generate.role = mcpp::roles::source;
        generate.description = "amc generate " + text(artifact) + " -l " + projection.language;
        generate.command = {p.tool, "generate", text(artifact), "-l", projection.language, "-o", text(directory)};
        append_all(generate.command, projection.args);
        generate.inputs.push_back(text(artifact));
        for (const auto &output : outputs)
            generate.outputs.push_back(text(directory / output));
        generate.env = environment;
        if (projection.expose_module) {
            // A generated interface module is part of the graph through
            // `provides`: the engine then knows which module the `.cppm`
            // action output supplies without scanning a file that is not on
            // disk while planning.
            generate.provides = !projection.module_name.empty()
                                    ? projection.module_name
                                    : "skl.amc.generated." + package_namespace(module_package);
            generate.imports = projection.module_imports;
        }
        p.edges.push_back(std::move(generate));

        if (wasm_typescript && projection.typecheck_typescript) {
            const std::string source = mcpp::xpkg_source("xim", "typescript");
            const bool feature_active = !source.empty();
            const bool explicit_choice = !o.typescript.is_default();
            if (feature_active || explicit_choice) {
                const auto found = mcpp::plugins::tool::resolve(tsc_spec(), o.typescript);
                if (found.pending()) {
                    p.pending = true;
                } else if (!found && explicit_choice) {
                    error = mcpp::plugins::tool::describe_missing(tsc_spec(), found);
                    return std::nullopt;
                } else if (found) {
                    const fs::path types_file = directory / "guest" / "typescript" / "amc_wasm.d.ts";
                    if (!has_flag(projection.args, "--wasm-contract-only")
                        && std::find(outputs.begin(), outputs.end(), "guest/typescript/amc_wasm.d.ts")
                               != outputs.end()) {
                        plan_edge typecheck;
                        typecheck.id =
                            sanitized(package) + ":amc:typecheck:typescript:" + artifact.stem().string();
                        typecheck.role = mcpp::roles::check;
                        typecheck.description = "tsc --noEmit " + text(types_file);
                        typecheck.command = {found.program, "--noEmit", "--strict", "--target", "ES2020",
                            "--module", "ES2020", "--moduleResolution", "bundler", text(types_file)};
                        typecheck.inputs.push_back(text(types_file));
                        typecheck.outputs.push_back(text(directory / "typescript.typecheck.stamp"));
                        typecheck.env = environment;
                        p.edges.push_back(std::move(typecheck));
                    }
                }
            }
        }

        projection_result result;
        result.language = projection.language;
        result.directory = text(directory);
        result.deploy_to = projection.deploy_to;
        for (const auto &output : outputs)
            result.files.push_back(text(directory / output));
        p.projections.push_back(std::move(result));
    }

    const auto choose_artifact = [&](const std::string &requested, const char *option,
                                     fs::path &selected) -> bool {
        selected = artifacts.front();
        if (requested.empty()) return true;
        const fs::path given = absolute_from(root, requested);
        const auto found = std::find_if(artifacts.begin(), artifacts.end(), [&](const fs::path &candidate) {
            return text(candidate) == requested || text(candidate) == text(given)
                || candidate.filename() == requested;
        });
        if (found == artifacts.end()) {
            error = "amc: " + std::string(option) + " names artifact '" + requested
                  + "', which the plan does not produce";
            return false;
        }
        selected = *found;
        return true;
    };

    // Verification is a check: its verdict is `amc verify`'s exit status, and
    // the stamp it writes is bookkeeping the graph needs.
    if (!o.verify.empty()) {
        const fs::path contract = absolute_from(root, o.verify);
        if (!regular_file(contract)) {
            error = "amc: frozen contract '" + text(contract) + "' does not exist";
            return std::nullopt;
        }
        fs::path implementation;
        if (!choose_artifact(o.verify_artifact, "options::verify_artifact", implementation))
            return std::nullopt;
        plan_edge verify;
        verify.id = sanitized(package) + ":amc:verify";
        verify.role = mcpp::roles::check;
        verify.blocking = o.verify_blocking;
        verify.description = "amc verify " + text(contract);
        verify.command = {p.tool, "verify", text(contract), text(implementation)};
        append_all(verify.command, o.verify_args);
        verify.inputs.push_back(text(contract));
        verify.inputs.push_back(text(implementation));
        // A check names the stamp mcpp owns; the verdict is the command's exit
        // status, and the stamp only orders the edge in the graph.
        verify.outputs.push_back(text(out / "amc" / (sanitized(package) + ".verify.stamp")));
        verify.env = environment;
        p.edges.push_back(std::move(verify));
    }

    // Optional metadata region extraction: `amc metadata <artifact> -o ...`.
    // It consumes one artifact and names the region it writes, for a project
    // that ships or verifies embedded ABIX metadata beside its library.
    if (o.metadata) {
        fs::path source;
        if (!choose_artifact(o.metadata_artifact, "options::metadata_artifact", source))
            return std::nullopt;
        fs::path metadata_path = o.metadata_output.empty()
            ? out / "amc" / source.stem() / "metadata.abixmeta"
            : absolute_from(root, o.metadata_output);
        plan_edge metadata;
        metadata.id = sanitized(package) + ":amc:metadata";
        metadata.role = mcpp::roles::source;
        metadata.description = "amc metadata " + text(source);
        metadata.command = {p.tool, "metadata", text(source), "-o", text(metadata_path)};
        append_all(metadata.command, o.metadata_args);
        metadata.inputs.push_back(text(source));
        metadata.outputs.push_back(text(metadata_path));
        metadata.env = environment;
        p.edges.push_back(std::move(metadata));
    }

    return p;
}

inline void submit(const plan &p) {
    // A C++ projection is a header the package's own translation units include.
    // `include-dir` is private to those units, which is exactly the scope of a
    // generated header, and the projection lives under `mcpp::out_dir()` unless
    // the caller named a directory, so nothing has to be written beside the
    // manifest.
    for (const auto &projection : p.projections)
        if (projection.language == "cpp") mcpp::include_dir(projection.directory.c_str());
    for (const auto &edge : p.edges) {
        mcpp::action action;
        action.id = edge.id.c_str();
        action.role = edge.role.c_str();
        action.description = edge.description.c_str();
        action.blocking = edge.blocking;
        for (const auto &input : edge.inputs)
            action.input(input.c_str());
        for (const auto &output : edge.outputs)
            action.output(output.c_str());
        for (const auto &argument : edge.command)
            action.arg(argument.c_str());
        for (const auto &[name, value] : edge.env)
            action.env(name.c_str(), value.c_str());
        if (!edge.provides.empty()) action.provides(edge.provides.c_str());
        for (const auto &name : edge.imports) action.imports(name.c_str());
        action.submit();
    }
    for (const auto &projection : p.projections) {
        if (projection.deploy_to.empty()) continue;
        for (const auto &file : projection.files)
            mcpp::deploy(file.c_str(), projection.deploy_to.c_str());
    }
}

inline bool configure(const options &o) {
    std::string error;
    const auto planned = make_plan(o, error);
    if (!planned) {
        if (!error.empty()) std::cerr << error << '\n';
        return false;
    }
    // The payload was requested; the engine installs it and runs this build
    // program again. Nothing is submitted on this pass.
    if (planned->pending) return true;
    submit(*planned);
    // A full manifest is an authored input: editing its symbols, files or
    // exports changes the plan, so the build program must run again.
    if (!o.manifest.empty()) mcpp::rerun_if_changed(planned->manifest.c_str());
    mcpp::rerun_if_env_changed("AMC");
    mcpp::rerun_if_env_changed("AMC_PROVIDERS_FILE");
    mcpp::fact("mcpp.plugins", std::string(mcpp::plugins::version).c_str());
    mcpp::fact("amc.tool", planned->tool.c_str());
    mcpp::fact("amc.tool.source", planned->tool_source.c_str());
    const std::string version = detail::amc_version(planned->tool);
    if (!version.empty()) mcpp::fact("amc.version", version.c_str());
    return true;
}

}   // namespace mcpp::rules::amc
