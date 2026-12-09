#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace data_analysis {

struct Dataset {
    std::vector<std::string> columns;
    std::vector<std::vector<double>> rows;
    std::vector<std::size_t> source_lines{};
};

struct CsvReadResult {
    Dataset data;
    std::size_t missing_rows = 0;
};

Dataset read_csv(const std::filesystem::path& path);
CsvReadResult read_csv(const std::filesystem::path& path, bool skip_missing);

} // namespace data_analysis
