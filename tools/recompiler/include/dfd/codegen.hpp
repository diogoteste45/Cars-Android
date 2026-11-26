#pragma once
#include "dfd/analysis.hpp"
namespace dfd {
struct GenerateSummary { std::size_t functions{}, unsupported{}; };
GenerateSummary generate_cpp(const Pe&, const Analysis&, const std::filesystem::path& directory);
}
