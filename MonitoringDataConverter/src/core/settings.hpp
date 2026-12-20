#pragma once

#include "../core/converter.hpp"
#include "../core/reader.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mdc {

struct FormatDefaults {
    bool fallback_enabled{false};               // 是否启用格式备用灵敏度
    std::optional<double> fallback_sensitivity; // count/(m/s^2)
};

struct AppSettings {
    bool dark_theme{false};
    float font_scale{1.0f};
    int window_width{1280};
    int window_height{860};

    std::string last_input_dir;
    std::string last_output_dir;

    FormatDefaults dat;
    FormatDefaults tdms;
    FormatDefaults modified_mseed;

    ExportSettings export_defaults;
    bool batch_overwrite{false};
};

std::filesystem::path config_directory();
std::filesystem::path settings_file_path();
std::filesystem::path imgui_ini_path();

// 缺失时返回默认值；损坏或无效字段安全回退并加入 warnings。
AppSettings load_settings(const std::filesystem::path &path, std::vector<std::string> &warnings);
bool save_settings(const std::filesystem::path &path, const AppSettings &settings, std::string &error);

ReadOptions make_read_options(const AppSettings &settings, FileFormat format);

} // namespace mdc
