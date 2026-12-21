#include "common/preset_store.hpp"

#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/settings.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>

namespace gmtools::imgui {
namespace {

bool path_inside(const std::filesystem::path& root, const std::filesystem::path& candidate) {
    const auto root_text = path_to_utf8(root);
    const auto candidate_text = path_to_utf8(candidate);
    if (root_text.empty() || candidate_text.size() <= root_text.size())
        return false;
    if (candidate_text.compare(0, root_text.size(), root_text) != 0)
        return false;
    const char separator = candidate_text[root_text.size()];
    return separator == '/' || separator == '\\';
}

std::string clipped_utf8(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes)
        return std::string{text};
    std::size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xc0) == 0x80)
        --cut;
    return std::string{text.substr(0, cut)};
}

} // namespace

std::filesystem::path presets_directory() {
    const auto settings = settings_file_path();
    auto root = settings.parent_path();
    if (root.empty())
        root = std::filesystem::path{"."};
    auto directory = root / "presets";
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    return directory;
}

std::vector<std::filesystem::path> preset_files() {
    std::vector<std::filesystem::path> result;
    const auto directory = presets_directory();
    std::error_code ec;
    std::filesystem::directory_iterator it(directory, ec);
    if (ec)
        return result;
    const std::filesystem::directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec)
            break;
        std::error_code type_ec;
        if (!it->is_regular_file(type_ec) || type_ec)
            continue;
        auto extension = path_to_utf8(it->path().extension());
        for (auto& c : extension)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
        if (extension == ".json")
            result.push_back(it->path());
    }
    std::ranges::sort(result, [](const auto& left, const auto& right) {
        return path_to_utf8(left.filename()) < path_to_utf8(right.filename());
    });
    return result;
}

std::string preset_file_name(const std::string& name) {
    const auto trimmed = trim(name);
    std::string base;
    bool pending_dash = false;
    for (const unsigned char c : trimmed) {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                             (c >= '0' && c <= '9') || c == '_' || c == '-' || c >= 0x80;
        if (allowed) {
            if (pending_dash && !base.empty())
                base += '-';
            pending_dash = false;
            if (c >= 'A' && c <= 'Z')
                base += static_cast<char>(c - 'A' + 'a');
            else
                base += static_cast<char>(c);
        } else {
            pending_dash = true;
        }
    }
    while (!base.empty() && (base.back() == '-' || base.back() == '_'))
        base.pop_back();
    base = clipped_utf8(base, 80);
    if (base.empty())
        base = "preset";
    return base + ".json";
}

std::filesystem::path suggested_preset_path(const std::string& name) {
    return presets_directory() / path_from_utf8(preset_file_name(name));
}

std::string preset_display_name(const std::filesystem::path& file) {
    const auto loaded = load_preset(file);
    if (!has_errors(loaded.diagnostics) && !loaded.preset.name.empty())
        return loaded.preset.name;
    return path_to_utf8(file.stem());
}

std::string preset_summary(const std::filesystem::path& file) {
    const auto loaded = load_preset(file);
    if (has_errors(loaded.diagnostics))
        return tr("无法加载：") + describe(loaded.diagnostics.front());
    const auto& preset = loaded.preset;
    std::string summary = format_text(preset.read.format) + " → " + format_text(preset.write.format);
    if (preset.selection.mode == ChannelSelectionMode::Quantity)
        summary += tr(" · 仅") + quantity_text(preset.selection.quantity);
    return summary;
}

Diagnostics save_preset_file(const std::filesystem::path& file, const ConversionPreset& preset,
                             bool overwrite) {
    if (file.empty()) {
        Diagnostics diagnostics;
        diagnostics.push_back({Severity::Error, "preset", tr("未指定预设文件路径"), 0, 0, 0});
        return diagnostics;
    }
    std::error_code ec;
    const auto parent = file.parent_path();
    if (path_inside(presets_directory(), file)) {
        if (!parent.empty())
            std::filesystem::create_directories(parent, ec);
        if (ec) {
            Diagnostics diagnostics;
            diagnostics.push_back({Severity::Error, "preset",
                                   std::string{tr("无法创建预设目录: ")} +
                                       path_to_utf8(parent) + tr("（") + ec.message() + tr("）"),
                                   0, 0, 0});
            return diagnostics;
        }
    }
    return save_preset(file, preset, overwrite, {});
}

bool remove_preset_file(const std::filesystem::path& file) {
    std::error_code ec;
    const auto root = std::filesystem::absolute(presets_directory(), ec);
    if (ec)
        return false;
    ec.clear();
    const auto managed = std::filesystem::absolute(file, ec).lexically_normal();
    if (ec)
        return false;
    const auto normalized_root = root.lexically_normal();
    auto root_text = path_to_utf8(normalized_root);
    auto managed_text = path_to_utf8(managed);
#ifdef _WIN32
    auto lower = [](std::string& text) {
        for (auto& c : text)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
    };
    lower(root_text);
    lower(managed_text);
#endif
    if (!path_inside(path_from_utf8(root_text), path_from_utf8(managed_text)))
        return false;
    std::error_code type_ec;
    if (!std::filesystem::is_regular_file(managed, type_ec) || type_ec)
        return false;
    return std::filesystem::remove(managed, ec) && !ec;
}

std::vector<PresetListEntry> load_preset_entries() {
    std::vector<PresetListEntry> entries;
    for (const auto& file : preset_files()) {
        PresetListEntry entry;
        entry.path = file;
        const auto loaded = load_preset(file);
        if (has_errors(loaded.diagnostics)) {
            entry.valid = false;
            entry.name = path_to_utf8(file.stem());
            entry.error = describe(loaded.diagnostics.front());
            entry.summary = tr("无法加载：") + entry.error;
        } else {
            entry.valid = true;
            entry.preset = loaded.preset;
            entry.name = entry.preset.name.empty() ? path_to_utf8(file.stem()) : entry.preset.name;
            entry.summary = format_text(entry.preset.read.format) + " → " +
                            format_text(entry.preset.write.format);
            if (entry.preset.selection.mode == ChannelSelectionMode::Quantity)
                entry.summary += tr(" · 仅") + quantity_text(entry.preset.selection.quantity);
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

} // namespace gmtools::imgui
