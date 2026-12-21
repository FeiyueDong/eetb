#include "dialogs/batch_dialog.hpp"

#include "app.hpp"
#include "common/file_dialog.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <set>

namespace gmtools::imgui {
namespace {

constexpr float kConfigLabelWidth = 148.0f;
constexpr float kDetailsHeight = 116.0f;

std::string state_label(BatchFileState state) {
    switch (state) {
    case BatchFileState::Pending: return tr("待处理");
    case BatchFileState::Running: return tr("转换中");
    case BatchFileState::Succeeded: return tr("成功");
    case BatchFileState::Failed: return tr("失败");
    case BatchFileState::Partial: return tr("部分写出");
    case BatchFileState::Cancelled: return tr("已取消");
    }
    return tr("待处理");
}

ImVec4 state_color(BatchFileState state) {
    switch (state) {
    case BatchFileState::Running: return accent_color();
    case BatchFileState::Succeeded: return success_color();
    case BatchFileState::Failed: return error_color();
    case BatchFileState::Partial: return warning_color();
    case BatchFileState::Cancelled:
    case BatchFileState::Pending: return muted_color();
    }
    return muted_color();
}

std::string stage_label(const std::string& stage) {
    if (stage == "read") return tr("读取输入");
    if (stage == "parse") return tr("解析读取");
    if (stage == "select") return tr("通道筛选");
    if (stage == "plan") return tr("规划输出");
    if (stage == "check") return tr("检查目标冲突");
    if (stage == "encode") return tr("编码待写出");
    if (stage == "publish") return tr("写出目标文件");
    return stage;
}

std::string normalized_key(const std::filesystem::path& path) {
    std::error_code ec;
    auto absolute = std::filesystem::weakly_canonical(path, ec);
    if (ec) {
        ec.clear();
        absolute = std::filesystem::absolute(path, ec);
    }
    if (ec)
        absolute = path;
    auto text = path_to_utf8(absolute.lexically_normal());
#ifdef _WIN32
    for (auto& c : text)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
#endif
    return text;
}

bool wildcard_match(std::string_view pattern, std::string_view name) {
    std::size_t p = 0;
    std::size_t n = 0;
    std::size_t star = std::string_view::npos;
    std::size_t resume = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) {
            ++p;
            ++n;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            resume = n;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            n = ++resume;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*')
        ++p;
    return p == pattern.size();
}

std::vector<std::filesystem::path> list_directory_files(const std::filesystem::path& directory,
                                                         const std::string& pattern,
                                                         std::string* error) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    std::filesystem::directory_iterator it(directory, ec);
    if (ec) {
        if (error)
            *error = path_to_utf8(directory) + tr("：") + ec.message();
        return files;
    }
    const std::filesystem::directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec)
            break;
        std::error_code type_ec;
        if (!it->is_regular_file(type_ec) || type_ec)
            continue;
        const auto name = path_to_utf8(it->path().filename());
        if (name.empty() || name.front() == '.')
            continue;
        if (!pattern.empty() && !wildcard_match(pattern, name))
            continue;
        files.push_back(it->path());
    }
    std::ranges::sort(files, [](const auto& left, const auto& right) {
        return path_to_utf8(left.filename()) < path_to_utf8(right.filename());
    });
    return files;
}

std::string summary_text(const BatchResult& result) {
    const auto& summary = result.summary;
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer),
                  tr("共 %zu 个文件 · 成功 %zu · 部分 %zu · 失败 %zu · 取消 %zu · 写出 %zu 个文件"),
                  summary.total, summary.succeeded, summary.partial, summary.failed,
                  summary.cancelled, summary.files_written);
    return buffer;
}

std::string first_error_message(const Diagnostics& diagnostics) {
    for (const auto& diagnostic : diagnostics) {
        if (diagnostic.severity == Severity::Error)
            return describe(diagnostic);
    }
    return {};
}

} // namespace

BatchDialogState::BatchDialogState() {
    // Align the initial conversion target with the historical Qt batch default.
    draft.preset.write.format = FormatId::Csv;
}

void BatchDialogState::open_window() {
    open = true;
    focus_requested = true;
}

void BatchDialogState::refresh_presets() {
    presets = load_preset_entries();
    if (!loaded_preset_path.empty()) {
        const bool found = std::ranges::any_of(presets, [&](const auto& entry) {
            return entry.path == loaded_preset_path;
        });
        if (!found)
            loaded_preset_path.clear();
    }
    presets_dirty = false;
}

