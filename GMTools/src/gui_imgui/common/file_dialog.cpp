#include "common/file_dialog.hpp"

#include "gmtools/gmtools.hpp"

#include <nfd.h>

namespace gmtools::imgui {
namespace {

bool g_file_dialog_available = false;

const nfdu8filteritem_t kDataFilters[] = {
    {"地震动数据 (*.txt;*.dat;*.csv;*.tsv;*.at2;*.vt2;*.dt2;*.sac;*.mseed;*.miniseed;*.msd;*.ms;*.NS;*.EW;*.UD;*.NS1;*.EW1;*.UD1;*.NS2;*.EW2;*.UD2)",
     "txt,dat,csv,tsv,at2,vt2,dt2,sac,mseed,miniseed,msd,ms,ns,ew,ud,ns1,ew1,ud1,ns2,ew2,ud2,NS,EW,UD,NS1,EW1,UD1,NS2,EW2,UD2"},
    {"所有文件 (*.*)", "*"},
};
constexpr nfdfiltersize_t kDataFilterCount = sizeof(kDataFilters) / sizeof(kDataFilters[0]);
const nfdu8filteritem_t kJsonFilters[] = {
    {"Profile 文件 (*.json)", "json"},
    {"所有文件 (*.*)", "*"},
};
constexpr nfdfiltersize_t kJsonFilterCount = sizeof(kJsonFilters) / sizeof(kJsonFilters[0]);

FileDialogResult dialog_error() {
    return {std::nullopt, NFD_GetError() ? NFD_GetError() : "未知原生文件对话框错误"};
}

} // namespace

void set_file_dialog_available(bool available) { g_file_dialog_available = available; }

FileDialogResult open_file_dialog(const std::string& default_dir) {
    if (!g_file_dialog_available)
        return {std::nullopt, "原生文件对话框未初始化"};
    nfdu8char_t* out = nullptr;
    const auto result = NFD_OpenDialogU8(&out, kDataFilters, kDataFilterCount,
                                         default_dir.empty() ? nullptr : default_dir.c_str());
    if (result == NFD_OKAY && out) {
        const auto path = path_from_utf8(out);
        NFD_FreePathU8(out);
        return {path, {}};
    }
    if (result == NFD_ERROR)
        return dialog_error();
    return {std::nullopt, {}};
}

FileDialogResult open_json_dialog(const std::string& default_dir) {
    if (!g_file_dialog_available)
        return {std::nullopt, "原生文件对话框未初始化"};
    nfdu8char_t* out = nullptr;
    const auto result = NFD_OpenDialogU8(&out, kJsonFilters, kJsonFilterCount,
                                         default_dir.empty() ? nullptr : default_dir.c_str());
    if (result == NFD_OKAY && out) {
        const auto path = path_from_utf8(out);
        NFD_FreePathU8(out);
        return {path, {}};
    }
    if (result == NFD_ERROR)
        return dialog_error();
    return {std::nullopt, {}};
}

FileDialogResult save_json_dialog(const std::string& default_dir, const std::string& default_name) {
    if (!g_file_dialog_available)
        return {std::nullopt, "原生文件对话框未初始化"};
    nfdu8char_t* out = nullptr;
    const auto result = NFD_SaveDialogU8(&out, kJsonFilters, kJsonFilterCount,
                                         default_dir.empty() ? nullptr : default_dir.c_str(),
                                         default_name.empty() ? nullptr : default_name.c_str());
    if (result == NFD_OKAY && out) {
        auto path = path_from_utf8(out);
        NFD_FreePathU8(out);
        if (path.extension().empty())
            path += ".json";
        return {path, {}};
    }
    if (result == NFD_ERROR)
        return dialog_error();
    return {std::nullopt, {}};
}

FileDialogResult save_file_dialog(const std::string& default_dir, const std::string& default_name,
                                  const std::string& extension, const std::string& filter_label) {
    if (!g_file_dialog_available)
        return {std::nullopt, "原生文件对话框未初始化"};
    std::string pattern = extension;
    if (!pattern.empty() && pattern.front() == '.')
        pattern.erase(pattern.begin());
    const std::string label = filter_label + " (*." + pattern + ")";
    const nfdu8filteritem_t filters[] = {{label.c_str(), pattern.c_str()}, {"所有文件 (*.*)", "*"}};
    nfdu8char_t* out = nullptr;
    const auto result = NFD_SaveDialogU8(&out, filters, 2,
                                         default_dir.empty() ? nullptr : default_dir.c_str(),
                                         default_name.empty() ? nullptr : default_name.c_str());
    if (result == NFD_OKAY && out) {
        auto path = path_from_utf8(out);
        NFD_FreePathU8(out);
        if (!extension.empty() && path.extension().empty()) {
            if (extension.front() == '.')
                path += path_from_utf8(extension);
            else
                path += path_from_utf8("." + extension);
        }
        return {path, {}};
    }
    if (result == NFD_ERROR)
        return dialog_error();
    return {std::nullopt, {}};
}

FileDialogResult pick_folder_dialog(const std::string& default_dir) {
    if (!g_file_dialog_available)
        return {std::nullopt, "原生文件对话框未初始化"};
    nfdu8char_t* out = nullptr;
    const auto result = NFD_PickFolderU8(&out, default_dir.empty() ? nullptr : default_dir.c_str());
    if (result == NFD_OKAY && out) {
        const auto path = path_from_utf8(out);
        NFD_FreePathU8(out);
        return {path, {}};
    }
    if (result == NFD_ERROR)
        return dialog_error();
    return {std::nullopt, {}};
}

} // namespace gmtools::imgui
