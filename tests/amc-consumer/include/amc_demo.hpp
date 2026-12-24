// The surface AMC imports. `.abic.toml` symbols name these declarations, so a
// rename here and in build.mcpp is a contract change, not a silent pass.
#pragma once

#include <cstdint>

#include "amc_demo_detail.hpp"

struct AmcDemoCounter {
    std::int32_t value;
    amc_demo_detail::step_type step;
};

extern "C" std::int32_t amc_demo_next(AmcDemoCounter *counter);
