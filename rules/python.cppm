// mcpp.rules.python -- a C++23 module's surface, reached from Python.
//
// TWO BACKENDS, ONE DECLARATION.
//
//   binding::nanobind  A native CPython extension. The rule writes the one
//                     translation unit NB_MODULE lives in, adds the Python
//                     SDK's include directory, and places the linked shared
//                     library under the interpreter's EXT_SUFFIX through an
//                     artifact action. The binding library itself is
//                     mcpplibs.mwrap.nanobind, a dependency the project
//                     declares.
//
//   binding::ctypes    The zero-Python-build-dependency backend. The rule
//                     writes an `extern "C"` glue TU and a `ctypes` wrapper
//                     with type hints; no Python headers, no `uv`, no
//                     nanobind. The shared library the project already builds
//                     is loaded by the generated `.py`.
//
// THE SOURCE MODULE IS UNTOUCHED in both cases. It is an ordinary C++23 module
// with `export module`, `import std;` and exported declarations; it carries no
// marker macro, no include, no visibility attribute. Discovery is a statement
// in `build.mcpp`, not an edit to the module.
//
// THE GENERATED ENTRY NEVER CARRIES REFLECTION SYNTAX INTO THIS FILE. Every
// `^^`, `members_of` and `template for` below is a string literal that becomes
// `py_entry.cpp`; this module is plain C++23, so the editor lane (clangd with
// libstdc++'s `std` module) compiles it like every other rule.
//
// WHAT THE RULE DOES NOT DO: it does not choose the Python interpreter for a
// project, does not link libpython into a Linux/macOS extension (CPython owns
// that symbol table), and does not put anything Python-specific into the user's
// module. It asks the options, the shared environment, the graph and finally
// uv or the host in one stated order (see `emit`), records the answer with
// `mcpp::fact`, and refuses by name when it cannot. It never requests
// `xim:python`: the graph owns that payload, through
// `mcpplibs.mwrap.nanobind`'s SDK feature or the consumer's own
// `[xlings.workspace]`.
export module mcpp.rules.python;

import std;
import mcpp;
import mcpp.plugins;
import mcpp.plugins.fs;
import mcpp.plugins.tool;

export namespace mcpp::rules::python {

// The two Python bridging mechanisms this rule implements.
enum class binding {
    nanobind,   // native CPython extension over mcpplibs.mwrap.nanobind
    ctypes,     // zero-Python-build-dependency extern "C" + ctypes
};

// Where a Python SDK comes from for the nanobind backend. The order in `emit`
// is: explicit `options`, the shared environment, the graph's `xim:python`,
// then uv and the host.
enum class env {
    auto_,      // ctypes -> none; nanobind -> shared env, xim:python, uv, host
    uv,         // `uv python find`
    xim,        // the `xim:python` payload the graph declared
    host,       // a host interpreter on PATH
    none,       // do not look for a Python SDK
};

// How the bound surface is stated.
enum class discovery {
    auto_,          // exports -> explicit_list; manual_entry -> manual
    explicit_list,  // nanobind: `exports`; ctypes: `functions`
    reflect,        // P2996 reflection over the exported namespace (GCC 16)
    manual,         // the project writes the NB_MODULE TU itself
};

// The value types the ctypes backend crosses the boundary with.
enum class type_kind {
    void_,   // return value only
    i32,     // std::int32_t  <-> ctypes.c_int32  <-> int
    i64,     // std::int64_t  <-> ctypes.c_int64  <-> int
    f64,     // double        <-> ctypes.c_double <-> float
    bool_,   // bool          <-> ctypes.c_uint8  <-> bool
    string,  // std::string   <-> UTF-8 ptr+len   <-> str
};

struct param {
    std::string name;
    type_kind   type = type_kind::i32;
};

struct function_decl {
    std::string        name;
    std::string        cpp_expr;
    std::vector<param> params;
    type_kind          ret = type_kind::void_;
    std::string        doc;
};

// A nanobind export. The argument types are deduced by the C++ template, so
// only the Python name and optional argument names are stated here.
struct export_decl {
    std::string              name;
    std::string              cpp_expr;   // empty: cpp_namespace::name, or name
    std::string              doc;
    std::vector<std::string> arg_names;  // nb::arg("...") in order
};

struct options {
    // Required: the Python module name. It is also the generated file's stem.
    std::string module_name;
    // Required for ctypes and for nanobind's explicit_list/reflect: the C++23
    // module the generated translation unit imports.
    std::string cpp_module;
    // Optional: the namespace the exports are resolved in. For reflect it is
    // the namespace passed to `^^`; empty derives it from cpp_module's last
    // segment.
    std::string cpp_namespace;
    // Optional: the shared-library target whose linked file is copied to
    // `<stage_dir>/<module_name><ext_suffix>`. Empty is module_name.
    std::string target_name;
    // Optional: the base name the ctypes wrapper loads. Empty is module_name.
    std::string library_name;
    // Optional: the C symbol prefix used by ctypes. Empty is
    // `mcpp_py_<module_name>_`.
    std::string symbol_prefix;
    // Optional: where generated sources and wrappers are written. Empty is
    // `mcpp::out_dir() + "/python"`.
    std::string out_dir;
    // Optional: where the native extension and its `.pyi` are staged. Empty is
    // `out_dir + "/pkg"`.
    std::string stage_dir;
    // Optional: where the deployable files are placed beside the artifact.
    std::string deploy_to = ".";
    binding     mode = binding::nanobind;
    env         python_env = env::auto_;
    discovery   surface = discovery::auto_;
    // Optional explicit interpreter and uv program.
    mcpp::plugins::tool::choice python;
    mcpp::plugins::tool::choice uv;
    // Optional overrides, for cross compilation or a non-standard SDK.
    std::string python_include_dir;
    std::string python_library_dir;
    std::string python_library;
    std::string ext_suffix;
    // Required for discovery::manual: the project's own NB_MODULE TU.
    std::string manual_entry;
    // ctypes declarations.
    std::vector<function_decl> functions;
    // nanobind explicit_list declarations.
    std::vector<export_decl> exports;
    // Whether the generated nanobind entry imports the STL casters.
    bool import_stl = true;
    // Whether explicit_list writes a `<module_name>.pyi` beside the extension.
    bool emit_stub = true;
    // False writes the files but leaves the build graph alone.
    bool register_with_build = true;
};

struct emitted {
    std::string entry_cpp;        // ctypes bridge or nanobind py_entry.cpp
    std::string python_file;      // ctypes <module>.py or nanobind <module>.pyi
    std::string extension_file;   // nanobind <stage_dir>/<module><ext_suffix>
    std::string ext_suffix;
    std::string python_executable;
    std::string python_include_dir;
    std::string symbol_prefix;
    bool        ok = false;
};

// ─── pure helpers ──────────────────────────────────────────────────────────

namespace detail {

inline bool is_c_identifier(std::string_view s) {
    if (s.empty()) return false;
    const char c0 = s[0];
    if (!(std::isalpha(static_cast<unsigned char>(c0)) || c0 == '_')) return false;
    for (std::size_t i = 1; i < s.size(); ++i) {
        const char c = s[i];
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) return false;
    }
    return true;
}

inline bool is_python_keyword(std::string_view w) {
    static constexpr std::string_view kWords[] = {
        "False", "None", "True", "and", "as", "assert", "async", "await",
        "break", "class", "continue", "def", "del", "elif", "else", "except",
        "finally", "for", "from", "global", "if", "import", "in", "is",
        "lambda", "nonlocal", "not", "or", "pass", "raise", "return", "try",
        "while", "with", "yield",
    };
    for (auto k : kWords) if (k == w) return true;
    return false;
}

inline std::vector<std::string> split_double_colon(std::string_view s) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i <= s.size()) {
        const auto p = s.find("::", i);
        const auto part = p == std::string_view::npos ? s.substr(i) : s.substr(i, p - i);
        if (!part.empty()) out.emplace_back(part);
        if (p == std::string_view::npos) break;
        i = p + 2;
    }
    return out;
}

inline std::string default_symbol_prefix(const std::string& module_name) {
    return "mcpp_py_" + mcpp::plugins::names::identifier(module_name, "module") + "_";
}

