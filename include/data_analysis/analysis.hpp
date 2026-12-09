#pragma once

#include "data_analysis/csv.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace data_analysis {

struct ColumnStatistics {
    std::string name;
    double minimum;
    double q1;
    double median;
    double q3;
    double maximum;
    double mean;
    std::optional<double> standard_deviation;
};

struct AnalysisResult {
    std::size_t row_count;
    std::vector<ColumnStatistics> columns;
    std::vector<std::vector<std::optional<double>>> pearson;
};

AnalysisResult analyze(const Dataset& dataset);

}  // namespace data_analysis
