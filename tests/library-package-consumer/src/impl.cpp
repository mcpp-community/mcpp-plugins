module mathkit;

import std;

namespace mathkit {

int add(int a, int b) {
    // Uses the C++ runtime so the shared library needs libstdc++ and glibc,
    // which the package's metadata records as runtime lower bounds.
    const std::string sum = std::to_string(a + b);
    int result = 0;
    for (char c : sum) result = result * 10 + (c - '0');
    return result;
}

}