inline std::string resolved_prefix(const options& opt) {
    return opt.symbol_prefix.empty() ? default_symbol_prefix(opt.module_name)
                                     : opt.symbol_prefix;
}

inline std::string resolved_library(const options& opt) {
    return opt.library_name.empty() ? opt.module_name : opt.library_name;
}

inline std::string resolved_target(const options& opt) {
    return opt.target_name.empty() ? opt.module_name : opt.target_name;
}

inline std::string resolved_cpp_expr(const options& opt, const function_decl& fn) {
    if (!fn.cpp_expr.empty()) return fn.cpp_expr;
    if (opt.cpp_namespace.empty()) return fn.name;
    return opt.cpp_namespace + "::" + fn.name;
}

inline std::string resolved_export_expr(const options& opt, const export_decl& ex) {
    if (!ex.cpp_expr.empty()) return ex.cpp_expr;
    if (opt.cpp_namespace.empty()) return ex.name;
    return opt.cpp_namespace + "::" + ex.name;
}

// The namespace `^^` names in reflect mode: options::cpp_namespace, otherwise
// the last segment of the C++ module.
inline std::string resolved_namespace(const options& opt) {
    if (!opt.cpp_namespace.empty()) return opt.cpp_namespace;
    const auto segs = mcpp::plugins::names::split_module_name(opt.cpp_module);
    return segs.empty() ? std::string() : segs.back();
}

inline discovery resolved_surface(const options& opt) {
    if (opt.surface != discovery::auto_) return opt.surface;
    if (opt.mode == binding::ctypes)
        return opt.functions.empty() ? discovery::auto_ : discovery::explicit_list;
    if (!opt.exports.empty()) return discovery::explicit_list;
    if (!opt.manual_entry.empty()) return discovery::manual;
    return discovery::auto_;
}

inline std::string_view c_type_name(type_kind t) {
    switch (t) {
        case type_kind::i32: return "std::int32_t";
        case type_kind::i64: return "std::int64_t";
        case type_kind::f64: return "double";
        case type_kind::bool_: return "std::uint8_t";
        case type_kind::string: return "mcpp_py_bytes";
        case type_kind::void_: break;
    }
    return "void";
}

inline std::string_view python_hint(type_kind t) {
    switch (t) {
        case type_kind::void_: return "None";
        case type_kind::i32: return "int";
        case type_kind::i64: return "int";
        case type_kind::f64: return "float";
        case type_kind::bool_: return "bool";
        case type_kind::string: return "str";
    }
    return "None";
}

inline std::string_view python_restype(type_kind t) {
    switch (t) {
        case type_kind::void_: return "None";
        case type_kind::i32: return "_mcpp_ctypes.c_int32";
        case type_kind::i64: return "_mcpp_ctypes.c_int64";
        case type_kind::f64: return "_mcpp_ctypes.c_double";
        case type_kind::bool_: return "_mcpp_ctypes.c_uint8";
        case type_kind::string: return "_McppBytes";
    }
    return "None";
}

inline std::string_view python_cast(type_kind t) {
    switch (t) {
        case type_kind::i32: return "static_cast<std::int32_t>";
        case type_kind::i64: return "static_cast<std::int64_t>";
        case type_kind::f64: return "static_cast<double>";
        case type_kind::bool_: return "static_cast<std::uint8_t>";
        case type_kind::string:
        case type_kind::void_: break;
    }
    return "";
}

inline std::string escaped_python_doc(std::string_view doc) {
    std::string s;
    for (std::size_t i = 0; i < doc.size(); ++i) {
        const char c = doc[i];
        if (c == '\\') { s += "\\\\"; continue; }
        if (c == '"') { s += "\\\""; continue; }
        s += c;
    }
    return s;
}

// A C++ string literal with the two characters that can end it escaped.
inline std::string escaped_cpp_string(std::string_view text) {
    std::string s;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\\' || c == '"') { s += '\\'; s += c; continue; }
        if (c == '\n') { s += "\\n"; continue; }
        if (c == '\r') { s += "\\r"; continue; }
        s += c;
    }
    return s;
}

inline bool has_path_escape(std::string_view value) {
    for (std::size_t i = 0; i < value.size(); ++i)
        if (value[i] == '\0' || value[i] == '\n' || value[i] == '\r') return true;
    return false;
}

// NOT INLINE, for the reason docs/01-plugin-development.md §4 gives: `emit` is
// inline and instantiated in a consumer's build program, and a path comparison
// that walks `std::filesystem` in that instantiation hits GCC 16's
// "function body not available" for the standard library's own iterators. The
// body is compiled once, in this unit, and the importer sees the declaration.
bool path_below(const std::string& value, const std::string& root);

// The sources a consumer states for this one build. A mismatch between one of
// these and the graph's `xim:python` is the cross-package warning `emit`
// prints; the shared environment and a virtual environment are deliberately
// not local, because they are what the recommendation asks the user to use.
inline bool sdk_is_consumer_local(std::string_view source) {
    return source == "options" || source == "options::python"
        || source == "uv" || source == "host";
}

} // namespace detail

// ─── validate ──────────────────────────────────────────────────────────────

