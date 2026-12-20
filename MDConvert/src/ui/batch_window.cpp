#include "ui.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace mdc::ui {
const char *batch_status_name(BatchStatus status) {
    switch (status) {
        case BatchStatus::Pending: return "待处理";
        case BatchStatus::Running: return "处理中";
        case BatchStatus::Succeeded: return "成功";
        case BatchStatus::Failed: return "失败";
        case BatchStatus::Skipped: return "跳过";
        case BatchStatus::NotRun: return "未执行";
    }
    return "待处理";
}

namespace {
std::string lower_ascii(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return text;
}

bool supported_extension(const std::filesystem::path &path) {
    const auto ext = lower_ascii(path_to_utf8(path.extension()));
    return ext == ".dat" || ext == ".tdms" || ext == ".mseed" || ext == ".miniseed";
}

void invalidate_batch_results(App &app) {
    if (!app.batch_running()) app.batch_state.reset();
}

void add_batch_files(App &app, const std::vector<std::filesystem::path> &paths) {
    std::set<std::string> existing;
    for (const auto &file : app.batch_files) existing.insert(path_to_utf8(normalized_path(file)));
    bool changed = false;
    for (const auto &path : paths) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) continue;
        const auto key = path_to_utf8(normalized_path(path));
        if (!existing.insert(key).second) continue;
        app.batch_files.push_back(path);
        app.batch_marked.push_back(false);
        changed = true;
    }
    if (changed && app.batch_marked.size() != app.batch_files.size())
        app.batch_marked.resize(app.batch_files.size(), false);
    if (changed) invalidate_batch_results(app);
}

void remove_marked_files(App &app) {
    if (app.batch_marked.size() != app.batch_files.size())
        app.batch_marked.resize(app.batch_files.size(), false);
    std::vector<std::filesystem::path> files;
    std::vector<bool> marks;
    bool changed = false;
    for (std::size_t i = 0; i < app.batch_files.size(); ++i) {
        if (i < app.batch_marked.size() && app.batch_marked[i]) {
            changed = true;
            continue;
        }
        files.push_back(app.batch_files[i]);
        marks.push_back(false);
    }
    if (changed) {
        app.batch_files = std::move(files);
        app.batch_marked = std::move(marks);
        invalidate_batch_results(app);
    }
}

std::vector<BatchItem> snapshot_items(const App &app) {
    std::vector<BatchItem> items;
    if (app.batch_state) {
        std::lock_guard lock(app.batch_state->mutex);
        items = app.batch_state->items;
    }
    return items;
}

void colored_status(BatchStatus status) {
    ImVec4 color(0.55f, 0.55f, 0.55f, 1.0f);
    switch (status) {
        case BatchStatus::Running: color = ImVec4(0.2f, 0.45f, 0.8f, 1.0f); break;
        case BatchStatus::Succeeded: color = ImVec4(0.2f, 0.55f, 0.3f, 1.0f); break;
        case BatchStatus::Failed: color = ImVec4(0.85f, 0.25f, 0.2f, 1.0f); break;
        case BatchStatus::Skipped: color = ImVec4(0.8f, 0.5f, 0.1f, 1.0f); break;
        case BatchStatus::NotRun: color = ImVec4(0.5f, 0.5f, 0.5f, 1.0f); break;
        case BatchStatus::Pending: color = ImVec4(0.4f, 0.4f, 0.4f, 1.0f); break;
    }
    ImGui::TextColored(color, "%s", batch_status_name(status));
}
} // namespace

