#pragma once

#include "common/localization.hpp"
#include "gmtools/gmtools.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace gmtools::imgui {

enum class ThemeSetting { System, Light, Dark };

std::string_view theme_setting_code(ThemeSetting setting);
std::optional<ThemeSetting> theme_setting_from_code(std::string_view code);
bool detected_system_dark_theme();
bool resolve_dark_theme(ThemeSetting setting);

// Lightweight desktop preferences. File identity, calibration edits and
// overwrite permission are deliberately never stored here.
struct AppSettings {
    int window_width{1280};
    int window_height{820};
    LanguageSetting language_mode{LanguageSetting::System};
    ThemeSetting theme_mode{ThemeSetting::System};
    // Compatibility/effective-value mirrors for existing call sites. The
    // persisted preference is language_mode/theme_mode.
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
