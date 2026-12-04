#include "libchirp/ChirpBinary.hpp"
#include "libchirp/ChirpTemporaryFolder.hpp"
#include "libchirp/gx/Texture.hpp"
#include "libchirp/libchirp.hpp"
#include "libchirp/section/ChirpBinaryTextures.hpp"
#include <algorithm>
#include <athena/MemoryReader.hpp>
#include <athena/VectorWriter.hpp>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace chirp::gx;
namespace fs = std::filesystem;
using Bytes = std::vector< u8 >;

void CheckContainerOrder(const fs::path& root) {
  using namespace chirp::binary;
  // An indexed TGA with red and green BGR entries, alternating in each row.
  Bytes tga = {0, 1, 1, 0, 0, 2, 0, 24, 0, 0, 0, 0, 8, 0, 8, 0, 8, 32, 0, 0, 255, 0, 255, 0};
  for (unsigned i = 0; i < 64; i++)
    tga.push_back(i % 2);
  const auto file = root / "red-green.tga";
  {
    std::ofstream out(file, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.write(reinterpret_cast< const char* >(tga.data()), tga.size());
  }
  const Bytes palette{0xf8, 0, 0x07, 0xe0};
  const Bytes indices(32, 0x01);
  for (auto order : {athena::Endian::Big, athena::Endian::Little}) {
    ChirpBinary binary;
    auto* textures = binary.CreateSection< ChirpBinaryTextures >("CTEX");
    auto* image = textures->CreateTexture("pattern", 8, 8, TexFmt::C4, PaletteFmt::RGB565);
    image->ImportImage(file, 2);
    if (image->GetPaletteData() != palette || image->GetImageData() != indices)
      throw std::runtime_error("GX palette or tiled indices differ from hardware layout");
    athena::io::VectorWriter writer;
    writer.setEndian(order);
    if (!binary.Export(writer))
      throw std::runtime_error("Cannot export texture");
    const auto& bytes = writer.data();
    const auto offset = [&](size_t field) {
      size_t value = 0;
      for (size_t i = 0; i < 4; ++i)
        value = (value << 8) | bytes.at(32 + field + (order == athena::Endian::Big ? i : 3 - i));
      return 32 + value;
    };
    auto check = [&](size_t field, const Bytes& expected) {
      const size_t start = offset(field);
      if (start > bytes.size() || bytes.size() - start < expected.size() ||
          !std::equal(expected.begin(), expected.end(), bytes.begin() + start))
        throw std::runtime_error("CHIRB changed hardware texture bytes");
    };
    check(16, indices);
    check(20, palette);
    athena::io::MemoryReader reader(bytes.data(), bytes.size());
    reader.setEndian(order);
    ChirpBinary imported;
    if (!imported.Import(reader))
      throw std::runtime_error("Cannot read CTEX");
    const auto* result = imported.GetSection< ChirpBinaryTextures >("CTEX")->GetTexture("pattern");
    if (!result || result->GetPaletteData() != palette || result->GetImageData() != indices)
      throw std::runtime_error("Imported texture cannot be uploaded directly");
  }
  // A packed RGB565 texel has the same high-byte-first representation.
  ChirpTexture rgb("pattern", 8, 8, TexFmt::RGB565);
  rgb.ImportImage(file);
  for (size_t i = 0; i < rgb.GetImageData().size(); ++i)
    if (rgb.GetImageData()[i] != palette[i % 4])
      throw std::runtime_error("Invalid GX RGB565 byte order");
}

void CheckMixedMips(u16 rootMask) {
  using namespace chirp::binary;
  ChirpBinary binary;
  auto* section = binary.CreateSection< ChirpBinaryTextures >("CTEX");
  auto* texture = section->CreateTexture("mixed", 8, 8, TexFmt::I8, PaletteFmt::IA8, 4);
  Bytes packed(96);
  packed[64] = 0xab;
  texture->UnpackMipLevels(0x0a, packed, rootMask);
  const auto expanded = texture->GetImageData();
  if (expanded.size() != 160 || expanded[96] != 0xab || expanded[128] != (rootMask ? 0 : 0xab) ||
      texture->PackMipLevels() != packed)
    throw std::runtime_error("incorrect mixed GX chain");
  for (const auto order : {athena::Endian::Big, athena::Endian::Little}) {
    athena::io::VectorWriter writer;
    writer.setEndian(order);
    if (!binary.Export(writer))
      throw std::runtime_error("cannot write mixed CTEX");
    const auto& bytes = writer.data();
    athena::io::MemoryReader reader(bytes.data(), bytes.size());
    reader.setEndian(order);
    ChirpBinary round;
    if (!round.Import(reader))
      throw std::runtime_error("cannot read mixed CTEX");
    auto* textures = round.GetSection< ChirpBinaryTextures >("CTEX");
    if (textures->GetMajorVersion() != 0 || textures->GetMinorVersion() != 2)
      throw std::runtime_error("mixed mip source selection requires CTEX 0.2");
    auto* result = textures->GetTexture("mixed");
    if (!result || result->GetRootMipMask() != rootMask || result->GetGeneratedMipMask() != 0x0a ||
        result->GetImageData() != expanded)
      throw std::runtime_error("mixed CTEX lost authored data or mip mask");
  }
  for (const u16 mask : {1, 16, 0}) {
    try {
      texture->UnpackMipLevels(mask, packed);
    } catch (const std::runtime_error&) {
      if (texture->GetGeneratedMipMask() == 0x0a && texture->GetImageData() == expanded)
        continue;
    }
    throw std::runtime_error("accepted an invalid mip plan or changed existing data");
  }
}

void RoundTrip(const fs::path& root, TexFmt format, size_t byteCount) {
  ChirpTexture original("pattern", 8, 8, format);
  auto& pixels = original.GetImageData();
  pixels.resize(byteCount);
  for (size_t i = 0; i < pixels.size(); ++i)
    pixels[i] = static_cast< u8 >(i * 17 + 13);
  const bool indexed = format == TexFmt::C4 || format == TexFmt::C8 || format == TexFmt::C14X2;
  if (indexed) {
    original.GetPaletteData() = {0xf8, 0x00, 0x07, 0xe0};
    for (size_t i = 0; i < pixels.size(); ++i) {
      if (format == TexFmt::C4)
        pixels[i] = i % 2 ? 0x10 : 0x01;
      else if (format == TexFmt::C14X2)
        pixels[i] = i % 2 ? ((i / 2) % 2) : 0;
      else
        pixels[i] = i % 2;
    }
  } else if (format == TexFmt::RGB5A3) {
    for (size_t i = 0; i < pixels.size(); i += 2)
      pixels[i] = i % 4 ? pixels[i] | 0x80 : pixels[i] & 0x3f;
  }
  const auto file = root / (std::to_string(static_cast< unsigned >(format)) +
                            (format == TexFmt::CMPR ? ".dds" : ".tga"));
  original.ExportImage(file);
  ChirpTexture decoded("pattern", 8, 8, format);
  decoded.ImportImage(file, indexed ? 2 : 0);
  decoded.ImportImage(file, indexed ? 2 : 0);
  if (original.GetImageData() != decoded.GetImageData() ||
      original.GetPaletteData() != decoded.GetPaletteData())
    throw std::runtime_error("Texture changed during round trip through " + file.string());
}

void CheckMips(const fs::path& root, TexFmt format) {
  ChirpTexture texture("mips", 8, 8, format, PaletteFmt::RGB565, 2, TexWrapMode::Clamp,
                       TexWrapMode::Clamp, TexFilter::Linear, TexFilter::Linear,
                       Anisotropy::Aniso_1, 0.f, 1.f, 0.f, false, false);
  auto decoded = texture;
  bool dds = format == TexFmt::CMPR;
  auto& data = texture.GetImageData();
  data.resize(dds ? 64 : 320);
  for (size_t i = 0; i < (dds ? 40 : data.size()); i++)
    data[i] = static_cast< u8 >(i);
  if (dds)
    for (size_t i = 0; i < 40; i += 8)
      data[i] |= 0x80; // All five blocks use the opaque four-color mode.
  auto file = root / (dds ? "mips.dds" : "mips.tga");
  texture.ExportImage(file);
  if (dds) {
    std::ifstream input(file, std::ios::binary);
    input.seekg(128);
    Bytes block(8);
    input.read(reinterpret_cast< char* >(block.data()), block.size());
    if (block != Bytes{1, 0x80, 3, 2, 0x10, 0x50, 0x90, 0xd0})
      throw std::runtime_error("Incorrect DDS block layout");
  } else if (!fs::is_regular_file(root / "mips_mips/mips_01.tga"))
    throw std::runtime_error("Missing TGA mip");
  decoded.ImportImage(file);
  if (decoded.GetImageData() != data)
    throw std::runtime_error("Mip chain changed during conversion");
}
Bytes ReadFile(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator< char >(input), {}};
}

