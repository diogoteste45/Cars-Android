#pragma once
#include "cars/analysis.hpp"
namespace cars {
struct GenerateSummary { std::size_t functions{}, unsupported{}; };
GenerateSummary generate_cpp(const Pe&, const Analysis&, const std::filesystem::path& directory);
}
