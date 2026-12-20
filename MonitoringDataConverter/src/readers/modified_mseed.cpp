// Steim-2 解码与 Modified mSEED 记录解析适配自 REST (rest_data) 的
// formats/mseed/modified_mseed.cpp、steim2.cpp 及 GMTools 的
// src/formats/modified_mseed.cpp。REST 数据模块采用 MIT 许可，见
// licenses/REST-data-MIT.txt。本项目只读取已知的修改版记录与样本实际使用的
// 标准 v2 + 扩展记录，不提供标准 miniSEED 2/3 的完整支持。

#include "mseed_format.hpp"
#include "readers.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace mdc::detail {
namespace {

std::uint16_t be16(const std::uint8_t *p) {
    return static_cast<std::uint16_t>((static_cast<unsigned>(p[0]) << 8) | p[1]);
}

std::uint32_t be32(const std::uint8_t *p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

std::uint32_t le32(const std::uint8_t *p) {
    return (static_cast<std::uint32_t>(p[3]) << 24) | (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[1]) << 8) | static_cast<std::uint32_t>(p[0]);
}

std::uint16_t u16(const std::uint8_t *p, bool little_endian) {
    return little_endian ? static_cast<std::uint16_t>((static_cast<unsigned>(p[1]) << 8) | p[0])
                         : be16(p);
}

std::uint32_t u32(const std::uint8_t *p, bool little_endian) {
    return little_endian ? le32(p) : be32(p);
}

std::string fixed_string(const std::uint8_t *p, std::size_t n) {
    std::string value(reinterpret_cast<const char *>(p), n);
    while (!value.empty() && (value.back() == '\0' || value.back() == ' ')) value.pop_back();
    return value;
}

std::int32_t sign_extend(std::uint32_t value, unsigned bits) {
    if (bits == 0 || bits > 32) throw std::runtime_error("无效的符号扩展宽度");
    if (bits == 32) return static_cast<std::int32_t>(value);
    const std::uint32_t mask = (std::uint32_t{1} << bits) - 1u;
    value &= mask;
    const std::uint32_t sign = std::uint32_t{1} << (bits - 1u);
    if ((value & sign) != 0u) value |= ~mask;
    return static_cast<std::int32_t>(value);
}

void append_steim2_word(std::uint32_t word, std::uint8_t code,
                        std::vector<std::int32_t> &diffs) {
    switch (code) {
        case 0:
            return;
        case 1: // 4 x 8-bit differences
            diffs.push_back(sign_extend(word >> 24, 8));
            diffs.push_back(sign_extend(word >> 16, 8));
            diffs.push_back(sign_extend(word >> 8, 8));
            diffs.push_back(sign_extend(word, 8));
            return;
        case 2: {
            const auto dnib = static_cast<std::uint8_t>((word >> 30) & 0x3u);
            switch (dnib) {
                case 1:
                    diffs.push_back(sign_extend(word, 30));
                    return;
                case 2:
                    diffs.push_back(sign_extend(word >> 15, 15));
                    diffs.push_back(sign_extend(word, 15));
                    return;
                case 3:
                    diffs.push_back(sign_extend(word >> 20, 10));
                    diffs.push_back(sign_extend(word >> 10, 10));
                    diffs.push_back(sign_extend(word, 10));
                    return;
                default:
                    throw std::runtime_error("Steim-2 控制码 2 的 dnib 无效");
            }
        }
        case 3: {
            const auto dnib = static_cast<std::uint8_t>((word >> 30) & 0x3u);
            switch (dnib) {
                case 0:
                    for (int shift : {24, 18, 12, 6, 0})
                        diffs.push_back(sign_extend(word >> shift, 6));
                    return;
                case 1:
                    for (int shift : {25, 20, 15, 10, 5, 0})
                        diffs.push_back(sign_extend(word >> shift, 5));
                    return;
                case 2:
                    for (int shift : {24, 20, 16, 12, 8, 4, 0})
                        diffs.push_back(sign_extend(word >> shift, 4));
                    return;
                default:
                    throw std::runtime_error("Steim-2 控制码 3 的 dnib 无效");
            }
        }
        default:
            throw std::runtime_error("Steim-2 控制码无效");
    }
}

std::vector<std::int32_t> decode_steim2(std::span<const std::uint8_t> record,
                                        const MseedHeader &header) {
    if (header.encoding != 11)
        throw std::runtime_error("不支持的 mSEED 编码: " + std::to_string(header.encoding) +
                                 "（仅支持 Steim-2/11）");
    if (header.data_offset >= record.size())
        throw std::runtime_error("mSEED 数据起始偏移超出记录范围");
    const std::size_t compressed_bytes = record.size() - header.data_offset;
    if (compressed_bytes % 64u != 0u)
        throw std::runtime_error("Steim-2 数据区不是 64 字节帧的整数倍");

    auto read_word = [&](const std::uint8_t *p) -> std::uint32_t {
        if (header.word_order == 1) return be32(p);
        if (header.word_order == 0) return le32(p);
        throw std::runtime_error("Blockette 1000 的字序标志无效");
    };

    std::vector<std::int32_t> diffs;
    diffs.reserve(static_cast<std::size_t>(header.sample_count) + 32u);
    std::int32_t x0 = 0;
    std::int32_t xn = 0;
    bool constants = false;
    const std::size_t frames = compressed_bytes / 64u;
    for (std::size_t frame = 0; frame < frames; ++frame) {
        const auto *frame_ptr = record.data() + header.data_offset + frame * 64u;
        std::array<std::uint32_t, 16> words{};
        for (std::size_t i = 0; i < 16; ++i) words[i] = read_word(frame_ptr + i * 4u);
        const std::uint32_t control = words[0];
        std::size_t first_word = 1;
        if (frame == 0) {
            x0 = static_cast<std::int32_t>(words[1]);
            xn = static_cast<std::int32_t>(words[2]);
            constants = true;
            first_word = 3;
        }
        for (std::size_t wi = first_word; wi < 16; ++wi) {
            const unsigned shift = static_cast<unsigned>(30u - 2u * wi);
            const auto code = static_cast<std::uint8_t>((control >> shift) & 0x3u);
            // 4x8-bit 差分按字节顺序解释，即使帧为小端。
            const auto word = code == 1 ? be32(frame_ptr + wi * 4u) : words[wi];
            append_steim2_word(word, code, diffs);
        }
    }
    if (!constants) throw std::runtime_error("Steim-2 记录缺少首帧");
    std::vector<std::int32_t> samples;
    samples.reserve(header.sample_count);
    if (header.sample_count == 0) return samples;
    if (header.sample_count > 1 && diffs.size() < header.sample_count)
        throw std::runtime_error("Steim-2 差分数不足，无法满足声明的样本数");
    samples.push_back(x0);
    for (std::size_t i = 1; i < header.sample_count; ++i) {
        const std::int64_t next = static_cast<std::int64_t>(samples.back()) +
                                  static_cast<std::int64_t>(diffs[i]);
        if (next < std::numeric_limits<std::int32_t>::min() ||
            next > std::numeric_limits<std::int32_t>::max())
            throw std::runtime_error("Steim-2 积分溢出");
        samples.push_back(static_cast<std::int32_t>(next));
    }
    if (!samples.empty() && samples.back() != xn) {
        std::ostringstream oss;
        oss << "Steim-2 反积分常数不一致（解码得到 " << samples.back() << "，头部 Xn 为 " << xn << "）";
        throw std::runtime_error(oss.str());
    }
    return samples;
}

bool plausible_date(std::span<const std::uint8_t> b, bool little_endian) {
    if (b.size() < 24) return false;
    const auto year = u16(b.data() + 20, little_endian);
    const auto doy = u16(b.data() + 22, little_endian);
    return year >= 1900 && year <= 2200 && doy >= 1 && doy <= 366;
}

std::optional<double> sample_rate_hz(std::int16_t factor, std::int16_t multiplier) {
    if (factor == 0 || multiplier == 0) return std::nullopt;
    double rate = factor > 0 ? static_cast<double>(factor) : 1.0 / static_cast<double>(-factor);
    if (multiplier > 0)
        rate *= static_cast<double>(multiplier);
    else
        rate /= static_cast<double>(-multiplier);
    if (!std::isfinite(rate) || rate <= 0.0) return std::nullopt;
    return rate;
}

std::optional<TimePoint> btime_to_time(std::uint16_t year, std::uint16_t doy, std::uint8_t hour,
                                       std::uint8_t minute, std::uint8_t second,
                                       std::uint16_t fraction, std::int64_t extra_us,
                                       std::string &error) {
    using namespace std::chrono;
    const std::chrono::year y{static_cast<int>(year)};
    if (year < 1900 || year > 2200 || doy < 1 || doy > (y.is_leap() ? 366 : 365) || hour > 23 ||
        minute > 59 || second > 59 || fraction > 9999) {
        error = "BTime 时间字段无效";
        return std::nullopt;
    }
    const auto base = sys_days{y / January / 1} + days{doy - 1} + hours{hour} + minutes{minute} +
                      seconds{second};
    const auto total = duration_cast<nanoseconds>(base.time_since_epoch()) +
                       microseconds{static_cast<std::int64_t>(fraction) * 100 + extra_us};
    return TimePoint{total};
}

void add_warning(std::vector<std::string> &warnings, const std::string &text) {
    if (std::find(warnings.begin(), warnings.end(), text) == warnings.end())
        warnings.push_back(text);
}

std::string make_source_name(const MseedHeader &h) {
    std::array<std::string, 4> parts{h.network, h.station, h.location, h.channel};
    std::string name;
    for (const auto &part : parts) {
        if (!name.empty()) name += '.';
        name += part;
    }
    return name;
}

} // namespace