inline std::expected<void, std::string> validate(const options& opt) {
    if (opt.module_name.empty())
        return std::unexpected("options::module_name is empty; it names the generated Python file");
    if (mcpp::plugins::names::identifier(opt.module_name, "module") != opt.module_name)
        return std::unexpected(std::format(
            "options::module_name `{}` is not a Python identifier "
            "(letters, digits and `_`, not starting with a digit)",
            opt.module_name));
    if (detail::is_python_keyword(opt.module_name))
        return std::unexpected(std::format("options::module_name `{}` is a Python keyword",
                                           opt.module_name));

    const auto surface = detail::resolved_surface(opt);
    const bool needs_module = opt.mode == binding::ctypes
                           || surface == discovery::explicit_list
                           || surface == discovery::reflect;
    if (needs_module && opt.cpp_module.empty())
        return std::unexpected("options::cpp_module is empty; it is the C++23 module the generated entry imports");
    if (!opt.cpp_module.empty()) {
        const auto segs = mcpp::plugins::names::split_module_name(opt.cpp_module);
        if (segs.empty())
            return std::unexpected(std::format("options::cpp_module `{}` is empty", opt.cpp_module));
        for (std::size_t i = 0; i < segs.size(); ++i) {
            if (mcpp::plugins::names::identifier(segs[i], "x") != segs[i])
                return std::unexpected(std::format(
                    "options::cpp_module `{}` has the segment `{}`, which is not a C++ identifier",
                    opt.cpp_module, segs[i]));
        }
    }

    if (!opt.cpp_namespace.empty()) {
        const auto segs = detail::split_double_colon(opt.cpp_namespace);
        if (segs.empty())
            return std::unexpected(std::format("options::cpp_namespace `{}` has no namespace segment",
                                               opt.cpp_namespace));
        for (std::size_t i = 0; i < segs.size(); ++i) {
            if (mcpp::plugins::names::identifier(segs[i], "x") != segs[i])
                return std::unexpected(std::format(
                    "options::cpp_namespace `{}` has the segment `{}`, which is not a C++ "
                    "identifier (separate namespaces with `::`)",
                    opt.cpp_namespace, segs[i]));
        }
    }

    const auto target = detail::resolved_target(opt);
    if (target.empty())
        return std::unexpected("options::target_name is empty; it names the linked shared-library target");
    if (detail::has_path_escape(target))
        return std::unexpected(std::format("options::target_name `{}` contains a control character", target));

    if (!opt.ext_suffix.empty()) {
        if (opt.ext_suffix[0] != '.')
            return std::unexpected(std::format(
                "options::ext_suffix `{}` must begin with `.` (for example `.cpython-313-x86_64-linux-gnu.so`)",
                opt.ext_suffix));
        if (opt.ext_suffix.find('/') != std::string::npos
            || opt.ext_suffix.find('\\') != std::string::npos)
            return std::unexpected(std::format(
                "options::ext_suffix `{}` contains a path separator; it is a suffix, not a path",
                opt.ext_suffix));
    }

    if (!opt.deploy_to.empty()) {
        if (opt.deploy_to[0] == '/' || opt.deploy_to[0] == '\\')
            return std::unexpected(std::format(
                "options::deploy_to `{}` is absolute; it is relative to the artifact's directory",
                opt.deploy_to));
        const auto segs = mcpp::plugins::names::components(opt.deploy_to);
        for (std::size_t i = 0; i < segs.size(); ++i)
            if (segs[i] == "..")
                return std::unexpected(std::format(
                    "options::deploy_to `{}` walks out of the artifact's directory with `..`",
                    opt.deploy_to));
    }

    if (opt.mode == binding::ctypes) {
        const auto library = detail::resolved_library(opt);
        if (library.empty())
            return std::unexpected("options::library_name is empty; it names the shared library base name");
        if (library == "." || library == "..")
            return std::unexpected(std::format("options::library_name `{}` is not a file name", library));
        if (library[0] == '.')
            return std::unexpected(std::format(
                "options::library_name `{}` is not a file name; it may not begin with `.`", library));
        for (std::size_t i = 0; i < library.size(); ++i) {
            const char c = library[i];
            if (c == '/' || c == '\\' || c == ':' || c == '"' || c == '\0'
                || c == '\n' || c == '\r')
                return std::unexpected(std::format(
                    "options::library_name `{}` contains `{}`, which cannot be part of a file name",
                    library, c));
        }

        const auto prefix = detail::resolved_prefix(opt);
        if (!detail::is_c_identifier(prefix))
            return std::unexpected(std::format(
                "options::symbol_prefix `{}` is not a C identifier prefix "
                "(letters, digits and `_`, not starting with a digit)", prefix));

        if (opt.functions.empty())
            return std::unexpected("options::functions is empty; at least one function is required");

        for (std::size_t fi = 0; fi < opt.functions.size(); ++fi) {
            const auto& fn = opt.functions[fi];
            if (fn.name.empty())
                return std::unexpected(std::format("options::functions[{}] has an empty name", fi));
            if (mcpp::plugins::names::identifier(fn.name, "fn") != fn.name)
                return std::unexpected(std::format(
                    "options::functions[{}] name `{}` is not a Python identifier", fi, fn.name));
            if (detail::is_python_keyword(fn.name))
                return std::unexpected(std::format(
                    "options::functions[{}] name `{}` is a Python keyword", fi, fn.name));
            if (fn.name[0] == '_')
                return std::unexpected(std::format(
                    "options::functions[{}] name `{}` begins with `_`; this module's own helpers live there",
                    fi, fn.name));
            if (fn.name == "free_string")
                return std::unexpected(std::format(
                    "options::functions[{}] name `{}` collides with the generated release function",
                    fi, fn.name));
            for (std::size_t j = 0; j < fi; ++j) {
                if (opt.functions[j].name == fn.name)
                    return std::unexpected(std::format(
                        "two functions are both named `{}`; the Python module and the C symbols would collide",
                        fn.name));
            }
            const auto expr = detail::resolved_cpp_expr(opt, fn);
            if (expr.empty())
                return std::unexpected(std::format(
                    "options::functions[{}] (`{}`) has no C++ call target", fi, fn.name));
            for (std::size_t k = 0; k < expr.size(); ++k) {
                const char c = expr[k];
                if (c == ';' || c == '{' || c == '}' || c == '"' || c == '\n' || c == '\r')
                    return std::unexpected(std::format(
                        "options::functions[{}] C++ call target `{}` contains `{}`; "
                        "it is a qualified function name, not a statement",
                        fi, expr, c));
            }
            for (std::size_t pi = 0; pi < fn.params.size(); ++pi) {
                const auto& p = fn.params[pi];
                if (p.type == type_kind::void_)
                    return std::unexpected(std::format(
                        "`{}`'s parameter `{}` has type void; void is a return type only",
                        fn.name, p.name));
                if (p.name.empty())
                    return std::unexpected(std::format(
                        "`{}`'s parameter {} has an empty name", fn.name, pi));
                if (mcpp::plugins::names::identifier(p.name, "arg") != p.name)
                    return std::unexpected(std::format(
                        "`{}`'s parameter `{}` is not an identifier", fn.name, p.name));
                if (detail::is_python_keyword(p.name))
                    return std::unexpected(std::format(
                        "`{}`'s parameter `{}` is a Python keyword", fn.name, p.name));
                if (p.name[0] == '_')
                    return std::unexpected(std::format(
                        "`{}`'s parameter `{}` begins with `_`; this module's own locals live there",
                        fn.name, p.name));
                for (std::size_t pj = 0; pj < pi; ++pj) {
                    if (fn.params[pj].name == p.name)
                        return std::unexpected(std::format(
                            "`{}` has two parameters named `{}`", fn.name, p.name));
                }
            }

        }

        return {};
    }

    // ── binding::nanobind ──────────────────────────────────────────────────
    if (surface == discovery::auto_)
        return std::unexpected(
            "options::surface is auto but the declaration states neither `exports` nor "
            "`manual_entry`; set `surface = discovery::reflect` for a reflected namespace, "
            "`discovery::explicit_list` with `exports`, or `discovery::manual` with `manual_entry`");
    if (surface == discovery::reflect) {
        const auto ns = detail::resolved_namespace(opt);
        if (ns.empty())
            return std::unexpected(
                "options::surface is reflect but no namespace can be derived; set "
                "`cpp_namespace` or name a C++ module with a final segment");
    }
    if (surface == discovery::manual && opt.manual_entry.empty())
        return std::unexpected(
            "options::surface is manual but `manual_entry` is empty; it names the project's NB_MODULE TU");
    if (surface == discovery::explicit_list) {
        if (opt.exports.empty())
            return std::unexpected(
                "options::surface is explicit_list but `exports` is empty; name at least one export");
        for (std::size_t i = 0; i < opt.exports.size(); ++i) {
            const auto& ex = opt.exports[i];
            if (ex.name.empty())
                return std::unexpected(std::format("options::exports[{}] has an empty name", i));
            if (mcpp::plugins::names::identifier(ex.name, "fn") != ex.name)
                return std::unexpected(std::format(
                    "options::exports[{}] name `{}` is not a Python identifier", i, ex.name));
            if (detail::is_python_keyword(ex.name))
                return std::unexpected(std::format(
                    "options::exports[{}] name `{}` is a Python keyword", i, ex.name));
            if (ex.name[0] == '_')
                return std::unexpected(std::format(
                    "options::exports[{}] name `{}` begins with `_`", i, ex.name));
            for (std::size_t j = 0; j < i; ++j)
                if (opt.exports[j].name == ex.name)
                    return std::unexpected(std::format(
                        "two exports are both named `{}`", ex.name));
            const auto expr = detail::resolved_export_expr(opt, ex);
            if (expr.empty())
                return std::unexpected(std::format(
                    "options::exports[{}] (`{}`) has no C++ call target", i, ex.name));
            for (std::size_t k = 0; k < expr.size(); ++k) {
                const char c = expr[k];
                if (c == ';' || c == '{' || c == '}' || c == '"' || c == '\n' || c == '\r')
                    return std::unexpected(std::format(
                        "options::exports[{}] C++ call target `{}` contains `{}`; "
                        "it is a qualified function name, not a statement", i, expr, c));
            }
            for (std::size_t ai = 0; ai < ex.arg_names.size(); ++ai) {
                const auto& arg = ex.arg_names[ai];
                if (mcpp::plugins::names::identifier(arg, "arg") != arg)
                    return std::unexpected(std::format(
                        "options::exports[{}] argument name `{}` is not an identifier", i, arg));
                if (detail::is_python_keyword(arg))
                    return std::unexpected(std::format(
                        "options::exports[{}] argument name `{}` is a Python keyword", i, arg));
                for (std::size_t aj = 0; aj < ai; ++aj)
                    if (ex.arg_names[aj] == arg)
                        return std::unexpected(std::format(
                            "options::exports[{}] has two argument names `{}`", i, arg));
            }
        }
    }
    return {};
}

// ─── ctypes emission ───────────────────────────────────────────────────────

