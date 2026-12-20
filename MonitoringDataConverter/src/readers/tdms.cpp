// TDMS 段结构、原始数据索引与数值解码适配自 REST (rest_data) 的
// formats/tdms/tdms_reader.cpp（MIT，见 licenses/REST-data-MIT.txt）。
// 支持：TDMS 4712/4713、小端、非交错、非 DAQmx、一维数值/时间戳原始通道。
// 已知设备文件中 SRate、Sen 以原始通道形式保存于 /'Parmt'/ 下，数据通道为
// /'Data'/'N'、/'Data'/'E'、/'Data'/'Z'，时间通道为 /'Data'/'Time'。

#include "readers.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace mdc::detail {
namespace {

enum class TdmsType : std::uint32_t {
    Int8 = 0x01,
    Int16 = 0x02,
    Int32 = 0x03,
    Int64 = 0x04,
    UInt8 = 0x05,
    UInt16 = 0x06,
    UInt32 = 0x07,
    UInt64 = 0x08,
    Float32 = 0x09,
    Float64 = 0x0A,
    String = 0x20,
    Boolean = 0x21,
    Timestamp = 0x44,
};

struct Timestamp {
    std::int64_t seconds_since_1904{};
    std::uint64_t fraction{};
};

constexpr std::uint32_t kTocMetaData = 0x02;
constexpr std::uint32_t kTocNewObjList = 0x04;
constexpr std::uint32_t kTocRawData = 0x08;
constexpr std::uint32_t kTocInterleaved = 0x20;
constexpr std::uint32_t kTocBigEndian = 0x40;
constexpr std::uint32_t kTocDaqmx = 0x80;
constexpr std::uint32_t kNoRawData = 0xFFFFFFFFu;
constexpr std::uint32_t kReuseRawData = 0u;
constexpr std::uint64_t kUnknownNextOffset = std::numeric_limits<std::uint64_t>::max();
constexpr std::int64_t kTdmsToUnixSeconds = 2082844800LL;

std::uint16_t le16(const std::uint8_t *p) {
    return static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8));
}
std::int16_t le_i16(const std::uint8_t *p) { return static_cast<std::int16_t>(le16(p)); }
std::uint32_t le32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
std::int32_t le_i32(const std::uint8_t *p) { return static_cast<std::int32_t>(le32(p)); }
std::uint64_t le64(const std::uint8_t *p) {
    return static_cast<std::uint64_t>(le32(p)) | (static_cast<std::uint64_t>(le32(p + 4)) << 32);
}
std::int64_t le_i64(const std::uint8_t *p) { return static_cast<std::int64_t>(le64(p)); }
float le_f32(const std::uint8_t *p) {
    const auto bits = le32(p);
    float value{};
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}
double le_f64(const std::uint8_t *p) {
    const auto bits = le64(p);
    double value{};
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

std::string type_name(TdmsType type) {
    switch (type) {
        case TdmsType::Int8: return "int8";
        case TdmsType::Int16: return "int16";
        case TdmsType::Int32: return "int32";
        case TdmsType::Int64: return "int64";
        case TdmsType::UInt8: return "uint8";
        case TdmsType::UInt16: return "uint16";
        case TdmsType::UInt32: return "uint32";
        case TdmsType::UInt64: return "uint64";
        case TdmsType::Float32: return "float32";
        case TdmsType::Float64: return "float64";
        case TdmsType::String: return "string";
        case TdmsType::Boolean: return "boolean";
        case TdmsType::Timestamp: return "timestamp";
    }
    std::ostringstream oss;
    oss << "未知类型(0x" << std::hex << static_cast<std::uint32_t>(type) << ")";
    return oss.str();
}

std::size_t fixed_type_size(TdmsType type) {
    switch (type) {
        case TdmsType::Int8:
        case TdmsType::UInt8:
        case TdmsType::Boolean:
            return 1;
        case TdmsType::Int16:
        case TdmsType::UInt16:
            return 2;
        case TdmsType::Int32:
        case TdmsType::UInt32:
        case TdmsType::Float32:
            return 4;
        case TdmsType::Int64:
        case TdmsType::UInt64:
        case TdmsType::Float64:
            return 8;
        case TdmsType::Timestamp:
            return 16;
        case TdmsType::String:
            return 0;
    }
    return 0;
}

bool is_numeric_scalar(TdmsType type) {
    return type != TdmsType::String && type != TdmsType::Boolean && type != TdmsType::Timestamp;
}

std::uint64_t checked_mul(std::uint64_t a, std::uint64_t b, const char *what) {
    if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a)
        throw std::runtime_error(std::string("TDMS 计算 ") + what + " 时尺寸溢出");
    return a * b;
}

