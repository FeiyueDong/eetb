#pragma once

#include "converter.hpp"
#include "reader.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace mdc {

enum class BatchStatus { Pending, Running, Succeeded, Failed, Skipped, NotRun };

struct BatchItem {
    std::filesystem::path input;
    std::filesystem::path output;
    BatchStatus status{BatchStatus::Pending};
    std::string message;
    std::size_t invalid_replaced{0}; // 成功导出时按异常值策略替换的数值单元格总数
};

struct BatchJobOptions {
    std::vector<std::filesystem::path> inputs;
    std::filesystem::path output_directory;
    FileFormat input_format{FileFormat::Auto};
    ExportSettings export_settings;
    BatchNaming naming;
    bool overwrite{false};
    ReadOptions read_options; // 各格式备用灵敏度；format 由 input_format 决定
};

// 按固定任务列表顺序生成输出路径，并预先标记任务内输出路径冲突。
std::vector<BatchItem> plan_batch_items(const BatchJobOptions &options);

// 顺序处理批量任务。单个文件失败后继续；stop_token 请求停止时，
// 完成当前文件后将其余文件标为 NotRun。on_update 在状态变化时调用。
void run_batch_job(const BatchJobOptions &options, std::vector<BatchItem> &items,
                   std::stop_token stop,
                   const std::function<void(std::size_t, const BatchItem &)> &on_update = {});

} // namespace mdc
