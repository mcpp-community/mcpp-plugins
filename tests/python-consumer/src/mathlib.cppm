// Fixture: a plain C++23 module reached from Python through
// `mcpp.rules.python` (binding::ctypes).
//
// THE LIBRARY ITSELF IS THE ORDINARY ONE. Nothing in this file is for the
// FFI: no macro, no annotation, no Python header, no `extern "C"`. The
// generated glue imports this module and calls its exported functions, and
// `cpp-app/` imports it directly. That is the claim the fixture makes, and
// `ci.yml` greps this file for FFI traces to keep it true.
export module mathlib;

import std;

export namespace mathlib {

// i32 in, i32 out.
inline std::int32_t add(std::int32_t a, std::int32_t b) {
    return a + b;
}

// i64 in, i64 out: the width that is a different C type on Windows.
inline std::int64_t mul_i64(std::int64_t a, std::int64_t b) {
    return a * b;
}

// f64 in, f64 out.
inline double hypotenuse(double a, double b) {
    return std::sqrt(a * a + b * b);
}

// bool out.
inline bool is_even(std::int32_t n) {
    return n % 2 == 0;
}

// bool in, bool out.
inline bool toggle(bool value) {
    return !value;
}

// string_view in (the borrowed form), string out (the allocated form).
inline std::string greet(std::string_view name) {
    std::string out = "Hello, ";
    out += name;
    out += "!";
    return out;
}

// string in by value, twice, so two parameters are expanded in one call.
inline std::string join(std::string a, std::string b) {
    return a + b;
}

// void return, and no parameters.
inline void noop() {}

// Throws inside the library, never at the boundary. The generated `ctypes`
// glue catches it at the `extern "C"` edge and returns the zero sentinel, which
// is the documented contract for this backend.
inline std::int32_t checked_div(std::int32_t a, std::int32_t b) {
    if (b == 0) throw std::domain_error("division by zero");
    return a / b;
}

} // namespace mathlib
