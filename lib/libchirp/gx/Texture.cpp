#include "libchirp/gx/Texture.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <format>
#include <fstream>
#include <random>
#include <span>
#include <stdexcept>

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
  u8 Byte() { return Take(1)[0]; }
  u16 Word() {
    auto v = Take(2);
    return v[0] | u16(v[1]) << 8;
  }
};
u32 U32(std::span< const u8 > v) {
  return u32(v[0]) | u32(v[1]) << 8 | u32(v[2]) << 16 | u32(v[3]) << 24;
}
void Word(Bytes& out, u16 v) {
  out.push_back(v);
  out.push_back(v >> 8);
}
void Dword(Bytes& out, u32 v) {
  Word(out, v);
  Word(out, v >> 16);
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
  if (!p.parent_path().empty())
    std::filesystem::create_directories(p.parent_path());
  if (std::filesystem::exists(p)) {
    Check(Read(p) == bytes, "different image already exists at extraction path");
    return;
  }
  std::random_device random;
  Path staging;
  do {
    staging = p.parent_path() / (".retro-image-" + std::to_string(random()));
  } while (!std::filesystem::create_directory(staging));
  struct Cleanup {
    Path path;
    ~Cleanup() {
      std::error_code error;
      std::filesystem::remove_all(path, error);
    }
  } cleanup{staging};
  const auto staged = staging / "image";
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
  auto id = in.Byte(), mapped = in.Byte(), kind = in.Byte();
  u16 first = in.Word(), count = in.Word();
  auto entryBits = in.Byte();
  in.Take(4);
  Image im{in.Word(), in.Word()};
  auto bits = in.Byte(), descriptor = in.Byte();
  Check(im.w == width && im.h == height && !(descriptor & 0xc0),
        "unexpected TGA dimensions or layout");
  bool rle = kind == 9 || kind == 10 || kind == 11;
  if (rle)
    kind -= 8;
  Check(kind >= 1 && kind <= 3 && mapped == (kind == 1), "unsupported TGA type");
  in.Take(id);
  if (mapped) {
    Check(count && (bits == 8 || bits == 16), "invalid TGA color map");
    for (u32 n = 0; n < count; n++)
      im.palette.push_back(TgaColor(in, entryBits, entryBits == 16));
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
          Check(raw >= first && raw - first < count, "invalid TGA palette index");
          index = raw - first;
        } else if (kind == 3) {
          auto i = in.Byte();
          c = {i, i, i, u8(bits == 16 ? in.Byte() : 255)};
        } else
          c = TgaColor(in, bits, descriptor & 15);
      }
      size_t x = pos % width, y = pos / width;
      if (descriptor & 16)
        x = width - 1 - x;
      if (!(descriptor & 32))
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
  Bytes out{0, u8(indexed), u8(indexed ? 1 : 2)};
  Word(out, 0);
  Word(out, im.palette.size());
  out.push_back(indexed ? 32 : 0);
  Word(out, 0);
  Word(out, 0);
  Word(out, im.w);
  Word(out, im.h);
  out.push_back(bits);
  out.push_back(indexed ? 32 : 40);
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
    Input in{bytes};
    auto header = in.Take(128);
    auto field = [&](size_t i) { return U32(header.subspan(4 * i, 4)); };
    Check(!colors && field(0) == 0x20534444 && field(1) == 124 && field(3) == GetHeight() &&
              field(4) == GetWidth() && std::max(1u, field(7)) == GetMipCount() &&
              field(19) == 32 && (field(20) & 4) && field(21) == 0x31545844 && !field(28),
          "expected a 2D BC1/DXT1 DDS matching CTEX");
    m_data = BC1(*this, in.data, true);
    m_palette.clear();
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
}
void ChirpTexture::ExportImage(const Path& path) const {
  Validate(*this, path);
  auto f = GetFormat();
  if (f == TexFmt::CMPR) {
    auto mips = GetMipCount();
    Bytes out;
    std::array< u32, 32 > header{};
    header[0] = 0x20534444;
    header[1] = 124;
    header[2] = 0x81007 | (mips > 1 ? 0x20000 : 0);
    header[3] = GetHeight();
    header[4] = GetWidth();
    header[5] = ((header[3] + 3) / 4) * ((header[4] + 3) / 4) * 8;
    header[7] = mips;
    header[19] = 32;
    header[20] = 4;
    header[21] = 0x31545844;
    header[27] = mips > 1 ? 0x401008 : 0x1000;
    for (u32 n : header)
      Dword(out, n);
    auto blocks = BC1(*this, GetImageData(), false);
    out.insert(out.end(), blocks.begin(), blocks.end());
    Save(path, out);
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
} // namespace chirp::gx
