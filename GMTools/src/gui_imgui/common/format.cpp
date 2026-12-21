#include "common/format.hpp"

#include "common/localization.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <sstream>

namespace gmtools::imgui {
namespace {

std::string number_with(double value, int precision) {
    if (!std::isfinite(value))
        return std::isnan(value) ? "NaN" : (value > 0.0 ? "+Inf" : "-Inf");
    char buffer[96];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general,
                                      precision);
    if (result.ec == std::errc{})
        return std::string(buffer, result.ptr);
    std::ostringstream stream;
    stream.precision(precision);
    stream << value;
    return stream.str();
}

} // namespace

std::string trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    return std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

std::string upper_ascii(std::string_view text) {
    std::string result{text};
    for (auto& c : result)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
    return result;
}

std::string displayed_number(double value) { return number_with(value, 12); }

std::string exact_number(double value) { return number_with(value, 17); }

std::optional<double> parse_finite_number(std::string_view text, std::string_view field) {
    const auto value = parse_number(trim(text));
    if (!value) {
        if (field.empty())
            return {};
        // Callers use this helper to build user-facing validation messages.
    }
    return value;
}

std::optional<std::size_t> parse_positive_index(std::string_view text, std::string_view) {
    return parse_index(trim(text));
}

std::optional<std::vector<std::size_t>> parse_column_list(std::string_view text) {
    const auto trimmed = trim(text);
    if (trimmed.empty())
        return std::vector<std::size_t>{};
    const auto list = parse_indices(trimmed);
    if (!list)
        return std::nullopt;
    return *list;
}

bool equivalent_optional_number(const std::optional<double>& left,
                                const std::optional<double>& right) {
    if (left.has_value() != right.has_value())
        return false;
    if (!left)
        return true;
    if (!std::isfinite(*left) || !std::isfinite(*right))
        return *left == *right;
    return std::abs(*left - *right) <=
           1e-12 * std::max({1.0, std::abs(*left), std::abs(*right)});
}

bool compatible_quantity_unit(Quantity quantity, Unit unit) {
    if (quantity == Quantity::Unknown || unit == Unit::Unknown)
        return false;
    if (unit == Unit::Counts)
        return quantity == Quantity::Counts;
    if (quantity == Quantity::Counts)
        return false;
    return quantity_for(unit) == quantity;
}

std::string quantity_text(Quantity quantity) {
    switch (quantity) {
    case Quantity::Unknown: return tr("未知物理量");
    case Quantity::Acceleration: return tr("加速度");
    case Quantity::Velocity: return tr("速度");
    case Quantity::Displacement: return tr("位移");
    case Quantity::Counts: return tr("计数");
    }
    return tr("未知物理量");
}

std::string format_text(FormatId format) { return upper_ascii(std::string{name(format)}); }

std::string diagnostic_text(const Diagnostics& diagnostics) {
    std::string text;
    for (const auto& diagnostic : diagnostics) {
        if (!text.empty())
            text += '\n';
        text += describe(diagnostic);
    }
    return text;
}

std::string trace_title(const Trace& trace, std::size_t channel) {
    std::string result = channel < 10 ? "0" + std::to_string(channel) : std::to_string(channel);
    result += "  ";
    result += trace.name.empty() ? tr("未命名通道") : trace.name;
    return result;
}

std::string channel_meta_line(const Trace& trace) {
    std::string result = std::to_string(trace.samples.size()) + " " + tr("样本") + " · dt ";
    result += trace.dt_seconds ? displayed_number(*trace.dt_seconds) + " s" : tr("未知");
    result += " · ";
    result += name(trace.unit);
    return result;
}

std::string timing_text(const Trace& trace) {
    std::string result = std::to_string(trace.samples.size()) + " " + tr("样本");
    result += tr("，dt ");
    result += trace.dt_seconds ? displayed_number(*trace.dt_seconds) + " s" : tr("未知");
    if (const auto span = trace.sample_span())
        result += tr("，跨度 ") + displayed_number(*span) + " s";
    if (const auto length = trace.record_length())
        result += tr("，长度 ") + displayed_number(*length) + " s";
    result += tr("，单位 ") + std::string{name(trace.unit)};
    return result;
}

std::string metadata_text(const Metadata& attributes) {
    std::string text;
    for (const auto& [key, value] : attributes) {
        if (!text.empty())
            text += '\n';
        text += key + " = " + value;
    }
    return text;
}

std::string utc_at(const Trace& trace, double elapsed_seconds) {
    if (!trace.start_time || !std::isfinite(elapsed_seconds))
        return {};
    const long double base = static_cast<long double>(trace.start_time->time_since_epoch().count());
    const long double total = base + static_cast<long double>(elapsed_seconds) * 1'000'000'000.0L;
    if (!(total >= static_cast<long double>(std::numeric_limits<std::int64_t>::min()) &&
          total <= static_cast<long double>(std::numeric_limits<std::int64_t>::max())))
        return {};
    const auto nanoseconds = static_cast<std::int64_t>(std::llround(total));
    return timestamp(TimePoint{std::chrono::nanoseconds{nanoseconds}});
}

std::string elapsed_to_utc_text(const Trace& trace, double elapsed_seconds) {
    const auto text = utc_at(trace, elapsed_seconds);
    return text.empty() ? tr("未知（文件未提供首样本 UTC）") : text;
}

} // namespace gmtools::imgui
