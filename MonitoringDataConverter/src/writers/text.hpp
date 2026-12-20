#pragma once

#include "../core/converter.hpp"

#include <cstddef>
#include <filesystem>
#include <string>

namespace mdc {

// 按 plan_export 校验结果写出 CSV/TXT。先写同目录临时文件，成功后再提交目标；
// 失败时清理临时文件。overwrite=false 时拒绝覆盖已有文件，永不覆盖源文件。
// replaced 可选返回实际写入时按异常值策略替换的数值单元格总数。
bool write_text_export(const MonitorData &data, const ExportSettings &settings,
                       const std::filesystem::path &target, std::string &error,
                       std::size_t *invalid_replaced = nullptr);

} // namespace mdc
