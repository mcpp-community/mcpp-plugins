export module fast_ops;

import std;

// The same zero-intrusion module as the explicit_list fixture. Nothing here
// names Python, nanobind or reflection; the binding is entirely the consumer's
// generated entry.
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

inline void raise_if_negative(int value) {
    if (value < 0) throw std::invalid_argument("negative value");
}

} // namespace fast_ops
