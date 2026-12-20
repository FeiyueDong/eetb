#include "batch.hpp"

#include "data.hpp"
#include "../writers/text.hpp"

#include <algorithm>
#include <map>
#include <system_error>

namespace mdc {
namespace {
std::string join_errors(const std::vector<std::string> &errors) {
    std::string text;
    for (std::size_t i = 0; i < errors.size(); ++i) {
        if (i) text += "；";
        text += errors[i];
    }
    return text;
}

void notify(const std::function<void(std::size_t, const BatchItem &)> &on_update,
            std::size_t index, const BatchItem &item) {
    if (on_update) on_update(index, item);
}
} // namespace

std::vector<BatchItem> plan_batch_items(const BatchJobOptions &options) {
    std::vector<BatchItem> items;
    items.reserve(options.inputs.size());
    std::map<std::string, std::size_t> occupied;
    for (std::size_t i = 0; i < options.inputs.size(); ++i) {
        BatchItem item;
        item.input = options.inputs[i];
        item.output = make_batch_output_path(item.input, i + 1, options.output_directory,
                                             options.export_settings.format, options.naming);
        item.status = BatchStatus::Pending;
        const auto key = path_to_utf8(normalized_path(item.output));
        if (occupied.contains(key)) {
            item.status = BatchStatus::Skipped;
            item.message = "输出路径与任务内第 " + std::to_string(occupied[key] + 1) +
                           " 个文件的输出冲突，已跳过";
        } else {
            occupied.emplace(key, i);
        }
        items.push_back(std::move(item));
    }
    return items;
}

void run_batch_job(const BatchJobOptions &options, std::vector<BatchItem> &items,
                   std::stop_token stop,
                   const std::function<void(std::size_t, const BatchItem &)> &on_update) {
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (stop.stop_requested()) {
            for (std::size_t j = i; j < items.size(); ++j) {
                if (items[j].status == BatchStatus::Pending ||
                    items[j].status == BatchStatus::Skipped) {
                    items[j].status = BatchStatus::NotRun;
                    items[j].message = "任务已取消，未执行";
                }
                notify(on_update, j, items[j]);
            }
            break;
        }
        auto &item = items[i];
        if (item.status == BatchStatus::Skipped) {
            notify(on_update, i, item);
            continue;
        }
        item.status = BatchStatus::Running;
        item.message = "正在处理";
        notify(on_update, i, item);

        std::error_code exists_ec;
        if (same_file_path(item.input, item.output)) {
            item.status = BatchStatus::Failed;
            item.message = "输出路径与源文件相同";
            notify(on_update, i, item);
            continue;
        }
        if (std::filesystem::exists(item.output, exists_ec) && !options.overwrite) {
            item.status = BatchStatus::Skipped;
            item.message = "目标文件已存在，已跳过";
            notify(on_update, i, item);
            continue;
        }
        try {
            ReadOptions read_options = options.read_options;
            read_options.format = options.input_format;
            auto data = read_monitor_file(item.input, read_options);
            recompute_conversion(data, options.export_settings.unit);
            ExportSettings settings = options.export_settings;
            settings.overwrite = options.overwrite;
            const auto plan = plan_export(data, settings);
            if (!plan.ok) {
                item.status = BatchStatus::Failed;
                item.message = join_errors(plan.errors);
                notify(on_update, i, item);
                continue;
            }
            std::string error;
            std::size_t replaced = 0;
            if (write_text_export(data, settings, item.output, error, &replaced)) {
                item.status = BatchStatus::Succeeded;
                item.invalid_replaced = replaced;
                item.message = replaced > 0
                                   ? "已导出（替换 " + std::to_string(replaced) + " 个异常单元格）"
                                   : "已导出";
            } else {
                item.status = BatchStatus::Failed;
                item.message = error;
                item.invalid_replaced = 0;
            }
        } catch (const std::exception &e) {
            item.status = BatchStatus::Failed;
            item.message = e.what();
            item.invalid_replaced = 0;
        } catch (...) {
            item.status = BatchStatus::Failed;
            item.message = "未知转换错误";
            item.invalid_replaced = 0;
        }
        notify(on_update, i, item);
    }
}

} // namespace mdc
