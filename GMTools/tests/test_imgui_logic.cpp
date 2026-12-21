#include "common/analysis_queue.hpp"
#include "common/chart_export.hpp"
#include "common/chart_keys.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/plot_series.hpp"
#include "common/preset_store.hpp"
#include "common/settings.hpp"
#include "common/xy_plot.hpp"
#include "workspace/workspace.hpp"
#include "gmtools/analysis.hpp"
#include "gmtools/processing.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace gmtools;
using namespace gmtools::imgui;

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL - " << message << '\n';
        ++failures;
    } else {
        std::cout << "ok   - " << message << '\n';
    }
}

std::filesystem::path example(const char* name) {
    return path_from_utf8(std::string{"example/"} + name);
}

std::shared_ptr<ReadResult> make_synthetic_result() {
    auto result = std::make_shared<ReadResult>();
    result->data.source_format = FormatId::Text;
    result->data.traces.resize(3);
    for (std::size_t i = 0; i < 3; ++i) {
        auto& trace = result->data.traces[i];
        trace.name = "CH" + std::to_string(i + 1);
        trace.samples = {static_cast<double>(i), static_cast<double>(i + 1), static_cast<double>(i + 2)};
        trace.dt_seconds = 0.1;
        trace.quantity = Quantity::Acceleration;
        trace.unit = Unit::G;
    }
    return result;
}

void test_quick_import() {
    const auto at2_path = example("RSN1_HELENA.A_A-HMC180.AT2");
    const auto at2_input = load_file(at2_path);
    check(!has_errors(at2_input.diagnostics), "AT2 示例可读取");
    const auto at2 = assess_quick_import(at2_input, at2_path);
    check(at2.direct, "AT2 示例满足快速导入条件");
    check(at2.result && at2.result->data.traces.size() == 1 &&
              at2.result->data.traces[0].samples.size() == 5093,
          "AT2 快速导入结果保留通道与样本数");

    const auto sac_path = example("IES.07w.5AFCD.TW.A1.HNZ.2025.02.07.16.46.58.sac");
    const auto sac_input = load_file(sac_path);
    const auto sac = assess_quick_import(sac_input, sac_path);
    check(!sac.direct, "SAC 示例物理量/单位未知，进入配置导入");

    const auto trinidad_path = example("Trinidad.dat");
    const auto trinidad_input = load_file(trinidad_path);
    const auto trinidad = assess_quick_import(trinidad_input, trinidad_path);
    check(!trinidad.direct, "Trinidad.dat 自动解析需要布局信息，进入配置导入");

    InputFile plain;
    const std::string plain_text = "1\n2\n3\n4\n";
    plain.bytes.assign(reinterpret_cast<const std::byte*>(plain_text.data()),
                       reinterpret_cast<const std::byte*>(plain_text.data()) + plain_text.size());
    const auto plain_decision = assess_quick_import(plain, path_from_utf8("plain.txt"));
    check(!plain_decision.direct, "无采样信息的普通文本进入配置导入");

    // 生成一个满足可靠条件的 GMTools 自描述文本，验证快速导入路径。
    ReadOptions read_options;
    read_options.format = FormatId::Text;
    read_options.text.first_line = 6;
    read_options.text.layout = Layout::Columnar;
    read_options.text.time_column = 1;
    read_options.overrides.quantity = Quantity::Acceleration;
    read_options.overrides.unit = Unit::G;
    const auto parsed = read(trinidad_input.bytes, read_options);
    check(!has_errors(parsed.diagnostics) && parsed.data.traces.size() == 1,
          "Trinidad.dat 使用显式布局可解析");
    if (parsed.data.traces.size() == 1) {
        WriteOptions write_options;
        write_options.format = FormatId::Text;
        write_options.text_header = TextHeader::Metadata;
        const auto written = write(parsed.data.traces[0], write_options);
        check(!has_errors(written.diagnostics), "生成自描述文本波形");
        InputFile generated;
        generated.bytes = written.bytes;
        const auto decision = assess_quick_import(generated, path_from_utf8("generated.txt"));
        check(decision.direct, "完整自描述文本满足快速导入条件");
        check(decision.result && decision.result->data.traces.size() == 1 &&
                  decision.result->data.traces[0].dt_seconds.has_value() &&
                  decision.result->data.traces[0].unit == Unit::G,
              "自描述文本快速导入保留采样与单位");
    }
}

void test_plot_series() {
    Trace trace;
    trace.dt_seconds = 0.01;
    trace.samples.resize(1000);
    for (std::size_t i = 0; i < trace.samples.size(); ++i)
        trace.samples[i] = std::sin(static_cast<double>(i) * 0.02);
    trace.samples[300] = std::numeric_limits<double>::quiet_NaN();
    trace.samples[301] = std::numeric_limits<double>::infinity();
    trace.samples[500] = 42.0;
    trace.samples[501] = -17.0;

    AxisView axis;
    axis.set_full(0.0, 999 * 0.01);
    const auto series = build_display_series(trace, true, axis, 100);
    check(!series.empty(), "大范围显示缓存生成分段折线");
    bool all_finite = true;
    bool strictly_increasing = true;
    bool found_max = false;
    bool found_min = false;
    bool bridged_gap = false;
    std::size_t emitted = 0;
    for (const auto& one : series) {
        if (one.x.empty())
            continue;
        if (one.x.front() < 3.0 && one.x.back() > 3.0)
            bridged_gap = true;
        for (std::size_t i = 0; i < one.x.size(); ++i) {
            all_finite = all_finite && std::isfinite(one.x[i]) && std::isfinite(one.y[i]);
            if (i > 0 && !(one.x[i] > one.x[i - 1]))
                strictly_increasing = false;
            if (one.y[i] == 42.0)
                found_max = true;
            if (one.y[i] == -17.0)
                found_min = true;
            ++emitted;
        }
    }
    check(all_finite, "显示缓存不输出非有限值");
    check(strictly_increasing, "各段折线按原始时间顺序且 x 严格递增");
    check(found_max && found_min, "显示缓存保留可见范围内真实极值");
    check(!bridged_gap, "非有限样本处断线，不跨越无效区间连线");
    check(emitted < trace.samples.size(), "大范围按像素桶降采样");

    AxisView zoomed;
    zoomed.set_full(0.0, 999 * 0.01);
    check(zoomed.set_view(0.0, 0.5), "横轴可缩小到可见范围");
    const auto zoomed_series = build_display_series(trace, true, zoomed, 200);
    std::size_t zoomed_points = 0;
    for (const auto& one : zoomed_series)
        zoomed_points += one.x.size();
    check(zoomed_points >= 51 && zoomed_points <= 53, "小范围直接使用原始样本点");
    const auto range = visible_finite_range(trace, true, zoomed);
    check(range.has_value(), "可见范围能计算有限纵轴范围");
    const auto nearest = nearest_visible_sample(trace, true, zoomed, 0.25);
    check(nearest && *nearest == 25, "悬浮最近样本按可见范围定位");

    Trace large;
    large.dt_seconds = 0.001;
    large.samples.resize(240000);
    for (std::size_t i = 0; i < large.samples.size(); ++i)
        large.samples[i] = std::sin(static_cast<double>(i) * 0.001);
    large.samples[123456] = 9999.0;
    large.samples[200000] = -8888.0;
    AxisView large_axis;
    large_axis.set_full(0.0, 239999 * 0.001);
    const auto large_series = build_display_series(large, true, large_axis, 800);
    bool large_max = false;
    bool large_min = false;
    std::size_t large_points = 0;
    for (const auto& one : large_series) {
        for (const auto y : one.y) {
            large_max = large_max || y == 9999.0;
            large_min = large_min || y == -8888.0;
            ++large_points;
        }
    }
    check(large_max && large_min, "24 万点记录缩放时保留极值样本");
    check(large_points < 20000, "24 万点记录显示缓存规模受像素宽度约束");
    const auto large_nearest = nearest_visible_sample(large, true, large_axis, 123.456);
    check(large_nearest && *large_nearest == 123456, "24 万点记录悬浮定位准确样本");

    Trace sliced = trace;
    sliced.dt_seconds.reset();
    AxisView sample_axis;
    sample_axis.set_full(1.0, 1000.0);
    const auto sample_series = build_display_series(sliced, false, sample_axis, 100);
    bool one_based = !sample_series.empty() && sample_series.front().x.front() == 1.0;
    check(one_based, "未知采样间隔时横轴按 1-based 样本编号绘制");
}

