#include "common/format.hpp"
#include "common/plot_series.hpp"
#include "common/xy_plot.hpp"
#include "workspace/workspace.hpp"
#include "gmtools/analysis.hpp"
#include "gmtools/processing.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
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
    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all checks passed\n";
    return 0;
}
