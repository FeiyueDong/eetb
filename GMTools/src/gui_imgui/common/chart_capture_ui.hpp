#pragma once

#include "common/chart_capture_state.hpp"
#include "common/format.hpp"
#include "workspace/workspace.hpp"

#include <imgui.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace gmtools::imgui {

// Records the last ImGui item (usually a plot or a split-chart label) as part
// of the currently armed PNG capture. No-op when no capture is active or the
// page/data identity no longer matches the request.
inline void record_chart_item(ChartCaptureState& capture) {
    if (!capture.frame_active || !capture.frame_key_matched)
        return;
    const ImVec2 minimum = ImGui::GetItemRectMin();
    const ImVec2 maximum = ImGui::GetItemRectMax();
    // ImPlot can draw the rotated y-axis label a few pixels outside the plot
    // item rectangle. Extend only the left edge so the saved PNG contains the
    // complete axis label without picking up the meta text above the chart.
    constexpr float left_margin = 5.0f;
    capture.add_rect(
        {minimum.x - left_margin, minimum.y, maximum.x, maximum.y});
}

inline std::string chart_png_default_name(const Workspace& workspace, std::size_t channel,
                                          std::string_view scope, std::string_view kind) {
    std::string stem = path_to_utf8(workspace.record.source_path.stem());
    if (stem.empty())
        stem = "record";
    const std::string channel_label =
        channel + 1 < 10 ? "0" + std::to_string(channel + 1)
                         : std::to_string(channel + 1);
    return stem + "-ch" + channel_label + "-" + std::string{scope} + "-" +
           std::string{kind} + ".png";
}

} // namespace gmtools::imgui
