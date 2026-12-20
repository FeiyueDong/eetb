#include "ui_helpers.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace mdc::ui::helpers {

std::string format_rate(const std::optional<double> &rate) {
    if (!rate) return "未提供";
    return format_number(*rate, 9) + " Hz";
}

std::string format_exact_number(double value) {
    if (!std::isfinite(value)) return {};
    char buffer[128];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (ec == std::errc()) return std::string(buffer, end);
    return format_number(value, 17);
}

std::string trim_text(std::string_view text) {
    const auto is_space = [](unsigned char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
    };
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && is_space(static_cast<unsigned char>(text[begin]))) ++begin;
    while (end > begin && is_space(static_cast<unsigned char>(text[end - 1]))) --end;
    return std::string(text.substr(begin, end - begin));
}

bool parse_positive_number(std::string_view text, double &value) {
    const auto trimmed = trim_text(text);
    if (trimmed.empty()) return false;
    double parsed = 0.0;
    const auto [end, ec] = std::from_chars(trimmed.data(), trimmed.data() + trimmed.size(), parsed,
                                           std::chars_format::general);
    if (ec != std::errc() || end != trimmed.data() + trimmed.size()) return false;
    if (!std::isfinite(parsed) || parsed <= 0.0) return false;
    value = parsed;
    return true;
}

std::vector<const ChannelData *> selected_channels(const MonitorData &data) {
    std::vector<const ChannelData *> result;
    for (const auto &channel : data.channels)
        if (channel.selected) result.push_back(&channel);
    return result;
}

FileSummary summarize_file(const MonitorData &data, OutputUnit unit) {
    FileSummary summary;
    summary.total_channels = data.channels.size();
    const auto selected = selected_channels(data);
    summary.selected_channels = selected.size();
    if (selected.empty()) {
        summary.rate = "未选择通道";
        summary.interval = "未选择通道";
        summary.start_time = "未选择通道";
        summary.sample_count = "未选择通道";
        summary.record_duration = "未选择通道";
        summary.sample_span = "未选择通道";
        summary.unit = "未选择通道";
        summary.continuity = "未选择通道";
        return summary;
    }

    const ChannelData *first = selected.front();
    const std::size_t first_count = first->raw_samples.size();
    bool same_rate = true;
    bool any_rate = false;
    bool any_rate_missing = false;
    double first_rate = 0.0;
    bool same_count = true;
    bool same_start = true;
    bool same_converted = true;
    bool all_continuous = true;
    bool all_single_segment = true;

    for (std::size_t i = 0; i < selected.size(); ++i) {
        const auto *channel = selected[i];
        if (!channel->sample_rate || !std::isfinite(*channel->sample_rate) ||
            *channel->sample_rate <= 0.0) {
            any_rate_missing = true;
            same_rate = false;
        } else {
            if (!any_rate) {
                first_rate = *channel->sample_rate;
                any_rate = true;
            } else if (std::abs(*channel->sample_rate - first_rate) >
                       1e-9 * std::max({1.0, std::abs(*channel->sample_rate), std::abs(first_rate)})) {
                same_rate = false;
            }
        }
        if (channel->raw_samples.size() != first_count) same_count = false;
        if (channel->converted != first->converted) same_converted = false;
        if (!channel->continuous) all_continuous = false;
        if (!(channel->continuous && channel->segments.size() == 1 && !channel->segments.empty() &&
              channel->segments[0].offset == 0 &&
              channel->segments[0].count == channel->raw_samples.size()))
            all_single_segment = false;
        const auto &base_start = selected.front()->start_time;
        if (channel->start_time.has_value() != base_start.has_value()) {
            same_start = false;
        } else if (channel->start_time && base_start && *channel->start_time != *base_start) {
            same_start = false;
        }
    }

    summary.rate = any_rate_missing ? (any_rate ? "不一致或未提供" : "未提供")
                                    : (same_rate ? format_rate(any_rate ? std::optional<double>(first_rate)
                                                                        : std::nullopt)
                                                 : "不一致");
    if (any_rate && !any_rate_missing && same_rate) {
        summary.interval = format_seconds(1.0 / first_rate) + " s";
    } else {
        summary.interval = any_rate_missing ? "未提供或不一致" : "不一致";
    }
    summary.start_time = same_start ? (first->start_time ? format_time(*first->start_time) : "未知")
                                    : "不一致";
    summary.sample_count = same_count ? std::to_string(first_count) : "不一致";
    summary.unit = same_converted
                       ? (first->converted ? std::string(output_unit_name(unit)) : "计数（未换算）")
                       : "部分通道未换算";
    summary.continuity = all_continuous ? "连续" : "存在时间间断";
    summary.uniform_continuous = same_rate && !any_rate_missing && any_rate && same_count &&
                                 same_start && all_continuous && all_single_segment &&
                                 !selected.empty();
    if (summary.uniform_continuous && first_rate > 0.0) {
        summary.record_duration = format_seconds(static_cast<double>(first_count) / first_rate) + " s";
        summary.sample_span =
            format_seconds(static_cast<double>(first_count > 0 ? first_count - 1 : 0) / first_rate) + " s";
    } else {
        summary.record_duration = "不一致或存在间断";
        summary.sample_span = "不一致或存在间断";
    }
    return summary;
}

} // namespace mdc::ui::helpers
