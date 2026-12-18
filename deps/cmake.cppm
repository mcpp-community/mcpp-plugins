// mcpp.deps.cmake -- a CMake subproject, built and installed as a build action
// and mapped into the build.
//
// A project that carries a library as a CMake subproject -- a git submodule, a
// vendored directory -- writes:
//
//   mcpp::deps::cmake::options o;
//   o.source     = "3rdParty/widgets";
//   o.cache_args = { "-DWIDGETS_BUILD_EXAMPLES=OFF" };
//   o.libraries  = { "widgets" };
//   o.shared     = true;
//   return mcpp::deps::cmake::use(o) ? 0 : 1;
//
// and the subproject is configured, built and installed into a prefix under
// this package's output directory by ONE `prepare` action (mcpp's SPEC-007
// R3.3), `cmake -P` over a script this program writes, whose `output_dir` is
// that prefix and whose inputs are the
// subproject's files, so an edit to it rebuilds it and nothing else does. The prefix is then mapped exactly as `mcpp.deps.vcpkg` maps its own:
// include directory, libraries by full path, the shared libraries deployed
// beside the program.
//
// THE COMPILER IS THE PROGRAM'S (0.17.0). What the subproject builds is linked
// into the program, so it is built with the toolset mcpp resolved
// (`mcpp.plugins.toolset`), named by path, with the Ninja generator and mcpp's
// own ninja, and run with the environment the engine runs it with -- a
// toolset from a Visual Studio instance as well (0.18.0; 0.17.0 kept CMake's
// Visual Studio generator there, which compiles one file at a time, and
// `generator_kind::visual_studio` still does). On the MSVC ABI the C runtime
// follows the program's (`CMAKE_MSVC_RUNTIME_LIBRARY`). A project that passes
// either compiler or a toolchain file through `cache_args` decides, and
// `options::toolset` set to `detected` keeps 0.16.0's behaviour -- CMake's
// default generator and the toolset it finds -- until 2027-03-28.
//
// AN INSTALLATION IS BUILT ONCE (0.18.0). The action keeps what it installed
// in a cache outside the package, under a key made of everything the
// installation is made from and no path of the machine: the plugin's version,
// the configure arguments with the subproject's three directories as
// placeholders and each tool by its file name, the toolset's identity,
// CMake's version, the environment CMake reads its compilers and flags from,
// and the SHA-256 of every file of the subproject. An action whose key is
// there copies the installation instead of configuring and compiling -- in
// another checkout, another package, a fresh CI runner. Only compilers the
// engine's toolset identity states are keyed (`chain` and `instance`, the
// ABI's own compilers on the MSVC ABI); an installation whose
// text files name one of its own directories cannot move and is not kept. The
// plan is the same with or without the cache, so a cache that is gone, broken
// or turned off leaves the 0.17.0 behaviour.
//
// `xim:cmake` is declared by this feature; `options::cmake` names another.

export module mcpp.deps.cmake;

import std;
import mcpp;
import mcpp.plugins.progress;
import mcpp.plugins;
import mcpp.deps;
import mcpp.plugins.fs;
import mcpp.plugins.toolset;

