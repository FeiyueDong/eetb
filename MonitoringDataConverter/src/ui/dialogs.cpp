#include "ui.hpp"

#include <imgui.h>
#include <nfd.h>

#include <algorithm>

namespace mdc::ui {
namespace {
const nfdu8filteritem_t kDataFilters[] = {
    {"监测数据 (*.dat;*.tdms;*.mseed;*.miniseed)", "dat,tdms,mseed,miniseed"},
    {"所有文件 (*.*)", "*"},
};
constexpr nfdfiltersize_t kDataFilterCount = sizeof(kDataFilters) / sizeof(kDataFilters[0]);

const char *nullable(const std::string &text) { return text.empty() ? nullptr : text.c_str(); }

bool ensure_nfd(App &app) {
    if (app.nfd_ready) return true;
    app.open_error("文件对话框不可用", "原生文件对话框未能初始化。请检查系统图形环境后重新启动程序。");
    return false;
}
} // namespace

std::optional<std::filesystem::path> dialog_open_file(App &app) {
    if (!ensure_nfd(app)) return std::nullopt;
    const std::string default_dir = app.settings.last_input_dir;
    nfdu8char_t *out = nullptr;
    const auto result = NFD_OpenDialogU8(&out, kDataFilters, kDataFilterCount, nullable(default_dir));
    if (result == NFD_OKAY && out) {
        std::filesystem::path path = path_from_utf8(out);
        NFD_FreePathU8(out);
        return path;
    }
    if (result == NFD_ERROR) {
        app.open_error("文件对话框错误", NFD_GetError() ? NFD_GetError() : "未知错误");
    }
    return std::nullopt;
}

std::vector<std::filesystem::path> dialog_open_files(App &app) {
    std::vector<std::filesystem::path> paths;
    if (!ensure_nfd(app)) return paths;
    const std::string default_dir = app.settings.last_input_dir;
    const nfdpathset_t *set = nullptr;
    const auto result = NFD_OpenDialogMultipleU8(&set, kDataFilters, kDataFilterCount, nullable(default_dir));
    if (result == NFD_OKAY && set) {
        nfdpathsetsize_t count = 0;
        if (NFD_PathSet_GetCount(set, &count) == NFD_OKAY) {
            for (nfdpathsetsize_t i = 0; i < count; ++i) {
                nfdu8char_t *out = nullptr;
                if (NFD_PathSet_GetPathU8(set, i, &out) == NFD_OKAY && out) {
                    paths.push_back(path_from_utf8(out));
                    NFD_PathSet_FreePathU8(out);
                }
            }
        }
        NFD_PathSet_Free(set);
    } else if (result == NFD_ERROR) {
        app.open_error("文件对话框错误", NFD_GetError() ? NFD_GetError() : "未知错误");
    }
    return paths;
}

std::optional<std::filesystem::path> dialog_save_file(App &app, const std::string &default_dir,
                                                      const std::string &default_name,
                                                      const std::string &extension) {
    if (!ensure_nfd(app)) return std::nullopt;
    std::string pattern = extension;
    if (!pattern.empty() && pattern.front() == '.') pattern.erase(pattern.begin());
    std::string label = "CSV 文件 (*.csv)";
    if (pattern == "txt") label = "TXT 文件 (*.txt)";
    else if (pattern == "csv") label = "CSV 文件 (*.csv)";
    const nfdu8filteritem_t filters[] = {{label.c_str(), pattern.c_str()}, {"所有文件 (*.*)", "*"}};
    nfdu8char_t *out = nullptr;
    const auto result = NFD_SaveDialogU8(&out, filters, 2, nullable(default_dir), nullable(default_name));
    if (result == NFD_OKAY && out) {
        std::filesystem::path path = path_from_utf8(out);
        NFD_FreePathU8(out);
        if (!extension.empty() && path.extension().empty()) {
            path += extension;
        }
        return path;
    }
    if (result == NFD_ERROR) {
        app.open_error("文件对话框错误", NFD_GetError() ? NFD_GetError() : "未知错误");
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> dialog_pick_folder(App &app, const std::string &default_dir) {
    if (!ensure_nfd(app)) return std::nullopt;
    nfdu8char_t *out = nullptr;
    const auto result = NFD_PickFolderU8(&out, nullable(default_dir));
    if (result == NFD_OKAY && out) {
        std::filesystem::path path = path_from_utf8(out);
        NFD_FreePathU8(out);
        return path;
    }
    if (result == NFD_ERROR) {
        app.open_error("文件对话框错误", NFD_GetError() ? NFD_GetError() : "未知错误");
    }
    return std::nullopt;
}

void draw_dialogs(App &app) {
    static const char *kPopup = "错误##mdc";
    if (app.error_modal_requested) {
        ImGui::OpenPopup(kPopup);
        app.error_modal_requested = false;
    }
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(
        ImVec2(std::min(display.x * 0.85f, 580.0f), std::min(display.y * 0.45f, 260.0f)),
        ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(420.0f, 180.0f),
                                        ImVec2(display.x * 0.92f, display.y * 0.75f));
    if (ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        const float footer_height =
            ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
        ImGui::BeginChild("##error_body", ImVec2(0.0f, -footer_height), false);
        ImGui::TextColored(ImVec4(0.85f, 0.28f, 0.22f, 1.0f), "%s",
                           app.error_title.empty() ? "发生错误" : app.error_title.c_str());
        ImGui::Separator();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
        ImGui::TextUnformatted(app.error_message.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
        ImGui::Separator();
        if (ImGui::Button("确定", ImVec2(120.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace mdc::ui
