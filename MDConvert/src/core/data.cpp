#include "data.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

namespace mdc {
namespace {
constexpr double kStandardGravity = 9.80665;

std::string upper_ascii(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>((c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c);
    });
    return out;
}

void classify_samples(SampleValidity &validity, const std::vector<double> &values) {
    validity = SampleValidity{};
    validity.total_count = values.size();
    for (const double value : values) {
        if (std::isnan(value)) {
            ++validity.nan_count;
        } else if (std::isinf(value)) {
            if (value > 0.0)
                ++validity.positive_inf_count;
            else
                ++validity.negative_inf_count;
        } else {
            if (!validity.has_finite) {
                validity.has_finite = true;
                validity.finite_min = value;
                validity.finite_max = value;
            } else {
                validity.finite_min = std::min(validity.finite_min, value);
                validity.finite_max = std::max(validity.finite_max, value);
            }
        }
    }
}

void add_sample(SampleValidity &validity, double value) {
    if (std::isnan(value)) {
        ++validity.nan_count;
    } else if (std::isinf(value)) {
        if (value > 0.0)
            ++validity.positive_inf_count;
        else
            ++validity.negative_inf_count;
    } else if (!validity.has_finite) {
        validity.has_finite = true;
        validity.finite_min = value;
        validity.finite_max = value;
    } else {
        validity.finite_min = std::min(validity.finite_min, value);
        validity.finite_max = std::max(validity.finite_max, value);
    }
}
} // namespace

std::string_view direction_name(Direction direction) {
    switch (direction) {
        case Direction::EW: return "EW";
        case Direction::NS: return "NS";
        case Direction::UD: return "UD";
        case Direction::Unknown: return "未指定";
    }
    return "未指定";
}

std::optional<Direction> direction_from_name(std::string_view text) {
    const auto value = upper_ascii(text);
    if (value == "EW" || value == "E" || value == "EIE") return Direction::EW;
    if (value == "NS" || value == "N" || value == "EIN") return Direction::NS;
    if (value == "UD" || value == "Z" || value == "EIZ") return Direction::UD;
    return std::nullopt;
}

std::optional<Direction> direction_from_channel_code(std::string_view code) {
    // 只识别已经验证过的通道代码，避免对任意名称猜测方向。
    const auto value = upper_ascii(code);
    if (value == "E" || value == "EW" || value == "EIE") return Direction::EW;
    if (value == "N" || value == "NS" || value == "EIN") return Direction::NS;
    if (value == "Z" || value == "UD" || value == "EIZ") return Direction::UD;
    return std::nullopt;
}

std::string_view output_unit_name(OutputUnit unit) {
    switch (unit) {
        case OutputUnit::Mps2: return "m/s²";
        case OutputUnit::Cmps2: return "cm/s²";
        case OutputUnit::G: return "g";
    }
    return "m/s²";
}

std::string_view output_unit_symbol(OutputUnit unit) {
    switch (unit) {
        case OutputUnit::Mps2: return "m/s2";
        case OutputUnit::Cmps2: return "cm/s2";
        case OutputUnit::G: return "g";
    }
    return "m/s2";
}

std::optional<OutputUnit> output_unit_from_string(std::string_view text) {
    const auto value = upper_ascii(text);
    if (value == "M/S2" || value == "M/S^2" || value == "MPS2") return OutputUnit::Mps2;
    if (value == "CM/S2" || value == "CM/S^2" || value == "CMPS2") return OutputUnit::Cmps2;
    if (value == "G") return OutputUnit::G;
    return std::nullopt;
}

double output_unit_factor(OutputUnit unit) {
    switch (unit) {
        case OutputUnit::Mps2: return 1.0;
        case OutputUnit::Cmps2: return 100.0;
        case OutputUnit::G: return 1.0 / kStandardGravity;
    }
    return 1.0;
}