class BufferReader {
public:
    explicit BufferReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    std::size_t remaining() const noexcept { return bytes_.size() - pos_; }

    std::uint8_t u8() {
        require(1);
        return bytes_[pos_++];
    }
    std::uint16_t u16() {
        require(2);
        const auto v = le16(bytes_.data() + pos_);
        pos_ += 2;
        return v;
    }
    std::uint32_t u32() {
        require(4);
        const auto v = le32(bytes_.data() + pos_);
        pos_ += 4;
        return v;
    }
    std::uint64_t u64() {
        require(8);
        const auto v = le64(bytes_.data() + pos_);
        pos_ += 8;
        return v;
    }
    void skip(std::size_t n) {
        require(n);
        pos_ += n;
    }
    std::string string() {
        const auto length = u32();
        require(length);
        std::string value(reinterpret_cast<const char *>(bytes_.data() + pos_), length);
        pos_ += length;
        return value;
    }

private:
    void require(std::size_t n) const {
        if (n > bytes_.size() - pos_) throw std::runtime_error("TDMS 元数据被截断");
    }
    std::span<const std::uint8_t> bytes_;
    std::size_t pos_{};
};

void skip_property_value(BufferReader &reader, TdmsType type) {
    switch (type) {
        case TdmsType::String: {
            const auto length = reader.u32();
            reader.skip(length);
            return;
        }
        case TdmsType::Timestamp:
            reader.skip(16);
            return;
        default: {
            const auto size = fixed_type_size(type);
            if (size == 0) throw std::runtime_error("不支持的 TDMS 属性类型: " + type_name(type));
            reader.skip(size);
            return;
        }
    }
}

struct RawIndex {
    TdmsType type{TdmsType::Int32};
    std::uint32_t dimension{1};
    std::uint64_t value_count{};
};

std::uint64_t raw_index_bytes(const RawIndex &index, const std::string &path) {
    if (index.dimension != 1)
        throw std::runtime_error("不支持多维 TDMS 原始数组: " + path);
    const auto size = fixed_type_size(index.type);
    if (size == 0)
        throw std::runtime_error("不支持可变长度 TDMS 原始数据类型 " + type_name(index.type) + ": " + path);
    return checked_mul(index.value_count, static_cast<std::uint64_t>(size), "raw-data bytes");
}

std::uint64_t checked_add(std::uint64_t a, std::uint64_t b, const char *what) {
    if (b > std::numeric_limits<std::uint64_t>::max() - a)
        throw std::runtime_error(std::string("TDMS 计算 ") + what + " 时尺寸溢出");
    return a + b;
}

TimePoint timestamp_to_time(const Timestamp &timestamp) {
    const auto seconds = timestamp.seconds_since_1904 - kTdmsToUnixSeconds;
#if defined(_MSC_VER) && !defined(__clang__)
    std::uint64_t high = 0;
    _umul128(timestamp.fraction, 1000000000ull, &high);
    const auto fraction_ns = high;
#else
    const auto fraction_ns = static_cast<std::uint64_t>(
        (static_cast<unsigned __int128>(timestamp.fraction) * 1000000000ull) >> 64);
#endif
    const auto total_ns = static_cast<std::int64_t>(seconds) * 1000000000LL +
                          static_cast<std::int64_t>(fraction_ns);
    return TimePoint{std::chrono::nanoseconds{total_ns}};
}