void draw_batch_window(App &app) {
    if (!app.batch_dialog_open) return;
    ensure_batch_config(app);
    static const char *kPopup = "批量转换##mdc";
    if (!ImGui::IsPopupOpen(kPopup)) ImGui::OpenPopup(kPopup);
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImVec2 desired(std::min(1060.0f, std::max(760.0f, display.x * 0.9f)),
                         std::min(720.0f, std::max(520.0f, display.y * 0.85f)));
    ImGui::SetNextWindowSize(desired, ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        app.batch_dialog_open = false;
        return;
    }
    const bool running = app.batch_running();
    auto &config = app.batch_config;
    bool config_changed = false;
    if (app.batch_marked.size() != app.batch_files.size())
        app.batch_marked.resize(app.batch_files.size(), false);

    const float bottom_height = 92.0f;
    const float top_height = std::max(200.0f, ImGui::GetContentRegionAvail().y - bottom_height);
    const float total_width = ImGui::GetContentRegionAvail().x;
    const float left_width = std::max(300.0f, total_width * 0.45f);

    ImGui::BeginChild("##batch_left", ImVec2(left_width, top_height), true);
    ImGui::TextUnformatted("文件列表");
    ImGui::SameLine();
    ImGui::TextDisabled("(%zu)", app.batch_files.size());
    ImGui::BeginDisabled(running);
    if (ImGui::Button("添加文件")) {
        add_batch_files(app, dialog_open_files(app));
    }
    ImGui::SameLine();
    if (ImGui::Button("添加目录")) {
        const std::string default_dir = app.settings.last_input_dir;
        if (const auto directory = dialog_pick_folder(app, default_dir)) {
            std::vector<std::filesystem::path> found;
            std::error_code ec;
            for (const auto &entry : std::filesystem::directory_iterator(*directory, ec)) {
                if (ec) break;
                if (entry.is_regular_file(ec) && supported_extension(entry.path()))
                    found.push_back(entry.path());
            }
            std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) {
                return path_to_utf8(a.filename()) < path_to_utf8(b.filename());
            });
            add_batch_files(app, found);
            if (found.empty())
                app.status_message = "目录中未找到受支持的监测文件（不递归子目录）";
            else
                app.status_message = "目录扫描完成，共找到 " + std::to_string(found.size()) + " 个文件";
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("移除选中")) remove_marked_files(app);
    ImGui::SameLine();
    if (ImGui::Button("清空")) {
        app.batch_files.clear();
        app.batch_marked.clear();
        invalidate_batch_results(app);
    }
    ImGui::EndDisabled();

    const auto items = snapshot_items(app);
    const bool has_results = app.batch_state && items.size() == app.batch_files.size();
    const float table_height = std::max(100.0f, ImGui::GetContentRegionAvail().y - 4.0f);
    if (ImGui::BeginTable("##batch_files_table", 3,
                          ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_ScrollY,
                          ImVec2(0.0f, table_height))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("选择", ImGuiTableColumnFlags_WidthFixed, 40.0f);
        ImGui::TableSetupColumn("文件名");
        ImGui::TableSetupColumn("状态", ImGuiTableColumnFlags_WidthFixed, 112.0f);
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < app.batch_files.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            bool marked = i < app.batch_marked.size() && app.batch_marked[i];
            ImGui::BeginDisabled(running);
            if (ImGui::Checkbox("##mark", &marked)) app.batch_marked[i] = marked;
            ImGui::EndDisabled();
            ImGui::TableNextColumn();
            const auto filename = path_to_utf8(app.batch_files[i].filename());
            ImGui::TextUnformatted(filename.c_str());
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", path_to_utf8(app.batch_files[i]).c_str());
            ImGui::TableNextColumn();
            const BatchStatus status = has_results ? items[i].status : BatchStatus::Pending;
            colored_status(status);
            if (has_results && !items[i].message.empty() && ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", items[i].message.c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (app.batch_files.empty()) {
        ImGui::TextDisabled("请添加文件或目录（目录扫描不递归）。");
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("##batch_right", ImVec2(0.0f, top_height), true);
    ImGui::TextUnformatted("转换设置");
    ImGui::BeginDisabled(running);
    if (format_combo("输入格式", config.input_format)) config_changed = true;
    int format_index = config.export_settings.format == ExportFormat::Csv ? 0 : 1;
    if (ImGui::Combo("输出格式", &format_index, "CSV\0TXT\0")) {
        const auto old_ext = export_extension(config.export_settings.format);
        const auto new_format = format_index == 0 ? ExportFormat::Csv : ExportFormat::Txt;
        if (new_format != config.export_settings.format) {
            config.export_settings.format = new_format;
            // 输出目录下的文件名由任务开始时统一生成，此处无需改写列表。
            (void)old_ext;
            config_changed = true;
        }
    }
    if (config.export_settings.format == ExportFormat::Csv) {
        bool fixed_header = true;
        ImGui::BeginDisabled();
        ImGui::Checkbox("表头（CSV 固定一行）", &fixed_header);
        ImGui::EndDisabled();
    } else {
        if (ImGui::Checkbox("TXT 输出表头", &config.export_settings.include_header))
            config_changed = true;
    }
    if (config.export_settings.format == ExportFormat::Txt) {
        int delimiter = config.export_settings.txt_delimiter == ' ' ? 1 : 0;
        if (ImGui::Combo("TXT 分隔符", &delimiter, "制表符 (Tab)\0单空格\0")) {
            config.export_settings.txt_delimiter = delimiter == 1 ? ' ' : '\t';
            config_changed = true;
        }
    } else {
        int fixed_delimiter = 0;
        ImGui::BeginDisabled();
        ImGui::Combo("分隔符", &fixed_delimiter, "英文逗号（固定）\0");
        ImGui::EndDisabled();
    }
    if (ImGui::Checkbox("时间列（相对时间，最后一列）", &config.export_settings.time_column))
        config_changed = true;
    if (unit_combo("加速度单位", config.export_settings.unit)) config_changed = true;
    if (order_combo("通道顺序", config.export_settings.order)) config_changed = true;
    if (ImGui::SliderInt("数值精度（有效数字）", &config.export_settings.precision, 1, 17))
        config_changed = true;
    if (invalid_policy_combo("异常值处理", config.export_settings.invalid_policy))
        config_changed = true;
    ImGui::TextDisabled("作用于本次全部文件；未选 NaN/0 时含异常值的文件将失败并继续后续文件。");

    ImGui::Spacing();
    ImGui::TextUnformatted("输出目录");
    ImGui::SetNextItemWidth(-112.0f);
    if (ImGui::InputText("##batch_outdir", &config.output_directory)) config_changed = true;
    ImGui::SameLine();
    if (ImGui::Button("选择目录...")) {
        const std::string default_dir = config.output_directory.empty()
                                            ? app.settings.last_output_dir
                                            : config.output_directory;
        if (const auto directory = dialog_pick_folder(app, default_dir))
            config.output_directory = path_to_utf8(*directory);
    }

    ImGui::Spacing();
    ImGui::TextUnformatted("文件名规则：前缀 + 原文件名（不改扩展名前的原名） + 后缀");
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::InputTextWithHint("##batch_prefix", "前缀", &config.naming.prefix)) config_changed = true;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::InputTextWithHint("##batch_suffix", "后缀", &config.naming.suffix)) config_changed = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("附加顺序编号（_0001 起）", &config.naming.use_sequence)) config_changed = true;
    if (const auto naming_error = validate_batch_naming(config.naming))
        ImGui::TextColored(ImVec4(0.85f, 0.25f, 0.2f, 1.0f), "%s", naming_error->c_str());
    if (ImGui::Checkbox("覆盖已存在的输出文件（任务内重名始终跳过）", &config.overwrite))
        config_changed = true;
    ImGui::TextDisabled("默认不覆盖磁盘上已有文件；任务内目标路径冲突的文件会标记为跳过。");
    if (ImGui::Button("恢复默认导出设置")) {
        config.export_settings = app.settings.export_defaults;
        config.overwrite = app.settings.batch_overwrite;
        config.naming = BatchNaming{};
        config_changed = true;
    }
    ImGui::EndDisabled();
    if (config_changed && !running) invalidate_batch_results(app);
    ImGui::EndChild();

    ImGui::Separator();
    const auto current_items = snapshot_items(app);
    const bool has_current_results = app.batch_state && current_items.size() == app.batch_files.size();
    std::string current_file;
    if (app.batch_state) {
        std::lock_guard lock(app.batch_state->mutex);
        current_file = app.batch_state->current_file;
    }
    if (has_current_results && app.batch_state) {
        const auto processed = app.batch_state->processed.load();
        const auto total = current_items.size();
        const auto succeeded = app.batch_state->succeeded.load();
        const auto failed = app.batch_state->failed.load();
        const auto skipped = app.batch_state->skipped.load();
        const auto invalid_files = app.batch_state->invalid_files.load();
        const auto invalid_values = app.batch_state->invalid_values.load();
        const auto not_run = total > processed ? total - processed : 0;
        ImGui::Text("进度：%zu / %zu    成功 %zu    失败 %zu    跳过 %zu    未执行 %zu", processed,
                    total, succeeded, failed, skipped, not_run);
        if (invalid_files > 0) {
            ImGui::TextDisabled("含异常值并已转换 %zu 个文件，共替换 %zu 个数值单元格",
                                invalid_files, invalid_values);
        }
        if (running) {
            ImGui::SameLine();
            if (app.batch_state->stop_requested.load())
                ImGui::TextDisabled("正在停止：等待当前文件安全结束...");
            else if (!current_file.empty())
                ImGui::TextDisabled("当前：%s", current_file.c_str());
        }
        ImGui::ProgressBar(total ? static_cast<float>(processed) / static_cast<float>(total) : 0.0f,
                           ImVec2(-1.0f, 6.0f), "");
    } else {
        ImGui::TextDisabled("尚未开始转换。");
        ImGui::ProgressBar(0.0f, ImVec2(-1.0f, 6.0f), "");
    }

    const bool naming_valid = !validate_batch_naming(config.naming).has_value();
    const bool can_start = !running && !app.busy() && !app.batch_files.empty() &&
                           !config.output_directory.empty() && naming_valid;
    ImGui::BeginDisabled(!can_start);
    if (ImGui::Button("开始转换")) {
        app.start_batch();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!running);
    if (ImGui::Button("停止")) app.request_stop();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(running);
    if (ImGui::Button("关闭")) {
        app.batch_dialog_open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("目录扫描不递归；开始后固定文件列表与转换配置。");

    ImGui::EndPopup();
}

} // namespace mdc::ui
