#include "common/file_dialog.hpp"

#include "common/localization.hpp"
#include "gmtools/gmtools.hpp"

#include <nfd.h>

#include <array>

namespace gmtools::imgui {
namespace {

bool g_file_dialog_available = false;

constexpr const char* kDataFilterName =
    "地震动数据 (*.txt;*.dat;*.csv;*.tsv;*.at2;*.vt2;*.dt2;*.sac;*.mseed;*.miniseed;*.msd;*.ms;*.NS;*.EW;*.UD;*.NS1;*.EW1;*.UD1;*.NS2;*.EW2;*.UD2)";
constexpr const char* kDataFilterSpec =
    "txt,dat,csv,tsv,at2,vt2,dt2,sac,mseed,miniseed,msd,ms,ns,ew,ud,ns1,ew1,ud1,ns2,ew2,ud2,NS,EW,UD,NS1,EW1,UD1,NS2,EW2,UD2";

std::array<nfdu8filteritem_t, 2> data_filters() {
    return {{
        {tr(kDataFilterName), kDataFilterSpec},
        {tr("所有文件 (*.*)"), "*"},
    }};
}

FileDialogResult dialog_error() {
    return {std::nullopt, NFD_GetError() ? NFD_GetError() : tr("未知原生文件对话框错误")};
}

} // namespace

void set_file_dialog_available(bool available) { g_file_dialog_available = available; }

FileDialogResult open_file_dialog(const std::string& default_dir) {
    if (!g_file_dialog_available)
        return {std::nullopt, tr("原生文件对话框未初始化")};
    nfdu8char_t* out = nullptr;
    const auto filters = data_filters();
    const auto result = NFD_OpenDialogU8(&out, filters.data(),
                                         static_cast<nfdfiltersize_t>(filters.size()),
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

FileDialogResult open_files_dialog(const std::string& default_dir) {
    const auto result = open_files_multi_dialog(default_dir);
    if (!result.error.empty())
        return {std::nullopt, result.error};
    if (result.paths.empty())
        return {std::nullopt, {}};
    return {result.paths.front(), {}};
}

MultiFileDialogResult open_files_multi_dialog(const std::string& default_dir) {
    MultiFileDialogResult result;
    if (!g_file_dialog_available) {
        result.error = tr("原生文件对话框未初始化");
        return result;
    }
    const nfdpathset_t* paths = nullptr;
    const auto filters = data_filters();
    const auto status = NFD_OpenDialogMultipleU8(&paths, filters.data(),
                                                 static_cast<nfdfiltersize_t>(filters.size()),
                                                 default_dir.empty() ? nullptr : default_dir.c_str());
    if (status != NFD_OKAY || !paths) {
        if (status == NFD_ERROR)
            result.error = NFD_GetError() ? NFD_GetError() : tr("未知原生文件对话框错误");
        if (paths)
            NFD_PathSet_Free(paths);
        return result;
    }
    nfdpathsetsize_t count = 0;
    if (NFD_PathSet_GetCount(paths, &count) == NFD_OKAY) {
        for (nfdpathsetsize_t i = 0; i < count; ++i) {
            nfdu8char_t* item = nullptr;
            if (NFD_PathSet_GetPathU8(paths, i, &item) == NFD_OKAY && item) {
                result.paths.push_back(path_from_utf8(item));
                NFD_PathSet_FreePathU8(item);
            }
        }
    }
    NFD_PathSet_Free(paths);
    return result;
}

FileDialogResult open_json_dialog(const std::string& default_dir, const std::string& filter_label) {
    if (!g_file_dialog_available)
        return {std::nullopt, tr("原生文件对话框未初始化")};
    const std::string label = tr(filter_label) + " (*.json)";
    const nfdu8filteritem_t filters[] = {
        {label.c_str(), "json"},
        {tr("所有文件 (*.*)"), "*"},
    };
    nfdu8char_t* out = nullptr;
    const auto result = NFD_OpenDialogU8(&out, filters, 2,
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

FileDialogResult save_json_dialog(const std::string& default_dir, const std::string& default_name,
                                  const std::string& filter_label) {
    if (!g_file_dialog_available)
        return {std::nullopt, tr("原生文件对话框未初始化")};
    const std::string label = tr(filter_label) + " (*.json)";
    const nfdu8filteritem_t filters[] = {
        {label.c_str(), "json"},
        {tr("所有文件 (*.*)"), "*"},
    };
    nfdu8char_t* out = nullptr;
    const auto result = NFD_SaveDialogU8(&out, filters, 2,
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
        return {std::nullopt, tr("原生文件对话框未初始化")};
    std::string pattern = extension;
    if (!pattern.empty() && pattern.front() == '.')
        pattern.erase(pattern.begin());
    const std::string label = tr(filter_label) + " (*." + pattern + ")";
    const nfdu8filteritem_t filters[] = {{label.c_str(), pattern.c_str()},
                                         {tr("所有文件 (*.*)"), "*"}};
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
        return {std::nullopt, tr("原生文件对话框未初始化")};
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
