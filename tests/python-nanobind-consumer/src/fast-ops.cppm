export module fast_ops;

import std;

// A zero-intrusion C++23 module: no Python header, no marker macro, no
// visibility attribute, no include. The same functions are importable from C++
// and bound by mcpp.rules.python's nanobind backend.
export namespace fast_ops {

inline int add(int a, int b) { return a + b; }

inline double mul(double a, double b) { return a * b; }

inline bool is_even(int n) { return n % 2 == 0; }

inline std::string greet(std::string_view name) {
    std::string out = "Hello, ";
    out += name;
    out += "!";
    return out;
}

inline std::vector<int> doubled(std::vector<int> values) {
    for (auto& value : values) value *= 2;
    return values;
}

// nanobind turns a std::exception-derived error into a Python exception at the
// boundary; the module itself knows nothing about Python.
//
// DELIBERATELY NOT INLINE. On Windows, Clang 23 + MSVC with `import std` and a
// mixed entry TU (Python.h before the module imports) inline this throw and its
// exception machinery into the consumer, and the process dies with 0xC0000374
// (heap corruption). One out-of-line definition keeps the unwind path in the
// module's own object file, where the mixed TU never sees it.
void raise_if_negative(int value) {
    if (value < 0) throw std::invalid_argument("negative value");
}

} // namespace fast_ops
