#pragma once
#include <cstdint>

namespace dfd::software {
using Present = bool (*)(const std::uint32_t*, unsigned, unsigned, void*);
void set_present(Present present, void* context);
}
