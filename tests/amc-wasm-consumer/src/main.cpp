#include "wasm_api.hpp"

extern "C" std::int32_t wasm_add(std::int32_t lhs, std::int32_t rhs) { return lhs + rhs; }

extern "C" WasmPoint wasm_make_point(std::int32_t x, std::int32_t y) { return {x, y}; }

int main() { return wasm_add(2, 3) == 5 ? 0 : 1; }
