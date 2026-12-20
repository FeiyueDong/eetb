#include "reader.hpp"

#include "../readers/readers.hpp"
#include "../readers/mseed_format.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace mdc {
namespace {
void add_warning(std::vector<std::string> &warnings, const std::string &text) {
    if (std::find(warnings.begin(), warnings.end(), text) == warnings.end())
        warnings.push_back(text);
}

std::array<std::uint8_t, 128> read_probe(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("无法打开文件: " + path_to_utf8(path));
    std::array<std::uint8_t, 128> buffer{};
    in.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
    if (in.gcount() <= 0) {
        if (in.eof()) throw std::runtime_error("文件为空: " + path_to_utf8(path));
        throw std::runtime_error("读取文件失败: " + path_to_utf8(path));
    }
    return buffer;
}
} // namespace

std::filesystem::path path_from_utf8(const std::string &text) {
#ifdef _WIN32
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size()));
#else
    return std::filesystem::path(text);
#endif
}

std::string path_to_utf8(const std::filesystem::path &path) {
    const auto text = path.u8string();
    return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

std::optional<double> fallback_sensitivity_for(const ReadOptions &options, FileFormat format) {
    const auto valid = [](const std::optional<double> &value) -> std::optional<double> {
        if (value && std::isfinite(*value) && *value > 0.0) return value;
        return std::nullopt;
    };
    switch (format) {
        case FileFormat::Dat: return valid(options.fallback_dat);
        case FileFormat::Tdms: return valid(options.fallback_tdms);
        case FileFormat::ModifiedMseed: return valid(options.fallback_mseed);
        case FileFormat::Auto: return std::nullopt;
    }
    return std::nullopt;
}

FileFormat detect_format(const std::filesystem::path &path) {
    const auto probe = read_probe(path);
    std::size_t length = probe.size();
    // 计算实际读到的字节数：末尾全为零时以文件大小为准，但这不影响已知文件头判断。
    std::error_code ec;
    const auto file_size = std::filesystem::file_size(path, ec);
    if (!ec && file_size < length) length = static_cast<std::size_t>(file_size);
    const auto bytes = std::span<const std::uint8_t>(probe).first(length);
    if (bytes.size() >= 13 && detail::sniff_dat(bytes)) return FileFormat::Dat;
    if (bytes.size() >= 4 && detail::sniff_tdms(bytes)) return FileFormat::Tdms;
    if (bytes.size() >= 48 && detail::probe_modified_mseed_header(bytes))
        return FileFormat::ModifiedMseed;
    throw std::runtime_error(
        "无法识别文件格式：内容不符合已知的 DAT、TDMS 或 Modified mSEED 结构（不会仅按扩展名判断）");
}

MonitorData read_monitor_file(const std::filesystem::path &path, const ReadOptions &options) {
    const FileFormat actual = options.format == FileFormat::Auto ? detect_format(path) : options.format;
    MonitorData data;
    switch (actual) {
        case FileFormat::Dat:
            data = detail::read_dat_file(path, options);
            break;
        case FileFormat::Tdms:
            data = detail::read_tdms_file(path, options);
            break;
        case FileFormat::ModifiedMseed:
            data = detail::read_modified_mseed_file(path, options);
            break;
        case FileFormat::Auto:
            throw std::runtime_error("读取格式未确定");
    }
    data.format = actual;

    const auto fallback = fallback_sensitivity_for(options, actual);
    if (fallback) {
        for (auto &channel : data.channels) {
            if (channel.sample_kind == SampleKind::Counts &&
                channel.quantity == Quantity::Acceleration && !channel.sensitivity) {
                channel.sensitivity = fallback;
                channel.sensitivity_origin = "默认";
                add_warning(data.warnings, "通道 " + channel.source_name +
                                               " 缺少文件灵敏度，使用格式默认值 " +
                                               format_number(*fallback, 12) + " count/(m/s²)");
            }
        }
    }

    for (auto &channel : data.channels) {
        if (channel.direction == Direction::Unknown)
            add_warning(data.warnings, "通道 " + channel.source_name +
                                           " 的方向无法自动确定，请手动映射");
        if (!channel.sample_rate)
            add_warning(data.warnings, "通道 " + channel.source_name +
                                           " 缺少有效采样率，时间轴将使用样本索引");
        if (channel.sample_kind == SampleKind::Counts && channel.quantity == Quantity::Acceleration &&
            !channel.sensitivity)
            add_warning(data.warnings, "通道 " + channel.source_name +
                                           " 缺少有效灵敏度，无法换算为加速度；请手动补充或设置格式默认值");
    }
    if (data.channels.size() > 3) {
        add_warning(data.warnings, "文件解析到 " + std::to_string(data.channels.size()) +
                                       " 个通道（超过 3 个），请先在通道映射中明确选择目标通道后再导出");
        for (auto &channel : data.channels) {
            channel.selected = false;
            channel.file_selected = false;
        }
    }

    recompute_conversion(data, OutputUnit::Mps2);
    for (const auto &channel : data.channels) {
        const auto invalid = channel.raw_validity.invalid_count();
        if (invalid == 0) continue;
        add_warning(data.warnings,
                    "通道 " + channel.source_name + " 的原始样本包含 " + std::to_string(invalid) +
                        " 个非有限值（NaN " + std::to_string(channel.raw_validity.nan_count) +
                        "、+Inf " + std::to_string(channel.raw_validity.positive_inf_count) +
                        "、-Inf " + std::to_string(channel.raw_validity.negative_inf_count) +
                        "）；读取已保留原值，可查看有效样本，导出时需选择异常值处理方式");
    }
    refresh_origin(data);
    return data;
}

} // namespace mdc
