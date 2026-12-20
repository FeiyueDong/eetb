#include "text.hpp"

#include "../core/reader.hpp"
#include "../core/time_format.hpp"

#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace mdc {
namespace {
std::atomic<std::uint64_t> temp_counter{0};

std::string join_errors(const std::vector<std::string> &errors) {
    std::string text;
    for (std::size_t i = 0; i < errors.size(); ++i) {
        if (i) text += "；";
        text += errors[i];
    }
    return text;
}

std::uint64_t process_id() {
#ifdef _WIN32
    return static_cast<std::uint64_t>(GetCurrentProcessId());
#else
    return static_cast<std::uint64_t>(getpid());
#endif
}

bool append_number(std::string &buffer, double value, int precision) {
    if (!std::isfinite(value)) return false;
    char text[64];
    const auto [end, ec] = std::to_chars(text, text + sizeof(text), value, std::chars_format::general,
                                         precision);
    if (ec != std::errc()) return false;
    buffer.append(text, end);
    return true;
}

struct TempGuard {
    std::filesystem::path path;
    bool committed{false};
    ~TempGuard() {
        if (!committed && !path.empty()) {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    }
};

bool replace_file(const std::filesystem::path &temp, const std::filesystem::path &target,
                  bool overwrite, std::string &error) {
#ifdef _WIN32
    if (overwrite) {
        if (!MoveFileExW(temp.c_str(), target.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            error = "无法提交输出文件（替换已有文件失败，错误码 " +
                    std::to_string(static_cast<unsigned long>(GetLastError())) + "）";
            return false;
        }
        return true;
    }
#endif
    if (!overwrite) {
        std::error_code exists_ec;
        if (std::filesystem::exists(target, exists_ec)) {
            error = "目标文件已存在: " + path_to_utf8(target);
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temp, target, ec);
    if (ec) {
        error = "无法提交输出文件 " + path_to_utf8(target) + ": " + ec.message();
        return false;
    }
    return true;
}
} // namespace

bool write_text_export(const MonitorData &data, const ExportSettings &settings,
                       const std::filesystem::path &target, std::string &error,
                       std::size_t *invalid_replaced) {
    error.clear();
    if (invalid_replaced) *invalid_replaced = 0;
    const auto plan = plan_export(data, settings);
    if (!plan.ok) {
        error = join_errors(plan.errors);
        return false;
    }
    if (target.filename().empty()) {
        error = "输出路径缺少文件名";
        return false;
    }
    if (same_file_path(data.source, target)) {
        error = "拒绝覆盖源文件: " + path_to_utf8(data.source);
        return false;
    }
    const auto parent = target.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        if (!std::filesystem::is_directory(parent, ec)) {
            error = "输出目录不存在: " + path_to_utf8(parent);
            return false;
        }
    }
    {
        std::error_code ec;
        if (std::filesystem::exists(target, ec) && std::filesystem::is_directory(target, ec)) {
            error = "输出路径是目录: " + path_to_utf8(target);
            return false;
        }
        if (std::filesystem::exists(target, ec) && !settings.overwrite) {
            error = "目标文件已存在，默认不覆盖: " + path_to_utf8(target);
            return false;
        }
    }

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto temp_name = path_to_utf8(target.filename()) + ".mdc-tmp-" +
                           std::to_string(process_id()) + "-" +
                           std::to_string(static_cast<unsigned long long>(stamp)) + "-" +
                           std::to_string(temp_counter.fetch_add(1));
    const auto temp = target.parent_path() / path_from_utf8(temp_name);
    TempGuard guard{temp};

    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "无法创建临时输出文件: " + path_to_utf8(temp);
        return false;
    }

