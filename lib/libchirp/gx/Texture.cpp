#include "libchirp/gx/Texture.hpp"
#include "Cmpr.hpp"
#include "ImageHeaders.hpp"
#include "libchirp/ChirpTemporaryFolder.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstring>
#include <format>
#include <fstream>
#include <span>
#include <stdexcept>
#include <type_traits>

namespace chirp::gx {
namespace {
using Bytes = std::vector< u8 >;
using Color = std::array< u8, 4 >;
using Path = std::filesystem::path;
void Check(bool ok, const char* msg) {
  if (!ok)
    throw std::runtime_error(msg);
}
struct Input {
  std::span< const u8 > data;
  std::span< const u8 > Take(size_t n) {
    Check(n <= data.size(), "truncated texture");
    auto result = data.first(n);
    data = data.subspan(n);
    return result;
  }
  template < typename T >
  T ReadHeader() {
    static_assert(std::is_trivially_copyable_v< T >);
    auto bytes = Take(sizeof(T));
    T header;
    std::memcpy(&header, bytes.data(), bytes.size());
    return header;
  }
  u8 Byte() { return Take(1)[0]; }
  u16 Word() {
    auto v = Take(2);
    return v[0] | u16(v[1]) << 8;
  }
};
template < typename T >
Bytes HeaderBytes(const T& header) {
  static_assert(std::is_trivially_copyable_v< T >);
  Bytes bytes(sizeof(T));
  std::memcpy(bytes.data(), &header, bytes.size());
  return bytes;
}
void Word(Bytes& out, u16 v) {
  out.push_back(v);
  out.push_back(v >> 8);
}
Bytes Read(const Path& p) {
  std::ifstream in(p, std::ios::binary | std::ios::ate);
  if (!in)
    throw std::runtime_error("cannot open image " + p.string());
  auto n = in.tellg();
  Check(n >= 0, "cannot determine image size");
  Bytes bytes(static_cast< size_t >(n));
  in.seekg(0);
  Check(bool(in.read(reinterpret_cast< char* >(bytes.data()), n)), "cannot read image");
  return bytes;
}
void Save(const Path& p, const Bytes& bytes) {
  if (std::filesystem::exists(p)) {
    Check(Read(p) == bytes, "different image already exists at extraction path");
    return;
  }
  const ChirpTemporaryFolder staging(p.parent_path());
  const auto staged = staging.GetPath() / "image";
  std::ofstream out(staged, std::ios::binary);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out.write(reinterpret_cast< const char* >(bytes.data()), bytes.size());
  out.close();
  std::error_code error;
  std::filesystem::create_hard_link(staged, p, error);
  if (error == std::errc::file_exists) {
    Check(Read(p) == bytes, "different image already exists at extraction path");
  } else if (error) {
    throw std::filesystem::filesystem_error("cannot publish extracted texture", staged, p, error);
  }
}
Path MipPath(const Path& p, unsigned level) {
  if (!level)
    return p;
  return p.parent_path() / (p.stem().string() + "_mips") /
         std::format("{}_{:02}.tga", p.stem().string(), level);
}
struct Image {
  u16 w, h;
  std::vector< Color > pixels, palette;
  std::vector< u16 > indices;
};
u8 Expand(unsigned value, unsigned bits) {
  auto max = (1u << bits) - 1;
  return (value * 255 + max / 2) / max;
}
Color Unpack(TexFmt f, u16 v) {
  if (f == TexFmt::RGB565)
    return {Expand(v >> 11, 5), Expand((v >> 5) & 63, 6), Expand(v & 31, 5), 255};
  if (f == TexFmt::RGB5A3) {
    if (v & 0x8000)
      return {Expand((v >> 10) & 31, 5), Expand((v >> 5) & 31, 5), Expand(v & 31, 5), 255};
    return {Expand((v >> 8) & 15, 4), Expand((v >> 4) & 15, 4), Expand(v & 15, 4),
            Expand(v >> 12, 3)};
  }
  u8 i = (f == TexFmt::I4 || f == TexFmt::IA4) ? (v & 15) * 17 : v & 255;
  u8 a = f == TexFmt::IA4 ? (v >> 4) * 17 : f == TexFmt::IA8 ? v >> 8 : 255;
  return {i, i, i, a};
}
u16 Pack(TexFmt f, Color color) {
  auto [r, g, b, a] = color;
  u16 i = (299u * r + 587u * g + 114u * b + 500) / 1000;
  switch (f) {
  case TexFmt::I4:
    return i >> 4;
  case TexFmt::I8:
    return i;
  case TexFmt::IA4:
    return (a & 240) | (i >> 4);
  case TexFmt::IA8:
    return (u16(a) << 8) | i;
  case TexFmt::RGB565:
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
  case TexFmt::RGB5A3:
    if (a == 255)
      return 0x8000 | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
    return ((a >> 5) << 12) | ((r >> 4) << 8) | (g & 240) | (b >> 4);
  default:
    throw std::runtime_error("unsupported GX pixel encoding");
  }
}
TexFmt PaletteFormat(PaletteFmt f) {
  switch (f) {
  case PaletteFmt::IA8:
    return TexFmt::IA8;
  case PaletteFmt::RGB565:
    return TexFmt::RGB565;
  case PaletteFmt::RGB5A3:
    return TexFmt::RGB5A3;
  }
  throw std::runtime_error("unknown palette format");
}
unsigned PaletteLimit(TexFmt f) {
  switch (f) {
  case TexFmt::C4:
    return 16;
  case TexFmt::C8:
    return 256;
  case TexFmt::C14X2:
    return 16384;
  default:
    return 0;
  }
}
Color TgaColor(Input& in, u8 bits, bool alpha) {
  if (bits == 15 || bits == 16) {
    auto v = in.Word();
    return {Expand(v >> 10 & 31, 5), Expand(v >> 5 & 31, 5), Expand(v & 31, 5),
            u8(alpha && !(v & 0x8000) ? 0 : 255)};
  }
  Check(bits == 24 || bits == 32, "invalid TGA color depth");
  auto v = in.Take(bits / 8);
  return {v[2], v[1], v[0], u8(bits == 32 ? v[3] : 255)};
}
Image ReadTga(const Bytes& bytes, u16 width, u16 height) {
  Input in{bytes};
  const auto header = in.ReadHeader< detail::TgaHeader >();
  Image im{header.width, header.height};
  auto kind = header.imageType;
  const bool mapped = header.colorMapType == 1;
  const auto bits = header.pixelDepth;
  Check(im.w == width && im.h == height && !(header.descriptor & 0xc0),
        "unexpected TGA dimensions or layout");
  bool rle = kind == 9 || kind == 10 || kind == 11;
  if (rle)
    kind -= 8;
  Check(kind >= 1 && kind <= 3 && header.colorMapType == (kind == 1), "unsupported TGA type");
  in.Take(header.idLength);
  if (mapped) {
    Check(header.colorMapLength && (bits == 8 || bits == 16), "invalid TGA color map");
    for (u32 n = 0; n < header.colorMapLength; n++)
      im.palette.push_back(TgaColor(in, header.colorMapDepth, header.colorMapDepth == 16));
  } else if (kind == 3)
    Check(bits == 8 || bits == 16, "invalid grayscale TGA");
  size_t n = size_t(width) * height;
  // Even a run-length packet represents at most 128 pixels.
  Check(!in.data.empty() && n <= in.data.size() * (rle ? 128ull : 1ull), "truncated TGA pixels");
  if (mapped)
    im.indices.resize(n);
  else
    im.pixels.resize(n);
  for (size_t pos = 0; pos < n;) {
    u8 packet = rle ? in.Byte() : 0;
    auto length = unsigned(packet & 127) + 1;
    Check(length <= n - pos, "invalid TGA run");
    Color c{};
    u16 index = 0;
    for (unsigned j = 0; j < length; j++, pos++) {
      if (j == 0 || !(packet & 128)) {
        if (mapped) {
          u16 raw = bits == 8 ? in.Byte() : in.Word();
          Check(raw >= header.colorMapOrigin && raw - header.colorMapOrigin < header.colorMapLength,
                "invalid TGA palette index");
          index = raw - header.colorMapOrigin;
        } else if (kind == 3) {
          auto i = in.Byte();
          c = {i, i, i, u8(bits == 16 ? in.Byte() : 255)};
        } else
          c = TgaColor(in, bits, header.descriptor & 15);
      }
      size_t x = pos % width, y = pos / width;
      if (header.descriptor & 16)
        x = width - 1 - x;
      if (!(header.descriptor & 32))
        y = height - 1 - y;
      if (mapped)
        im.indices[y * width + x] = index;
      else
        im.pixels[y * width + x] = c;
    }
  }
  return im;
}
Bytes WriteTga(const Image& im) {
  bool indexed = !im.palette.empty();
  u8 bits = indexed ? (im.palette.size() > 256 ? 16 : 8) : 32;
  detail::TgaHeader header{};
  header.colorMapType = indexed;
  header.imageType = indexed ? 1 : 2;
  header.colorMapLength = static_cast< u16 >(im.palette.size());
  header.colorMapDepth = indexed ? 32 : 0;
  header.width = im.w;
  header.height = im.h;
  header.pixelDepth = bits;
  header.descriptor = indexed ? 32 : 40;
  Bytes out = HeaderBytes(header);
  for (auto [r, g, b, a] : indexed ? im.palette : im.pixels)
    out.insert(out.end(), {b, g, r, a});
  if (indexed)
    for (auto i : im.indices) {
      if (bits == 8)
        out.push_back(i);
      else
        Word(out, i);
    }
  return out;
}
struct Tile {
  unsigned w, h, bytes;
};
Tile Layout(TexFmt f) {
  switch (f) {
  case TexFmt::I4:
  case TexFmt::C4:
  case TexFmt::CMPR:
    return {8, 8, 32};
  case TexFmt::I8:
  case TexFmt::IA4:
  case TexFmt::C8:
    return {8, 4, 32};
  case TexFmt::RGBA8:
    return {4, 4, 64};
  case TexFmt::IA8:
  case TexFmt::RGB565:
  case TexFmt::RGB5A3:
  case TexFmt::C14X2:
    return {4, 4, 32};
  default:
    throw std::runtime_error("unsupported uncompressed GX format");
  }
}
template < bool Encode >
void Tiles(TexFmt f, Image& im, Input& in, Bytes& out) {
  auto t = Layout(f);
  bool indexed = PaletteLimit(f) != 0;
  if constexpr (!Encode) {
    size_t needed = size_t((im.w + t.w - 1) / t.w) * ((im.h + t.h - 1) / t.h) * t.bytes;
    Check(needed <= in.data.size(), "truncated GX image");
    if (indexed)
      im.indices.resize(size_t(im.w) * im.h);
    else
      im.pixels.resize(size_t(im.w) * im.h);
  }
  for (unsigned y = 0; y < im.h; y += t.h)
    for (unsigned x = 0; x < im.w; x += t.w) {
      std::array< u8, 64 > tile{};
      if constexpr (!Encode) {
        auto data = in.Take(t.bytes);
        std::copy(data.begin(), data.end(), tile.begin());
      }
      for (unsigned k = 0; k < t.w * t.h; k++) {
        auto px = x + k % t.w, py = y + k / t.w;
        if (px >= im.w || py >= im.h)
          continue;
        auto p = size_t(py) * im.w + px;
        if (f == TexFmt::RGBA8) {
          if constexpr (Encode) {
            auto [r, g, b, a] = im.pixels[p];
            tile[2 * k] = a;
            tile[2 * k + 1] = r;
            tile[32 + 2 * k] = g;
            tile[33 + 2 * k] = b;
          } else
            im.pixels[p] = {tile[2 * k + 1], tile[32 + 2 * k], tile[33 + 2 * k], tile[2 * k]};
        } else {
          u16 v = 0;
          if constexpr (Encode)
            v = indexed ? im.indices[p] : Pack(f, im.pixels[p]);
          if (t.w * t.h == 64) {
            unsigned shift = k % 2 ? 0 : 4;
            if constexpr (Encode)
              tile[k / 2] |= v << shift;
            else
              v = (tile[k / 2] >> shift) & 15;
          } else if (t.w * t.h == 32) {
            if constexpr (Encode)
              tile[k] = v;
            else
              v = tile[k];
          } else {
            if constexpr (Encode) {
              tile[2 * k] = v >> 8;
              tile[2 * k + 1] = v;
            } else
              v = u16(tile[2 * k]) << 8 | tile[2 * k + 1];
          }
          if constexpr (!Encode) {
            if (indexed) {
              v &= PaletteLimit(f) - 1;
              Check(v < im.palette.size(), "GX palette index out of bounds");
              im.indices[p] = v;
            } else
              im.pixels[p] = Unpack(f, v);
          }
        }
      }
      if constexpr (Encode)
        out.insert(out.end(), tile.begin(), tile.begin() + t.bytes);
    }
}
unsigned Dim(u16 v, unsigned level) { return std::max(1u, unsigned(v) >> level); }
Bytes BC1(const ChirpTexture& tex, std::span< const u8 > data, bool toGX) {
  Input in{data};
  Bytes out;
  for (unsigned level = 0; level < tex.GetMipCount(); level++) {
    unsigned w = (Dim(tex.GetWidth(), level) + 3) / 4, h = (Dim(tex.GetHeight(), level) + 3) / 4;
    size_t linear = size_t(w) * h * 8, tiled = size_t((w + 1) / 2) * ((h + 1) / 2) * 32;
    auto src = in.Take(toGX ? linear : tiled);
    Bytes dst(toGX ? tiled : linear);
    size_t pos = 0;
    for (unsigned y = 0; y < h; y += 2)
      for (unsigned x = 0; x < w; x += 2)
        for (unsigned k = 0; k < 4; k++, pos += 8) {
          unsigned col = x + k % 2, row = y + k / 2;
          if (col >= w || row >= h)
            continue;
          size_t idx = (size_t(row) * w + col) * 8;
          const u8* from = src.data() + (toGX ? idx : pos);
          u8* to = dst.data() + (toGX ? pos : idx);
          to[0] = from[1];
          to[1] = from[0];
          to[2] = from[3];
          to[3] = from[2];
          for (unsigned i = 4; i < 8; i++) {
            auto v = from[i];
            to[i] = ((v & 3) << 6) | ((v & 12) << 2) | ((v & 48) >> 2) | (v >> 6);
          }
        }
    out.insert(out.end(), dst.begin(), dst.end());
  }
  Check(in.data.empty(), "extra bytes following BC1 mip chain");
  return out;
}
size_t Bc1LevelSize(unsigned width, unsigned height) {
  return size_t((width + 3) / 4) * ((height + 3) / 4) * 8;
}

Bytes ReadDds(const ChirpTexture& texture, Input in) {
  const auto file = in.ReadHeader< detail::DdsFileHeader >();
  const auto& header = file.header;
  const auto& format = header.pixelFormat;
  Check(file.magic == "DDS " && header.size == sizeof(header) &&
            header.height == texture.GetHeight() && header.width == texture.GetWidth() &&
            std::max< u32 >(1, header.mipMapCount) == texture.GetMipCount() &&
            format.size == sizeof(format) && !header.caps2,
        "expected a 2D DDS matching CTEX");
  if (format.flags & detail::DdsFourCC) {
    Check(format.fourCC == "DXT1", "expected BC1/DXT1 DDS");
    return BC1(texture, in.data, true);
  }

  const bool bgra = format.redMask == 0x00ff0000 && format.blueMask == 0x000000ff;
  Check(format.flags == detail::DdsRgba && format.rgbBitCount == 32 &&
            format.greenMask == 0x0000ff00 && format.alphaMask == 0xff000000 &&
            (bgra || (format.redMask == 0x000000ff && format.blueMask == 0x00ff0000)) &&
            (!(header.flags & detail::DdsPitch) || header.pitchOrLinearSize == header.width * 4),
        "expected tightly packed RGBA8 or BGRA8 DDS");
  Bytes blocks;
  for (unsigned level = 0; level < texture.GetMipCount(); ++level) {
    const auto width = Dim(texture.GetWidth(), level);
    const auto height = Dim(texture.GetHeight(), level);
    auto pixels = in.Take(size_t(width) * height * 4);
    Bytes converted;
    if (bgra) {
      converted.assign(pixels.begin(), pixels.end());
      for (size_t i = 0; i < converted.size(); i += 4)
        std::swap(converted[i], converted[i + 2]);
      pixels = converted;
    }
    auto encoded = detail::EncodeCmprLevel(pixels, width, height);
    blocks.insert(blocks.end(), encoded.begin(), encoded.end());
  }
  Check(in.data.empty(), "extra bytes following DDS mip chain");
  return BC1(texture, blocks, true);
}

Bytes WriteDds(const ChirpTexture& texture) {
  const unsigned width = texture.GetWidth(), height = texture.GetHeight(),
                 mips = texture.GetMipCount();
  auto blocks = BC1(texture, texture.GetImageData(), false);
  Input input{blocks};
  bool rgba = false;
  for (unsigned level = 0; level < mips && !rgba; ++level) {
    const auto w = Dim(width, level), h = Dim(height, level);
    rgba = detail::HasColoredTransparency(input.Take(Bc1LevelSize(w, h)), w, h);
  }

  detail::DdsFileHeader file{};
  auto& header = file.header;
  header.flags = detail::DdsRequired | (rgba ? detail::DdsPitch : detail::DdsLinearSize);
  header.height = height;
  header.width = width;
  header.mipMapCount = mips;
  header.caps = detail::DdsTexture;
  if (mips > 1) {
    header.flags = header.flags | detail::DdsMipCount;
    header.caps = header.caps | detail::DdsComplex | detail::DdsMipMap;
  }
  if (!rgba) {
    header.pitchOrLinearSize = static_cast< u32 >(Bc1LevelSize(width, height));
    header.pixelFormat.flags = detail::DdsFourCC;
    header.pixelFormat.fourCC = "DXT1";
    auto output = HeaderBytes(file);
    output.insert(output.end(), blocks.begin(), blocks.end());
    return output;
  }

  header.pitchOrLinearSize = width * 4;
  auto& format = header.pixelFormat;
  format.flags = detail::DdsRgba;
  format.rgbBitCount = 32;
  format.redMask = 0x000000ff;
  format.greenMask = 0x0000ff00;
  format.blueMask = 0x00ff0000;
  format.alphaMask = 0xff000000;
  auto output = HeaderBytes(file);
  input = {blocks};
  for (unsigned level = 0; level < mips; ++level) {
    const auto w = Dim(width, level), h = Dim(height, level);
    auto pixels = detail::DecodeCmprLevel(input.Take(Bc1LevelSize(w, h)), w, h);
    output.insert(output.end(), pixels.begin(), pixels.end());
  }
  return output;
}
size_t LevelSize(TexFmt format, unsigned width, unsigned height) {
  auto tile = Layout(format);
  return size_t((width + tile.w - 1) / tile.w) * ((height + tile.h - 1) / tile.h) * tile.bytes;
}
size_t TileOffset(Tile tile, unsigned width, unsigned x, unsigned y) {
  return (size_t(y / tile.h) * ((width + tile.w - 1) / tile.w) + x / tile.w) * tile.bytes;
}
void ValidateMipMask(const ChirpTexture& texture, u16 mask) {
  const auto count = texture.GetMipCount();
  Check(texture.GetWidth() && texture.GetHeight() && count &&
            count <= std::bit_width(std::max(texture.GetWidth(), texture.GetHeight())) &&
            !(mask & 1) && !(unsigned(mask) >> count),
        "invalid CTEX mip layout");
}
std::optional< std::vector< u8 > > GenerateTextureMip(TexFmt format, unsigned width,
                                                      unsigned height, std::span< const u8 > source,
                                                      unsigned shift) {
  const unsigned w = std::max(1u, width >> shift);
  const unsigned h = std::max(1u, height >> shift);
  const auto tile = Layout(format);
  std::vector< u8 > next(LevelSize(format, w, h));
  for (unsigned y = 0; y < h; ++y) {
    for (unsigned x = 0; x < w; ++x) {
      const unsigned sx = x << shift, sy = y << shift;
      auto src = source.subspan(TileOffset(tile, width, sx, sy), tile.bytes);
      auto dst = std::span(next).subspan(TileOffset(tile, w, x, y), tile.bytes);
      const auto from = (sy % tile.h) * tile.w + sx % tile.w;
      const auto to = (y % tile.h) * tile.w + x % tile.w;
      if (format == TexFmt::CMPR) {
        // A destination block can reuse selectors only if its sampled blocks share endpoints.
        src = src.subspan(((sy % 8) / 4 * 2 + (sx % 8) / 4) * 8, 8);
        dst = dst.subspan(((y % 8) / 4 * 2 + (x % 8) / 4) * 8, 8);
        if ((x % 4) == 0 && (y % 4) == 0)
          std::ranges::copy(src.first(4), dst.begin());
        else if (!std::ranges::equal(src.first(4), dst.first(4)))
          return {};
        auto selector = (src[4 + sy % 4] >> (6 - 2 * (sx % 4))) & 3;
        dst[4 + y % 4] |= u8(selector << (6 - 2 * (x % 4)));
      } else if (tile.w == 8 && tile.h == 8) {
        const auto index = (src[from / 2] >> (from % 2 ? 0 : 4)) & 15;
        dst[to / 2] |= u8(index << (to % 2 ? 0 : 4));
      } else if (tile.w == 8) {
        dst[to] = src[from];
      } else {
        std::ranges::copy(src.subspan(2 * from, 2), dst.begin() + 2 * to);
        if (format == TexFmt::RGBA8)
          std::ranges::copy(src.subspan(32 + 2 * from, 2), dst.begin() + 32 + 2 * to);
      }
    }
  }
  return next;
}
void Validate(const ChirpTexture& tex, const Path& path) {
  Check(tex.GetWidth() && tex.GetHeight() && tex.GetMipCount() &&
            tex.GetMipCount() <= std::bit_width(std::max(tex.GetWidth(), tex.GetHeight())),
        "invalid mip dimensions");
  auto ext = path.extension().string();
  std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return std::tolower(c); });
  Check(ext == (tex.GetFormat() == TexFmt::CMPR ? ".dds" : ".tga"),
        "CMPR requires DDS, other GX formats require TGA");
}
} // namespace
void ChirpTexture::ImportImage(const Path& path, u16 colors) {
  Bytes imageData, paletteData;
  Validate(*this, path);
  auto f = GetFormat();
  if (f == TexFmt::CMPR) {
    auto bytes = Read(path);
    Check(!colors, "unexpected CTEX palette count for CMPR");
    m_data = ReadDds(*this, Input{bytes});
    m_palette.clear();
    m_generatedMipMask = m_rootMipMask = 0;
    return;
  }
  for (unsigned i = 0; i < GetMipCount(); i++) {
    auto im = ReadTga(Read(MipPath(path, i)), Dim(GetWidth(), i), Dim(GetHeight(), i));
    if (auto limit = PaletteLimit(f)) {
      Check(!im.palette.empty() && im.palette.size() <= limit &&
                (!colors || im.palette.size() == colors),
            "indexed GX texture needs a matching TGA color map");
      Bytes palette;
      for (auto c : im.palette) {
        u16 v = Pack(PaletteFormat(GetPaletteFormat()), c);
        palette.push_back(v >> 8);
        palette.push_back(v);
      }
      if (i == 0)
        paletteData = std::move(palette);
      else
        Check(palette == paletteData, "mip palette mismatch");
    } else {
      Check(!colors, "unexpected CTEX palette count");
      if (!im.palette.empty())
        for (auto id : im.indices)
          im.pixels.push_back(im.palette[id]);
    }
    Input unused{};
    Tiles< true >(f, im, unused, imageData);
  }
  m_data = std::move(imageData);
  m_palette = std::move(paletteData);
  m_generatedMipMask = m_rootMipMask = 0;
}
void ChirpTexture::ExportImage(const Path& path) const {
  Validate(*this, path);
  auto f = GetFormat();
  if (f == TexFmt::CMPR) {
    Save(path, WriteDds(*this));
    return;
  }
  std::vector< Color > palette;
  auto& raw = GetPaletteData();
  auto limit = PaletteLimit(f);
  Check(raw.size() % 2 == 0 && raw.size() / 2 <= limit && (!limit || !raw.empty()),
        "invalid CTEX palette size");
  for (size_t i = 0; i < raw.size(); i += 2)
    palette.push_back(Unpack(PaletteFormat(GetPaletteFormat()), (u16(raw[i]) << 8) | raw[i + 1]));
  Input in{GetImageData()};
  std::vector< Bytes > levels;
  for (unsigned i = 0; i < GetMipCount(); i++) {
    Image im{u16(Dim(GetWidth(), i)), u16(Dim(GetHeight(), i)), {}, palette, {}};
    Bytes unused;
    Tiles< false >(f, im, in, unused);
    levels.push_back(WriteTga(im));
  }
  Check(in.data.empty(), "extra GX image data");
  for (size_t i = 0; i < levels.size(); i++)
    Save(MipPath(path, i), levels[i]);
}

