#include "common/png_capture.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>

namespace gmtools::imgui {
namespace {

// PNG chunk CRC-32 (IEEE 802.3, reflected, polynomial 0xEDB88320).
std::uint32_t crc32_update(std::uint32_t crc, const std::uint8_t* data, std::size_t size) {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> result{};
        for (std::uint32_t index = 0; index < result.size(); ++index) {
            std::uint32_t value = index;
            for (int bit = 0; bit < 8; ++bit)
                value = (value & 1u) != 0 ? (value >> 1) ^ 0xEDB88320u : value >> 1;
            result[index] = value;
        }
        return result;
    }();
    for (std::size_t index = 0; index < size; ++index)
        crc = table[(crc ^ data[index]) & 0xFFu] ^ (crc >> 8);
    return crc;
}

// zlib Adler-32 with the standard 5552-byte batching bound so the running
// sums always stay inside 32 bits.
std::uint32_t adler32(const std::uint8_t* data, std::size_t size) {
    constexpr std::uint32_t modulus = 65521;
    constexpr std::size_t batch = 5552;
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    while (size > 0) {
        const std::size_t count = std::min(size, batch);
        size -= count;
        for (std::size_t index = 0; index < count; ++index) {
            a += *data++;
            b += a;
        }
        a %= modulus;
        b %= modulus;
    }
    return (b << 16) | a;
}

void write_u32_be(std::uint8_t* destination, std::uint32_t value) {
    destination[0] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
    destination[1] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
    destination[2] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    destination[3] = static_cast<std::uint8_t>(value & 0xFFu);
}

void append_u32_be(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(value & 0xFFu));
}

// Appends one PNG chunk: length, 4-byte type, data, CRC over type + data.
// `type` must point to exactly four ASCII bytes. `size` must fit in 32 bits,
// which every caller guarantees by splitting large payloads.
void append_chunk(std::vector<std::uint8_t>& out,
                  const char* type,
                  const std::uint8_t* data,
                  std::size_t size) {
    append_u32_be(out, static_cast<std::uint32_t>(size));
    for (int index = 0; index < 4; ++index)
        out.push_back(static_cast<std::uint8_t>(type[index]));
    std::uint32_t crc = 0xFFFFFFFFu;
    crc = crc32_update(crc, reinterpret_cast<const std::uint8_t*>(type), 4);
    if (size > 0)
        crc = crc32_update(crc, data, size);
    if (size > 0)
        out.insert(out.end(), data, data + size);
    append_u32_be(out, ~crc);
}

std::string rect_text(const PixelRect& rect) {
    return "裁剪矩形 (x=" + std::to_string(rect.x) + ", y=" + std::to_string(rect.y) +
           ", width=" + std::to_string(rect.width) + ", height=" + std::to_string(rect.height) + ")";
}

constexpr std::size_t png_limit = 0x7FFFFFFFu;
constexpr std::size_t idat_chunk_bytes = 1u << 20;

} // namespace

