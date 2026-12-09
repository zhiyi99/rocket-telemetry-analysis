#pragma once

#include "data_analysis/analysis.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace data_analysis {

struct Outlier {
    // Zero-based indexes into the dataset used for detection.
    std::size_t row;
    std::size_t column;
    double value;
    std::optional<double> lower;
    std::optional<double> upper;
};

struct OutlierReport {
    std::vector<Outlier> points;
    std::size_t affected_rows = 0;
};

OutlierReport detect_outliers(const Dataset& dataset, const AnalysisResult& analysis,
                              double multiplier);
Dataset exclude_outlier_rows(const Dataset& dataset, const OutlierReport& report);

}  // namespace data_analysis
