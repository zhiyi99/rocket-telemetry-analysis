#pragma once

#include "data_analysis/csv.hpp"

#include <cstddef>
#include <optional>

namespace data_analysis {

struct SamplingSummary {
    std::size_t duplicate_count = 0;
    std::size_t backward_count = 0;
    std::optional<double> median_positive_interval;
};

std::optional<std::size_t> find_time_column(const Dataset& dataset);

// Compares adjacent rows in file order. The interval uses the selected column's units.
SamplingSummary summarize_sampling(const Dataset& dataset, std::size_t time_column);

}  // namespace data_analysis