namespace detail {

inline void emit_bridge_function(std::string& cpp, const options& opt,
                                 const function_decl& fn) {
    const std::string sym = std::string(detail::resolved_prefix(opt)) + fn.name;
    const std::string call = detail::resolved_cpp_expr(opt, fn);

    cpp += "MCPP_PY_EXPORT ";
    cpp += detail::c_type_name(fn.ret);
    cpp += " ";
    cpp += sym;
    cpp += "(";
    bool first = true;
    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        const auto& p = fn.params[i];
        const std::string pname = "_mcpp_p" + std::to_string(i);
        if (!first) cpp += ", ";
        first = false;
        if (p.type == type_kind::string) {
            cpp += "const char* ";
            cpp += pname;
            cpp += "_ptr, std::size_t ";
            cpp += pname;
            cpp += "_len";
        } else {
            cpp += detail::c_type_name(p.type);
            cpp += " ";
            cpp += pname;
        }
    }
    if (fn.params.empty()) cpp += "void";
    cpp += ") noexcept {\n";
    cpp += "    try {\n";

    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        const auto& p = fn.params[i];
        if (p.type != type_kind::string) continue;
        const std::string pname = "_mcpp_p" + std::to_string(i);
        cpp += "        const std::string ";
        cpp += pname;
        cpp += "_arg = ";
        cpp += pname;
        cpp += "_ptr ? std::string(";
        cpp += pname;
        cpp += "_ptr, ";
        cpp += pname;
        cpp += "_len) : std::string();\n";
    }

    std::string args;
    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        const auto& p = fn.params[i];
        const std::string pname = "_mcpp_p" + std::to_string(i);
        if (!args.empty()) args += ", ";
        if (p.type == type_kind::string) {
            args += pname;
            args += "_arg";
        } else if (p.type == type_kind::bool_) {
            args += pname;
            args += " != 0";
        } else {
            args += pname;
        }
    }
    const std::string invocation = call + "(" + args + ")";

    if (fn.ret == type_kind::void_) {
        cpp += "        ";
        cpp += invocation;
        cpp += ";\n";
    } else if (fn.ret == type_kind::string) {
        // `_mcpp_res`, not `res`: a user function may itself be named `res`,
        // and `const std::string res = res(...)` would shadow the call target.
        cpp += "        const std::string _mcpp_res = ";
        cpp += invocation;
        cpp += ";\n";
        cpp += "        return mcpp_py_make_bytes(_mcpp_res);\n";
    } else {
        cpp += "        return ";
        cpp += detail::python_cast(fn.ret);
        cpp += "(";
        cpp += invocation;
        cpp += ");\n";
    }

    cpp += "    } catch (...) {\n";
    if (fn.ret == type_kind::string) cpp += "        return { nullptr, 0 };\n";
    else if (fn.ret != type_kind::void_) cpp += "        return 0;\n";
    cpp += "    }\n}\n\n";
}

inline void emit_python_function(std::string& py, const options& opt,
                                 const function_decl& fn) {
    const std::string sym = std::string(detail::resolved_prefix(opt)) + fn.name;

    py += "_lib.";
    py += sym;
    py += ".argtypes = [";
    bool first = true;
    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        const auto& p = fn.params[i];
        if (!first) py += ", ";
        first = false;
        if (p.type == type_kind::string) py += "_mcpp_ctypes.c_char_p, _mcpp_ctypes.c_size_t";
        else if (p.type == type_kind::i32) py += "_mcpp_ctypes.c_int32";
        else if (p.type == type_kind::i64) py += "_mcpp_ctypes.c_int64";
        else if (p.type == type_kind::f64) py += "_mcpp_ctypes.c_double";
        else if (p.type == type_kind::bool_) py += "_mcpp_ctypes.c_uint8";
    }
    py += "]\n_lib.";
    py += sym;
    py += ".restype = ";
    py += detail::python_restype(fn.ret);
    py += "\n\n\n";

    py += "def ";
    py += fn.name;
    py += "(";
    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        const auto& p = fn.params[i];
        if (i != 0) py += ", ";
        py += p.name;
        py += ": ";
        py += detail::python_hint(p.type);
    }
    py += ") -> ";
    py += detail::python_hint(fn.ret);
    py += ":\n";
    if (!fn.doc.empty()) {
        py += "    \"\"\"";
        py += detail::escaped_python_doc(fn.doc);
        py += "\"\"\"\n";
    }

    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        const auto& p = fn.params[i];
        if (p.type != type_kind::string) continue;
        py += "    _mcpp_";
        py += p.name;
        py += "_bytes = ";
        py += p.name;
        py += ".encode(\"utf-8\")\n";
    }

    std::string args;
    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        const auto& p = fn.params[i];
        if (!args.empty()) args += ", ";
        if (p.type == type_kind::string) {
            args += "_mcpp_";
            args += p.name;
            args += "_bytes, _mcpp_builtins.len(_mcpp_";
            args += p.name;
            args += "_bytes)";
        } else if (p.type == type_kind::bool_) {
            args += "1 if ";
            args += p.name;
            args += " else 0";
        } else {
            args += p.name;
        }
    }

    if (fn.ret == type_kind::void_) {
        py += "    _lib.";
        py += sym;
        py += "(";
        py += args;
        py += ")\n";
    } else if (fn.ret == type_kind::string) {
        py += "    return _take_string(_lib.";
        py += sym;
        py += "(";
        py += args;
        py += "))\n";
    } else if (fn.ret == type_kind::bool_) {
        py += "    return _mcpp_builtins.bool(_lib.";
        py += sym;
        py += "(";
        py += args;
        py += "))\n";
    } else {
        py += "    return _lib.";
        py += sym;
        py += "(";
        py += args;
        py += ")\n";
    }
    py += "\n\n";
}

} // namespace detail

inline std::string render_ctypes_bridge(const options& opt) {
    const std::string prefix = detail::resolved_prefix(opt);
    std::string cpp;
    cpp += "// Generated by mcpp.rules.python for ";
    cpp += opt.module_name;
    cpp += ". Do not edit.\n";
    cpp += "//\n";
    cpp += "// The `extern \"C\"` boundary Python reaches. The C++ module it wraps is\n";
    cpp += "// untouched: no macro, no include, no visibility attribute there.\n";
    cpp += "\n";
    cpp += "import std;\n";
    cpp += "import ";
    cpp += opt.cpp_module;
    cpp += ";\n\n";

    cpp += "#if defined(_WIN32)\n";
    cpp += "#  define MCPP_PY_EXPORT __declspec(dllexport)\n";
    cpp += "#else\n";
    cpp += "#  define MCPP_PY_EXPORT __attribute__((visibility(\"default\")))\n";
    cpp += "#endif\n\n";

    cpp += "namespace {\n\n";
    cpp += "// Two words: a borrowed pointer and a length. A returned string is a\n";
    cpp += "// heap block this library allocated, and `<prefix>free_string` is the only\n";
    cpp += "// function that releases it -- so Windows never asks Python's CRT to free\n";
    cpp += "// memory this DLL's CRT allocated.\n";
    cpp += "struct mcpp_py_bytes {\n";
    cpp += "    char* data;\n";
    cpp += "    std::size_t len;\n";
    cpp += "};\n\n";
    cpp += "mcpp_py_bytes mcpp_py_make_bytes(std::string_view s) noexcept {\n";
    cpp += "    if (s.empty()) return { nullptr, 0 };\n";
    cpp += "    char* buf = new (std::nothrow) char[s.size()];\n";
    cpp += "    if (!buf) return { nullptr, 0 };\n";
    cpp += "    std::memcpy(buf, s.data(), s.size());\n";
    cpp += "    return { buf, s.size() };\n";
    cpp += "}\n\n";
    cpp += "} // namespace\n\n";

    cpp += "extern \"C\" {\n\n";
    cpp += "MCPP_PY_EXPORT void ";
    cpp += prefix;
    cpp += "free_string(char* ptr) noexcept {\n";
    cpp += "    delete[] ptr;\n";
    cpp += "}\n\n";
    for (std::size_t i = 0; i < opt.functions.size(); ++i)
        detail::emit_bridge_function(cpp, opt, opt.functions[i]);
    cpp += "} // extern \"C\"\n";
    return cpp;
}

