#include "common/chart_export.hpp"

#include "common/localization.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>

namespace gmtools::imgui {

ChartRect union_chart_rects(const std::vector<ChartRect>& rects) {
    ChartRect result;
    bool found = false;
    for (const auto& rect : rects) {
        if (!rect.valid())
            continue;
        if (!found) {
            result = rect;
            found = true;
            continue;
        }
        result.left = std::min(result.left, rect.left);
        result.top = std::min(result.top, rect.top);
        result.right = std::max(result.right, rect.right);
        result.bottom = std::max(result.bottom, rect.bottom);
    }
    if (!found)
        return {};
    return result;
}

std::optional<PixelRect> chart_rect_to_framebuffer(const ChartRect& rect,
                                                   float framebuffer_scale_x,
                                                   float framebuffer_scale_y,
                                                   int framebuffer_width,
                                                   int framebuffer_height) {
    if (!rect.valid() || !std::isfinite(framebuffer_scale_x) ||
        !std::isfinite(framebuffer_scale_y) || !(framebuffer_scale_x > 0.0f) ||
        !(framebuffer_scale_y > 0.0f) || framebuffer_width <= 0 ||
        framebuffer_height <= 0)
        return std::nullopt;
    const double left = std::floor(static_cast<double>(rect.left) * framebuffer_scale_x);
    const double top = std::floor(static_cast<double>(rect.top) * framebuffer_scale_y);
    const double right = std::ceil(static_cast<double>(rect.right) * framebuffer_scale_x);
    const double bottom = std::ceil(static_cast<double>(rect.bottom) * framebuffer_scale_y);
    if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(right) ||
        !std::isfinite(bottom))
        return std::nullopt;
    const double max_width = static_cast<double>(framebuffer_width);
    const double max_height = static_cast<double>(framebuffer_height);
    const double clamped_left = std::clamp(left, 0.0, max_width);
    const double clamped_top = std::clamp(top, 0.0, max_height);
    const double clamped_right = std::clamp(right, 0.0, max_width);
    const double clamped_bottom = std::clamp(bottom, 0.0, max_height);
    if (!(clamped_right > clamped_left) || !(clamped_bottom > clamped_top))
        return std::nullopt;
    return PixelRect{static_cast<int>(clamped_left), static_cast<int>(clamped_top),
                     static_cast<int>(clamped_right - clamped_left),
                     static_cast<int>(clamped_bottom - clamped_top)};
}

PngExportOutcome process_png_export_job(const PngExportJob& job) {
    PngExportOutcome outcome;
    BottomUpRgba8Frame frame;
    frame.pixels = job.rgba.data();
    frame.width = job.framebuffer_width;
    frame.height = job.framebuffer_height;
    frame.row_stride_bytes =
        static_cast<std::size_t>(std::max(job.framebuffer_width, 0)) * 4;
    std::vector<std::uint8_t> png;
    if (!capture_framebuffer_png(frame, job.crop, png, outcome.error)) {
        outcome.diagnostics.push_back(
            {Severity::Error, "png", outcome.error.empty() ? tr("无法编码 PNG") : outcome.error, 0, 0, 0});
        return outcome;
    }
    outcome.diagnostics = save_binary_output(
        job.target, std::span<const std::byte>{
                        reinterpret_cast<const std::byte*>(png.data()), png.size()},
        job.overwrite, job.protected_input);
    outcome.written = !has_errors(outcome.diagnostics);
    if (!outcome.written) {
        outcome.error = outcome.diagnostics.empty()
                            ? std::string{tr("PNG 文件未写出")}
                            : describe(outcome.diagnostics.front());
    }
    return outcome;
}

} // namespace gmtools::imgui
