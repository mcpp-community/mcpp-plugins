#pragma once
#include <cstdint>

struct WasmPoint {
    std::int32_t x;
    std::int32_t y;
};

extern "C" std::int32_t wasm_add(std::int32_t lhs, std::int32_t rhs);
extern "C" WasmPoint wasm_make_point(std::int32_t x, std::int32_t y);