struct Accumulator {
    TdmsType type{TdmsType::Int32};
    std::vector<double> numeric;
    std::vector<TimePoint> timestamps;
};

void decode_chunk(const std::uint8_t *data, const RawIndex &index, std::vector<double> &numbers,
                  std::vector<TimePoint> &timestamps) {
    const auto count = static_cast<std::size_t>(index.value_count);
    switch (index.type) {
        case TdmsType::Int8:
            for (std::size_t i = 0; i < count; ++i)
                numbers.push_back(static_cast<double>(static_cast<std::int8_t>(data[i])));
            return;
        case TdmsType::UInt8:
        case TdmsType::Boolean:
            for (std::size_t i = 0; i < count; ++i) numbers.push_back(static_cast<double>(data[i]));
            return;
        case TdmsType::Int16:
            for (std::size_t i = 0; i < count; ++i) numbers.push_back(static_cast<double>(le_i16(data + i * 2)));
            return;
        case TdmsType::UInt16:
            for (std::size_t i = 0; i < count; ++i) numbers.push_back(static_cast<double>(le16(data + i * 2)));
            return;
        case TdmsType::Int32:
            for (std::size_t i = 0; i < count; ++i) numbers.push_back(static_cast<double>(le_i32(data + i * 4)));
            return;
        case TdmsType::UInt32:
            for (std::size_t i = 0; i < count; ++i) numbers.push_back(static_cast<double>(le32(data + i * 4)));
            return;
        case TdmsType::Int64:
            for (std::size_t i = 0; i < count; ++i) numbers.push_back(static_cast<double>(le_i64(data + i * 8)));
            return;
        case TdmsType::UInt64:
            for (std::size_t i = 0; i < count; ++i) numbers.push_back(static_cast<double>(le64(data + i * 8)));
            return;
        case TdmsType::Float32:
            for (std::size_t i = 0; i < count; ++i) numbers.push_back(static_cast<double>(le_f32(data + i * 4)));
            return;
        case TdmsType::Float64:
            for (std::size_t i = 0; i < count; ++i) numbers.push_back(le_f64(data + i * 8));
            return;
        case TdmsType::Timestamp:
            for (std::size_t i = 0; i < count; ++i) {
                Timestamp ts;
                ts.fraction = le64(data + i * 16);
                ts.seconds_since_1904 = le_i64(data + i * 16 + 8);
                timestamps.push_back(timestamp_to_time(ts));
            }
            return;
        case TdmsType::String:
            throw std::runtime_error("不支持字符串 TDMS 原始通道");
    }
}

std::string last_path_component(std::string_view path) {
    const auto pos = path.rfind('/');
    auto value = path.substr(pos == std::string_view::npos ? 0 : pos + 1);
    if (value.size() >= 2 && value.front() == '\'' && value.back() == '\'')
        value = value.substr(1, value.size() - 2);
    return std::string(value);
}

bool is_parameter_path(const std::string &path) {
    return path.starts_with("/'Parmt'/") || path == "/'Parmt'";
}

bool is_time_path(const std::string &path) { return path.ends_with("/'Time'"); }

void add_warning(std::vector<std::string> &warnings, const std::string &text) {
    if (std::find(warnings.begin(), warnings.end(), text) == warnings.end())
        warnings.push_back(text);
}

