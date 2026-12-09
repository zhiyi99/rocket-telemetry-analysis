#include "data_analysis/csv.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace data_analysis {
namespace {

struct Field {
    std::string text;
    std::size_t line;
    bool quoted = false;
};

struct Record {
    std::vector<Field> fields;
    std::size_t last_line;
};

enum class FieldState { Unquoted, Quoted, AfterQuote };

[[noreturn]] void format_error(std::size_t line, std::size_t column, const char* detail)
{
    throw std::runtime_error("CSV 第 " + std::to_string(line) + " 行第 " +
                             std::to_string(column) + " 列" + detail);
}

std::string_view trim(std::string_view text)
{
    constexpr std::string_view spaces = " \t\r\n";
    const auto first = text.find_first_not_of(spaces);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(spaces) - first + 1);
}

bool valid_utf8_header(std::string_view text)
{
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        if (first < 0x80) {
            if (first == 0) {
                return false;
            }
            continue;
        }

        std::size_t remaining;
        std::uint32_t code_point;
        std::uint32_t minimum;
        if (first >= 0xC2 && first <= 0xDF) {
            remaining = 1;
            code_point = first & 0x1F;
            minimum = 0x80;
        } else if (first >= 0xE0 && first <= 0xEF) {
            remaining = 2;
            code_point = first & 0x0F;
            minimum = 0x800;
        } else if (first >= 0xF0 && first <= 0xF4) {
            remaining = 3;
            code_point = first & 0x07;
            minimum = 0x10000;
        } else {
            return false;
        }

        if (remaining > text.size() - i) {
            return false;
        }
        for (std::size_t j = 0; j < remaining; ++j) {
            const auto next = static_cast<unsigned char>(text[i++]);
            if ((next & 0xC0) != 0x80) {
                return false;
            }
            code_point = (code_point << 6) | (next & 0x3F);
        }
        if (code_point < minimum || code_point > 0x10FFFF ||
            (code_point >= 0xD800 && code_point <= 0xDFFF)) {
            return false;
        }
    }
    return true;
}

void check_read(const std::istream& input)
{
    if (input.bad() || (input.fail() && !input.eof())) {
        throw std::runtime_error("读取 CSV 文件时发生错误。");
    }
}

void skip_utf8_bom(std::istream& input)
{
    if (input.peek() != 0xEF) {
        return;
    }

    const int first = input.get();
    const int second = input.get();
    const int third = input.get();
    check_read(input);
    if (first != 0xEF || second != 0xBB || third != 0xBF) {
        input.clear();
        input.seekg(0);
        check_read(input);
    }
}

std::optional<Record> read_record(std::istream& input, std::size_t& line)
{
    constexpr int eof = std::char_traits<char>::eof();
    if (input.peek() == eof) {
        check_read(input);
        return std::nullopt;
    }

    Record record{std::vector<Field>{{{}, line}}, line};
    FieldState state = FieldState::Unquoted;
    for (;;) {
        auto& field = record.fields.back();
        int byte = input.get();
        if (byte == eof) {
            check_read(input);
            if (state == FieldState::Quoted) {
                format_error(field.line, record.fields.size(), "的引号字段缺少结束引号。");
            }
            record.last_line = line;
            return record;
        }
        if (byte == '\r') {
            if (input.peek() == '\n') {
                input.get();
            }
            byte = '\n';
        }

        if (state == FieldState::Quoted) {
            if (byte == '"') {
                state = FieldState::AfterQuote;
            } else {
                field.text.push_back(static_cast<char>(byte));
                if (byte == '\n') {
                    ++line;
                }
            }
        } else if (byte == '\n') {
            record.last_line = line++;
            return record;
        } else if (byte == ',') {
            record.fields.push_back({{}, line});
            state = FieldState::Unquoted;
        } else if (state == FieldState::AfterQuote) {
            if (byte != '"') {
                format_error(line, record.fields.size(), "的结束引号后出现了意外字符。");
            }
            field.text.push_back('"');
            state = FieldState::Quoted;
        } else if (byte == '"') {
            if (!field.text.empty()) {
                format_error(line, record.fields.size(), "的引号必须位于字段开头。");
            }
            field.quoted = true;
            state = FieldState::Quoted;
        } else {
            field.text.push_back(static_cast<char>(byte));
        }
    }
}

