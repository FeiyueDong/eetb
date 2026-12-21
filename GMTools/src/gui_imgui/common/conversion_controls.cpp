#include "common/conversion_controls.hpp"

#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

namespace gmtools::imgui {
namespace {

constexpr float kFieldLabelWidth = 148.0f;

std::string combo_items(std::initializer_list<const char*> items) {
    std::string text;
    for (const char* item : items) {
        text += item;
        text += '\0';
    }
    return text;
}

std::string join_columns(const std::vector<std::size_t>& columns) {
    std::string text;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (i)
            text += ',';
        text += std::to_string(columns[i]);
    }
    return text;
}

std::vector<Unit> override_units(bool quantity_override, Quantity quantity) {
    std::vector<Unit> result;
    for (const auto unit : units()) {
        if (unit == Unit::Unknown)
            continue;
        if (quantity_override && quantity != Quantity::Unknown &&
            !compatible_quantity_unit(quantity, unit))
            continue;
        result.push_back(unit);
    }
    return result;
}

std::vector<Unit> calibration_units() {
    std::vector<Unit> result;
    for (const auto unit : units()) {
        if (unit == Unit::Unknown || unit == Unit::Counts)
            continue;
        if (unit_factor(unit, unit))
            result.push_back(unit);
    }
    return result;
}

bool parse_positive_field(const std::string& text, const char* label, std::optional<std::size_t>& target,
                          std::string& error) {
    const auto value = trim(text);
    if (value.empty()) {
        target.reset();
        return true;
    }
    const auto index = parse_positive_index(value, label);
    if (!index) {
        error = std::string{tr(label)} + tr("必须是正整数（行号/列号从 1 起）");
        return false;
    }
    target = *index;
    return true;
}

} // namespace

std::optional<Unit> peer_forced_unit(FormatId format) {
    switch (format) {
    case FormatId::At2: return Unit::G;
    case FormatId::Vt2: return Unit::Cmps;
    case FormatId::Dt2: return Unit::Cm;
    default: return std::nullopt;
    }
}

bool write_format_writable(FormatId format) {
    if (format == FormatId::Auto)
        return false;
    for (const auto& info : formats())
        if (info.id == format && info.writable)
            return true;
    return false;
}

bool validate_write_semantics(const WriteOptions& write, std::string& error) {
    error.clear();
    if (write.format == FormatId::Auto) {
        error = tr("请选择输出格式。");
        return false;
    }
    if (!write_format_writable(write.format)) {
        error = std::string{tr("目标格式 ")} + format_text(write.format) +
                tr(" 在当前构建不可写出。");
        return false;
    }
    if (write.output_unit && *write.output_unit == Unit::Unknown) {
        error = tr("输出单位不能为未知。");
        return false;
    }
    if (const auto forced = peer_forced_unit(write.format)) {
        if (write.output_unit && *write.output_unit != *forced) {
            error = tr("PEER 目标格式只支持固定输出单位 ") + std::string{name(*forced)} +
                    tr("。");
            return false;
        }
    }
    if (write.format == FormatId::Sac && write.sac_standard_units.value_or(false) &&
        write.output_unit) {
        error = tr("SAC 标准纳米单位模式不能同时指定固定输出单位；请将输出单位设为保持原单位。");
        return false;
    }
    const bool generic = is_generic_text(write.format);
    const bool has_text = write.text_time_values.has_value() || write.text_header.has_value() ||
                          write.text_delimiter.has_value() || write.precision.has_value();
    if (has_text && !generic) {
        error = tr("文本 Writer 选项仅适用于文本类目标格式。");
        return false;
    }
    if (!generic && (write.sac_version.has_value() || write.sac_standard_units.has_value())) {
        error = tr("SAC Writer 选项仅适用于 SAC 目标格式。");
        return false;
    }
    if (write.format != FormatId::Mseed && write.format != FormatId::Mseed2 &&
        write.mseed_encoding.has_value()) {
        error = tr("miniSEED 编码选项仅适用于 miniSEED 目标格式。");
        return false;
    }
    if (generic) {
        if (write.text_delimiter && *write.text_delimiter == Delimiter::Auto) {
            error = tr("文本输出分隔符不能为自动。");
            return false;
        }
        if (write.format == FormatId::Csv || write.format == FormatId::Tsv) {
            const auto native = write.format == FormatId::Csv ? Delimiter::Comma : Delimiter::Tab;
            if (write.text_delimiter && *write.text_delimiter != native) {
                error = format_text(write.format) + tr(" 目标格式固定使用") +
                        (native == Delimiter::Comma ? std::string{tr("逗号")}
                                                    : std::string{tr("制表符")}) +
                        tr("分隔；请恢复格式默认分隔符。");
                return false;
            }
        }
        if (write.precision && (*write.precision == 0 || *write.precision > 17)) {
            error = tr("幅值有效数字必须是 0（完整精度）或 1 到 17。");
            return false;
        }
    }
    if (write.sac_version && *write.sac_version != 6 && *write.sac_version != 7) {
        error = tr("SAC 版本必须是 6 或 7。");
        return false;
    }
    return true;
}

