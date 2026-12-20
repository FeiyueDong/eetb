#include "settings.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <type_traits>

namespace mdc {
namespace {
using json = nlohmann::json;

template <typename T>
std::optional<T> read_number(const json &object, const char *key, const std::string &label,
                             std::vector<std::string> &warnings) {
    if (!object.contains(key)) return std::nullopt;
    const auto &value = object.at(key);
    if (!value.is_number()) {
        warnings.push_back("配置项 " + label + " 类型无效，已使用默认值");
        return std::nullopt;
    }
    T result{};
    if constexpr (std::is_same_v<T, int>) {
        if (!value.is_number_integer()) {
            warnings.push_back("配置项 " + label + " 必须是整数，已使用默认值");
            return std::nullopt;
        }
        const auto raw = value.get<long long>();
        if (raw < std::numeric_limits<int>::min() || raw > std::numeric_limits<int>::max()) {
            warnings.push_back("配置项 " + label + " 超出范围，已使用默认值");
            return std::nullopt;
        }
        result = static_cast<int>(raw);
    } else {
        result = static_cast<T>(value.get<double>());
    }
    return result;
}

bool read_bool(const json &object, const char *key, const std::string &label,
               std::vector<std::string> &warnings, bool &value) {
    if (!object.contains(key)) return false;
    if (!object.at(key).is_boolean()) {
        warnings.push_back("配置项 " + label + " 类型无效，已使用默认值");
        return false;
    }
    value = object.at(key).get<bool>();
    return true;
}

void read_string(const json &object, const char *key, const std::string &label,
                 std::vector<std::string> &warnings, std::string &value) {
    if (!object.contains(key)) return;
    if (!object.at(key).is_string()) {
        warnings.push_back("配置项 " + label + " 类型无效，已使用默认值");
        return;
    }
    value = object.at(key).get<std::string>();
}

void read_fallback(const json &read_root, const char *format_key, const std::string &label,
                   std::vector<std::string> &warnings, FormatDefaults &defaults) {
    if (!read_root.contains(format_key)) return;
    const auto &format = read_root.at(format_key);
    if (!format.is_object()) {
        warnings.push_back("配置项 " + label + " 类型无效，已使用默认值");
        return;
    }
    bool has_value = false;
    if (format.contains("fallback_sensitivity")) {
        const auto &value = format.at("fallback_sensitivity");
        if (value.is_number()) {
            const auto number = value.get<double>();
            if (std::isfinite(number) && number > 0.0) {
                defaults.fallback_sensitivity = number;
                has_value = true;
            } else {
                warnings.push_back("配置项 " + label + ".fallback_sensitivity 必须为正数，已忽略");
            }
        } else if (!value.is_null()) {
            warnings.push_back("配置项 " + label + ".fallback_sensitivity 类型无效，已忽略");
        }
    }
    // 旧配置没有 enabled 字段时按是否存在有效值推断；新配置分别管理
    // “启用”和“有效值”，启用但未填写有效值不会自动变成有效标定参数。
    defaults.fallback_enabled = has_value;
    if (format.contains("fallback_enabled")) {
        const auto &enabled = format.at("fallback_enabled");
        if (enabled.is_boolean()) {
            defaults.fallback_enabled = enabled.get<bool>();
        } else {
            warnings.push_back("配置项 " + label + ".fallback_enabled 类型无效，已按是否存在有效值推断");
        }
    }
    if (defaults.fallback_enabled && !has_value) {
        warnings.push_back("配置项 " + label + " 已启用备用灵敏度但未填写有效正数，读取时不会使用该值");
    }
}

json optional_number(const std::optional<double> &value) {
    return value ? json(*value) : json(nullptr);
}

std::optional<std::filesystem::path> config_root_directory() {
#ifdef _WIN32
    const wchar_t *local = _wgetenv(L"LOCALAPPDATA");
    std::filesystem::path base;
    if (local && *local) {
        base = std::filesystem::path(local);
    } else if (const wchar_t *profile = _wgetenv(L"USERPROFILE")) {
        base = std::filesystem::path(profile) / L"AppData" / L"Local";
    } else {
        return std::nullopt;
    }
    return base / L"EETB";
#else
    if (const char *xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        return std::filesystem::path(xdg) / "eetb";
    }
    if (const char *home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / ".config" / "eetb";
    }
    return std::nullopt;
#endif
}

std::filesystem::path config_directory_for(bool legacy) {
#ifdef _WIN32
    const std::filesystem::path leaf = legacy ? L"MonitoringDataConverter" : L"MDConvert";
#else
    const std::filesystem::path leaf = legacy ? "MonitoringDataConverter" : "MDConvert";
#endif
    if (const auto root = config_root_directory()) return *root / leaf;
    std::error_code ec;
    const auto temp = std::filesystem::temp_directory_path(ec);
    if (!ec) return temp / "eetb" / leaf;
    return std::filesystem::path(".eetb") / leaf;
}
} // namespace

std::filesystem::path config_directory() {
    return config_directory_for(false);
}

std::filesystem::path legacy_config_directory() { return config_directory_for(true); }

std::filesystem::path settings_file_path() { return config_directory() / "settings.json"; }
std::filesystem::path legacy_settings_file_path() {
    return legacy_config_directory() / "settings.json";
}
std::filesystem::path imgui_ini_path() { return config_directory() / "imgui.ini"; }

AppSettings load_settings(const std::filesystem::path &path, std::vector<std::string> &warnings) {
    AppSettings settings;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return settings;
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        warnings.push_back("无法读取配置文件，已使用默认设置: " + path_to_utf8(path));
        return settings;
    }
    json root;
    try {
        in >> root;
    } catch (const std::exception &e) {
        warnings.push_back("配置文件损坏，已使用默认设置: " + path_to_utf8(path));
        return settings;
    }
    if (!root.is_object()) {
        warnings.push_back("配置文件格式无效，已使用默认设置: " + path_to_utf8(path));
        return settings;
    }

