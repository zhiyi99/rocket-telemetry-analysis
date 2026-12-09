#include "data_analysis/telemetry.hpp"

#include <openturns/Sample.hxx>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace data_analysis {
namespace {

std::string_view trim(std::string_view text)
{
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

bool is_time_unit(std::string_view unit)
{
    constexpr std::string_view units[] = {
        "s", "sec", "secs", "second", "seconds", "ms", "msec", "millisecond", "milliseconds",
        "us", u8"µs", u8"μs", "ns", "min", "minute", "minutes", "h", "hour", "hours",
        u8"秒", u8"毫秒", u8"微秒", u8"纳秒", u8"分钟", u8"小时"
    };
    return std::find(std::begin(units), std::end(units), trim(unit)) != std::end(units);
}

std::string_view strip_time_unit(std::string_view header)
{
    constexpr std::string_view bracket_pairs[] = {"()", "[]", u8"（）", u8"【】"};
    for (const auto bracket : bracket_pairs) {
        const auto width = bracket.size() / 2;
        const auto opening = bracket.substr(0, width);
        const auto closing = bracket.substr(width);
        if (header.size() < bracket.size() || header.substr(header.size() - width) != closing) {
            continue;
        }
        const auto start = header.rfind(opening);
        if (start != std::string_view::npos &&
            is_time_unit(header.substr(start + width, header.size() - start - bracket.size()))) {
            return trim(header.substr(0, start));
        }
    }

    const auto separator = header.find_last_of(" \t_-/");
    if (separator != std::string_view::npos && is_time_unit(header.substr(separator + 1))) {
        return trim(header.substr(0, separator));
    }
    return header;
}

bool is_time_header(const std::string& field)
{
    std::string lower = field;
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }

    constexpr std::string_view aliases[] = {
        "t", "time", "timestamp", "elapsed", "elapsed_time", "elapsed time", "elapsed-time",
        "flight_time", "flight time", "flight-time", "mission_time", "mission time",
        u8"时间", u8"时刻", u8"时间戳", u8"采样时间", u8"采集时间", u8"飞行时间", u8"相对时间", u8"遥测时间"
    };
    const auto name = strip_time_unit(trim(lower));
    return std::find(std::begin(aliases), std::end(aliases), name) != std::end(aliases);
}

}  // namespace

std::optional<std::size_t> find_time_column(const Dataset& dataset)
{
    for (std::size_t i = 0; i < dataset.columns.size(); ++i) {
        if (is_time_header(dataset.columns[i])) {
            return i;
        }
    }
    return std::nullopt;
}

SamplingSummary summarize_sampling(const Dataset& dataset, std::size_t time_column)
{
    if (time_column >= dataset.columns.size()) {
        throw std::invalid_argument("时间列超出了数据列范围。");
    }
    if (dataset.rows.size() > std::numeric_limits<OT::UnsignedInteger>::max()) {
        throw std::length_error("数据行数超出了 OpenTURNS 的样本索引范围。");
    }

    SamplingSummary summary;
    OT::Sample positive_intervals(0, 1);
    OT::Point interval(1);
    std::optional<double> previous;
    bool has_unrepresentable_interval = false;
    for (const auto& row : dataset.rows) {
        if (row.size() != dataset.columns.size() || !std::isfinite(row[time_column])) {
            throw std::invalid_argument("时间列存在缺失或无效的数值。");
        }
        const double current = row[time_column];
        if (previous) {
            if (current == *previous) {
                ++summary.duplicate_count;
            } else if (current < *previous) {
                ++summary.backward_count;
            } else {
                interval[0] = current - *previous;
                if (std::isfinite(interval[0])) {
                    positive_intervals.add(interval);
                } else {
                    has_unrepresentable_interval = true;
                }
            }
        }
        previous = current;
    }

    if (positive_intervals.getSize() > 0 && !has_unrepresentable_interval) {
        summary.median_positive_interval = positive_intervals.computeQuantilePerComponent(0.5)[0];
    }
    return summary;
}

}  // namespace data_analysis
