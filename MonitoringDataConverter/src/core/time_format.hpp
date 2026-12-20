#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace mdc {

struct TimeFormat {
    int decimals{0};
    bool exact_decimal{false};
};

// 根据采样率和记录长度选择相对时间列的小数位数。有限小数间隔优先；
// 非有限小数（如 60 Hz）使用足够的定点位数，保证相邻时间可区分。
// 返回值不存在表示无法在当前支持范围内可靠格式化。
std::optional<TimeFormat> choose_time_format(double sample_rate, std::size_t row_count);

// 将第 index 个样本的相对时间（秒）按选定定点位数追加到输出。
bool append_relative_time(std::string &out, std::size_t index, double sample_rate,
                          const TimeFormat &format);

// 将任意时间值（秒）按定点小数位格式化，并去除小数部分无意义的尾随零；
// 用于波形悬浮提示，不改变相对时间列的固定小数位输出。
std::string format_time_value(double value, int decimals);

} // namespace mdc
