// DAT 容器的块结构与内嵌 Modified mSEED 记录处理参考 REST (rest_data) 的
// formats/sit/sit_dat_reader.cpp（MIT，见 licenses/REST-data-MIT.txt）。
// 除 REST 已支持的 "!SIT-4S Zip File" 外，本项目还验证并支持实际样本使用的
// "!DAM Zip File" 容器头；两者均按 512 字节文件头 + 若干块处理。

#include "mseed_format.hpp"
#include "readers.hpp"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace mdc::detail {
namespace {

constexpr std::string_view kDamHeader = "!DAM Zip File";
constexpr std::string_view kSitHeader = "!SIT-4S Zip File";
constexpr std::uint32_t kMaxBlockBytes = 1024 * 1024;

std::uint32_t le32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

bool has_container_header(std::span<const std::uint8_t> bytes) {
    if (bytes.size() >= kDamHeader.size() &&
        std::memcmp(bytes.data(), kDamHeader.data(), kDamHeader.size()) == 0)
        return true;
    if (bytes.size() >= kSitHeader.size() &&
        std::memcmp(bytes.data(), kSitHeader.data(), kSitHeader.size()) == 0)
        return true;
    return false;
}

} // namespace

bool sniff_dat(std::span<const std::uint8_t> bytes) { return has_container_header(bytes); }

MonitorData read_dat_file(const std::filesystem::path &path, const ReadOptions &) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("无法打开 DAT 文件: " + path_to_utf8(path));
    in.seekg(0, std::ios::end);
    const auto end = in.tellg();
    if (end < 0) throw std::runtime_error("无法确定 DAT 文件大小: " + path_to_utf8(path));
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(end));
    if (!bytes.empty() && !in.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("读取 DAT 文件失败: " + path_to_utf8(path));
    if (bytes.size() < 512)
        throw std::runtime_error("DAT 文件被截断：缺少 512 字节文件头");
    const std::span<const std::uint8_t> all(bytes);
    if (!has_container_header(all))
        throw std::runtime_error(
            "无法识别的 DAT 文件头（需要 !DAM Zip File 或 !SIT-4S Zip File）");
    const bool is_dam = std::memcmp(bytes.data(), kDamHeader.data(), kDamHeader.size()) == 0;

    MonitorData data;
    data.source = path;
    data.format = FileFormat::Dat;
    data.format_detail = is_dam ? "DAT（!DAM Zip File 容器，内嵌 Modified mSEED / Steim-2）"
                                : "DAT（!SIT-4S Zip File 容器，内嵌 Modified mSEED / Steim-2）";

    std::vector<MseedRecord> records;
    std::size_t pos = 512;
    std::size_t block_index = 0;
    while (pos < bytes.size()) {
        const auto block_offset = pos;
        try {
            if (bytes.size() - pos < 8) throw std::runtime_error("块前缀被截断");
            const auto length = le32(bytes.data() + pos + 4);
            if (length == 0 || length > kMaxBlockBytes)
                throw std::runtime_error("不支持的 DAT 块长度: " + std::to_string(length));
            const std::size_t payload_start = pos + 8;
            if (payload_start + length > bytes.size())
                throw std::runtime_error("块负载被截断（声明长度 " + std::to_string(length) + "）");
            const std::size_t payload_end = payload_start + length;
            std::size_t cursor = payload_start;
            while (cursor < payload_end) {
                if (payload_end - cursor < 4) throw std::runtime_error("记录标记被截断");
                if (le32(bytes.data() + cursor) != 1)
                    throw std::runtime_error("DAT 记录标记无效（期望 1）");
                cursor += 4;
                const auto remaining = std::span<const std::uint8_t>(bytes).subspan(cursor);
                auto header = parse_mseed_header(remaining);
                if (header.record_length == 0) throw std::runtime_error("内嵌记录长度未知");
                if (header.record_length > payload_end - cursor)
                    throw std::runtime_error("内嵌 mSEED 记录超出块范围");
                MseedRecord record;
                record.samples =
                    decode_mseed_samples(remaining.first(header.record_length), header);
                record.header = header;
                records.push_back(std::move(record));
                cursor += header.record_length;
            }
            if (cursor != payload_end) throw std::runtime_error("块负载未完整解析");
            pos = payload_end;
            ++block_index;
        } catch (const std::exception &e) {
            throw std::runtime_error("DAT 块 " + std::to_string(block_index) + "（第 " +
                                     std::to_string(block_offset + 1) + " 字节）: " + e.what());
        }
    }
    if (records.empty()) throw std::runtime_error("DAT 文件中没有任何波形记录");
    assemble_mseed_channels(data, records);
    return data;
}

} // namespace mdc::detail