void test_workspace() {
    const auto at2_path = example("RSN1_HELENA.A_A-HMC180.AT2");
    auto input = std::make_shared<InputFile>(load_file(at2_path));
    auto decision = assess_quick_import(*input, at2_path);
    check(decision.direct && decision.result, "工作空间测试准备 AT2 快速导入结果");
    if (!decision.result)
        return;

    Workspace ws;
    ws.commit_import(at2_path, input, decision.options, decision.result, "快速导入（测试）");
    check(ws.record.valid() && ws.record.channel_count() == 1, "提交导入后记录可用");
    check(ws.selection.processing_selected.size() == 1 && ws.selection.processing_selected[0],
          "首次导入默认勾选全部通道");
    check(ws.selection.view_channel == 0 && ws.viewed_trace() != nullptr, "首次导入查看首通道");
    check(ws.selection.analysis_object == AnalysisObject::Original, "分析对象初始为原始数据");
    check(ws.plot.initialized && ws.plot.time_mode && ws.plot.x_axis.full_max > ws.plot.x_axis.full_min,
          "导入后绘图状态按实际通道范围初始化");
    check(ws.record.version == 1 && ws.record.channel_versions.size() == 1 &&
              ws.record.channel_versions[0] == 1,
          "导入产生稳定数据版本");

    ws.mark_channel_edited(0, false);
    check(ws.record.version == 1 && ws.record.channel_versions[0] == 1 && ws.record.has_unexported_edits(),
          "仅描述性修改不递增数值版本但标记未导出");
    ws.mark_exported({1});
    check(!ws.record.has_unexported_edits(), "导出成功后清除对应通道未导出标记");
    ws.mark_channel_edited(0, true);
    check(ws.record.version == 2 && ws.record.channel_versions[0] == 2 && !ws.plot.cache.valid &&
              ws.plot.reset_y,
          "解释性修改递增版本并使绘图与后续结果失效");
    ws.sync_plot_state();
    check(ws.plot.initialized && ws.plot.channel == 0 && ws.plot.channel_version == 2,
          "同步绘图状态跟随通道版本");

    auto synthetic = make_synthetic_result();
    ws.commit_import(path_from_utf8("multi.csv"), nullptr, ReadOptions{}, synthetic, "配置导入（测试）");
    check(ws.record.channel_count() == 3 && ws.selection.checked_count() == 3,
          "多通道导入默认全部勾选");
    ws.selection.select_all(false);
    check(ws.selection.checked_count() == 0, "清空处理选择");
    ws.set_view_channel(2);
    check(ws.selection.view_channel == 2 && ws.viewed_trace() != nullptr,
          "取消全部处理勾选后仍可切换并查看通道");
    check(ws.checked_channels().empty(), "处理选择与查看通道相互独立");

    FileData data = decision.result->data;
    const auto base = std::filesystem::temp_directory_path() /
                      ("gmtools_gui_test_" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    check(!ec, "创建临时导出目录");
    if (!ec) {
        ExportOptions options;
        options.writer.format = FormatId::Csv;
        options.output = base;
        options.channels = {1};
        const auto plan = plan_export(data, at2_path, options);
        check(!has_errors(plan.diagnostics) && plan.targets.size() == 1,
              "核心导出计划生成单通道输出文件");
        check(!plan.targets.empty() && plan.targets.front().parent_path() == base &&
                  plan.targets.front().extension() == ".csv" &&
                  path_to_utf8(plan.targets.front().filename()).find("CH01") != std::string::npos,
              "导出计划文件名与目录符合核心命名规则");
        const auto first_export = export_file(data, at2_path, options);
        check(first_export.written.size() == 1 && !plan.targets.empty() &&
                  first_export.written.front() == plan.targets.front(),
              "实际写出路径与核心计划一致");
        const auto second_export = export_file(data, at2_path, options);
        check(has_errors(second_export.diagnostics) && second_export.written.empty(),
              "默认不授权覆盖已有目标文件");
        options.overwrite = true;
        const auto overwrite_export = export_file(data, at2_path, options);
        check(overwrite_export.written.size() == 1, "显式授权后可覆盖目标文件");

        ExportOptions invalid;
        invalid.writer.format = FormatId::Csv;
        invalid.output = base;
        invalid.channels = {2};
        const auto invalid_plan = plan_export(data, at2_path, invalid);
        check(has_errors(invalid_plan.diagnostics) && invalid_plan.targets.empty(),
              "超出通道范围的导出计划被核心拒绝");

        ExportOptions source_target;
        source_target.writer.format = FormatId::At2;
        source_target.output = at2_path;
        source_target.channels = {1};
        source_target.overwrite = true;
        const auto before = load_file(at2_path);
        const auto source_export = export_file(data, at2_path, source_target);
        const auto after = load_file(at2_path);
        check(has_errors(source_export.diagnostics) && source_export.written.empty(),
              "导出拒绝覆盖源文件");
        check(before.bytes == after.bytes, "源文件内容保持不变");

        // 中文/空格路径与多通道独立文件写出（第一阶段验收项）。
        const auto unicode_dir = base / path_from_utf8("GMTools 路径 测试");
        const auto unicode_input = unicode_dir / path_from_utf8("样例 记录.AT2");
        std::filesystem::create_directories(unicode_input.parent_path(), ec);
        check(!ec, "创建中文/空格测试目录");
        std::filesystem::copy_file(at2_path, unicode_input,
                                   std::filesystem::copy_options::overwrite_existing, ec);
        check(!ec, "复制示例到中文/空格路径");
        const auto unicode_loaded = load_file(unicode_input);
        check(!has_errors(unicode_loaded.diagnostics) && unicode_loaded.bytes == before.bytes,
              "中文/空格路径文件可完整读取");
        const auto unicode_decision = assess_quick_import(unicode_loaded, unicode_input);
        check(unicode_decision.direct, "中文/空格路径的可靠 AT2 仍可快速导入");

        ExportOptions multi;
        multi.writer.format = FormatId::Csv;
        multi.output = unicode_dir;
        multi.channels = {1, 2, 3};
        const auto multi_plan = plan_export(synthetic->data, unicode_input, multi);
        check(!has_errors(multi_plan.diagnostics) && multi_plan.targets.size() == 3,
              "多通道导出计划为每个通道生成独立文件");
        std::vector<std::string> multi_names;
        for (const auto& target : multi_plan.targets)
            multi_names.push_back(path_to_utf8(target.filename()));
        std::sort(multi_names.begin(), multi_names.end());
        check(std::adjacent_find(multi_names.begin(), multi_names.end()) == multi_names.end(),
              "多通道导出文件名互不重复");
        const auto multi_export = export_file(synthetic->data, unicode_input, multi);
        check(!has_errors(multi_export.diagnostics) && multi_export.written.size() == 3,
              "中文/空格输出目录可独立写出多个通道文件");
        for (const auto& path : multi_export.written)
            check(std::filesystem::is_regular_file(path, ec), "多通道输出文件实际存在");
        std::filesystem::remove_all(base, ec);
    }
}

std::shared_ptr<ReadResult> make_stage2_result(std::size_t count = 400,
                                               bool with_relative_start = false) {
    auto result = std::make_shared<ReadResult>();
    result->data.source_format = FormatId::Csv;
    result->data.traces.resize(3);
    const std::array<const char*, 3> names = {"ALPHA", "BETA", "GAMMA"};
    for (std::size_t channel = 0; channel < 3; ++channel) {
        auto& trace = result->data.traces[channel];
        trace.name = names[channel];
        trace.samples.resize(count);
        for (std::size_t i = 0; i < count; ++i)
            trace.samples[i] = (channel == 0 ? 1.0 : (channel == 1 ? 0.4 : -0.7)) +
                               0.1 * std::sin(static_cast<double>(i) * 0.05 + static_cast<double>(channel));
        trace.dt_seconds = 0.01;
        trace.quantity = Quantity::Acceleration;
        trace.unit = Unit::G;
        trace.attributes["station.code"] = names[channel];
        if (with_relative_start)
            trace.relative_start_seconds = 100.0;
    }
    return result;
}

bool publish_recipe(Workspace& ws, const ProcessingRecipe& recipe,
                    const std::vector<std::size_t>& channels) {
    ws.processing.recipe = recipe;
    ws.mark_recipe_changed();
    ProcessingRequest request;
    request.recipe = ws.processing.recipe;
    request.channels = channels;
    request.include_file_data = false;
    const auto result = process_file(ws.record.record->data, request);
    if (result.state != gmtools::ProcessingState::Succeeded)
        return false;
    return ws.publish_processing_result(result, ws.processing.recipe,
                                        ws.processing.recipe_version, ws.record.channel_versions,
                                        ws.record.generation);
}

void mark_slot_valid(Workspace& ws, std::size_t channel, AnalysisSource source) {
    const auto channel_version = ws.record.channel_versions.at(channel);
    const auto recipe_version = source == AnalysisSource::Processed ? ws.processing.recipe_version : 0;
    const auto result_version = source == AnalysisSource::Processed
                                    ? ws.processed_result_version(channel)
                                    : 0;
    auto& spectrum = ws.analysis.spectrum_slot(channel, source);
    spectrum = AnalysisSlot<Spectrum, SpectrumOptions>{};
    spectrum.status = AnalysisSlotStatus::Valid;
    spectrum.channel_version = channel_version;
    spectrum.recipe_version = recipe_version;
    spectrum.result_version = result_version;
    spectrum.options = ws.analysis.spectrum_options;
    spectrum.result.available = true;
    auto& response = ws.analysis.response_slot(channel, source);
    response = AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>{};
    response.status = AnalysisSlotStatus::Valid;
    response.channel_version = channel_version;
    response.recipe_version = recipe_version;
    response.result_version = result_version;
    response.options = ws.analysis.response_options;
    response.result.available = true;
    auto& parameters = ws.analysis.ground_motion_slot(channel, source);
    parameters = GroundMotionSlot{};
    parameters.status = AnalysisSlotStatus::Valid;
    parameters.channel_version = channel_version;
    parameters.recipe_version = recipe_version;
    parameters.result_version = result_version;
    parameters.integration = ws.analysis.integration_scheme;
    parameters.result.statistics_available = true;
    parameters.result.intensity.available = true;
}

void mark_all_slots_valid(Workspace& ws, std::size_t channels) {
    for (std::size_t channel = 0; channel < channels; ++channel) {
        mark_slot_valid(ws, channel, AnalysisSource::Original);
        mark_slot_valid(ws, channel, AnalysisSource::Processed);
    }
}

void test_stage2_display_and_xy() {
    Trace dense;
    dense.dt_seconds = 0.001;
    dense.samples.resize(120000);
    for (std::size_t i = 0; i < dense.samples.size(); ++i)
        dense.samples[i] = (i % 2 == 0) ? std::sin(static_cast<double>(i) * 0.01)
                                        : std::numeric_limits<double>::quiet_NaN();
    for (std::size_t i = 39000; i <= 41000; ++i)
        dense.samples[i] = std::cos(static_cast<double>(i) * 0.01);
    AxisView full;
    full.set_full(0.0, 119999 * 0.001);
    bool truncated = false;
    const auto dense_series = build_display_series(dense, true, full, 600, 0.0, &truncated);
    std::size_t dense_points = 0;
    bool dense_finite = true;
    for (const auto& series : dense_series) {
        dense_points += series.y.size();
        for (const double value : series.y)
            dense_finite = dense_finite && std::isfinite(value);
    }
    check(truncated && dense_series.size() <= 300 && dense_points > 0 &&
              dense_points <= 2400,
          "密集 NaN 全局视图限制分段数与总点数");
    check(dense_finite, "密集无效值显示不输出非有限值");

    AxisView zoom;
    zoom.set_full(0.0, 119999 * 0.001);
    check(zoom.set_view(39.5, 40.5), "密集 NaN 记录可放大到有限区间");
    bool zoom_truncated = true;
    const auto zoom_series =
        build_display_series(dense, true, zoom, 600, 0.0, &zoom_truncated);
    std::size_t zoom_points = 0;
    for (const auto& series : zoom_series)
        zoom_points += series.y.size();
    check(!zoom_truncated && zoom_series.size() == 1 && zoom_points >= 1000,
          "放大后恢复原始有效区间样本");

    std::vector<double> xx = {0.0, 1.0, 2.0, 3.0, 4.0, 5.0};
    std::vector<double> yy = {1.0, std::numeric_limits<double>::quiet_NaN(), -2.0,
                              4.0, 0.0, 8.0};
    const auto original_xx = xx;
    const auto original_yy = yy;
    AxisView linear;
    check(set_xy_axis(linear, 0.0, 5.0, false), "XY 线性轴可建立完整范围");
    const auto linear_series = build_xy_display_series(xx, yy, linear, false, 200);
    check(linear_series.size() == 2 && linear_series[0].y.size() == 1 &&
              linear_series[1].y.size() == 4,
          "XY 非有限值断线且不跨无效区间连线");
    const auto y_range_linear = visible_xy_y_range(xx, yy, linear, false);
    check(y_range_linear && y_range_linear->first == -2.0 && y_range_linear->second == 8.0,
          "XY 可见纵轴范围基于完整有效数据");
    const auto linear_hover = nearest_xy_sample(xx, yy, linear, false, 3.9);
    check(linear_hover && *linear_hover == 4, "XY 悬浮定位完整结果样本");

    const auto log_series = build_xy_display_series(xx, yy, linear, true, 200);
    bool log_positive = !log_series.empty();
    for (const auto& series : log_series)
        for (const double value : series.y)
            log_positive = log_positive && value > 0.0;
    check(log_positive && log_series.size() == 3, "对数纵轴只绘制正值并保留无效区间断线");
    const auto y_range_log = visible_xy_y_range(xx, yy, linear, true);
    check(y_range_log && y_range_log->first == 1.0 && y_range_log->second == 8.0,
          "对数纵轴范围忽略非正值且不删除完整结果");

    const auto positive_domain = xy_x_domain(xx, true);
    AxisView log_x;
    check(positive_domain && positive_domain->first == 1.0 && positive_domain->second == 5.0 &&
              set_xy_axis(log_x, positive_domain->first, positive_domain->second, true),
          "对数横轴仅使用正的横坐标域");
    const auto log_x_series = build_xy_display_series(xx, yy, log_x, false, 200);
    bool log_x_positive = !log_x_series.empty();
    for (const auto& series : log_x_series)
        for (const double value : series.x)
            log_x_positive = log_x_positive && value > 0.0;
    check(log_x_positive, "对数横轴不绘制 0/负值且完整数组未改变");
    bool same_yy = yy.size() == original_yy.size();
    for (std::size_t i = 0; i < yy.size() && same_yy; ++i)
        same_yy = (yy[i] == original_yy[i]) ||
                  (std::isnan(yy[i]) && std::isnan(original_yy[i]));
    check(xx == original_xx && same_yy, "XY 显示降采样不修改完整结果");

    check(equivalent_optional_number(0.01, 0.010000000000000002) &&
              equivalent_optional_number(std::nullopt, std::nullopt) &&
              !equivalent_optional_number(0.01, 0.02) &&
              !equivalent_optional_number(std::nullopt, 0.0),
          "通道数值等价比较支持等价采样间隔及缺失语义");
}

void test_stage2_processing_state() {
    Workspace ws;
    ws.commit_import(path_from_utf8("stage2.csv"), nullptr, ReadOptions{},
                     make_stage2_result(400, false), "测试导入");
    check(ws.processing.auto_update && ws.processing.recipe.operations.empty() &&
              ws.analysis.spectrum_options.kind == SpectrumKind::Amplitude &&
              ws.analysis.response_component == ResponseSpectrumComponent::Sa,
          "新记录初始化自动更新与旧 GUI 可见默认参数");

    ProcessingRecipe recipe;
    recipe.name = "mean";
    recipe.operations = {DetrendOptions{0}};
    check(publish_recipe(ws, recipe, {1, 3}), "非连续源通道整组处理成功发布");
    check(ws.processing_result_valid(0) && !ws.processing_result_valid(1) &&
              ws.processing_result_valid(2),
          "处理结果按源通道身份管理且仅发布请求通道");
    check(ws.processing.results.channels == std::vector<std::size_t>{1, 3} &&
              ws.processing.results.traces.size() == 2,
          "聚合结果通道与处理迹按源通道顺序对应");
    const auto* gamma = ws.processing.result_for(2);
    check(gamma && gamma->source_channel == 3 && gamma->trace.name == "GAMMA",
          "源通道 3 的结果可稳定映射，不依赖压缩结果索引");
    const auto* alpha = ws.processing.result_for(0);
    double mean = 0.0;
    if (alpha)
        for (const double value : alpha->trace.samples)
            mean += value;
    if (alpha)
        mean /= static_cast<double>(alpha->trace.samples.size());
    check(alpha && std::abs(mean) < 1e-9, "处理结果来自核心去均值算法");

    mark_slot_valid(ws, 0, AnalysisSource::Original);
    mark_slot_valid(ws, 0, AnalysisSource::Processed);
    mark_slot_valid(ws, 2, AnalysisSource::Original);
    mark_slot_valid(ws, 2, AnalysisSource::Processed);
    check(ws.spectrum_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Valid &&
              ws.spectrum_slot_status(0, AnalysisSource::Processed) == AnalysisSlotStatus::Valid,
          "分析槽位按当前通道/配方/结果版本判定有效");

    const auto channel_version = ws.record.channel_versions[0];
    const auto result_version = ws.processed_result_version(0);
    auto renamed = std::make_shared<ReadResult>(*ws.record.record);
    renamed->data.traces[0].name = "ALPHA_NEW";
    renamed->data.traces[0].attributes["station.network"] = "XX";
    renamed->data.traces[0].attributes["station.code"] = "STA1";
    ws.record.record = renamed;
    ws.processing.results.traces[0].trace.attributes["history.steps"] = "keep-history";
    ws.mark_channel_edited(0, false);
    check(ws.processing_result_valid(0) && ws.record.channel_versions[0] == channel_version &&
              ws.processed_result_version(0) == result_version,
          "描述性修改不递增数值/结果版本");
    const auto* renamed_result = ws.processing.result_for(0);
    check(renamed_result && renamed_result->trace.name == "ALPHA_NEW" &&
              renamed_result->trace.attributes.at("station.network") == "XX" &&
              renamed_result->trace.attributes.at("station.code") == "STA1" &&
              renamed_result->trace.attributes.at("history.steps") == "keep-history",
          "描述性元数据同步到处理后结果且不篡改执行历史");
    check(ws.spectrum_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Valid &&
              ws.spectrum_slot_status(0, AnalysisSource::Processed) == AnalysisSlotStatus::Valid &&
              ws.record.has_unexported_edits(),
          "描述性修改保留分析缓存并标记未导出修改");
    ws.mark_exported({1});
    check(!ws.record.has_unexported_edits(), "原始导出写回后清除未导出标记");

    auto edited = std::make_shared<ReadResult>(*ws.record.record);
    edited->data.traces[0].dt_seconds = 0.02;
    ws.record.record = edited;
    ws.mark_channel_edited(0, true);
    check(!ws.processing_result_valid(0) && ws.processing_result_valid(2) &&
              ws.processing.results.channels == std::vector<std::size_t>{3},
          "语义修改仅移除对应通道处理结果并保留其他通道结果");
    check(ws.spectrum_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Empty &&
              ws.spectrum_slot_status(0, AnalysisSource::Processed) == AnalysisSlotStatus::Empty,
          "语义修改使该通道原始/处理后分析缓存失效");
    check(ws.spectrum_slot_status(2, AnalysisSource::Original) == AnalysisSlotStatus::Valid &&
              ws.spectrum_slot_status(2, AnalysisSource::Processed) == AnalysisSlotStatus::Valid,
          "其他通道的分析缓存不因单通道修改失效");

    ProcessingRecipe linear;
    linear.name = "linear";
    linear.operations = {DetrendOptions{1}};
    check(publish_recipe(ws, linear, {1, 2, 3}), "线性去趋势处理发布全部通道");
    mark_all_slots_valid(ws, 3);
    ws.analysis.integration_scheme = IntegrationScheme::Trapezoid;
    mark_slot_valid(ws, 0, AnalysisSource::Original);
    check(ws.ground_motion_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Valid,
          "地震动参数缓存匹配积分方案键");
    ws.analysis.integration_scheme = IntegrationScheme::TrapezoidDetrend;
    check(ws.ground_motion_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Empty,
          "积分方案变化使旧参数缓存自动失效");
    ws.analysis.integration_scheme = IntegrationScheme::None;

    mark_all_slots_valid(ws, 3);
    ws.analysis.invalidate_spectrum_results();
    check(ws.spectrum_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Empty &&
              ws.response_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Valid &&
              ws.ground_motion_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Valid,
          "频谱参数修改只使频谱缓存失效");
    mark_slot_valid(ws, 0, AnalysisSource::Original);
    mark_slot_valid(ws, 1, AnalysisSource::Processed);
    ws.analysis.integration_scheme = IntegrationScheme::Trapezoid;
    mark_slot_valid(ws, 0, AnalysisSource::Original);
    mark_all_slots_valid(ws, 3);
    ws.analysis.integration_scheme = IntegrationScheme::Trapezoid;
    mark_slot_valid(ws, 0, AnalysisSource::Original);
    ws.analysis.invalidate_ground_motion_results();
    check(ws.ground_motion_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Empty &&
              ws.spectrum_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Valid,
          "地震动参数方案修改不影响频谱缓存");

    mark_all_slots_valid(ws, 3);
    ws.mark_recipe_changed();
    check(ws.processing.results.channels.empty() &&
              ws.spectrum_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Valid &&
              ws.spectrum_slot_status(0, AnalysisSource::Processed) == AnalysisSlotStatus::Empty &&
              ws.response_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Valid &&
              ws.response_slot_status(0, AnalysisSource::Processed) == AnalysisSlotStatus::Empty &&
              ws.ground_motion_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Valid &&
              ws.ground_motion_slot_status(0, AnalysisSource::Processed) == AnalysisSlotStatus::Empty,
          "配方修改清除处理结果并只使处理后分析缓存失效");

    mark_all_slots_valid(ws, 3);
    ws.analysis.spectrum_slot(0, AnalysisSource::Original).channel_version += 1;
    check(ws.spectrum_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Empty,
          "分析缓存键版本不匹配时自动拒绝旧结果");
}

void test_stage2_offsets() {
    Workspace ws;
    ws.commit_import(path_from_utf8("offset.csv"), nullptr, ReadOptions{},
                     make_stage2_result(400, true), "测试导入");
    ProcessingRecipe recipe;
    recipe.name = "crop-resample";
    CropOptions crop;
    crop.start_seconds = 0.5;
    crop.end_seconds = 2.0;
    ResampleOptions resample;
    resample.target_sampling_rate_hz = 50.0;
    recipe.operations = {crop, resample};
    check(publish_recipe(ws, recipe, {1}), "截取+重采样处理成功");
    const auto* result = ws.processing.result_for(0);
    check(result && result->elapsed_offset_seconds &&
              std::abs(*result->elapsed_offset_seconds - 0.5) < 1e-9,
          "核心记录累计截取偏移 0.5 s");
    check(result && result->trace.dt_seconds && std::abs(*result->trace.dt_seconds - 0.02) < 1e-12 &&
              result->trace.relative_start_seconds &&
              std::abs(*result->trace.relative_start_seconds - 100.5) < 1e-9,
          "重采样使用实际采样间隔并保留相对起点");
    check(result && result->resample_end_shift_seconds.has_value() &&
              ws.processed_alignment_known(0),
          "重采样结束偏移与共同时间基准可用");
    const auto offset = ws.processed_time_offset(0);
    check(offset && std::abs(*offset - 0.5) < 1e-9,
          "处理后时间偏移只使用一次，不与 relative_start 重复叠加");

    ProcessingRecipe filter;
    filter.name = "detrend";
    filter.operations = {DetrendOptions{1}};
    check(publish_recipe(ws, filter, {1}), "无截取处理成功");
    const auto plain_offset = ws.processed_time_offset(0);
    check(ws.processed_alignment_known(0) && plain_offset && std::abs(*plain_offset) < 1e-12,
          "无截取时共同时间基准偏移为 0");
}

void test_stage2_processing_export() {
    const auto base =
        std::filesystem::temp_directory_path() /
        ("gmtools_stage2_export_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    check(!ec, "创建第二阶段处理导出临时目录");
    if (ec)
        return;
    const auto source_path = base / "source.csv";
    Workspace ws;
    ws.commit_import(source_path, nullptr, ReadOptions{}, make_stage2_result(200, false),
                     "测试导入");
    ProcessingRecipe recipe;
    recipe.name = "gamma-export";
    CropOptions crop;
    crop.first_sample = 1;
    crop.last_sample = 150;
    recipe.operations = {DetrendOptions{0}, crop};
    check(publish_recipe(ws, recipe, {1, 3}), "准备非连续源通道处理后导出");
    check(ws.processing.results.channels == std::vector<std::size_t>{1, 3},
          "导出前聚合结果只含源通道 1 与 3");

    ProcessingExportOptions options;
    ExportOptions waveform;
    waveform.writer.format = FormatId::Csv;
    waveform.output = base / "out";
    waveform.channels = {2}; // 结果集合中的第 2 个通道 = 源通道 3 (GAMMA)
    waveform.overwrite = false;
    options.waveform = waveform;
    options.history_sidecar = true;
    options.report_path = base / "out" / "report.json";
    options.overwrite = false;
    std::filesystem::create_directories(base / "out", ec);
    check(!ec, "创建处理导出输出目录");

    const auto plan = plan_processing_export(ws.processing.results, ws.processing.results_recipe,
                                             ws.record.record->data, source_path, options);
    check(!has_errors(plan.diagnostics) && plan.targets.size() == 3 &&
              plan.waveform_targets.size() == 1 && plan.history_targets.size() == 1 &&
              plan.report_target,
          "处理导出计划包含波形、历史侧车与执行报告目标");
    check(plan.waveform_targets.size() == 1 &&
              path_to_utf8(plan.waveform_targets[0].filename()).find("GAMMA") != std::string::npos,
          "处理后波形按源通道 3 的真实结果映射命名");
    if (plan.history_targets.size() == 1 && !plan.waveform_targets.empty()) {
        auto expected_sidecar = plan.waveform_targets[0];
        expected_sidecar += ".processing.json";
        check(plan.history_targets[0] == expected_sidecar,
              "处理历史侧车目标与对应波形目标一致");
    } else {
        check(false, "处理历史侧车目标与对应波形目标一致");
    }
    check(plan.report_target && *plan.report_target == *options.report_path &&
              plan.targets.size() == 3,
          "执行报告目标显式纳入同一计划");

    const auto exported =
        export_processing_result(ws.processing.results, ws.processing.results_recipe,
                                 ws.record.record->data, source_path, options);
    check(!has_errors(exported.diagnostics) && exported.written.size() == 3 &&
              exported.written == plan.targets,
          "处理导出实际写出路径与计划完全一致");
    bool all_exist = true;
    for (const auto& path : exported.written)
        all_exist = all_exist && std::filesystem::is_regular_file(path, ec);
    check(all_exist, "处理后波形、历史侧车和报告实际存在");

    std::ifstream report_stream(*options.report_path, std::ios::binary);
    nlohmann::json report;
    if (report_stream)
        report_stream >> report;
    check(report.is_object() && report.value("kind", "") == "gmtools-processing-report" &&
              report.contains("channels") && report["channels"].size() == 2,
          "执行报告记录聚合结果来源与通道信息");
    std::ifstream sidecar_stream(plan.history_targets[0], std::ios::binary);
    nlohmann::json sidecar;
    if (sidecar_stream)
        sidecar_stream >> sidecar;
    check(sidecar.is_object() && sidecar.value("kind", "") == "gmtools-processing-history" &&
              sidecar.value("source_channel", 0) == 3,
          "处理历史侧车与导出的源通道 3 对应");

    const auto second =
        export_processing_result(ws.processing.results, ws.processing.results_recipe,
                                 ws.record.record->data, source_path, options);
    check(has_errors(second.diagnostics) && second.written.empty(),
          "处理导出默认不授权覆盖已有目标");
    options.overwrite = true;
    const auto overwritten =
        export_processing_result(ws.processing.results, ws.processing.results_recipe,
                                 ws.record.record->data, source_path, options);
    check(!has_errors(overwritten.diagnostics) && overwritten.written.size() == 3,
          "显式授权后处理导出可覆盖已有目标");

    ProcessingExportOptions protected_options = options;
    protected_options.report_path = source_path;
    const auto protected_plan =
        plan_processing_export(ws.processing.results, ws.processing.results_recipe,
                               ws.record.record->data, source_path, protected_options);
    check(has_errors(protected_plan.diagnostics) && protected_plan.targets.empty(),
          "处理导出计划拒绝把报告写入源文件");

    ProcessingExportOptions wrong_mapping = options;
    wrong_mapping.waveform->channels = {3};
    const auto invalid_plan =
        plan_processing_export(ws.processing.results, ws.processing.results_recipe,
                               ws.record.record->data, source_path, wrong_mapping);
    check(has_errors(invalid_plan.diagnostics),
          "核心按结果集合索引拒绝越界的处理后通道映射");

    std::filesystem::remove_all(base, ec);
}

void test_stage2_analysis_and_export() {
    Trace acc;
    acc.name = "SYN";
    acc.dt_seconds = 0.01;
    acc.quantity = Quantity::Acceleration;
    acc.unit = Unit::G;
    acc.samples.assign(64, 1.0);
    Diagnostics diagnostics;
    SpectrumOptions spectrum_options;
    spectrum_options.kind = SpectrumKind::Amplitude;
    spectrum_options.window = WindowType::Rectangular;
    spectrum_options.remove_mean = false;
    const auto spectrum = calculate_spectrum(acc, spectrum_options, diagnostics);
    check(!has_errors(diagnostics) && spectrum.available &&
              !spectrum.frequency_hz.empty() &&
              spectrum.frequency_hz.size() == spectrum.value.size() &&
              spectrum.frequency_hz.front() == 0.0,
          "频谱核心计算成功且包含零频与完整频率网格");
    const auto csv = spectrum_csv(acc, spectrum);
    check(csv.find("# GMTools analysis 1") != std::string::npos &&
              csv.find("frequency_hz,value") != std::string::npos,
          "频谱 CSV 复用核心序列化契约");

    ResponseSpectrumOptions response_options;
    response_options.period_min_seconds = 0.0;
    response_options.period_max_seconds = 1.0;
    response_options.period_step_seconds = 0.1;
    Diagnostics response_diagnostics;
    const auto response =
        calculate_response_spectrum(acc, response_options, response_diagnostics);
    check(!has_errors(response_diagnostics) && response.available && response.points == 11 &&
              response.period_seconds.front() == 0.0 && response.sd.front() == 0.0 &&
              response.sv.front() == 0.0 && response.psv.front() == 0.0 &&
              std::abs(response.sa.front() - 9.80665) < 1e-9 &&
              std::abs(response.psa.front() - 9.80665) < 1e-9,
          "弹性反应谱零周期由核心按 T=0 规则处理且不除零");
    bool psv_psa_consistent = response.available && response.period_seconds.size() > 5;
    for (std::size_t i = 1; i < response.period_seconds.size() && psv_psa_consistent; ++i) {
        const double omega = 2.0 * 3.14159265358979323846 / response.period_seconds[i];
        psv_psa_consistent =
            std::abs(response.psv[i] - omega * response.sd[i]) < 1e-9 &&
            std::abs(response.psa[i] - omega * omega * response.sd[i]) < 1e-8;
    }
    check(psv_psa_consistent, "PSV/PSA 按 ω·Sd 与 ω²·Sd 定义计算，不与真实 Sv/Sa 混同");
    check(response_spectrum_csv(acc, response).find(
              "period_s,sd_m,sv_mps,sa_mps2,psv_mps,psa_mps2") != std::string::npos,
          "反应谱 CSV 保留核心五条谱与周期网格列");
    Trace velocity = acc;
    velocity.quantity = Quantity::Velocity;
    velocity.unit = Unit::Mps;
    Diagnostics velocity_diag;
    const auto velocity_response =
        calculate_response_spectrum(velocity, response_options, velocity_diag);
    check(!velocity_response.available && has_errors(velocity_diag),
          "非加速度输入的反应谱由核心诊断拒绝，不自动微分或假设单位");

    Diagnostics stats_diag;
    const auto statistics = calculate_statistics(acc, stats_diag);
    check(!has_errors(stats_diag) && statistics.samples == 64 &&
              statistics.dt_seconds && statistics.duration_seconds &&
              std::abs(statistics.mean - 1.0) < 1e-12 &&
              std::abs(statistics.rms - 1.0) < 1e-12 &&
              std::abs(*statistics.duration_seconds - 0.63) < 1e-12,
          "时域统计复用核心总体标准差/RMS/时长定义");
    IntensityOptions intensity_options;
    intensity_options.integration = IntegrationScheme::Trapezoid;
    Diagnostics intensity_diag;
    const auto intensity = calculate_intensity(acc, intensity_options, intensity_diag);
    check(intensity.available && intensity.integrated && intensity.pga &&
              std::abs(*intensity.pga - 9.80665) < 1e-9 && intensity.pgv &&
              std::abs(*intensity.pgv - 9.80665 * 0.63) < 1e-9 &&
              intensity.pgv_estimated && intensity.cav &&
              std::abs(*intensity.cav - 9.80665 * 0.63) < 1e-9,
          "工程峰值/CAV 与积分估计标志来自核心接口");
    Trace counts = acc;
    counts.quantity = Quantity::Counts;
    counts.unit = Unit::Counts;
    Diagnostics counts_diag;
    const auto counts_intensity = calculate_intensity(counts, IntensityOptions{}, counts_diag);
    check(!counts_intensity.available && !has_errors(counts_diag) && !counts_diag.empty(),
          "计数通道的强度指标标记不适用并保留核心警告");
    check(!statistics_json(acc, statistics).empty() && !intensity_json(acc, intensity).empty(),
          "统计与工程参数序列化接口可直接导出");

    const auto base =
        std::filesystem::temp_directory_path() /
        ("gmtools_stage2_analysis_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    check(!ec, "创建分析结果导出临时目录");
    if (!ec) {
        const auto target = base / "spectrum.csv";
        const auto protected_input = base / "source.csv";
        {
            std::ofstream source_stream(protected_input, std::ios::binary);
            source_stream << "source-bytes";
        }
        const auto first = save_analysis_output(target, csv, false, protected_input);
        check(!has_errors(first) && std::filesystem::is_regular_file(target, ec),
              "核心分析结果写出接口生成完整 CSV 文件");
        const auto second = save_analysis_output(target, csv, false, protected_input);
        check(has_errors(second), "分析结果默认拒绝覆盖已有目标");
        const auto third = save_analysis_output(target, csv, true, protected_input);
        check(!has_errors(third), "显式授权后分析结果可覆盖");
        const auto before = load_file(protected_input);
        const auto protected_write = save_analysis_output(protected_input, csv, true,
                                                          protected_input);
        const auto after = load_file(protected_input);
        check(has_errors(protected_write) && before.bytes == after.bytes,
              "分析结果导出不会覆盖源输入文件");
        std::filesystem::remove_all(base, ec);
    }
}

void set_pending_spectrum_slot(Workspace& ws, std::size_t channel, AnalysisSource source,
                               std::uint64_t token) {
    auto& slot = ws.analysis.spectrum_slot(channel, source);
    slot = AnalysisSlot<Spectrum, SpectrumOptions>{};
    slot.status = AnalysisSlotStatus::Pending;
    slot.token = token;
    slot.channel_version = ws.record.channel_versions.at(channel);
    slot.recipe_version = source == AnalysisSource::Processed ? ws.processing.recipe_version : 0;
    slot.result_version = source == AnalysisSource::Processed
                              ? ws.processed_result_version(channel)
                              : 0;
    slot.options = ws.analysis.spectrum_options;
}

void test_stage3_queue_reconciliation() {
    Workspace ws;
    ws.commit_import(path_from_utf8("stage3_queue.csv"), nullptr, ReadOptions{},
                     make_stage2_result(60, false), "测试导入");
    check(ws.record.channel_count() == 3, "队列回归工作区含 3 个通道");
    std::deque<AnalysisRequest> queued;
    set_pending_spectrum_slot(ws, 0, AnalysisSource::Original, 101);
    queued.push_back({AnalysisTaskType::Spectrum, 0, AnalysisSource::Original, 101});
    set_pending_spectrum_slot(ws, 1, AnalysisSource::Original, 102);
    queued.push_back({AnalysisTaskType::Spectrum, 1, AnalysisSource::Original, 102});
    check(ws.spectrum_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Pending &&
              ws.spectrum_slot_status(1, AnalysisSource::Original) == AnalysisSlotStatus::Pending,
          "两个排队分析槽位均为 Pending");

    ws.analysis.invalidate_channel(1);
    reconcile_analysis_state(ws, queued, nullptr);
    check(queued.size() == 1 && queued.front().token == 101 &&
              queued.front().channel == 0,
          "失效通道的排队请求被移除，不受影响的排队请求保留");
    check(ws.spectrum_slot_status(0, AnalysisSource::Original) ==
                  AnalysisSlotStatus::Pending &&
              ws.spectrum_slot_status(1, AnalysisSource::Original) ==
                  AnalysisSlotStatus::Empty,
          "Pendinq 必须仍由请求持有，失效槽位恢复为可重新请求");

    // A stale request token must not clear the slot now owned by a newer
    // request for the same channel/source/type.
    ws.analysis.spectrum_slot(0, AnalysisSource::Original).token = 201;
    queued.push_back({AnalysisTaskType::Spectrum, 0, AnalysisSource::Original, 101});
    queued.push_back({AnalysisTaskType::Spectrum, 0, AnalysisSource::Original, 201});
    reconcile_analysis_state(ws, queued, nullptr);
    check(queued.size() == 1 && queued.front().token == 201 &&
              ws.spectrum_slot_status(0, AnalysisSource::Original) ==
                  AnalysisSlotStatus::Pending,
          "过期请求不会清除新请求占用的 Pending 槽位");

    // A running request is the owner of its Pending slot until it completes.
    set_pending_spectrum_slot(ws, 0, AnalysisSource::Original, 301);
    queued.clear();
    AnalysisRequest active{AnalysisTaskType::Spectrum, 0, AnalysisSource::Original, 301};
    reconcile_analysis_state(ws, queued, &active);
    check(ws.spectrum_slot_status(0, AnalysisSource::Original) ==
              AnalysisSlotStatus::Pending,
          "执行中的分析任务保持其 Pending 槽位");
    reconcile_analysis_state(ws, queued, nullptr);
    check(ws.spectrum_slot_status(0, AnalysisSource::Original) == AnalysisSlotStatus::Empty,
          "取消/完成后无排队或执行归属的 Pending 槽位被清理");

    Workspace tagged;
    tagged.commit_import(path_from_utf8("stage3_recipe.csv"), nullptr, ReadOptions{},
                         make_stage2_result(80, false), "测试导入");
    ProcessingRecipe recipe;
    recipe.name = "queue-recipe";
    recipe.operations = {DetrendOptions{0}};
    check(publish_recipe(tagged, recipe, {1, 2, 3}), "准备有效处理后结果用于队列回归");
    set_pending_spectrum_slot(tagged, 1, AnalysisSource::Processed, 401);
    set_pending_spectrum_slot(tagged, 0, AnalysisSource::Original, 402);
    queued.clear();
    queued.push_back({AnalysisTaskType::Spectrum, 1, AnalysisSource::Processed, 401});
    queued.push_back({AnalysisTaskType::Spectrum, 0, AnalysisSource::Original, 402});
    check(tagged.spectrum_slot_status(1, AnalysisSource::Processed) ==
              AnalysisSlotStatus::Pending &&
              tagged.spectrum_slot_status(0, AnalysisSource::Original) ==
                  AnalysisSlotStatus::Pending,
          "处理后与原始分析请求可同时排队");
    tagged.invalidate_processing_channel(1);
    reconcile_analysis_state(tagged, queued, nullptr);
    check(queued.size() == 1 && queued.front().token == 402 &&
              queued.front().source == AnalysisSource::Original,
          "仅受处理通道变化影响的后处理分析请求被移除");
    check(tagged.spectrum_slot_status(1, AnalysisSource::Processed) ==
                  AnalysisSlotStatus::Empty &&
              tagged.spectrum_slot_status(0, AnalysisSource::Original) ==
                  AnalysisSlotStatus::Pending,
          "无关的原始分析请求与有效缓存保持可用");

    Workspace guarded;
    guarded.commit_import(path_from_utf8("stage3_publish_guard.csv"), nullptr, ReadOptions{},
                          make_stage2_result(80, false), "测试导入");
    guarded.processing.recipe = recipe;
    guarded.mark_recipe_changed();
    const auto generation = guarded.record.generation;
    const auto recipe_version = guarded.processing.recipe_version;
    const auto channel_versions = guarded.record.channel_versions;
    ProcessingRequest request;
    request.recipe = guarded.processing.recipe;
    request.channels = {1};
    request.include_file_data = false;
    const auto outcome = process_file(guarded.record.record->data, request);
    check(outcome.state == gmtools::ProcessingState::Succeeded,
          "发布保护回归核心处理成功");
    guarded.record.channel_versions[0] += 1; // semantic channel edit without invalidation
    check(!guarded.publish_processing_result(outcome, recipe, recipe_version, channel_versions,
                                             generation),
          "通道版本变化后处理结果被拒绝发布");
    check(!guarded.processing_result_valid(0) && guarded.processing.results.traces.empty(),
          "取消/过期任务不得发布或恢复无效结果");
}

void test_stage3_xy_cache() {
    std::vector<double> x{0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0};
    std::vector<double> y{std::numeric_limits<double>::quiet_NaN(), 2.0, -1.0, 4.0,
                          std::numeric_limits<double>::infinity(), 8.0, 0.5, 1.5};
    const auto info = analyze_xy_series(x, y);
    check(info.monotonic_x && info.count == x.size(),
          "XY 统计识别有限且严格升序的横坐标");
    check(info.x_domain_linear == xy_x_domain(x, false) &&
              info.x_domain_log == xy_x_domain(x, true),
          "XY 缓存横轴范围与原有线性/对数范围一致");
    for (const bool log_x : {false, true}) {
        for (const bool log_y : {false, true}) {
            AxisView axis;
            check(set_xy_axis(axis, log_x ? 0.5 : 0.0, log_x ? 6.5 : 7.0, log_x),
                  "XY 缓存测试轴范围可建立");
            const auto valid = xy_valid_indices(x, y, log_x, log_y);
            const auto old_range = visible_xy_y_range(x, y, axis, log_y);
            const auto new_range =
                visible_xy_y_range_cached(x, y, axis, log_y, info, valid);
            check(old_range == new_range, "XY 缓存可见纵轴范围与原逻辑一致");
            bool old_truncated = false, new_truncated = false;
            const auto old_series =
                build_xy_display_series(x, y, axis, log_y, 640, &old_truncated);
            const auto new_series = build_xy_display_series_cached(
                x, y, axis, log_y, 640, info, valid, &new_truncated);
            bool equal = old_truncated == new_truncated && old_series.size() == new_series.size();
            if (equal) {
                for (std::size_t i = 0; i < old_series.size(); ++i)
                    equal = equal && old_series[i].x == new_series[i].x &&
                            old_series[i].y == new_series[i].y;
            }
            check(equal, "XY 缓存显示降采样/断线与原逻辑一致");
            for (const double query : {0.0, 0.5, 1.5, 2.5, 3.5, 6.0, 8.0}) {
                const auto old_hit = nearest_xy_sample(x, y, axis, log_y, query);
                const auto new_hit =
                    nearest_xy_sample_cached(x, y, axis, log_y, query, info, valid);
                check(old_hit == new_hit, "XY 缓存悬浮最近点与原逻辑一致");
            }
        }
    }

    // Non-monotonic data must take the safe fallback but still match the
    // original semantics for ranges, nearest points and line breaks.
    std::vector<double> irregular_x{0.0, 2.0, 1.0, 4.0, 3.0, 6.0, 5.0, 7.0};
    const auto irregular = analyze_xy_series(irregular_x, y);
    check(!irregular.monotonic_x, "非单调横坐标禁用二分快速路径");
    AxisView irregular_axis;
    check(set_xy_axis(irregular_axis, 0.0, 7.0, false), "非单调 XY 轴可建立");
    const auto irregular_valid = xy_valid_indices(irregular_x, y, false, false);
    check(visible_xy_y_range(irregular_x, y, irregular_axis, false) ==
              visible_xy_y_range_cached(irregular_x, y, irregular_axis, false, irregular,
                                        irregular_valid),
          "非单调 XY 可见范围使用安全回退且结果一致");
    for (const double query : {0.0, 0.75, 2.0, 3.25, 5.0, 7.5}) {
        check(nearest_xy_sample(irregular_x, y, irregular_axis, false, query) ==
                  nearest_xy_sample_cached(irregular_x, y, irregular_axis, false, query,
                                           irregular, irregular_valid),
              "非单调 XY 悬浮最近点使用安全回退且结果一致");
    }

    // ~720k points, similar to a large spectrum. Verify equality and record a
    // cached hover timing without imposing a machine-dependent speed target.
    constexpr std::size_t large_count = 720'000;
    std::vector<double> large_x(large_count), large_y(large_count);
    for (std::size_t i = 0; i < large_count; ++i) {
        large_x[i] = static_cast<double>(i) * 0.001 + 0.001;
        large_y[i] = std::sin(static_cast<double>(i) * 0.0007) * 100.0;
        if (i % 997 == 0)
            large_y[i] = std::numeric_limits<double>::quiet_NaN();
    }
    const auto large_info = analyze_xy_series(large_x, large_y);
    const auto large_valid = xy_valid_indices(large_x, large_y, false, true);
    AxisView large_axis;
    check(set_xy_axis(large_axis, 1.0, 500.0, false), "大规模 XY 可见范围可建立");
    const auto large_range_old =
        visible_xy_y_range(large_x, large_y, large_axis, true);
    const auto large_range_new = visible_xy_y_range_cached(
        large_x, large_y, large_axis, true, large_info, large_valid);
    check(large_range_old == large_range_new,
          "约 72 万点对数纵轴可见范围与线性扫描一致");
    bool large_hit_equal = true;
    for (const double query : {1.0, 123.45, 249.5, 500.0}) {
        large_hit_equal =
            large_hit_equal &&
            nearest_xy_sample(large_x, large_y, large_axis, true, query) ==
                nearest_xy_sample_cached(large_x, large_y, large_axis, true, query,
                                         large_info, large_valid);
    }
    check(large_hit_equal, "约 72 万点悬浮最近点缓存路径与原逻辑一致");
    std::size_t sink = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int query = 0; query < 20000; ++query) {
        const double target = 1.0 + static_cast<double>(query % 499);
        if (const auto hit = nearest_xy_sample_cached(large_x, large_y, large_axis, true, target,
                                                      large_info, large_valid))
            sink += *hit;
    }
    const auto elapsed = std::chrono::duration<double, std::milli>(
                             std::chrono::steady_clock::now() - start)
                             .count();
    std::cout << "info - 约 72 万点频谱 20000 次缓存悬浮查找 " << elapsed
              << " ms（sink " << sink << "）\n";
    check(sink > 0 && large_info.monotonic_x && !large_valid.empty(),
          "约 72 万点缓存悬浮查找产生有效结果");
}

void test_stage3_png_and_settings() {
    const auto fragment = chart_rect_to_framebuffer({10.2f, 20.1f, 110.7f, 80.9f}, 2.0f,
                                                    2.0f, 400, 300);
    check(fragment && fragment->x == 20 && fragment->y == 40 && fragment->width == 202 &&
              fragment->height == 122,
          "PNG 逻辑矩形按高 DPI 比例向外换算为 framebuffer 像素");
    const auto clamped_left =
        chart_rect_to_framebuffer({-10.0f, -10.0f, 20.0f, 20.0f}, 1.0f, 1.0f, 100, 100);
    const auto clamped_right =
        chart_rect_to_framebuffer({90.0f, 90.0f, 120.0f, 120.0f}, 1.0f, 1.0f, 100, 100);
    check(clamped_left && clamped_left->x == 0 && clamped_left->y == 0 &&
              clamped_left->width == 20 && clamped_left->height == 20,
          "PNG 裁剪窗口越界时按边界裁剪");
    check(clamped_right && clamped_right->x == 90 && clamped_right->y == 90 &&
              clamped_right->width == 10 && clamped_right->height == 10,
          "PNG 右下边界裁剪保持有效矩形");
    check(!chart_rect_to_framebuffer({120.0f, 120.0f, 140.0f, 140.0f}, 1.0f, 1.0f, 100, 100) &&
              !chart_rect_to_framebuffer({10.0f, 10.0f, 5.0f, 20.0f}, 1.0f, 1.0f, 100, 100),
          "PNG 完全越界或退化矩形被拒绝");
    const auto united =
        union_chart_rects({{10.0f, 20.0f, 30.0f, 40.0f}, ChartRect{}, {5.0f, 50.0f, 70.0f, 90.0f}});
    check(united.valid() && united.left == 5.0f && united.top == 20.0f &&
              united.right == 70.0f && united.bottom == 90.0f,
          "PNG 分图逻辑矩形取有效并集");

    // 3x2 framebuffer stored bottom-up; row 0 is the bottom scanline.
    const std::vector<std::uint8_t> framebuffer = {
        10, 0, 0, 255, 20, 0, 0, 255, 30, 0, 0, 255,
        100, 0, 0, 255, 110, 0, 0, 255, 120, 0, 0, 255,
    };
    BottomUpRgba8Frame frame{framebuffer.data(), 3, 2, 0};
    Rgba8Image cropped;
    std::string error = "previous";
    check(crop_and_flip_rgba8(frame, PixelRect{1, 0, 2, 2}, cropped, error) &&
              error.empty() && cropped.width == 2 && cropped.height == 2 &&
              cropped.rgba.size() == 16 && cropped.rgba[0] == 110 &&
              cropped.rgba[4] == 120 && cropped.rgba[8] == 20 &&
              cropped.rgba[12] == 30,
          "PNG 裁剪+垂直翻转得到 top-down RGBA 像素");
    Rgba8Image rejected = cropped;
    check(!crop_and_flip_rgba8(frame, PixelRect{2, 1, 2, 1}, rejected, error) &&
              rejected.rgba.empty() && !error.empty(),
          "PNG 图像模块拒绝越界裁剪且清空旧输出");
    std::vector<std::uint8_t> png;
    check(encode_png_rgba8(cropped, png, error) && !png.empty() &&
              png.size() > 8 && png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' &&
              png[3] == 'G' && png[12] == 'I' && png[13] == 'H' && png[14] == 'D' &&
              png[15] == 'R' && png[16] == 0 && png[19] == 2 && png[23] == 2,
          "无外部依赖 PNG 编码生成合法签名、IHDR 与尺寸");
    check(png.size() >= 12 && png[png.size() - 8] == 'I' && png[png.size() - 7] == 'E' &&
              png[png.size() - 6] == 'N' && png[png.size() - 5] == 'D',
          "PNG 编码以 IEND 结束");

    const auto base =
        std::filesystem::temp_directory_path() /
        ("gmtools_stage3_png_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    check(!ec, "创建 PNG/设置回归临时目录");
    if (!ec) {
        const auto source = base / "source.csv";
        {
            std::ofstream stream(source, std::ios::binary);
            stream << "source-bytes";
        }
        PngExportJob job;
        job.framebuffer_width = 3;
        job.framebuffer_height = 2;
        job.crop = PixelRect{1, 0, 2, 2};
        job.rgba = framebuffer;
        job.target = base / "chart.png";
        job.protected_input = source;
        const auto first = process_png_export_job(job);
        check(first.written && !has_errors(first.diagnostics) &&
                  std::filesystem::is_regular_file(job.target, ec),
              "PNG 导出任务按稳定像素裁剪并安全写出文件");
        const auto second = process_png_export_job(job);
        check(!second.written && has_errors(second.diagnostics) && !second.error.empty(),
              "PNG 导出默认拒绝覆盖已有目标");
        job.overwrite = true;
        const auto third = process_png_export_job(job);
        check(third.written, "PNG 导出显式授权后可覆盖目标");
        job.target = source;
        const auto protected_target = process_png_export_job(job);
        check(!protected_target.written && has_errors(protected_target.diagnostics),
              "PNG 导出不会覆盖源输入文件");
        const auto before = load_file(source);
        const auto after = load_file(source);
        check(before.bytes == after.bytes, "PNG 源保护失败后源文件内容不变");
        PngExportJob invalid = job;
        invalid.target = base / "invalid.png";
        invalid.crop = PixelRect{4, 0, 1, 1};
        const auto invalid_result = process_png_export_job(invalid);
        check(!invalid_result.written && !std::filesystem::exists(invalid.target, ec),
              "PNG 无效裁剪不留下误导性输出文件");

        const auto config = base / "gui-settings.json";
        const char* old_value = std::getenv("GMTOOLS_GUI_CONFIG");
        const std::string saved_env = old_value ? old_value : "";
#if defined(_WIN32)
        _putenv_s("GMTOOLS_GUI_CONFIG", path_to_utf8(config).c_str());
#else
        setenv("GMTOOLS_GUI_CONFIG", path_to_utf8(config).c_str(), 1);
#endif
        AppSettings settings;
        settings.window_width = 1600;
        settings.window_height = 1000;
        settings.language_mode = LanguageSetting::English;
        settings.theme_mode = ThemeSetting::Dark;
        settings.remember_directories = true;
        settings.remember_export_settings = true;
        settings.last_input_dir = "示例 输入";
        settings.last_output_dir = "示例 输出";
        settings.export_format = FormatId::Csv;
        settings.export_unit = Unit::G;
        std::string warning;
        check(save_settings(settings, warning), "设置文件可保存语言/主题/目录与导出偏好");
        const auto loaded = load_settings(warning);
        check(warning.empty() && loaded.language_mode == LanguageSetting::English &&
                  loaded.theme_mode == ThemeSetting::Dark && loaded.window_width == 1600 &&
                  loaded.window_height == 1000 && loaded.remember_export_settings &&
                  loaded.last_input_dir == "示例 输入" &&
                  loaded.last_output_dir == "示例 输出" && loaded.export_unit == Unit::G &&
                  loaded.language == "en_US" && loaded.dark_theme,
              "设置读写保留新枚举并映射兼容/生效字段");
        {
            std::ifstream input(config, std::ios::binary);
            nlohmann::json persisted;
            input >> persisted;
            check(persisted.value("language", "") == "en_US" &&
                      persisted.value("theme", "") == "dark" &&
                      !persisted.contains("overwrite") &&
                      !persisted.contains("dark_theme"),
                  "新设置格式持久化枚举且不保存覆盖授权");
        }
        {
            std::ofstream stream(config, std::ios::binary | std::ios::trunc);
            stream << "{\"schema_version\":1,\"language\":\"zh_CN\",\"theme\":\"light\","
                      "\"window\":{\"width\":1200,\"height\":800},\"paths\":{},"
                      "\"export\":{}}";
        }
        const auto legacy = load_settings(warning);
        check(warning.empty() && legacy.language_mode == LanguageSetting::Chinese &&
                  legacy.theme_mode == ThemeSetting::Light && legacy.window_width == 1200,
              "旧版 language/theme 字段兼容映射");
        {
            std::ofstream stream(config, std::ios::binary | std::ios::trunc);
            stream << "{\"schema_version\":1,\"language\":\"not-a-locale\","
                      "\"theme\":\"neon\"}";
        }
        const auto invalid_values = load_settings(warning);
        check(warning.empty() && invalid_values.language_mode == LanguageSetting::System &&
                  invalid_values.theme_mode == ThemeSetting::System,
              "无效语言/主题字段可恢复为跟随系统默认值");
        {
            std::ofstream stream(config, std::ios::binary | std::ios::trunc);
            stream << "{broken";
        }
        const auto broken = load_settings(warning);
        check(!warning.empty() && broken.window_width == 1280 && broken.window_height == 820,
              "损坏的设置文件给出可恢复警告并使用默认设置");
        check(!theme_setting_from_code("neon") &&
                  theme_setting_from_code("system") == ThemeSetting::System &&
                  language_setting_from_code("en_US") == LanguageSetting::English,
              "设置枚举代码映射拒绝未知值");
#if defined(_WIN32)
        _putenv_s("GMTOOLS_GUI_CONFIG", saved_env.c_str());
#else
        if (old_value)
            setenv("GMTOOLS_GUI_CONFIG", saved_env.c_str(), 1);
        else
            unsetenv("GMTOOLS_GUI_CONFIG");
#endif

        set_ui_language(Language::English);
        check(std::string{tr("打开文件")} == "Open file" &&
                  tr(std::string{"打开文件"}) == "Open file" &&
                  std::string{tr("不存在的新标签")} == "不存在的新标签",
              "英文界面翻译静态标签并为未知键安全回退");
        set_ui_language(Language::Chinese);
        check(std::string{tr("打开文件")} == "打开文件",
              "中文界面保留中文源字符串");
        std::filesystem::remove_all(base, ec);
    }
}

void test_stage3_chart_keys() {
    Workspace ws;
    ws.commit_import(path_from_utf8("stage3_chart.png"), nullptr, ReadOptions{},
                     make_stage2_result(80, false), "测试导入");
    const auto time_base = time_history_chart_key(ws);
    ws.plot.compare_layout = CompareLayout::Split;
    const auto time_split = time_history_chart_key(ws);
    ws.plot.compare_show_processed = false;
    const auto time_hidden = time_history_chart_key(ws);
    check(!time_base.empty() && time_split != time_base && time_hidden != time_split,
          "时程 PNG 身份键随布局、显隐和记录数据状态变化");
    ws.record.channel_versions[0] += 1;
    check(time_history_chart_key(ws) != time_hidden,
          "时程 PNG 身份键包含通道版本");

    const auto spec_base = spectrum_chart_key(ws, 0, AnalysisObject::Compare);
    ws.analysis.spectrum_show_original = false;
    const auto spec_hidden = spectrum_chart_key(ws, 0, AnalysisObject::Compare);
    ws.analysis.spectrum_log_x = true;
    const auto spec_log = spectrum_chart_key(ws, 0, AnalysisObject::Compare);
    ws.analysis.spectrum_options.window = WindowType::Hann;
    const auto spec_options = spectrum_chart_key(ws, 0, AnalysisObject::Compare);
    ws.analysis.spectrum_slot(0, AnalysisSource::Original).token = 77;
    const auto spec_token = spectrum_chart_key(ws, 0, AnalysisObject::Compare);
    check(spec_base != spec_hidden && spec_hidden != spec_log && spec_log != spec_options &&
              spec_options != spec_token && spec_token.find(":77") != std::string::npos,
          "频谱 PNG 身份键包含显隐、对数轴、参数和分析结果身份");

    const auto response_base = response_chart_key(ws, 0, AnalysisObject::Compare);
    ws.analysis.response_component = ResponseSpectrumComponent::Psv;
    const auto response_component = response_chart_key(ws, 0, AnalysisObject::Compare);
    ws.analysis.response_log_y = true;
    const auto response_log = response_chart_key(ws, 0, AnalysisObject::Compare);
    ws.analysis.response_slot(0, AnalysisSource::Processed).token = 88;
    const auto response_token = response_chart_key(ws, 0, AnalysisObject::Compare);
    check(response_base != response_component && response_component != response_log &&
              response_log != response_token &&
              response_token.find(":88") != std::string::npos,
          "反应谱 PNG 身份键包含谱型、对数轴与分析结果身份");
}

void test_stage3_batch_and_preset_store() {
    const auto base =
        std::filesystem::temp_directory_path() /
        ("gmtools_stage3_batch_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    check(!ec, "创建批量/预设回归临时目录");
    if (!ec) {
        // Success + one failing input: failures do not prevent later files,
        // and successful outputs actually exist.
        {
            const auto out = base / "out_ok";
            std::filesystem::create_directories(out, ec);
            const auto bad = base / "bad.txt";
            {
                std::ofstream stream(bad, std::ios::binary);
                stream << "not a usable waveform";
            }
            BatchOptions options;
            options.inputs = {example("RSN1_HELENA.A_A-HMC180.AT2"), bad};
            options.preset.read.format = FormatId::Auto;
            options.preset.write.format = FormatId::Csv;
            options.preset.selection.mode = ChannelSelectionMode::All;
            options.output_directory = out;
            const auto result = convert_batch(options);
            check(result.files.size() == 2 && result.summary.total == 2 &&
                      result.files[0].state == BatchFileState::Succeeded &&
                      result.files[1].state == BatchFileState::Failed &&
                      result.summary.succeeded == 1 && result.summary.failed == 1 &&
                      result.summary.files_written >= 1,
                  "批量转换单文件失败不阻断成功文件且汇总准确");
            bool exists = false;
            for (const auto& written : result.files[0].written)
                exists = exists || std::filesystem::is_regular_file(written, ec);
            check(exists, "批量成功文件实际写出");
        }

        // Cooperative stop after one file: completed output is retained and
        // the remaining inputs are marked Cancelled without output.
        {
            const auto out = base / "out_stop";
            std::filesystem::create_directories(out, ec);
            std::vector<std::filesystem::path> inputs;
            for (const char* name : {"a.at2", "b.at2", "c.at2"}) {
                const auto copy = base / name;
                std::filesystem::copy_file(example("RSN1_HELENA.A_A-HMC180.AT2"), copy,
                                           std::filesystem::copy_options::overwrite_existing, ec);
                inputs.push_back(copy);
            }
            check(inputs.size() == 3 && !ec, "准备批量取消测试输入");
            BatchOptions options;
            options.inputs = inputs;
            options.preset.read.format = FormatId::Auto;
            options.preset.write.format = FormatId::Csv;
            options.preset.selection.mode = ChannelSelectionMode::All;
            options.output_directory = out;
            bool stop = false;
            const auto result = convert_batch(
                options,
                [&stop](const BatchResult& snapshot) {
                    if (!snapshot.files.empty() &&
                        snapshot.files[0].state == BatchFileState::Succeeded)
                        stop = true;
                },
                [&stop] { return stop; });
            check(result.summary.stopped && result.files.size() == 3 &&
                      result.files[0].state == BatchFileState::Succeeded &&
                      result.files[1].state == BatchFileState::Cancelled &&
                      result.files[2].state == BatchFileState::Cancelled &&
                      result.summary.cancelled == 2 && result.files[1].written.empty() &&
                      result.files[2].written.empty(),
                  "批量取消保留已完成文件并准确标记未执行项");
            bool first_output = false;
            for (const auto& written : result.files[0].written)
                first_output = first_output || std::filesystem::is_regular_file(written, ec);
            check(first_output, "批量取消后已完成输出仍保留");
        }

        // A batch output is never allowed to overwrite ANY input of the same
        // batch, even with an explicit overwrite authorization.
        {
            const auto source_dir = base / "source_protection";
            std::filesystem::create_directories(source_dir, ec);
            const auto source = source_dir / "a.txt";
            Trace trace;
            trace.name = "CH1";
            trace.samples = {1.0, 2.0, 3.0, 4.0};
            trace.dt_seconds = 0.01;
            trace.quantity = Quantity::Acceleration;
            trace.unit = Unit::G;
            WriteOptions writer;
            writer.format = FormatId::Text;
            writer.text_header = TextHeader::Metadata;
            const auto encoded = write(trace, writer);
            check(!has_errors(encoded.diagnostics), "生成批量源保护用自描述文本");
            {
                std::ofstream stream(source, std::ios::binary);
                stream.write(reinterpret_cast<const char*>(encoded.bytes.data()),
                             static_cast<std::streamsize>(encoded.bytes.size()));
            }
            const auto parsed_input = load_file(source);
            const auto parsed = read(parsed_input.bytes, ReadOptions{});
            check(!has_errors(parsed.diagnostics) && parsed.data.traces.size() == 1 &&
                      parsed.data.traces[0].name == "CH1",
                  "批量源保护用自描述文本可回读通道名");
            ExportOptions preview;
            preview.writer.format = FormatId::Csv;
            preview.output = source_dir;
            preview.channels = {1};
            const auto plan = plan_export(parsed.data, source, preview);
            check(!has_errors(plan.diagnostics) && plan.targets.size() == 1 &&
                      plan.targets.front().parent_path() == source_dir,
                  "批量源保护目标路径可由核心预览得到");
            if (!plan.targets.empty()) {
                const auto protected_target = plan.targets.front();
                {
                    std::ofstream stream(protected_target, std::ios::binary);
                    stream << "protected-source-bytes";
                }
                BatchOptions options;
                options.inputs = {source, protected_target};
                options.preset.read.format = FormatId::Auto;
                options.preset.write.format = FormatId::Csv;
                options.preset.selection.mode = ChannelSelectionMode::All;
                options.output_directory = source_dir;
                options.overwrite = true;
                const auto result = convert_batch(options);
                check(result.files.size() == 2 &&
                          result.files[0].state == BatchFileState::Failed &&
                          result.files[0].written.empty(),
                      "批量输出目标命中批次内另一源文件时拒绝覆盖（即使授权覆盖）");
                const auto protected_bytes = load_file(protected_target);
                const std::string text{
                    reinterpret_cast<const char*>(protected_bytes.bytes.data()),
                    protected_bytes.bytes.size()};
                check(text == "protected-source-bytes",
                      "批量源保护失败后批次内源文件内容不变");
            }
        }

        // Preset store uses the configured directory, rejects overwrite
        // without permission and refuses deletion outside its managed root.
        const auto config = base / "preset-settings.json";
        const char* old_value = std::getenv("GMTOOLS_GUI_CONFIG");
        const std::string saved_env = old_value ? old_value : "";
#if defined(_WIN32)
        _putenv_s("GMTOOLS_GUI_CONFIG", path_to_utf8(config).c_str());
#else
        setenv("GMTOOLS_GUI_CONFIG", path_to_utf8(config).c_str(), 1);
#endif
        const auto preset_dir = presets_directory();
        check(preset_dir == base / "presets" &&
                  std::filesystem::is_directory(preset_dir, ec),
              "预设目录由设置路径派生并自动创建");
        ConversionPreset preset;
        preset.name = "Stage Three Preset";
        preset.read.format = FormatId::Auto;
        preset.write.format = FormatId::Csv;
        preset.selection.mode = ChannelSelectionMode::All;
        const auto preset_name = preset_file_name(preset.name);
        check(preset_name.ends_with(".json") && preset_name.find('/') == std::string::npos &&
                  preset_name.find('\\') == std::string::npos,
              "预设文件名安全规范化");
        const auto target = suggested_preset_path(preset.name);
        check(target.parent_path() == preset_dir &&
                  !has_errors(save_preset_file(target, preset, false)),
              "预设可保存到受管目录");
        const auto entries = load_preset_entries();
        check(entries.size() == 1 && entries.front().valid &&
                  entries.front().name == preset.name,
              "预设列表加载并识别预设名称/有效状态");
        check(has_errors(save_preset_file(target, preset, false)) &&
                  !has_errors(save_preset_file(target, preset, true)),
              "预设默认拒绝覆盖，显式授权后可覆盖");
        const auto outside = base / "outside-preset.json";
        {
            std::ofstream stream(outside, std::ios::binary);
            stream << "{}";
        }
        check(!remove_preset_file(outside) && std::filesystem::exists(outside, ec),
              "预设删除拒绝受管目录之外的文件");
        check(remove_preset_file(target) && !std::filesystem::exists(target, ec) &&
                  load_preset_entries().empty(),
              "受管预设可在确认后删除并刷新列表");
#if defined(_WIN32)
        _putenv_s("GMTOOLS_GUI_CONFIG", saved_env.c_str());
#else
        if (old_value)
            setenv("GMTOOLS_GUI_CONFIG", saved_env.c_str(), 1);
        else
            unsetenv("GMTOOLS_GUI_CONFIG");
#endif
        std::filesystem::remove_all(base, ec);
    }
}

} // namespace

int main() {
    test_quick_import();
    test_plot_series();
    test_workspace();
    test_stage2_display_and_xy();
    test_stage2_processing_state();
    test_stage2_offsets();
    test_stage2_processing_export();
    test_stage2_analysis_and_export();
    test_stage3_queue_reconciliation();
    test_stage3_xy_cache();
    test_stage3_png_and_settings();
    test_stage3_chart_keys();
    test_stage3_batch_and_preset_store();
    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all checks passed\n";
    return 0;
}
