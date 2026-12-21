#include "dialogs/preset_dialog.hpp"

#include "app.hpp"
#include "common/file_dialog.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <exception>
#include <set>

namespace gmtools::imgui {
namespace {

bool validate_preset_payload(const ConversionPreset& preset, std::string& error) {
    error.clear();
    try {
        (void)encode_preset(preset);
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
    return true;
}

bool current_preset_for_mode(App& app, PresetDialogMode mode, ConversionPreset& preset,
                             std::string& error) {
    error.clear();
    if (mode == PresetDialogMode::Batch)
        return app.batch.draft.build(preset, error);
    preset = app.current_main_preset();
    if (!validate_preset_payload(preset, error)) {
        error = tr("当前记录配置不符合转换预设契约：") + error;
        return false;
    }
    return true;
}

const PresetListEntry* selected_entry(const PresetDialogState& state) {
    if (state.selected < 0 || state.selected >= static_cast<int>(state.entries.size()))
        return nullptr;
    return &state.entries[static_cast<std::size_t>(state.selected)];
}

} // namespace

void PresetDialogState::reload(const std::filesystem::path& select_path) {
    std::filesystem::path preferred = select_path;
    if (preferred.empty() && selected >= 0 && selected < static_cast<int>(entries.size()))
        preferred = entries[static_cast<std::size_t>(selected)].path;
    entries = load_preset_entries();
    selected = -1;
    if (!preferred.empty()) {
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].path == preferred) {
                selected = static_cast<int>(i);
                break;
            }
        }
    }
    if (selected < 0 && !entries.empty())
        selected = 0;
    rename_name = selected >= 0 ? entries[static_cast<std::size_t>(selected)].name : std::string{};
    pending = Pending::None;
    pending_preset = ConversionPreset{};
    pending_path.clear();
    pending_label.clear();
}

void PresetDialogState::open_dialog(PresetDialogMode open_mode) {
    mode = open_mode;
    open = true;
    feedback.clear();
    save_name.clear();
    reload();
}

