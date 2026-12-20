#pragma once

#include "../core/data.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mdc::ui::helpers {

struct FileSummary {
    std::size_t total_channels{};
    std::size_t selected_channels{};
    std::string rate;
    std::string interval;
    std::string start_time;
    std::string sample_count;
    std::string record_duration;
    std::string sample_span;
    std::string unit;
    std::string continuity;
    bool uniform_continuous{false};
};

std::string format_rate(const std::optional<double> &rate);
std::string format_exact_number(double value);
std::string trim_text(std::string_view text);
bool parse_positive_number(std::string_view text, double &value);
std::vector<const ChannelData *> selected_channels(const MonitorData &data);
FileSummary summarize_file(const MonitorData &data, OutputUnit unit);

} // namespace mdc::ui::helpers
