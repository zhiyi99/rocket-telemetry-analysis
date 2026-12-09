#include "data_analysis/outliers.hpp"

#include "data_analysis/telemetry.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace data_analysis {
namespace {

struct Fences {
    std::optional<double> lower;
    std::optional<double> upper;
};

std::optional<double> finite_bound(double bound)
{
    if (std::isfinite(bound)) {
        return bound;
    }
    return std::nullopt;
}

Fences compute_fences(double q1, double q3, double multiplier)
{
    if (!std::isfinite(q1) || !std::isfinite(q3) || q1 > q3) {
        throw std::invalid_argument(u8"四分位数无效，无法计算异常值边界。");
    }
    const double spread = q3 - q1;
    if (std::isfinite(spread)) {
        return {finite_bound(std::fma(-multiplier, spread, q1)),
                finite_bound(std::fma(multiplier, spread, q3))};
    }

    // Half-scale the quartiles before subtracting when their full spread overflows.
    const double half_spread = q3 * 0.5 - q1 * 0.5;
    return {finite_bound(std::scalbn(std::fma(-multiplier, half_spread, q1 * 0.5), 1)),
            finite_bound(std::scalbn(std::fma(multiplier, half_spread, q3 * 0.5), 1))};
}

}  // namespace

OutlierReport detect_outliers(const Dataset& dataset, const AnalysisResult& analysis,
                              double multiplier)
{
    if (!std::isfinite(multiplier) || multiplier <= 0.0) {
        throw std::invalid_argument(u8"异常检测倍数必须是有限正数。");
    }
    if (dataset.rows.size() != analysis.row_count || dataset.columns.size() != analysis.columns.size()) {
        throw std::invalid_argument(u8"异常检测需要同一份数据的分析结果。");
    }

    OutlierReport report;
    if (dataset.rows.size() < 4) {
        return report;
    }

    const auto time_column = find_time_column(dataset);
    std::vector<Fences> fences(dataset.columns.size());
    for (std::size_t column = 0; column < fences.size(); ++column) {
        if (time_column != column) {
            const auto& stats = analysis.columns[column];
            fences[column] = compute_fences(stats.q1, stats.q3, multiplier);
        }
    }

    for (std::size_t row = 0; row < dataset.rows.size(); ++row) {
        const auto& values = dataset.rows[row];
        if (values.size() != dataset.columns.size()) {
            throw std::invalid_argument(u8"数据行的字段数与列名数不一致。");
        }
        const auto points_before = report.points.size();
        for (std::size_t column = 0; column < fences.size(); ++column) {
            const auto& fence = fences[column];
            const double value = values[column];
            if ((fence.lower && value < *fence.lower) || (fence.upper && value > *fence.upper)) {
                report.points.push_back({row, column, value, fence.lower, fence.upper});
            }
        }
        if (report.points.size() != points_before) {
            ++report.affected_rows;
        }
    }
    return report;
}

Dataset exclude_outlier_rows(const Dataset& dataset, const OutlierReport& report)
{
    if (!dataset.source_lines.empty() && dataset.source_lines.size() != dataset.rows.size()) {
        throw std::invalid_argument(u8"原始行号与数据行数不一致。");
    }

    std::vector<bool> excluded(dataset.rows.size());
    for (const auto& outlier : report.points) {
        if (outlier.row >= dataset.rows.size()) {
            throw std::invalid_argument(u8"异常记录指向不存在的数据行。");
        }
        excluded[outlier.row] = true;
    }

    const auto remaining = static_cast<std::size_t>(std::count(excluded.begin(), excluded.end(), false));
    Dataset filtered{dataset.columns, {}, {}};
    filtered.rows.reserve(remaining);
    filtered.source_lines.reserve(remaining);
    for (std::size_t row = 0; row < dataset.rows.size(); ++row) {
        if (!excluded[row]) {
            filtered.rows.push_back(dataset.rows[row]);
            filtered.source_lines.push_back(dataset.source_lines.empty() ? row + 1 : dataset.source_lines[row]);
        }
    }
    return filtered;
}

}  // namespace data_analysis