MseedHeader parse_mseed_header(std::span<const std::uint8_t> bytes) {
    if (bytes.size() >= 3 && bytes[0] == 'M' && bytes[1] == 'S' && bytes[2] == '3')
        throw std::runtime_error("不支持 MiniSEED 3 记录");
    if (bytes.size() < 48) throw std::runtime_error("mSEED 固定头被截断");

    MseedHeader h;
    const bool modified = bytes[0] == 'w' && (bytes[1] == 'c' || bytes[1] == 's' || bytes[1] == 't');
    h.modified_layout = modified;
    if (!modified) {
        const auto allowed_sequence_char = [](std::uint8_t c) {
            return (c >= '0' && c <= '9') || c == ' ' || c == 0;
        };
        const bool sequence_ok =
            std::all_of(bytes.begin(), bytes.begin() + 6, allowed_sequence_char);
        if (!sequence_ok || std::string_view("DRQM").find(static_cast<char>(bytes[6])) ==
                                std::string_view::npos ||
            bytes[7] != ' ')
            throw std::runtime_error("无法识别的 MiniSEED 固定头");
        h.standard_v2 = true;
        const bool be_plausible = plausible_date(bytes.first(48), false);
        const bool le_plausible = plausible_date(bytes.first(48), true);
        if (be_plausible || le_plausible) {
            h.header_little_endian = !be_plausible && le_plausible;
        } else {
            // 日期不可用时，用首个 Blockette 偏移的字节序判断。
            const auto be_offset = u16(bytes.data() + 46, false);
            const auto le_offset = u16(bytes.data() + 46, true);
            h.header_little_endian = le_offset < be_offset;
        }
    } else {
        h.packet_word = be32(bytes.data() + 2);
        h.packet_length_index = static_cast<std::uint8_t>((h.packet_word >> 29) & 7u);
        h.sequence = h.packet_word & 0x1fffffffu;
    }

    const bool le = h.header_little_endian;
    h.station = fixed_string(bytes.data() + 8, 5);
    h.location = fixed_string(bytes.data() + 13, 2);
    h.channel = fixed_string(bytes.data() + 15, 3);
    h.network = fixed_string(bytes.data() + 18, 2);

    const auto year = u16(bytes.data() + 20, le);
    const auto doy = u16(bytes.data() + 22, le);
    const auto fraction = u16(bytes.data() + 28, le);
    const auto hour = bytes[24];
    const auto minute = bytes[25];
    const auto second = bytes[26];
    const auto sample_count = u16(bytes.data() + 30, le);
    const auto factor = static_cast<std::int16_t>(u16(bytes.data() + 32, le));
    const auto multiplier = static_cast<std::int16_t>(u16(bytes.data() + 34, le));
    h.sample_count = sample_count;
    h.sample_rate = sample_rate_hz(factor, multiplier);
    h.activity_flags = bytes[36];
    h.blockette_count = bytes[39];
    h.time_correction = static_cast<std::int32_t>(u32(bytes.data() + 40, le));
    h.data_offset = u16(bytes.data() + 44, le);
    h.first_blockette_offset = u16(bytes.data() + 46, le);

    if (h.data_offset < 48 || h.first_blockette_offset < 48 ||
        h.first_blockette_offset >= h.data_offset || h.data_offset > bytes.size())
        throw std::runtime_error("mSEED 数据偏移或 Blockette 偏移无效");

    std::string time_error;
    std::int64_t extra_us = 0;
    if ((h.activity_flags & 2) == 0) extra_us += static_cast<std::int64_t>(h.time_correction) * 100;
    bool time_valid = true;

    std::set<std::size_t> seen;
    std::size_t pos = h.first_blockette_offset;
    std::size_t count = 0;
    std::size_t extension = 0;
    std::size_t blockette_1000_next = 0;
    std::optional<double> actual_rate;
    while (pos) {
        if (!seen.insert(pos).second || pos < 48 || pos + 4 > h.data_offset || pos + 4 > bytes.size())
            throw std::runtime_error("mSEED Blockette 链无效或存在循环");
        const auto type = u16(bytes.data() + pos, le);
        const auto next = u16(bytes.data() + pos + 2, le);
        const std::size_t length = type == 100 ? 12 : (type == 1000 || type == 1001 ? 8 : 4);
        if (pos + length > bytes.size() || pos + length > h.data_offset ||
            (next && next < pos + length))
            throw std::runtime_error("mSEED Blockette 被截断或相互重叠");
        if (type == 1000) {
            if (h.record_length) throw std::runtime_error("mSEED 存在重复的 Blockette 1000");
            h.encoding = bytes[pos + 4];
            h.word_order = bytes[pos + 5];
            h.record_length_exponent = bytes[pos + 6];
            if (h.record_length_exponent < 7 || h.record_length_exponent > 20)
                throw std::runtime_error("不支持的 mSEED 记录长度指数");
            h.record_length = std::size_t{1} << h.record_length_exponent;
            extension = pos + 8;
            blockette_1000_next = next;
        } else if (type == 1001) {
            if (h.has_blockette_1001) throw std::runtime_error("mSEED 存在重复的 Blockette 1001");
            h.has_blockette_1001 = true;
            if (time_valid) extra_us += static_cast<std::int8_t>(bytes[pos + 5]);
        } else if (type == 100) {
            if (actual_rate) throw std::runtime_error("mSEED 存在重复的 Blockette 100");
            const auto rate = std::bit_cast<float>(u32(bytes.data() + pos + 4, le));
            if (std::isfinite(rate) && rate > 0.0f) actual_rate = static_cast<double>(rate);
        }
        ++count;
        pos = next;
    }
    if (count != h.blockette_count || h.record_length == 0)
        throw std::runtime_error("mSEED Blockette 数量不一致或缺少 Blockette 1000");
    if (h.data_offset > h.record_length || (h.encoding == 11 && h.data_offset % 64 != 0) ||
        h.word_order > 1 || h.encoding != 11)
        throw std::runtime_error("mSEED 数据偏移、帧对齐、字序或编码无效（仅支持 Steim-2）");
    if (actual_rate) h.sample_rate = actual_rate;

    h.start_time = btime_to_time(year, doy, hour, minute, second, fraction, extra_us, time_error);
    if (!h.start_time) h.time_error = time_error;

    if (h.modified_layout) {
        if (h.first_blockette_offset != 48 || h.blockette_count != 1 ||
            extension + 8 > h.data_offset || extension + 8 > bytes.size())
            throw std::runtime_error("不支持的 Modified MiniSEED 扩展布局");
        if ((std::size_t{1} << (h.packet_length_index + 5)) != h.record_length)
            throw std::runtime_error("mSEED 包长度索引与 Blockette 1000 不一致");
        h.has_extension = true;
        h.channel_order = fixed_string(bytes.data() + extension, 3);
        h.extension_byte = bytes[extension + 3];
        h.dimension_sensitivity_raw = be32(bytes.data() + extension + 4);
        h.dimension = static_cast<int>(h.dimension_sensitivity_raw >> 30);
        h.sensitivity = h.dimension_sensitivity_raw & 0x3fffffffu;
    } else {
        // 样本中的实际数据在标准 v2 固定头后保留了 Modified 的 8 字节扩展
        // （NEZ + 标志 + 维度/灵敏度）。仅当布局与字段都符合已知特征时解析，
        // 不把普通的标准 miniSEED 填充字节当成扩展。
        const bool extension_fits = h.first_blockette_offset == 48 && blockette_1000_next == 0 &&
                                    h.data_offset == 64 && bytes.size() >= 64 &&
                                    extension + 8 <= bytes.size();
        if (extension_fits) {
            const bool order_ok = (bytes[56] == 'N' || bytes[56] == 'E' || bytes[56] == 'Z') &&
                                  (bytes[57] == 'N' || bytes[57] == 'E' || bytes[57] == 'Z') &&
                                  (bytes[58] == 'N' || bytes[58] == 'E' || bytes[58] == 'Z');
            const auto raw = be32(bytes.data() + 60);
            // 零灵敏度也可能是合法设备记录（物理量维度仍保留在高 2 位），
            // 因此这里只要求原始组合字段非零、维度合法且通道顺序符合已
            // 验证的设备特征；全零填充字节不会被识别为扩展。
            if (order_ok && raw != 0 && (raw >> 30) <= 3) {
                h.has_extension = true;
                h.channel_order = fixed_string(bytes.data() + 56, 3);
                h.extension_byte = bytes[59];
                h.dimension_sensitivity_raw = raw;
                h.dimension = static_cast<int>(raw >> 30);
                h.sensitivity = raw & 0x3fffffffu;
            }
        }
    }
    return h;
}