std::string_view format_name(FileFormat format) {
    switch (format) {
        case FileFormat::Auto: return "自动识别";
        case FileFormat::Dat: return "DAT";
        case FileFormat::Tdms: return "TDMS";
        case FileFormat::ModifiedMseed: return "Modified mSEED";
    }
    return "未知";
}

std::optional<FileFormat> format_from_string(std::string_view text) {
    const auto value = upper_ascii(text);
    if (value == "AUTO") return FileFormat::Auto;
    if (value == "DAT" || value == "SIT-DAT") return FileFormat::Dat;
    if (value == "TDMS") return FileFormat::Tdms;
    if (value == "MSEED" || value == "MODIFIED-MSEED" || value == "MODIFIED_MSEED" ||
        value == "MODIFIED MSEED" || value == "MINISEED")
        return FileFormat::ModifiedMseed;
    return std::nullopt;
}

std::string_view format_to_string(FileFormat format) {
    switch (format) {
        case FileFormat::Auto: return "auto";
        case FileFormat::Dat: return "dat";
        case FileFormat::Tdms: return "tdms";
        case FileFormat::ModifiedMseed: return "modified-mseed";
    }
    return "auto";
}

std::string_view dimension_name(int dimension) {
    switch (dimension) {
        case 0: return "无量纲";
        case 1: return "位移";
        case 2: return "速度";
        case 3: return "加速度";
        default: return "未知";
    }
}

std::string_view quantity_name(Quantity quantity) {
    switch (quantity) {
        case Quantity::Acceleration: return "加速度";
        case Quantity::Velocity: return "速度";
        case Quantity::Displacement: return "位移";
        case Quantity::Dimensionless: return "无量纲";
        case Quantity::Unknown: return "未指定";
    }
    return "未指定";
}

std::optional<Quantity> quantity_from_dimension(int dimension) {
    switch (dimension) {
        case 0: return Quantity::Dimensionless;
        case 1: return Quantity::Displacement;
        case 2: return Quantity::Velocity;
        case 3: return Quantity::Acceleration;
        default: return std::nullopt;
    }
}

std::string format_seconds(double seconds) {
    if (!std::isfinite(seconds)) return "未知";
    char buffer[64];
    const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), seconds,
                                         std::chars_format::general, 9);
    if (ec == std::errc()) {
        const std::string text(buffer, ptr);
        return text;
    }
    return "未知";
}

std::string format_number(double value, int digits) {
    if (!std::isfinite(value)) return "未知";
    char buffer[128];
    const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                         std::chars_format::general, digits);
    if (ec == std::errc()) return std::string(buffer, ptr);
    return "未知";
}

std::string format_time(const TimePoint &time) {
    using namespace std::chrono;
    const auto day = floor<days>(time);
    const year_month_day date{day};
    const hh_mm_ss<nanoseconds> clock{time - day};
    if (!date.ok()) return "未知";
    const auto year = static_cast<int>(date.year());
    const auto month = static_cast<unsigned>(date.month());
    const auto dom = static_cast<unsigned>(date.day());
    const auto micros = duration_cast<microseconds>(clock.subseconds()).count();
    char buffer[96];
    std::snprintf(buffer, sizeof(buffer), "%04d-%02u-%02u %02d:%02d:%02d.%06lld UTC",
                  year, month, dom, static_cast<int>(clock.hours().count()),
                  static_cast<int>(clock.minutes().count()),
                  static_cast<int>(clock.seconds().count()),
                  static_cast<long long>(micros));
    return buffer;
}

