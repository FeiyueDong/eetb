#include "dialogs/misc_dialogs.hpp"

#include "app.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace gmtools::imgui {

void draw_message_modal(App&, MessageModal& modal) {
    if (!modal.open)
        return;
    const std::string modal_title = std::string{tr("提示")} + "###gmtools_message_modal";
    const char* id = modal_title.c_str();
    if (!ImGui::IsPopupOpen(id))
        ImGui::OpenPopup(id);
    if (!begin_modal(id, ImVec2(560.0f, 320.0f), ImVec2(360.0f, 180.0f)))
        return;

    bool close = false;
    ImGui::TextColored(accent_color(), "%s",
                       modal.title.empty() ? tr("提示") : modal.title.c_str());
    ImGui::Separator();
    const float footer_height = ImGui::GetFrameHeightWithSpacing() + 6.0f;
    ImGui::BeginChild("##message_body", ImVec2(0.0f, -footer_height), false);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(modal.message.c_str());
    ImGui::PopTextWrapPos();
    if (!modal.details.empty()) {
        ImGui::Spacing();
        muted_text(tr("详细信息"));
        const float details_height = std::max(80.0f, ImGui::GetContentRegionAvail().y - 4.0f);
        text_panel("##message_details", modal.details, ImVec2(0.0f, details_height), false);
    }
    ImGui::EndChild();
    ImGui::Separator();
    if (primary_button(tr("确定"), ImVec2(120.0f, 0.0f)))
        close = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        close = true;
    if (close) {
        modal.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void draw_confirm_modal(App&, ConfirmModal& modal) {
    if (!modal.open)
        return;
    const std::string modal_title = std::string{tr("确认操作")} + "###gmtools_confirm_modal";
    const char* id = modal_title.c_str();
    if (!ImGui::IsPopupOpen(id))
        ImGui::OpenPopup(id);
    if (!begin_modal(id, ImVec2(560.0f, 280.0f), ImVec2(380.0f, 170.0f)))
        return;

    std::function<void()> invoke;
    bool cancel = false;
    ImGui::TextColored(accent_color(), "%s",
                       modal.title.empty() ? tr("确认") : modal.title.c_str());
    ImGui::Separator();
    const float footer_height = ImGui::GetFrameHeightWithSpacing() + 6.0f;
    ImGui::BeginChild("##confirm_body", ImVec2(0.0f, -footer_height), false);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(modal.message.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::Separator();
    if (ImGui::Button(tr("取消"), ImVec2(100.0f, 0.0f)) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        cancel = true;
    ImGui::SameLine();
    if (primary_button(modal.confirm_label.empty() ? tr("确定") : modal.confirm_label.c_str(),
                       ImVec2(130.0f, 0.0f)) ||
        ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        invoke = std::move(modal.on_confirm);
        modal.on_confirm = nullptr;
    }
    if (cancel || invoke) {
        modal.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (invoke)
        invoke();
}

void DetailsDialogState::open_dialog(App&) {
    open = true;
    tab = 0;
}

void DetailsDialogState::close_dialog() {
    open = false;
    ImGui::CloseCurrentPopup();
}

void DetailsDialogState::draw(App& app) {
    if (!open)
        return;
    const std::string modal_title = std::string{tr("文件与通道详情")} + "###gmtools_details_modal";
    const char* id = modal_title.c_str();
    if (!ImGui::IsPopupOpen(id))
        ImGui::OpenPopup(id);
    if (!begin_modal(id, ImVec2(880.0f, 660.0f), ImVec2(540.0f, 380.0f)))
        return;

    bool close = false;
    auto& ws = app.workspace;
    ImGui::TextColored(accent_color(), "%s", tr("文件与通道详情"));
    if (!ws.record.valid()) {
        muted_text(tr("尚未打开记录。"));
    } else {
        const auto& record = ws.record;
        const auto& data = record.record->data;
        const auto* trace = ws.viewed_trace();
        ImGui::SameLine();
        muted_text(path_to_utf8(record.source_path.filename()));
        ImGui::Separator();
        const float footer_height = ImGui::GetFrameHeightWithSpacing() + 6.0f;
        ImGui::BeginChild("##details_body", ImVec2(0.0f, -footer_height), false);
        if (ImGui::BeginTabBar("##details_tabs", ImGuiTabBarFlags_None)) {
            if (ImGui::BeginTabItem((std::string{tr("概览")} + "###details_tab_overview").c_str())) {
                if (ImGui::BeginTable("##overview", 2,
                                      ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                          ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn(tr("字段"), ImGuiTableColumnFlags_WidthFixed, 130.0f);
                    ImGui::TableSetupColumn(tr("值"), ImGuiTableColumnFlags_WidthStretch);
                    const auto row = [](const char* label, const std::string& value) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(label);
                        ImGui::TableNextColumn();
                        ImGui::PushTextWrapPos(0.0f);
                        ImGui::TextUnformatted(value.c_str());
                        ImGui::PopTextWrapPos();
                    };
                    row(tr("文件"), path_to_utf8(record.source_path));
                    row(tr("格式"), format_text(data.source_format));
                    row(tr("导入方式"), record.import_method.empty()
                                            ? std::string{tr("配置导入")}
                                            : tr(record.import_method));
                    row(tr("数据版本"), std::to_string(record.version));
                    row(tr("通道"), std::to_string(data.traces.size()) + tr("（已勾选处理 ") +
                                        std::to_string(ws.selection.checked_count()) + tr("）"));
                    row(tr("导入诊断"),
                        std::to_string((record.input ? record.input->diagnostics.size() : 0) +
                                       record.record->diagnostics.size()) +
                            tr(" 条"));
                    if (trace) {
                        row(tr("当前查看通道"),
                            trace_title(*trace, ws.selection.view_channel + 1));
                        row(tr("样本数"), std::to_string(trace->samples.size()));
                        row(tr("采样间隔 dt"),
                            trace->dt_seconds ? displayed_number(*trace->dt_seconds) + " s"
                                              : std::string{tr("未知")});
                        if (trace->dt_seconds && *trace->dt_seconds > 0.0)
                            row(tr("采样率 fs"), displayed_number(1.0 / *trace->dt_seconds) + " Hz");
                        row(tr("样本跨度 (N-1)dt"),
                            trace->sample_span() ? displayed_number(*trace->sample_span()) + " s"
                                                 : std::string{tr("未知")});
                        row(tr("记录长度 N dt"),
                            trace->record_length() ? displayed_number(*trace->record_length()) + " s"
                                                   : std::string{tr("未知")});
                        row(tr("物理量"), quantity_text(trace->quantity));
                        row(tr("单位"), std::string{name(trace->unit)});
                        row(tr("相对起点"),
                            trace->relative_start_seconds
                                ? displayed_number(*trace->relative_start_seconds) + " s"
                                : std::string{tr("未提供")});
                        row(tr("首样本 UTC"),
                            trace->start_time ? timestamp(*trace->start_time)
                                              : std::string{tr("未提供")});
                        const auto attr = [&](const char* key) {
                            const auto it = trace->attributes.find(key);
                            return it == trace->attributes.end() ? std::string{tr("未提供")}
                                                                 : it->second;
                        };
                        row(tr("源标识 (SID)"), attr("channel.source_id"));
                        row("Network", attr("station.network"));
                        row("Station", attr("station.code"));
                        row("Location", attr("station.location"));
                        row("Channel code", attr("channel.code"));
                        if (trace->attributes.contains("calibration.source"))
                            row(tr("标定来源"), attr("calibration.source"));
                        if (trace->attributes.contains("source.original_unit"))
                            row(tr("原始单位"), attr("source.original_unit"));
                    }
                    ImGui::EndTable();
                }
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem((std::string{tr("元数据")} + "###details_tab_metadata").c_str())) {
                if (ImGui::BeginChild("##metadata_scroll", ImVec2(0.0f, 0.0f), false)) {
                    muted_text(tr("文件级元数据"));
                    text_panel("##file_metadata", metadata_text(data.attributes), ImVec2(0.0f, 120.0f),
                               false, tr("（无文件级元数据）"));
                    ImGui::Spacing();
                    muted_text(tr("当前通道元数据"));
                    if (trace)
                        text_panel("##trace_metadata", metadata_text(trace->attributes),
                                   ImVec2(0.0f, 220.0f), false, tr("（无通道元数据）"));
                    else
                        muted_text(tr("（没有当前通道）"));
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem((std::string{tr("诊断")} + "###details_tab_diagnostics").c_str())) {
                Diagnostics combined;
                if (record.input)
                    combined.insert(combined.end(), record.input->diagnostics.begin(),
                                    record.input->diagnostics.end());
                combined.insert(combined.end(), record.record->diagnostics.begin(),
                                record.record->diagnostics.end());
                text_panel("##details_diagnostics", diagnostic_text(combined), ImVec2(0.0f, 0.0f),
                           false, tr("（无诊断）"));
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
    }
    ImGui::Separator();
    if (primary_button(tr("关闭"), ImVec2(120.0f, 0.0f)) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        close = true;
    if (close)
        close_dialog();
    ImGui::EndPopup();
}

} // namespace gmtools::imgui
