#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace gmtools::imgui {

struct FileDialogResult {
    std::optional<std::filesystem::path> path;
    std::string error;
};

void set_file_dialog_available(bool available);

FileDialogResult open_file_dialog(const std::string& default_dir);
FileDialogResult open_files_dialog(const std::string& default_dir);
FileDialogResult open_json_dialog(const std::string& default_dir,
                                  const std::string& filter_label = "Profile 文件");
FileDialogResult save_json_dialog(const std::string& default_dir, const std::string& default_name,
                                  const std::string& filter_label = "Profile 文件");
FileDialogResult save_file_dialog(const std::string& default_dir, const std::string& default_name,
                                  const std::string& extension, const std::string& filter_label);
FileDialogResult pick_folder_dialog(const std::string& default_dir);

// Multi-file selection; returns paths in the native picker's order.
struct MultiFileDialogResult {
    std::vector<std::filesystem::path> paths;
    std::string error;
};
MultiFileDialogResult open_files_multi_dialog(const std::string& default_dir);

} // namespace gmtools::imgui