std::vector<TimeSegment> build_segments(const std::vector<TimePoint> &times, double fs,
                                        bool &continuous, std::size_t &gap_count, double &max_residual_ns) {
    std::vector<TimeSegment> segments;
    continuous = true;
    gap_count = 0;
    max_residual_ns = 0.0;
    if (times.empty()) return segments;
    if (!std::isfinite(fs) || fs <= 0.0) {
        segments.push_back(TimeSegment{times.front(), 0, times.size()});
        return segments;
    }
    const double expected_ns = 1e9 / fs;
    const double tolerance_ns = std::min(100000.0, expected_ns / 16.0);
    segments.push_back(TimeSegment{times.front(), 0, 1});
    for (std::size_t i = 1; i < times.size(); ++i) {
        const auto delta_ns =
            std::chrono::duration_cast<std::chrono::nanoseconds>(times[i] - times[i - 1]).count();
        const double residual = std::abs(static_cast<double>(delta_ns) - expected_ns);
        if (residual <= tolerance_ns) {
            segments.back().count += 1;
            max_residual_ns = std::max(max_residual_ns, residual);
        } else {
            continuous = false;
            ++gap_count;
            segments.push_back(TimeSegment{times[i], i, 1});
        }
    }
    return segments;
}

} // namespace

bool sniff_tdms(std::span<const std::uint8_t> bytes) {
    return bytes.size() >= 4 && bytes[0] == 'T' && bytes[1] == 'D' && bytes[2] == 'S' &&
           bytes[3] == 'm';
}

