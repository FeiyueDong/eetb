#include "common/theme.hpp"

#include <implot.h>

namespace gmtools::imgui {
namespace {
bool g_dark = false;
} // namespace

void apply_theme(bool dark) {
    g_dark = dark;
    ImGuiStyle& style = ImGui::GetStyle();
    if (dark)
        ImGui::StyleColorsDark();
    else
        ImGui::StyleColorsLight();

    style.WindowRounding = 6.0f;
    style.ChildRounding = 5.0f;
    style.FrameRounding = 4.0f;
    style.PopupRounding = 5.0f;
    style.ScrollbarRounding = 4.0f;
    style.GrabRounding = 3.0f;
    style.TabRounding = 4.0f;
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.PopupBorderSize = 1.0f;
    style.WindowPadding = ImVec2(12.0f, 10.0f);
    style.FramePadding = ImVec2(8.0f, 5.0f);
    style.ItemSpacing = ImVec2(8.0f, 6.0f);
    style.ItemInnerSpacing = ImVec2(6.0f, 4.0f);
    style.IndentSpacing = 14.0f;
    style.ScrollbarSize = 13.0f;
    style.GrabMinSize = 9.0f;

    auto& colors = style.Colors;
    if (dark) {
        colors[ImGuiCol_Text] = ImVec4(0.91f, 0.93f, 0.96f, 1.0f);
        colors[ImGuiCol_TextDisabled] = ImVec4(0.56f, 0.61f, 0.68f, 1.0f);
        colors[ImGuiCol_WindowBg] = ImVec4(0.115f, 0.13f, 0.155f, 1.0f);
        colors[ImGuiCol_ChildBg] = ImVec4(0.135f, 0.155f, 0.185f, 1.0f);
        colors[ImGuiCol_PopupBg] = ImVec4(0.145f, 0.165f, 0.20f, 0.98f);
        colors[ImGuiCol_Border] = ImVec4(0.27f, 0.31f, 0.37f, 1.0f);
        colors[ImGuiCol_FrameBg] = ImVec4(0.18f, 0.205f, 0.245f, 1.0f);
        colors[ImGuiCol_FrameBgHovered] = ImVec4(0.23f, 0.265f, 0.32f, 1.0f);
        colors[ImGuiCol_FrameBgActive] = ImVec4(0.27f, 0.32f, 0.39f, 1.0f);
        colors[ImGuiCol_TitleBg] = ImVec4(0.11f, 0.13f, 0.16f, 1.0f);
        colors[ImGuiCol_TitleBgActive] = ImVec4(0.13f, 0.16f, 0.20f, 1.0f);
        colors[ImGuiCol_Button] = ImVec4(0.22f, 0.27f, 0.34f, 1.0f);
        colors[ImGuiCol_ButtonHovered] = ImVec4(0.28f, 0.36f, 0.47f, 1.0f);
        colors[ImGuiCol_ButtonActive] = ImVec4(0.23f, 0.42f, 0.62f, 1.0f);
        colors[ImGuiCol_Header] = ImVec4(0.22f, 0.33f, 0.44f, 1.0f);
        colors[ImGuiCol_HeaderHovered] = ImVec4(0.27f, 0.40f, 0.54f, 1.0f);
        colors[ImGuiCol_HeaderActive] = ImVec4(0.25f, 0.44f, 0.63f, 1.0f);
        colors[ImGuiCol_Tab] = ImVec4(0.17f, 0.20f, 0.25f, 1.0f);
        colors[ImGuiCol_TabHovered] = ImVec4(0.26f, 0.38f, 0.52f, 1.0f);
        colors[ImGuiCol_TabSelected] = ImVec4(0.22f, 0.36f, 0.52f, 1.0f);
        colors[ImGuiCol_Separator] = ImVec4(0.27f, 0.31f, 0.37f, 1.0f);
        colors[ImGuiCol_TableHeaderBg] = ImVec4(0.17f, 0.20f, 0.25f, 1.0f);
        colors[ImGuiCol_TableBorderStrong] = ImVec4(0.28f, 0.32f, 0.38f, 1.0f);
        colors[ImGuiCol_TableBorderLight] = ImVec4(0.22f, 0.25f, 0.30f, 1.0f);
        colors[ImGuiCol_TableRowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
        colors[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 1.0f, 1.0f, 0.025f);
        colors[ImGuiCol_TextSelectedBg] = ImVec4(0.23f, 0.43f, 0.64f, 0.55f);
        colors[ImGuiCol_ScrollbarBg] = ImVec4(0.12f, 0.14f, 0.17f, 1.0f);
        colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.31f, 0.36f, 0.43f, 1.0f);
        colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.39f, 0.46f, 0.55f, 1.0f);
    } else {
        colors[ImGuiCol_Text] = ImVec4(0.11f, 0.14f, 0.19f, 1.0f);
        colors[ImGuiCol_TextDisabled] = ImVec4(0.43f, 0.47f, 0.54f, 1.0f);
        colors[ImGuiCol_WindowBg] = ImVec4(0.945f, 0.955f, 0.97f, 1.0f);
        colors[ImGuiCol_ChildBg] = ImVec4(0.975f, 0.98f, 0.99f, 1.0f);
        colors[ImGuiCol_PopupBg] = ImVec4(0.99f, 0.99f, 1.0f, 0.99f);
        colors[ImGuiCol_Border] = ImVec4(0.78f, 0.82f, 0.87f, 1.0f);
        colors[ImGuiCol_FrameBg] = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        colors[ImGuiCol_FrameBgHovered] = ImVec4(0.93f, 0.96f, 0.99f, 1.0f);
        colors[ImGuiCol_FrameBgActive] = ImVec4(0.87f, 0.92f, 0.97f, 1.0f);
        colors[ImGuiCol_TitleBg] = ImVec4(0.90f, 0.92f, 0.95f, 1.0f);
        colors[ImGuiCol_TitleBgActive] = ImVec4(0.86f, 0.90f, 0.95f, 1.0f);
        colors[ImGuiCol_Button] = ImVec4(0.89f, 0.92f, 0.96f, 1.0f);
        colors[ImGuiCol_ButtonHovered] = ImVec4(0.82f, 0.88f, 0.95f, 1.0f);
        colors[ImGuiCol_ButtonActive] = ImVec4(0.72f, 0.82f, 0.93f, 1.0f);
        colors[ImGuiCol_Header] = ImVec4(0.84f, 0.90f, 0.97f, 1.0f);
        colors[ImGuiCol_HeaderHovered] = ImVec4(0.77f, 0.86f, 0.96f, 1.0f);
        colors[ImGuiCol_HeaderActive] = ImVec4(0.68f, 0.80f, 0.94f, 1.0f);
        colors[ImGuiCol_Tab] = ImVec4(0.88f, 0.91f, 0.95f, 1.0f);
        colors[ImGuiCol_TabHovered] = ImVec4(0.80f, 0.88f, 0.96f, 1.0f);
        colors[ImGuiCol_TabSelected] = ImVec4(0.72f, 0.83f, 0.95f, 1.0f);
        colors[ImGuiCol_Separator] = ImVec4(0.80f, 0.84f, 0.89f, 1.0f);
        colors[ImGuiCol_TableHeaderBg] = ImVec4(0.91f, 0.94f, 0.97f, 1.0f);
        colors[ImGuiCol_TableBorderStrong] = ImVec4(0.78f, 0.82f, 0.87f, 1.0f);
        colors[ImGuiCol_TableBorderLight] = ImVec4(0.86f, 0.89f, 0.93f, 1.0f);
        colors[ImGuiCol_TableRowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
        colors[ImGuiCol_TableRowBgAlt] = ImVec4(0.0f, 0.0f, 0.0f, 0.025f);
        colors[ImGuiCol_TextSelectedBg] = ImVec4(0.72f, 0.83f, 0.95f, 0.85f);
        colors[ImGuiCol_ScrollbarBg] = ImVec4(0.94f, 0.95f, 0.97f, 1.0f);
        colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.75f, 0.79f, 0.84f, 1.0f);
        colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.63f, 0.69f, 0.76f, 1.0f);
    }

    auto& plot = ImPlot::GetStyle();
    plot.LineWeight = 1.4f;
    plot.PlotBorderSize = 1.0f;
    plot.PlotPadding = ImVec2(8.0f, 6.0f);
    plot.LabelPadding = ImVec2(5.0f, 5.0f);
    plot.FitPadding = ImVec2(0.03f, 0.06f);
    plot.Colors[ImPlotCol_FrameBg] = colors[ImGuiCol_ChildBg];
    plot.Colors[ImPlotCol_PlotBg] = dark ? ImVec4(0.10f, 0.115f, 0.14f, 1.0f)
                                         : ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    plot.Colors[ImPlotCol_PlotBorder] = colors[ImGuiCol_Border];
    plot.Colors[ImPlotCol_AxisText] = dark ? ImVec4(0.80f, 0.84f, 0.90f, 1.0f)
                                           : ImVec4(0.24f, 0.28f, 0.34f, 1.0f);
    plot.Colors[ImPlotCol_AxisGrid] = dark ? ImVec4(0.60f, 0.65f, 0.72f, 0.22f)
                                           : ImVec4(0.35f, 0.40f, 0.48f, 0.18f);
    plot.Colors[ImPlotCol_LegendBg] = colors[ImGuiCol_PopupBg];
    plot.Colors[ImPlotCol_LegendBorder] = colors[ImGuiCol_Border];
    plot.Colors[ImPlotCol_LegendText] = colors[ImGuiCol_Text];
    plot.Colors[ImPlotCol_InlayText] = colors[ImGuiCol_Text];
    plot.Colors[ImPlotCol_TitleText] = colors[ImGuiCol_Text];
    plot.Colors[ImPlotCol_Line] = dark ? ImVec4(0.36f, 0.66f, 0.97f, 1.0f)
                                       : ImVec4(0.13f, 0.42f, 0.78f, 1.0f);
    plot.Colors[ImPlotCol_MarkerFill] = colors[ImGuiCol_Text];
}

ImVec4 accent_color() {
    return g_dark ? ImVec4(0.36f, 0.66f, 0.97f, 1.0f) : ImVec4(0.13f, 0.40f, 0.73f, 1.0f);
}

ImVec4 muted_color() {
    return g_dark ? ImVec4(0.58f, 0.63f, 0.70f, 1.0f) : ImVec4(0.42f, 0.46f, 0.53f, 1.0f);
}

ImVec4 error_color() {
    return g_dark ? ImVec4(0.96f, 0.46f, 0.42f, 1.0f) : ImVec4(0.75f, 0.19f, 0.14f, 1.0f);
}

ImVec4 warning_color() {
    return g_dark ? ImVec4(0.95f, 0.69f, 0.31f, 1.0f) : ImVec4(0.66f, 0.40f, 0.04f, 1.0f);
}

ImVec4 success_color() {
    return g_dark ? ImVec4(0.42f, 0.79f, 0.55f, 1.0f) : ImVec4(0.10f, 0.50f, 0.24f, 1.0f);
}

} // namespace gmtools::imgui
