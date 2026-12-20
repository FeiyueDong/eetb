#include "pages/pages.hpp"

#include "app.hpp"
#include "common/format.hpp"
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
    ImGui::TextColored(accent_color(), "尚未打开地震动记录");
    ImGui::Spacing();
    muted_text("将单个文件拖放到窗口，或点击下方按钮选择文件。");
    muted_text("可读取格式：" + readable_formats_text());
    muted_text("打开后默认勾选全部通道并显示第一个通道；点击通道名称只切换查看通道。");
    ImGui::Spacing();
    if (primary_button("打开文件…", ImVec2(150.0f, 0.0f)))
        app.choose_file();
    ImGui::PopTextWrapPos();
}

void draw_disabled_feature_page(App& app, const char* title, const char* future, const char* description) {
    auto& ws = app.workspace;
    const auto* trace = ws.viewed_trace();
    if (trace) {
        ImGui::TextColored(accent_color(), "%s", title);
        ImGui::SameLine();
        muted_text("当前通道：" + trace_title(*trace, ws.selection.view_channel + 1));
    } else {
        ImGui::TextColored(accent_color(), "%s", title);
    }
    ImGui::Separator();
    const float height = ImGui::GetContentRegionAvail().y;
    ImGui::Dummy(ImVec2(0.0f, std::max(16.0f, height * 0.16f)));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(680.0f, ImGui::GetContentRegionAvail().x - 20.0f));
    ImGui::TextDisabled("%s", future);
    ImGui::Spacing();
    muted_text(description);
    muted_text("本阶段只保留统一页面框架与当前查看通道上下文，不显示模拟曲线、假参数或未兑现的计算入口。");
    muted_text("现有核心算法与命令行功能保持不变，待后续阶段接入。");
    ImGui::PopTextWrapPos();
}

} // namespace

void draw_pages(App& app) {
    if (!ImGui::BeginTabBar("##main_pages", ImGuiTabBarFlags_FittingPolicyScroll))
        return;
    const auto& ws = app.workspace;
    const bool has_record = ws.record.valid();

    if (ImGui::BeginTabItem("时程分析###page_time")) {
        app.page = Page::TimeHistory;
        if (!has_record)
            draw_empty_state(app);
        else
            draw_time_history_page(app);
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("频谱分析###page_frequency")) {
        app.page = Page::Frequency;
        if (!has_record)
            draw_empty_state(app);
        else
            draw_disabled_feature_page(
                app, "频谱分析", "频谱分析将在 G04 阶段接入",
                "计划承接 FFT 模值谱、单边幅值谱、FAS 与 Welch PSD，并支持原始/处理后对比。");
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("反应谱分析###page_response")) {
        app.page = Page::ResponseSpectrum;
        if (!has_record)
            draw_empty_state(app);
        else
            draw_disabled_feature_page(
                app, "反应谱分析", "反应谱分析将在 G04 阶段接入",
                "计划承接弹性反应谱 Sd、Sv、Sa、PSV、PSA，以及阻尼比、周期范围等既有参数。");
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("地震动参数###page_parameters")) {
        app.page = Page::GroundMotion;
        if (!has_record)
            draw_empty_state(app);
        else
            draw_disabled_feature_page(
                app, "地震动参数", "地震动参数将在 G04 阶段接入",
                "计划按时域统计、峰值、能量、持时等分组展示已有指标，并支持原始/处理后对比。");
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

} // namespace gmtools::imgui
