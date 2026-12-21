#pragma once

#include "gmtools/gmtools.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace gmtools::imgui {

// Conversion presets managed by this GUI live next to the ImGui settings file:
// `<settings_file_path().parent_path()>/presets`. The legacy Qt presets use a
// different directory and are never read or overwritten by these helpers.
std::filesystem::path presets_directory();
std::vector<std::filesystem::path> preset_files();

std::string preset_file_name(const std::string& name);
std::filesystem::path suggested_preset_path(const std::string& name);
std::string preset_display_name(const std::filesystem::path& file);
std::string preset_summary(const std::filesystem::path& file);

// Stores a preset in the managed directory or at an explicitly chosen export
// path. Overwrite must be authorized by the caller for this write only.
Diagnostics save_preset_file(const std::filesystem::path& file, const ConversionPreset& preset,
                             bool overwrite);
// Removes only JSON files inside the managed presets directory.
bool remove_preset_file(const std::filesystem::path& file);

struct PresetListEntry {
    std::filesystem::path path;
    std::string name;
    std::string summary;
    bool valid{false};
    std::string error;
    ConversionPreset preset;
};

// Loads every managed preset once, preserving catalogue order. Invalid files
// stay listed so the user can inspect, import over or delete them.
std::vector<PresetListEntry> load_preset_entries();

} // namespace gmtools::imgui
