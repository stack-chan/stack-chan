#ifndef SHAPOGFX2D_COMPRESSED_HPP
#define SHAPOGFX2D_COMPRESSED_HPP

// Compressed images: pixels stored in flash as a raw DEFLATE stream
// (`bin/img2cpp --compress`) and expanded into RAM before they are used,
// typically once at start-up. Nothing draws from the compressed data: the
// result of decompress() is an ordinary Texture.
//
//   #include "garden.hpp"            // img2cpp --compress garden.png garden.hpp
//   void *pixels = <garden.pixelBytes() bytes of RAM, 2-byte aligned>;
//   g2::Texture tex;
//   if (g2::decompress(garden, pixels, garden.pixelBytes(), tex)) g.drawImage(tex, 0, 0);
//
// Photographs and rendered pictures in the 16-bit formats come out at a
// quarter to a half of their size; flat artwork much smaller. The cost is
// the RAM of the expanded picture and the time to expand it, so this suits
// targets with RAM to spare (PSRAM) and pictures that would not fit the
// flash otherwise. The stream holds the pixels as they lie in the memory of
// a little-endian target.

#include <cstddef>
#include <cstdint>

#include "shapoco/gfx2d/pixel.hpp"
#include "shapoco/gfx2d/surface.hpp"

namespace shapoco::gfx2d {

// An image whose pixels are a raw DEFLATE stream (RFC 1951). An aggregate,
// so it can be `const` data in flash.
struct CompressedTexture {
  PixelFormat format;
  int16_t width;
  int16_t height;
  uint32_t stride;     // bytes per row of the expanded image
  uint32_t dataBytes;  // of the stream
  const uint8_t *data;

  // Bytes of the expanded image
  size_t pixelBytes() const { return (size_t)stride * (size_t)height; }
};

// Expand a raw DEFLATE stream (no zlib or gzip header) of srcBytes bytes into
// dst. Returns the number of bytes written, or 0 if the stream is damaged,
// ends early or holds more than dstCapacity bytes (dst is then partly
// written). No memory is allocated; about 1.5 KB of stack is used.
size_t inflate(const uint8_t *src, size_t srcBytes, void *dst, size_t dstCapacity);

// Expand src into `pixels` (at least src.pixelBytes() bytes, aligned for the
// format: 2 bytes for the 16-bit ones) and describe the result in `out`.
// False (and `out` unchanged) if the buffer is too small or the stream does
// not hold exactly the image.
bool decompress(const CompressedTexture &src, void *pixels, size_t pixelCapacity, Texture &out);

}  // namespace shapoco::gfx2d

#endif