    std::string buffer;
    buffer.reserve(1u << 20);
    const auto flush = [&]() -> bool {
        if (buffer.empty()) return true;
        out.write(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        buffer.clear();
        return static_cast<bool>(out);
    };

    const char delimiter = settings.format == ExportFormat::Csv ? ',' : settings.txt_delimiter;
    const bool header = settings.format == ExportFormat::Csv || settings.include_header;
    const double factor = output_unit_factor(settings.unit);
    const auto &columns = plan.columns;
    const std::size_t row_count = columns.front().channel->raw_samples.size();

    if (header) {
        for (std::size_t c = 0; c < columns.size(); ++c) {
            if (c) buffer.push_back(delimiter);
            buffer += direction_name(columns[c].direction);
        }
        if (plan.time_column) {
            if (!columns.empty()) buffer.push_back(delimiter);
            buffer += "Time";
        }
        buffer.push_back('\n');
    }

    const std::optional<double> time_rate = columns.front().channel->sample_rate;
    std::optional<TimeFormat> time_format;
    if (plan.time_column) {
        if (!time_rate) {
            error = "缺少采样率，无法生成时间列";
            return false;
        }
        time_format = choose_time_format(*time_rate, row_count);
        if (!time_format) {
            error = "采样率对应的采样间隔过小或无法可靠表示，不能生成时间列";
            return false;
        }
    }
    std::string time_text;
    std::string previous_time_text;
    bool has_previous_time = false;
    std::size_t replaced = 0;
    for (std::size_t row = 0; row < row_count; ++row) {
        for (std::size_t c = 0; c < columns.size(); ++c) {
            if (c) buffer.push_back(delimiter);
            const auto &channel = *columns[c].channel;
            if (row >= channel.physical_samples.size()) {
                error = "通道 " + channel.source_name + " 样本数量不一致";
                return false;
            }
            const double value = channel.physical_samples[row] * factor;
            if (!std::isfinite(value)) {
                switch (settings.invalid_policy) {
                    case InvalidSamplePolicy::Reject:
                        error = "通道 " + channel.source_name + " 第 " +
                                std::to_string(row + 1) +
                                " 个样本为无效数值（NaN/Inf），异常值处理为“拒绝导出”";
                        return false;
                    case InvalidSamplePolicy::WriteNaN:
                        buffer += "NaN";
                        ++replaced;
                        break;
                    case InvalidSamplePolicy::WriteZero:
                        buffer += "0";
                        ++replaced;
                        break;
                }
            } else if (!append_number(buffer, value, settings.precision)) {
                error = "通道 " + channel.source_name + " 第 " + std::to_string(row + 1) +
                        " 个样本无法写入（格式化失败）";
                return false;
            }
        }
        if (plan.time_column) {
            if (!time_rate || !time_format) {
                error = "缺少采样率或时间精度，无法生成时间列";
                return false;
            }
            if (!columns.empty()) buffer.push_back(delimiter);
            // 每个样本时间独立由 i / fs 计算，不逐点累加舍入后的采样间隔。
            time_text.clear();
            if (!append_relative_time(time_text, row, *time_rate, *time_format)) {
                error = "时间列格式化失败";
                return false;
            }
            if (has_previous_time && time_text == previous_time_text) {
                error = "时间列在样本 " + std::to_string(row + 1) +
                        " 处产生重复时间值，无法可靠导出";
                return false;
            }
            buffer += time_text;
            previous_time_text = time_text;
            has_previous_time = true;
        }
        buffer.push_back('\n');
        if (buffer.size() >= (1u << 20) && !flush()) {
            error = "写入输出文件失败: " + path_to_utf8(temp);
            return false;
        }
    }
    if (!flush()) {
        error = "写入输出文件失败: " + path_to_utf8(temp);
        return false;
    }
    out.flush();
    if (!out) {
        error = "刷新输出文件失败: " + path_to_utf8(temp);
        return false;
    }
    out.close();
    if (out.fail()) {
        error = "关闭输出文件失败: " + path_to_utf8(temp);
        return false;
    }
    if (!replace_file(temp, target, settings.overwrite, error)) return false;
    guard.committed = true;
    if (invalid_replaced) *invalid_replaced = replaced;
    return true;
}

} // namespace mdc
