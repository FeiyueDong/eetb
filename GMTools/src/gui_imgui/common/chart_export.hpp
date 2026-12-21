#pragma once

#include "common/png_capture.hpp"
#include "gmtools/gmtools.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace gmtools::imgui {

// Logical chart rectangle in ImGui screen coordinates (top-left origin).
struct ChartRect {
    float left{0.0f};
    float top{0.0f};
    float right{0.0f};
    float bottom{0.0f};

    bool valid() const {
        return right > left && bottom > top && left == left && top == top &&
               right == right && bottom == bottom;
    }
};

ChartRect union_chart_rects(const std::vector<ChartRect>& rects);

// Converts a logical chart rectangle to framebuffer pixels using the actual
// ImGui display framebuffer scale. Edges are rounded outward so no rendered
// pixels are lost, then clamped to the framebuffer. Returns nullopt when the
// rectangle has no visible intersection.
std::optional<PixelRect> chart_rect_to_framebuffer(const ChartRect& rect,
                                                   float framebuffer_scale_x,
                                                   float framebuffer_scale_y,
                                                   int framebuffer_width,
                                                   int framebuffer_height);

// Stable pixel copy plus confirmed target for a background PNG export. No
// OpenGL or ImGui object is referenced from this structure.
struct PngExportJob {
    int framebuffer_width{0};
    int framebuffer_height{0};
    PixelRect crop;
    // Whole framebuffer in bottom-up RGBA8 order, row stride width * 4.
    std::vector<std::uint8_t> rgba;
    std::filesystem::path target;
    bool overwrite{false};
    std::filesystem::path protected_input;
};

struct PngExportOutcome {
    Diagnostics diagnostics;
    std::string error;
    bool written{false};
};

// Crops/flips and encodes the stable pixels, then writes through the core
// staging/source-protection path. Safe to run on a background task.
PngExportOutcome process_png_export_job(const PngExportJob& job);

} // namespace gmtools::imgui
