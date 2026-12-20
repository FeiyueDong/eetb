#include "core/batch.hpp"
#include "core/converter.hpp"
#include "core/data.hpp"
#include "core/plot_points.hpp"
#include "core/reader.hpp"
#include "core/time_format.hpp"
#include "core/settings.hpp"
#include "writers/text.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace mdc;
namespace fs = std::filesystem;

namespace {
std::size_t checks = 0;

void check(bool condition, const std::string &message) {
    ++checks;
    if (!condition) throw std::runtime_error("CHECK FAILED: " + message);
}

template <typename F>
void expect_throw(F &&fn, const std::string &fragment, const std::string &label) {
    ++checks;
    try {
        fn();
    } catch (const std::exception &e) {
        if (std::string(e.what()).find(fragment) == std::string::npos)
            throw std::runtime_error("wrong error for " + label + ": " + e.what());
        return;
    }
    throw std::runtime_error("expected failure for " + label);
}

std::string read_text(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

std::vector<std::string> split(const std::string &line, char delimiter) {
    std::vector<std::string> parts;
    std::istringstream in(line);
    std::string part;
    while (std::getline(in, part, delimiter)) parts.push_back(part);
    return parts;
}

double to_double(const std::string &text) {
    char *end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0') throw std::runtime_error("bad number: " + text);
    return value;
}

bool near(double a, double b, double tolerance = 1e-12) {
    return std::abs(a - b) <= tolerance * std::max({1.0, std::abs(a), std::abs(b)});
}

const ChannelData &channel_by_code(const MonitorData &data, std::string_view code) {
    for (const auto &channel : data.channels)
        if (channel.channel_code == code) return channel;
    throw std::runtime_error("missing channel " + std::string(code));
}

ChannelData &channel_by_code(MonitorData &data, std::string_view code) {
    for (auto &channel : data.channels)
        if (channel.channel_code == code) return channel;
    throw std::runtime_error("missing channel " + std::string(code));
}

void check_stats(const ChannelData &channel, std::size_t count, const std::vector<double> &first,
                 const std::vector<double> &last, long long sum, double minimum, double maximum,
                 const std::string &label) {
    check(channel.raw_samples.size() == count, label + " sample count");
    check(channel.converted, label + " converted");
    for (std::size_t i = 0; i < first.size(); ++i)
        check(channel.raw_samples[i] == first[i], label + " first[" + std::to_string(i) + "]");
    for (std::size_t i = 0; i < last.size(); ++i)
        check(channel.raw_samples[channel.raw_samples.size() - last.size() + i] == last[i],
              label + " last[" + std::to_string(i) + "]");
    long long actual_sum = 0;
    double actual_min = std::numeric_limits<double>::infinity();
    double actual_max = -std::numeric_limits<double>::infinity();
    for (const auto value : channel.raw_samples) {
        actual_sum += static_cast<long long>(value);
        actual_min = std::min(actual_min, value);
        actual_max = std::max(actual_max, value);
    }
    check(actual_sum == sum, label + " sum");
    check(actual_min == minimum && actual_max == maximum, label + " min/max");
}

ChannelData make_channel(std::string name, Direction direction, std::vector<double> raw,
                         double sensitivity = 2.0, double rate = 2.0) {
    ChannelData channel;
    channel.source_name = std::move(name);
    channel.direction = direction;
    channel.selected = true;
    channel.sample_kind = SampleKind::Counts;
    channel.quantity = Quantity::Acceleration;
    channel.file_quantity = Quantity::Acceleration;
    channel.file_direction = direction;
    channel.file_selected = true;
    channel.sensitivity = sensitivity;
    channel.file_sensitivity = sensitivity;
    channel.sensitivity_origin = "文件";
    channel.sample_rate = rate;
    channel.start_time = TimePoint{std::chrono::seconds{0}};
    channel.raw_samples = std::move(raw);
    channel.segments.push_back(TimeSegment{*channel.start_time, 0, channel.raw_samples.size()});
    channel.continuous = true;
    recompute_channel(channel, OutputUnit::Mps2);
    return channel;
}

MonitorData make_data(std::vector<ChannelData> channels, const fs::path &source) {
    MonitorData data;
    data.source = source;
    data.format = FileFormat::Dat;
    data.channels = std::move(channels);
    refresh_origin(data);
    return data;
}

void append_le32(std::vector<std::uint8_t> &bytes, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xFF));
}

void append_le64(std::vector<std::uint8_t> &bytes, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) bytes.push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xFF));
}

void append_tdms_string(std::vector<std::uint8_t> &bytes, std::string_view text) {
    append_le32(bytes, static_cast<std::uint32_t>(text.size()));
    bytes.insert(bytes.end(), text.begin(), text.end());
}

void append_tdms_f64(std::vector<std::uint8_t> &bytes, double value) {
    append_le64(bytes, std::bit_cast<std::uint64_t>(value));
}

void write_tdms_with_nonfinite(const fs::path &path) {
    std::vector<std::uint8_t> metadata;
    append_le32(metadata, 5); // SRate、Sen、N、E、Z
    const auto add_object = [&](std::string_view name, std::uint64_t count) {
        append_tdms_string(metadata, name);
        append_le32(metadata, 20); // 原始数据索引长度
        append_le32(metadata, 0x0A); // Float64
        append_le32(metadata, 1);    // 一维
        append_le64(metadata, count);
        append_le32(metadata, 0); // 无属性
    };
    add_object("/'Parmt'/'SRate'", 1);
    add_object("/'Parmt'/'Sen'", 1);
    add_object("/'Data'/'N'", 5);
    add_object("/'Data'/'E'", 5);
    add_object("/'Data'/'Z'", 5);

    std::vector<std::uint8_t> raw;
    append_tdms_f64(raw, 100.0);     // Hz
    append_tdms_f64(raw, 200000.0);  // Sen = 灵敏度 × 100
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double positive_inf = std::numeric_limits<double>::infinity();
    const double negative_inf = -std::numeric_limits<double>::infinity();
    for (const double value : {1.0, nan, positive_inf, negative_inf, 5.0})
        append_tdms_f64(raw, value);
    for (const double value : {2.0, 3.0, 4.0, 5.0, 6.0}) append_tdms_f64(raw, value);
    for (const double value : {3.0, 4.0, 5.0, 6.0, 7.0}) append_tdms_f64(raw, value);

    std::vector<std::uint8_t> file;
    file.insert(file.end(), {'T', 'D', 'S', 'm'});
    append_le32(file, 0x0E); // 元数据 + 新对象列表 + 原始数据
    append_le32(file, 4713);
    append_le64(file, metadata.size() + raw.size()); // 段负载大小
    append_le64(file, metadata.size());              // 原始数据在负载内的偏移
    file.insert(file.end(), metadata.begin(), metadata.end());
    file.insert(file.end(), raw.begin(), raw.end());
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(file.data()), static_cast<std::streamsize>(file.size()));
}

void test_sit_fixture(const fs::path &project_dir) {
    const auto path = project_dir / "tests" / "fixtures" / "sit_1s.dat";
    const auto data = read_monitor_file(path);
    check(data.format == FileFormat::Dat, "SIT fixture format");
    check(data.channels.size() == 3, "SIT fixture channels");
    check(data.channels[0].channel_code == "EIN" && data.channels[1].channel_code == "EIE" &&
              data.channels[2].channel_code == "EIZ",
          "SIT fixture channel order");
    const auto &ns = channel_by_code(data, "EIN");
    const auto &ew = channel_by_code(data, "EIE");
    const auto &ud = channel_by_code(data, "EIZ");
    check(ns.direction == Direction::NS && ew.direction == Direction::EW &&
              ud.direction == Direction::UD,
          "SIT fixture directions");
    check(ns.raw_samples.size() == 100 && ew.raw_samples.size() == 100 &&
              ud.raw_samples.size() == 100,
          "SIT fixture sample counts");
    check(ns.raw_samples[0] == 19 && ew.raw_samples[0] == -8 && ud.raw_samples[0] == 8,
          "SIT fixture first samples");
    check(ns.sample_rate == 100.0 && ns.sensitivity == 100000.0, "SIT fixture metadata");
    check(format_time(*ns.start_time) == "2026-10-22 14:00:00.000000 UTC", "SIT fixture start time");
    check(ns.continuous && ns.segments.size() == 1, "SIT fixture continuous");
}

