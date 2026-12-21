#pragma once

#include "common/chart_export.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gmtools::imgui {

// One pending chart screenshot request. The page that owns the currently
// drawn chart calls note_key() and add_rect() during the normal draw pass; the
// App reads the framebuffer before buffer swap when a matching frame is ready.
struct ChartCaptureState {
    bool armed{false};
    std::string expected_key;
    std::filesystem::path target;
    bool overwrite{false};
    std::filesystem::path protected_input;
    std::uint64_t generation{0};

    // Per-frame drawing state.
    bool frame_active{false};
    bool frame_key_checked{false};
    bool frame_key_matched{false};
    std::vector<ChartRect> frame_rects;

    void arm(std::string key, std::filesystem::path new_target, bool allow_overwrite,
             std::filesystem::path source_path) {
        armed = true;
        expected_key = std::move(key);
        target = std::move(new_target);
        overwrite = allow_overwrite;
        protected_input = std::move(source_path);
        ++generation;
    }

    void cancel() {
        armed = false;
        expected_key.clear();
        target.clear();
        overwrite = false;
        protected_input.clear();
        frame_active = false;
        frame_key_checked = false;
        frame_key_matched = false;
        frame_rects.clear();
    }

    void begin_frame() {
        frame_active = armed;
        frame_key_checked = false;
        frame_key_matched = false;
        frame_rects.clear();
    }

    // Suppress hover markers/tooltips during the capture frame so they cannot
    // cover the chart; the request is consumed after this one frame.
    bool suppress_overlays() const { return armed; }

    void note_key(std::string_view key) {
        if (!frame_active)
            return;
        frame_key_checked = true;
        frame_key_matched = key == expected_key;
    }

    void add_rect(const ChartRect& rect) {
        if (frame_active && frame_key_matched && rect.valid())
            frame_rects.push_back(rect);
    }

    bool frame_ready() const {
        return frame_active && frame_key_checked && frame_key_matched && !frame_rects.empty();
    }

    bool frame_invalid() const {
        return frame_active &&
               (!frame_key_checked || !frame_key_matched || frame_rects.empty());
    }
};

} // namespace gmtools::imgui
