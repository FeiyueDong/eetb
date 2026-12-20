#pragma once

#include "data.hpp"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mdc {

enum class ExportFormat { Csv, Txt };
enum class InvalidSamplePolicy { Reject, WriteNaN, WriteZero };

struct ExportSettings {
    ExportFormat format{ExportFormat::Csv};
    bool include_header{false};  // CSV 固定输出表头；TXT 默认不输出
    char txt_delimiter{'\t'};    // TXT: 制表符或单空格
    bool time_column{false};     // 相对时间列，始终位于最后一列
    int precision{17};           // 有效数字位数，1..17
    OutputUnit unit{OutputUnit::Mps2};
    std::array<Direction, 3> order{Direction::EW, Direction::NS, Direction::UD};
    bool overwrite{false};
    InvalidSamplePolicy invalid_policy{InvalidSamplePolicy::Reject};
};

struct ExportColumn {
    const ChannelData *channel{};
    Direction direction{Direction::Unknown};
};

struct ExportPlan {
    bool ok{false};
    std::vector<std::string> errors;
    std::vector<ExportColumn> columns;
    bool time_column{false};
    std::size_t invalid_sample_count{0}; // 所选输出通道在最终输出单位下的非有限数值总数
    std::vector<std::string> invalid_channel_names;
};

struct BatchNaming {
    std::string prefix;
    std::string suffix;
    bool use_sequence{false};
};

std::string_view export_format_name(ExportFormat format);
std::string_view invalid_policy_name(InvalidSamplePolicy policy);
std::string export_extension(ExportFormat format);
std::array<Direction, 3> default_direction_order();
bool valid_direction_order(const std::array<Direction, 3> &order);
std::string direction_order_name(const std::array<Direction, 3> &order);

// 检查当前监控数据是否满足导出条件，并给出按配置顺序排列的通道列。
ExportPlan plan_export(const MonitorData &data, const ExportSettings &settings);

// 当前参数条件下尚未解决的通道映射/换算问题（不包含导出格式/时间列选项本身）。
std::vector<std::string> current_data_issues(const MonitorData &data);

// 批量输出文件名与安全路径检查。
std::optional<std::string> validate_batch_naming(const BatchNaming &naming);
std::filesystem::path make_batch_output_path(const std::filesystem::path &input, std::size_t index,
                                             const std::filesystem::path &output_dir,
                                             ExportFormat format, const BatchNaming &naming);
std::filesystem::path normalized_path(const std::filesystem::path &path);
bool same_file_path(const std::filesystem::path &a, const std::filesystem::path &b);

} // namespace mdc
