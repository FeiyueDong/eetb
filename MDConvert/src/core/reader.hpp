#pragma once

#include "data.hpp"

#include <filesystem>
#include <optional>

namespace mdc {

struct ReadOptions {
    FileFormat format{FileFormat::Auto};
    // 文件缺少灵敏度时使用的备用灵敏度，单位 count/(m/s^2)。文件有效值优先。
    std::optional<double> fallback_dat;
    std::optional<double> fallback_tdms;
    std::optional<double> fallback_mseed;
};

std::optional<double> fallback_sensitivity_for(const ReadOptions &options, FileFormat format);

// 只按文件内容识别，不依赖扩展名。
FileFormat detect_format(const std::filesystem::path &path);

// 读取并校验文件；失败时抛出 std::runtime_error，错误信息面向用户。
MonitorData read_monitor_file(const std::filesystem::path &path, const ReadOptions &options = {});

std::filesystem::path path_from_utf8(const std::string &text);
std::string path_to_utf8(const std::filesystem::path &path);

} // namespace mdc
