#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gmtools::imgui {

// Minimal, dependency-free helpers for exporting chart framebuffers as PNG.
// This module only handles pixels and PNG bytes: it performs no OpenGL,
// ImGui, window or file-system calls. The caller owns the GL readback and
// the output file.
//
// The source image is the RGBA8 framebuffer returned by glReadPixels: rows are
// stored bottom-up (row 0 is the bottom scanline), channels are R,G,B,A in
// that order, and rows may be padded according to GL_PACK_ALIGNMENT.

struct BottomUpRgba8Frame {
    const std::uint8_t* pixels{nullptr};
    int width{0};
    int height{0};
    // Bytes between the starts of two consecutive rows. Zero selects the
    // packed value width * 4; otherwise it must be at least width * 4.
    std::size_t row_stride_bytes{0};
};

// Pixel rectangle in top-down image coordinates: x = 0 is the left edge and
// y = 0 is the top edge of the full framebuffer image (the scanline that
// glReadPixels stores last). x/y identify the crop origin itself.
struct PixelRect {
    int x{0};
    int y{0};
    int width{0};
    int height{0};
};

// Cropped RGBA8 image with rows stored top-down and no row padding.
struct Rgba8Image {
    int width{0};
    int height{0};
    std::vector<std::uint8_t> rgba;
};

// Crops `rect` out of a bottom-up framebuffer and flips the rows so that
// `image` is a tightly packed top-down RGBA8 image. The rectangle must be
// non-empty and lie completely inside the source framebuffer; any other
// rectangle, a null pixel pointer, invalid dimensions or a too-small stride
// returns false. Alpha is copied unchanged (no premultiplication is undone).
//
// On failure `image` is cleared and `error` contains a description. On
// success `error` is cleared. No exception is thrown for validation failures.
bool crop_and_flip_rgba8(const BottomUpRgba8Frame& frame,
                         const PixelRect& rect,
                         Rgba8Image& image,
                         std::string& error);

// Encodes a top-down RGBA8 image as a PNG file (signature, IHDR, IDAT, IEND).
// The image must be non-empty and `image.rgba` must contain exactly
// width * height * 4 bytes. Dimensions must fit the PNG limit (2^31 - 1).
//
// This is a deliberately minimal PNG encoder for chart export: 8-bit RGBA,
// no interlacing, no ancillary chunks, filter type 0 on every scanline, and
// DEFLATE stored (uncompressed) blocks. It has no zlib/stb dependency; CRC-32
// and Adler-32 are computed internally. Output is a valid PNG readable by
// standard viewers, at the cost of a larger file than compressed encoders.
//
// On failure `png` is cleared and `error` contains a description. On success
// `error` is cleared. No exception is thrown for validation failures.
bool encode_png_rgba8(const Rgba8Image& image,
                      std::vector<std::uint8_t>& png,
                      std::string& error);

// Convenience entry point: crop + vertical flip from a bottom-up framebuffer
// followed by PNG encoding. On failure `png` is cleared and `error` describes
// the first failing step. On success `error` is cleared.
bool capture_framebuffer_png(const BottomUpRgba8Frame& frame,
                             const PixelRect& rect,
                             std::vector<std::uint8_t>& png,
                             std::string& error);

} // namespace gmtools::imgui
