#include <greet.h>

#include <cstdio>

int main() {
    std::printf("cmake-graph-stdlib: greet says %d (%s)\n", greet_answer(), greet_text());
    return greet_answer() == 42 ? 0 : 1;
}