size_t ChirpTexture::GetMipByteSize(unsigned level) const {
  Check(level < m_mipCount && level < 16, "invalid mip level");
  return LevelSize(m_format, Dim(m_width, level), Dim(m_height, level));
}

ChirpTexture ChirpTexture::MakeMipImage(unsigned level) const {
  return {m_name,
          u16(Dim(m_width, level)),
          u16(Dim(m_height, level)),
          m_format,
          m_paletteFormat,
          1,
          m_wrapS,
          m_wrapT,
          m_minFilter,
          m_magFilter,
          m_anisotropy,
          m_minLod,
          m_maxLod,
          m_lodBias,
          m_biasClamp,
          m_edgeLod};
}

ChirpTexture ChirpTexture::GetMipImage(unsigned level) const {
  const auto size = GetMipByteSize(level);
  Input input{m_data};
  for (unsigned i = 0; i < level; ++i)
    input.Take(GetMipByteSize(i));
  auto bytes = input.Take(size);
  auto image = MakeMipImage(level);
  image.m_palette = m_palette;
  image.m_data.assign(bytes.begin(), bytes.end());
  return image;
}

u16 ChirpTexture::FindRegenerableMipLevels(MipSource source) const {
  ValidateMipMask(*this, 0);
  Input input{m_data};
  std::span< const u8 > previous, base;
  u16 mask = 0;
  for (unsigned i = 0; i < m_mipCount; ++i) {
    const auto size = GetMipByteSize(i);
    if (input.data.size() < size)
      return 0; // Preserve legacy short images verbatim.
    const auto bytes = input.Take(size);
    if (i == 0) {
      base = bytes;
    } else {
      const bool root = source == MipSource::Root;
      const unsigned parent = root ? 0 : i - 1;
      auto generated = GenerateTextureMip(m_format, Dim(m_width, parent), Dim(m_height, parent),
                                          root ? base : previous, i - parent);
      if (generated && std::ranges::equal(*generated, bytes))
        mask |= u16(1u << i);
    }
    previous = bytes;
  }
  return input.data.empty() ? mask : 0;
}