std::vector<std::int32_t> decode_mseed_samples(std::span<const std::uint8_t> record,
                                               const MseedHeader &header) {
    if (header.record_length == 0) throw std::runtime_error("mSEED 记录长度未知");
    if (record.size() < header.record_length) throw std::runtime_error("mSEED 记录被截断");
    return decode_steim2(record.first(header.record_length), header);
}

MseedRecord decode_mseed_record(std::span<const std::uint8_t> bytes) {
    MseedHeader header = parse_mseed_header(bytes);
    if (bytes.size() < header.record_length) throw std::runtime_error("mSEED 记录被截断");
    MseedRecord record;
    record.header = header;
    record.samples = decode_mseed_samples(bytes.first(header.record_length), header);
    return record;
}

bool probe_modified_mseed_header(std::span<const std::uint8_t> bytes) {
    try {
        const auto header = parse_mseed_header(bytes);
        return header.record_length > 0;
    } catch (...) {
        return false;
    }
}

void assemble_mseed_channels(MonitorData &data, std::vector<MseedRecord> &records) {
    std::map<std::string, std::size_t> lookup;
    for (std::size_t record_index = 0; record_index < records.size(); ++record_index) {
        auto &record = records[record_index];
        const auto &h = record.header;
        const auto source_name = make_source_name(h);
        const std::string key = source_name.empty() ? ("#" + std::to_string(data.channels.size()))
                                                    : source_name;
        auto it = lookup.find(key);
        const auto current_sensitivity = h.has_extension && h.sensitivity > 0
                                             ? std::optional<double>(// 协议存储灵敏度 * 100
                                                   static_cast<double>(h.sensitivity) / 100.0)
                                             : std::nullopt;
        const Quantity current_quantity =
            h.has_extension ? quantity_from_dimension(h.dimension).value_or(Quantity::Unknown)
                            : Quantity::Unknown;

        if (it == lookup.end()) {
            ChannelData channel;
            channel.source_name = source_name.empty() ? ("通道 " + std::to_string(data.channels.size() + 1))
                                                      : source_name;
            channel.channel_code = h.channel;
            if (const auto dir = direction_from_channel_code(h.channel)) {
                channel.direction = *dir;
                channel.file_direction = *dir;
            } else {
                add_warning(data.warnings, "通道 " + channel.source_name +
                                              " 的方向无法自动确定，请手动映射");
            }
            channel.selected = true;
            channel.file_selected = true;
            channel.sample_kind = SampleKind::Counts;
            channel.quantity = current_quantity;
            channel.file_quantity = current_quantity;
            channel.file_sensitivity = current_sensitivity;
            channel.sensitivity = current_sensitivity;
            channel.sensitivity_origin = current_sensitivity ? "文件" : "";
            channel.sample_rate = h.sample_rate;
            channel.start_time = h.start_time;
            channel.segments.push_back(TimeSegment{h.start_time, 0, record.samples.size()});
            channel.continuous = true;
            if (!h.has_extension) {
                add_warning(data.warnings, "通道 " + channel.source_name +
                                              " 未包含扩展的灵敏度/维度信息，需手动补充灵敏度");
            } else if (current_quantity != Quantity::Acceleration) {
                add_warning(data.warnings,
                            "通道 " + channel.source_name + " 的物理量为" +
                                std::string(quantity_name(current_quantity)) + "，不按加速度换算");
            }
            if (!h.sample_rate) {
                add_warning(data.warnings, "通道 " + channel.source_name +
                                              " 缺少有效采样率，时间轴将使用样本索引");
            }
            if (!h.start_time && !h.time_error.empty()) {
                add_warning(data.warnings, "通道 " + channel.source_name + " 的起始时间无效: " +
                                              h.time_error);
            }
            channel.raw_samples.reserve(record.samples.size());
            for (const auto sample : record.samples) channel.raw_samples.push_back(sample);
            data.channels.push_back(std::move(channel));
            lookup.emplace(key, data.channels.size() - 1);
            continue;
        }

        auto &channel = data.channels[it->second];
        auto &last_segment = channel.segments.back();
        const bool same_rate = (!channel.sample_rate && !h.sample_rate) ||
                               (channel.sample_rate && h.sample_rate &&
                                std::abs(*channel.sample_rate - *h.sample_rate) <=
                                    1e-12 * std::max(*channel.sample_rate, *h.sample_rate));
        const bool same_sensitivity = channel.file_sensitivity == current_sensitivity;
        const bool same_quantity = channel.file_quantity == current_quantity;
        const bool metadata_same = same_rate && same_sensitivity && same_quantity;

        bool continuous = false;
        if (metadata_same && channel.sample_rate && h.sample_rate) {
            if (last_segment.start && h.start_time) {
                const double dt = 1.0 / *channel.sample_rate;
                const double tolerance_ns = std::min(100000.0, dt * 1e9 / 16.0);
                const auto elapsed_ns =
                    std::chrono::duration_cast<std::chrono::nanoseconds>(*h.start_time -
                                                                         *last_segment.start)
                        .count();
                const double expected_ns = static_cast<double>(last_segment.count) * 1e9 /
                                           *channel.sample_rate;
                const double residual_ns = std::abs(static_cast<double>(elapsed_ns) - expected_ns);
                continuous = residual_ns <= tolerance_ns;
            }
        } else if (metadata_same && !channel.sample_rate && !h.sample_rate) {
            // 采样率未知时只能按样本索引连续排列，时间轴不可用。
            continuous = true;
        }

        if (!continuous) {
            channel.continuous = false;
            channel.segments.push_back(
                TimeSegment{h.start_time, channel.raw_samples.size(), record.samples.size()});
            if (metadata_same) {
                add_warning(data.warnings, "通道 " + channel.source_name +
                                              " 存在时间间断或起点无法确认，已拆分为多个时间段，"
                                              "不自动拼接");
            } else {
                add_warning(data.warnings, "通道 " + channel.source_name +
                                              " 在记录 " + std::to_string(record_index + 1) +
                                              " 处采样率/灵敏度/物理量发生变化，已拆分为独立时间段");
            }
        } else {
            last_segment.count += record.samples.size();
        }
        channel.raw_samples.reserve(channel.raw_samples.size() + record.samples.size());
        for (const auto sample : record.samples) channel.raw_samples.push_back(sample);
    }
    if (data.channels.empty()) throw std::runtime_error("文件中没有可用的波形通道");
    for (auto &channel : data.channels) {
        channel.start_time = !channel.segments.empty() ? channel.segments.front().start : std::nullopt;
    }
}

} // namespace mdc::detail

