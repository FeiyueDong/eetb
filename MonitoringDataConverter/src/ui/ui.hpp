#pragma once

#include "../app.hpp"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mdc::ui {

void apply_theme(App &app);
void draw_ui(App &app);

// 主界面共享的小部件
bool unit_combo(const char *label, OutputUnit &unit);
bool order_combo(const char *label, std::array<Direction, 3> &order);
bool invalid_policy_combo(const char *label, InvalidSamplePolicy &policy);
bool format_combo(const char *label, FileFormat &format);
const char *batch_status_name(BatchStatus status);
void ensure_batch_config(App &app);
void open_export_dialog(App &app);

// 主界面、弹窗与时程图
void draw_main_window(App &app);
void draw_export_dialog(App &app);
void draw_batch_window(App &app);
void draw_settings_window(App &app);
void draw_file_details_window(App &app);
void draw_current_params_window(App &app);
void open_current_params_dialog(App &app);
void draw_dialogs(App &app);
void draw_waveform_plot(App &app, Direction direction, float section_height, bool is_bottom);

// 原生文件对话框（返回为空表示取消或失败）
std::optional<std::filesystem::path> dialog_open_file(App &app);
std::vector<std::filesystem::path> dialog_open_files(App &app);
std::optional<std::filesystem::path> dialog_save_file(App &app, const std::string &default_dir,
                                                      const std::string &default_name,
                                                      const std::string &extension);
std::optional<std::filesystem::path> dialog_pick_folder(App &app, const std::string &default_dir);

} // namespace mdc::ui