void ChirpTexture::ValidateGeneratedMips(u16 mask, u16 rootMask) const {
  Check(!(rootMask & ~mask), "root source selected for an authored level");
  if (!mask)
    return;
  ValidateMipMask(*this, mask);
  const u16 previous = mask & ~rootMask;
  if (previous)
    Check(!(previous & ~FindRegenerableMipLevels()),
          "stored mip differs from its preceding source");
  if (rootMask)
    Check(!(rootMask & ~FindRegenerableMipLevels(MipSource::Root)),
          "stored mip differs from its root source");
}

void ChirpTexture::SetGeneratedMipMask(u16 mask, u16 rootMask) {
  ValidateGeneratedMips(mask, rootMask);
  m_generatedMipMask = mask;
  m_rootMipMask = rootMask;
}

ChirpTexture::ChirpImageData ChirpTexture::PackMipLevels() const {
  if (!m_generatedMipMask)
    return m_data;
  ValidateGeneratedMips(m_generatedMipMask, m_rootMipMask);
  Input input{m_data};
  Bytes packed;
  for (unsigned i = 0; i < m_mipCount; ++i) {
    const auto data = input.Take(GetMipByteSize(i));
    if (!(m_generatedMipMask & (1u << i)))
      packed.insert(packed.end(), data.begin(), data.end());
  }
  return packed;
}

