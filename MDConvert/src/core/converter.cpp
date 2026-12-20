#include "converter.hpp"

#include "reader.hpp"
#include "time_format.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <sstream>

namespace mdc {
namespace {
bool is_continuous_single_segment(const ChannelData &channel) {
    return channel.continuous && channel.segments.size() == 1 && !channel.segments.empty() &&
           channel.segments[0].offset == 0 && channel.segments[0].count == channel.raw_samples.size();
}
} // namespace

std::string_view export_format_name(ExportFormat format) {
    switch (format) {
        case ExportFormat::Csv: return "CSV";
        case ExportFormat::Txt: return "TXT";
    }
    return "CSV";
}

std::string_view invalid_policy_name(InvalidSamplePolicy policy) {
    switch (policy) {
        case InvalidSamplePolicy::Reject: return "拒绝导出";
        case InvalidSamplePolicy::WriteNaN: return "使用 NaN";
        case InvalidSamplePolicy::WriteZero: return "使用 0";
    }
    return "拒绝导出";
}

std::string export_extension(ExportFormat format) {
    return format == ExportFormat::Csv ? ".csv" : ".txt";
}

std::array<Direction, 3> default_direction_order() {
    return {Direction::EW, Direction::NS, Direction::UD};
}

bool valid_direction_order(const std::array<Direction, 3> &order) {
    std::array<Direction, 3> sorted = order;
    std::sort(sorted.begin(), sorted.end());
    return sorted == std::array<Direction, 3>{Direction::EW, Direction::NS, Direction::UD};
}

std::string direction_order_name(const std::array<Direction, 3> &order) {
    std::string text;
    for (std::size_t i = 0; i < order.size(); ++i) {
        if (i) text += " / ";
        text += direction_name(order[i]);
    }
    return text;
}

ExportPlan plan_export(const MonitorData &data, const ExportSettings &settings) {
    ExportPlan plan;
    const auto add_error = [&](const std::string &text) { plan.errors.push_back(text); };

    if (!valid_direction_order(settings.order))
        add_error("通道顺序必须为 EW、NS、UD 的排列");
    if (settings.precision < 1 || settings.precision > 17)
        add_error("数值精度必须在 1 到 17 位有效数字之间");
    if (settings.format == ExportFormat::Txt && settings.txt_delimiter != '\t' &&
        settings.txt_delimiter != ' ')
        add_error("TXT 分隔符只能是制表符或单空格");

    std::map<Direction, std::vector<const ChannelData *>> selected;
    for (const auto &channel : data.channels) {
        if (!channel.selected) continue;
        if (channel.direction == Direction::Unknown) {
            add_error("通道 " + channel.source_name + " 未指定方向，请先在通道映射中设置方向");
            continue;
        }
        selected[channel.direction].push_back(&channel);
    }
    for (const auto &[direction, channels] : selected) {
        if (channels.size() > 1) {
            add_error("方向 " + std::string(direction_name(direction)) + " 存在 " +
                      std::to_string(channels.size()) + " 个通道冲突，请只保留一个或修正映射");
        }
    }
    if (valid_direction_order(settings.order)) {
        for (const auto direction : settings.order) {
            const auto it = selected.find(direction);
            if (it != selected.end() && !it->second.empty())
                plan.columns.push_back(ExportColumn{it->second.front(), direction});
        }
    }
    if (plan.columns.empty()) add_error("没有可用于导出的有效通道");

    for (const auto &column : plan.columns) {
        const auto &channel = *column.channel;
        if (channel.raw_samples.empty()) {
            add_error("通道 " + channel.source_name + " 没有样本");
        }
        if (!channel.converted || channel.physical_samples.size() != channel.raw_samples.size()) {
            if (channel.quantity == Quantity::Unknown) {
                add_error("通道 " + channel.source_name +
                          " 的物理量未指定，不能按加速度导出（如确认是加速度，请在当前文件参数中确认）");
            } else if (channel.quantity != Quantity::Acceleration) {
                add_error("通道 " + channel.source_name + " 的物理量为" +
                          std::string(quantity_name(channel.quantity)) + "，不能按加速度导出");
            } else if (!channel.sensitivity || !std::isfinite(*channel.sensitivity) ||
                       *channel.sensitivity <= 0.0) {
                add_error("通道 " + channel.source_name +
                          " 缺少有效灵敏度，无法换算为加速度（请在当前文件参数中补充）");
            } else {
                add_error("通道 " + channel.source_name + " 尚未完成物理量换算");
            }
        } else {
            std::size_t invalid = 0;
            const bool stats_usable =
                channel.display_unit == settings.unit &&
                channel.display_validity.total_count == channel.raw_samples.size() &&
                channel.display_samples.size() == channel.raw_samples.size();
            if (stats_usable) {
                invalid = channel.display_validity.invalid_count();
            } else {
                const double factor = output_unit_factor(settings.unit);
                for (const double value : channel.physical_samples) {
                    if (!std::isfinite(value * factor)) ++invalid;
                }
            }
            if (invalid > 0) {
                plan.invalid_sample_count += invalid;
                plan.invalid_channel_names.push_back(channel.source_name);
                if (settings.invalid_policy == InvalidSamplePolicy::Reject) {
                    add_error("通道 " + channel.source_name + " 的当前输出包含 " +
                              std::to_string(invalid) +
                              " 个无效数值（NaN/Inf），异常值处理为“拒绝导出”，拒绝导出；"
                              "请在异常值处理中选择“使用 NaN”或“使用 0”");
                }
            }
        }
    }

    if (plan.columns.size() > 1) {
        const auto &first = *plan.columns.front().channel;
        for (const auto &column : plan.columns) {
            const auto &channel = *column.channel;
            if (!channel.sample_rate || !std::isfinite(*channel.sample_rate) ||
                *channel.sample_rate <= 0.0) {
                add_error("通道 " + channel.source_name +
                          " 缺少采样率，禁止多列导出（请补充采样率）");
                continue;
            }
            if (!first.sample_rate) continue;
            const double tolerance =
                1e-9 * std::max({1.0, std::abs(*first.sample_rate), std::abs(*channel.sample_rate)});
            if (std::abs(*first.sample_rate - *channel.sample_rate) > tolerance) {
                add_error("通道 " + channel.source_name + " 的采样率与其他通道不一致，禁止多列导出");
            }
            if (channel.raw_samples.size() != first.raw_samples.size()) {
                add_error("通道 " + channel.source_name + " 的样本数与其他通道不一致，禁止多列导出");
            }
            if (!is_continuous_single_segment(channel)) {
                add_error("通道 " + channel.source_name + " 存在时间间断或未知分段，禁止多列导出");
            }
            if (channel.start_time.has_value() != first.start_time.has_value()) {
                add_error("通道 " + channel.source_name + " 的起始时间缺失状态与其他通道不一致，禁止多列导出");
            } else if (channel.start_time && first.start_time &&
                       *channel.start_time != *first.start_time) {
                add_error("通道 " + channel.source_name + " 的起始时间与其他通道不一致，禁止多列导出");
            }
        }
    } else if (plan.columns.size() == 1) {
        const auto &channel = *plan.columns.front().channel;
        if (settings.time_column) {
            if (!channel.sample_rate || *channel.sample_rate <= 0.0) {
                add_error("通道 " + channel.source_name + " 缺少采样率，无法生成时间列");
            }
            if (!is_continuous_single_segment(channel)) {
                add_error("通道 " + channel.source_name + " 存在时间间断，无法生成可靠的相对时间列");
            }
        }
    }

    if (settings.time_column) {
        for (const auto &column : plan.columns) {
            const auto &channel = *column.channel;
            if (!channel.sample_rate || *channel.sample_rate <= 0.0) {
                add_error("通道 " + channel.source_name + " 缺少采样率，无法生成时间列");
            }
        }
    }

    if (settings.time_column && !plan.columns.empty()) {
        const auto &first = *plan.columns.front().channel;
        if (first.sample_rate && *first.sample_rate > 0.0 &&
            !choose_time_format(*first.sample_rate, first.raw_samples.size())) {
            add_error("采样率对应的采样间隔过小或无法可靠表示，当前支持范围内不能生成时间列");
        }
    }

    plan.time_column = settings.time_column;
    plan.ok = plan.errors.empty() && !plan.columns.empty();
    return plan;
}

std::vector<std::string> current_data_issues(const MonitorData &data) {
    std::vector<std::string> issues;
    const auto add = [&](std::string text) { issues.push_back(std::move(text)); };
    std::vector<const ChannelData *> selected;
    std::map<Direction, std::size_t> direction_counts;
    for (const auto &channel : data.channels) {
        if (!channel.selected) continue;
        selected.push_back(&channel);
        if (channel.direction == Direction::Unknown) {
            add("通道 " + channel.source_name + " 未指定方向");
        } else {
            ++direction_counts[channel.direction];
        }
        if (!channel.sample_rate || !std::isfinite(*channel.sample_rate) || *channel.sample_rate <= 0.0)
            add("通道 " + channel.source_name + " 缺少有效采样率，时间轴将无法按时间显示");
        if (channel.sample_kind == SampleKind::Counts) {
            if (channel.quantity == Quantity::Acceleration) {
                if (!channel.sensitivity || !std::isfinite(*channel.sensitivity) ||
                    *channel.sensitivity <= 0.0)
                    add("通道 " + channel.source_name +
                        " 缺少有效灵敏度，无法换算为加速度（请在当前文件参数中设置）");
            } else if (channel.quantity == Quantity::Unknown) {
                add("通道 " + channel.source_name +
                    " 物理量未指定；如确认是加速度，请在当前文件参数中确认物理量并设置灵敏度");
            } else {
                add("通道 " + channel.source_name + " 的文件物理量为" +
                    std::string(quantity_name(channel.quantity)) + "，不能按加速度导出");
            }
        } else if (channel.sample_kind == SampleKind::Physical) {
            if (channel.quantity != Quantity::Acceleration)
                add("通道 " + channel.source_name + " 的物理量不是加速度，不能按加速度导出");
        } else {
            add("通道 " + channel.source_name + " 的物理量未知，不能按加速度导出");
        }
        const auto invalid = channel.display_validity.invalid_count();
        if (invalid > 0) {
            std::size_t converted_invalid = 0;
            if (channel.raw_validity.invalid_count() < invalid)
                converted_invalid = invalid - channel.raw_validity.invalid_count();
            std::string issue = "通道 " + channel.source_name + " 的当前输出包含 " +
                                std::to_string(invalid) + " 个无效样本（NaN " +
                                std::to_string(channel.display_validity.nan_count) + "、+Inf " +
                                std::to_string(channel.display_validity.positive_inf_count) +
                                "、-Inf " +
                                std::to_string(channel.display_validity.negative_inf_count) + "）";
            if (converted_invalid > 0)
                issue += "，其中换算新增 " + std::to_string(converted_invalid) + " 个";
            issue += "；请在导出时选择异常值处理方式，或取消选择该通道";
            add(std::move(issue));
        }
    }
    if (selected.empty()) add("没有选中的通道，请打开当前文件参数选择目标通道");
    for (const auto &[direction, count] : direction_counts) {
        if (count > 1) {
            add("方向 " + std::string(direction_name(direction)) + " 有 " + std::to_string(count) +
                " 个已选通道，请修正映射或取消选择");
        }
    }
    if (selected.size() > 1) {
        const auto *first = selected.front();
        bool consistent = true;
        for (const auto *channel : selected) {
            if (!channel->sample_rate || !*channel->sample_rate) consistent = false;
            if (!first->sample_rate || !*first->sample_rate) continue;
            if (channel->sample_rate &&
                std::abs(*channel->sample_rate - *first->sample_rate) >
                    1e-9 * std::max({1.0, std::abs(*channel->sample_rate),
                                     std::abs(*first->sample_rate)}))
                consistent = false;
            if (channel->raw_samples.size() != first->raw_samples.size()) consistent = false;
            if (channel->start_time.has_value() != first->start_time.has_value())
                consistent = false;
            else if (channel->start_time && first->start_time &&
                     *channel->start_time != *first->start_time)
                consistent = false;
            if (!is_continuous_single_segment(*channel)) consistent = false;
        }
        if (!consistent)
            add("所选通道的采样率、样本数、起始时间或时间连续性不一致，禁止多列导出（详见详细信息）");
    }
    return issues;
}

std::optional<std::string> validate_batch_naming(const BatchNaming &naming) {
    const auto check = [](const std::string &text) -> std::optional<std::string> {
        for (const unsigned char c : text) {
            if (c < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' ||
                c == '|' || c == '?' || c == '*')
                return "前缀/后缀不能包含路径分隔符或文件名非法字符";
        }
        return std::nullopt;
    };
    if (const auto error = check(naming.prefix)) return error;
    if (const auto error = check(naming.suffix)) return error;
    return std::nullopt;
}

std::filesystem::path make_batch_output_path(const std::filesystem::path &input, std::size_t index,
                                             const std::filesystem::path &output_dir,
                                             ExportFormat format, const BatchNaming &naming) {
    std::string name = naming.prefix;
    name += path_to_utf8(input.stem());
    if (naming.use_sequence) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "_%04zu", index);
        name += buffer;
    }
    name += naming.suffix;
    name += export_extension(format);
    return output_dir / path_from_utf8(name);
}

std::filesystem::path normalized_path(const std::filesystem::path &path) {
    std::error_code ec;
    auto absolute = std::filesystem::absolute(path, ec);
    if (ec) absolute = path;
    auto canonical = std::filesystem::weakly_canonical(absolute, ec);
    if (ec) return absolute.lexically_normal();
    return canonical;
}

bool same_file_path(const std::filesystem::path &a, const std::filesystem::path &b) {
    std::error_code ec;
    if (std::filesystem::exists(a, ec) && std::filesystem::exists(b, ec)) {
        std::error_code eq_ec;
        if (std::filesystem::equivalent(a, b, eq_ec)) return true;
    }
    return normalized_path(a) == normalized_path(b);
}

} // namespace mdc