bool crop_and_flip_rgba8(const BottomUpRgba8Frame& frame,
                         const PixelRect& rect,
                         Rgba8Image& image,
                         std::string& error) {
    image = {};
    error.clear();

    constexpr std::size_t max_size = std::numeric_limits<std::size_t>::max();

    if (frame.pixels == nullptr) {
        error = "帧缓冲像素数据为空";
        return false;
    }
    if (frame.width <= 0 || frame.height <= 0) {
        error = "帧缓冲尺寸无效：" + std::to_string(frame.width) + "×" + std::to_string(frame.height);
        return false;
    }
    const std::size_t frame_width = static_cast<std::size_t>(frame.width);
    if (frame_width > max_size / 4) {
        error = "帧缓冲宽度过大，无法计算每行像素字节数";
        return false;
    }
    const std::size_t frame_row_bytes = frame_width * 4;
    const std::size_t stride = frame.row_stride_bytes == 0 ? frame_row_bytes : frame.row_stride_bytes;
    if (stride < frame_row_bytes) {
        error = "帧缓冲行跨度 " + std::to_string(stride) + " 小于每行所需的 " +
                std::to_string(frame_row_bytes) + " 字节";
        return false;
    }
    if (frame.height > 1 &&
        stride > (max_size - frame_row_bytes) / (static_cast<std::size_t>(frame.height) - 1)) {
        error = "帧缓冲行跨度导致地址计算溢出";
        return false;
    }

    // Use 64-bit comparisons so validation itself can never overflow on
    // hostile rectangles such as x = INT_MAX, width = INT_MAX.
    const auto frame_width_i = static_cast<std::int64_t>(frame.width);
    const auto frame_height_i = static_cast<std::int64_t>(frame.height);
    const auto x = static_cast<std::int64_t>(rect.x);
    const auto y = static_cast<std::int64_t>(rect.y);
    const auto width = static_cast<std::int64_t>(rect.width);
    const auto height = static_cast<std::int64_t>(rect.height);
    if (width <= 0 || height <= 0) {
        error = rect_text(rect) + "为空或尺寸无效（宽高必须为正）";
        return false;
    }
    if (x < 0 || y < 0) {
        error = rect_text(rect) + "的起点不能为负";
        return false;
    }
    if (x > frame_width_i - width || y > frame_height_i - height) {
        error = rect_text(rect) + "超出帧缓冲范围 " + std::to_string(frame.width) + "×" +
                std::to_string(frame.height);
        return false;
    }

    const std::size_t crop_width = static_cast<std::size_t>(rect.width);
    const std::size_t crop_height = static_cast<std::size_t>(rect.height);
    if (crop_width > max_size / 4) {
        error = "裁剪宽度过大，无法计算每行像素字节数";
        return false;
    }
    const std::size_t crop_row_bytes = crop_width * 4;
    if (crop_height > max_size / crop_row_bytes) {
        error = "裁剪后的图像尺寸过大，无法计算字节数";
        return false;
    }
    const std::size_t destination_bytes = crop_row_bytes * crop_height;
    const std::size_t source_x_offset = static_cast<std::size_t>(x) * 4;

    try {
        std::vector<std::uint8_t> pixels(destination_bytes);
        for (int row = 0; row < rect.height; ++row) {
            // Destination row 0 is the top of the requested rectangle. The
            // matching source scanline is stored last among the GL rows that
            // make up the top-down image, hence the vertical flip.
            const std::size_t top_down_row = static_cast<std::size_t>(y) + static_cast<std::size_t>(row);
            const std::size_t bottom_up_row = static_cast<std::size_t>(frame.height) - 1 - top_down_row;
            const std::uint8_t* source =
                frame.pixels + bottom_up_row * stride + source_x_offset;
            std::uint8_t* destination =
                pixels.data() + static_cast<std::size_t>(row) * crop_row_bytes;
            std::memcpy(destination, source, crop_row_bytes);
        }
        image.width = rect.width;
        image.height = rect.height;
        image.rgba = std::move(pixels);
    } catch (const std::bad_alloc&) {
        image = {};
        error = "内存不足：无法分配裁剪后的图像缓冲区";
        return false;
    } catch (const std::length_error&) {
        image = {};
        error = "裁剪后的图像尺寸超出可分配内存上限";
        return false;
    }
    return true;
}

