#include "time_format.hpp"

#include <charconv>
#include <cmath>
#include <limits>

namespace mdc {
namespace {
constexpr int kMaxDecimals = 12;

double pow10(int exponent) {
    double value = 1.0;
    if (exponent >= 0) {
        for (int i = 0; i < exponent; ++i) value *= 10.0;
    } else {
        for (int i = 0; i < -exponent; ++i) value /= 10.0;
    }
    return value;
}
} // namespace

std::optional<TimeFormat> choose_time_format(double sample_rate, std::size_t row_count) {
    if (!std::isfinite(sample_rate) || sample_rate <= 0.0) return std::nullopt;
    const double dt = 1.0 / sample_rate;
    if (!std::isfinite(dt) || dt <= 0.0) return std::nullopt;
    const double max_index = row_count > 0 ? static_cast<double>(row_count - 1) : 0.0;

    // 1) 尝试 0..9 位有限小数表示采样间隔。同时确认长记录末端不会因
    //    十进制间隔近似累积而越过输出舍入单位，避免把差异较大的采样率
    //    当成精确的十进制间隔。
    for (int decimals = 0; decimals <= 9; ++decimals) {
        const double scale = pow10(decimals);
        if (!std::isfinite(scale)) break;
        const double rounded = std::round(dt * scale) / scale;
        if (!(rounded > 0.0) || !std::isfinite(rounded)) continue;
        const double error = std::abs(rounded - dt);
        const double unit = 1.0 / scale;
        if (error / dt <= 1e-9 && dt >= unit * (1.0 - 1e-9) &&
            error * max_index <= 0.5 * unit) {
            return TimeFormat{decimals, true};
        }
    }

    // 2) 非有限十进制间隔：使用足够多的定点小数位数，使相邻样本明显
    //    可区分且舍入误差远小于采样间隔。
    int decimals = 0;
    const double magnitude = -std::log10(dt);
    if (!std::isfinite(magnitude)) return std::nullopt;
    decimals = std::max(6, static_cast<int>(std::ceil(magnitude)) + 3);
    if (decimals > kMaxDecimals) return std::nullopt;
    const double unit = 1.0 / pow10(decimals);
    if (!(unit > 0.0) || !std::isfinite(unit) || dt < 1000.0 * unit) return std::nullopt;
    // 检查可表示的时间范围，避免定点格式化被巨大数值破坏。
    const double max_time = max_index * dt;
    if (!std::isfinite(max_time) || max_time > 1e15) return std::nullopt;
    return TimeFormat{decimals, false};
}

bool append_relative_time(std::string &out, std::size_t index, double sample_rate,
                          const TimeFormat &format) {
    if (!std::isfinite(sample_rate) || sample_rate <= 0.0) return false;
    const double time = static_cast<double>(index) / sample_rate;
    if (!std::isfinite(time)) return false;
    char buffer[256];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), time,
                                         std::chars_format::fixed, format.decimals);
    if (ec != std::errc()) return false;
    out.append(buffer, end);
    return true;
}

std::string format_time_value(double value, int decimals) {
    if (!std::isfinite(value)) return "未知";
    if (decimals < 0) decimals = 0;
    if (decimals > kMaxDecimals) decimals = kMaxDecimals;
    if (value == 0.0) value = 0.0;
    char buffer[256];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                         std::chars_format::fixed, decimals);
    if (ec != std::errc()) return "未知";
    std::string text(buffer, end);
    if (text.find('.') != std::string::npos) {
        while (!text.empty() && text.back() == '0') text.pop_back();
        if (!text.empty() && text.back() == '.') text.pop_back();
    }
    if (text == "-0") text = "0";
    return text;
}

} // namespace mdc