void test_real_samples(const fs::path &data_dir, const fs::path &temp) {
    const auto dat_path = data_dir / "dat" / "SNFEY052026061400.dat";
    const auto tdms_path = data_dir / "tdms" / "S01_20260820_110000_000_SIT_PYL06.tdms";
    const auto mseed_path = data_dir / "mseed" / "dat-xm001-gs001-a1-20260126-14.mseed";
    check(detect_format(dat_path) == FileFormat::Dat, "detect DAT");
    check(detect_format(tdms_path) == FileFormat::Tdms, "detect TDMS");
    check(detect_format(mseed_path) == FileFormat::ModifiedMseed, "detect mSEED");

    const auto dat = read_monitor_file(dat_path);
    check(dat.format == FileFormat::Dat, "DAT format");
    check(dat.channels.size() == 3, "DAT 3 channels");
    check(format_time(*dat.channels.front().start_time) == "2026-06-13 16:00:00.000000 UTC",
          "DAT start time");
    {
        const auto &ns = channel_by_code(dat, "EIN");
        const auto &ew = channel_by_code(dat, "EIE");
        const auto &ud = channel_by_code(dat, "EIZ");
        check(ns.direction == Direction::NS && ew.direction == Direction::EW &&
                  ud.direction == Direction::UD,
              "DAT directions");
        check(ns.sample_rate == 100.0 && ns.sensitivity == 100000.0, "DAT metadata");
        check(ns.continuous && ns.segments.size() == 1, "DAT continuous");
        check_stats(ns, 360000, {-2, -2, 6, -9, -18}, {5, -3, 0}, -3888, -164, 141, "DAT EIN");
        check_stats(ew, 360000, {26, 4, -2, 18, 41}, {-18, -2, 3}, -6438, -321, 332, "DAT EIE");
        check_stats(ud, 360000, {-25, -64, 84, 124, -32}, {67, 46, 22}, -7571, -812, 775, "DAT EIZ");
        check(near(ew.physical_samples[0], 26.0 / 100000.0), "DAT physical conversion");
    }

    const auto tdms = read_monitor_file(tdms_path);
    check(tdms.format == FileFormat::Tdms, "TDMS format");
    check(tdms.channels.size() == 3, "TDMS 3 channels");
    check(std::any_of(tdms.warnings.begin(), tdms.warnings.end(), [](const auto &text) {
              return text.find("多个不同的 Sen 值") != std::string::npos;
          }),
          "TDMS repeated Sen values reported");
    {
        const auto &n = channel_by_code(tdms, "N");
        const auto &e = channel_by_code(tdms, "E");
        const auto &z = channel_by_code(tdms, "Z");
        check(n.source_name == "/'Data'/'N'", "TDMS source name");
        check(n.direction == Direction::NS && e.direction == Direction::EW &&
                  z.direction == Direction::UD,
              "TDMS directions");
        check(n.sample_rate == 100.0, "TDMS rate");
        check(n.sensitivity == 100000.0, "TDMS sensitivity");
        check(format_time(*n.start_time) == "2026-08-20 03:00:00.000000 UTC", "TDMS start time");
        check(n.continuous && n.segments.size() == 1, "TDMS continuous");
        check_stats(n, 360000, {3, 8, 7, -1, 6}, {3, 8, 18}, 509586, -935, 912, "TDMS N");
        check_stats(e, 360000, {-5, -3, 0, -2, -5}, {-6, -8, -12}, -64365, -2268, 2378, "TDMS E");
        check_stats(z, 360000, {-18, -15, -5, -11, -13}, {2, 0, 6}, 77472, -4511, 4116, "TDMS Z");
    }

    const auto mseed = read_monitor_file(mseed_path);
    check(mseed.format == FileFormat::ModifiedMseed, "mSEED format");
    check(mseed.channels.size() == 3, "mSEED 3 channels");
    check(mseed.channels[0].channel_code == "EIN" && mseed.channels[1].channel_code == "EIE" &&
              mseed.channels[2].channel_code == "EIZ",
          "mSEED original channel order");
    {
        const auto &ns = channel_by_code(mseed, "EIN");
        const auto &ew = channel_by_code(mseed, "EIE");
        const auto &ud = channel_by_code(mseed, "EIZ");
        check(ns.source_name == "GS.A0084.A1.EIN", "mSEED source name");
        check(ns.direction == Direction::NS && ew.direction == Direction::EW &&
                  ud.direction == Direction::UD,
              "mSEED directions");
        check(ns.sample_rate == 100.0 && ns.sensitivity == 50000.0, "mSEED metadata");
        check(format_time(*ns.start_time) == "2026-01-26 06:00:00.000000 UTC", "mSEED start time");
        check(ns.continuous && ns.segments.size() == 1, "mSEED continuous");
        check_stats(ns, 360000, {-2328, -2335, -2317, -2336, -2313}, {-2348, -2344, -2365},
                    -841494557, -2838, -1797, "mSEED EIN");
        check_stats(ew, 360000, {963, 999, 1033, 998, 999}, {980, 993, 1030}, 363958642, 388,
                    1746, "mSEED EIE");
        check_stats(ud, 360000, {491609, 491611, 491605, 491607, 491569},
                    {491655, 491671, 491674}, 176987071118.0, 491387, 491902, "mSEED EIZ");
    }

    // 0 Hz 灵敏度扩展 + 备用灵敏度：基于真实 DAT 样本，把内嵌记录的灵敏度低 30 位清零。
    {
        auto bytes = [&]() {
            std::ifstream in(dat_path, std::ios::binary);
            return std::vector<char>((std::istreambuf_iterator<char>(in)),
                                     std::istreambuf_iterator<char>());
        }();
        std::size_t patched = 0;
        for (std::size_t i = 0; i + 64 <= bytes.size(); ++i) {
            const auto *u = reinterpret_cast<const unsigned char *>(bytes.data() + i);
            if ((bytes[i] == 'w') && (bytes[i + 1] == 'c' || bytes[i + 1] == 's' || bytes[i + 1] == 't') &&
                u[48] == 0x03 && u[49] == 0xe8 && u[52] == 11 && u[53] == 1 && u[54] == 8) {
                bytes[i + 60] = static_cast<char>(0xC0);
                bytes[i + 61] = 0;
                bytes[i + 62] = 0;
                bytes[i + 63] = 0;
                ++patched;
                i += 255;
            }
        }
        check(patched == 10800, "patched DAT sensitivity records");
        const auto no_sens_path = temp / "no_sensitivity.dat";
        {
            std::ofstream out(no_sens_path, std::ios::binary);
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        ReadOptions options;
        options.fallback_dat = 12345.0;
        const auto data = read_monitor_file(no_sens_path, options);
        check(data.channels.size() == 3, "fallback channels");
        check(data.channels[0].sensitivity == 12345.0, "fallback sensitivity value");
        check(data.channels[0].sensitivity_origin == "默认", "fallback sensitivity origin");
        check(data.channels[0].converted, "fallback conversion");
    }

    // 第二个真实文件用于覆盖同格式的另一个样本（起始时间与数值不同）。
    {
        const auto mseed2 =
            read_monitor_file(data_dir / "mseed" / "dat-xm001-gs001-a1-20260126-15.mseed");
        check(format_time(*mseed2.channels[0].start_time) == "2026-01-26 07:00:00.000000 UTC",
              "mSEED second file start time");
        const auto &ns = channel_by_code(mseed2, "EIN");
        check_stats(ns, 360000, {-2369, -2347, -2338, -2341, -2370}, {-2348, -2346, -2311},
                    -838973760, -2426, -2238, "mSEED second EIN");
        const auto tdms2 =
            read_monitor_file(data_dir / "tdms" / "S02_20260820_110000_000_SIT_PYL16.tdms");
        const auto &n2 = channel_by_code(tdms2, "N");
        check_stats(n2, 360000, {2, 0, -2, 0, 4}, {-53, -60, -57}, -172455, -859, 838,
                    "TDMS second N");
    }
}

void test_unit_and_sensitivity() {
    MonitorData data = make_data({make_channel("EW", Direction::EW, {3, 5}, 2.0, 2.0)},
                                 fs::path("dummy.dat"));
    auto &channel = data.channels[0];
    recompute_conversion(data, OutputUnit::Cmps2);
    check(near(channel.display_samples[0], 150.0), "cm/s2 conversion");
    recompute_conversion(data, OutputUnit::G);
    check(near(channel.display_samples[0], 1.5 / 9.80665), "g conversion");
    recompute_conversion(data, OutputUnit::Mps2);
    check(near(channel.display_samples[0], 1.5), "back to m/s2");

    // 手动修改灵敏度必须从原始计数重新计算，不得在上次结果上继续乘。
    channel.sensitivity = 4.0;
    recompute_channel(channel, OutputUnit::Mps2);
    check(near(channel.display_samples[0], 0.75), "manual sensitivity");
    channel.sensitivity = 2.0;
    recompute_channel(channel, OutputUnit::Mps2);
    check(near(channel.display_samples[0], 1.5), "restore sensitivity");

    channel.sensitivity.reset();
    channel.sensitivity_origin.clear();
    recompute_channel(channel, OutputUnit::Mps2);
    check(!channel.converted, "missing sensitivity unconverted");
    ExportSettings settings;
    settings.precision = 17;
    const auto plan = plan_export(data, settings);
    check(!plan.ok, "missing sensitivity blocks export");
    std::string error;
    check(!write_text_export(data, settings, fs::path("should_not_exist.csv"), error),
          "writer rejects missing sensitivity");
    check(error.find("灵敏度") != std::string::npos, "missing sensitivity message");

    // NaN 不得静默写成 0。
    channel.sensitivity = 2.0;
    channel.raw_samples[0] = std::numeric_limits<double>::quiet_NaN();
    recompute_channel(channel, OutputUnit::Mps2);
    const auto nan_plan = plan_export(data, settings);
    check(!nan_plan.ok, "NaN blocks export");
}

void test_synthetic_exports(const fs::path &temp) {
    const auto source = temp / "input.dat";
    {
        std::ofstream out(source, std::ios::binary);
        out << "source";
    }
    MonitorData data = make_data(
        {make_channel("EW", Direction::EW, {3, 5}, 2.0, 2.0),
         make_channel("NS", Direction::NS, {4, 6}, 2.0, 2.0)},
        source);
    ExportSettings settings;

    const auto csv_path = temp / "out.csv";
    std::string error;
    check(write_text_export(data, settings, csv_path, error), "CSV export: " + error);
    check(read_text(csv_path) == "EW,NS\n1.5,2\n2.5,3\n", "CSV content");

    settings.time_column = true;
    const auto csv_time_path = temp / "out_time.csv";
    check(write_text_export(data, settings, csv_time_path, error), "CSV time export: " + error);
    check(read_text(csv_time_path) == "EW,NS,Time\n1.5,2,0.0\n2.5,3,0.5\n", "CSV time content");

    settings.format = ExportFormat::Txt;
    settings.txt_delimiter = '\t';
    settings.include_header = false;
    settings.time_column = false;
    const auto txt_path = temp / "out.txt";
    check(write_text_export(data, settings, txt_path, error), "TXT export: " + error);
    check(read_text(txt_path) == "1.5\t2\n2.5\t3\n", "TXT content");

    settings.include_header = true;
    settings.txt_delimiter = ' ';
    const auto txt_header_path = temp / "out_header.txt";
    check(write_text_export(data, settings, txt_header_path, error), "TXT header export: " + error);
    check(read_text(txt_header_path) == "EW NS\n1.5 2\n2.5 3\n", "TXT header content");

    // 通道顺序与缺失通道：只导出实际存在的列，不补零。
    settings.format = ExportFormat::Csv;
    settings.include_header = false;
    settings.txt_delimiter = '\t';
    settings.order = {Direction::NS, Direction::EW, Direction::UD};
    const auto ordered_path = temp / "ordered.csv";
    check(write_text_export(data, settings, ordered_path, error), "ordered export: " + error);
    check(read_text(ordered_path) == "NS,EW\n2,1.5\n3,2.5\n", "ordered content");

    MonitorData missing = make_data(
        {make_channel("EW", Direction::EW, {3, 5}, 2.0, 2.0),
         make_channel("UD", Direction::UD, {10, 12}, 2.0, 2.0)},
        source);
    settings.order = default_direction_order();
    const auto missing_path = temp / "missing.csv";
    check(write_text_export(missing, settings, missing_path, error), "missing channel export: " + error);
    check(read_text(missing_path) == "EW,UD\n1.5,5\n2.5,6\n", "missing channel content");

    // 单位换算。
    settings.unit = OutputUnit::Cmps2;
    const auto cm_path = temp / "cm.csv";
    check(write_text_export(data, settings, cm_path, error), "cm export: " + error);
    check(read_text(cm_path) == "EW,NS\n150,200\n250,300\n", "cm content");
    settings.unit = OutputUnit::Mps2;

    // 不覆盖已有文件；允许覆盖后可替换。
    check(!write_text_export(data, settings, ordered_path, error), "existing blocks");
    check(error.find("已存在") != std::string::npos, "existing message");
    settings.overwrite = true;
    check(write_text_export(data, settings, ordered_path, error), "overwrite works");
    settings.overwrite = false;

    // 禁止覆盖源文件。
    error.clear();
    check(!write_text_export(data, settings, source, error), "source protected");
    check(error.find("源文件") != std::string::npos, "source protected message");

    // 冲突/方向缺失/元数据不一致/间断。
    {
        MonitorData conflict = data;
        conflict.channels.push_back(make_channel("EW2", Direction::EW, {1, 1}, 1.0, 2.0));
        const auto plan = plan_export(conflict, settings);
        check(!plan.ok, "direction conflict");
        check(std::any_of(plan.errors.begin(), plan.errors.end(),
                          [](const auto &e) { return e.find("冲突") != std::string::npos; }),
              "conflict message");
    }
    {
        MonitorData unknown = data;
        unknown.channels[1].direction = Direction::Unknown;
        const auto plan = plan_export(unknown, settings);
        check(!plan.ok, "unknown direction blocks");
    }
    {
        MonitorData mismatch = data;
        mismatch.channels[1].sample_rate = 4.0;
        check(!plan_export(mismatch, settings).ok, "rate mismatch blocks multi");
        mismatch.channels[1].selected = false;
        const auto single = plan_export(mismatch, settings);
        check(single.ok, "single channel allowed with different rate");
    }
    {
        MonitorData mismatch = data;
        mismatch.channels[1].raw_samples = {4};
        mismatch.channels[1].segments[0].count = 1;
        recompute_channel(mismatch.channels[1], OutputUnit::Mps2);
        check(!plan_export(mismatch, settings).ok, "length mismatch blocks multi");
    }
    {
        MonitorData mismatch = data;
        mismatch.channels[1].start_time = TimePoint{std::chrono::seconds{1}};
        mismatch.channels[1].segments[0].start = mismatch.channels[1].start_time;
        check(!plan_export(mismatch, settings).ok, "start mismatch blocks multi");
    }
    {
        MonitorData gap = data;
        auto &channel = gap.channels[0];
        channel.raw_samples = {3, 5, 7, 9};
        channel.segments = {TimeSegment{TimePoint{std::chrono::seconds{0}}, 0, 2},
                            TimeSegment{TimePoint{std::chrono::seconds{5}}, 2, 2}};
        channel.continuous = false;
        recompute_channel(channel, OutputUnit::Mps2);
        check(!plan_export(gap, settings).ok, "gap blocks multi");
        ExportSettings single_time = settings;
        single_time.time_column = true;
        check(!plan_export(gap, single_time).ok, "gap blocks time column");
        gap.channels[1].selected = false;
        const auto single = plan_export(gap, single_time);
        check(!single.ok, "gap single channel time column blocked");
        single_time.time_column = false;
        const auto values_only = plan_export(gap, single_time);
        check(values_only.ok, "gap single channel values-only allowed");
    }

    // 采样率缺失。
    {
        MonitorData no_rate = data;
        no_rate.channels[0].sample_rate.reset();
        no_rate.channels[0].segments[0].start.reset();
        no_rate.channels[0].start_time.reset();
        no_rate.channels[1].sample_rate.reset();
        no_rate.channels[1].segments[0].start.reset();
        no_rate.channels[1].start_time.reset();
        check(!plan_export(no_rate, settings).ok, "missing rate blocks multi");
        no_rate.channels[1].selected = false;
        check(plan_export(no_rate, settings).ok, "missing rate single values-only allowed");
        ExportSettings with_time = settings;
        with_time.time_column = true;
        check(!plan_export(no_rate, with_time).ok, "missing rate blocks time column");
    }

    // 进度的数值格式化默认不降低精度；locale 不参与。
    settings.precision = 3;
    settings.unit = OutputUnit::Mps2;
    const auto low_precision = temp / "precision.csv";
    check(write_text_export(data, settings, low_precision, error), "precision export");
    check(read_text(low_precision) == "EW,NS\n1.5,2\n2.5,3\n", "precision content");
    settings.precision = 17;
}

void test_real_export(const fs::path &data_dir, const fs::path &temp) {
    const auto dat_path = data_dir / "dat" / "SNFEY052026061400.dat";
    const auto data = read_monitor_file(dat_path);
    ExportSettings settings;
    settings.time_column = true;
    const auto target = temp / "real_export.csv";
    std::string error;
    check(write_text_export(data, settings, target, error), "real CSV export: " + error);

    std::ifstream in(target, std::ios::binary);
    check(static_cast<bool>(in), "open real export");
    std::string line;
    std::getline(in, line);
    check(line == "EW,NS,UD,Time", "real header: " + line);
    auto first = split(line, ',');
    std::getline(in, line);
    auto row = split(line, ',');
    check(row.size() == 4, "real first row columns");
    check(near(to_double(row[0]), 26.0 / 100000.0) && near(to_double(row[1]), -2.0 / 100000.0) &&
              near(to_double(row[2]), -25.0 / 100000.0) && row[3] == "0.00",
          "real first row values");
    std::size_t rows = 2;
    std::string last_line;
    std::string current_line;
    while (std::getline(in, current_line)) {
        ++rows;
        if (!current_line.empty()) last_line = current_line;
    }
    check(rows == 360001, "real row count");
    auto last = split(last_line, ',');
    check(last.size() == 4, "real last row columns");
    check(near(to_double(last[0]), 3.0 / 100000.0) && near(to_double(last[1]), 0.0) &&
              near(to_double(last[2]), 22.0 / 100000.0) && last[3] == "3599.99",
          "real last row values");

    // 再验证无时间列时的输出不包含 Time。
    settings.time_column = false;
    const auto target2 = temp / "real_export_no_time.csv";
    check(write_text_export(data, settings, target2, error), "real CSV export 2: " + error);
    std::ifstream in2(target2, std::ios::binary);
    std::getline(in2, line);
    check(line == "EW,NS,UD", "real no-time header");
}

void test_plot_points(const fs::path &data_dir) {
    const auto dat = read_monitor_file(data_dir / "dat" / "SNFEY052026061400.dat");
    const auto &ew = channel_by_code(dat, "EIE");
    PlotRequest request;
    request.x_min = 0.0;
    request.x_max = 3600.0;
    request.time_mode = true;
    request.origin = selected_origin(dat);
    request.pixel_width = 1000;
    const auto series = build_plot_series(ew, request);
    check(!series.empty(), "plot series");
    std::size_t points = 0;
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();
    for (const auto &item : series) {
        points += item.x.size();
        check(item.x.size() == item.y.size(), "plot x/y sizes");
        for (std::size_t i = 1; i < item.x.size(); ++i)
            check(item.x[i] >= item.x[i - 1], "plot x monotonic");
        for (const auto value : item.y) {
            minimum = std::min(minimum, value);
            maximum = std::max(maximum, value);
        }
    }
    check(points <= 2002, "plot points bounded");
    check(minimum <= -321.0 / 100000.0 + 1e-15 && maximum >= 332.0 / 100000.0 - 1e-15,
          "plot min/max preserved");

    // 缩放后恢复原始点。
    request.x_min = 0.0;
    request.x_max = 0.19; // 20 个样本左右
    const auto raw_series = build_plot_series(ew, request);
    std::size_t raw_points = 0;
    for (const auto &item : raw_series) raw_points += item.x.size();
    check(raw_points >= 20 && raw_points <= 23, "raw visible points");

    // 悬停查找来自实际采样；间断区间不返回虚构值。
    check(nearest_visible_sample(ew, 0.01, true, selected_origin(dat)) == 1, "hover actual sample");
    ChannelData gap = ew;
    gap.raw_samples.assign(20, 1.0);
    gap.display_samples.assign(20, 1.0);
    gap.segments = {TimeSegment{TimePoint{std::chrono::seconds{0}}, 0, 10},
                    TimeSegment{TimePoint{std::chrono::seconds{20}}, 10, 10}};
    gap.continuous = false;
    const auto gap_series = build_plot_series(gap, PlotRequest{0.0, 30.0, true, TimePoint{std::chrono::seconds{0}}, 100, 5000});
    check(gap_series.size() == 2, "gap produces separate series");
    check(!nearest_visible_sample(gap, 15.0, true, TimePoint{std::chrono::seconds{0}}).has_value(),
          "hover in gap has no value");
    check(nearest_visible_sample(gap, 20.0, true, TimePoint{std::chrono::seconds{0}}) == 10,
          "hover after gap");
}

void test_invalid_plot_points(const fs::path &temp) {
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        MonitorData data = make_data(
            {make_channel("EW", Direction::EW, {1, 2, nan, 4, 5}, 1.0, 2.0)},
            temp / "plot_invalid.dat");
        const auto &channel = data.channels[0];
        PlotRequest request;
        request.x_min = 0.0;
        request.x_max = 4.0;
        request.time_mode = false;
        request.pixel_width = 100;
        request.max_raw_points = 5000;
        const auto series = build_plot_series(channel, request);
        check(series.size() == 2, "nonfinite sample splits raw series");
        for (const auto &item : series) {
            check(std::all_of(item.y.begin(), item.y.end(),
                              [](double value) { return std::isfinite(value); }),
                  "raw plot series finite");
            check(!item.markers_only, "raw valid runs are lines");
            for (std::size_t i = 1; i < item.x.size(); ++i)
                check(item.x[i] > item.x[i - 1], "raw invalid plot order");
        }
        check(series[0].x.back() == 1.0 && series[1].x.front() == 3.0,
              "raw plot does not bridge invalid sample");
        check(nearest_visible_sample(channel, 2.0, false, data.origin) == 2,
              "hover can locate invalid actual sample");
    }
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        MonitorData data = make_data(
            {make_channel("EW", Direction::EW, {nan, 5.0, nan}, 1.0, 2.0)},
            temp / "plot_single_valid.dat");
        const auto series = build_plot_series(
            data.channels[0], PlotRequest{0.0, 2.0, false, std::nullopt, 100, 5000});
        check(series.size() == 1 && series[0].markers_only && series[0].x.size() == 1 &&
                  series[0].x[0] == 1.0 && series[0].y[0] == 5.0,
              "single valid point preserved as marker");
    }
    {
        const auto nan = std::numeric_limits<double>::quiet_NaN();
        const auto positive_inf = std::numeric_limits<double>::infinity();
        const auto negative_inf = -std::numeric_limits<double>::infinity();
        MonitorData data = make_data(
            {make_channel("EW", Direction::EW, {nan, positive_inf, negative_inf}, 1.0, 2.0)},
            temp / "plot_all_invalid.dat");
        check(build_plot_series(data.channels[0],
                                PlotRequest{0.0, 2.0, false, std::nullopt, 100, 5000})
                  .empty(),
              "all invalid plot has no series");
    }
    {
        const auto nan = std::numeric_limits<double>::quiet_NaN();
        const auto positive_inf = std::numeric_limits<double>::infinity();
        const auto negative_inf = -std::numeric_limits<double>::infinity();
        const std::size_t count = 10000;
        std::vector<double> raw(count);
        double expected_min = std::numeric_limits<double>::infinity();
        double expected_max = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < count; ++i) {
            if (i % 2 != 0) {
                if (i % 3 == 0) raw[i] = positive_inf;
                else if (i % 3 == 1) raw[i] = negative_inf;
                else raw[i] = nan;
            } else {
                raw[i] = static_cast<double>(i % 1000) - 500.0;
                expected_min = std::min(expected_min, raw[i]);
                expected_max = std::max(expected_max, raw[i]);
            }
        }
        MonitorData data = make_data(
            {make_channel("EW", Direction::EW, std::move(raw), 1.0, 100.0)},
            temp / "plot_dense_invalid.dat");
        PlotRequest request;
        request.x_min = 0.0;
        request.x_max = static_cast<double>(count - 1);
        request.time_mode = false;
        request.pixel_width = 64;
        request.max_raw_points = 100;
        const auto series = build_plot_series(data.channels[0], request);
        check(!series.empty() && series.size() <= 65, "dense invalid plot series bounded");
        bool found_min = false;
        bool found_max = false;
        std::size_t points = 0;
        for (const auto &item : series) {
            points += item.x.size();
            for (std::size_t i = 0; i < item.y.size(); ++i) {
                check(std::isfinite(item.y[i]), "dense invalid plot value finite");
                found_min = found_min || item.y[i] == expected_min;
                found_max = found_max || item.y[i] == expected_max;
                if (i > 0) check(item.x[i] > item.x[i - 1], "dense invalid plot x order");
            }
        }
        check(points <= 130, "dense invalid minmax point count bounded");
        check(found_min && found_max, "dense invalid finite extrema preserved");
        check(!series.empty() && std::all_of(series.begin(), series.end(),
                                            [](const auto &item) { return item.markers_only; }),
              "dense alternating invalid points are disconnected markers");
    }
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        std::vector<double> raw(5000, nan);
        raw[2500] = 7.0;
        MonitorData data = make_data(
            {make_channel("EW", Direction::EW, std::move(raw), 1.0, 100.0)},
            temp / "plot_single_global.dat");
        PlotRequest request;
        request.x_min = 0.0;
        request.x_max = 4999.0;
        request.time_mode = false;
        request.pixel_width = 50;
        request.max_raw_points = 100;
        const auto series = build_plot_series(data.channels[0], request);
        std::size_t points = 0;
        for (const auto &item : series) {
            points += item.x.size();
            check(item.markers_only, "single global point marker only");
            for (const auto value : item.y) check(value == 7.0, "single global finite value");
        }
        check(points == 1, "single global valid point preserved");
    }
    {
        std::vector<double> raw(10000, std::numeric_limits<double>::quiet_NaN());
        MonitorData data = make_data(
            {make_channel("EW", Direction::EW, std::move(raw), 1.0, 100.0)},
            temp / "plot_global_all_invalid.dat");
        PlotRequest request;
        request.x_min = 0.0;
        request.x_max = 9999.0;
        request.time_mode = false;
        request.pixel_width = 50;
        request.max_raw_points = 100;
        check(build_plot_series(data.channels[0], request).empty(),
              "global all invalid plot has no series");
    }
}

