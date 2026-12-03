#pragma once

#include "libchirp/ChirpCommon.hpp"
#include "libchirp/gx/Texture.hpp"
#include "libchirp/section/ChirpBinarySection.hpp"

namespace chirp::binary {
class ChirpBinaryTextures : public ChirpBinarySection {
public:
  ChirpBinaryTextures();
  ChirpBinaryTextures(u32 size, u32 elementCount, u16 versionMajor, u16 versionMinor);
  ChirpBinaryTextures(u64 offset, u32 size, u32 elementCount, u16 versionMajor, u16 versionMinor);

  bool Import(SectionReader& inStream) override;
  bool Export(SectionWriter& outStream) override;

  const auto& GetTextures() const { return m_textures; }

  bool HasTexture(const std::string& name) const { return m_textures.contains(std::string(name)); }

  gx::ChirpTexture* GetTexture(const std::string& name) const {
    return m_textures.contains(name) ? m_textures.at(name).get() : nullptr;
  }

  gx::ChirpTexture* CreateTexture(const std::string& name, u16 width, u16 height, gx::TexFmt format,
                                  gx::PaletteFmt paletteFormat = gx::PaletteFmt::IA8,
                                  u16 mipCount = 1, gx::TexWrapMode wrapS = gx::TexWrapMode::Clamp,
                                  gx::TexWrapMode wrapT = gx::TexWrapMode::Clamp,
                                  gx::TexFilter minFilter = gx::TexFilter::Linear,
                                  gx::TexFilter maxFilter = gx::TexFilter::Linear,
                                  gx::Anisotropy aniso = gx::Anisotropy::Aniso_1, f32 minLod = 0.0f,
                                  f32 maxLod = 0.0f, f32 lodBias = 0.0f, bool biasClamp = false,
                                  bool edgeLod = false) {
    if (m_textures.contains(name)) {
      return nullptr;
    }

    m_textures[name] = std::make_unique< gx::ChirpTexture >(
        name, width, height, format, paletteFormat, mipCount, wrapS, wrapT, minFilter, maxFilter,
        aniso, minLod, maxLod, lodBias, biasClamp, edgeLod);
    return m_textures[name].get();
  }

  static std::unique_ptr< ChirpBinarySection > CreateTEXSection(u32 size, u32 elementCount,
                                                                u16 versionMajor, u16 versionMinor);
  static std::unique_ptr< ChirpBinarySection > CreateTEXSectionWithOffset(u64 offset, u32 size,
                                                                          u32 elementCount,
                                                                          u16 versionMajor,
                                                                          u16 versionMinor);

protected:
  s64 SeekToChunk(SectionReader& sectionReader, u8 chunkId, u32 dataOffset = 0) override;

private:
  static constexpr uint32_t kImageDataOffsetPos{0x10};
  static constexpr uint32_t kPaletteDataOffsetPos{0x14};
  static constexpr uint32_t kNameTableOffsetPos{0x18};

  enum class ChunkId : u8 { ImageData, PaletteData, TextureNames };

  u32 m_imageDataOffset{0};
  u32 m_paletteDataOffset{0};
  u32 m_textureNamesOffset{0};

  std::unordered_map< std::string, std::unique_ptr< gx::ChirpTexture > > m_textures;
};
} // namespace chirp::binary