inline std::string render_ctypes_wrapper(const options& opt) {
    const std::string prefix = detail::resolved_prefix(opt);
    const std::string library = detail::resolved_library(opt);
    std::string py;
    py += "# Generated by mcpp.rules.python for ";
    py += opt.module_name;
    py += ". Do not edit.\n";
    py += "#\n";
    py += "# A ctypes view of the C ABI `";
    py += opt.cpp_module;
    py += "` was compiled behind. Nothing here needs a Python toolchain at\n";
    py += "# build time; the library is the project's own artifact.\n";
    py += "\n";
    py += "from __future__ import annotations\n\n";
    py += "import builtins as _mcpp_builtins\n";
    py += "import ctypes as _mcpp_ctypes\n";
    py += "import os as _mcpp_os\n";
    py += "from pathlib import Path as _mcpp_Path\n";
    py += "import sys as _mcpp_sys\n\n";
    py += "_HERE = _mcpp_Path(__file__).resolve().parent\n";
    // A wrapper deployed into `deploy_to = "pkg/sub"` sits two directories
    // below the artifact, so the library is looked for beside it and in every
    // directory between it and the artifact.
    const auto depth = mcpp::plugins::names::components(opt.deploy_to).size();
    py += "_ROOTS = [_HERE";
    for (std::size_t i = 1; i <= depth; ++i) {
        py += ", _HERE";
        for (std::size_t k = 0; k < i; ++k) py += " / \"..\"";
    }
    py += "]\n";
    py += "_DLL_DIR_HANDLES: list[object] = []\n\n\n";
    py += "def _load_library(base_name: str) -> _mcpp_ctypes.CDLL:\n";
    py += "    if _mcpp_sys.platform == \"win32\":\n";
    py += "        candidates = [f\"{base_name}.dll\", f\"lib{base_name}.dll\"]\n";
    py += "        if hasattr(_mcpp_os, \"add_dll_directory\"):\n";
    py += "            for _mcpp_root in _ROOTS:\n";
    py += "                if _mcpp_root.is_dir():\n";
    py += "                    _DLL_DIR_HANDLES.append(\n";
    py += "                        _mcpp_os.add_dll_directory(str(_mcpp_root)))\n";
    py += "    elif _mcpp_sys.platform == \"darwin\":\n";
    py += "        candidates = [f\"lib{base_name}.dylib\", f\"{base_name}.dylib\"]\n";
    py += "    else:\n";
    py += "        candidates = [f\"lib{base_name}.so\", f\"{base_name}.so\"]\n";
    py += "\n";
    py += "    for _mcpp_root in _ROOTS:\n";
    py += "        for name in candidates:\n";
    py += "            path = _mcpp_root / name\n";
    py += "            if path.is_file():\n";
    py += "                return _mcpp_ctypes.CDLL(str(path))\n";
    py += "\n";
    py += "    tried = \", \".join(\n";
    py += "        str(_mcpp_root / c) for _mcpp_root in _ROOTS for c in candidates)\n";
    py += "    raise FileNotFoundError(\n";
    py += "        f\"mcpp.rules.python: shared library for '{base_name}' not found \"\n";
    py += "        f\"(tried: {tried})\"\n";
    py += "    )\n\n\n";
    py += "_lib = _load_library(\"";
    py += library;
    py += "\")\n\n\n";
    py += "class _McppBytes(_mcpp_ctypes.Structure):\n";
    py += "    _fields_ = [(\"data\", _mcpp_ctypes.c_void_p), (\"len\", _mcpp_ctypes.c_size_t)]\n\n\n";
    py += "_lib.";
    py += prefix;
    py += "free_string.argtypes = [_mcpp_ctypes.c_void_p]\n";
    py += "_lib.";
    py += prefix;
    py += "free_string.restype = None\n\n\n";
    py += "def _take_string(raw: _McppBytes) -> str:\n";
    py += "    try:\n";
    py += "        if not raw.data or raw.len == 0:\n";
    py += "            return \"\"\n";
    py += "        return _mcpp_ctypes.string_at(raw.data, raw.len).decode(\"utf-8\")\n";
    py += "    finally:\n";
    py += "        if raw.data:\n";
    py += "            _lib.";
    py += prefix;
    py += "free_string(raw.data)\n\n\n";
    for (std::size_t i = 0; i < opt.functions.size(); ++i)
        detail::emit_python_function(py, opt, opt.functions[i]);
    return py;
}

// ─── nanobind emission ─────────────────────────────────────────────────────

inline std::string render_nanobind_entry(const options& opt) {
    const auto surface = detail::resolved_surface(opt);
    std::string cpp;
    cpp += "// Generated by mcpp.rules.python for ";
    cpp += opt.module_name;
    cpp += ". Do not edit.\n";
    cpp += "//\n";
    cpp += "// Every #include is before the first import: GCC rejects a header\n";
    cpp += "// included after an import of a module that declared the same entities,\n";
    cpp += "// and the mixed TU that includes <Python.h> must stay on that side.\n";
    cpp += "\n";
    cpp += "#include <mwrap/nanobind/macros.hpp>\n";
    if (surface == discovery::reflect) cpp += "#include <meta>\n";
    cpp += "\n";
    cpp += "import mcpplibs.mwrap.nanobind;\n";
    if (opt.import_stl) cpp += "import mcpplibs.mwrap.nanobind.stl;\n";
    if (!opt.cpp_module.empty()) {
        cpp += "import ";
        cpp += opt.cpp_module;
        cpp += ";\n";
    }
    if (surface == discovery::manual) {
        // `discovery::manual` compiles `options::manual_entry` directly and
        // generates no entry file, so there is nothing to render here.
        return {};
    }

    cpp += "\nNB_MODULE(";
    cpp += opt.module_name;
    cpp += ", m) {\n";

    if (surface == discovery::reflect) {
        const std::string ns = detail::resolved_namespace(opt);
        cpp += "    constexpr auto context = std::meta::access_context::current();\n";
        cpp += "    static constexpr auto members = std::define_static_array(\n";
        cpp += "        std::meta::members_of(^^";
        cpp += ns;
        cpp += ", context));\n";
        cpp += "    template for (constexpr auto member : members) {\n";
        cpp += "        if constexpr (std::meta::is_function(member)\n";
        cpp += "                      && std::meta::has_identifier(member)) {\n";
        cpp += "            m.def(std::meta::identifier_of(member).data(), &[:member:]);\n";
        cpp += "        }\n";
        cpp += "    }\n";
    } else {
        for (std::size_t i = 0; i < opt.exports.size(); ++i) {
            const auto& ex = opt.exports[i];
            const auto expr = detail::resolved_export_expr(opt, ex);
            // A plain name needs its address; an overload cast, a lambda or an
            // expression that already takes one must not get a second `&`.
            const auto lead = ex.cpp_expr.find_first_not_of(" \t");
            const std::string_view head =
                lead == std::string::npos ? std::string_view()
                                          : std::string_view(ex.cpp_expr).substr(lead);
            const bool already_addressed = !head.empty()
                && (head.starts_with("&") || head.starts_with("static_cast<")
                    || head.starts_with("reinterpret_cast<")
                    || head.starts_with("(") || head.starts_with("["));
            cpp += "    m.def(\"";
            cpp += detail::escaped_cpp_string(ex.name);
            cpp += "\", ";
            if (!already_addressed) cpp += "&";
            cpp += expr;
            for (std::size_t a = 0; a < ex.arg_names.size(); ++a) {
                cpp += ", nanobind::arg(\"";
                cpp += detail::escaped_cpp_string(ex.arg_names[a]);
                cpp += "\")";
            }
            if (!ex.doc.empty()) {
                cpp += ", \"";
                cpp += detail::escaped_cpp_string(ex.doc);
                cpp += "\"";
            }
            cpp += ");\n";
        }
        if (opt.exports.empty())
            cpp += "    // No explicit exports; the project states discovery::manual for its own TU.\n";
    }
    cpp += "}\n";
    return cpp;
}

inline std::string render_pyi_stub(const options& opt) {
    std::string py;
    py += "# Generated by mcpp.rules.python for ";
    py += opt.module_name;
    py += ". Do not edit.\n";
    py += "\n";
    py += "from typing import Any\n\n";
    for (std::size_t i = 0; i < opt.exports.size(); ++i) {
        const auto& ex = opt.exports[i];
        py += "def ";
        py += ex.name;
        py += "(";
        for (std::size_t a = 0; a < ex.arg_names.size(); ++a) {
            if (a != 0) py += ", ";
            py += ex.arg_names[a];
            py += ": Any";
        }
        py += ") -> Any: ...\n";
    }
    return py;
}

// ─── Python SDK discovery ──────────────────────────────────────────────────

