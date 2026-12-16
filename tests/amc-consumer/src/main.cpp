#include "amc_demo.hpp"

extern "C" std::int32_t amc_demo_next(AmcDemoCounter *counter) {
    counter->value += counter->step;
    return counter->value;
}

int main() {
    AmcDemoCounter counter{0, 3};
    return amc_demo_next(&counter) == 3 ? 0 : 1;
}