bool BatchDialogState::add_paths(const std::vector<std::filesystem::path>& paths, std::string& message) {
    if (busy) {
        message = tr("批量任务正在执行，不能修改文件列表。");
        return false;
    }
    std::set<std::string> known;
    for (const auto& input : inputs)
        known.insert(normalized_key(input));
    const auto previous_focus = focus_row;
    std::size_t added = 0;
    std::size_t skipped = 0;
    for (const auto& path : paths) {
        if (path.empty())
            continue;
        if (!known.insert(normalized_key(path)).second) {
            ++skipped;
            continue;
        }
        inputs.push_back(path);
        selected.push_back(false);
        ++added;
    }
    if (added > 0) {
        has_result = false;
        result = BatchResult{};
        last_message.clear();
        if (previous_focus >= 0 && previous_focus < static_cast<int>(inputs.size()))
            focus_row = previous_focus;
        else
            focus_row = 0;
        message = std::string{tr("已添加 ")} + std::to_string(added) + tr(" 个文件");
        if (skipped > 0)
            message += std::string{tr("，跳过 ")} + std::to_string(skipped) + tr(" 个重复输入");
        message += tr("。");
    } else if (skipped > 0) {
        message = std::string{tr("未添加文件：跳过 ")} + std::to_string(skipped) +
                  tr(" 个重复输入。");
    } else {
        message = tr("未添加文件。");
    }
    feedback = message;
    return added > 0;
}

bool BatchDialogState::add_directory(const std::filesystem::path& directory, const std::string& pattern,
                                     std::string& message) {
    if (busy) {
        message = tr("批量任务正在执行，不能修改文件列表。");
        return false;
    }
    const auto effective_pattern = trim(pattern).empty() ? std::string{"*"} : trim(pattern);
    std::string error;
    const auto files = list_directory_files(directory, effective_pattern, &error);
    if (!error.empty()) {
        message = tr("无法读取目录：") + error;
        feedback = message;
        return false;
    }
    if (files.empty()) {
        message = tr("目录中没有匹配该通配符的文件（不递归子目录）。");
        feedback = message;
        return false;
    }
    std::string added_message;
    const bool added = add_paths(files, added_message);
    message = tr("目录：") + added_message;
    feedback = message;
    return added;
}

std::string BatchDialogState::add_dropped_paths(const std::vector<std::string>& utf8_paths) {
    if (busy)
        return tr("批量转换正在执行，忽略拖入的文件。");
    std::vector<std::filesystem::path> paths;
    for (const auto& text : utf8_paths) {
        const auto path = path_from_utf8(text);
        std::error_code ec;
        if (std::filesystem::is_directory(path, ec) && !ec) {
            const auto files = list_directory_files(path, "*", nullptr);
            paths.insert(paths.end(), files.begin(), files.end());
        } else if (std::filesystem::is_regular_file(path, ec) && !ec) {
            paths.push_back(path);
        }
    }
    if (paths.empty()) {
        feedback = tr("拖入的路径中没有可添加的文件。");
        return feedback;
    }
    std::string message;
    add_paths(paths, message);
    return message;
}

void BatchDialogState::remove_selected() {
    if (busy)
        return;
    std::vector<std::filesystem::path> kept_inputs;
    std::vector<bool> kept_selected;
    std::size_t removed = 0;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        if (i < selected.size() && selected[i]) {
            ++removed;
            continue;
        }
        kept_inputs.push_back(inputs[i]);
        kept_selected.push_back(i < selected.size() && selected[i]);
    }
    if (removed == 0) {
        feedback = tr("请先在文件列表中勾选要移除的文件。");
        return;
    }
    inputs = std::move(kept_inputs);
    selected = std::move(kept_selected);
    focus_row = -1;
    has_result = false;
    result = BatchResult{};
    last_message.clear();
    feedback = std::string{tr("已移除 ")} + std::to_string(removed) + tr(" 个文件。");
}

void BatchDialogState::clear_inputs() {
    if (busy)
        return;
    inputs.clear();
    selected.clear();
    focus_row = -1;
    has_result = false;
    result = BatchResult{};
    last_message.clear();
    feedback = tr("已清空文件列表。");
}