namespace mdc {
namespace {
std::vector<std::uint8_t> read_whole_file(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("无法打开文件: " + path_to_utf8(path));
    in.seekg(0, std::ios::end);
    const auto end = in.tellg();
    if (end < 0) throw std::runtime_error("无法确定文件大小: " + path_to_utf8(path));
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(end));
    if (!bytes.empty() && !in.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("读取文件失败: " + path_to_utf8(path));
    return bytes;
}
} // namespace
} // namespace mdc

namespace mdc::detail {

MonitorData read_modified_mseed_file(const std::filesystem::path &path, const ReadOptions &) {
    const auto bytes = mdc::read_whole_file(path);
    if (bytes.empty()) throw std::runtime_error("文件为空");
    MonitorData data;
    data.source = path;
    data.format = FileFormat::ModifiedMseed;
    data.format_detail = "Modified mSEED（Steim-2）";
    std::vector<MseedRecord> records;
    std::size_t offset = 0;
    std::size_t record_number = 0;
    bool saw_standard = false;
    bool saw_modified = false;
    while (offset < bytes.size()) {
        ++record_number;
        const auto remaining = std::span<const std::uint8_t>(bytes).subspan(offset);
        try {
            auto header = parse_mseed_header(remaining);
            if (header.record_length == 0) throw std::runtime_error("记录长度未知");
            if (remaining.size() < header.record_length) throw std::runtime_error("记录被截断");
            MseedRecord record;
            record.header = header;
            record.samples = decode_mseed_samples(remaining.first(header.record_length), header);
            saw_standard = saw_standard || header.standard_v2;
            saw_modified = saw_modified || header.modified_layout;
            offset += header.record_length;
            records.push_back(std::move(record));
        } catch (const std::exception &e) {
            throw std::runtime_error("mSEED 记录 " + std::to_string(record_number) + "（第 " +
                                     std::to_string(offset + 1) + " 字节）: " + e.what());
        }
    }
    if (records.empty()) throw std::runtime_error("文件中没有 mSEED 波形记录");
    if (saw_standard && saw_modified) data.format_detail = "Modified mSEED（混合标准 v2/修改版头部）";
    else if (saw_standard) data.format_detail = "Modified mSEED（标准 v2 固定头 + 扩展字段，Steim-2）";
    assemble_mseed_channels(data, records);
    return data;
}

} // namespace mdc::detail
