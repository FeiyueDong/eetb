#pragma once

#include "common/conversion_controls.hpp"
#include "common/preset_store.hpp"
#include "gmtools/gmtools.hpp"

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace gmtools::imgui {

class App;

struct BatchProgressState {
    std::mutex mutex;
    BatchResult result;
};

// State owned by App for the independent (non-modal) batch conversion window.
// The same object survives hiding/reopening the window and holds the last
// completed result even when the window is closed during a running task.
struct BatchDialogState {
    BatchDialogState();

    bool open{false};
    bool focus_requested{false};

    std::vector<std::filesystem::path> inputs;
    std::vector<bool> selected;
    std::string directory_filter{"*"};

    ConversionDraft draft;
    std::string output_directory;
    bool overwrite{false};

    std::filesystem::path loaded_preset_path;
    std::vector<PresetListEntry> presets;
    bool presets_dirty{true};

    std::string feedback;
    int focus_row{-1};

    bool busy{false};
    bool stop_requested{false};
    std::shared_ptr<std::atomic<bool>> stop_flag;
    std::shared_ptr<BatchProgressState> shared_progress;
    BatchResult result;
    bool has_result{false};
    std::string last_message;

    void open_window();
    void refresh_presets();
    bool add_paths(const std::vector<std::filesystem::path>& paths, std::string& message);
    bool add_directory(const std::filesystem::path& directory, const std::string& pattern,
                       std::string& message);
    std::string add_dropped_paths(const std::vector<std::string>& utf8_paths);
    void remove_selected();
    void clear_inputs();
    void load_preset(const ConversionPreset& preset, const std::filesystem::path& source = {});
    void sync_progress();
    void request_stop(App& app);
    bool can_start(App& app, std::string& reason, ConversionPreset* built = nullptr) const;
    bool start(App& app);
    void draw(App& app);
};

} // namespace gmtools::imgui