void PresetDialogState::draw(App& app) {
    const std::string popup_id = std::string{tr("转换预设")} + "###gmtools_preset_modal";
    const char* preset_popup_id = popup_id.c_str();
    if (!open) {
        if (ImGui::IsPopupOpen(preset_popup_id)) {
            if (ImGui::BeginPopupModal(preset_popup_id, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
        }
        return;
    }
    if (!ImGui::IsPopupOpen(preset_popup_id))
        ImGui::OpenPopup(preset_popup_id);
    if (!begin_modal(preset_popup_id, ImVec2(920.0f, 760.0f), ImVec2(660.0f, 480.0f)))
        return;

    bool close_requested = false;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::GetIO().WantTextInput) {
        if (pending != Pending::None)
            pending = Pending::None;
        else
            close_requested = true;
    }
    if (selected >= static_cast<int>(entries.size()))
        selected = entries.empty() ? -1 : static_cast<int>(entries.size()) - 1;

    ImGui::TextColored(accent_color(), "%s", tr("转换预设"));
    ImGui::SameLine();
    muted_text(mode == PresetDialogMode::Batch
                   ? tr("配置读取、通道筛选与写出；应用于批量转换草稿")
                   : tr("配置读取、通道筛选与写出；完整应用于当前记录"));
    ImGui::PushTextWrapPos(0.0f);
    muted_text(tr("预设目录：") + path_to_utf8(presets_directory()));
    muted_text(tr("预设只包含读取、通道筛选与 Writer 参数，不包含路径、文件身份、覆盖授权或波形数据。"
                  "加载/修改草稿不会写回文件；旧 Qt 预设可通过“导入 JSON…”从旧预设目录选择，原文件不会被修改。"));
    ImGui::PopTextWrapPos();
    ImGui::Separator();

    const float footer_height = ImGui::GetFrameHeightWithSpacing() + 8.0f;
    ImGui::BeginChild("##preset_body", ImVec2(0.0f, -footer_height), false);

    ImGui::BeginChild("##preset_list", ImVec2(0.0f, 150.0f), ImGuiChildFlags_Borders);
    if (entries.empty())
        muted_text(tr("预设目录中暂无预设。可导入 JSON 或把当前配置保存为新预设。"));
    for (std::size_t i = 0; i < entries.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        const auto& entry = entries[i];
        const std::string label = entry.name + (entry.valid ? "" : tr("（无法加载）"));
        const bool is_selected = static_cast<int>(i) == selected;
        if (ImGui::Selectable(label.c_str(), is_selected)) {
            selected = static_cast<int>(i);
            rename_name = entry.name;
            pending = Pending::None;
            feedback.clear();
        }
        const std::string tooltip = entry.summary + "\n" + path_to_utf8(entry.path);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", tooltip.c_str());
        if (is_selected)
            ImGui::SetItemDefaultFocus();
        ImGui::PopID();
    }
    ImGui::EndChild();

    const auto* entry = selected_entry(*this);
    if (entry) {
        ImGui::Text(tr("所选预设：%s"), entry->name.c_str());
        muted_text(tr("文件：") + path_to_utf8(entry->path));
        if (entry->valid)
            muted_text(tr("摘要：") + entry->summary);
        else
            ImGui::TextColored(error_color(), tr("无法加载：%s"), entry->error.c_str());
    } else {
        muted_text(tr("未选择预设。"));
    }

    const bool valid_selected = entry && entry->valid;
    if (mode == PresetDialogMode::Batch) {
        ImGui::BeginDisabled(!valid_selected || app.busy());
        if (primary_button(tr("应用所选预设到批量草稿"), ImVec2(220.0f, 0.0f))) {
            const auto preset = entry->preset;
            const auto source = entry->path;
            app.batch.load_preset(preset, source);
            app.set_status(std::string{tr("已加载转换预设“")} + entry->name +
                           tr("”到批量转换草稿（未写回预设文件）"));
            close_requested = true;
        }
        ImGui::EndDisabled();
        tooltip_if_hovered(valid_selected
                               ? tr("将完整预设应用到批量转换窗口的草稿；批量窗口中的修改不会自动写回。")
                               : tr("请选择一个可加载的预设。"));
    } else {
        const bool record_ready = app.workspace.record.valid() && !app.busy();
        ImGui::BeginDisabled(!valid_selected || !record_ready);
        if (primary_button(tr("完整应用到当前记录…"), ImVec2(190.0f, 0.0f))) {
            pending = Pending::ApplyRecord;
            pending_preset = entry->preset;
            pending_label = entry->name;
            pending_path.clear();
            feedback.clear();
        }
        ImGui::EndDisabled();
        tooltip_if_hovered(!app.workspace.record.valid()
                               ? tr("请先打开一条当前记录。")
                               : (app.busy() ? tr("当前有后台任务正在执行，请完成后再应用。")
                                             : tr("按预设读取配置从源文件重新解析当前记录；需再次确认。")));
        ImGui::SameLine();
        ImGui::BeginDisabled(!valid_selected || app.busy());
        if (ImGui::Button(tr("载入到批量转换草稿"), ImVec2(170.0f, 0.0f))) {
            const auto preset = entry->preset;
            const auto source = entry->path;
            app.batch.load_preset(preset, source);
            app.batch.open_window();
            app.set_status(std::string{tr("已把转换预设“")} + entry->name +
                           tr("”载入批量转换草稿（未改当前记录）"));
            close_requested = true;
        }
        ImGui::EndDisabled();
        tooltip_if_hovered(tr("不修改当前记录；在批量窗口中编辑后可另存为新预设。"));
    }

    if (pending != Pending::None) {
        ImGui::SeparatorText(tr("确认操作"));
        std::string message;
        std::string confirm_label = tr("确认");
        switch (pending) {
        case Pending::OverwriteSave:
        case Pending::OverwriteImport:
            message = std::string{tr("预设“")} + pending_label + tr("”已存在。确认覆盖该预设文件？");
            confirm_label = tr("确认覆盖");
            break;
        case Pending::OverwriteExport:
            message = std::string{tr("导出目标文件已存在：\n")} + pending_label +
                      "\n" + tr("确认覆盖该文件？");
            confirm_label = tr("确认覆盖");
            break;
        case Pending::Delete:
            message = std::string{tr("确认删除预设“")} + pending_label +
                      tr("”？\n只会删除新 GUI 预设目录中的该 JSON 文件。");
            confirm_label = tr("确认删除");
            break;
        case Pending::ApplyRecord:
            message = std::string{tr("确认将预设“")} + pending_label +
                      tr("”完整应用到当前记录？\n将按预设读取配置从源文件重新解析当前记录；成功后替换当前记录，"
                         "使现有处理结果与分析缓存按既有规则失效。失败或取消会保留当前记录。源文件不会被修改。");
            if (app.workspace.record.has_unexported_edits())
                message += std::string{"\n"} +
                           tr("注意：当前记录有尚未随导出写出的通道参数修改，继续将丢弃这些修改。");
            confirm_label = tr("确认重新解析并应用");
            break;
        case Pending::None:
            break;
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(warning_color(), "%s", message.c_str());
        ImGui::PopTextWrapPos();
        ImGui::BeginDisabled(app.busy());
        if (primary_button(confirm_label.c_str(), ImVec2(180.0f, 0.0f))) {
            const auto action = pending;
            pending = Pending::None;
            if (action == Pending::OverwriteSave || action == Pending::OverwriteImport ||
                action == Pending::OverwriteExport) {
                const auto target = pending_path;
                const auto payload = pending_preset;
                const auto diagnostics = save_preset_file(target, payload, true);
                if (has_errors(diagnostics)) {
                    feedback = tr("无法保存预设：") + diagnostic_text(diagnostics);
                } else {
                    feedback = tr("已保存预设：") + path_to_utf8(target);
                    if (action != Pending::OverwriteExport)
                        reload(target);
                }
            } else if (action == Pending::Delete) {
                const auto target = pending_path;
                const auto name = pending_label;
                if (remove_preset_file(target)) {
                    feedback = std::string{tr("已删除预设：“")} + name + tr("”");
                    reload();
                } else {
                    feedback = tr("删除失败：只能删除新 GUI 预设目录中的 JSON 文件。");
                }
            } else if (action == Pending::ApplyRecord) {
                const auto payload = pending_preset;
                feedback.clear();
                app.start_apply_preset_to_record(payload);
                close_requested = true;
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(tr("取消"), ImVec2(100.0f, 0.0f)))
            pending = Pending::None;
    }

    ImGui::SeparatorText(mode == PresetDialogMode::Batch ? tr("保存当前批量草稿为预设")
                                                         : tr("保存当前记录配置为预设"));
    ImGui::TextUnformatted(tr("预设名称"));
    ImGui::SameLine(120.0f);
    ImGui::SetNextItemWidth(280.0f);
    ImGui::InputTextWithHint("##preset_save_name", tr("例如：标准 CSV 转换"), &save_name);
    ImGui::SameLine();
    if (ImGui::Button(tr("保存当前配置"))) {
        const auto name = trim(save_name);
        if (name.empty()) {
            feedback = tr("请输入预设名称。");
        } else {
            ConversionPreset preset;
            std::string error;
            if (!current_preset_for_mode(app, mode, preset, error)) {
                feedback = tr("当前配置无效，无法保存：") + error;
            } else {
                preset.name = name;
                if (!validate_preset_payload(preset, error)) {
                    feedback = tr("预设无效：") + error;
                } else {
                    const auto target = suggested_preset_path(name);
                    if (std::filesystem::exists(target)) {
                        pending = Pending::OverwriteSave;
                        pending_preset = preset;
                        pending_path = target;
                        pending_label = name;
                    } else {
                        const auto diagnostics = save_preset_file(target, preset, false);
                        if (has_errors(diagnostics)) {
                            feedback = tr("无法保存预设：") + diagnostic_text(diagnostics);
                        } else {
                            feedback = std::string{tr("已保存预设：“")} + name + tr("”");
                            save_name.clear();
                            reload(target);
                        }
                    }
                }
            }
        }
    }
    tooltip_if_hovered(tr("预设复用核心 ConversionPreset 契约；不保存路径、文件身份或覆盖授权。"));
    ImGui::PushTextWrapPos(0.0f);
    muted_text(mode == PresetDialogMode::Batch
                   ? tr("保存来源：批量窗口当前草稿（尚未写回预设，需要明确保存）。")
                   : tr("保存来源：当前记录的读取配置与界面默认输出格式；不会保存文件身份与路径。"));
    ImGui::PopTextWrapPos();

    ImGui::SeparatorText(tr("重命名所选预设"));
    ImGui::TextUnformatted(tr("新名称"));
    ImGui::SameLine(120.0f);
    ImGui::SetNextItemWidth(280.0f);
    ImGui::InputTextWithHint("##preset_rename_name", tr("预设显示名称"), &rename_name);
    ImGui::SameLine();
    const auto* rename_entry = selected_entry(*this);
    const bool can_rename = rename_entry && rename_entry->valid;
    ImGui::BeginDisabled(!can_rename);
    if (ImGui::Button(tr("重命名"))) {
        const auto trimmed = trim(rename_name);
        if (trimmed.empty()) {
            feedback = tr("请输入新的预设名称。");
        } else {
            const auto old_path = rename_entry->path;
            auto preset = rename_entry->preset;
            preset.name = trimmed;
            std::string error;
            if (!validate_preset_payload(preset, error)) {
                feedback = tr("预设无效：") + error;
            } else {
                const auto target = suggested_preset_path(trimmed);
                if (target != old_path && std::filesystem::exists(target)) {
                    feedback = tr("已存在同名预设，未重命名。");
                } else {
                    const auto diagnostics =
                        save_preset_file(target, preset, target == old_path);
                    if (has_errors(diagnostics)) {
                        feedback = tr("无法重命名预设：") + diagnostic_text(diagnostics);
                    } else {
                        bool removed_old = true;
                        if (target != old_path)
                            removed_old = remove_preset_file(old_path);
                        feedback = removed_old
                                       ? std::string{tr("已重命名预设为“")} + trimmed + tr("”")
                                       : std::string{tr("已保存新名称，但无法删除旧预设文件。")};
                        reload(target);
                    }
                }
            }
        }
    }
    ImGui::EndDisabled();
    tooltip_if_hovered(tr("仅重命名新 GUI 预设目录中的预设；若目标名称已存在不会覆盖。"));

    ImGui::SeparatorText(tr("导入 / 导出 / 删除"));
    if (ImGui::Button(tr("导入 JSON…"))) {
        const std::string start = app.settings.remember_directories ? app.settings.last_input_dir : std::string{};
        const auto picked = open_json_dialog(start, tr("导入转换预设"));
        if (!picked.error.empty()) {
            feedback = tr("选择导入文件失败：") + picked.error;
        } else if (picked.path) {
            const auto loaded = load_preset(*picked.path);
            if (has_errors(loaded.diagnostics)) {
                feedback = tr("预设无法加载：") + diagnostic_text(loaded.diagnostics);
            } else {
                auto preset = loaded.preset;
                auto name = trim(preset.name);
                if (name.empty())
                    name = path_to_utf8(picked.path->stem());
                preset.name = name;
                std::string error;
                if (!validate_preset_payload(preset, error)) {
                    feedback = tr("预设无效：") + error;
                } else {
                    const auto target = suggested_preset_path(name);
                    if (std::filesystem::exists(target)) {
                        pending = Pending::OverwriteImport;
                        pending_preset = preset;
                        pending_path = target;
                        pending_label = name;
                    } else {
                        const auto diagnostics = save_preset_file(target, preset, false);
                        if (has_errors(diagnostics)) {
                            feedback = tr("无法导入预设：") + diagnostic_text(diagnostics);
                        } else {
                            feedback = std::string{tr("已导入预设：“")} + name + tr("”");
                            reload(target);
                        }
                    }
                }
            }
        }
    }
    tooltip_if_hovered(tr("从任意 JSON 文件导入转换预设到新 GUI 预设目录；不会修改原文件。"));
    ImGui::SameLine();
    const auto* export_entry = selected_entry(*this);
    ImGui::BeginDisabled(!export_entry || !export_entry->valid);
    if (ImGui::Button(tr("导出所选为 JSON…"))) {
        const auto current = selected_entry(*this);
        if (current && current->valid) {
            const std::string start = app.settings.remember_directories ? app.settings.last_input_dir : std::string{};
            const auto picked =
                save_json_dialog(start, current->name + ".json", tr("转换预设 JSON"));
            if (!picked.error.empty()) {
                feedback = tr("选择导出文件失败：") + picked.error;
            } else if (picked.path) {
                if (std::filesystem::exists(*picked.path)) {
                    pending = Pending::OverwriteExport;
                    pending_preset = current->preset;
                    pending_path = *picked.path;
                    pending_label = path_to_utf8(*picked.path);
                } else {
                    const auto diagnostics = save_preset_file(*picked.path, current->preset, false);
                    if (has_errors(diagnostics))
                        feedback = tr("无法导出预设：") + diagnostic_text(diagnostics);
                    else
                        feedback = tr("已导出预设：") + path_to_utf8(*picked.path);
                }
            }
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const auto* delete_entry = selected_entry(*this);
    ImGui::BeginDisabled(!delete_entry);
    if (ImGui::Button(tr("删除所选…"))) {
        const auto current = selected_entry(*this);
        if (current) {
            pending = Pending::Delete;
            pending_path = current->path;
            pending_label = current->name;
        }
    }
    ImGui::EndDisabled();
    tooltip_if_hovered(tr("删除前需要明确确认；只允许删除新 GUI 预设目录中的 JSON 文件。"));

    ImGui::Spacing();
    text_panel("##preset_feedback", feedback, ImVec2(0.0f, 64.0f), true, tr("（无提示）"));
    ImGui::EndChild();

    ImGui::Separator();
    ImGui::BeginDisabled(app.busy() && mode == PresetDialogMode::MainRecord);
    if (ImGui::Button(tr("关闭"), ImVec2(110.0f, 0.0f)))
        close_requested = true;
    ImGui::EndDisabled();

    if (close_requested) {
        open = false;
        pending = Pending::None;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    ImGui::EndPopup();
}

} // namespace gmtools::imgui