    if (root.contains("ui")) {
        const auto &ui = root.at("ui");
        if (!ui.is_object()) {
            warnings.push_back("配置项 ui 类型无效，已使用默认值");
        } else {
            read_bool(ui, "dark_theme", "ui.dark_theme", warnings, settings.dark_theme);
            if (const auto scale = read_number<double>(ui, "font_scale", "ui.font_scale", warnings)) {
                if (std::isfinite(*scale) && *scale >= 0.5 && *scale <= 3.0)
                    settings.font_scale = static_cast<float>(*scale);
                else
                    warnings.push_back("配置项 ui.font_scale 超出范围，已使用默认值");
            }
            if (const auto width = read_number<int>(ui, "window_width", "ui.window_width", warnings)) {
                if (*width >= 640 && *width <= 10000)
                    settings.window_width = *width;
                else
                    warnings.push_back("配置项 ui.window_width 超出范围，已使用默认值");
            }
            if (const auto height = read_number<int>(ui, "window_height", "ui.window_height", warnings)) {
                if (*height >= 480 && *height <= 10000)
                    settings.window_height = *height;
                else
                    warnings.push_back("配置项 ui.window_height 超出范围，已使用默认值");
            }
        }
    }
    if (root.contains("paths") && root.at("paths").is_object()) {
        const auto &paths = root.at("paths");
        read_string(paths, "last_input_dir", "paths.last_input_dir", warnings, settings.last_input_dir);
        read_string(paths, "last_output_dir", "paths.last_output_dir", warnings, settings.last_output_dir);
    }
    if (root.contains("read")) {
        const auto &read_root = root.at("read");
        if (!read_root.is_object()) {
            warnings.push_back("配置项 read 类型无效，已使用默认值");
        } else {
            read_fallback(read_root, "dat", "read.dat", warnings, settings.dat);
            read_fallback(read_root, "tdms", "read.tdms", warnings, settings.tdms);
            read_fallback(read_root, "modified_mseed", "read.modified_mseed", warnings,
                          settings.modified_mseed);
        }
    }
    if (root.contains("export") && root.at("export").is_object()) {
        const auto &exp = root.at("export");
        std::string format = "csv";
        read_string(exp, "format", "export.format", warnings, format);
        if (format == "csv") settings.export_defaults.format = ExportFormat::Csv;
        else if (format == "txt") settings.export_defaults.format = ExportFormat::Txt;
        else warnings.push_back("配置项 export.format 无效，已使用默认值");
        read_bool(exp, "include_header", "export.include_header", warnings,
                  settings.export_defaults.include_header);
        std::string delimiter = "tab";
        read_string(exp, "txt_delimiter", "export.txt_delimiter", warnings, delimiter);
        if (delimiter == "tab") settings.export_defaults.txt_delimiter = '\t';
        else if (delimiter == "space") settings.export_defaults.txt_delimiter = ' ';
        else warnings.push_back("配置项 export.txt_delimiter 无效，已使用默认值");
        read_bool(exp, "time_column", "export.time_column", warnings,
                  settings.export_defaults.time_column);
        std::string unit = "m/s2";
        read_string(exp, "unit", "export.unit", warnings, unit);
        if (const auto parsed = output_unit_from_string(unit)) settings.export_defaults.unit = *parsed;
        else warnings.push_back("配置项 export.unit 无效，已使用默认值");
        if (const auto precision = read_number<int>(exp, "precision", "export.precision", warnings)) {
            if (*precision >= 1 && *precision <= 17) settings.export_defaults.precision = *precision;
            else warnings.push_back("配置项 export.precision 超出范围（1..17），已使用默认值");
        }
        if (exp.contains("order")) {
            const auto &order = exp.at("order");
            std::array<Direction, 3> parsed{Direction::Unknown, Direction::Unknown, Direction::Unknown};
            bool valid = order.is_array() && order.size() == 3;
            if (valid) {
                for (std::size_t i = 0; i < 3; ++i) {
                    if (!order[i].is_string()) { valid = false; break; }
                    const auto dir = direction_from_name(order[i].get<std::string>());
                    if (!dir) { valid = false; break; }
                    parsed[i] = *dir;
                }
            }
            if (valid && valid_direction_order(parsed))
                settings.export_defaults.order = parsed;
            else
                warnings.push_back("配置项 export.order 无效，已使用默认值 EW / NS / UD");
        }
    }
    if (root.contains("batch") && root.at("batch").is_object()) {
        read_bool(root.at("batch"), "overwrite", "batch.overwrite", warnings,
                  settings.batch_overwrite);
    }
    return settings;
}