namespace detail {

struct python_sdk {
    std::string executable;
    std::string include_dir;
    std::string platinclude_dir;   // Debian/Ubuntu's architecture-specific headers
    std::string library_dir;
    std::string library;
    std::string ext_suffix;
    std::string version;       // "313" on Windows, "3.13" elsewhere
    std::string source;
    bool        found = false;
};

// Runs one interpreter and reads the values the rule needs. NOT INLINE, for
// the reason docs/01-plugin-development.md §4 gives: the body reaches
// mcpplibs.os through tool::capture, and GCC 16 cannot carry it through an
// importer's inline instantiation.
python_sdk probe_interpreter(const std::string& program, std::string_view source);

// The resolved C++ compiler's major version, or 0 when it cannot be read. NOT
// INLINE for the same reason as `probe_interpreter`: the body runs a program
// through `tool::capture`, which reaches mcpplibs.os.
int compiler_major();

inline const mcpp::plugins::tool::spec& uv_spec() {
    static const mcpp::plugins::tool::spec s{
        .who = "mcpp.rules.python",
        .ns = "xim",
        .package = "uv",
        .programs = {"uv"},
        .bin_dirs = {"bin", ""},
        .option = "options::uv",
        .legacy_env = "MCPP_UV",
        .request = false,
    };
    return s;
}

inline const mcpp::plugins::tool::spec& python_spec() {
    // `request = false`: this rule never asks for `xim:python`. The payload is
    // owned by the graph -- `mcpplibs.mwrap.nanobind`'s SDK feature, or the
    // consumer's own `[xlings.workspace]` -- and this rule only reads what the
    // graph already installed.
    static const mcpp::plugins::tool::spec s{
        .who = "mcpp.rules.python",
        .ns = "xim",
        .package = "python",
        .programs = {"python3", "python"},
        .bin_dirs = {"bin", ""},
        .option = "options::python",
        .legacy_env = "MCPP_PYTHON_EXECUTABLE",
        .request = false,
    };
    return s;
}

// NOT INLINE: this body runs a program through mcpp::plugins::tool::capture,
// which reaches mcpplibs.os. docs/01-plugin-development.md §4 makes such a
// function compiled once in this module, with an importer seeing its
// declaration only; an inline body would be instantiated in an importer's BMI
// and GCC 16 fails to read the cluster back.
std::string find_uv_python(const options& opt);

inline std::string find_uv(const options& opt) {
    // A stated choice is the first answer and is not replaced. Otherwise
    // resolve() reads MCPP_UV and `[xlings.overrides]` before PATH is tried;
    // passing `on_path` as the choice would skip both.
    auto stated = mcpp::plugins::tool::resolve(uv_spec(), opt.uv);
    if (stated) return stated.program;
    if (!opt.uv.is_default()) return {};
    auto path = mcpp::plugins::tool::resolve(uv_spec(), mcpp::plugins::tool::on_path("uv"));
    return path ? path.program : std::string();
}

// The interpreter a virtual environment carries, or empty. `bin/python` is
// what a POSIX venv has and `Scripts/python.exe` is what a Windows one does.
inline std::string venv_python(const std::string& venv) {
    namespace fs = std::filesystem;
    for (const char* rel : {"bin/python3", "bin/python", "Scripts/python.exe", "python.exe"}) {
        std::error_code ec;
        const auto p = fs::path(venv) / rel;
        if (fs::is_regular_file(p, ec)) return mcpp::plugins::fs::generic(p);
    }
    return {};
}

// A host interpreter on PATH. The stated choice and the shared environment are
// answered before this in `emit`; this is the last source of the host level.
inline std::string find_host_python() {
    auto path = mcpp::plugins::tool::resolve(python_spec(), mcpp::plugins::tool::on_path());
    return path ? path.program : std::string();
}

// The graph's `xim:python` payload: READ, NEVER REQUESTED. `tool::resolve`
// would ask the engine for a payload declared `provision = "on-request"` (and
// report `pending`); this rule does not own that payload, so it reads
// `mcpp::xpkg_dir` directly and finds the interpreter the graph installed.
inline detail::python_sdk find_xim_python() {
    const std::string root = mcpp::xpkg_dir("xim", "python");
    if (root.empty()) return {};
    const std::string program = mcpp::plugins::tool::program_in_root(python_spec(), root);
    if (program.empty()) return {};
    return probe_interpreter(program, "xim:python");
}

std::string find_uv_python(const options& opt) {
    const std::string uv = find_uv(opt);
    if (uv.empty()) return {};
    const auto printed = mcpp::plugins::tool::capture({uv, "python", "find"});
    if (printed.status != 0) return {};
    std::string path = printed.out;
    while (!path.empty() && (path.back() == '\n' || path.back() == '\r' || path.back() == ' '))
        path.pop_back();
    // uv prints "cpython-3.13..." when it resolved a request; `python find`
    // prints the executable path when one is installed.
    std::error_code ec;
    if (!path.empty() && std::filesystem::is_regular_file(path, ec)) return path;
    return {};
}

inline std::string value_of_line(const std::string& text, std::string_view key) {
    std::size_t i = 0;
    while (i <= text.size()) {
        const auto nl = text.find('\n', i);
        std::string line = text.substr(i, nl == std::string::npos ? std::string::npos : nl - i);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.starts_with(key) && line.size() > key.size() && line[key.size()] == '=')
            return line.substr(key.size() + 1);
        if (nl == std::string::npos) break;
        i = nl + 1;
    }
    return {};
}

int compiler_major() {
    const char* cxx = mcpp::tool("cxx");
    if (cxx == nullptr || *cxx == '\0') return 0;
    const auto printed = mcpp::plugins::tool::capture({cxx, "-dumpversion"}, true);
    if (printed.status != 0) return 0;
    int major = 0;
    for (char c : printed.out) {
        if (c < '0' || c > '9') break;
        major = major * 10 + (c - '0');
    }
    return major;
}

python_sdk probe_interpreter(const std::string& program, std::string_view source) {
    python_sdk sdk;
    if (program.empty()) return sdk;
    static constexpr std::string_view script =
        "import os, sys, sysconfig\n"
        "print('include=' + (sysconfig.get_path('include') or ''))\n"
        "print('platinclude=' + (sysconfig.get_path('platinclude') or ''))\n"
        "print('ext_suffix=' + (sysconfig.get_config_var('EXT_SUFFIX') or ('.pyd' if os.name == 'nt' else '.so')))\n"
        "print('libdir=' + (sysconfig.get_config_var('LIBDIR') or (os.path.join(sys.base_prefix, 'libs') if os.name == 'nt' else '')))\n"
        "print('library=' + ('python%d%d' % (sys.version_info.major, sys.version_info.minor) if os.name == 'nt' else 'python%d.%d' % (sys.version_info.major, sys.version_info.minor)))\n"
        "print('version=%d%d' % (sys.version_info.major, sys.version_info.minor))\n"
        "print('executable=' + sys.executable)\n";
    const auto printed = mcpp::plugins::tool::capture({program, "-c", std::string(script)}, true);
    if (printed.status != 0) return sdk;
    sdk.include_dir = value_of_line(printed.out, "include");
    sdk.platinclude_dir = value_of_line(printed.out, "platinclude");
    sdk.ext_suffix = value_of_line(printed.out, "ext_suffix");
    sdk.library_dir = value_of_line(printed.out, "libdir");
    sdk.library = value_of_line(printed.out, "library");
    sdk.version = value_of_line(printed.out, "version");
    sdk.executable = value_of_line(printed.out, "executable");
    if (sdk.executable.empty()) sdk.executable = program;
    sdk.source = std::string(source);
    std::error_code ec;
    sdk.found = !sdk.include_dir.empty()
             && std::filesystem::is_regular_file(std::filesystem::path(sdk.include_dir) / "Python.h", ec)
             && !sdk.ext_suffix.empty();
    return sdk;
}