void test_scale(const fs::path &temp) {
    const std::size_t n = 720000;
    std::vector<ChannelData> channels;
    for (const auto direction : {Direction::EW, Direction::NS, Direction::UD}) {
        std::vector<double> raw(n);
        for (std::size_t i = 0; i < n; ++i) raw[i] = static_cast<double>((i % 1000) - 500);
        channels.push_back(make_channel(std::string(direction_name(direction)), direction,
                                        std::move(raw), 100000.0, 200.0));
    }
    MonitorData data = make_data(std::move(channels), temp / "scale_input.dat");
    ExportSettings settings;
    settings.time_column = true;
    const auto target = temp / "scale.csv";
    std::string error;
    const auto begin = std::chrono::steady_clock::now();
    check(write_text_export(data, settings, target, error), "scale export: " + error);
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    std::ifstream in(target, std::ios::binary);
    std::string line;
    std::size_t lines = 0;
    while (std::getline(in, line)) ++lines;
    check(lines == n + 1, "scale row count");
    check(in.eof(), "scale read complete");
    std::cout << "[scale] 720000 x 3 CSV exported in " << elapsed << " s\n";

    PlotRequest request;
    request.x_min = 0.0;
    request.x_max = static_cast<double>(n - 1) / 200.0;
    request.time_mode = true;
    request.origin = selected_origin(data);
    request.pixel_width = 1200;
    const auto series = build_plot_series(data.channels[0], request);
    std::size_t points = 0;
    for (const auto &item : series) points += item.x.size();
    check(points <= 2402, "scale plot points bounded");
}