void CheckCmprTransparency(const fs::path& root) {
  // Only the 3x2 mip has colored transparency. The 6x5 base level uses
  // opaque red/green interpolation at selectors 2 and 3.
  ChirpTexture texture("alpha", 6, 5, TexFmt::CMPR, PaletteFmt::RGB565, 2, TexWrapMode::Clamp,
                       TexWrapMode::Clamp, TexFilter::Linear, TexFilter::Linear,
                       Anisotropy::Aniso_1, 0.f, 1.f, 0.f, false, false);
  auto& gx = texture.GetImageData();
  gx.resize(64);
  const Bytes opaque{0xf8, 0x00, 0x07, 0xe0, 0xb0, 0, 0, 0};
  std::ranges::copy(opaque, gx.begin());
  // Blue and red endpoints. The used pixels contain only their shared RGB midpoint.
  const Bytes alpha{0x00, 0x1f, 0xf8, 0x00, 0xe8, 0xe8, 0, 0};
  std::ranges::copy(alpha, gx.begin() + 32);
  auto path = root / "alpha.dds";
  texture.ExportImage(path);
  auto dds = ReadFile(path);
  if (dds.size() != 128 + (6 * 5 + 3 * 2) * 4)
    throw std::runtime_error("colored transparency did not select RGBA8 for all mips");
  const auto checkBytes = [&](size_t offset, const Bytes& expected) {
    if (!std::equal(expected.begin(), expected.end(), dds.begin() + offset))
      throw std::runtime_error("RGBA DDS header or GX pixel value differs");
  };
  checkBytes(20, {24, 0, 0, 0}); // row pitch
  checkBytes(80, {0x41, 0, 0, 0, 0, 0, 0, 0, 32, 0, 0, 0});
  checkBytes(92, {255, 0, 0, 0, 0, 255, 0, 0, 0, 0, 255, 0, 0, 0, 0, 255});
  checkBytes(128, {159, 95, 0, 255, 95, 159, 0, 255});
  checkBytes(128 + 6 * 5 * 4, {127, 0, 127, 0, 127, 0, 127, 255, 127, 0, 127, 255});
  auto restored = texture;
  restored.ImportImage(path);
  path = root / "alpha-roundtrip.dds";
  restored.ExportImage(path);
  if (ReadFile(path) != dds)
    throw std::runtime_error("uncompressed DDS lost GX colors on import");

  // Selector 3 in the unused right column and bottom rows cannot affect the mip.
  gx[36] = gx[37] = 0x03;
  gx[38] = gx[39] = 0xff;
  path = root / "padding.dds";
  texture.ExportImage(path);
  auto compressed = ReadFile(path);
  if (compressed.size() != 128 + 40 ||
      std::string_view(reinterpret_cast< const char* >(compressed.data() + 84), 4) != "DXT1")
    throw std::runtime_error("padding selected uncompressed DDS");

  gx[32] = gx[33] = gx[34] = gx[35] = 0;
  gx[36] = 0xff;
  path = root / "transparent-black.dds";
  texture.ExportImage(path);
  if (ReadFile(path).size() != compressed.size())
    throw std::runtime_error("transparent black should remain BC1");
}
} // namespace

int main(int argc, char** argv) {
  try {
    if (argc != 2)
      return 1;
    const chirp::ChirpTemporaryFolder workspace(argv[1]);
    const auto& root = workspace.GetPath();
    chirp::Init();
    CheckMixedMips(0);
    CheckMixedMips(8);
    CheckContainerOrder(root);
    CheckCmprTransparency(root);
    for (auto fmt : {TexFmt::I4, TexFmt::C4, TexFmt::CMPR})
      RoundTrip(root, fmt, 32);
    for (auto fmt : {TexFmt::I8, TexFmt::IA4, TexFmt::C8})
      RoundTrip(root, fmt, 64);
    for (auto fmt : {TexFmt::IA8, TexFmt::RGB565, TexFmt::RGB5A3, TexFmt::C14X2})
      RoundTrip(root, fmt, 128);
    RoundTrip(root, TexFmt::RGBA8, 256);
    CheckMips(root, TexFmt::CMPR);
    CheckMips(root, TexFmt::RGBA8);
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
