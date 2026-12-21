#pragma once

#include "workspace/workspace.hpp"

#include <cstddef>
#include <string>

namespace gmtools::imgui {

// Stable identities for the chart currently shown on a page. They include the
// record/channel/result identities and display-only choices that change which
// pixels belong to the chart, so an armed PNG capture is cancelled if a
// background result update or any chart-affecting state changes before the
// capture frame.
std::string time_history_chart_key(const Workspace& workspace);
std::string spectrum_chart_key(const Workspace& workspace, std::size_t channel,
                               AnalysisObject object);
std::string response_chart_key(const Workspace& workspace, std::size_t channel,
                               AnalysisObject object);

} // namespace gmtools::imgui