void ConversionDraft::load(const ConversionPreset& loaded) {
    preset = loaded;
    const auto& text = preset.read.text;
    first_line = text.first_line ? std::to_string(*text.first_line) : std::string{};
    last_line = text.last_line ? std::to_string(*text.last_line) : std::string{};
    data_columns = join_columns(text.data_columns);
    time_column = text.time_column ? std::to_string(*text.time_column) : std::string{};
    numeric_factor = text.numeric_factor ? exact_number(*text.numeric_factor) : std::string{};

    const auto& overrides = preset.read.overrides;
    if (overrides.fs_hz) {
        sampling_kind = 1;
        sampling_value = exact_number(*overrides.fs_hz);
    } else if (overrides.dt_seconds) {
        sampling_kind = 0;
        sampling_value = exact_number(*overrides.dt_seconds);
    } else {
        sampling_kind = 0;
        sampling_value.clear();
    }
    quantity_override = overrides.quantity.has_value();
    quantity = overrides.quantity.value_or(Quantity::Acceleration);
    unit_override = overrides.unit.has_value();
    unit = overrides.unit.value_or(Unit::G);

    calibration_factor = preset.read.calibration_factor
                             ? exact_number(*preset.read.calibration_factor)
                             : std::string{};
    calibration_unit = preset.read.calibration_unit;
}