bool encode_png_rgba8(const Rgba8Image& image,
                      std::vector<std::uint8_t>& png,
                      std::string& error) {
    png.clear();
    error.clear();

    constexpr std::size_t max_size = std::numeric_limits<std::size_t>::max();

    if (image.width <= 0 || image.height <= 0) {
        error = "图像尺寸无效：" + std::to_string(image.width) + "×" + std::to_string(image.height);
        return false;
    }
    if (static_cast<std::size_t>(image.width) > png_limit ||
        static_cast<std::size_t>(image.height) > png_limit) {
        error = "图像尺寸超过 PNG 上限 " + std::to_string(png_limit);
        return false;
    }

    const std::size_t width = static_cast<std::size_t>(image.width);
    const std::size_t height = static_cast<std::size_t>(image.height);
    if (width > max_size / 4) {
        error = "图像宽度过大，无法计算每行像素字节数";
        return false;
    }
    const std::size_t row_bytes = width * 4;
    if (height > max_size / row_bytes) {
        error = "图像尺寸过大，无法计算像素字节数";
        return false;
    }
    const std::size_t expected_bytes = row_bytes * height;
    if (image.rgba.size() != expected_bytes) {
        error = "图像像素字节数 " + std::to_string(image.rgba.size()) + " 与预期 " +
                std::to_string(expected_bytes) + " 不一致（" + std::to_string(image.width) + "×" +
                std::to_string(image.height) + "×4）";
        return false;
    }

    // Raw PNG data: one filter-type byte (0 = None) before every scanline.
    if (row_bytes > max_size - 1) {
        error = "图像每行字节数过大";
        return false;
    }
    const std::size_t scanline_bytes = row_bytes + 1;
    if (height > max_size / scanline_bytes) {
        error = "图像尺寸过大，无法计算 PNG 原始数据长度";
        return false;
    }
    const std::size_t raw_size = scanline_bytes * height;

    // zlib header (2) + Adler-32 (4) + 5 bytes per DEFLATE stored block.
    const std::size_t block_count = raw_size == 0 ? 1 : (raw_size - 1) / 0xFFFFu + 1;
    if (block_count > (max_size - 6) / 5) {
        error = "图像尺寸过大，无法计算 DEFLATE 数据长度";
        return false;
    }
    const std::size_t zlib_overhead = 6 + 5 * block_count;
    if (raw_size > max_size - zlib_overhead) {
        error = "图像尺寸过大，无法容纳 PNG 压缩数据";
        return false;
    }

    try {
        std::vector<std::uint8_t> raw(raw_size);
        for (int row = 0; row < image.height; ++row) {
            const std::size_t offset = static_cast<std::size_t>(row) * scanline_bytes;
            raw[offset] = 0; // filter type 0: None
            std::memcpy(raw.data() + offset + 1,
                        image.rgba.data() + static_cast<std::size_t>(row) * row_bytes,
                        row_bytes);
        }

        // zlib container wrapping DEFLATE stored blocks. 0x78 0x01 is a valid
        // header for stored data (FCHECK satisfies (CMF * 256 + FLG) % 31 == 0).
        std::vector<std::uint8_t> zdata;
        zdata.reserve(raw_size + zlib_overhead);
        zdata.push_back(0x78);
        zdata.push_back(0x01);
        std::size_t offset = 0;
        do {
            const std::size_t remaining = raw_size - offset;
            const std::size_t block = std::min<std::size_t>(remaining, 0xFFFFu);
            const bool final_block = offset + block == raw_size;
            zdata.push_back(final_block ? 0x01u : 0x00u); // BFINAL + BTYPE=00
            zdata.push_back(static_cast<std::uint8_t>(block & 0xFFu));
            zdata.push_back(static_cast<std::uint8_t>((block >> 8) & 0xFFu));
            const auto length = static_cast<std::uint16_t>(block);
            const auto complement = static_cast<std::uint16_t>(~length);
            zdata.push_back(static_cast<std::uint8_t>(complement & 0xFFu));
            zdata.push_back(static_cast<std::uint8_t>((complement >> 8) & 0xFFu));
            if (block > 0)
                zdata.insert(zdata.end(), raw.data() + offset, raw.data() + offset + block);
            offset += block;
        } while (offset < raw_size);
        append_u32_be(zdata, adler32(raw.data(), raw.size()));

        const std::size_t idat_count = zdata.empty() ? 1 : (zdata.size() - 1) / idat_chunk_bytes + 1;
        if (idat_count > (max_size - 45) / 12) {
            error = "图像尺寸过大，无法计算 PNG 分块开销";
            return false;
        }
        const std::size_t fixed_overhead = 45 + 12 * idat_count;
        if (zdata.size() > max_size - fixed_overhead) {
            error = "图像尺寸过大，无法容纳 PNG 文件";
            return false;
        }

        std::vector<std::uint8_t> encoded;
        encoded.reserve(zdata.size() + fixed_overhead);
        static constexpr std::array<std::uint8_t, 8> signature{
            0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        encoded.insert(encoded.end(), signature.begin(), signature.end());

        std::array<std::uint8_t, 13> ihdr{};
        write_u32_be(ihdr.data(), static_cast<std::uint32_t>(image.width));
        write_u32_be(ihdr.data() + 4, static_cast<std::uint32_t>(image.height));
        ihdr[8] = 8;  // bit depth
        ihdr[9] = 6;  // color type: truecolor with alpha
        ihdr[10] = 0; // compression method: DEFLATE
        ihdr[11] = 0; // filter method: adaptive filtering
        ihdr[12] = 0; // interlace method: none
        append_chunk(encoded, "IHDR", ihdr.data(), ihdr.size());

        // Large IDAT payloads are split into 1 MiB chunks; decoders treat all
        // consecutive IDAT chunks as one continuous zlib stream.
        for (std::size_t idat_offset = 0; idat_offset < zdata.size();
             idat_offset += idat_chunk_bytes) {
            const std::size_t length =
                std::min(idat_chunk_bytes, zdata.size() - idat_offset);
            append_chunk(encoded, "IDAT", zdata.data() + idat_offset, length);
        }
        append_chunk(encoded, "IEND", nullptr, 0);
        png.swap(encoded);
    } catch (const std::bad_alloc&) {
        png.clear();
        error = "内存不足：无法生成 PNG 数据";
        return false;
    } catch (const std::length_error&) {
        png.clear();
        error = "PNG 数据尺寸超出可分配内存上限";
        return false;
    }
    return true;
}

bool capture_framebuffer_png(const BottomUpRgba8Frame& frame,
                             const PixelRect& rect,
                             std::vector<std::uint8_t>& png,
                             std::string& error) {
    png.clear();
    error.clear();

    Rgba8Image image;
    if (!crop_and_flip_rgba8(frame, rect, image, error))
        return false;
    if (!encode_png_rgba8(image, png, error)) {
        png.clear();
        return false;
    }
    return true;
}

} // namespace gmtools::imgui