std::string format_time_trimmed(const TimePoint &time) {
    using namespace std::chrono;
    const auto day = floor<days>(time);
    const year_month_day date{day};
    const hh_mm_ss<nanoseconds> clock{time - day};
    if (!date.ok()) return "未知";
    const auto year = static_cast<int>(date.year());
    const auto month = static_cast<unsigned>(date.month());
    const auto dom = static_cast<unsigned>(date.day());
    auto fraction = clock.subseconds().count();
    if (fraction < 0) fraction = -fraction;
    char buffer[96];
    const int prefix = std::snprintf(buffer, sizeof(buffer), "%04d-%02u-%02u %02d:%02d:%02d",
                                     year, month, dom,
                                     static_cast<int>(clock.hours().count()),
                                     static_cast<int>(clock.minutes().count()),
                                     static_cast<int>(clock.seconds().count()));
    if (prefix <= 0) return "未知";
    std::string text(buffer, static_cast<std::size_t>(prefix));
    if (fraction != 0) {
        char fraction_buffer[16];
        const int written = std::snprintf(fraction_buffer, sizeof(fraction_buffer), "%09lld",
                                          static_cast<long long>(fraction));
        if (written <= 0) return "未知";
        std::string digits(fraction_buffer, static_cast<std::size_t>(written));
        while (!digits.empty() && digits.back() == '0') digits.pop_back();
        if (!digits.empty()) {
            text.push_back('.');
            text += digits;
        }
    }
    text += " UTC";
    return text;
}

void recompute_channel(ChannelData &channel, OutputUnit unit) {
    const auto count = channel.raw_samples.size();
    channel.display_unit = unit;
    channel.physical_samples.clear();
    channel.display_samples.clear();
    channel.converted = false;
    channel.raw_validity = SampleValidity{};
    channel.raw_validity.total_count = count;
    channel.display_validity = SampleValidity{};
    channel.display_validity.total_count = count;

    const bool can_convert =
        channel.sample_kind == SampleKind::Counts && channel.quantity == Quantity::Acceleration &&
        channel.sensitivity && std::isfinite(*channel.sensitivity) && *channel.sensitivity > 0.0;
    if (can_convert) {
        channel.physical_samples.resize(count);
        const double scale = 1.0 / *channel.sensitivity;
        const auto &raw = channel.raw_samples;
        auto &validity = channel.raw_validity;
        for (std::size_t i = 0; i < count; ++i) {
            const double value = raw[i];
            add_sample(validity, value);
            channel.physical_samples[i] = value * scale;
        }
        channel.converted = true;
    } else if (channel.sample_kind == SampleKind::Physical && channel.quantity == Quantity::Acceleration) {
        channel.physical_samples.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            channel.physical_samples[i] = channel.raw_samples[i];
            add_sample(channel.raw_validity, channel.raw_samples[i]);
        }
        channel.converted = true;
    } else {
        channel.display_samples = channel.raw_samples;
        classify_samples(channel.raw_validity, channel.raw_samples);
        channel.display_validity = channel.raw_validity;
    }

    if (channel.converted) {
        const double factor = output_unit_factor(unit);
        channel.display_samples.resize(count);
        auto &validity = channel.display_validity;
        for (std::size_t i = 0; i < count; ++i) {
            channel.display_samples[i] = channel.physical_samples[i] * factor;
            add_sample(validity, channel.display_samples[i]);
        }
    }
    ++channel.version;
    if (channel.version == 0) channel.version = 1;
}

void recompute_conversion(MonitorData &data, OutputUnit unit) {
    for (auto &channel : data.channels) recompute_channel(channel, unit);
}

void refresh_origin(MonitorData &data) {
    data.origin.reset();
    for (const auto &channel : data.channels) {
        for (const auto &segment : channel.segments) {
            if (!segment.start) continue;
            if (!data.origin || *segment.start < *data.origin) data.origin = segment.start;
        }
    }
}

bool channel_has_complete_time(const ChannelData &channel) {
    if (!channel.sample_rate || !std::isfinite(*channel.sample_rate) || *channel.sample_rate <= 0.0)
        return false;
    if (channel.segments.empty()) return false;
    return std::all_of(channel.segments.begin(), channel.segments.end(),
                       [](const TimeSegment &segment) { return segment.start.has_value(); });
}

bool channel_uses_time_axis(const ChannelData &channel) {
    return channel.sample_rate && std::isfinite(*channel.sample_rate) && *channel.sample_rate > 0.0;
}

std::optional<TimePoint> selected_origin(const MonitorData &data) {
    return data.origin;
}

} // namespace mdc
