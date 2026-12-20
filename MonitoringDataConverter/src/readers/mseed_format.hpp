#pragma once

#include "../core/data.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace mdc::detail {

struct MseedHeader {
    bool modified_layout{false};
    bool standard_v2{false};
    bool header_little_endian{false};
    bool has_extension{false};
    bool has_blockette_1001{false};
    std::uint32_t packet_word{};
    std::uint32_t sequence{};
    std::uint8_t packet_length_index{};

    std::string network;
    std::string station;
    std::string location;
    std::string channel;
    std::string channel_order; // Modified 扩展中的 NEZ 顺序
    std::uint8_t extension_byte{};

    std::optional<TimePoint> start_time;
    std::string time_error;
    std::optional<double> sample_rate;

    std::uint32_t sample_count{};
    int dimension{0};
    std::uint32_t dimension_sensitivity_raw{};
    std::uint32_t sensitivity{};
    std::uint8_t activity_flags{};
    std::uint8_t blockette_count{};
    std::int32_t time_correction{};
    std::uint16_t data_offset{};
    std::uint16_t first_blockette_offset{};
    std::uint8_t encoding{};
    std::uint8_t word_order{};
    std::uint8_t record_length_exponent{};
    std::size_t record_length{};
};

struct MseedRecord {
    MseedHeader header;
    std::vector<std::int32_t> samples;
};

MseedHeader parse_mseed_header(std::span<const std::uint8_t> bytes);
std::vector<std::int32_t> decode_mseed_samples(std::span<const std::uint8_t> record,
                                               const MseedHeader &header);
MseedRecord decode_mseed_record(std::span<const std::uint8_t> bytes);

// 由已解码记录组装通道；DAT 与独立 Modified mSEED 共用。
void assemble_mseed_channels(MonitorData &data, std::vector<MseedRecord> &records);

// 仅用于探测时检查一段数据是否可能是 Modified mSEED 记录头。
bool probe_modified_mseed_header(std::span<const std::uint8_t> bytes);

} // namespace mdc::detail