void test_corrupt_and_settings(const fs::path &data_dir, const fs::path &temp) {
    {
        const auto fake = temp / "fake.dat";
        std::ofstream out(fake);
        out << "this is not a DAT file\n";
    }
    expect_throw([&] { detect_format(temp / "fake.dat"); }, "无法识别", "extension-only fake file");
    ReadOptions wrong_format;
    wrong_format.format = FileFormat::Dat;
    expect_throw([&] { read_monitor_file(temp / "fake.dat", wrong_format); },
                 "DAT", "explicit wrong format");

    {
        std::ifstream in(data_dir / "mseed" / "dat-xm001-gs001-a1-20260126-14.mseed", std::ios::binary);
        std::ofstream out(temp / "truncated.mseed", std::ios::binary);
        std::vector<char> buffer(200);
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        out.write(buffer.data(), in.gcount());
    }
    expect_throw([&] { read_monitor_file(temp / "truncated.mseed"); }, "记录", "truncated mseed");

    {
        std::ofstream out(temp / "empty.mseed", std::ios::binary);
    }
    expect_throw([&] { detect_format(temp / "empty.mseed"); }, "为空", "empty file");

    AppSettings settings;
    settings.dark_theme = true;
    settings.font_scale = 1.25f;
    settings.window_width = 1600;
    settings.window_height = 1000;
    settings.last_input_dir = "/tmp/input";
    settings.last_output_dir = "/tmp/output";
    settings.dat.fallback_enabled = true;
    settings.dat.fallback_sensitivity = 12345.0;
    settings.tdms.fallback_enabled = true;
    settings.tdms.fallback_sensitivity = 23456.0;
    settings.modified_mseed.fallback_enabled = true;
    settings.modified_mseed.fallback_sensitivity = 34567.0;
    settings.export_defaults.format = ExportFormat::Txt;
    settings.export_defaults.include_header = true;
    settings.export_defaults.txt_delimiter = ' ';
    settings.export_defaults.time_column = true;
    settings.export_defaults.unit = OutputUnit::G;
    settings.export_defaults.precision = 12;
    settings.export_defaults.order = {Direction::NS, Direction::EW, Direction::UD};
    settings.batch_overwrite = true;
    const auto path = temp / "settings.json";
    std::string error;
    check(save_settings(path, settings, error), "save settings: " + error);
    std::vector<std::string> warnings;
    const auto loaded = load_settings(path, warnings);
    check(warnings.empty(), "valid settings no warnings");
    check(loaded.dark_theme && near(loaded.font_scale, 1.25) && loaded.window_width == 1600 &&
              loaded.window_height == 1000,
          "settings ui roundtrip");
    check(loaded.dat.fallback_enabled && loaded.tdms.fallback_enabled &&
              loaded.modified_mseed.fallback_enabled &&
              loaded.dat.fallback_sensitivity == 12345.0 &&
              loaded.tdms.fallback_sensitivity == 23456.0 &&
              loaded.modified_mseed.fallback_sensitivity == 34567.0,
          "settings read roundtrip");
    check(loaded.export_defaults.format == ExportFormat::Txt &&
              loaded.export_defaults.include_header && loaded.export_defaults.txt_delimiter == ' ' &&
              loaded.export_defaults.time_column && loaded.export_defaults.unit == OutputUnit::G &&
              loaded.export_defaults.precision == 12 &&
              loaded.export_defaults.order == settings.export_defaults.order && loaded.batch_overwrite,
          "settings export roundtrip");
    const auto options = make_read_options(loaded, FileFormat::Tdms);
    check(options.fallback_tdms == 23456.0, "make read options");

    {
        std::ofstream out(path, std::ios::binary);
        out << "{ invalid json";
    }
    warnings.clear();
    const auto fallback = load_settings(path, warnings);
    check(!warnings.empty(), "corrupt settings warning");
    check(!fallback.dark_theme && fallback.window_width == 1280, "corrupt settings defaults");

    {
        std::ofstream out(path, std::ios::binary);
        out << R"({"read":{"dat":{"fallback_enabled":true,"fallback_sensitivity":null}}})";
    }
    warnings.clear();
    const auto enabled_without_value = load_settings(path, warnings);
    check(enabled_without_value.dat.fallback_enabled &&
              !enabled_without_value.dat.fallback_sensitivity && !warnings.empty(),
          "fallback enabled without value");
    check(!make_read_options(enabled_without_value, FileFormat::Dat).fallback_dat,
          "enabled without value is not used");

    {
        std::ofstream out(path, std::ios::binary);
        out << R"({"ui":{"font_scale":-5,"window_width":"bad"},"export":{"precision":99,"order":["EW","NS","XX"]},"read":{"dat":{"fallback_sensitivity":-1}}})";
    }
    warnings.clear();
    const auto invalid = load_settings(path, warnings);
    check(warnings.size() >= 4, "invalid settings warnings");
    check(invalid.window_width == 1280 && invalid.export_defaults.precision == 17 &&
              !invalid.dat.fallback_sensitivity,
          "invalid settings fallback");
}

