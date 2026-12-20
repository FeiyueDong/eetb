#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mdc {

using TimePoint = std::chrono::sys_time<std::chrono::nanoseconds>;

enum class FileFormat { Auto, Dat, Tdms, ModifiedMseed };
enum class Direction { Unknown, EW, NS, UD };
enum class SampleKind { Counts, Physical, Unknown };
enum class Quantity { Unknown, Acceleration, Velocity, Displacement, Dimensionless };
enum class OutputUnit { Mps2, Cmps2, G };

struct TimeSegment {
    std::optional<TimePoint> start;
    std::size_t offset{};
    std::size_t count{};
};

struct SampleValidity {
    std::size_t total_count{};
    std::size_t nan_count{};
    std::size_t positive_inf_count{};
    std::size_t negative_inf_count{};
    bool has_finite{false};
    double finite_min{};
    double finite_max{};

    [[nodiscard]] std::size_t invalid_count() const noexcept {
        return nan_count + positive_inf_count + negative_inf_count;
    }

    [[nodiscard]] std::size_t finite_count() const noexcept {
        const auto invalid = invalid_count();
        return total_count > invalid ? total_count - invalid : 0;
    }
};

struct ChannelData {
    std::string source_name;    // 文件中的通道标识
    std::string channel_code;   // 用于方向识别的原始通道代码
    Direction direction{Direction::Unknown};
    Direction file_direction{Direction::Unknown}; // 读取时由文件确定的方向
    bool selected{true};
    bool file_selected{true}; // 读取器给出的默认选择状态

    std::optional<double> sample_rate;      // Hz
    std::optional<TimePoint> start_time;    // 第一个时间段的起始时刻
    std::optional<double> file_sensitivity; // 文件给出的灵敏度 count/(m/s^2)
    std::optional<double> sensitivity;      // 当前生效灵敏度 count/(m/s^2)
    std::string sensitivity_origin;         // 文件 / 默认 / 手动
    Quantity quantity{Quantity::Unknown};
    Quantity file_quantity{Quantity::Unknown}; // 文件确定的物理量（未知时允许人工确认）
    SampleKind sample_kind{SampleKind::Counts};

    std::vector<double> raw_samples;      // 文件中读出的原始值
    std::vector<double> physical_samples; // 换算后的 m/s^2（仅 converted=true）
    std::vector<double> display_samples;  // 当前显示/导出单位的数值
    bool converted{false};

    std::vector<TimeSegment> segments;
    bool continuous{true};

    SampleValidity raw_validity;     // 文件中原始样本的统计
    SampleValidity display_validity; // 当前显示/导出单位下的统计
    OutputUnit display_unit{OutputUnit::Mps2};

    std::uint64_t version{1};
};

struct MonitorData {
    std::filesystem::path source;
    FileFormat format{FileFormat::Auto};
    std::vector<ChannelData> channels;
    std::vector<std::string> warnings;
    std::optional<TimePoint> origin; // 已知时间段中的最早起始时刻
    std::string format_detail;
};

// 方向、单位、格式的文本表示 -------------------------------------------------
std::string_view direction_name(Direction direction);
std::optional<Direction> direction_from_name(std::string_view text);
std::optional<Direction> direction_from_channel_code(std::string_view code);

std::string_view output_unit_name(OutputUnit unit);
std::string_view output_unit_symbol(OutputUnit unit);
std::optional<OutputUnit> output_unit_from_string(std::string_view text);
double output_unit_factor(OutputUnit unit); // m/s^2 -> unit

std::string_view format_name(FileFormat format);
std::optional<FileFormat> format_from_string(std::string_view text);
std::string_view format_to_string(FileFormat format);
std::string_view dimension_name(int dimension);
std::string_view quantity_name(Quantity quantity);
std::optional<Quantity> quantity_from_dimension(int dimension);

std::string format_time(const TimePoint &time);       // UTC，含微秒
std::string format_time_trimmed(const TimePoint &time); // UTC，保留有效小数并去尾零
std::string format_seconds(double seconds);           // 简化显示
std::string format_number(double value, int digits = 6);

// 换算和派生信息 -------------------------------------------------------------
void recompute_channel(ChannelData &channel, OutputUnit unit);
void recompute_conversion(MonitorData &data, OutputUnit unit);
void refresh_origin(MonitorData &data);

// 时间轴辅助 ---------------------------------------------------------------
bool channel_has_complete_time(const ChannelData &channel);
std::optional<TimePoint> selected_origin(const MonitorData &data);
bool channel_uses_time_axis(const ChannelData &channel);

} // namespace mdc
