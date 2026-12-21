#pragma once

#include "app.hpp"
#include "common/xy_plot.hpp"
#include "workspace/workspace.hpp"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace gmtools::imgui {

ImVec4 analysis_source_color(AnalysisSource source);
const char* analysis_source_label(AnalysisSource source);

bool analysis_source_available(const Workspace& workspace, std::size_t channel, AnalysisSource source);
std::string analysis_source_missing_reason(const Workspace& workspace, std::size_t channel,
                                           AnalysisSource source);

void reset_xy_domain(XyViewState& view);

struct AnalysisCurveInput {
    AnalysisSource source{AnalysisSource::Original};
    bool requested{false};
    bool result_valid{false};
    bool show{true};
    const std::vector<double>* x{nullptr};
    const std::vector<double>* y{nullptr};
    std::string unit_text;
    std::string y_label;
    std::string quantity_tag;
    std::string compatibility_tag;
    std::string data_tag;
    const char* label{"原始数据"};
};

// Draws one or two analysis curves with shared XY display behavior, log axes,
// visibility toggles (outside), hover based on complete data and display
// reduction independent of exports.
void draw_analysis_xy_plot(App& app, XyViewState& view, bool& log_x, bool& log_y,
                           const std::string& identity_signature, float height,
                           const char* plot_id, const char* x_label,
                           const std::string& x_unit,
                           const std::array<AnalysisCurveInput, 2>& curves);

// Data captured on the UI thread after a path/overwrite decision. The returned
// callable owns all data it reads and may run on the background worker.
struct AnalysisExportSnapshot {
    std::function<std::string()> serialize;
};

using AnalysisExportSnapshotBuilder = std::function<std::optional<AnalysisExportSnapshot>()>;

// Ask for a path/overwrite permission, capture a stable analysis snapshot,
// then serialize and write it on the background task slot through the core
// staging/source-protection path.
void export_analysis_text(App& app, const std::string& default_name,
                          const std::string& extension, const std::string& filter_label,
                          const std::string& title, AnalysisExportSnapshotBuilder build_snapshot);

}  // namespace gmtools::imgui
