export module amc_demo.use;

import skl.amc.generated.amc_module_consumer;

export int point_size() {
    return int(skl::amc::generated::amc_module_consumer::demo_Point_ABIX::size);
}