void test_settings_rename_compat(const fs::path &temp) {
    const auto root = temp / "settings_rename";
    fs::create_directories(root);
    const auto new_path = root / "MDConvert" / "settings.json";
    const auto legacy_path = root / "MonitoringDataConverter" / "settings.json";
    AppSettings legacy_settings;
    legacy_settings.dark_theme = true;
    legacy_settings.window_width = 1500;
    legacy_settings.window_height = 950;
    std::string error;
    check(save_settings(legacy_path, legacy_settings, error),
          "save legacy settings: " + error);

    // 新位置不存在时读取旧位置配置，且不删除旧文件。
    std::vector<std::string> warnings;
    check(!fs::exists(new_path), "new settings absent before migration");
    const auto fallback = load_settings_with_legacy(new_path, legacy_path, warnings);
    check(fallback.dark_theme && fallback.window_width == 1500 &&
              fallback.window_height == 950,
          "legacy settings read when new missing");
    check(!warnings.empty() && warnings.front().find("旧位置配置") != std::string::npos,
          "legacy settings read notice");
    check(fs::exists(legacy_path), "legacy settings retained after read");

    // 正常保存写入新位置，旧配置继续保留。
    check(save_settings(new_path, fallback, error), "save migrated settings: " + error);
    check(fs::exists(new_path) && fs::exists(legacy_path),
          "migration writes new config and keeps legacy");

    // 新位置已有有效配置时优先使用新配置，不被旧配置覆盖。
    AppSettings new_settings = fallback;
    new_settings.window_width = 1700;
    new_settings.window_height = 1000;
    check(save_settings(new_path, new_settings, error), "save new settings: " + error);
    warnings.clear();
    const auto prefer_new = load_settings_with_legacy(new_path, legacy_path, warnings);
    check(prefer_new.window_width == 1700 && prefer_new.window_height == 1000 &&
              warnings.empty(),
          "new settings take precedence over legacy");

    // 旧位置配置损坏时不阻止启动、使用默认值，且不删除旧文件。
    const auto corrupt_new = root / "corrupt_new" / "settings.json";
    const auto corrupt_legacy = root / "corrupt_legacy" / "settings.json";
    fs::create_directories(corrupt_legacy.parent_path());
    {
        std::ofstream out(corrupt_legacy, std::ios::binary);
        out << "{ invalid json";
    }
    warnings.clear();
    const auto corrupt = load_settings_with_legacy(corrupt_new, corrupt_legacy, warnings);
    check(!warnings.empty(), "corrupt legacy settings warned");
    check(corrupt.window_width == 1280 && corrupt.window_height == 860,
          "corrupt legacy settings fall back to defaults");
    check(fs::exists(corrupt_legacy), "corrupt legacy settings not deleted");

    check(config_directory().filename() == "MDConvert", "new config directory name");
    check(legacy_config_directory().filename() == "MonitoringDataConverter",
          "legacy config directory name");
}