export namespace mcpp::deps::cmake {

// Where the subproject installs each kind of file, relative to its prefix.
// A subproject whose `install()` rules nest them (`<prefix>/Widgets/include`)
// names the nesting here.
struct layout {
    std::string include = "include";
    std::string lib     = "lib";
    std::string bin     = "bin";
};

struct options {
    bool progress = false; // optional configure/build/install stage telemetry
    // The subproject's source directory, relative to the package root.
    std::string source;
    // Names the action and the prefix. Empty takes the source directory's name.
    std::string name;
    // `-D…`, `-G …` and any other argument for the configure step.
    std::vector<std::string> cache_args;
    // Prefixes the subproject's `find_package` searches (`CMAKE_PREFIX_PATH`),
    // e.g. `mcpp::rules::qt::root()`.
    std::vector<std::string> prefix_path;
    std::string config = "Release";
    layout dirs;
    // Library names in link order, as `mcpp.deps.vcpkg` takes them.
    std::vector<std::string> libraries;
    // Whether those libraries are shared: decides the file names off Windows
    // and whether the prefix's shared-library directory reaches `mcpp run`
    // and `mcpp pack`.
    bool shared = false;
    // The `cmake` executable (0.19.0: a `tool::choice`, so a path still
    // assigns). Default: the `xim:cmake` payload, or an override of it. A
    // choice made here is not downloaded: the payload is declared on request.
    mcpp::plugins::tool::choice cmake;
    // Files of the prefix placed beside the program, as `mcpp.deps.vcpkg`
    // takes them (`{"bin/tool.cfg", "."}`).
    std::vector<mcpp::plugins::fs::deploy_entry> deploy;
    // Which toolset builds the subproject (0.17.0). The default `resolved` is
    // the toolset mcpp builds the program with, named by path, with the Ninja
    // generator and mcpp's own ninja. `detected` lets CMake find its own
    // toolset, as 0.16.0 did, until 2027-03-28. Compilers or a toolchain file
    // in `cache_args` decide instead. See docs/40-deps.md.
    mcpp::plugins::toolset::choice toolset;
    // Which generator (0.18.0). `default` is Ninja wherever the toolset is
    // named, a Visual Studio instance's included, as vcpkg builds its CMake
    // ports; `ninja` says the same, its 0.17.0 meaning. `visual_studio` keeps
    // CMake's Visual Studio generator on the instance mcpp resolved -- 0.17.0's
    // default -- for a subproject that needs MSBuild; with no instance it is
    // the default.
    enum class generator_kind { default_, ninja, visual_studio };
    generator_kind generator = generator_kind::default_;
    // The C runtime linkage on the MSVC ABI, "static" or "dynamic"
    // (`CMAKE_MSVC_RUNTIME_LIBRARY`). Empty follows the program's C++ runtime
    // contract (`mcpp::msvc_crt_linkage()`).
    std::string crt_linkage;
    // Where installations are kept for reuse (0.18.0): a directory, "off", or
    // empty for `MCPP_DEPS_CMAKE_CACHE`, and then the user's cache directory
    // (`%LOCALAPPDATA%/mcpp-plugins/deps-cmake`,
    // `$XDG_CACHE_HOME/mcpp-plugins/deps-cmake` or
    // `~/.cache/mcpp-plugins/deps-cmake`). Read when the action runs; the place
    // is no part of what is built. See docs/40-deps.md.
    std::string cache;
    // `CMAKE_SYSTEM_NAME` of a build for another target (0.21.0). Empty
    // derives it from the target's system: Linux, Android, Darwin, iOS,
    // Windows, Emscripten, Generic for bare metal, and Linux for an ok image,
    // whose C library is POSIX at the source level.
    std::string system_name;
};

// The `CMAKE_SYSTEM_NAME` of a target system (`mcpp::target_os()`).
inline std::string cmake_system_name(std::string_view os) {
    if (os == "linux" || os == "openkal") return "Linux";
    if (os == "android")    return "Android";
    if (os == "macos")      return "Darwin";
    if (os == "ios")        return "iOS";
    if (os == "windows")    return "Windows";
    if (os == "emscripten") return "Emscripten";
    return "Generic";
}

// The target toolchain, evaluated by CMake and its try_compile projects when
// the action runs. Compiler response files retain the contract's argv words;
// CMake's native option handling escapes each response-file reference for the
// selected generator. A content-derived file name also invalidates commands
// when the arguments change, without rewriting unchanged response files.
inline std::string contract_reader(const std::string& graph_abi_root = {},
                                  const std::vector<std::string>& graph_lib_dirs = {}) {
    std::string text = R"cmake(include_guard(GLOBAL)
set(_mcpp_graph_abi_root @MCPP_GRAPH_ABI_ROOT@)
set(_mcpp_graph_lib_dirs @MCPP_GRAPH_LIB_DIRS@)
if(CMAKE_VERSION VERSION_LESS 3.19)
 message(FATAL_ERROR "mcpp.deps.cmake: target contracts require CMake 3.19 or later")
endif()
if(NOT EXISTS "${MCPP_CONTRACT}")
 message(FATAL_ERROR "mcpp.deps.cmake: missing target build contract '${MCPP_CONTRACT}'; mcpp 2026.10.30.1 and later write it when the action runs")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES MCPP_CONTRACT)
file(READ "${MCPP_CONTRACT}" _mcpp_contract)
string(JSON _mcpp_dialect GET "${_mcpp_contract}" dialect)
if(NOT _mcpp_dialect MATCHES "^(gnu|msvc)$")
 message(FATAL_ERROR "mcpp.deps.cmake: unsupported command dialect '${_mcpp_dialect}'")
endif()
function(_mcpp_encode out _word)
 if(_mcpp_dialect STREQUAL "msvc")
  set(_encoded "\"")
  set(_slashes "")
  string(LENGTH "${_word}" _length)
  if(_length GREATER 0)
   math(EXPR _end "${_length} - 1")
   foreach(_j RANGE ${_end})
    string(SUBSTRING "${_word}" ${_j} 1 _char)
    if(_char STREQUAL [[\]])
     string(APPEND _slashes [[\]])
    else()
     if(_char STREQUAL [["]])
      string(APPEND _encoded "${_slashes}${_slashes}" [[\"]])
     else()
      string(APPEND _encoded "${_slashes}${_char}")
     endif()
     set(_slashes "")
    endif()
   endforeach()
  endif()
  string(APPEND _encoded "${_slashes}${_slashes}\"")
 else()
  string(REPLACE [[\]] [[\\]] _encoded "${_word}")
  string(REPLACE [["]] [[\"]] _encoded "${_encoded}")
  set(_encoded "\"${_encoded}\"")
 endif()
 set(${out} "${_encoded}" PARENT_SCOPE)
endfunction()
function(_mcpp_rsp out mode)
 string(JSON _args GET "${_mcpp_contract}" ${ARGN})
 string(JSON _n LENGTH "${_args}")
 set(_content "")
 set(_prefix "")
 set(_i 0)
 while(_i LESS _n)
  string(JSON _word GET "${_args}" ${_i})
  if(mode STREQUAL "compile" AND NOT _mcpp_graph_abi_root STREQUAL ""
     AND _word STREQUAL "-isystem")
   math(EXPR _ni "${_i} + 1")
   if(_ni LESS _n)
    string(JSON _next GET "${_args}" ${_ni})
    string(FIND "${_next}" "${_mcpp_graph_abi_root}/" _at)
    if(_at EQUAL 0 OR _next STREQUAL _mcpp_graph_abi_root)
     _mcpp_encode(_e1 "${_word}")
     _mcpp_encode(_e2 "${_next}")
     string(APPEND _prefix "${_e1}\n${_e2}\n")
     math(EXPR _i "${_i} + 2")
     continue()
    endif()
   endif()
  endif()
  if(_mcpp_dialect STREQUAL "gnu" AND _word STREQUAL "")
   message(FATAL_ERROR "mcpp.deps.cmake: an empty GNU argument cannot be represented portably in a compiler response file")
  endif()
  _mcpp_encode(_encoded "${_word}")
  string(APPEND _content "${_encoded}\n")
  math(EXPR _i "${_i} + 1")
 endwhile()
 if(mode STREQUAL "link" AND NOT _mcpp_graph_lib_dirs STREQUAL "")
  foreach(_dir IN LISTS _mcpp_graph_lib_dirs)
   if(NOT _dir STREQUAL "")
    _mcpp_encode(_e1 "-L${_dir}")
    _mcpp_encode(_e2 "-Wl,-rpath,${_dir}")
    string(APPEND _prefix "${_e1}\n${_e2}\n")
   endif()
  endforeach()
 endif()
 set(_content "${_prefix}${_content}")
 if(_mcpp_dialect STREQUAL "msvc")
  string(ASCII 239 187 191 _bom)
  string(PREPEND _content "${_bom}")
 endif()
 string(SHA256 _digest "${_mcpp_dialect}:${_content}")
 set(_file "${CMAKE_CURRENT_LIST_DIR}/mcpp-contract-${_digest}.rsp")
 set(_old "")
 if(EXISTS "${_file}")
  file(READ "${_file}" _old)
 endif()
 if(NOT EXISTS "${_file}" OR NOT _old STREQUAL _content)
  file(WRITE "${_file}" "${_content}")
 endif()
 # SHELL uses CMake's UNIX parser on every host; the generator then owns
 # escaping this one argument for its actual native command representation.
 string(REPLACE "'" "'\\''" _quoted "${_file}")
 set(${out} "SHELL:@'${_quoted}'" PARENT_SCOPE)
endfunction()
function(_mcpp_compiler_target out)
 string(JSON _args GET "${_mcpp_contract}" ${ARGN})
 string(JSON _n LENGTH "${_args}")
 set(_target "")
 set(_next FALSE)
 if(_n GREATER 0)
  math(EXPR _last "${_n} - 1")
  foreach(_i RANGE ${_last})
   string(JSON _word GET "${_args}" ${_i})
   if(_next)
    set(_target "${_word}")
    set(_next FALSE)
   elseif(_word STREQUAL "--")
    break()
   elseif(_word STREQUAL "--target" OR _word STREQUAL "-target")
    set(_next TRUE)
   elseif(_word MATCHES "^--?target=(.*)$")
    set(_target "${CMAKE_MATCH_1}")
   endif()
  endforeach()
 endif()
 set(${out} "${_target}" PARENT_SCOPE)
endfunction()
foreach(_lang c cxx asm)
 string(TOUPPER "${_lang}" _upper)
 string(JSON CMAKE_${_upper}_COMPILER GET "${_mcpp_contract}" compile ${_lang} program)
 # Compiler-ID probing does not consume directory compile options. Use the
 # actual compiler argument, not the contract's logical platform alias.
 _mcpp_compiler_target(_target compile ${_lang} args)
 if(NOT _target STREQUAL "")
  set(CMAKE_${_upper}_COMPILER_TARGET "${_target}")
 endif()
 _mcpp_rsp(_option compile compile ${_lang} args)
 add_compile_options("$<$<COMPILE_LANGUAGE:${_upper}>:${_option}>")
endforeach()
string(JSON CMAKE_AR GET "${_mcpp_contract}" link archiver)
_mcpp_rsp(_option link link args)
add_link_options("${_option}")
)cmake";
    auto fill = [&text](std::string_view token, const std::string& value) {
        for (std::size_t at = text.find(token); at != std::string::npos; at = text.find(token, at + value.size()))
            text.replace(at, token.size(), value);
    };
    using mcpp::deps::bracket;
    std::string dirs;
    for (auto const& d : graph_lib_dirs) {
        if (!dirs.empty()) dirs += ';';
        dirs += d;
    }
    fill("@MCPP_GRAPH_ABI_ROOT@", bracket(graph_abi_root));
    fill("@MCPP_GRAPH_LIB_DIRS@", bracket(dirs));
    return text;
}

// The runtime library directories of a graph-supplied C++ ABI package under
// its root: the directories holding libstdc++ itself, found rather than
// spelled so the provider's layout is not repeated here.
inline std::vector<std::string> graph_libstdcxx_dirs(const std::string& root) {
    std::vector<std::string> out;
    if (root.empty()) return out;
    namespace fs = std::filesystem;
    std::error_code ec;
    auto holds = [&](const fs::path& dir) {
        std::error_code de;
        for (fs::directory_iterator it(dir, de), end; !de && it != end; it.increment(de)) {
            if (it->path().filename().string().starts_with("libstdc++")) return true;
        }
        return false;
    };
    auto add = [&](const fs::path& dir) {
        std::error_code de;
        if (!fs::is_directory(dir, de) || !holds(dir)) return;
        const auto s = mcpp::deps::generic(dir);
        if (std::ranges::find(out, s) == out.end()) out.push_back(s);
    };
    const fs::path base(root);
    add(base);
    add(base / "lib");
    add(base / "lib64");
    for (fs::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code de;
        if (!it->is_directory(de)) continue;
        add(it->path());
        add(it->path() / "lib");
        add(it->path() / "lib64");
    }
    std::ranges::sort(out);
    return out;
}

// The toolchain file that hands CMake the two prefixes mcpp passes to its GCC
// payload: both apply to compiler probes and to targets, and user flags (from
// cache_args or the environment) stay intact.
inline std::string gcc_toolchain_file(const std::string& sysroot, const std::string& binutils) {
    std::vector<std::string> flags;
    if (!sysroot.empty()) flags.push_back("--sysroot=" + sysroot);
    if (!binutils.empty()) flags.push_back("-B" + binutils);
    if (flags.empty()) return {};
    using mcpp::deps::bracket;
    std::string list;
    for (auto const& f : flags) {
        if (!list.empty()) list += ' ';
        list += bracket(f);
    }
    std::string text = "# Written by mcpp.deps.cmake: the GCC payload's sysroot and binutils prefixes.\n"
                       "add_compile_options(" + list + ")\n"
                       "add_link_options(" + list + ")\n";
    return text;
}
// The variable a `-D<name>[:<type>]=<value>` argument defines; empty for any
// other argument.
inline std::string_view defined_variable(std::string_view arg) {
    if (!arg.starts_with("-D")) return {};
    arg.remove_prefix(2);
    return arg.substr(0, arg.find_first_of(":="));
}

// Whether the configure arguments define `name`, in the joined form
// (`-D<name>=…`) or the spaced one (`-D <name>=…`).
inline bool defines(std::span<const std::string> args, std::string_view name) {
    for (std::size_t i = 0; i < args.size(); ++i) {
        std::string_view v = defined_variable(args[i]);
        if (args[i] == "-D" && i + 1 < args.size()) v = std::string_view(args[i + 1]).substr(0, args[i + 1].find_first_of(":="));
        if (!v.empty() && v == name) return true;
    }
    return false;
}

// Whether the configure arguments choose the compiler: `CMAKE_C_COMPILER`,
// `CMAKE_CXX_COMPILER` or `CMAKE_TOOLCHAIN_FILE` defined, or `--toolchain`
// (CMake 3.21). By the variable's name (0.18.0): `CMAKE_CXX_COMPILER_LAUNCHER`
// and `CMAKE_C_COMPILER_TARGET` choose nothing.
inline bool chooses_compiler(std::span<const std::string> args) {
    for (std::size_t i = 0; i < args.size(); ++i)
        if (args[i] == "--toolchain" || args[i].starts_with("--toolchain=")) return true;
    return defines(args, "CMAKE_C_COMPILER") || defines(args, "CMAKE_CXX_COMPILER")
        || defines(args, "CMAKE_TOOLCHAIN_FILE");
}

// Whether they choose the generator: `-G`, or `CMAKE_GENERATOR` defined.
// `CMAKE_GENERATOR_PLATFORM`, `_TOOLSET` and `_INSTANCE` refine a generator
// and choose none (0.18.0).
inline bool chooses_generator(std::span<const std::string> args) {
    for (std::size_t i = 0; i < args.size(); ++i)
        if (args[i].starts_with("-G")) return true;
    return defines(args, "CMAKE_GENERATOR");
}

// Generator, architecture, toolset and instance cannot share a CMake cache
// with another selection. Ordinary -D options can change by reconfiguration.
inline std::string generator_key(std::span<const std::string> args) {
    std::string key;
    auto add = [&](std::string_view word) {
        key += std::to_string(word.size()) + ":" + std::string(word);
    };
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (arg.starts_with("-G") || arg.starts_with("-A") || arg.starts_with("-T")) {
            add(arg.substr(0, 2));
            auto value = arg.substr(2);
            if (arg.size() == 2 && i + 1 < args.size()) value = args[++i];
            add(value);
            continue;
        }
        std::string_view definition;
        if (arg == "-D" && i + 1 < args.size()) definition = args[i + 1];
        else if (arg.starts_with("-D")) definition = arg.substr(2);
        const auto name = definition.substr(0, definition.find_first_of(":="));
        if (name != "CMAKE_GENERATOR" && !name.starts_with("CMAKE_GENERATOR_")) continue;
        add(name);
        const auto equals = definition.find('=');
        add(equals == std::string_view::npos ? std::string_view{} : definition.substr(equals + 1));
        if (arg == "-D") ++i;
    }
    return key;
}

// The prefix, by name (SPEC-007 R1.3).
struct prefix {
    std::string root, include, lib, bin;
    // The copies `options::deploy` produced, for a project's own layout.
    std::vector<mcpp::plugins::fs::deployed_file> deployed;
    // How the toolset reached CMake: "instance", "chain" or "detected".
    std::string mechanism;
    explicit operator bool() const { return !root.empty(); }
};

inline mcpp::plugins::tool::found cmake_exe(const options& opt) {
    return mcpp::plugins::tool::resolve(mcpp::deps::cmake_spec("mcpp.deps.cmake"), opt.cmake);
}

namespace detail {

// Stage telemetry is interpreted here, at the adapter that owns CMake.
// The helper invocation isolates optional I/O errors from the actual build.
inline std::string progress_prelude() {
    return R"cmake(
if(DEFINED MCPP_PROGRESS_PHASE)
  set(_file "$ENV{MCPP_ACTION_PROGRESS_FILE}")
  if(NOT _file STREQUAL "")
    file(WRITE "${_file}.tmp" "{\"v\":1,\"seq\":${MCPP_PROGRESS_SEQ},\"phase\":\"${MCPP_PROGRESS_PHASE}\"}")
    file(RENAME "${_file}.tmp" "${_file}" RESULT _ignored)
  endif()
  return()
endif()
function(mcpp_progress phase)
  if("$ENV{MCPP_ACTION_PROGRESS_FILE}" STREQUAL "")
    return()
  endif()
  string(TIMESTAMP _now "%s" UTC)
  get_property(_last GLOBAL PROPERTY _mcpp_progress_time)
  # At most one snapshot per second: short stages may finish between reports.
  if(_last STREQUAL _now)
    return()
  endif()
  get_property(_seq GLOBAL PROPERTY _mcpp_progress_seq)
  if(NOT _seq)
    set(_seq 0)
  endif()
  math(EXPR _seq "${_seq}+1")
  set_property(GLOBAL PROPERTY _mcpp_progress_seq "${_seq}")
  set_property(GLOBAL PROPERTY _mcpp_progress_time "${_now}")
  execute_process(COMMAND "${CMAKE_COMMAND}" "-DMCPP_PROGRESS_PHASE=${phase}"
    "-DMCPP_PROGRESS_SEQ=${_seq}" -P "${CMAKE_CURRENT_LIST_FILE}"
    OUTPUT_QUIET ERROR_QUIET RESULT_VARIABLE _ignored)
endfunction()
)cmake";
}

// The script of a keyed installation: `steps` (configure, build, install) runs
// only when the cache holds no installation with the key. The key is
// computed when the action runs, from `recipe` (the plugin's version, the
// toolset and the keyed arguments), CMake's version, the environment CMake
// reads its compilers and flags from, and the SHA-256 of each file `listed`
// under the source directory. Every step of the cache that fails leaves the
// work to CMake: a copy that fails, an entry that lost a file, a directory
// that cannot be written.
inline std::string cached_steps(const std::string& name, const std::string& source,
                                const std::string& build, const std::string& prefix,
                                const std::string& recipe, const std::string& listed,
                                const std::string& cache, const std::string& steps) {
    std::string text = R"cmake(
# AN INSTALLATION IS BUILT ONCE (mcpp.plugins 0.18.0). An entry of the cache
# whose key is this installation's is copied into the prefix; otherwise CMake
# builds it, and it is kept unless one of its text files names a directory of
# this subproject, which would not hold where the entry is copied to.
set(source @SOURCE@)
set(build @BUILD@)
set(prefix @PREFIX@)
set(recipe @RECIPE@)
set(listed @LISTED@)
set(cache @CACHE@)

function(mcpp_install)
@STEPS@endfunction()

if(cache STREQUAL "")
  set(cache "$ENV{MCPP_DEPS_CMAKE_CACHE}")
endif()
if(cache STREQUAL "")
  if(CMAKE_HOST_WIN32)
    if(NOT "$ENV{LOCALAPPDATA}" STREQUAL "")
      set(cache "$ENV{LOCALAPPDATA}/mcpp-plugins/deps-cmake")
    elseif(NOT "$ENV{APPDATA}" STREQUAL "")
      set(cache "$ENV{APPDATA}/mcpp-plugins/deps-cmake")
    endif()
  elseif(NOT "$ENV{XDG_CACHE_HOME}" STREQUAL "")
    set(cache "$ENV{XDG_CACHE_HOME}/mcpp-plugins/deps-cmake")
  elseif(NOT "$ENV{HOME}" STREQUAL "")
    set(cache "$ENV{HOME}/.cache/mcpp-plugins/deps-cmake")
  endif()
endif()

if(cache STREQUAL "" OR cache STREQUAL "off" OR CMAKE_VERSION VERSION_LESS 3.21)
  mcpp_install()
else()
  file(TO_CMAKE_PATH "${cache}" cache)

  # THE KEY.
  set(sums "")
  string(REPLACE "\n" ";" files "${listed}")
  foreach(f IN LISTS files)
    if(NOT f STREQUAL "")
      file(SHA256 "${source}/${f}" sum)
      string(APPEND sums "${sum} ${f}\n")
    endif()
  endforeach()
  string(SHA256 sums "${sums}")
  set(stated "${recipe}cmake ${CMAKE_VERSION}\n")
  foreach(v IN ITEMS CC CXX CFLAGS CXXFLAGS LDFLAGS RC RCFLAGS CMAKE_TOOLCHAIN_FILE
                     CMAKE_GENERATOR CMAKE_GENERATOR_PLATFORM CMAKE_GENERATOR_TOOLSET)
    if(DEFINED ENV{${v}})
      string(APPEND stated "env ${v}=$ENV{${v}}\n")
    endif()
  endforeach()
  string(APPEND stated "sources ${sums}\n")
  string(SHA256 key "${stated}")
  string(SUBSTRING "${key}" 0 16 key)
  set(entry "${cache}/@NAME@/${key}")

  # A KEPT INSTALLATION. Its files take this build's time, so what compiled
  # against another installation compiles again.
  set(taken FALSE)
  if(EXISTS "${entry}/files.txt")
    file(REMOVE_RECURSE "${prefix}")
    execute_process(COMMAND ${CMAKE_COMMAND} -E copy_directory "${entry}/install" "${prefix}"
                    RESULT_VARIABLE rc)
    if(rc EQUAL 0)
      set(taken TRUE)
      file(STRINGS "${entry}/files.txt" kept ENCODING UTF-8)
      foreach(f IN LISTS kept)
        if(NOT EXISTS "${prefix}/${f}")
          set(taken FALSE)
          break()
        endif()
        file(TOUCH_NOCREATE "${prefix}/${f}")
      endforeach()
    endif()
    if(taken)
      message(STATUS "mcpp.deps.cmake: @NAME@ taken from ${entry}")
    else()
      message(STATUS "mcpp.deps.cmake: ${entry} is incomplete; CMake builds @NAME@")
    endif()
  endif()

  if(NOT taken)
    # From an empty prefix, so what is kept is what this build installed.
    file(REMOVE_RECURSE "${prefix}")
    mcpp_install()

    # ONLY AN INSTALLATION THAT CAN MOVE IS KEPT.
    set(forms "${source}" "${build}" "${prefix}")
    foreach(d IN ITEMS "${source}" "${build}" "${prefix}")
      string(REPLACE "/" "\\" native "${d}")
      list(APPEND forms "${native}")
    endforeach()
    if(CMAKE_HOST_WIN32)
      string(TOLOWER "${forms}" forms)
    endif()
    set(text_files .cmake .pc .la .prl .pri .json .txt .h .hh .hpp .hxx .inl .ipp)
    file(GLOB_RECURSE installed LIST_DIRECTORIES false RELATIVE "${prefix}" "${prefix}/*")
    set(why "")
    foreach(f IN LISTS installed)
      get_filename_component(ext "${f}" LAST_EXT)
      string(TOLOWER "${ext}" ext)
      list(FIND text_files "${ext}" at)
      if(NOT at EQUAL -1)
        file(READ "${prefix}/${f}" content)
        if(CMAKE_HOST_WIN32)
          string(TOLOWER "${content}" content)
        endif()
        foreach(form IN LISTS forms)
          string(FIND "${content}" "${form}" at)
          if(NOT at EQUAL -1)
            set(why "${f} names ${form}")
            break()
          endif()
        endforeach()
        if(NOT why STREQUAL "")
          break()
        endif()
      endif()
    endforeach()

    if(NOT why STREQUAL "")
      message(STATUS "mcpp.deps.cmake: @NAME@ is not kept: its installation cannot move (${why})")
    else()
      string(RANDOM LENGTH 8 tag)
      set(staging "${entry}.${tag}.partial")
      execute_process(COMMAND ${CMAKE_COMMAND} -E copy_directory "${prefix}" "${staging}/install"
                      RESULT_VARIABLE rc)
      if(rc EQUAL 0)
        string(REPLACE ";" "\n" names "${installed}")
        file(WRITE "${staging}/files.txt" "${names}\n")
        file(WRITE "${staging}/entry.txt" "${stated}")
        # A rename is whole or nothing: a reader finds files.txt only in a
        # complete entry. A directory is never renamed onto one that holds
        # files, so of two builds that keep one key the second discards its
        # copy. (`NO_REPLACE` is refused for a directory.)
        file(RENAME "${staging}" "${entry}" RESULT rc)
      endif()
      if(rc EQUAL 0)
        message(STATUS "mcpp.deps.cmake: @NAME@ kept as ${entry}")
      else()
        file(REMOVE_RECURSE "${staging}")
      endif()
    endif()
  endif()
endif()
)cmake";
    auto fill = [&text](std::string_view token, const std::string& value) {
        for (std::size_t at = text.find(token); at != std::string::npos; at = text.find(token, at + value.size()))
            text.replace(at, token.size(), value);
    };
    using mcpp::deps::bracket;
    fill("@STEPS@", steps);
    fill("@SOURCE@", bracket(source));
    fill("@BUILD@", bracket(build));
    fill("@PREFIX@", bracket(prefix));
    fill("@RECIPE@", bracket("\n" + recipe));
    fill("@LISTED@", bracket("\n" + listed));
    fill("@CACHE@", bracket(cache));
    fill("@NAME@", name);
    return text;
}

} // namespace detail

inline prefix use(const options& opt) {
    namespace fs = std::filesystem;
    namespace ts = mcpp::plugins::toolset;
    constexpr std::string_view who = "mcpp.deps.cmake";
    mcpp::fact("mcpp.plugins", std::string(mcpp::plugins::version).c_str());

    std::error_code ec;
    const fs::path source = mcpp::deps::absolute_from_root(opt.source);
    if (opt.source.empty() || !fs::is_regular_file(source / "CMakeLists.txt", ec)) {
        std::cerr << std::format(
            "{}: options::source must name a directory holding CMakeLists.txt; got '{}'.\n"
            "  A git submodule that was not checked out is an empty directory: "
            "`git submodule update --init`.\n", who, opt.source);
        return {};
    }

    // THE TOOLSET. Compilers or a toolchain file among the cache arguments
    // are the project's decision, and so is a generator it names -- each by
    // the argument that states it, not by a substring of another (0.18.0).
    const bool chosen          = chooses_compiler(opt.cache_args);
    const bool generatorChosen = chooses_generator(opt.cache_args);
    const bool visualStudio    = opt.generator == options::generator_kind::visual_studio;
    // A BUILD FOR ANOTHER TARGET IS COMPILED AS THE ENGINE COMPILES IT (0.21.0):
    // the compilers, target words and archiver of the engine's contract, which
    // the action reads when it runs. The toolset this program resolves is the
    // machine's, and a cross build linked with it would not be the target's.
    const std::string targetTriple = mcpp::target(), hostTriple = mcpp::host();
    const bool cross = !chosen && !targetTriple.empty() && !hostTriple.empty()
                       && targetTriple != hostTriple;
    auto resolvedTools = visualStudio ? ts::resolve(opt.toolset) : ts::resolve_named(opt.toolset);
    if (!resolvedTools && !cross) {
        std::cerr << std::format("{}: {}\n", who, resolvedTools.error());
        return {};
    }
    const ts::resolved_tools noTools{};
    const ts::resolved_tools* tools = resolvedTools ? &*resolvedTools : &noTools;
    // A GRAPH-SUPPLIED libstdc++ UNDER CLANG (0.30.0). The toolset names
    // clang++ and Ninja, but what makes the subproject agree with the program
    // is the target side the engine compiles with: the graph package's C++
    // headers before the C library's, `-nostdinc++`, and libstdc++'s own
    // runtime directory on the link. The engine's contract states all of it,
    // so the build reads that contract the way a cross build does.
    const bool graphLibstdcxx = !chosen && !visualStudio
        && tools->how == ts::mechanism::chain && !tools->cxx.empty()
        && tools->cxx_stdlib == "libstdc++" && !tools->cxx_abi_root.empty()
        && std::string_view(mcpp::compiler()) == "clang";
    // A GCC PAYLOAD WITHOUT A SYSROOT PREFIX (0.30.1). A home whose payloads
    // resolve in payload-first mode compiles with `-isysroot <glibc>` and
    // `-idirafter <glibc>/include` plus `-B` and glibc library directories the
    // engine's command lines carry; `toolchain_sysroot()` is empty there. The
    // engine contract states the same target side for a CMake build, so the
    // row uses it rather than a partial handover.
    const bool gccContract = !chosen && !visualStudio
        && tools->how == ts::mechanism::chain && !tools->cxx.empty()
        && !tools->msvc_abi && std::string_view(mcpp::compiler()) == "gcc"
        && tools->sysroot.empty();
    const bool contract = !chosen && (cross || graphLibstdcxx || gccContract);
    const std::string crt = opt.crt_linkage.empty() ? tools->crt : opt.crt_linkage;
    if (!crt.empty() && crt != "static" && crt != "dynamic") {
        std::cerr << std::format("{}: options::crt_linkage is '{}'; it is \"static\" or \"dynamic\".\n",
                                 who, crt);
        return {};
    }
    const std::string ninja = mcpp::ninja_program();
    const bool named    = !contract && !chosen && tools->how == ts::mechanism::chain && !tools->cxx.empty();
    const bool useNinja = (named || contract) && !generatorChosen && !ninja.empty();
    const bool instance = !contract && !chosen && !generatorChosen && tools->how == ts::mechanism::instance;
    const std::string systemName = opt.system_name.empty()
        ? cmake_system_name(mcpp::target_os()) : opt.system_name;

    // One build directory per toolset statement: CMake refuses a cache made
    // with another generator or instance. What 0.16.0 configured stays in
    // `build/`.
    std::string key;
    // A CMake cache configured without a toolchain does not begin loading a
    // newly supplied toolchain on reconfigure. Give this representation its
    // own build directory instead of retaining legacy flattened CMAKE_*_FLAGS.
    if (contract) {
        key = "contract-rsp1;" + targetTriple + ";system;" + systemName;
        if (graphLibstdcxx) key += ";graph-libstdcxx;" + tools->cxx_abi_root;
        if (gccContract) key += ";gcc-payload-first";
    }
    else if (useNinja) key = "ninja;" + tools->identity + ";" + tools->cxx;
    else if (named) key = "named;" + tools->identity + ";" + tools->cxx;
    else if (instance) key = "instance;" + tools->instance_dir + ";" + tools->toolset_version;
    if (const auto generator = generator_key(opt.cache_args); !generator.empty())
        key += ";generator;" + generator;
    const std::string name = opt.name.empty() ? source.filename().string() : opt.name;
    const fs::path base   = fs::path(mcpp::out_dir()) / "deps-cmake" / name;
    const fs::path build  = base / (key.empty() ? std::string("build") : "build-" + mcpp::deps::short_name(key));
    const fs::path root   = base / "install";

    prefix p;
    p.root      = mcpp::deps::generic(root);
    p.include   = mcpp::deps::generic(root / opt.dirs.include);
    p.lib       = mcpp::deps::generic(root / opt.dirs.lib);
    p.bin       = mcpp::deps::generic(root / opt.dirs.bin);
    p.mechanism = contract ? std::string("contract")
                           : std::string(ts::name(named ? ts::mechanism::chain
                                                  : instance ? ts::mechanism::instance : ts::mechanism::detected));

    const auto tool = cmake_exe(opt);
    const std::string cmake = tool.program;
    if (tool.pending()) {
        // Asked for: the engine installs `xim:cmake` and runs this program
        // again, with it. Nothing is planned in this run.
    } else if (cmake.empty()) {
        mcpp::deps::warn(mcpp::plugins::tool::describe_missing(
            mcpp::deps::cmake_spec("mcpp.deps.cmake"), tool) + "\n  So this plan builds nothing.");
    } else {
        // ONE ACTION, THREE STEPS. `cmake -P` runs a script this program
        // writes: configure (every time -- over an existing cache CMake re-runs
        // only what changed, and the arguments may have changed, which is why
        // the action ran at all), then build and install -- or, when the cache
        // holds the installation, a copy of it.
        const std::string stamp  = mcpp::deps::generic(base / (name + ".stamp"));
        const std::string id     = "deps-cmake:" + name;
        const std::string desc   = "CMAKE " + name;
        const fs::path    script = base / (name + ".cmake");
        const fs::path contractScript = base / (name + "-contract.cmake");
        const fs::path toolchainScript = base / (name + "-toolchain.cmake");
        const bool gccToolchain = named && !tools->msvc_abi
            && std::string_view(mcpp::compiler()) == "gcc"
            && (!tools->sysroot.empty() || !tools->binutils_dir.empty());
        using mcpp::deps::bracket;
        // Each configure argument, and the same argument as the cache key
        // states it: with no path of this machine. The subproject's three
        // directories are placeholders; a tool is its file name, the toolset
        // identity stating its version; the Visual Studio instance is the
        // toolset it provides.
        std::vector<std::string> configure, keyed;
        auto arg  = [&](std::string a, std::string k) { configure.push_back(std::move(a)); keyed.push_back(std::move(k)); };
        auto same = [&](const std::string& a) { arg(a, a); };
        auto tool = [&](const char* variable, const std::string& path) {
            arg(std::string("-D") + variable + "=" + path,
                std::string("-D") + variable + "=<" + fs::path(path).filename().string() + ">");
        };
        const std::string sourceS = mcpp::deps::generic(source), buildS = mcpp::deps::generic(build);
        same("-S"); arg(sourceS, "<source>");
        same("-B"); arg(buildS, "<build>");
        arg("-DCMAKE_INSTALL_PREFIX=" + p.root, "-DCMAKE_INSTALL_PREFIX=<prefix>");
        same("-DCMAKE_BUILD_TYPE=" + opt.config);
        if (!opt.prefix_path.empty()) {
            std::string joined;
            for (auto const& d : opt.prefix_path) {
                if (!joined.empty()) joined += ';';
                joined += mcpp::deps::generic(mcpp::deps::absolute_from_root(d));
            }
            same("-DCMAKE_PREFIX_PATH=" + joined);
        }
        if (useNinja) {
            same("-G");
            same("Ninja");
            tool("CMAKE_MAKE_PROGRAM", ts::forward(ninja));
        }
        if (named) {
            tool("CMAKE_C_COMPILER", tools->cc);
            tool("CMAKE_CXX_COMPILER", tools->cxx);
            if (tools->msvc_abi) {
                if (!tools->rc.empty()) tool("CMAKE_RC_COMPILER", tools->rc);
                if (!tools->mt.empty()) tool("CMAKE_MT", tools->mt);
                if (!tools->ld.empty()) tool("CMAKE_LINKER", tools->ld);
            } else if (!tools->ar.empty()) {
                tool("CMAKE_AR", tools->ar);
            }
        }
        if (gccToolchain) {
            arg("-DCMAKE_TOOLCHAIN_FILE=" + mcpp::deps::generic(toolchainScript),
                "-DCMAKE_TOOLCHAIN_FILE=<toolchain>");
            mcpp::plugins::fs::write_if_changed(toolchainScript,
                gcc_toolchain_file(tools->sysroot, tools->binutils_dir));
            keyed.push_back("toolchain gcc");
        }
        if (instance) {
            // CMake's documented selection of a Visual Studio instance and of
            // a toolset version within it.
            arg("-DCMAKE_GENERATOR_INSTANCE=" + tools->instance_dir, "-DCMAKE_GENERATOR_INSTANCE=<instance>");
            if (!tools->toolset_version.empty() && tools->toolset_version != tools->instance_default) {
                same("-T");
                same("version=" + tools->toolset_version);
            }
        }
        // The C runtime follows the program's (CMake 3.15+, policy CMP0091).
        if (tools->msvc_abi && !crt.empty() && !defines(opt.cache_args, "CMAKE_MSVC_RUNTIME_LIBRARY")) {
            same("-DCMAKE_POLICY_DEFAULT_CMP0091=NEW");
            same(std::string("-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>")
                 + (crt == "dynamic" ? "DLL" : ""));
        }
        for (auto const& x : opt.cache_args) same(x);
        if (contract) {
            if (cross) same("-DCMAKE_SYSTEM_NAME=" + systemName);
            // Compiler probes need no executable startup files or link
            // runtime; subproject targets retain their actual target kind.
            same("-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY");
            arg("-DCMAKE_TOOLCHAIN_FILE=" + mcpp::deps::generic(contractScript),
                "-DCMAKE_TOOLCHAIN_FILE=<contract>");
            const auto graphDirs = graphLibstdcxx
                ? graph_libstdcxx_dirs(tools->cxx_abi_root)
                : std::vector<std::string>{};
            mcpp::plugins::fs::write_if_changed(contractScript,
                contract_reader(graphLibstdcxx ? tools->cxx_abi_root : std::string{}, graphDirs));
            keyed.push_back("contract " + targetTriple);
            if (graphLibstdcxx) keyed.push_back("graph-libstdcxx");
        }

        std::string steps;
        if (opt.progress) steps += "mcpp_progress(configure)\n";
        steps += "execute_process(COMMAND ${CMAKE_COMMAND}";
        for (auto const& x : configure) steps += "\n    " + bracket(x);
        if (contract) steps += "\n    \"-DMCPP_CONTRACT:FILEPATH=${MCPP_CONTRACT}\"";
        steps += "\n    RESULT_VARIABLE rc)\n"
                 "if(NOT rc EQUAL 0)\n  message(FATAL_ERROR \"configure exited ${rc}\")\nendif()\n"
                 + (opt.progress ? std::string("mcpp_progress(build-install)\n") : std::string{}) +
                 "execute_process(COMMAND ${CMAKE_COMMAND} --build " + bracket(buildS) +
                 " --config " + bracket(opt.config) + " --target install --parallel\n    RESULT_VARIABLE rc)\n"
                 "if(NOT rc EQUAL 0)\n  message(FATAL_ERROR \"build and install exited ${rc}\")\nendif()\n";
        std::string text = "# Written by mcpp.deps.cmake: configure, build and install " + name + ".\n"
                           "# toolset: " + (contract ? std::string("the engine's contract for ") + targetTriple
                                                     : ts::describe(*tools)) + "\n";
        if (opt.progress) text = detail::progress_prelude() + text;
        const auto files = mcpp::deps::files_under(source);
        // A key states the compilers through the toolset's identity. On the
        // MSVC ABI that is the MSVC toolset, which a row compiler (clang-cl,
        // `compiler::row`) is not, so such an installation is not kept.
        // A contract build is not kept either: its compilers are named by the
        // contract when the action runs, after this key is written.
        const bool identified = !contract
            && (instance || (named && (!tools->msvc_abi || opt.toolset.cc == ts::compiler::abi_native)));
        if (!identified || opt.cache == "off") {
            text += steps;
        } else {
            std::string recipe = std::format("mcpp.plugins {}\ntoolset {} ({})\nconfig {}\n",
                                             mcpp::plugins::version, tools->identity, ts::name(tools->how),
                                             opt.config);
            for (auto const& k : keyed) recipe += "arg " + k + "\n";
            std::string listed;
            for (auto const& f : files) listed += fs::path(f).lexically_relative(source).generic_string() + "\n";
            const std::string cache = opt.cache.empty() ? std::string()
                                                        : mcpp::deps::generic(mcpp::deps::absolute_from_root(opt.cache));
            text += detail::cached_steps(name, sourceS, buildS, p.root, recipe, listed, cache, steps);
        }
        mcpp::plugins::fs::write_if_changed(script, text);
        const std::string scriptS = mcpp::deps::generic(script);
        mcpp::action a;
        mcpp::plugins::progress::enable(a, opt.progress);
        a.id          = id.c_str();
        a.role        = mcpp::roles::prepare;
        a.description = desc.c_str();
        a.arg(cmake.c_str());
        if (contract) a.arg("-DMCPP_CONTRACT=${mcpp.contract}");
        a.arg("-P").arg(scriptS.c_str());
        // Named tools run with the environment the engine runs them with, and
        // their directories first on PATH.
        if (named || graphLibstdcxx || gccContract) {
            for (auto const& [k, v] : tools->env) a.env(k.c_str(), v.c_str());
            if (!tools->path_dirs.empty()) {
                const char sep = ts::path_separator();
                std::string path;
                for (auto const& d : tools->path_dirs) {
                    if (!path.empty()) path += sep;
                    std::string n = d;
                    if (ts::host_is_windows())
                        for (std::size_t i = 0; i < n.size(); ++i) if (n[i] == '/') n[i] = '\\';
                    path += n;
                }
                const char* cur = std::getenv("PATH");
                if (cur && *cur) { path += sep; path += cur; }
                a.env("PATH", path.c_str());
            }
        }
        a.input(cmake.c_str());
        a.input(scriptS.c_str());
        if (contract) a.input(mcpp::deps::generic(contractScript).c_str());
        if (gccToolchain) a.input(mcpp::deps::generic(toolchainScript).c_str());
        for (auto const& f : files) a.input(f.c_str());
        mcpp::deps::watch_tree(source);
        a.output(stamp.c_str());
        a.output_dir(p.root.c_str());
        a.submit();
        p.deployed = mcpp::plugins::fs::deploy_after("deps-cmake-" + name, stamp, fs::path(p.root), opt.deploy);
    }

    mcpp::include_dir(p.include.c_str());
    mcpp::deps::link_libraries(root / opt.dirs.lib, opt.libraries, opt.shared);
    if (opt.shared) mcpp::deps::runtime_directory(p.bin, p.lib);
    return p;
}

} // namespace mcpp::deps::cmake