MonitorData read_tdms_file(const std::filesystem::path &path, const ReadOptions &) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("无法打开 TDMS 文件: " + path_to_utf8(path));
    in.seekg(0, std::ios::end);
    const auto end = in.tellg();
    if (end < 0) throw std::runtime_error("无法确定 TDMS 文件大小: " + path_to_utf8(path));
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(end));
    if (!bytes.empty() && !in.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("读取 TDMS 文件失败: " + path_to_utf8(path));
    if (bytes.size() < 28) throw std::runtime_error("TDMS 文件被截断：缺少 28 字节段头");

    std::map<std::string, RawIndex> raw_index_state;
    std::vector<std::string> active_raw_objects;
    std::map<std::string, Accumulator> accumulators;
    std::vector<std::string> skipped_channels;

    std::size_t offset = 0;
    std::size_t segment_number = 0;
    std::size_t segment_count = 0;
    while (offset < bytes.size()) {
        const auto segment_offset = offset;
        try {
            if (bytes.size() - offset < 28) throw std::runtime_error("段头被截断");
            if (!(bytes[offset] == 'T' && bytes[offset + 1] == 'D' && bytes[offset + 2] == 'S' &&
                  bytes[offset + 3] == 'm'))
                throw std::runtime_error("TDMS 段标签无效");
            const auto toc = le32(bytes.data() + offset + 4);
            const auto version = le32(bytes.data() + offset + 8);
            const auto next_offset = le64(bytes.data() + offset + 12);
            const auto raw_data_offset = le64(bytes.data() + offset + 20);
            if (version != 4712 && version != 4713)
                throw std::runtime_error("不支持的 TDMS 版本: " + std::to_string(version));
            if ((toc & kTocBigEndian) != 0) throw std::runtime_error("不支持大端 TDMS 段");
            if ((toc & kTocDaqmx) != 0) throw std::runtime_error("不支持 DAQmx TDMS 原始数据");
            if ((toc & kTocInterleaved) != 0) throw std::runtime_error("不支持交错存储的 TDMS 原始数据");
            std::uint64_t payload_size = next_offset;
            if (payload_size == kUnknownNextOffset) payload_size = bytes.size() - offset - 28;
            const auto segment_end =
                checked_add(checked_add(offset, 28, "segment end"), payload_size, "segment end");
            if (segment_end > bytes.size()) throw std::runtime_error("TDMS 段超出文件大小");
            if (raw_data_offset > payload_size) throw std::runtime_error("TDMS 原始数据偏移超出段大小");

            const bool has_metadata = (toc & kTocMetaData) != 0;
            const bool has_raw = (toc & kTocRawData) != 0;
            const bool new_object_list = (toc & kTocNewObjList) != 0;
            if (has_metadata) {
                BufferReader reader(std::span<const std::uint8_t>(bytes).subspan(offset + 28, raw_data_offset));
                const auto object_count = reader.u32();
                std::vector<std::string> segment_raw_objects;
                for (std::uint32_t i = 0; i < object_count; ++i) {
                    const auto object_path = reader.string();
                    const auto raw_index_length = reader.u32();
                    if (raw_index_length == kNoRawData) {
                        // 对象没有原始数据。
                    } else if (raw_index_length == kReuseRawData) {
                        if (!raw_index_state.contains(object_path))
                            throw std::runtime_error("TDMS 对象复用了未定义的原始数据索引: " + object_path);
                        segment_raw_objects.push_back(object_path);
                    } else {
                        if (raw_index_length < 20)
                            throw std::runtime_error("TDMS 原始数据索引长度无效: " + object_path);
                        RawIndex index;
                        index.type = static_cast<TdmsType>(reader.u32());
                        index.dimension = reader.u32();
                        index.value_count = reader.u64();
                        if (raw_index_length > 20) reader.skip(raw_index_length - 20);
                        raw_index_state[object_path] = index;
                        segment_raw_objects.push_back(object_path);
                    }
                    const auto property_count = reader.u32();
                    for (std::uint32_t p = 0; p < property_count; ++p) {
                        (void)reader.string(); // 属性名
                        const auto type = static_cast<TdmsType>(reader.u32());
                        skip_property_value(reader, type);
                    }
                }
                if (reader.remaining() != 0)
                    throw std::runtime_error("TDMS 元数据存在无法解释的多余字节");
                if (new_object_list) active_raw_objects = std::move(segment_raw_objects);
            } else {
                if (raw_data_offset != 0)
                    throw std::runtime_error("无元数据的 TDMS 段具有非零原始数据偏移");
            }

            const auto raw_start = static_cast<std::size_t>(offset + 28 + raw_data_offset);
            const auto raw_total = static_cast<std::size_t>(segment_end) - raw_start;
            if (has_raw) {
                if (active_raw_objects.empty())
                    throw std::runtime_error("TDMS 段含原始数据但没有活动对象");
                std::uint64_t one_chunk = 0;
                for (const auto &object_path : active_raw_objects) {
                    const auto it = raw_index_state.find(object_path);
                    if (it == raw_index_state.end())
                        throw std::runtime_error("TDMS 缺少原始数据索引: " + object_path);
                    one_chunk = checked_add(one_chunk, raw_index_bytes(it->second, object_path),
                                            "raw-data chunk bytes");
                }
                if (one_chunk == 0 || raw_total % one_chunk != 0)
                    throw std::runtime_error("TDMS 原始数据大小与活动对象索引不一致");
                const auto repetitions = raw_total / one_chunk;
                std::size_t cursor = raw_start;
                for (std::uint64_t rep = 0; rep < repetitions; ++rep) {
                    for (const auto &object_path : active_raw_objects) {
                        const auto &index = raw_index_state.at(object_path);
                        const auto bytes_for_object =
                            static_cast<std::size_t>(raw_index_bytes(index, object_path));
                        if (cursor + bytes_for_object > static_cast<std::size_t>(segment_end))
                            throw std::runtime_error("TDMS 原始数据被截断");
                        auto &acc = accumulators[object_path];
                        if (acc.numeric.empty() && acc.timestamps.empty()) acc.type = index.type;
                        if (acc.type != index.type)
                            throw std::runtime_error("TDMS 通道 " + object_path + " 的原始数据类型发生变化");
                        if (is_numeric_scalar(index.type) || index.type == TdmsType::Boolean) {
                            if (index.type == TdmsType::Boolean) {
                                if (std::find(skipped_channels.begin(), skipped_channels.end(), object_path) ==
                                    skipped_channels.end())
                                    skipped_channels.push_back(object_path);
                            } else {
                                decode_chunk(bytes.data() + cursor, index, acc.numeric, acc.timestamps);
                            }
                        } else if (index.type == TdmsType::Timestamp) {
                            decode_chunk(bytes.data() + cursor, index, acc.numeric, acc.timestamps);
                        } else {
                            throw std::runtime_error("不支持的 TDMS 原始数据类型: " + object_path);
                        }
                        cursor += bytes_for_object;
                    }
                }
                if (cursor != static_cast<std::size_t>(segment_end))
                    throw std::runtime_error("TDMS 原始数据未完整解析");
            } else if (raw_total != 0) {
                throw std::runtime_error("TDMS 段存在原始数据字节但缺少原始数据标志");
            }
            offset = static_cast<std::size_t>(segment_end);
            ++segment_number;
            ++segment_count;
        } catch (const std::exception &e) {
            throw std::runtime_error("TDMS 段 " + std::to_string(segment_number) + "（第 " +
                                     std::to_string(segment_offset + 1) + " 字节）: " + e.what());
        }
    }
    if (segment_count == 0) throw std::runtime_error("TDMS 文件中没有任何段");
    MonitorData data;
    data.source = path;
    data.format = FileFormat::Tdms;
    data.format_detail = "TDMS（数值通道原始计数，Steim/比例换算由 Sen 提供）";

    for (const auto &skipped : skipped_channels) {
        add_warning(data.warnings, "忽略 TDMS 非数值通道: " + skipped);
    }

    auto collect_parameter = [&](std::string_view path_suffix) {
        std::vector<double> values;
        for (const auto &[object_path, acc] : accumulators) {
            if (!object_path.ends_with(path_suffix)) continue;
            for (const auto value : acc.numeric) {
                if (std::isfinite(value) && value > 0.0) values.push_back(value);
            }
        }
        return values;
    };
    auto distinct_count = [](std::vector<double> values) {
        std::sort(values.begin(), values.end());
        values.erase(std::unique(values.begin(), values.end()), values.end());
        return values.size();
    };
    auto describe_values = [](const std::vector<double> &values) {
        std::vector<double> unique = values;
        std::sort(unique.begin(), unique.end());
        unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
        std::string text;
        for (std::size_t i = 0; i < unique.size(); ++i) {
            if (i) text += "、";
            text += format_number(unique[i], 12);
        }
        return text;
    };
    const auto srate_values = collect_parameter("/'SRate'");
    const auto sen_values = collect_parameter("/'Sen'");
    const auto srate = srate_values.empty() ? std::nullopt : std::optional<double>(srate_values.front());
    const auto sen_raw = sen_values.empty() ? std::nullopt : std::optional<double>(sen_values.front());
    if (distinct_count(srate_values) > 1)
        add_warning(data.warnings, "TDMS 文件中出现多个不同的 SRate 值（" +
                                       describe_values(srate_values) + "），当前使用首个有效值 " +
                                       format_number(*srate, 12) + " Hz；请在当前文件参数中核对");
    if (distinct_count(sen_values) > 1)
        add_warning(data.warnings, "TDMS 文件中出现多个不同的 Sen 值（" +
                                       describe_values(sen_values) + "），当前使用首个有效值 " +
                                       format_number(*sen_raw, 12) +
                                       "（灵敏度 " + format_number(*sen_raw / 100.0, 12) +
                                       " count/(m/s²)）；请在当前文件参数中核对");
    const std::optional<double> sensitivity =
        sen_raw ? std::optional<double>(*sen_raw / 100.0) : std::nullopt;

    const std::string time_path = [&]() {
        for (const auto &[object_path, acc] : accumulators) {
            if (acc.type == TdmsType::Timestamp && !acc.timestamps.empty()) return object_path;
        }
        return std::string{};
    }();
    std::vector<TimePoint> time_values;
    if (!time_path.empty()) time_values = accumulators.at(time_path).timestamps;

    auto compute_rate = [&]() -> std::optional<double> {
        if (!srate) return std::nullopt;
        if (time_values.size() >= 2) {
            std::vector<double> deltas;
            deltas.reserve(std::min<std::size_t>(time_values.size() - 1, 4096));
            const std::size_t stride = std::max<std::size_t>(1, (time_values.size() - 1) / 4096);
            for (std::size_t i = 1; i < time_values.size(); i += stride) {
                const auto delta_ns =
                    std::chrono::duration_cast<std::chrono::nanoseconds>(time_values[i] - time_values[i - 1])
                        .count();
                if (delta_ns > 0) deltas.push_back(static_cast<double>(delta_ns));
            }
            if (!deltas.empty()) {
                std::sort(deltas.begin(), deltas.end());
                const double median = deltas[deltas.size() / 2];
                const double expected = 1e9 / *srate;
                if (median > 0.0 && std::abs(median - expected) > std::max(1.0, expected * 1e-6)) {
                    // SRate 与时间列步长明显不一致：采用时间列所表示的采样间隔，
                    // 并明确记录来源，避免把明显冲突的采样率用于连续时间轴。
                    add_warning(data.warnings,
                                "TDMS SRate=" + format_seconds(*srate) +
                                    " Hz 与时间列步长不一致，采用时间列步长 " +
                                    format_seconds(1e9 / median) + " Hz");
                    return 1e9 / median;
                }
            }
        }
        return *srate;
    };
    const auto fs = compute_rate();

    for (const auto &[object_path, acc] : accumulators) {
        if (is_parameter_path(object_path) || object_path == time_path) continue;
        if (acc.type == TdmsType::Timestamp) continue;
        if (acc.numeric.empty()) continue;
        if (is_time_path(object_path)) continue;

        ChannelData channel;
        channel.source_name = object_path;
        channel.channel_code = last_path_component(object_path);
        if (const auto dir = direction_from_channel_code(channel.channel_code)) {
            channel.direction = *dir;
            channel.file_direction = *dir;
        } else {
            add_warning(data.warnings, "通道 " + channel.source_name + " 的方向无法自动确定，请手动映射");
        }
        channel.selected = true;
        channel.file_selected = true;
        channel.sample_kind = SampleKind::Counts;
        channel.quantity = Quantity::Acceleration;
        channel.file_quantity = Quantity::Acceleration;
        channel.raw_samples = acc.numeric;
        channel.file_sensitivity = sensitivity;
        channel.sensitivity = sensitivity;
        channel.sensitivity_origin = sensitivity ? "文件" : "";
        channel.sample_rate = fs;
        if (!sensitivity)
            add_warning(data.warnings, "通道 " + channel.source_name +
                                           " 缺少有效灵敏度（/'Parmt'/'Sen'），请手动补充或设置格式默认值");
        if (!fs)
            add_warning(data.warnings, "通道 " + channel.source_name +
                                           " 缺少有效采样率（/'Parmt'/'SRate'），时间轴将使用样本索引");

        if (!time_values.empty() && time_values.size() == channel.raw_samples.size()) {
            bool continuous = true;
            std::size_t gap_count = 0;
            double max_residual = 0.0;
            channel.segments = build_segments(time_values, fs.value_or(0.0), continuous, gap_count,
                                              max_residual);
            channel.continuous = continuous;
            if (gap_count > 0)
                add_warning(data.warnings, "通道 " + channel.source_name +
                                               " 的时间列存在 " + std::to_string(gap_count) +
                                               " 处间断，已拆分为多个时间段，不自动拼接");
        } else {
            if (!time_values.empty() && time_values.size() != channel.raw_samples.size())
                add_warning(data.warnings, "TDMS 时间通道样本数与通道 " + channel.source_name +
                                               " 不一致，未使用该时间列对齐数据");
            channel.segments.push_back(TimeSegment{std::nullopt, 0, channel.raw_samples.size()});
            channel.continuous = true;
        }
        channel.start_time =
            !channel.segments.empty() ? channel.segments.front().start : std::nullopt;
        data.channels.push_back(std::move(channel));
    }
    if (data.channels.empty()) throw std::runtime_error("TDMS 文件中没有数值波形通道");
    return data;
}

} // namespace mdc::detail
