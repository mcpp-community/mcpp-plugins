// Fixture: the C++ consumer of `mathlib`, with no FFI in sight.
//
// It imports the module directly and links the shared library the Python
// wrapper also loads. Every assertion below is about the module's own
// interface, so a regression in the generated glue cannot hide behind it.
import std;
import mathlib;

int main() {
    if (mathlib::add(17, 25) != 42) return 1;
    if (mathlib::mul_i64(1'000'000'000'000LL, 3) != 3'000'000'000'000LL) return 2;
    if (std::abs(mathlib::hypotenuse(3.0, 4.0) - 5.0) > 1e-12) return 3;
    if (!mathlib::is_even(42)) return 4;
    if (mathlib::is_even(41)) return 5;
    if (mathlib::toggle(true) != false) return 6;
    if (mathlib::greet("mcpp") != "Hello, mcpp!") return 7;
    if (mathlib::join("a", "b") != "ab") return 8;
    mathlib::noop();
    std::cout << "cpp-app ok\n";
    return 0;
}
