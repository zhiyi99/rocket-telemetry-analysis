#include "data_analysis/analysis.hpp"

#include <openturns/CorrelationMatrix.hxx>
#include <openturns/Sample.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace data_analysis {

AnalysisResult analyze(const Dataset& dataset)
{
    const auto row_count = dataset.rows.size();
    const auto column_count = dataset.columns.size();
    if (row_count == 0 || column_count == 0) {
        throw std::invalid_argument("需要至少一行数值数据和一个列名。");
    }
    const auto index_limit = std::numeric_limits<OT::UnsignedInteger>::max();
    if (row_count > index_limit / column_count || column_count > index_limit / column_count) {
        throw std::length_error("数据尺寸超出了 OpenTURNS 样本或相关矩阵的索引范围。");
    }
    const auto sample_rows = static_cast<OT::UnsignedInteger>(row_count);
    const auto sample_columns = static_cast<OT::UnsignedInteger>(column_count);

    const double infinity = std::numeric_limits<double>::infinity();
    AnalysisResult result{row_count, {}, {}};
    result.columns.reserve(column_count);
    for (const auto& name : dataset.columns) {
        result.columns.push_back({name, infinity, 0, 0, 0, -infinity, 0, std::nullopt});
    }

    for (const auto& row : dataset.rows) {
        if (row.size() != column_count) {
            throw std::invalid_argument("数据行的字段数与列名数不一致。");
        }
        for (std::size_t column = 0; column < column_count; ++column) {
            const double value = row[column];
            if (!std::isfinite(value)) {
                throw std::invalid_argument("数据中存在非有限数值。");
            }
            auto& stats = result.columns[column];
            stats.minimum = std::min(stats.minimum, value);
            stats.maximum = std::max(stats.maximum, value);
        }
    }

    // Scaling avoids overflow in the moments. Translation preserves small differences in nearly constant columns.
    std::vector<int> exponents(column_count);
    std::vector<double> offsets(column_count);
    for (OT::UnsignedInteger column = 0; column < sample_columns; ++column) {
        const auto& stats = result.columns[column];
        int& exponent = exponents[column];
        std::frexp(std::max(std::abs(stats.minimum), std::abs(stats.maximum)), &exponent);
        offsets[column] = std::scalbn(std::clamp(0.0, stats.minimum, stats.maximum), -exponent);
    }

    OT::Sample sample(sample_rows, sample_columns);
    for (OT::UnsignedInteger row = 0; row < sample_rows; ++row) {
        for (OT::UnsignedInteger column = 0; column < sample_columns; ++column) {
            sample(row, column) = std::scalbn(dataset.rows[row][column], -exponents[column]) - offsets[column];
        }
    }

    const OT::Point means = sample.computeMean();
    const OT::Sample quantiles = sample.computeQuantilePerComponent(OT::Point({0.25, 0.5, 0.75}));
    const OT::Point deviations = sample.computeStandardDeviation();
    for (OT::UnsignedInteger column = 0; column < sample_columns; ++column) {
        auto& stats = result.columns[column];
        const int exponent = exponents[column];
        const double scaled_minimum = std::scalbn(stats.minimum, -exponent);
        const double scaled_maximum = std::scalbn(stats.maximum, -exponent);
        const double offset = offsets[column];
        const auto restore = [=](double value) {
            return std::scalbn(std::clamp(value + offset, scaled_minimum, scaled_maximum), exponent);
        };
        stats.mean = restore(means[column]);
        stats.q1 = restore(quantiles(0, column));
        stats.median = restore(quantiles(1, column));
        stats.q3 = restore(quantiles(2, column));
        if (row_count > 1) {
            const double deviation = stats.minimum == stats.maximum
                ? 0 : std::scalbn(deviations[column], exponent);
            if (!std::isfinite(deviation)) {
                throw std::overflow_error("列“" + stats.name + "”的样本标准差超出了数值表示范围。");
            }
            stats.standard_deviation = deviation;
        }
    }

    result.pearson.assign(column_count, std::vector<std::optional<double>>(column_count));
    if (row_count > 1) {
        const OT::CorrelationMatrix correlations = sample.computeLinearCorrelation();
        for (OT::UnsignedInteger i = 0; i < sample_columns; ++i) {
            if (result.columns[i].minimum == result.columns[i].maximum) {
                continue;
            }
            for (OT::UnsignedInteger j = 0; j <= i; ++j) {
                if (result.columns[j].minimum != result.columns[j].maximum) {
                    const double value = std::clamp(correlations(i, j), -1.0, 1.0);
                    result.pearson[i][j] = result.pearson[j][i] = value;
                }
            }
        }
    }
    return result;
}

}  // namespace data_analysis