AppSettings load_settings_with_legacy(const std::filesystem::path &path,
                                      const std::filesystem::path &legacy_path,
                                      std::vector<std::string> &warnings) {
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) return load_settings(path, warnings);
    ec.clear();
    if (!std::filesystem::exists(legacy_path, ec)) return load_settings(path, warnings);

    std::vector<std::string> legacy_warnings;
    auto settings = load_settings(legacy_path, legacy_warnings);
    if (legacy_warnings.empty()) {
        warnings.push_back("未找到新位置配置，已读取旧位置配置: " + path_to_utf8(legacy_path) +
                           "；保存时将写入 " + path_to_utf8(path));
    } else {
        warnings.insert(warnings.end(), legacy_warnings.begin(), legacy_warnings.end());
    }
    return settings;
}

bool save_settings(const std::filesystem::path &path, const AppSettings &settings, std::string &error) {
    error.clear();
    json root;
    root["version"] = 1;
    root["ui"] = {{"dark_theme", settings.dark_theme},
                  {"font_scale", settings.font_scale},
                  {"window_width", settings.window_width},
                  {"window_height", settings.window_height}};
    root["paths"] = {{"last_input_dir", settings.last_input_dir},
                     {"last_output_dir", settings.last_output_dir}};
    root["read"] = {
        {"dat", {{"fallback_enabled", settings.dat.fallback_enabled},
                 {"fallback_sensitivity",
                  optional_number(settings.dat.fallback_enabled ? settings.dat.fallback_sensitivity
                                                                : std::nullopt)}}},
        {"tdms", {{"fallback_enabled", settings.tdms.fallback_enabled},
                  {"fallback_sensitivity",
                   optional_number(settings.tdms.fallback_enabled ? settings.tdms.fallback_sensitivity
                                                                  : std::nullopt)}}},
        {"modified_mseed",
         {{"fallback_enabled", settings.modified_mseed.fallback_enabled},
          {"fallback_sensitivity",
           optional_number(settings.modified_mseed.fallback_enabled
                               ? settings.modified_mseed.fallback_sensitivity
                               : std::nullopt)}}},
    };
    root["export"] = {
        {"format", settings.export_defaults.format == ExportFormat::Csv ? "csv" : "txt"},
        {"include_header", settings.export_defaults.include_header},
        {"txt_delimiter", settings.export_defaults.txt_delimiter == ' ' ? "space" : "tab"},
        {"time_column", settings.export_defaults.time_column},
        {"unit", std::string(output_unit_symbol(settings.export_defaults.unit))},
        {"precision", settings.export_defaults.precision},
        {"order", {std::string(direction_name(settings.export_defaults.order[0])),
                   std::string(direction_name(settings.export_defaults.order[1])),
                   std::string(direction_name(settings.export_defaults.order[2]))}},
    };
    root["batch"] = {{"overwrite", settings.batch_overwrite}};

    const auto parent = path.parent_path();
    std::error_code ec;
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);
    if (ec) {
        error = "无法创建配置目录: " + path_to_utf8(parent);
        return false;
    }
    auto temp = path;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "无法写入配置文件: " + path_to_utf8(temp);
            return false;
        }
        out << root.dump(2) << '\n';
        out.flush();
        if (!out) {
            error = "写入配置文件失败: " + path_to_utf8(temp);
            return false;
        }
    }
    std::filesystem::rename(temp, path, ec);
    if (ec) {
        // Windows 上 rename 不能替换已有文件；先尝试移除再重命名。
        std::error_code remove_ec;
        std::filesystem::remove(path, remove_ec);
        ec.clear();
        std::filesystem::rename(temp, path, ec);
    }
    if (ec) {
        std::error_code cleanup_ec;
        std::filesystem::remove(temp, cleanup_ec);
        error = "无法提交配置文件 " + path_to_utf8(path) + ": " + ec.message();
        return false;
    }
    return true;
}

ReadOptions make_read_options(const AppSettings &settings, FileFormat format) {
    ReadOptions options;
    options.format = format;
    const auto pick = [](const FormatDefaults &defaults) -> std::optional<double> {
        if (!defaults.fallback_enabled) return std::nullopt;
        return defaults.fallback_sensitivity;
    };
    options.fallback_dat = pick(settings.dat);
    options.fallback_tdms = pick(settings.tdms);
    options.fallback_mseed = pick(settings.modified_mseed);
    return options;
}

} // namespace mdc
