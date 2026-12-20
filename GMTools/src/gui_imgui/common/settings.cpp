#include "common/settings.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <string>

namespace gmtools::imgui {
namespace {

constexpr int kSchemaVersion = 1;

std::filesystem::path utf8_path(std::string_view value) { return path_from_utf8(value); }

std::string environment(const char* name) {
    const char* value = std::getenv(name);
    return value ? std::string{value} : std::string{};
}

} // namespace

std::filesystem::path settings_file_path() {
    if (const auto override_path = environment("GMTOOLS_GUI_CONFIG"); !override_path.empty())
        return utf8_path(override_path);
#if defined(_WIN32)
    const auto appdata = environment("APPDATA");
    if (!appdata.empty())
        return utf8_path(appdata) / "GMTools" / "gui-settings.json";
#elif defined(__APPLE__)
    const auto home = environment("HOME");
    if (!home.empty())
        return utf8_path(home) / "Library" / "Application Support" / "GMTools" / "gui-settings.json";
#else
    const auto config_home = environment("XDG_CONFIG_HOME");
    if (!config_home.empty())
        return utf8_path(config_home) / "gmtools" / "gui-settings.json";
    const auto home = environment("HOME");
    if (!home.empty())
        return utf8_path(home) / ".config" / "gmtools" / "gui-settings.json";
#endif
    return std::filesystem::temp_directory_path() / "gmtools-gui-settings.json";
}

AppSettings load_settings(std::string& warning) {
    AppSettings result;
    const auto path = settings_file_path();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec))
        return result;
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        warning = "无法读取界面设置文件，将使用默认设置: " + path_to_utf8(path);
        return result;
    }
    try {
        auto json = nlohmann::json::parse(input);
        if (!json.is_object())
            throw std::runtime_error("设置文件根节点不是对象");
        if (json.value("schema_version", 0) != kSchemaVersion)
            throw std::runtime_error("不支持的设置文件版本");
        if (json.contains("window") && json["window"].is_object()) {
            const auto& window = json["window"];
            result.window_width = std::clamp(window.value("width", result.window_width), 900, 3840);
            result.window_height = std::clamp(window.value("height", result.window_height), 600, 2160);
        }
        const auto theme = json.value("theme", std::string{"light"});
        result.language = json.value("language", std::string{"zh_CN"});
        result.dark_theme = theme == "dark";
        result.remember_directories = json.value("remember_directories", true);
        result.remember_export_settings = json.value("remember_export_settings", false);
        if (json.contains("paths") && json["paths"].is_object()) {
            result.last_input_dir = json["paths"].value("input", std::string{});
            result.last_output_dir = json["paths"].value("output", std::string{});
        }
        if (json.contains("export") && json["export"].is_object()) {
            const auto& export_json = json["export"];
            if (const auto format = format_from_name(export_json.value("format", std::string{}));
                format && *format != FormatId::Auto)
                result.export_format = *format;
            if (const auto unit_name = export_json.value("unit", std::string{}); !unit_name.empty()) {
                result.export_unit = unit_from_name(unit_name);
            }
        }
    } catch (const std::exception& problem) {
        warning = std::string{"界面设置文件无效，将使用默认设置: "} + problem.what();
        return AppSettings{};
    }
    return result;
}

bool save_settings(const AppSettings& settings, std::string& error) {
    const auto path = settings_file_path();
    std::error_code ec;
    if (const auto parent = path.parent_path(); !parent.empty())
        std::filesystem::create_directories(parent, ec);
    if (ec) {
        error = "无法创建设置目录: " + path_to_utf8(path.parent_path()) + "（" + ec.message() + "）";
        return false;
    }
    nlohmann::json json = {
        {"schema_version", kSchemaVersion},
        {"window", {{"width", settings.window_width}, {"height", settings.window_height}}},
        {"language", settings.language},
        {"theme", settings.dark_theme ? "dark" : "light"},
        {"remember_directories", settings.remember_directories},
        {"remember_export_settings", settings.remember_export_settings},
        {"paths", {{"input", settings.last_input_dir}, {"output", settings.last_output_dir}}},
        {"export", {{"format", std::string{name(settings.export_format)}},
                    {"unit", settings.export_unit ? std::string{name(*settings.export_unit)} : std::string{}}}},
    };
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = "无法写入界面设置: " + path_to_utf8(path);
        return false;
    }
    output << json.dump(2) << '\n';
    if (!output) {
        error = "写入界面设置失败: " + path_to_utf8(path);
        return false;
    }
    return true;
}

} // namespace gmtools::imgui