bool path_below(const std::string& value, const std::string& root) {
    if (value.empty() || root.empty()) return false;
    const auto normalise = [](const std::string& p) {
        std::error_code ec;
        const auto canonical = std::filesystem::weakly_canonical(std::filesystem::path(p), ec);
        return ec ? std::filesystem::path(p).lexically_normal() : canonical;
    };
    const auto p = normalise(value);
    const auto r = normalise(root);
    const bool windows = std::string_view(mcpp::target_os()) == "windows";
    const auto equal = [windows](const std::filesystem::path& a,
                                 const std::filesystem::path& b) {
        if (!windows) return a == b;
        std::string x = a.string();
        std::string y = b.string();
        for (std::size_t i = 0; i < x.size(); ++i)
            if (x[i] >= 'A' && x[i] <= 'Z') x[i] = static_cast<char>(x[i] - 'A' + 'a');
        for (std::size_t i = 0; i < y.size(); ++i)
            if (y[i] >= 'A' && y[i] <= 'Z') y[i] = static_cast<char>(y[i] - 'A' + 'a');
        return x == y;
    };
    auto pi = p.begin();
    for (auto ri = r.begin(); ri != r.end(); ++ri, ++pi) {
        if (pi == p.end() || !equal(*pi, *ri)) return false;
    }
    return true;
}

} // namespace detail

// ─── emit ──────────────────────────────────────────────────────────────────