void test_zero_sensitivity_and_quantity(const fs::path &data_dir, const fs::path &temp) {
    const auto source_path = data_dir / "mseed" / "dat-xm001-gs001-a1-20260126-14.mseed";
    std::vector<char> bytes;
    {
        std::ifstream in(source_path, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    check(bytes.size() % 256 == 0 && !bytes.empty(), "mseed source size");
    const auto write_patched = [&](const fs::path &path, const std::function<void(std::vector<char> &)> &patch) {
        auto copy = bytes;
        patch(copy);
        std::ofstream out(path, std::ios::binary);
        out.write(copy.data(), static_cast<std::streamsize>(copy.size()));
    };
    const auto patch_raw = [](std::vector<char> &data, std::uint32_t raw) {
        for (std::size_t off = 0; off + 64 <= data.size(); off += 256) {
            data[off + 60] = static_cast<char>((raw >> 24) & 0xff);
            data[off + 61] = static_cast<char>((raw >> 16) & 0xff);
            data[off + 62] = static_cast<char>((raw >> 8) & 0xff);
            data[off + 63] = static_cast<char>(raw & 0xff);
        }
    };

    // 标准 v2 + Modified 扩展、维度为加速度但灵敏度为零：扩展仍应被识别，
    // 物理量保持加速度，只把灵敏度视为缺失，等待手动/备用值补充。
    const auto zero_path = temp / "zero_sensitivity.mseed";
    write_patched(zero_path, [&](std::vector<char> &data) { patch_raw(data, 0xC0000000u); });
    const auto zero = read_monitor_file(zero_path);
    check(zero.channels.size() == 3, "zero sensitivity channels");
    for (const auto &channel : zero.channels) {
        check(channel.quantity == Quantity::Acceleration &&
                  channel.file_quantity == Quantity::Acceleration,
              "zero sensitivity keeps acceleration quantity");
        check(!channel.file_sensitivity && !channel.sensitivity, "zero sensitivity is missing");
        check(!channel.converted, "zero sensitivity unconverted");
    }
    check(zero.channels[0].file_direction == Direction::NS, "zero sensitivity file direction");
    const auto issues = current_data_issues(zero);
    check(!issues.empty() &&
              std::any_of(issues.begin(), issues.end(), [](const auto &text) {
                  return text.find("灵敏度") != std::string::npos;
              }),
          "zero sensitivity current issue");
    ReadOptions zero_options;
    zero_options.fallback_mseed = 12345.413;
    const auto zero_fallback = read_monitor_file(zero_path, zero_options);
    check(zero_fallback.channels[0].sensitivity == 12345.413 &&
              zero_fallback.channels[0].sensitivity_origin == "默认" &&
              zero_fallback.channels[0].converted && !zero_fallback.channels[0].file_sensitivity,
          "zero sensitivity fallback conversion");
    check(current_data_issues(zero_fallback).empty(), "fallback resolves current issues");

    // 手动灵敏度始终从原始计数重新换算，不改变原始样本或文件灵敏度。
    MonitorData manual = zero;
    const double original_first = manual.channels[0].raw_samples[0];
    manual.channels[0].sensitivity = 50000.0;
    manual.channels[0].sensitivity_origin = "手动";
    recompute_channel(manual.channels[0], OutputUnit::Mps2);
    check(manual.channels[0].converted &&
              near(manual.channels[0].physical_samples[0], original_first / 50000.0) &&
              manual.channels[0].raw_samples[0] == original_first &&
              !manual.channels[0].file_sensitivity,
          "manual sensitivity from raw counts");

    // 没有设备扩展字符的标准 v2 记录保持物理量未知，不能自动按加速度换算；
    // 只有在当前文件中明确确认后才能进入换算路径。
    const auto no_extension_path = temp / "no_extension.mseed";
    write_patched(no_extension_path, [](std::vector<char> &data) {
        for (std::size_t off = 0; off + 64 <= data.size(); off += 256) {
            data[off + 56] = 'X';
            data[off + 57] = 'Y';
            data[off + 58] = 'Z';
        }
    });
    const auto no_extension = read_monitor_file(no_extension_path);
    const auto &unknown = no_extension.channels[0];
    check(unknown.quantity == Quantity::Unknown && unknown.file_quantity == Quantity::Unknown &&
              unknown.sample_kind == SampleKind::Counts && !unknown.converted,
          "no extension keeps quantity unknown");
    const auto unknown_issues = current_data_issues(no_extension);
    check(std::any_of(unknown_issues.begin(), unknown_issues.end(), [](const auto &text) {
              return text.find("物理量未指定") != std::string::npos;
          }),
          "unknown quantity current issue");
    MonitorData single;
    single.source = no_extension.source;
    single.format = no_extension.format;
    single.channels.push_back(unknown);
    single.channels[0].quantity = Quantity::Acceleration; // 用户在参数弹窗中明确确认
    single.channels[0].sensitivity = 50000.0;
    single.channels[0].sensitivity_origin = "手动";
    recompute_conversion(single, OutputUnit::Mps2);
    check(single.channels[0].converted &&
              near(single.channels[0].physical_samples[0], unknown.raw_samples[0] / 50000.0),
          "manual quantity confirmation converts");
    check(current_data_issues(single).empty(), "manual confirmation resolves issue");

    // TDMS 的 Sen 缺失/无效同样保持加速度计数语义，并可由备用值或手动补充。
    {
        const auto tdms_path = data_dir / "tdms" / "S01_20260820_110000_000_SIT_PYL06.tdms";
        std::ifstream in(tdms_path, std::ios::binary);
        std::vector<char> tdms_bytes((std::istreambuf_iterator<char>(in)),
                                     std::istreambuf_iterator<char>());
        const char patterns[2][8] = {
            {0, 0, 0, 0, static_cast<char>(0xd0), 0x12, 0x63, 0x41},
            {0, 0, 0, 0, static_cast<char>(0xd0), 0x12, 0x53, 0x41},
        };
        for (const auto &pattern : patterns) {
            const auto found = std::search(tdms_bytes.begin(), tdms_bytes.end(), std::begin(pattern),
                                           std::end(pattern));
            check(found != tdms_bytes.end(), "TDMS Sen pattern located");
            std::fill(found, found + 8, 0);
        }
        const auto zero_tdms_path = temp / "zero_sen.tdms";
        {
            std::ofstream out(zero_tdms_path, std::ios::binary);
            out.write(tdms_bytes.data(), static_cast<std::streamsize>(tdms_bytes.size()));
        }
        const auto tdms = read_monitor_file(zero_tdms_path);
        check(tdms.channels.size() == 3, "TDMS zero Sen channels");
        for (const auto &channel : tdms.channels) {
            check(channel.quantity == Quantity::Acceleration &&
                      channel.file_quantity == Quantity::Acceleration &&
                      channel.sample_kind == SampleKind::Counts,
                  "TDMS zero Sen keeps acceleration quantity");
            check(!channel.file_sensitivity && !channel.sensitivity && !channel.converted,
                  "TDMS zero Sen missing sensitivity");
        }
        const auto tdms_issues = current_data_issues(tdms);
        check(std::any_of(tdms_issues.begin(), tdms_issues.end(), [](const auto &text) {
                  return text.find("灵敏度") != std::string::npos;
              }),
              "TDMS zero Sen current issue");
        ReadOptions tdms_options;
        tdms_options.fallback_tdms = 54321.0;
        const auto tdms_fallback = read_monitor_file(zero_tdms_path, tdms_options);
        check(tdms_fallback.channels[0].sensitivity == 54321.0 &&
                  tdms_fallback.channels[0].sensitivity_origin == "默认" &&
                  tdms_fallback.channels[0].converted &&
                  current_data_issues(tdms_fallback).empty(),
              "TDMS zero Sen fallback conversion");
    }

    // 已知为速度的设备记录不得被静默当作加速度换算。
    const auto velocity_path = temp / "velocity.mseed";
    write_patched(velocity_path, [&](std::vector<char> &data) { patch_raw(data, 0x804C4B40u); });
    const auto velocity = read_monitor_file(velocity_path);
    check(velocity.channels[0].quantity == Quantity::Velocity &&
              velocity.channels[0].file_quantity == Quantity::Velocity &&
              !velocity.channels[0].converted,
          "velocity quantity preserved");
    const auto velocity_issues = current_data_issues(velocity);
    check(std::any_of(velocity_issues.begin(), velocity_issues.end(), [](const auto &text) {
              return text.find("速度") != std::string::npos;
          }),
          "velocity current issue");
    MonitorData velocity_single;
    velocity_single.source = velocity.source;
    velocity_single.format = velocity.format;
    velocity_single.channels.push_back(velocity.channels[0]);
    velocity_single.channels[0].direction = Direction::EW;
    recompute_conversion(velocity_single, OutputUnit::Mps2);
    const auto velocity_plan = plan_export(velocity_single, ExportSettings{});
    check(!velocity_plan.ok &&
              std::any_of(velocity_plan.errors.begin(), velocity_plan.errors.end(),
                          [](const auto &text) { return text.find("速度") != std::string::npos; }),
          "velocity export rejected");
}

void test_time_precision(const fs::path &temp) {
    struct Case {
        double fs;
        std::size_t rows;
        int decimals;
        const char *first[4];
    };
    const Case cases[] = {
        {50.0, 4, 2, {"0.00", "0.02", "0.04", "0.06"}},
        {100.0, 360000, 2, {"0.00", "0.01", "0.02", "0.03"}},
        {128.0, 4, 7, {"0.0000000", "0.0078125", "0.0156250", "0.0234375"}},
        {200.0, 4, 3, {"0.000", "0.005", "0.010", "0.015"}},
        {250.0, 4, 3, {"0.000", "0.004", "0.008", "0.012"}},
        {500.0, 4, 3, {"0.000", "0.002", "0.004", "0.006"}},
        {1000.0, 4, 3, {"0.000", "0.001", "0.002", "0.003"}},
        {60.0, 360000, 6, {"0.000000", "0.016667", "0.033333", "0.050000"}},
    };
    for (const auto &item : cases) {
        const auto format = choose_time_format(item.fs, item.rows);
        check(format.has_value(), "time format exists");
        check(format->decimals == item.decimals, "time decimals for fs " + std::to_string(item.fs));
        for (std::size_t i = 0; i < 4; ++i) {
            std::string text;
            check(append_relative_time(text, i, item.fs, *format), "time append");
            check(text == item.first[i], "time text for fs " + std::to_string(item.fs));
        }
    }
    {
        const auto format = choose_time_format(100.0, 360000);
        std::string last;
        check(format && append_relative_time(last, 359999, 100.0, *format), "long time append");
        check(last == "3599.99", "100 Hz last time 3599.99");
        const auto format60 = choose_time_format(60.0, 360000);
        std::string last60;
        check(format60 && append_relative_time(last60, 359999, 60.0, *format60), "60 Hz long append");
        check(last60 == "5999.983333", "60 Hz last time fixed decimals");
    }
    check(!choose_time_format(1e12, 10).has_value(), "too small interval rejected");
    check(!choose_time_format(0.0, 10).has_value(), "invalid sample rate rejected");

    // CSV 使用同一时间规则，通道数值精度设置不改变时间小数位数。
    MonitorData data = make_data({make_channel("EW", Direction::EW, {1, 2, 3, 4}, 1.0, 60.0)},
                                 temp / "time_input.dat");
    ExportSettings settings;
    settings.time_column = true;
    settings.precision = 3;
    const auto target = temp / "time_60hz.csv";
    std::string error;
    check(write_text_export(data, settings, target, error), "60 Hz time CSV: " + error);
    check(read_text(target) == "EW,Time\n1,0.000000\n2,0.016667\n3,0.033333\n4,0.050000\n",
          "60 Hz CSV time content");

    // 悬浮提示使用的通用时间值格式：按需小数位、去除无意义尾零；绝对时间保留
    // 纳秒精度并去除尾零，不改变导出时间列。
    check(format_time_value(1263.53, 2) == "1263.53", "hover time value 100 Hz");
    check(format_time_value(0.005, 3) == "0.005", "hover time value 200 Hz");
    check(format_time_value(0.0078125, 7) == "0.0078125", "hover time value 128 Hz");
    check(format_time_value(0.0, 2) == "0", "hover time value zero trimming");
    check(format_time_value(1.2300, 4) == "1.23", "hover time value trailing zero trimming");
    using namespace std::chrono;
    const TimePoint trimmed = TimePoint{seconds{0}} + milliseconds{530};
    check(format_time_trimmed(trimmed) == "1970-01-01 00:00:00.53 UTC",
          "trimmed absolute time");
    const TimePoint nanos = TimePoint{seconds{0}} + nanoseconds{7'812'500};
    check(format_time_trimmed(nanos) == "1970-01-01 00:00:00.0078125 UTC",
          "trimmed absolute nanosecond time");
}

void test_invalid_samples_and_policies(const fs::path &temp) {
    const auto tdms_path = temp / "invalid_samples.tdms";
    write_tdms_with_nonfinite(tdms_path);
    const auto data = read_monitor_file(tdms_path);
    check(data.channels.size() == 3, "TDMS nonfinite channels");
    check(data.format == FileFormat::Tdms, "TDMS nonfinite format");
    const auto &ns = channel_by_code(data, "N");
    check(ns.raw_validity.total_count == 5 && ns.raw_validity.nan_count == 1 &&
              ns.raw_validity.positive_inf_count == 1 &&
              ns.raw_validity.negative_inf_count == 1 &&
              ns.raw_validity.invalid_count() == 3 && ns.raw_validity.finite_count() == 2,
          "raw validity counts");
    check(ns.raw_validity.has_finite && near(ns.raw_validity.finite_min, 1.0) &&
              near(ns.raw_validity.finite_max, 5.0),
          "raw finite range ignores nonfinite");
    check(ns.display_validity.nan_count == 1 && ns.display_validity.positive_inf_count == 1 &&
              ns.display_validity.negative_inf_count == 1 &&
              ns.display_validity.invalid_count() == 3 && ns.converted,
          "display validity counts");
    check(ns.display_validity.has_finite &&
              near(ns.display_validity.finite_min, 1.0 / 2000.0) &&
              near(ns.display_validity.finite_max, 5.0 / 2000.0),
          "display finite range");
    check(std::any_of(data.warnings.begin(), data.warnings.end(), [](const auto &text) {
              return text.find("原始样本包含 3 个非有限值") != std::string::npos &&
                     text.find("NaN 1、+Inf 1、-Inf 1") != std::string::npos;
          }),
          "raw nonfinite read warning");
    const auto issues = current_data_issues(data);
    check(std::any_of(issues.begin(), issues.end(), [](const auto &text) {
              return text.find("当前输出包含 3 个无效样本") != std::string::npos;
          }),
          "current output invalid issue");

    const auto raw_before = ns.raw_samples;
    const auto physical_before = ns.physical_samples;
    const auto display_before = ns.display_samples;
    const auto same_bits = [](const std::vector<double> &a, const std::vector<double> &b) {
        return a.size() == b.size() &&
               std::equal(a.begin(), a.end(), b.begin(), [](double x, double y) {
                   return std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);
               });
    };

    ExportSettings settings;
    const auto reject_plan = plan_export(data, settings);
    check(!reject_plan.ok && reject_plan.invalid_sample_count == 3 &&
              reject_plan.invalid_channel_names.size() == 1 &&
              reject_plan.invalid_channel_names[0].find("/'Data'/'N'") != std::string::npos,
          "default reject plan reports invalid samples");
    const auto reject_target = temp / "invalid_reject.csv";
    std::string error;
    check(!write_text_export(data, settings, reject_target, error),
          "default reject blocks nonfinite export");
    check(error.find("异常值处理") != std::string::npos, "default reject message");
    check(!fs::exists(reject_target), "default reject leaves no formal output");

    settings.invalid_policy = InvalidSamplePolicy::WriteNaN;
    check(plan_export(data, settings).ok, "NaN policy permits export");
    const auto nan_target = temp / "invalid_nan.csv";
    std::size_t replaced = 0;
    check(write_text_export(data, settings, nan_target, error, &replaced),
          "NaN policy export: " + error);
    check(replaced == 3, "NaN policy replaced count");
    {
        std::istringstream in(read_text(nan_target));
        std::vector<std::string> lines;
        std::string line;
        while (std::getline(in, line)) lines.push_back(line);
        check(lines.size() == 6, "NaN policy row count");
        for (std::size_t row = 2; row <= 4; ++row) {
            const auto cells = split(lines[row], ',');
            check(cells.size() == 3 && cells[1] == "NaN", "NaN literal cell");
        }
    }

    settings.invalid_policy = InvalidSamplePolicy::WriteZero;
    check(plan_export(data, settings).ok, "zero policy permits export");
    const auto zero_target = temp / "invalid_zero.csv";
    replaced = 0;
    check(write_text_export(data, settings, zero_target, error, &replaced),
          "zero policy export: " + error);
    check(replaced == 3, "zero policy replaced count");
    {
        std::istringstream in(read_text(zero_target));
        std::vector<std::string> lines;
        std::string line;
        while (std::getline(in, line)) lines.push_back(line);
        check(lines.size() == 6, "zero policy row count");
        for (std::size_t row = 2; row <= 4; ++row) {
            const auto cells = split(lines[row], ',');
            check(cells.size() == 3 && cells[1] == "0", "zero literal cell");
        }
    }
    const auto &ns_after = channel_by_code(data, "N");
    check(same_bits(ns_after.raw_samples, raw_before) &&
              same_bits(ns_after.physical_samples, physical_before) &&
              same_bits(ns_after.display_samples, display_before) &&
              ns_after.raw_validity.invalid_count() == 3 &&
              ns_after.display_validity.invalid_count() == 3,
          "raw and converted data unchanged by export policies");

    // 未选中的异常通道不阻止正常通道导出。
    auto unselected = data;
    channel_by_code(unselected, "N").selected = false;
    const auto unselected_plan = plan_export(unselected, ExportSettings{});
    check(unselected_plan.ok && unselected_plan.invalid_sample_count == 0,
          "unselected invalid channel does not block export");

    // 替换策略不放宽灵敏度等既有条件。
    auto missing_sensitivity = data;
    auto &missing_ns = channel_by_code(missing_sensitivity, "N");
    missing_ns.sensitivity.reset();
    missing_ns.sensitivity_origin.clear();
    recompute_conversion(missing_sensitivity, OutputUnit::Mps2);
    const auto blocked = plan_export(missing_sensitivity, settings);
    check(!blocked.ok &&
              std::any_of(blocked.errors.begin(), blocked.errors.end(), [](const auto &text) {
                  return text.find("灵敏度") != std::string::npos;
              }),
          "replacement policy does not bypass missing sensitivity");

    // 有限原始样本在换算时溢出为 Inf，应区别于原始数据本身含异常的情况。
    MonitorData overflow = make_data(
        {make_channel("EW", Direction::EW, {1e308}, 1e-10, 2.0)}, temp / "overflow_input.dat");
    const auto &overflow_channel = overflow.channels[0];
    check(overflow_channel.raw_validity.invalid_count() == 0 &&
              overflow_channel.raw_validity.has_finite &&
              overflow_channel.display_validity.invalid_count() == 1 &&
              overflow_channel.display_validity.positive_inf_count == 1,
          "conversion overflow classification");
    const auto overflow_issues = current_data_issues(overflow);
    check(std::any_of(overflow_issues.begin(), overflow_issues.end(), [](const auto &text) {
              return text.find("换算新增 1 个") != std::string::npos;
          }),
          "conversion overflow current issue");
    check(!plan_export(overflow, ExportSettings{}).ok, "conversion overflow rejected by default");
    ExportSettings overflow_settings;
    overflow_settings.invalid_policy = InvalidSamplePolicy::WriteNaN;
    check(plan_export(overflow, overflow_settings).ok,
          "conversion overflow allowed with NaN policy");

    // 数值在最终输出单位换算时溢出：检查必须针对最终输出单位，而不能只看当前缓存。
    MonitorData unit_overflow = make_data(
        {make_channel("EW", Direction::EW, {1e308}, 1.0, 2.0)}, temp / "unit_overflow.dat");
    ExportSettings cm_settings;
    cm_settings.unit = OutputUnit::Cmps2;
    const auto cm_plan = plan_export(unit_overflow, cm_settings);
    check(!cm_plan.ok && cm_plan.invalid_sample_count == 1,
          "final output unit overflow rejected");
    cm_settings.invalid_policy = InvalidSamplePolicy::WriteNaN;
    check(plan_export(unit_overflow, cm_settings).ok,
          "final output unit overflow allowed with NaN policy");

    // 批量任务使用同一写出逻辑和替换统计。
    {
        settings.invalid_policy = InvalidSamplePolicy::WriteNaN;
        const auto out_dir = temp / "batch_invalid_nan";
        fs::create_directories(out_dir);
        BatchJobOptions options;
        options.inputs = {tdms_path};
        options.output_directory = out_dir;
        options.export_settings = settings;
        auto items = plan_batch_items(options);
        run_batch_job(options, items, std::stop_token{});
        check(items.size() == 1 && items[0].status == BatchStatus::Succeeded,
              "batch invalid export succeeds with NaN policy");
        check(items[0].invalid_replaced == 3 &&
                  items[0].message.find("替换 3 个异常单元格") != std::string::npos,
              "batch invalid replacement count and message");
        check(read_text(items[0].output) == read_text(nan_target),
              "batch and single NaN export match");
    }
    {
        const auto out_dir = temp / "batch_invalid_reject";
        fs::create_directories(out_dir);
        BatchJobOptions options;
        options.inputs = {tdms_path};
        options.output_directory = out_dir;
        auto items = plan_batch_items(options);
        run_batch_job(options, items, std::stop_token{});
        check(items.size() == 1 && items[0].status == BatchStatus::Failed,
              "batch invalid export fails by default");
        check(items[0].message.find("异常值处理") != std::string::npos,
              "batch reject reason mentions invalid policy");
        check(!fs::exists(items[0].output), "batch reject leaves no output");
    }
}

void test_batch_conversion(const fs::path &data_dir, const fs::path &temp) {
    const auto dat_path = data_dir / "dat" / "SNFEY052026061400.dat";
    const auto root = temp / "batch";
    const auto in_dir = root / "in";
    const auto out_dir = root / "out";
    fs::create_directories(in_dir);
    fs::create_directories(out_dir);
    const auto good = in_dir / "in_good.dat";
    const auto bad = in_dir / "in_bad.dat";
    const auto existing = in_dir / "existing.dat";
    fs::copy_file(dat_path, good, fs::copy_options::overwrite_existing);
    fs::copy_file(dat_path, existing, fs::copy_options::overwrite_existing);
    {
        std::ofstream out(bad, std::ios::binary);
        out << "not a monitoring file";
    }
    const auto existing_output = out_dir / "b_existing_0003.csv";
    {
        std::ofstream out(existing_output, std::ios::binary);
        out << "sentinel";
    }

    BatchJobOptions options;
    options.inputs = {good, bad, existing};
    options.output_directory = out_dir;
    options.input_format = FileFormat::Auto;
    options.export_settings = ExportSettings{};
    options.export_settings.time_column = true;
    options.naming = BatchNaming{"b_", "", true};
    options.overwrite = false;
    const auto planned = plan_batch_items(options);
    check(planned.size() == 3, "batch planned count");
    check(planned[0].output == out_dir / "b_in_good_0001.csv", "batch output name 1");
    check(planned[1].output == out_dir / "b_in_bad_0002.csv", "batch output name 2");
    check(planned[2].output == out_dir / "b_existing_0003.csv", "batch output name 3");

    auto items = planned;
    std::size_t updates = 0;
    run_batch_job(options, items, std::stop_token{}, [&](std::size_t, const BatchItem &item) {
        ++updates;
        check(item.status != BatchStatus::Pending, "batch update status");
    });
    check(updates >= 6, "batch progress updates");
    check(items[0].status == BatchStatus::Succeeded, "batch good succeeded");
    check(items[1].status == BatchStatus::Failed, "batch bad failed");
    check(items[1].message.find("DAT") != std::string::npos ||
              items[1].message.find("识别") != std::string::npos,
          "batch bad reason");
    check(items[2].status == BatchStatus::Skipped, "batch existing skipped");
    check(items[2].message.find("已存在") != std::string::npos, "batch skipped reason");
    check(fs::exists(items[0].output), "batch good output exists");
    check(!fs::exists(items[1].output), "batch bad output absent");
    check(read_text(existing_output) == "sentinel", "batch existing not overwritten");

    // 批量导出与单文件导出结果一致。
    {
        const auto data = read_monitor_file(good);
        ExportSettings single_settings;
        single_settings.time_column = true;
        const auto single_path = out_dir / "single.csv";
        std::string error;
        check(write_text_export(data, single_settings, single_path, error), "batch reference export");
        check(read_text(items[0].output) == read_text(single_path), "batch equals single export");
    }

    // 任务内输出路径冲突：即使允许覆盖也不能静默覆盖同批另一个结果。
    {
        const auto a_dir = root / "a";
        const auto b_dir = root / "b";
        const auto collision_out = root / "collision_out";
        fs::create_directories(a_dir);
        fs::create_directories(b_dir);
        fs::create_directories(collision_out);
        const auto a = a_dir / "dup.dat";
        const auto b = b_dir / "dup.dat";
        fs::copy_file(dat_path, a, fs::copy_options::overwrite_existing);
        fs::copy_file(dat_path, b, fs::copy_options::overwrite_existing);
        BatchJobOptions collision_options;
        collision_options.inputs = {a, b};
        collision_options.output_directory = collision_out;
        collision_options.export_settings = ExportSettings{};
        collision_options.overwrite = true;
        auto collision_items = plan_batch_items(collision_options);
        check(collision_items.size() == 2, "collision planned");
        check(collision_items[0].status == BatchStatus::Pending, "collision first pending");
        check(collision_items[1].status == BatchStatus::Skipped, "collision second skipped");
        check(collision_items[1].message.find("冲突") != std::string::npos, "collision reason");
        run_batch_job(collision_options, collision_items, std::stop_token{});
        check(collision_items[0].status == BatchStatus::Succeeded, "collision first succeeded");
        check(collision_items[1].status == BatchStatus::Skipped, "collision second remains skipped");
    }

    // 取消：当前文件安全结束；本测试在开始时即请求停止，所有项均未执行。
    {
        const auto cancel_out = root / "cancel_out";
        fs::create_directories(cancel_out);
        BatchJobOptions cancel_options = options;
        cancel_options.inputs = {good, existing};
        cancel_options.output_directory = cancel_out;
        std::stop_source source;
        source.request_stop();
        auto cancel_items = plan_batch_items(cancel_options);
        run_batch_job(cancel_options, cancel_items, source.get_token());
        check(cancel_items.size() == 2, "cancel planned");
        check(cancel_items[0].status == BatchStatus::NotRun &&
                  cancel_items[1].status == BatchStatus::NotRun,
              "cancel marks not run");
        check(cancel_items[0].message.find("未执行") != std::string::npos, "cancel reason");
        check(!fs::exists(cancel_out / "b_in_good_0001.csv"), "cancel wrote no output");
    }

    // 覆盖已有文件：批量覆盖选项生效。
    {
        const auto overwrite_out = root / "overwrite_out";
        fs::create_directories(overwrite_out);
        const auto target = overwrite_out / "in_good.csv";
        {
            std::ofstream out(target, std::ios::binary);
            out << "old";
        }
        BatchJobOptions overwrite_options = options;
        overwrite_options.inputs = {good};
        overwrite_options.output_directory = overwrite_out;
        overwrite_options.naming = BatchNaming{};
        overwrite_options.naming.use_sequence = false;
        overwrite_options.overwrite = true;
        auto overwrite_items = plan_batch_items(overwrite_options);
        check(overwrite_items[0].output == target, "batch overwrite target name");
        run_batch_job(overwrite_options, overwrite_items, std::stop_token{});
        check(overwrite_items[0].status == BatchStatus::Succeeded, "batch overwrite succeeds");
        std::ifstream in(target, std::ios::binary);
        std::string header;
        std::getline(in, header);
        check(header == "EW,NS,UD,Time", "batch overwrite replaced content");
    }
}

void test_batch_naming() {
    BatchNaming naming{"pre_", "_suf", true};
    const auto out = make_batch_output_path(fs::path("dir/SNFEY.dat"), 7, fs::path("out"), ExportFormat::Csv,
                                            naming);
    check(out == fs::path("out/pre_SNFEY_0007_suf.csv"), "batch naming csv");
    const auto txt = make_batch_output_path(fs::path("dir/SNFEY.dat"), 1, fs::path("out"), ExportFormat::Txt,
                                            BatchNaming{"", "", false});
    check(txt == fs::path("out/SNFEY.txt"), "batch naming default txt");
    check(validate_batch_naming(BatchNaming{"bad/", "", false}).has_value(), "batch naming slash");
    check(validate_batch_naming(BatchNaming{"", "bad*", false}).has_value(), "batch naming star");
    check(validate_batch_naming(BatchNaming{"ok_", "-v1", false}).has_value() == false,
          "batch naming valid");
    check(direction_order_name({Direction::NS, Direction::EW, Direction::UD}) == "NS / EW / UD",
          "order name");
}
} // namespace

int main(int argc, char **argv) {
    const fs::path project_dir = argc > 1 ? fs::path(argv[1]) : fs::current_path();
    const fs::path data_dir = project_dir / "resource" / "data";
    const fs::path temp = fs::temp_directory_path() /
                          ("mdconvert_tests_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        fs::create_directories(temp);
        test_sit_fixture(project_dir);
        test_real_samples(data_dir, temp);
        test_unit_and_sensitivity();
        test_synthetic_exports(temp);
        test_time_precision(temp);
        test_invalid_samples_and_policies(temp);
        test_zero_sensitivity_and_quantity(data_dir, temp);
        test_real_export(data_dir, temp);
        test_plot_points(data_dir);
        test_invalid_plot_points(temp);
        test_scale(temp);
        test_corrupt_and_settings(data_dir, temp);
        test_settings_rename_compat(temp);
        test_batch_naming();
        test_batch_conversion(data_dir, temp);
        std::cout << "PASS: " << checks << " checks\n";
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        std::error_code ec;
        fs::remove_all(temp, ec);
        return 1;
    }
    std::error_code ec;
    fs::remove_all(temp, ec);
    return 0;
}
