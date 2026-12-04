#pragma once

#include "libchirp/ChirpCommon.hpp"

#include <bit>

namespace chirp::gx::detail {

// TGA has unaligned 16-bit fields. Keep their wire representation byte-aligned.
template < typename T >
struct LittleEndianField {
  std::array< u8, sizeof(T) > bytes{};

  constexpr LittleEndianField(T value = 0)
  : bytes(std::bit_cast< std::array< u8, sizeof(T) > >(SLittle(value))) {}
  constexpr operator T() const { return SLittle(std::bit_cast< T >(bytes)); }
};

struct TgaHeader {
  u8 idLength{};
  u8 colorMapType{};
  u8 imageType{};
  LittleEndianField< u16 > colorMapOrigin;
  LittleEndianField< u16 > colorMapLength;
  u8 colorMapDepth{};
  LittleEndianField< u16 > xOrigin;
  LittleEndianField< u16 > yOrigin;
  LittleEndianField< u16 > width;
  LittleEndianField< u16 > height;
  u8 pixelDepth{};
  u8 descriptor{};
};
static_assert(sizeof(TgaHeader) == 18);

constexpr u32 DdsFourCC = 0x4;
constexpr u32 DdsRgba = 0x41;       // DDPF_RGB | DDPF_ALPHAPIXELS
constexpr u32 DdsRequired = 0x1007; // Caps, height, width and pixel format.
constexpr u32 DdsPitch = 0x8;
constexpr u32 DdsMipCount = 0x20000;
constexpr u32 DdsLinearSize = 0x80000;
constexpr u32 DdsComplex = 0x8;
constexpr u32 DdsTexture = 0x1000;
constexpr u32 DdsMipMap = 0x400000;

struct DdsPixelFormat {
  LittleEndianField< u32 > size = sizeof(DdsPixelFormat);
  LittleEndianField< u32 > flags;
  FourCC fourCC;
  LittleEndianField< u32 > rgbBitCount;
  LittleEndianField< u32 > redMask;
  LittleEndianField< u32 > greenMask;
  LittleEndianField< u32 > blueMask;
  LittleEndianField< u32 > alphaMask;
};
static_assert(sizeof(DdsPixelFormat) == 32);

struct DdsHeader {
  LittleEndianField< u32 > size = sizeof(DdsHeader);
  LittleEndianField< u32 > flags;
  LittleEndianField< u32 > height;
  LittleEndianField< u32 > width;
  LittleEndianField< u32 > pitchOrLinearSize;
  LittleEndianField< u32 > depth;
  LittleEndianField< u32 > mipMapCount;
  std::array< LittleEndianField< u32 >, 11 > reserved;
  DdsPixelFormat pixelFormat;
  LittleEndianField< u32 > caps;
  LittleEndianField< u32 > caps2;
  LittleEndianField< u32 > caps3;
  LittleEndianField< u32 > caps4;
  LittleEndianField< u32 > reserved2;
};
static_assert(sizeof(DdsHeader) == 124);

struct DdsFileHeader {
  FourCC magic{"DDS "};
  DdsHeader header;
};
static_assert(sizeof(DdsFileHeader) == 128);

} // namespace chirp::gx::detail
