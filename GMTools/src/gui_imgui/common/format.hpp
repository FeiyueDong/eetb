#pragma once

#include "gmtools/gmtools.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gmtools::imgui {

std::string trim(std::string_view text);
std::string upper_ascii(std::string_view text);
std::string displayed_number(double value);
std::string exact_number(double value);

std::optional<double> parse_finite_number(std::string_view text, std::string_view field);
std::optional<std::size_t> parse_positive_index(std::string_view text, std::string_view field);
std::optional<std::vector<std::size_t>> parse_column_list(std::string_view text);
// 比较两个可选数值的实际解释是否等价（含缺失值）；用于避免仅格式不同的
// 输入错误触发数据版本变化。
bool equivalent_optional_number(const std::optional<double>& left,
                                const std::optional<double>& right);

bool compatible_quantity_unit(Quantity quantity, Unit unit);
std::string quantity_text(Quantity quantity);
std::string format_text(FormatId format);

std::string diagnostic_text(const Diagnostics& diagnostics);
std::string trace_title(const Trace& trace, std::size_t channel);
std::string channel_meta_line(const Trace& trace);
std::string timing_text(const Trace& trace);
std::string metadata_text(const Metadata& attributes);
std::string utc_at(const Trace& trace, double elapsed_seconds);
std::string elapsed_to_utc_text(const Trace& trace, double elapsed_seconds);

} // namespace gmtools::imgui
