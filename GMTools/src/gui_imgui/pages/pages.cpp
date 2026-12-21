#include "pages/pages.hpp"

#include "app.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>

#include <string>

namespace gmtools::imgui {
namespace {

std::string readable_formats_text() {
    std::string text;
    for (const auto& info : formats()) {
        if (!info.readable)
            continue;
        if (!text.empty())
            text += "  ·  ";
        text += upper_ascii(std::string{info.name});
    }
    return text;
}

void draw_empty_state(App& app) {
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = ImGui::GetContentRegionAvail().y;
    ImGui::Dummy(ImVec2(width, std::max(24.0f, height * 0.18f)));
    const float wrap_width = std::min(620.0f, std::max(260.0f, width - 40.0f));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap_width);
    ImGui::TextColored(accent_color(), "%s", tr("尚未打开地震动记录"));
    ImGui::Spacing();
    muted_text(tr("将单个文件拖放到窗口，或点击下方按钮选择文件。"));
    muted_text(tr("可读取格式：") + readable_formats_text());
    muted_text(tr("打开后默认勾选全部通道并显示第一个通道；点击通道名称只切换查看通道。"));
    ImGui::Spacing();
    if (primary_button(tr("打开文件…"), ImVec2(150.0f, 0.0f)))
        app.choose_file();
    ImGui::PopTextWrapPos();
}

} // namespace

void draw_pages(App& app) {
    if (!ImGui::BeginTabBar("##main_pages", ImGuiTabBarFlags_FittingPolicyScroll))
        return;
    const auto& ws = app.workspace;
    const bool has_record = ws.record.valid();

    if (ImGui::BeginTabItem((std::string{tr("时程分析")} + "###page_time").c_str())) {
        app.page = Page::TimeHistory;
        if (!has_record)
            draw_empty_state(app);
        else
            draw_time_history_page(app);
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem((std::string{tr("频谱分析")} + "###page_frequency").c_str())) {
        app.page = Page::Frequency;
        if (!has_record)
            draw_empty_state(app);
        else
            draw_spectrum_page(app);
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem((std::string{tr("反应谱分析")} + "###page_response").c_str())) {
        app.page = Page::ResponseSpectrum;
        if (!has_record)
            draw_empty_state(app);
        else
            draw_response_spectrum_page(app);
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem((std::string{tr("地震动参数")} + "###page_parameters").c_str())) {
        app.page = Page::GroundMotion;
        if (!has_record)
            draw_empty_state(app);
        else
            draw_ground_motion_page(app);
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

} // namespace gmtools::imgui