void ChirpTexture::UnpackMipLevels(u16 mask, std::span< const u8 > stored, u16 rootMask) {
  Check(!(rootMask & ~mask), "root source selected for an authored level");
  ValidateMipMask(*this, mask);
  Bytes chain;
  Input input{stored};
  size_t previous = 0;
  for (unsigned i = 0; i < m_mipCount; ++i) {
    const auto start = chain.size();
    if (mask & (1u << i)) {
      const bool root = rootMask & (1u << i);
      const unsigned parent = root ? 0 : i - 1;
      const auto source = std::span(chain).subspan(root ? 0 : previous, GetMipByteSize(parent));
      auto mip = GenerateTextureMip(m_format, Dim(m_width, parent), Dim(m_height, parent), source,
                                    i - parent);
      Check(mip.has_value(), "cannot regenerate CMPR mip from these endpoints");
      chain.insert(chain.end(), mip->begin(), mip->end());
    } else {
      const auto data = input.Take(GetMipByteSize(i));
      chain.insert(chain.end(), data.begin(), data.end());
    }
    previous = start;
  }
  Check(input.data.empty(), "extra bytes after stored mip levels");
  m_data = std::move(chain);
  m_generatedMipMask = mask;
  m_rootMipMask = rootMask;
}

void ChirpTexture::ImportMipImages(const MipImagePaths& paths, u16 colors, u16 rootMask) {
  ValidateMipMask(*this, 0);
  Check(paths.size() == m_mipCount && paths.front(),
        "expected an authored base and one entry per mip");
  u16 mask = 0;
  Bytes packed, palette;
  for (unsigned i = 0; i < paths.size(); ++i) {
    if (!paths[i]) {
      mask |= u16(1u << i);
      continue;
    }
    auto image = MakeMipImage(i);
    image.ImportImage(*paths[i], colors);
    if (!i)
      palette = std::move(image.m_palette);
    else
      Check(palette == image.m_palette, "mip palette mismatch");
    packed.insert(packed.end(), image.m_data.begin(), image.m_data.end());
  }
  UnpackMipLevels(mask, packed, rootMask);
  m_palette = std::move(palette);
}
} // namespace chirp::gx