bool ConversionDraft::build(ConversionPreset& out, std::string& error) const {
    error.clear();
    out = preset;
    out.read.metadata = {};
    out.read.selected_channel.reset();
    out.read.extension_hint.clear();

    const auto read_format = out.read.format;
    const bool text_enabled = read_format == FormatId::Auto || is_generic_text(read_format);
    auto& text = out.read.text;
    const auto layout = preset.read.text.layout;
    const auto delimiter = preset.read.text.delimiter;
    text = TextParseOptions{};
    if (text_enabled) {
        text.layout = layout;
        text.delimiter = delimiter;
        if (!parse_positive_field(first_line, tr("起始行"), text.first_line, error) ||
            !parse_positive_field(last_line, tr("结束行"), text.last_line, error))
            return false;
        if (text.first_line && text.last_line && *text.first_line > *text.last_line) {
            error = tr("起始行不能大于结束行。");
            return false;
        }
        if (text.layout != Layout::Sequential) {
            if (!parse_positive_field(time_column, tr("时间列"), text.time_column, error))
                return false;
            const auto columns_text = trim(data_columns);
            if (!columns_text.empty()) {
                const auto columns = parse_column_list(columns_text);
                if (!columns) {
                    error = tr("数据列请使用逗号分隔的正整数，例如 2,3。");
                    return false;
                }
                text.data_columns = *columns;
            }
        }
        const auto factor_text = trim(numeric_factor);
        if (!factor_text.empty()) {
            const auto factor = parse_number(factor_text);
            if (!factor || !std::isfinite(*factor))
                error = tr("数值因子必须是有限数字。");
            else if (*factor == 0.0)
                error = tr("数值因子不能为 0。");
            if (!error.empty())
                return false;
            text.numeric_factor = *factor;
        }
    }

    out.read.overrides = Overrides{};
    const auto sampling_text = trim(sampling_value);
    if (!sampling_text.empty()) {
        const auto value = parse_number(sampling_text);
        if (!value || !std::isfinite(*value)) {
            error = sampling_kind == 0 ? tr("采样间隔 dt 必须是有限数字。")
                                        : tr("采样频率 fs 必须是有限数字。");
            return false;
        }
        if (*value <= 0.0) {
            error = sampling_kind == 0 ? tr("采样间隔 dt 必须大于 0。")
                                        : tr("采样频率 fs 必须大于 0。");
            return false;
        }
        if (sampling_kind == 0)
            out.read.overrides.dt_seconds = *value;
        else
            out.read.overrides.fs_hz = *value;
    }
    if (quantity_override)
        out.read.overrides.quantity = quantity;
    if (unit_override)
        out.read.overrides.unit = unit;

    if (out.read.calibration == Calibration::Manual) {
        const auto factor_text = trim(calibration_factor);
        const auto factor = parse_number(factor_text);
        if (!factor || !std::isfinite(*factor) || *factor <= 0.0) {
            error = tr("手动标定需要有限非零的“单位/计数”系数。");
            return false;
        }
        if (!calibration_unit) {
            error = tr("手动标定需要选择目标物理单位。");
            return false;
        }
        if (*calibration_unit == Unit::Unknown || *calibration_unit == Unit::Counts) {
            error = tr("手动标定目标必须是物理单位。");
            return false;
        }
        out.read.calibration_factor = *factor;
        out.read.calibration_unit = *calibration_unit;
    } else {
        out.read.calibration_factor.reset();
        out.read.calibration_unit.reset();
    }
    if (read_format != FormatId::Sac)
        out.read.sac_standard_units.reset();

    if (out.selection.mode == ChannelSelectionMode::All) {
        out.selection.quantity = Quantity::Unknown;
    } else if (out.selection.quantity == Quantity::Unknown) {
        error = tr("按物理量筛选通道需要选择物理量。");
        return false;
    }

    try {
        (void)encode_preset(out);
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
    return true;
}

void set_draft_write_format(ConversionDraft& draft, FormatId format) {
    auto& write = draft.preset.write;
    if (write.format == format)
        return;
    WriteOptions next;
    next.format = format;
    const auto old_forced = peer_forced_unit(write.format);
    const auto new_forced = peer_forced_unit(format);
    if (write.output_unit && !(old_forced && *write.output_unit == *old_forced))
        next.output_unit = write.output_unit;
    if (new_forced)
        next.output_unit = new_forced;
    write = std::move(next);
}

bool draw_writer_specific_options(WriteOptions& write) {
    bool changed = false;
    if (is_generic_text(write.format)) {
        int time_index = write.text_time_values.value_or(false) ? 1 : 0;
        ImGui::TextUnformatted(tr("列内容"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(240.0f);
        const std::string content_items =
            combo_items({tr("仅幅值"), tr("经过时间 + 幅值")});
        if (ImGui::Combo("##writer_text_values", &time_index,
                         content_items.c_str())) {
            write.text_time_values = time_index == 1;
            changed = true;
        }

        int header_mode = write.text_header ? static_cast<int>(*write.text_header) + 1 : 0;
        ImGui::TextUnformatted(tr("表头"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(240.0f);
        const std::string header_items =
            combo_items({tr("格式默认"), tr("无"), tr("列名"), tr("波形元数据")});
        if (ImGui::Combo("##writer_text_header", &header_mode,
                         header_items.c_str())) {
            if (header_mode == 0)
                write.text_header.reset();
            else
                write.text_header = static_cast<TextHeader>(header_mode - 1);
            changed = true;
        }

        if (write.format == FormatId::Text || write.format == FormatId::Dat) {
            const auto current_delimiter = write.text_delimiter.value_or(Delimiter::Whitespace);
            int delimiter_index = current_delimiter == Delimiter::Comma
                                      ? 1
                                      : (current_delimiter == Delimiter::Tab ? 2 : 0);
            ImGui::TextUnformatted(tr("分隔符"));
            ImGui::SameLine(kFieldLabelWidth);
            ImGui::SetNextItemWidth(240.0f);
            const std::string delimiter_items =
                combo_items({tr("空白"), tr("逗号"), tr("制表符")});
            if (ImGui::Combo("##writer_text_delimiter", &delimiter_index,
                             delimiter_items.c_str())) {
                write.text_delimiter = delimiter_index == 1
                                           ? Delimiter::Comma
                                           : (delimiter_index == 2 ? Delimiter::Tab
                                                                   : Delimiter::Whitespace);
                changed = true;
            }
        } else if (write.format == FormatId::Csv || write.format == FormatId::Tsv) {
            const auto native = write.format == FormatId::Csv ? Delimiter::Comma : Delimiter::Tab;
            if (write.text_delimiter && *write.text_delimiter != native) {
                ImGui::TextColored(warning_color(),
                                   tr("%s 固定使用%s分隔符，当前配置的分隔符不兼容。"),
                                   format_text(write.format).c_str(),
                                   native == Delimiter::Comma ? tr("逗号") : tr("制表符"));
                if (ImGui::Button((std::string{tr("恢复格式默认分隔符")} +
                                   "##writer_reset_delimiter").c_str())) {
                    write.text_delimiter.reset();
                    changed = true;
                }
            }
        }

        int precision = write.precision ? static_cast<int>(*write.precision) : 0;
        ImGui::TextUnformatted(tr("幅值有效数字"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::InputInt("##writer_precision", &precision, 0, 0,
                            ImGuiInputTextFlags_CharsDecimal)) {
            precision = std::clamp(precision, 0, 17);
            if (precision == 0)
                write.precision.reset();
            else
                write.precision = static_cast<std::size_t>(precision);
            changed = true;
        }
        ImGui::SameLine();
        muted_text(tr("0 = 完整精度"));
        ImGui::PushTextWrapPos(0.0f);
        muted_text(write.text_header == TextHeader::Metadata
                       ? tr("波形元数据表头保存基本波形元数据与支持的处理历史/来源字段。")
                       : tr("选择“波形元数据”表头可保留时间、单位与通道标识；纯文本输出可能省略部分元数据。"));
        ImGui::PopTextWrapPos();
    } else if (write.format == FormatId::Sac) {
        int version_index = write.sac_version.value_or(7) == 6 ? 1 : 0;
        ImGui::TextUnformatted(tr("SAC 版本"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(260.0f);
        const std::string sac_version_items =
            combo_items({tr("7 · double 时间页"), tr("6 · float 时间")});
        if (ImGui::Combo("##writer_sac_version", &version_index,
                         sac_version_items.c_str())) {
            write.sac_version = version_index == 1 ? 6 : 7;
            changed = true;
        }
        int unit_mode = write.sac_standard_units.value_or(false) ? 1 : 0;
        ImGui::TextUnformatted(tr("样本单位"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(260.0f);
        const std::string sac_unit_items =
            combo_items({tr("保持所选单位"), tr("标准纳米单位")});
        if (ImGui::Combo("##writer_sac_units", &unit_mode,
                         sac_unit_items.c_str())) {
            write.sac_standard_units = unit_mode == 1;
            if (unit_mode == 1)
                write.output_unit.reset();
            changed = true;
        }
        ImGui::PushTextWrapPos(0.0f);
        muted_text(tr("SAC 样本以 float32 写出；v6 使用 float32 时间字段，v7 使用双精度时间页。"
                      "标准纳米单位模式按各通道物理量选择纳米单位，不指定固定输出单位。"));
        ImGui::PopTextWrapPos();
    } else if (write.format == FormatId::Mseed || write.format == FormatId::Mseed2) {
        int encoding_index = static_cast<int>(write.mseed_encoding.value_or(MseedEncoding::Float64));
        ImGui::TextUnformatted(tr("编码"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(240.0f);
        if (ImGui::Combo("##writer_mseed_encoding", &encoding_index,
                         "FLOAT64\0FLOAT32\0INT32\0Steim-2\0")) {
            write.mseed_encoding = static_cast<MseedEncoding>(encoding_index);
            changed = true;
        }
        ImGui::PushTextWrapPos(0.0f);
        muted_text(tr("miniSEED 输出需要 UTC、采样间隔和符合版本约束的 FDSN 源标识。"));
        ImGui::PopTextWrapPos();
    } else if (write.format == FormatId::At2 || write.format == FormatId::Vt2 ||
               write.format == FormatId::Dt2) {
        ImGui::PushTextWrapPos(0.0f);
        muted_text(tr("PEER 输出需要采样间隔和兼容的物理单位（AT2→g、VT2→cm/s、DT2→cm），无其他 Writer 选项。"));
        ImGui::PopTextWrapPos();
    } else {
        muted_text(tr("该目标格式没有额外 Writer 选项。"));
    }
    return changed;
}

bool draw_conversion_editor(ConversionDraft& draft) {
    bool changed = false;
    auto& read = draft.preset.read;
    auto& write = draft.preset.write;

    section_heading(tr("输入格式与解析"));
    ImGui::TextUnformatted(tr("输入格式"));
    ImGui::SameLine(kFieldLabelWidth);
    ImGui::SetNextItemWidth(260.0f);
    const std::string read_label =
        read.format == FormatId::Auto ? std::string{tr("自动识别")} : format_text(read.format);
    if (ImGui::BeginCombo("##conv_read_format", read_label.c_str())) {
        if (ImGui::Selectable(tr("自动识别"), read.format == FormatId::Auto)) {
            if (read.format != FormatId::Auto) {
                read.format = FormatId::Auto;
                read.sac_standard_units.reset();
                changed = true;
            }
        }
        for (const auto& info : formats()) {
            if (!info.readable)
                continue;
            ImGui::PushID(static_cast<int>(info.id));
            const bool selected = read.format == info.id;
            if (ImGui::Selectable(format_text(info.id).c_str(), selected)) {
                if (read.format != info.id) {
                    read.format = info.id;
                    if (read.format != FormatId::Sac)
                        read.sac_standard_units.reset();
                    changed = true;
                }
            }
            if (ImGui::IsItemHovered() && !info.notes.empty())
                ImGui::SetTooltip("%s", std::string{info.notes}.c_str());
            if (selected)
                ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }

    const bool text_enabled =
        read.format == FormatId::Auto || is_generic_text(read.format);
    if (text_enabled) {
        ImGui::TextUnformatted(tr("起始行"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(120.0f);
        changed |= ImGui::InputTextWithHint("##conv_first_line", tr("自动"), &draft.first_line);
        ImGui::SameLine();
        ImGui::TextUnformatted(tr("结束行"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120.0f);
        changed |= ImGui::InputTextWithHint("##conv_last_line", tr("文件末尾"), &draft.last_line);

        int layout_index = read.text.layout
                               ? (*read.text.layout == Layout::Sequential ? 1 : 2)
                               : 0;
        ImGui::TextUnformatted(tr("文本布局"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(240.0f);
        const std::string layout_items =
            combo_items({tr("格式默认"), tr("顺序 (Sequential)"), tr("按列 (Columnar)")});
        if (ImGui::Combo("##conv_text_layout", &layout_index,
                         layout_items.c_str())) {
            if (layout_index == 0)
                read.text.layout.reset();
            else
                read.text.layout =
                    layout_index == 1 ? Layout::Sequential : Layout::Columnar;
            changed = true;
        }
        tooltip_if_hovered(tr("顺序：每行数值依次属于同一通道；按列：每个数据列为一个通道。"));

        int delimiter_index = static_cast<int>(read.text.delimiter);
        ImGui::TextUnformatted(tr("分隔符"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(240.0f);
        const std::string delimiter_items =
            combo_items({tr("自动"), tr("空白"), tr("逗号"), tr("制表符")});
        if (ImGui::Combo("##conv_text_delimiter", &delimiter_index,
                         delimiter_items.c_str())) {
            read.text.delimiter = static_cast<Delimiter>(delimiter_index);
            changed = true;
        }

        ImGui::BeginDisabled(read.text.layout == Layout::Sequential);
        ImGui::TextUnformatted(tr("数据列"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(240.0f);
        changed |= ImGui::InputTextWithHint("##conv_data_columns", tr("除时间列外的列，例如 2,3"),
                                            &draft.data_columns);
        ImGui::TextUnformatted(tr("时间列"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(120.0f);
        changed |= ImGui::InputTextWithHint("##conv_time_column", tr("秒值列号，例如 1"),
                                            &draft.time_column);
        ImGui::EndDisabled();

        ImGui::TextUnformatted(tr("数值因子"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(180.0f);
        changed |= ImGui::InputTextWithHint("##conv_numeric_factor", tr("可选样本乘数"),
                                            &draft.numeric_factor);
        tooltip_if_hovered(tr("在原生解码和仪器标定之后应用的样本乘数。"));
    } else {
        muted_text(tr("该输入格式不支持在转换预设中保存文本解析选项。"));
    }

    section_heading(tr("采样与物理量覆盖"));
    ImGui::TextUnformatted(tr("采样覆盖"));
    ImGui::SameLine(kFieldLabelWidth);
    ImGui::SetNextItemWidth(92.0f);
    changed |= ImGui::Combo("##conv_sampling_kind", &draft.sampling_kind,
                            "dt (s)\0fs (Hz)\0");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    changed |= ImGui::InputTextWithHint("##conv_sampling_value", tr("留空保持源值"),
                                        &draft.sampling_value);

    if (ImGui::Checkbox((std::string{tr("覆盖物理量")} + "##conv_quantity_override").c_str(),
                        &draft.quantity_override))
        changed = true;
    if (draft.quantity_override) {
        int quantity_index = static_cast<int>(draft.quantity);
        ImGui::TextUnformatted(tr("物理量"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(220.0f);
        const std::string quantity_items =
            combo_items({tr("未知"), tr("加速度"), tr("速度"), tr("位移"), tr("计数")});
        if (ImGui::Combo("##conv_quantity", &quantity_index,
                         quantity_items.c_str())) {
            draft.quantity = static_cast<Quantity>(quantity_index);
            changed = true;
        }
    }
    if (ImGui::Checkbox((std::string{tr("覆盖单位")} + "##conv_unit_override").c_str(),
                        &draft.unit_override)) {
        if (draft.unit_override && draft.unit == Unit::Unknown)
            draft.unit = Unit::G;
        changed = true;
    }
    if (draft.unit_override) {
        auto options = override_units(draft.quantity_override, draft.quantity);
        if (std::ranges::find(options, draft.unit) == options.end()) {
            draft.unit = options.empty() ? Unit::Unknown : options.front();
            changed = true;
        }
        ImGui::TextUnformatted(tr("输入单位"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(220.0f);
        const std::string unit_label =
            draft.unit == Unit::Unknown ? std::string{tr("（未知）")}
                                        : std::string{name(draft.unit)};
        if (ImGui::BeginCombo("##conv_unit", unit_label.c_str())) {
            for (const auto option : options) {
                ImGui::PushID(static_cast<int>(option));
                const bool selected = draft.unit == option;
                if (ImGui::Selectable(name(option).data(), selected)) {
                    draft.unit = option;
                    changed = true;
                }
                if (selected)
                    ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        tooltip_if_hovered(tr("仅说明既有样本的单位，不换算数值；输入单位与物理量必须兼容。"));
    }

    section_heading(tr("标定"));
    int calibration_index = static_cast<int>(read.calibration);
    ImGui::TextUnformatted(tr("标定方式"));
    ImGui::SameLine(kFieldLabelWidth);
    ImGui::SetNextItemWidth(280.0f);
    const std::string calibration_items =
        combo_items({tr("格式默认标定"), tr("原始 counts/数值"), tr("使用文件源标定"),
                     tr("手动标定（单位/计数）")});
    if (ImGui::Combo("##conv_calibration", &calibration_index,
                     calibration_items.c_str())) {
        read.calibration = static_cast<Calibration>(calibration_index);
        changed = true;
    }
    if (read.calibration == Calibration::Manual) {
        ImGui::TextUnformatted(tr("单位/计数"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(180.0f);
        changed |= ImGui::InputTextWithHint("##conv_calibration_factor", tr("物理单位每计数"),
                                            &draft.calibration_factor);
        ImGui::TextUnformatted(tr("目标物理单位"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(220.0f);
        const std::string unit_label = draft.calibration_unit
                                           ? std::string{name(*draft.calibration_unit)}
                                           : std::string{tr("选择物理单位")};
        if (ImGui::BeginCombo("##conv_calibration_unit", unit_label.c_str())) {
            if (ImGui::Selectable(tr("（未选择）"), !draft.calibration_unit)) {
                draft.calibration_unit.reset();
                changed = true;
            }
            for (const auto option : calibration_units()) {
                ImGui::PushID(static_cast<int>(option));
                const bool selected = draft.calibration_unit &&
                                      *draft.calibration_unit == option;
                if (ImGui::Selectable(name(option).data(), selected)) {
                    draft.calibration_unit = option;
                    changed = true;
                }
                if (selected)
                    ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    }
    if (read.format == FormatId::Sac) {
        bool standard = read.sac_standard_units.value_or(false);
        if (ImGui::Checkbox((std::string{tr("按标准纳米单位解释 SAC IDEP")} +
                             "##conv_read_sac_units").c_str(),
                            &standard)) {
            read.sac_standard_units = standard;
            changed = true;
        }
        tooltip_if_hovered(tr("仅当文件数据确实遵循 SAC 纳米制时勾选。"));
    }

    section_heading(tr("通道筛选（转换输出）"));
    int selection_mode = static_cast<int>(draft.preset.selection.mode);
    ImGui::TextUnformatted(tr("导出通道"));
    ImGui::SameLine(kFieldLabelWidth);
    ImGui::SetNextItemWidth(220.0f);
    const std::string selection_mode_items =
        combo_items({tr("全部通道"), tr("按物理量匹配")});
    if (ImGui::Combo("##conv_selection_mode", &selection_mode,
                     selection_mode_items.c_str())) {
        draft.preset.selection.mode =
            selection_mode == 1 ? ChannelSelectionMode::Quantity : ChannelSelectionMode::All;
        if (draft.preset.selection.mode == ChannelSelectionMode::Quantity &&
            draft.preset.selection.quantity == Quantity::Unknown)
            draft.preset.selection.quantity = Quantity::Acceleration;
        changed = true;
    }
    if (draft.preset.selection.mode == ChannelSelectionMode::Quantity) {
        int quantity_index = static_cast<int>(draft.preset.selection.quantity);
        ImGui::TextUnformatted(tr("物理量"));
        ImGui::SameLine(kFieldLabelWidth);
        ImGui::SetNextItemWidth(220.0f);
        const std::string selection_quantity_items =
            combo_items({tr("加速度"), tr("速度"), tr("位移"), tr("计数")});
        if (ImGui::Combo("##conv_selection_quantity", &quantity_index,
                         selection_quantity_items.c_str())) {
            draft.preset.selection.quantity =
                static_cast<Quantity>(quantity_index + static_cast<int>(Quantity::Acceleration));
            changed = true;
        }
    }
    ImGui::PushTextWrapPos(0.0f);
    muted_text(tr("通道筛选遵循核心 ChannelSelection 语义，用于批量转换等完整转换配置；不会删除主工作空间中已读取的通道。"));
    ImGui::PopTextWrapPos();

    section_heading(tr("输出格式与单位"));
    ImGui::TextUnformatted(tr("目标格式"));
    ImGui::SameLine(kFieldLabelWidth);
    ImGui::SetNextItemWidth(260.0f);
    if (ImGui::BeginCombo("##conv_write_format", format_text(write.format).c_str())) {
        for (const auto& info : formats()) {
            if (!info.writable)
                continue;
            ImGui::PushID(static_cast<int>(info.id));
            const bool selected = write.format == info.id;
            if (ImGui::Selectable(format_text(info.id).c_str(), selected)) {
                if (write.format != info.id) {
                    set_draft_write_format(draft, info.id);
                    changed = true;
                }
            }
            if (ImGui::IsItemHovered() && !info.notes.empty())
                ImGui::SetTooltip("%s", std::string{info.notes}.c_str());
            if (selected)
                ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::TextUnformatted(tr("输出单位"));
    ImGui::SameLine(kFieldLabelWidth);
    if (const auto forced = peer_forced_unit(write.format)) {
        ImGui::TextDisabled(tr("%s（由格式固定）"), std::string{name(*forced)}.c_str());
        if (write.output_unit && *write.output_unit != *forced) {
            ImGui::SameLine();
            if (ImGui::SmallButton((std::string{tr("清除不兼容输出单位")} +
                                    "##conv_clear_peer_unit").c_str())) {
                write.output_unit.reset();
                changed = true;
            }
        }
    } else if (write.format == FormatId::Sac && write.sac_standard_units.value_or(false)) {
        ImGui::TextDisabled("%s", tr("标准纳米单位（按各通道物理量）"));
        if (write.output_unit) {
            ImGui::SameLine();
            if (ImGui::SmallButton((std::string{tr("清除固定输出单位")} +
                                    "##conv_clear_sac_unit").c_str())) {
                write.output_unit.reset();
                changed = true;
            }
        }
    } else {
        const std::string current_unit =
            write.output_unit ? std::string{name(*write.output_unit)}
                              : std::string{tr("保持原单位")};
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::BeginCombo("##conv_output_unit", current_unit.c_str())) {
            if (ImGui::Selectable(tr("保持原单位"), !write.output_unit)) {
                write.output_unit.reset();
                changed = true;
            }
            for (const auto unit : units()) {
                if (unit == Unit::Unknown)
                    continue;
                ImGui::PushID(static_cast<int>(unit));
                const bool selected = write.output_unit && *write.output_unit == unit;
                if (ImGui::Selectable(name(unit).data(), selected)) {
                    write.output_unit = unit;
                    changed = true;
                }
                if (selected)
                    ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        tooltip_if_hovered(tr("留空保持各通道输入单位；指定单位时核心会按通道已知物理量校验并换算。"));
    }

    section_heading(tr("Writer 选项"));
    changed |= draw_writer_specific_options(write);
    return changed;
}

} // namespace gmtools::imgui
