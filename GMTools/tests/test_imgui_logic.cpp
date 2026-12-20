#include "common/format.hpp"
#include "common/plot_series.hpp"
#include "workspace/workspace.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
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

} // namespace

int main() {
    test_quick_import();
    test_plot_series();
    test_workspace();
    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all checks passed\n";
    return 0;
}
