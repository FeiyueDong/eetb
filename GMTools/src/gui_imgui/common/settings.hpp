#pragma once

#include "gmtools/gmtools.hpp"

#include <filesystem>
#include <optional>
#include <string>

namespace gmtools::imgui {

// Lightweight desktop preferences. File identity, calibration edits and
// overwrite permission are deliberately never stored here.
struct AppSettings {
    int window_width{1280};
    int window_height{820};
    std::string language{"zh_CN"};
    bool dark_theme{false};
    bool remember_directories{true};
    bool remember_export_settings{false};
    std::string last_input_dir;
    std::string last_output_dir;
    FormatId export_format{FormatId::Csv};
    std::optional<Unit> export_unit;
};

std::filesystem::path settings_file_path();
AppSettings load_settings(std::string& warning);
bool save_settings(const AppSettings& settings, std::string& error);

} // namespace gmtools::imgui