void BatchDialogState::load_preset(const ConversionPreset& preset, const std::filesystem::path& source) {
    if (busy)
        return;
    draft.load(preset);
    loaded_preset_path = source;
    feedback = preset.name.empty()
                   ? std::string{tr("已加载预设到批量草稿（未写回预设文件）。")}
                   : std::string{tr("已加载预设“")} + preset.name +
                         tr("”到批量草稿（未写回预设文件）。");
}

void BatchDialogState::sync_progress() {
    if (!busy || !shared_progress)
        return;
    BatchResult snapshot;
    {
        std::lock_guard lock(shared_progress->mutex);
        snapshot = shared_progress->result;
    }
    result = std::move(snapshot);
    has_result = true;
}

void BatchDialogState::request_stop(App& app) {
    if (!busy || stop_requested || !stop_flag)
        return;
    stop_requested = true;
    stop_flag->store(true, std::memory_order_release);
    last_message = tr("正在停止：当前文件完成后停止，未执行的文件将标记为已取消。");
    app.set_status(last_message);
}

bool BatchDialogState::can_start(App& app, std::string& reason, ConversionPreset* built) const {
    reason.clear();
    if (busy) {
        reason = tr("批量任务正在执行。");
        return false;
    }
    if (app.busy()) {
        reason = tr("当前有其他后台任务正在执行，请等待完成后再开始批量转换（批量任务不会抢占其他任务）。");
        return false;
    }
    if (inputs.empty()) {
        reason = tr("请添加至少一个输入文件。");
        return false;
    }
    if (trim(output_directory).empty()) {
        reason = tr("请选择输出目录。");
        return false;
    }
    ConversionPreset preset;
    std::string error;
    if (!draft.build(preset, error)) {
        reason = tr("配置无效：") + error;
        return false;
    }
    if (!validate_write_semantics(preset.write, error)) {
        reason = tr("Writer 配置无效：") + error;
        return false;
    }
    if (built)
        *built = std::move(preset);
    return true;
}

bool BatchDialogState::start(App& app) {
    if (busy)
        return false;
    ConversionPreset built;
    std::string reason;
    if (!can_start(app, reason, &built)) {
        feedback = reason;
        return false;
    }
    BatchOptions options;
    options.inputs = inputs;
    options.preset = std::move(built);
    options.output_directory = path_from_utf8(trim(output_directory));
    const bool authorized_overwrite = overwrite;
    options.overwrite = authorized_overwrite;
    // Overwrite authorization belongs to this single task only. The next run
    // starts with a fresh unchecked authorization and preset files never carry it.
    overwrite = false;

    auto shared = std::make_shared<BatchProgressState>();
    shared->result.files.resize(options.inputs.size());
    for (std::size_t i = 0; i < options.inputs.size(); ++i)
        shared->result.files[i].input = options.inputs[i];
    shared->result.summary.total = options.inputs.size();
    result = shared->result;
    has_result = true;
    last_message.clear();
    feedback.clear();
    stop_requested = false;
    stop_flag = std::make_shared<std::atomic<bool>>(false);
    shared_progress = shared;
    busy = true;

    const auto directory_text = path_to_utf8(options.output_directory);
    const auto generation = app.task_generation + 1;
    const std::string label = std::string{tr("正在批量转换 ")} +
                              std::to_string(options.inputs.size()) + tr(" 个文件…");

    auto work = [options = std::move(options), shared, stop_flag = stop_flag](std::stop_token token) {
        const auto notify = [shared](const BatchResult& snapshot) {
            std::lock_guard lock(shared->mutex);
            shared->result = snapshot;
        };
        auto final_result = convert_batch(
            options, notify, [stop_flag, token] {
                return stop_flag->load(std::memory_order_acquire) || token.stop_requested();
            });
        std::lock_guard lock(shared->mutex);
        shared->result = std::move(final_result);
    };

    App* app_ptr = &app;
    auto complete = [this, app_ptr, shared, generation, directory_text, stop_flag = stop_flag] {
        if (app_ptr->task_generation != generation || !busy)
            return;
        BatchResult final_result;
        {
            std::lock_guard lock(shared->mutex);
            final_result = shared->result;
        }
        result = std::move(final_result);
        has_result = true;
        busy = false;
        stop_requested = false;
        const bool stop_was_requested = stop_flag && stop_flag->load(std::memory_order_acquire);
        this->stop_flag.reset();
        this->shared_progress.reset();
        if (!app_ptr->task_error.empty()) {
            last_message = tr("批量转换失败：") + app_ptr->task_error;
            feedback = last_message;
            app_ptr->set_status(last_message);
            return;
        }
        if (has_errors(result.diagnostics)) {
            const auto first = first_error_message(result.diagnostics);
            last_message = tr("批量转换未开始：") +
                           (first.empty() ? std::string{tr("配置或输出目录无效")} : first);
            feedback = last_message;
            app_ptr->set_status(last_message);
            return;
        }
        const auto& summary = result.summary;
        if (summary.stopped || summary.cancelled > 0) {
            last_message = tr("批量转换已停止：") + summary_text(result);
            app_ptr->set_status(last_message);
        } else if (stop_was_requested) {
            last_message = tr("批量转换完成（停止请求时已无剩余文件）：") + summary_text(result);
            app_ptr->set_status(last_message);
        } else {
            last_message = tr("批量转换完成：") + summary_text(result);
            app_ptr->set_status(last_message);
        }
        if (app_ptr->settings.remember_directories && summary.files_written > 0)
            app_ptr->settings.last_output_dir = directory_text;
    };

    const bool started = app.start_task(TaskKind::Batch, label, std::move(work), std::move(complete));
    if (!started) {
        busy = false;
        stop_flag.reset();
        shared_progress.reset();
        overwrite = authorized_overwrite;
        feedback = tr("无法启动批量任务：当前有后台任务正在执行。");
        return false;
    }
    return true;
}