bool blank(const Record& record)
{
    return record.fields.size() == 1 && !record.fields.front().quoted &&
           trim(record.fields.front().text).empty();
}

bool missing_field(std::string_view text)
{
    text = trim(text);
    if (text.empty()) {
        return true;
    }
    if (text.size() > 4) {
        return false;
    }

    char lower[4];
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        lower[i] = c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
    }
    const std::string_view token(lower, text.size());
    return token == "na" || token == "n/a" || token == "null" || token == "nan";
}

double parse_number(const Field& field, std::size_t column)
{
    auto text = trim(field.text);
    if (text.empty()) {
        format_error(field.line, column, "缺少数值。");
    }
    if (text.size() > 1 && text.front() == '+' && text[1] != '-') {
        text.remove_prefix(1);
    }

    double value = 0.0;
    const char* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value, std::chars_format::general);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(value)) {
        format_error(field.line, column, "必须是有限数值。");
    }
    return value;
}

void read_header(const Record& record, Dataset& data)
{
    std::unordered_set<std::string> seen;
    data.columns.reserve(record.fields.size());
    for (std::size_t i = 0; i < record.fields.size(); ++i) {
        const auto& field = record.fields[i];
        const std::string name(trim(field.text));
        if (name.empty()) {
            format_error(field.line, i + 1, "缺少列名。");
        }
        if (!valid_utf8_header(name)) {
            format_error(field.line, i + 1, "包含无效列名，请用 UTF-8 编码保存文件。");
        }
        if (!seen.insert(name).second) {
            format_error(field.line, i + 1, "的列名重复。");
        }
        data.columns.push_back(name);
    }
}

std::optional<std::vector<double>> read_row(const Record& record, std::size_t width, bool skip_missing)
{
    if (record.fields.size() < width) {
        format_error(record.last_line, record.fields.size() + 1, "缺少字段，列数少于表头。");
    }
    if (record.fields.size() > width) {
        format_error(record.fields[width].line, width + 1, "是多余字段，列数超过表头。");
    }

    std::vector<double> row;
    row.reserve(width);
    bool has_missing = false;
    for (std::size_t i = 0; i < width; ++i) {
        const auto& field = record.fields[i];
        if (skip_missing && missing_field(field.text)) {
            has_missing = true;
        } else {
            row.push_back(parse_number(field, i + 1));
        }
    }
    if (has_missing) {
        return std::nullopt;
    }
    return row;
}

} // namespace

Dataset read_csv(const std::filesystem::path& path)
{
    return read_csv(path, false).data;
}

CsvReadResult read_csv(const std::filesystem::path& path, bool skip_missing)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("无法打开 CSV 文件。");
    }
    skip_utf8_bom(input);

    CsvReadResult result;
    auto& data = result.data;
    std::size_t line = 1;
    while (const auto record = read_record(input, line)) {
        if (blank(*record)) {
            continue;
        }
        if (data.columns.empty()) {
            read_header(*record, data);
        } else if (auto row = read_row(*record, data.columns.size(), skip_missing)) {
            data.rows.push_back(std::move(*row));
            data.source_lines.push_back(record->fields.front().line);
        } else {
            ++result.missing_rows;
        }
    }
    if (data.columns.empty()) {
        throw std::runtime_error("CSV 缺少表头。");
    }
    if (data.rows.empty()) {
        if (result.missing_rows != 0) {
            throw std::runtime_error("CSV 的数据行均含缺失值，跳过后没有可用数据。");
        }
        throw std::runtime_error("CSV 表头之后缺少数据行。");
    }
    return result;
}

} // namespace data_analysis
