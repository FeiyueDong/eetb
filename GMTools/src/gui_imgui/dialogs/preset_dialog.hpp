#pragma once

#include "common/preset_store.hpp"
#include "gmtools/gmtools.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace gmtools::imgui {

class App;

enum class PresetDialogMode {
    MainRecord, // apply a selected preset to the current record by re-reading
    Batch,      // apply a selected preset to the batch conversion draft
};

// Conversion preset manager modal. The managed directory is derived from
// settings_file_path().parent_path()/presets; legacy Qt preset directories are
// only accessed through explicit import so they are never overwritten.
struct PresetDialogState {
    bool open{false};
    PresetDialogMode mode{PresetDialogMode::MainRecord};
    std::vector<PresetListEntry> entries;
    int selected{-1};
    std::string save_name;
    std::string rename_name;
    std::string feedback;

    enum class Pending {
        None,
        OverwriteSave,
        OverwriteImport,
        OverwriteExport,
        Delete,
        ApplyRecord,
    };
    Pending pending{Pending::None};
    ConversionPreset pending_preset;
    std::filesystem::path pending_path;
    std::string pending_label;

    void open_dialog(PresetDialogMode open_mode);
    void reload(const std::filesystem::path& select_path = {});
    void draw(App& app);
};

} // namespace gmtools::imgui