void BatchDialogState::draw(App& app) {
    if (!open)
        return;
    if (busy)
        sync_progress();
    if (presets_dirty)
        refresh_presets();

    const bool was_open = open;
    const auto report_hidden = [&] {
        if (was_open && !open && busy)
            app.set_status(tr("批量转换窗口已隐藏，任务继续执行；可从工具栏“批量转换”重新打开。"));
    };

    const ImVec2 work = ImGui::GetMainViewport()->WorkSize;
    const ImVec2 initial_size(std::clamp(work.x * 0.92f, 720.0f, 1120.0f),
                              std::clamp(work.y * 0.90f, 480.0f, 760.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(720.0f, 480.0f), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::SetNextWindowSize(initial_size, ImGuiCond_FirstUseEver);
    if (focus_requested) {
        ImGui::SetNextWindowFocus();
        focus_requested = false;
    }
    const std::string window_title = std::string{tr("批量转换")} + "###gmtools_batch_window";
    const bool visible = ImGui::Begin(window_title.c_str(), &open,
                                      ImGuiWindowFlags_NoCollapse);
    if (!visible) {
        ImGui::End();
        report_hidden();
        return;
    }

    const auto current_entry = [&]() -> const PresetListEntry* {
        if (loaded_preset_path.empty())
            return nullptr;
        const auto found = std::ranges::find_if(presets, [&](const auto& entry) {
            return entry.path == loaded_preset_path;
        });
        return found == presets.end() ? nullptr : &*found;
    }();

    ImGui::BeginDisabled(busy);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("转换预设"));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(300.0f);
    const std::string preset_preview = current_entry
                                           ? current_entry->name +
                                                 (current_entry->valid ? "" : tr("（无法加载）"))
                                           : std::string{tr("自定义配置")};
    if (ImGui::BeginCombo("##batch_preset_combo", preset_preview.c_str())) {
        if (ImGui::Selectable(tr("自定义配置"), loaded_preset_path.empty())) {
            loaded_preset_path.clear();
        }
        for (std::size_t i = 0; i < presets.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            const auto& entry = presets[i];
            const std::string label = entry.name + (entry.valid ? "" : tr("（无法加载）"));
            const bool is_selected = !loaded_preset_path.empty() && entry.path == loaded_preset_path;
            if (ImGui::Selectable(label.c_str(), is_selected)) {
                if (!entry.valid) {
                    feedback = tr("无法加载预设：") + entry.error;
                    loaded_preset_path.clear();
                } else {
                    load_preset(entry.preset, entry.path);
                }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s\n%s", entry.summary.c_str(), path_to_utf8(entry.path).c_str());
            if (is_selected)
                ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("管理预设…")))
        app.open_preset_dialog(PresetDialogMode::Batch);
    tooltip_if_hovered(tr("选择预设会完整应用到当前批量草稿；修改草稿不会自动写回预设文件。"));
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::PushTextWrapPos(0.0f);
    muted_text(tr("选择预设完整应用到草稿；修改草稿不自动写回文件。"));
    ImGui::PopTextWrapPos();

    ImGui::Separator();
    const float footer_height = ImGui::GetFrameHeightWithSpacing() * 2.5f + 66.0f;
    ImGui::BeginChild("##batch_body", ImVec2(0.0f, -footer_height), false);
    const float body_height = std::max(140.0f, ImGui::GetContentRegionAvail().y);
    const float left_width =
        std::clamp(ImGui::GetContentRegionAvail().x * 0.44f, 320.0f, 540.0f);

    ImGui::BeginChild("##batch_files_pane", ImVec2(left_width, body_height), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::BeginDisabled(busy);
    if (ImGui::Button(tr("添加文件…"))) {
        const std::string start = app.settings.remember_directories ? app.settings.last_input_dir : std::string{};
        const auto picked = open_files_multi_dialog(start);
        if (!picked.error.empty()) {
            feedback = tr("选择文件失败：") + picked.error;
        } else if (!picked.paths.empty()) {
            std::string message;
            add_paths(picked.paths, message);
            app.set_status(message);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("添加目录…"))) {
        std::string start = app.settings.remember_directories ? app.settings.last_input_dir : std::string{};
        const auto picked = pick_folder_dialog(start);
        if (!picked.error.empty()) {
            feedback = tr("选择目录失败：") + picked.error;
        } else if (picked.path) {
            std::string message;
            add_directory(*picked.path, directory_filter, message);
            app.set_status(message);
        }
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110.0f);
    ImGui::InputTextWithHint("##batch_directory_filter", tr("通配符 *"), &directory_filter);
    tooltip_if_hovered(tr("“添加目录”和拖入目录时的文件名通配符（*、?），不递归子目录。"));
    ImGui::EndDisabled();

    const std::size_t selected_count =
        static_cast<std::size_t>(std::ranges::count(selected, true));
    ImGui::BeginDisabled(busy || selected_count == 0);
    if (ImGui::Button(tr("移除选中")))
        remove_selected();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(busy || inputs.empty());
    if (ImGui::Button(tr("清空")))
        clear_inputs();
    ImGui::EndDisabled();
    ImGui::SameLine();
    muted_text(std::string{tr("文件 ")} + std::to_string(inputs.size()) + tr(" · 已选 ") +
               std::to_string(selected_count));
    if (selected.size() != inputs.size())
        selected.resize(inputs.size(), false);

    const float table_height =
        std::max(120.0f, ImGui::GetContentRegionAvail().y - kDetailsHeight - ImGui::GetStyle().ItemSpacing.y);
    constexpr ImGuiTableFlags table_flags =
        ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
        ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp |
        ImGuiTableFlags_NoSavedSettings;
    if (ImGui::BeginTable("##batch_files_table", 4, table_flags, ImVec2(0.0f, table_height))) {
        ImGui::TableSetupColumn(tr("选"),
                                ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize,
                                28.0f);
        ImGui::TableSetupColumn(tr("输入文件"), ImGuiTableColumnFlags_WidthStretch, 0.42f);
        ImGui::TableSetupColumn(tr("状态"), ImGuiTableColumnFlags_WidthFixed, 86.0f);
        ImGui::TableSetupColumn(tr("输出 / 阶段 / 诊断"), ImGuiTableColumnFlags_WidthStretch,
                                0.58f);
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();
        if (inputs.empty()) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", tr("尚未添加文件。"));
        }
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            bool checked = i < selected.size() && selected[i];
            if (ImGui::Checkbox("##batch_select_row", &checked)) {
                if (i < selected.size())
                    selected[i] = checked;
            }
            ImGui::TableNextColumn();
            const std::string full = path_to_utf8(inputs[i]);
            const std::string filename = path_to_utf8(inputs[i].filename());
            if (ImGui::Selectable(filename.empty() ? full.c_str() : filename.c_str(),
                                  focus_row == static_cast<int>(i),
                                  ImGuiSelectableFlags_AllowDoubleClick)) {
                focus_row = static_cast<int>(i);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", full.c_str());

            const BatchFileResult* file_result =
                has_result && i < result.files.size() ? &result.files[i] : nullptr;
            const auto state = file_result ? file_result->state : BatchFileState::Pending;
            ImGui::TableNextColumn();
            ImGui::TextColored(state_color(state), "%s", state_label(state).c_str());

            ImGui::TableNextColumn();
            std::string detail;
            std::string tooltip;
            if (file_result) {
                if (state == BatchFileState::Running && !file_result->stage.empty())
                    detail = tr("阶段：") + stage_label(file_result->stage);
                else if (state == BatchFileState::Pending)
                    detail = tr("等待开始");
                else if (state == BatchFileState::Cancelled)
                    detail = tr("未执行");
                if (!file_result->written.empty()) {
                    if (!detail.empty())
                        detail += " · ";
                    detail += std::string{tr("写出 ")} +
                              std::to_string(file_result->written.size()) + tr(" 个");
                }
                if (file_result->channels_read > 0) {
                    if (!detail.empty())
                        detail += " · ";
                    detail += std::string{tr("通道 ")} +
                              std::to_string(file_result->channels_selected) + "/" +
                              std::to_string(file_result->channels_read);
                }
                const auto failure = first_error_message(file_result->diagnostics);
                if (!failure.empty()) {
                    if (!detail.empty())
                        detail += " · ";
                    detail += failure;
                }
                tooltip = full;
                if (!file_result->stage.empty())
                    tooltip += std::string{"\n"} + tr("阶段：") + stage_label(file_result->stage);
                if (!file_result->written.empty()) {
                    tooltip += std::string{"\n"} + tr("写出文件：");
                    for (const auto& written : file_result->written)
                        tooltip += "\n" + path_to_utf8(written);
                }
                if (!file_result->diagnostics.empty())
                    tooltip += "\n" + diagnostic_text(file_result->diagnostics);
            }
            if (!detail.empty())
                truncated_text("##batch_row_detail", detail,
                               tooltip.empty() ? detail : tooltip,
                               std::max(60.0f, ImGui::GetContentRegionAvail().x));
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    std::string details;
    if (focus_row >= 0 && focus_row < static_cast<int>(inputs.size())) {
        details = path_to_utf8(inputs[focus_row]);
        if (has_result && focus_row < static_cast<int>(result.files.size())) {
            const auto& file_result = result.files[focus_row];
            details += std::string{"\n"} + tr("状态：") + state_label(file_result.state);
            if (!file_result.stage.empty())
                details += std::string{" · "} + tr("阶段：") + stage_label(file_result.stage);
            if (file_result.channels_read > 0)
                details += std::string{"\n"} + tr("通道：读取 ") +
                           std::to_string(file_result.channels_read) + tr("，选择 ") +
                           std::to_string(file_result.channels_selected);
            if (!file_result.written.empty()) {
                details += std::string{"\n"} + tr("写出文件：");
                for (const auto& written : file_result.written)
                    details += "\n" + path_to_utf8(written);
            }
            if (!file_result.diagnostics.empty())
                details += "\n" + diagnostic_text(file_result.diagnostics);
        } else {
            details += std::string{"\n"} + tr("尚未执行。");
        }
        if (has_result && !result.diagnostics.empty())
            details += std::string{"\n"} + tr("批次诊断：") + "\n" +
                       diagnostic_text(result.diagnostics);
    } else if (has_result && !result.diagnostics.empty()) {
        details = std::string{tr("批次诊断：")} + "\n" + diagnostic_text(result.diagnostics);
    } else if (!feedback.empty()) {
        details = feedback;
    } else if (!last_message.empty()) {
        details = last_message;
    }
    text_panel("##batch_file_details", details, ImVec2(0.0f, kDetailsHeight), true,
               tr("点击文件名查看该文件的阶段、输出与诊断。"));
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##batch_config_pane", ImVec2(0.0f, body_height), ImGuiChildFlags_Borders);
    ImGui::BeginDisabled(busy);
    draw_conversion_editor(draft);

    ImGui::SeparatorText(tr("输出目录与覆盖"));
    ImGui::TextUnformatted(tr("输出目录"));
    ImGui::SameLine(kConfigLabelWidth);
    ImGui::SetNextItemWidth(-108.0f);
    ImGui::InputTextWithHint("##batch_output_directory", tr("选择或输入输出目录"),
                             &output_directory);
    ImGui::SameLine();
    if (ImGui::Button(tr("选择目录…"))) {
        std::string start = trim(output_directory);
        if (start.empty() && app.settings.remember_directories)
            start = app.settings.last_output_dir;
        const auto picked = pick_folder_dialog(start);
        if (!picked.error.empty()) {
            feedback = tr("选择目录失败：") + picked.error;
        } else if (picked.path) {
            output_directory = path_to_utf8(*picked.path);
        }
    }
    ImGui::Checkbox((std::string{tr("允许覆盖本次任务已存在的目标文件")} + "##batch_overwrite").c_str(),
                    &overwrite);
    tooltip_if_hovered(tr("默认不覆盖；覆盖授权只属于本次批量任务，任务开始后自动取消勾选；源文件始终不会被覆盖。"));
    if (overwrite)
        ImGui::TextColored(warning_color(), "%s",
                           tr("本次任务将允许替换已存在的目标文件；源文件仍受核心保护。"));
    else
        muted_text(tr("默认不覆盖已存在目标文件；冲突时该文件将失败并给出诊断。"));
    ImGui::EndDisabled();
    ImGui::EndChild();
    ImGui::EndChild();

    ConversionPreset built;
    std::string reason;
    const bool ready = can_start(app, reason, &built);
    const bool other_busy = app.busy() && !(app.task_kind == TaskKind::Batch && busy);

    const auto total = has_result && result.summary.total > 0
                           ? result.summary.total
                           : inputs.size();
    std::size_t done = 0;
    if (has_result) {
        const auto& summary = result.summary;
        done = summary.succeeded + summary.partial + summary.failed + summary.cancelled;
    }
    const float fraction = total > 0 ? static_cast<float>(done) / static_cast<float>(total) : 0.0f;
    const std::string overlay = std::to_string(done) + "/" + std::to_string(total);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                          busy ? accent_color() : (has_result && result.summary.failed > 0 ? warning_color()
                                                                                            : success_color()));
    ImGui::ProgressBar(fraction, ImVec2(-1.0f, 0.0f), overlay.c_str());
    ImGui::PopStyleColor();

    if (!busy && !reason.empty()) {
        ImGui::TextColored(warning_color(), "%s", reason.c_str());
    } else if (!last_message.empty()) {
        truncated_text("##batch_last_message", last_message, last_message);
    } else if (!feedback.empty()) {
        truncated_text("##batch_feedback", feedback, feedback);
    } else if (has_result) {
        const auto summary = summary_text(result);
        truncated_text("##batch_summary", summary, summary);
    } else {
        muted_text(tr("添加输入文件并配置转换参数后开始批量转换。"));
    }

    const float button_width = 124.0f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float right_width = button_width * 3.0f + spacing * 2.0f;
    const float right_start = ImGui::GetWindowContentRegionMax().x - right_width;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right_start));
    const bool can_start_now = ready && !busy && !other_busy;
    ImGui::BeginDisabled(!can_start_now);
    if (primary_button(tr("开始转换"), ImVec2(button_width, 0.0f)))
        start(app);
    ImGui::EndDisabled();
    tooltip_if_hovered(!reason.empty() ? reason
                                       : (other_busy ? std::string{tr("当前有其他后台任务正在执行。")}
                                                     : std::string{tr("启动批量转换；输入列表与配置将在启动时冻结。")}));
    ImGui::SameLine();
    ImGui::BeginDisabled(!busy || stop_requested);
    if (ImGui::Button(stop_requested ? tr("正在停止…") : tr("停止转换"),
                      ImVec2(button_width, 0.0f)))
        request_stop(app);
    ImGui::EndDisabled();
    tooltip_if_hovered(tr("协作停止：当前文件完成后停止，已成功写出的文件保留，未执行项标记为已取消。"));
    ImGui::SameLine();
    if (ImGui::Button(tr("关闭"), ImVec2(button_width, 0.0f))) {
        open = false;
        if (busy)
            app.set_status(tr("批量转换窗口已隐藏，任务继续执行；可从工具栏“批量转换”重新打开。"));
    }
    tooltip_if_hovered(busy ? tr("任务运行中关闭仅隐藏本窗口，不会释放或取消后台任务；可从工具栏重新打开。")
                            : tr("关闭批量转换窗口；下次打开仍保留文件列表、配置与最近结果。"));

    ImGui::End();
    report_hidden();
}

} // namespace gmtools::imgui