inline emitted emit(const options& opt) {
    emitted out;
    const auto problem = validate(opt);
    if (!problem) {
        std::cerr << "mcpp.rules.python: " << problem.error() << "\n";
        return out;
    }

    options o = opt;
    if (o.out_dir.empty()) o.out_dir = std::string(mcpp::out_dir()) + "/python";
    if (o.stage_dir.empty()) o.stage_dir = o.out_dir + "/pkg";
    if (o.deploy_to.empty()) o.deploy_to = ".";

    if (o.mode == binding::ctypes) {
        const std::string cpp = render_ctypes_bridge(o);
        const std::string py = render_ctypes_wrapper(o);
        const std::string bridge_path = o.out_dir + "/" + o.module_name + "_pybridge.cpp";
        const std::string py_path = o.out_dir + "/" + o.module_name + ".py";
        mcpp::plugins::fs::write_if_changed(bridge_path, cpp);
        mcpp::plugins::fs::write_if_changed(py_path, py);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(bridge_path, ec)
            || !std::filesystem::is_regular_file(py_path, ec)) {
            std::cerr << "mcpp.rules.python: cannot write " << bridge_path
                      << " or " << py_path << "\n";
            return out;
        }
        out.entry_cpp = mcpp::plugins::fs::generic(bridge_path);
        out.python_file = mcpp::plugins::fs::generic(py_path);
        out.symbol_prefix = detail::resolved_prefix(o);
        out.ok = true;
        if (o.register_with_build) {
            mcpp::generated(out.entry_cpp.c_str());
            mcpp::deploy(out.python_file.c_str(), o.deploy_to.c_str());
        }
        mcpp::fact("mcpp.plugins.version", std::string(mcpp::plugins::version).c_str());
        mcpp::fact("mcpp.rules.python.backend", "ctypes");
        mcpp::fact("mcpp.rules.python.module", o.module_name.c_str());
        return out;
    }

    // ── binding::nanobind ──────────────────────────────────────────────────
    const auto surface = detail::resolved_surface(o);

    // THE STATIC CRT IS REFUSED BEFORE ANYTHING IS WRITTEN OR REGISTERED.
    // CPython uses the dynamic CRT, and a `/MT` extension would allocate on a
    // heap the interpreter does not share. Checking here rather than after the
    // entry and stub were written means a refused build leaves no side effect.
    if (o.register_with_build
        && std::string_view(mcpp::target_os()) == "windows"
        && std::string_view(mcpp::msvc_crt_linkage()) == "static") {
        mcpp::warning("mcpp.rules.python: the MSVC CRT is static; CPython uses the "
                      "dynamic CRT and a statically linked extension is refused. "
                      "Set the project's CRT to dynamic or use binding::ctypes.");
        return out;
    }

    if (surface == discovery::reflect) {
        const std::string compiler = mcpp::compiler();
        const int major = compiler.starts_with("gcc") ? detail::compiler_major() : 0;
        if (!compiler.starts_with("gcc") || major < 16) {
            mcpp::warning(std::format(
                "mcpp.rules.python: discovery::reflect requires GCC 16 or newer with "
                "-std=c++26 -freflection; this build uses `{}` major {}, and no "
                "binding was generated. State discovery::explicit_list or "
                "discovery::manual instead.",
                compiler.empty() ? "an unknown compiler" : compiler, major).c_str());
            return out;
        }
        if (o.register_with_build) {
            mcpp::cxxflag("-std=c++26");
            mcpp::cxxflag("-freflection");
        }
    }

    // A build program that asked for the files only leaves the graph alone:
    // no flag, no link input, no action, and no environment dependency.
    if (o.register_with_build) {
        mcpp::rerun_if_env_changed("MCPP_PYTHON_INCLUDE_DIR");
        mcpp::rerun_if_env_changed("MCPP_PYTHON_EXECUTABLE");
        mcpp::rerun_if_env_changed("MCPP_PYTHON_LIBRARY_DIR");
        mcpp::rerun_if_env_changed("MCPP_PYTHON_LIBRARY");
        mcpp::rerun_if_env_changed("MCPP_PYTHON_EXT_SUFFIX");
        mcpp::rerun_if_env_changed("VIRTUAL_ENV");
        mcpp::rerun_if_env_changed("MCPP_UV");
    }

    const char* env_include = std::getenv("MCPP_PYTHON_INCLUDE_DIR");
    const char* env_ext_suffix = std::getenv("MCPP_PYTHON_EXT_SUFFIX");
    const char* env_executable = std::getenv("MCPP_PYTHON_EXECUTABLE");
    const char* env_venv = std::getenv("VIRTUAL_ENV");

    detail::python_sdk sdk;

    // ── 1. Explicit build.mcpp options, strict and never replaced ──────────
    if (!o.python_include_dir.empty() && !o.ext_suffix.empty()) {
        // Headers-only cross compilation: no interpreter is run, here or in
        // the artifact action below.
        sdk.include_dir = o.python_include_dir;
        sdk.ext_suffix = o.ext_suffix;
        sdk.source = "options";
        sdk.found = true;
    } else if (!o.python.is_default()) {
        // A stated choice is resolved once, through the tool model, and is
        // never replaced by another source when it fails. This is what makes
        // `tool::root(...)` work and a typo fail by name.
        const auto found = mcpp::plugins::tool::resolve(detail::python_spec(), o.python);
        if (!found) {
            mcpp::warning(mcpp::plugins::tool::describe_missing(
                detail::python_spec(), found).c_str());
            return out;
        }
        sdk = detail::probe_interpreter(found.program, "options::python");
        if (!sdk.found) {
            mcpp::warning(std::format(
                "mcpp.rules.python: options::python resolved to `{}`, but it is not a "
                "Python SDK (no Python.h or EXT_SUFFIX); a stated choice is not "
                "replaced by the shared environment, xim:python, uv or a host "
                "interpreter.",
                found.program).c_str());
            return out;
        }
    } else if (o.python_env != env::none) {
        const bool allow_xim = o.python_env == env::auto_ || o.python_env == env::xim;
        const bool allow_uv = o.python_env == env::auto_ || o.python_env == env::uv;
        const bool allow_host = o.python_env == env::auto_ || o.python_env == env::host;

        // ── 2. Shared environment and virtual environment ──────────────────
        // The same SDK `mcpplibs.mwrap.nanobind` compiles its runtime against.
        if (env_include && *env_include && env_ext_suffix && *env_ext_suffix) {
            sdk.include_dir = env_include;
            sdk.ext_suffix = env_ext_suffix;
            sdk.source = "env";
            sdk.found = true;
        }
        if (!sdk.found && env_executable && *env_executable) {
            // STRICT: a stated interpreter is probed once. If it is not a
            // Python SDK, the build is refused rather than silently moved to
            // xim:python, uv or PATH.
            sdk = detail::probe_interpreter(
                mcpp::plugins::fs::generic(env_executable), "MCPP_PYTHON_EXECUTABLE");
            if (!sdk.found) {
                mcpp::warning(std::format(
                    "mcpp.rules.python: MCPP_PYTHON_EXECUTABLE=`{}` is set, but it is "
                    "not a Python SDK (no Python.h or EXT_SUFFIX). A stated environment "
                    "interpreter is not replaced by xim:python, uv or PATH; unset it or "
                    "point it at a development interpreter.",
                    env_executable).c_str());
                return out;
            }
        }
        if (!sdk.found && env_venv && *env_venv) {
            const std::string program = detail::venv_python(env_venv);
            if (!program.empty()) sdk = detail::probe_interpreter(program, "VIRTUAL_ENV");
        }

        // ── 3. The graph's xim:python payload, read but never requested ────
        if (!sdk.found && allow_xim) sdk = detail::find_xim_python();

        // ── 4. uv, then the host's PATH ────────────────────────────────────
        if (!sdk.found && allow_uv)
            sdk = detail::probe_interpreter(detail::find_uv_python(o), "uv");
        if (!sdk.found && allow_host)
            sdk = detail::probe_interpreter(detail::find_host_python(), "host");
    }

    // Environment overrides are applied AFTER a probe, so an interpreter's
    // sysconfig can never overwrite an explicitly stated directory.
    if (!o.python_include_dir.empty()) sdk.include_dir = o.python_include_dir;
    else if (const char* v = std::getenv("MCPP_PYTHON_INCLUDE_DIR"); v && *v) sdk.include_dir = v;
    if (!o.python_library_dir.empty()) sdk.library_dir = o.python_library_dir;
    else if (const char* v = std::getenv("MCPP_PYTHON_LIBRARY_DIR"); v && *v) sdk.library_dir = v;
    if (!o.python_library.empty()) sdk.library = o.python_library;
    else if (const char* v = std::getenv("MCPP_PYTHON_LIBRARY"); v && *v) sdk.library = v;
    if (!o.ext_suffix.empty()) sdk.ext_suffix = o.ext_suffix;
    else if (const char* v = std::getenv("MCPP_PYTHON_EXT_SUFFIX"); v && *v) sdk.ext_suffix = v;

    if (!sdk.include_dir.empty() && !sdk.ext_suffix.empty()) {
        std::error_code ec;
        sdk.found = std::filesystem::is_regular_file(
            std::filesystem::path(sdk.include_dir) / "Python.h", ec);
    } else {
        sdk.found = false;
    }

    if (!sdk.found) {
        mcpp::warning("mcpp.rules.python: no Python development headers were found. "
                      "State python_include_dir + ext_suffix, set "
                      "MCPP_PYTHON_INCLUDE_DIR/MCPP_PYTHON_EXECUTABLE/"
                      "MCPP_PYTHON_EXT_SUFFIX or VIRTUAL_ENV, declare "
                      "`[xlings.workspace] \"xim:python\" = \"3.13.12\"` (the SDK "
                      "mcpplibs.mwrap.nanobind provides by default), or install uv. "
                      "No native extension was generated.");
        return out;
    }

    // The extension and the dependency's runtime must share one SDK. A local
    // selection while the graph also installed `xim:python` is the one case
    // neither package can see on its own: `build.mcpp` options do not reach
    // `mcpplibs.mwrap.nanobind`'s build program.
    if (detail::sdk_is_consumer_local(sdk.source)) {
        const std::string xpkg = mcpp::xpkg_dir("xim", "python");
        if (!xpkg.empty() && !detail::path_below(sdk.include_dir, xpkg)) {
            mcpp::warning(std::format(
                "mcpp.rules.python: this extension targets the Python SDK at `{}` "
                "({}), but mcpplibs.mwrap.nanobind builds its runtime against "
                "`xim:python` at `{}`. Build-program options do not propagate to that "
                "dependency's own build program, so the two halves of the extension "
                "would use different headers. Share one SDK instead: set "
                "MCPP_PYTHON_EXECUTABLE, VIRTUAL_ENV or MCPP_PYTHON_INCLUDE_DIR, or "
                "declare `[xlings.workspace] \"xim:python\" = \"3.13.12\"`; or disable "
                "the dependency's default SDK with `mcpplibs.mwrap.nanobind = {{ "
                "version = \"3.1.0\", default-features = false, features = [\"runtime\"] }}`.",
                sdk.include_dir, sdk.source, xpkg).c_str());
        }
    }

    std::error_code ec;
    if (surface == discovery::manual) {
        // The project writes its own NB_MODULE TU. The rule still owns the SDK,
        // the link, the suffix and the placement.
        out.entry_cpp = o.manual_entry;
    } else {
        const std::string entry = render_nanobind_entry(o);
        const std::string entry_path = o.out_dir + "/" + o.module_name + "_py_entry.cpp";
        mcpp::plugins::fs::write_if_changed(entry_path, entry);
        if (!std::filesystem::is_regular_file(entry_path, ec)) {
            std::cerr << "mcpp.rules.python: cannot write " << entry_path << "\n";
            return out;
        }
        out.entry_cpp = mcpp::plugins::fs::generic(entry_path);
    }
    out.ext_suffix = sdk.ext_suffix;
    out.python_executable = sdk.executable;
    out.python_include_dir = sdk.include_dir;

    std::string pyi_path;
    if (surface == discovery::explicit_list && o.emit_stub) {
        std::filesystem::create_directories(o.stage_dir, ec);
        pyi_path = o.stage_dir + "/" + o.module_name + ".pyi";
        mcpp::plugins::fs::write_if_changed(pyi_path, render_pyi_stub(o));
        out.python_file = mcpp::plugins::fs::generic(pyi_path);
    }

    if (!o.register_with_build) {
        out.ok = true;
        return out;
    }

    mcpp::include_dir(sdk.include_dir.c_str());
    if (!sdk.platinclude_dir.empty() && sdk.platinclude_dir != sdk.include_dir)
        mcpp::include_dir(sdk.platinclude_dir.c_str());
    if (surface == discovery::manual) mcpp::source(out.entry_cpp.c_str());
    else mcpp::generated(out.entry_cpp.c_str());

    if (std::string_view(mcpp::target_os()) == "windows") {
        mcpp::cxxflag("-DNOMINMAX");
        mcpp::cxxflag("-DWIN32_LEAN_AND_MEAN");
        if (!sdk.library_dir.empty()) mcpp::link_search(sdk.library_dir.c_str());
        if (!sdk.library.empty()) mcpp::link_lib(sdk.library.c_str());
    } else if (std::string_view(mcpp::target_os()) == "macos") {
        mcpp::link_flag("-undefined");
        mcpp::link_flag("dynamic_lookup");
    }
    // Linux deliberately links no libpython: a CPython extension resolves the
    // interpreter's symbols from the process that loaded it.

    std::filesystem::create_directories(o.stage_dir, ec);
    const std::string extension = o.stage_dir + "/" + o.module_name + sdk.ext_suffix;
    {
        const std::string id = "python-extension:" + o.module_name;
        const std::string desc = "PYTHON EXTENSION " + o.module_name;
        const std::string target_token = std::format("${{mcpp.target_file:{}}}",
                                                     detail::resolved_target(o));
        mcpp::action a;
        a.id = id.c_str();
        a.role = mcpp::roles::artifact;
        a.description = desc.c_str();
        // The engine copies the linked file itself: no shell and no host
        // Python, which is what headers-only cross compilation needs.
        a.arg("${mcpp.self}").arg("stage").arg("--output")
         .arg(extension.c_str()).arg(target_token.c_str());
        a.input(target_token.c_str());
        a.output(extension.c_str());
        a.submit();
    }
    out.extension_file = mcpp::plugins::fs::generic(extension);

    if (!out.python_file.empty())
        mcpp::deploy(out.python_file.c_str(), o.deploy_to.c_str());
    mcpp::deploy(out.extension_file.c_str(), o.deploy_to.c_str());

    mcpp::fact("mcpp.plugins.version", std::string(mcpp::plugins::version).c_str());
    mcpp::fact("python.executable", sdk.executable.c_str());
    mcpp::fact("python.include", sdk.include_dir.c_str());
    mcpp::fact("python.ext_suffix", sdk.ext_suffix.c_str());
    mcpp::fact("mcpp.rules.python.backend", "nanobind");
    mcpp::fact("mcpp.rules.python.surface",
               surface == discovery::reflect ? "reflect"
             : surface == discovery::manual ? "manual" : "explicit_list");
    mcpp::fact("mcpp.rules.python.module", o.module_name.c_str());
    out.ok = true;
    return out;
}

} // namespace mcpp::rules::python
