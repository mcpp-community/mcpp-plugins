// A header the interface includes. Editing it changes the layout AMC records,
// so the rule watches it (`options::scan_includes`, on by default) and the
// `amc build` edge re-runs.
#pragma once

#include <cstdint>

namespace amc_demo_detail {
using step_type = std::int32_t;
}
