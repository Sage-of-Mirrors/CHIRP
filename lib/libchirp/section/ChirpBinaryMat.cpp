#include "libchirp/section/ChirpBinaryMat.hpp"
#include "libchirp/math/ChirpColor.hpp"
#include "libchirp/math/ChirpColorS10.hpp"

#include <athena/VectorWriter.hpp>

#include <limits>
#include <map>

namespace {
using Writer = athena::io::VectorWriter;

template < typename T >
void WriteByte(Writer& stream, T value) {
  stream.writeUByte(static_cast< u8 >(value));
}

void WriteColor(Writer& stream, const chirp::math::ChirpColor& color) {
  stream.writeUByte(color.R());
  stream.writeUByte(color.G());
  stream.writeUByte(color.B());
  stream.writeUByte(color.A());
}

void WriteMatrix(Writer& stream, const chirp::math::ChirpMatrix3x4& matrix) {
  for (u32 row = 0; row < 3; ++row) {
    for (float component : matrix[row]) {
      stream.writeFloat(component);
    }
  }
}

bool FitsStringRecord(const std::string& name) {
  return name.size() < std::numeric_limits< u16 >::max() && name.find('\0') == std::string::npos;
}

struct MaterialBinaryEntry {
  /*0x00*/ u16 m_nameSize{0};
  /*0x02*/ u16 m_tevStageCount{0};
  /*0x04*/ u16 m_lightChannelCount{0};
  /*0x06*/ u16 m_indTexStageCount{0};

  /*0x08*/ u32 m_nameOffset{0};
  /*0x0C*/ u32 m_firstCombinerCompEntryOffset{0};
  /*0x10*/ u32 m_firstColorCompEntryOffset{0};
  /*0x14*/ u32 m_textureComponentOffset{0};
  /*0x18*/ u32 m_firstLightingCompEntryOffset{0};
  /*0x1C*/ u32 m_firstIndirectTexCompEntryOffset{0};
  /*0x20*/ u32 m_pixelEngineComponentOffset{0};
};

MaterialBinaryEntry ReadMaterialData(chirp::binary::SectionReader& sectionReader) {
  MaterialBinaryEntry matData{};
  matData.m_nameSize = sectionReader.readUint16();
  matData.m_tevStageCount = sectionReader.readUint16();
  matData.m_lightChannelCount = sectionReader.readUint16();
  matData.m_indTexStageCount = sectionReader.readUint16();

  matData.m_nameOffset = sectionReader.readUint32();
  matData.m_firstCombinerCompEntryOffset = sectionReader.readUint32();
  matData.m_firstColorCompEntryOffset = sectionReader.readUint32();
  matData.m_textureComponentOffset = sectionReader.readUint32();
  matData.m_firstLightingCompEntryOffset = sectionReader.readUint32();
  matData.m_firstIndirectTexCompEntryOffset = sectionReader.readUint32();
  matData.m_pixelEngineComponentOffset = sectionReader.readUint32();

  return matData;
}
} // namespace

namespace chirp::binary {
ChirpBinaryMaterials::ChirpBinaryMaterials() : ChirpBinarySection() {}
ChirpBinaryMaterials::ChirpBinaryMaterials(u32 size, u32 elementCount, u16 versionMajor,
                                           u16 versionMinor)
: ChirpBinarySection(size, elementCount, versionMajor, versionMinor) {}
ChirpBinaryMaterials::ChirpBinaryMaterials(u64 offset, u32 size, u32 elementCount, u16 versionMajor,
                                           u16 versionMinor)
: ChirpBinarySection(offset, size, elementCount, versionMajor, versionMinor) {}

bool ChirpBinaryMaterials::Import(SectionReader& inStream) {
  ReadOffsets(inStream);
  inStream.seekAlign16();

  for (u32 i = 0; i < m_elementCount; i++) {
    MaterialBinaryEntry matData = ReadMaterialData(inStream);

    auto nextMatPos =
        SeekToChunk(inStream, static_cast< u8 >(ChunkId::StringTable), matData.m_nameOffset);
    std::string newMatName = inStream.readString(matData.m_nameSize);

    gx::material::Material* newMaterial = CreateMaterial(newMatName);
    if (!newMaterial) {
      std::cout << "Failed to create material named \"" << newMatName << "\"." << std::endl;
      return false;
    }

    // Read in the combiner component.
    SeekToChunk(inStream, static_cast< u8 >(ChunkId::CombinerComponents),
                matData.m_firstCombinerCompEntryOffset);
    if (!ReadCombinerCompEntries(inStream, newMaterial->GetCombinerComponent(),
                                 matData.m_tevStageCount)) {
      std::cout << "Failed to read combiner component for material named \"" << newMatName << "\"."
                << std::endl;
      return false;
    }

    // Read in the color component.
    SeekToChunk(inStream, static_cast< u8 >(ChunkId::ColorComponents),
                matData.m_firstColorCompEntryOffset);
    if (!ReadColorCompEntries(inStream, newMaterial->GetColorComponent(),
                              matData.m_tevStageCount)) {
      return false;
    }

    // Read in the texture component.
    SeekToChunk(inStream, static_cast< u8 >(ChunkId::TextureComponents),
                matData.m_textureComponentOffset);
    if (!ReadTextureComponent(inStream, newMaterial->GetTextureComponent())) {
      return false;
    }

    // Read in the lighting component.
    SeekToChunk(inStream, static_cast< u8 >(ChunkId::LightingComponents),
                matData.m_firstLightingCompEntryOffset);
    if (!ReadLightingCompEntries(inStream, newMaterial->GetLightingComponent(),
                                 matData.m_lightChannelCount)) {
      return false;
    }

    // Read in indirect texturing component.
    SeekToChunk(inStream, static_cast< u8 >(ChunkId::IndirectTexComponents),
                matData.m_firstIndirectTexCompEntryOffset);
    if (!ReadIndirectTexCompEntries(inStream, newMaterial->GetIndirectTexComponent(),
                                    matData.m_indTexStageCount)) {
      return false;
    }

    // Read in pixel engine component.
    SeekToChunk(inStream, static_cast< u8 >(ChunkId::PixelEngineComponents),
                matData.m_pixelEngineComponentOffset);
    if (!ReadPixelEngineComponent(inStream, newMaterial->GetPixelEngineComponent())) {
      return false;
    }

    // Seek back to the start of the next material entry.
    inStream.seek(nextMatPos, athena::SeekOrigin::Begin);
  }

  return !inStream.hasError();
}

bool ChirpBinaryMaterials::Export(SectionWriter& outStream) {
  ChunkWriterArray chunkWriters;

  // Write section header.
  outStream.writeFourCC("CMAT");
  outStream.writeUint16(m_versionMajor);
  outStream.writeUint16(m_versionMinor);
  outStream.writeUint32(0); // Placeholder for section size.
  outStream.writeUint32(static_cast< u32 >(m_materials.size()));

  // Placeholders for component offsets. Also take the opportunity to init the chunk writers.
  for (u32 i = 0; i < kChunkCount; i++) {
    outStream.writeUint32(0);

    chunkWriters[i] = std::make_unique< athena::io::VectorWriter >();
    chunkWriters[i]->setEndian(outStream.endian());
  }

  outStream.writeAlign16();

  // Stable record order also makes the component and string offsets reproducible.
  std::map< std::string, gx::material::Material* > materials;
  for (const auto& [name, material] : m_materials) {
    if (!material || !FitsStringRecord(name) || material->GetTevStageCount() == 0) {
      return false;
    }
    materials.emplace(name, material.get());
  }

  const auto startComponent = [&](ChunkId chunk) -> Writer& {
    auto& writer = *chunkWriters[static_cast< u32 >(chunk)];
    outStream.writeUint32(static_cast< u32 >(writer.position()));
    return writer;
  };
  for (const auto& [name, mat] : materials) {
    const auto stages = mat->GetTevStageCount();
    outStream.writeUint16(static_cast< u16 >(name.size() + 1));
    outStream.writeUint16(static_cast< u16 >(stages));
    outStream.writeUint16(static_cast< u16 >(mat->GetLightingComponent().GetChannelCount()));
    outStream.writeUint16(
        static_cast< u16 >(mat->GetIndirectTexComponent().GetIndirectTexStageCount()));

    startComponent(ChunkId::StringTable).writeString(name);
    if (!WriteCombinerCompEntries(startComponent(ChunkId::CombinerComponents),
                                  mat->GetCombinerComponent())) {
      return false;
    }
    WriteColorCompEntries(startComponent(ChunkId::ColorComponents), mat->GetColorComponent(),
                          stages);
    startComponent(ChunkId::TextureComponents);
    if (!WriteTextureComponent(chunkWriters, mat->GetTextureComponent())) {
      return false;
    }
    if (!WriteLightingCompEntries(startComponent(ChunkId::LightingComponents),
                                  mat->GetLightingComponent())) {
      return false;
    }
    if (!WriteIndirectTexCompEntries(startComponent(ChunkId::IndirectTexComponents),
                                     mat->GetIndirectTexComponent())) {
      return false;
    }
    startComponent(ChunkId::PixelEngineComponents);
    WritePixelEngineComponent(chunkWriters, mat->GetPixelEngineComponent());
  }

  for (u32 i = 0; i < kChunkCount; i++) {
    outStream.writeAlign16();
    outStream.writeOffset(kBaseChunkOffsetPos + sizeof(u32) * i);

    auto& chunkWriter = chunkWriters[i];
    if (chunkWriter->length()) {
      outStream.writeUBytes(chunkWriter->data().data(), chunkWriter->length());
    }
  }

  outStream.writeAlign16();
  outStream.writeSectionSize();

  return !outStream.hasError();
}

gx::material::Material* ChirpBinaryMaterials::GetMaterial(const std::string& name) const {
  if (auto itr = m_materials.find(name); itr != m_materials.end()) {
    return itr->second.get();
  }

  std::cout << "Attempted to get a material named \"" << name
            << "\" from a ChirpBinaryMaterials that did not have a material with that name."
            << std::endl;
  return nullptr;
}

gx::material::Material* ChirpBinaryMaterials::CreateMaterial(const std::string& name) {
  auto itr = m_materials.try_emplace(name, std::make_unique< gx::material::Material >(name));
  if (!itr.second) {
    std::cout << "Attempted to add a material to ChirpBinaryMaterials named \"" << name
              << "\", but a material with that name already existed." << std::endl;
    return nullptr;
  }

  return itr.first->second.get();
}

void ChirpBinaryMaterials::ReadOffsets(SectionReader& inStream) {
  m_combinerCompEntriesOffset = inStream.readUint32();
  m_colorCompEntriesOffset = inStream.readUint32();
  m_textureComponentsOffset = inStream.readUint32();
  m_texNamesOffset = inStream.readUint32();
  m_texCoordGensOffset = inStream.readUint32();
  m_texCoordMatricesOffset = inStream.readUint32();
  m_lightingCompEntriesOffset = inStream.readUint32();
  m_pixelEngineComponentsOffset = inStream.readUint32();
  m_alphaComparesOffset = inStream.readUint32();
  m_blendModesOffset = inStream.readUint32();
  m_fogOffset = inStream.readUint32();
  m_zModesOffset = inStream.readUint32();
  m_indirectTexComponentsOffset = inStream.readUint32();
  m_stringTableOffset = inStream.readUint32();
}

bool ChirpBinaryMaterials::ReadCombinerCompEntries(SectionReader& inStream,
                                                   gx::material::CombinerComponent& combinerComp,
                                                   u32 tevStageCount) {
  if (tevStageCount == 0 || tevStageCount > gx::material::kMaxTevStageCount) {
    return false;
  }

  for (u32 i = 0; i < tevStageCount; i++) {
    gx::material::TevStage* newStage = combinerComp.AddTevStage();
    if (!newStage) {
      return false;
    }

    // Read color combiner.
    newStage->m_colorCombiner.m_colorArgA = static_cast< gx::TevColorArg >(inStream.readUByte());
    newStage->m_colorCombiner.m_colorArgB = static_cast< gx::TevColorArg >(inStream.readUByte());
    newStage->m_colorCombiner.m_colorArgC = static_cast< gx::TevColorArg >(inStream.readUByte());
    newStage->m_colorCombiner.m_colorArgD = static_cast< gx::TevColorArg >(inStream.readUByte());
    newStage->m_colorCombiner.m_colorOp = static_cast< gx::TevOp >(inStream.readUByte());
    newStage->m_colorCombiner.m_colorBias = static_cast< gx::TevBias >(inStream.readUByte());
    newStage->m_colorCombiner.m_colorScale = static_cast< gx::TevScale >(inStream.readUByte());
    newStage->m_colorCombiner.m_colorClamp = inStream.readBool();
    newStage->m_colorCombiner.m_colorOutReg = static_cast< gx::TevRegId >(inStream.readUByte());

    // Read alpha combiner.
    newStage->m_alphaCombiner.m_alphaArgA = static_cast< gx::TevAlphaArg >(inStream.readUByte());
    newStage->m_alphaCombiner.m_alphaArgB = static_cast< gx::TevAlphaArg >(inStream.readUByte());
    newStage->m_alphaCombiner.m_alphaArgC = static_cast< gx::TevAlphaArg >(inStream.readUByte());
    newStage->m_alphaCombiner.m_alphaArgD = static_cast< gx::TevAlphaArg >(inStream.readUByte());
    newStage->m_alphaCombiner.m_alphaOp = static_cast< gx::TevOp >(inStream.readUByte());
    newStage->m_alphaCombiner.m_alphaBias = static_cast< gx::TevBias >(inStream.readUByte());
    newStage->m_alphaCombiner.m_alphaScale = static_cast< gx::TevScale >(inStream.readUByte());
    newStage->m_alphaCombiner.m_alphaClamp = inStream.readBool();
    newStage->m_alphaCombiner.m_alphaOutReg = static_cast< gx::TevRegId >(inStream.readUByte());

    // Read TEV order.
    newStage->m_tevOrder.m_texCoordId = static_cast< gx::TexCoordId >(inStream.readUByte());
    newStage->m_tevOrder.m_texMapId = static_cast< gx::TexMapId >(inStream.readUByte());
    newStage->m_tevOrder.m_channelId = static_cast< gx::ChannelId >(inStream.readUByte());

    // Skip 4 padding bytes.
    inStream.seekAlign4();
  }

  return true;
}

bool ChirpBinaryMaterials::ReadColorCompEntries(SectionReader& inStream,
                                                gx::material::ColorComponent& colorComp,
                                                u32 tevStageCount) {
  if (tevStageCount == 0 || tevStageCount > gx::material::kMaxTevStageCount) {
    return false;
  }

  for (u32 i = 0; i < tevStageCount; i++) {
    // Read konst sels.
    *colorComp.GetTevKonstColorSel(i) = static_cast< gx::TevKColorSel >(inStream.readUByte());
    *colorComp.GetTevKonstAlphaSel(i) = static_cast< gx::TevKAlphaSel >(inStream.readUByte());

    // Read swap sels.
    *colorComp.GetTevKonstSwapSel(i) = static_cast< gx::TevSwapSel >(inStream.readUByte());
    *colorComp.GetTevTexSwapSel(i) = static_cast< gx::TevSwapSel >(inStream.readUByte());

    // Read reg colors.
    for (u32 regColorIdx = 0; regColorIdx < static_cast< u32 >(gx::TevRegId::Max); regColorIdx++) {
      *colorComp.GetTevRegColor(i, static_cast< gx::TevRegId >(regColorIdx)) = math::ChirpColorS10{
          inStream.readInt16(), inStream.readInt16(), inStream.readInt16(), inStream.readInt16()};
    }

    // Read konst colors.
    for (u32 konstColorIdx = 0; konstColorIdx < static_cast< u32 >(gx::TevKColorId::Max);
         konstColorIdx++) {
      *colorComp.GetTevKonstColor(i, static_cast< gx::TevKColorId >(konstColorIdx)) =
          math::ChirpColor{inStream.readUByte(), inStream.readUByte(), inStream.readUByte(),
                           inStream.readUByte()};
    }

    // Read swap tables.
    for (u32 swapTableIdx = 0; swapTableIdx < static_cast< u32 >(gx::TevSwapSel::SwapSel_Max);
         swapTableIdx++) {
      *colorComp.GetTevSwapTable(i, static_cast< gx::TevSwapSel >(swapTableIdx)) = {
          static_cast< gx::TevColorChan >(inStream.readUByte()),
          static_cast< gx::TevColorChan >(inStream.readUByte()),
          static_cast< gx::TevColorChan >(inStream.readUByte()),
          static_cast< gx::TevColorChan >(inStream.readUByte())};
    }

    // No padding to skip.
  }

  return true;
}

bool ChirpBinaryMaterials::ReadTextureComponent(SectionReader& inStream,
                                                gx::material::TextureComponent& texComp) {
  u16 texNameCount = inStream.readUint16();
  u16 texGenCount = inStream.readUint16();
  u16 texMtxCount = inStream.readUint16();
  inStream.seekAlign4();

  if (texGenCount > texComp.kMaxTexGenCount || texMtxCount > texComp.kMaxTexMatricesCount) {
    return false;
  }

  u32 firstTexNameOffset = inStream.readUint32();
  u32 firstTexGenOffset = inStream.readUint32();
  u32 firstTexMtxOffset = inStream.readUint32();

  // Read texture names.
  SeekToChunk(inStream, static_cast< u8 >(ChunkId::TextureNames), firstTexNameOffset);
  for (u32 texIdx = 0; texIdx < texNameCount; texIdx++) {
    u16 texNameSize = inStream.readUint16();
    inStream.seekAlign4();
    u32 texNameOffset = inStream.readUint32();

    auto nextNamePos =
        SeekToChunk(inStream, static_cast< u8 >(ChunkId::StringTable), texNameOffset);
    texComp.AppendTexture(inStream.readString(texNameSize));

    inStream.seek(nextNamePos, athena::SeekOrigin::Begin);
  }

  // Read tex coord gens.
  SeekToChunk(inStream, static_cast< u8 >(ChunkId::TexCoordGens), firstTexGenOffset);
  for (u16 texGenIdx = 0; texGenIdx < texGenCount; texGenIdx++) {
    *texComp.AddTexCoordGen() = {static_cast< gx::TexGenType >(inStream.readUByte()),
                                 static_cast< gx::TexGenSrc >(inStream.readUByte()),
                                 static_cast< gx::TexMtx >(inStream.readUByte())};

    // Skip 1 padding byte.
    inStream.seekAlign4();
  }

  // Read texture matrices.
  SeekToChunk(inStream, static_cast< u8 >(ChunkId::TexCoordMatrices), firstTexMtxOffset);
  for (u16 texMtxIdx = 0; texMtxIdx < texMtxCount; texMtxIdx++) {
    gx::material::TexCoordMatrix& newTexMtx = *texComp.AddTexCoordMatrix();
    newTexMtx.m_type = static_cast< gx::TexMtxType >(inStream.readUByte());

    // Skip 3 padding bytes.
    inStream.seekAlign4();

    newTexMtx.m_mtx = inStream.readMatrix3x4();

    // No padding to skip.
  }

  return true;
}

bool ChirpBinaryMaterials::ReadLightingCompEntries(SectionReader& inStream,
                                                   gx::material::LightingComponent& lightingComp,
                                                   u32 lightChannelCount) {
  for (u32 i = 0; i < lightChannelCount; i++) {
    auto* channel = lightingComp.AddChannel(static_cast< gx::ChannelId >(inStream.readUByte()));
    if (!channel) {
      return false;
    }
    auto& lightChannel = *channel;
    lightChannel.m_ambientColorSrc = static_cast< gx::ColorSrc >(inStream.readUByte());
    lightChannel.m_materialColorSrc = static_cast< gx::ColorSrc >(inStream.readUByte());
    lightChannel.m_lightMask = static_cast< u32 >(inStream.readUByte());
    lightChannel.m_diffuseFunc = static_cast< gx::DiffuseFn >(inStream.readUByte());
    lightChannel.m_attenuationFunc = static_cast< gx::AttenuationFn >(inStream.readUByte());
    inStream.seekAlign4();

    // Read ambient colors.
    for (u32 j = 0; j < gx::material::kMaxLightChannelCount; j++) {
      lightChannel.m_ambientColors[j] = {inStream.readUByte(), inStream.readUByte(),
                                         inStream.readUByte(), inStream.readUByte()};
    }

    // Read material colors.
    for (u32 j = 0; j < gx::material::kMaxLightChannelCount; j++) {
      lightChannel.m_materialColors[j] = {inStream.readUByte(), inStream.readUByte(),
                                          inStream.readUByte(), inStream.readUByte()};
    }
  }

  return true;
}

bool ChirpBinaryMaterials::ReadIndirectTexCompEntries(
    SectionReader& inStream, gx::material::IndirectTexComponent& indTexComp, u32 indTexStageCount) {
  for (u32 i = 0; i < indTexStageCount; i++) {
    const u32 directIndex = inStream.readUByte();
    const u32 indirectIndex = inStream.readUByte();
    gx::material::IndirectTexStage* newIndStage =
        indTexComp.AddIndirectTexStage(directIndex, indirectIndex);

    if (!newIndStage) {
      return false;
    }

    // Read SetTevIndirect members.
    newIndStage->GetIndTexFormat() = static_cast< gx::IndTexFormat >(inStream.readUByte());
    newIndStage->GetIndTexBiasSel() = static_cast< gx::IndTexBiasSel >(inStream.readUByte());
    newIndStage->GetIndTexMtxSel() = static_cast< gx::IndTexMtxId >(inStream.readUByte());
    newIndStage->GetIndTexWrapS() = static_cast< gx::IndTexWrap >(inStream.readUByte());
    newIndStage->GetIndTexWrapT() = static_cast< gx::IndTexWrap >(inStream.readUByte());
    newIndStage->GetIndTexAddPrev() = inStream.readBool();
    newIndStage->GetIndTexLodEnabled() = inStream.readBool();
    newIndStage->GetIndTexAlphaSel() = static_cast< gx::IndTexAlphaSel >(inStream.readUByte());

    // Read SetIndTexOrder members.
    newIndStage->GetIndTexCoordId() = static_cast< gx::TexCoordId >(inStream.readUByte());
    newIndStage->GetIndTexMapId() = static_cast< gx::TexMapId >(inStream.readUByte());

    // Read SetIndTexCoordScale members.
    newIndStage->GetIndTexCoordScaleS() = static_cast< gx::IndTexScale >(inStream.readUByte());
    newIndStage->GetIndTexCoordScaleT() = static_cast< gx::IndTexScale >(inStream.readUByte());

    // Read SetIndTexMtx members.
    newIndStage->GetIndTexMtxScaleExponent() = inStream.readByte();
    inStream.seekAlign4();
    newIndStage->GetIndTexMtx() = inStream.readMatrix3x4();

    // No padding needed.
  }

  return true;
}

bool ChirpBinaryMaterials::ReadPixelEngineComponent(
    SectionReader& inStream, gx::material::PixelEngineComponent& pixelEngineComp) {
  pixelEngineComp.GetColorWritesEnabled() = inStream.readBool();
  pixelEngineComp.GetAlphaWritesEnabled() = inStream.readBool();
  pixelEngineComp.GetDitheringEnabled() = inStream.readBool();
  pixelEngineComp.GetCullMode() = static_cast< gx::CullMode >(inStream.readUByte());

  u32 alphaCompareOffset = inStream.readUint32();
  u32 blendModeOffset = inStream.readUint32();
  u32 fogOffset = inStream.readUint32();
  u32 zModeOffset = inStream.readUint32();

  // Read alpha compare.
  SeekToChunk(inStream, static_cast< u8 >(ChunkId::AlphaCompares), alphaCompareOffset);
  pixelEngineComp.GetAlphaCompare() = {
      static_cast< gx::Compare >(inStream.readUByte()), inStream.readUByte(),
      static_cast< gx::LogicOp >(inStream.readUByte()),
      static_cast< gx::Compare >(inStream.readUByte()), inStream.readUByte()};

  // Read blend mode.
  SeekToChunk(inStream, static_cast< u8 >(ChunkId::BlendModes), blendModeOffset);
  pixelEngineComp.GetBlendMode() = {static_cast< gx::BlendMode >(inStream.readUByte()),
                                    static_cast< gx::BlendFactor >(inStream.readUByte()),
                                    static_cast< gx::BlendFactor >(inStream.readUByte()),
                                    static_cast< gx::LogicOp >(inStream.readUByte())};

  // Read fog.
  SeekToChunk(inStream, static_cast< u8 >(ChunkId::Fog), fogOffset);
  {
    gx::material::Fog& fog = pixelEngineComp.GetFog();
    fog.m_type = static_cast< gx::FogType >(inStream.readUByte());

    fog.m_rangeAdjustEnabled = inStream.readBool();
    fog.m_rangeAdjustCenter = inStream.readUint16();

    fog.m_startZ = inStream.readFloat();
    fog.m_endZ = inStream.readFloat();
    fog.m_nearZ = inStream.readFloat();
    fog.m_farZ = inStream.readFloat();
    fog.m_color = {inStream.readUByte(), inStream.readUByte(), inStream.readUByte(),
                   inStream.readUByte()};

    for (u32 i = 0; i < 10; i++) {
      fog.m_rangeAdjustValues[i] = inStream.readUint16();
    }
  }

  // Read ZMode.
  SeekToChunk(inStream, static_cast< u8 >(ChunkId::ZModes), zModeOffset);
  pixelEngineComp.GetZMode() = {inStream.readBool(),
                                static_cast< gx::Compare >(inStream.readUByte()),
                                inStream.readBool(), inStream.readBool()};

  return true;
}

bool ChirpBinaryMaterials::WriteCombinerCompEntries(athena::io::VectorWriter& outStream,
                                                    gx::material::CombinerComponent& combinerComp) {
  for (u32 i = 0; i < combinerComp.GetTevStageCount(); i++) {
    auto* tevStage = combinerComp[i];

    // Write color combiner.
    outStream.writeUByte(static_cast< u8 >(tevStage->m_colorCombiner.m_colorArgA));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_colorCombiner.m_colorArgB));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_colorCombiner.m_colorArgC));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_colorCombiner.m_colorArgD));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_colorCombiner.m_colorOp));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_colorCombiner.m_colorBias));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_colorCombiner.m_colorScale));
    outStream.writeBool(tevStage->m_colorCombiner.m_colorClamp);
    outStream.writeUByte(static_cast< u8 >(tevStage->m_colorCombiner.m_colorOutReg));

    // Write alpha combiner.
    outStream.writeUByte(static_cast< u8 >(tevStage->m_alphaCombiner.m_alphaArgA));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_alphaCombiner.m_alphaArgB));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_alphaCombiner.m_alphaArgC));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_alphaCombiner.m_alphaArgD));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_alphaCombiner.m_alphaOp));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_alphaCombiner.m_alphaBias));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_alphaCombiner.m_alphaScale));
    outStream.writeBool(tevStage->m_alphaCombiner.m_alphaClamp);
    outStream.writeUByte(static_cast< u8 >(tevStage->m_alphaCombiner.m_alphaOutReg));

    // CMAT stores the texture map in one byte. The GX disable flag is bit 8.
    if (static_cast< u16 >(tevStage->m_tevOrder.m_texMapId) > std::numeric_limits< u8 >::max()) {
      return false;
    }
    // Write tev order.
    outStream.writeUByte(static_cast< u8 >(tevStage->m_tevOrder.m_texCoordId));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_tevOrder.m_texMapId));
    outStream.writeUByte(static_cast< u8 >(tevStage->m_tevOrder.m_channelId));

    outStream.writeZeroTo(ROUND_UP_4(outStream.position()));
  }
  return true;
}

void ChirpBinaryMaterials::WriteColorCompEntries(athena::io::VectorWriter& outStream,
                                                 gx::material::ColorComponent& colorComp,
                                                 u32 stageCount) {
  for (u32 stage = 0; stage < stageCount; ++stage) {
    WriteByte(outStream, *colorComp.GetTevKonstColorSel(stage));
    WriteByte(outStream, *colorComp.GetTevKonstAlphaSel(stage));
    WriteByte(outStream, *colorComp.GetTevKonstSwapSel(stage));
    WriteByte(outStream, *colorComp.GetTevTexSwapSel(stage));
    for (u32 i = 0; i < static_cast< u32 >(gx::TevRegId::Max); ++i) {
      const auto& color = *colorComp.GetTevRegColor(stage, static_cast< gx::TevRegId >(i));
      outStream.writeInt16(color.R());
      outStream.writeInt16(color.G());
      outStream.writeInt16(color.B());
      outStream.writeInt16(color.A());
    }
    for (u32 i = 0; i < static_cast< u32 >(gx::TevKColorId::Max); ++i) {
      WriteColor(outStream, *colorComp.GetTevKonstColor(stage, static_cast< gx::TevKColorId >(i)));
    }
    for (u32 i = 0; i < static_cast< u32 >(gx::TevSwapSel::SwapSel_Max); ++i) {
      for (auto channel : *colorComp.GetTevSwapTable(stage, static_cast< gx::TevSwapSel >(i))) {
        WriteByte(outStream, channel);
      }
    }
  }
}

bool ChirpBinaryMaterials::WriteTextureComponent(ChunkWriterArray& writers,
                                                 gx::material::TextureComponent& textures) {
  auto& header = *writers[static_cast< u32 >(ChunkId::TextureComponents)];
  auto& names = *writers[static_cast< u32 >(ChunkId::TextureNames)];
  auto& generators = *writers[static_cast< u32 >(ChunkId::TexCoordGens)];
  auto& matrices = *writers[static_cast< u32 >(ChunkId::TexCoordMatrices)];
  auto& strings = *writers[static_cast< u32 >(ChunkId::StringTable)];
  if (textures.GetTextureCount() > std::numeric_limits< u16 >::max()) {
    return false;
  }
  header.writeUint16(static_cast< u16 >(textures.GetTextureCount()));
  header.writeUint16(static_cast< u16 >(textures.GetTexCoordGenCount()));
  header.writeUint16(static_cast< u16 >(textures.GetTexCoordMatrixCount()));
  header.writeUint16(0);
  header.writeUint32(static_cast< u32 >(names.position()));
  header.writeUint32(static_cast< u32 >(generators.position()));
  header.writeUint32(static_cast< u32 >(matrices.position()));
  for (u32 i = 0; i < textures.GetTextureCount(); ++i) {
    const auto name = textures.GetTexture(i);
    if (!FitsStringRecord(name)) {
      return false;
    }
    names.writeUint16(static_cast< u16 >(name.size() + 1));
    names.writeUint16(0);
    names.writeUint32(static_cast< u32 >(strings.position()));
    strings.writeString(name);
  }
  for (u32 i = 0; i < textures.GetTexCoordGenCount(); ++i) {
    const auto& [type, source, matrix] = *textures.GetTexCoordGen(i);
    WriteByte(generators, type);
    WriteByte(generators, source);
    WriteByte(generators, matrix);
    generators.writeUByte(0);
  }
  for (u32 i = 0; i < textures.GetTexCoordMatrixCount(); ++i) {
    const auto& [type, matrix] = *textures.GetTexCoordMatrix(i);
    WriteByte(matrices, type);
    matrices.writeZeroTo(ROUND_UP_4(matrices.position()));
    WriteMatrix(matrices, matrix);
  }
  return true;
}

bool ChirpBinaryMaterials::WriteLightingCompEntries(Writer& stream,
                                                    gx::material::LightingComponent& lighting) {
  for (unsigned id = 0; id <= std::numeric_limits< u8 >::max(); ++id) {
    const auto* channel = lighting.GetLightChannel(static_cast< gx::ChannelId >(id));
    if (!channel) {
      continue;
    }
    if (channel->m_lightMask > std::numeric_limits< u8 >::max()) {
      return false;
    }
    WriteByte(stream, id);
    WriteByte(stream, channel->m_ambientColorSrc);
    WriteByte(stream, channel->m_materialColorSrc);
    WriteByte(stream, channel->m_lightMask);
    WriteByte(stream, channel->m_diffuseFunc);
    WriteByte(stream, channel->m_attenuationFunc);
    stream.writeUint16(0);
    for (const auto& color : channel->m_ambientColors) {
      WriteColor(stream, color);
    }
    for (const auto& color : channel->m_materialColors) {
      WriteColor(stream, color);
    }
  }
  return true;
}

bool ChirpBinaryMaterials::WriteIndirectTexCompEntries(
    Writer& stream, gx::material::IndirectTexComponent& indirect) {
  for (u32 direct = 0; direct < gx::material::kMaxTevStageCount; ++direct) {
    for (u32 index = 0; index < static_cast< u32 >(gx::IndTexStageId::IndTexStage_Max); ++index) {
      auto* stage = indirect.GetIndirectTexStage(direct, index);
      if (!stage) {
        continue;
      }
      if (static_cast< u16 >(stage->GetIndTexMapId()) > std::numeric_limits< u8 >::max()) {
        return false;
      }
      WriteByte(stream, direct);
      WriteByte(stream, index);
      WriteByte(stream, stage->GetIndTexFormat());
      WriteByte(stream, stage->GetIndTexBiasSel());
      WriteByte(stream, stage->GetIndTexMtxSel());
      WriteByte(stream, stage->GetIndTexWrapS());
      WriteByte(stream, stage->GetIndTexWrapT());
      WriteByte(stream, stage->GetIndTexAddPrev());
      WriteByte(stream, stage->GetIndTexLodEnabled());
      WriteByte(stream, stage->GetIndTexAlphaSel());
      WriteByte(stream, stage->GetIndTexCoordId());
      WriteByte(stream, stage->GetIndTexMapId());
      WriteByte(stream, stage->GetIndTexCoordScaleS());
      WriteByte(stream, stage->GetIndTexCoordScaleT());
      stream.writeByte(stage->GetIndTexMtxScaleExponent());
      stream.writeUByte(0);
      WriteMatrix(stream, stage->GetIndTexMtx());
    }
  }
  return true;
}

void ChirpBinaryMaterials::WritePixelEngineComponent(ChunkWriterArray& writers,
                                                     gx::material::PixelEngineComponent& pixel) {
  auto& header = *writers[static_cast< u32 >(ChunkId::PixelEngineComponents)];
  header.writeBool(pixel.GetColorWritesEnabled());
  header.writeBool(pixel.GetAlphaWritesEnabled());
  header.writeBool(pixel.GetDitheringEnabled());
  WriteByte(header, pixel.GetCullMode());
  const auto subrecord = [&](ChunkId chunk) -> Writer& {
    auto& stream = *writers[static_cast< u32 >(chunk)];
    header.writeUint32(static_cast< u32 >(stream.position()));
    return stream;
  };

  auto& alphaStream = subrecord(ChunkId::AlphaCompares);
  const auto& alpha = pixel.GetAlphaCompare();
  WriteByte(alphaStream, alpha.m_compareA);
  WriteByte(alphaStream, alpha.m_refA);
  WriteByte(alphaStream, alpha.m_operation);
  WriteByte(alphaStream, alpha.m_compareB);
  WriteByte(alphaStream, alpha.m_refB);

  auto& blendStream = subrecord(ChunkId::BlendModes);
  const auto& blend = pixel.GetBlendMode();
  WriteByte(blendStream, blend.m_blendType);
  WriteByte(blendStream, blend.m_srcFactor);
  WriteByte(blendStream, blend.m_dstFactor);
  WriteByte(blendStream, blend.m_operation);

  auto& fogStream = subrecord(ChunkId::Fog);
  const auto& fog = pixel.GetFog();
  WriteByte(fogStream, fog.m_type);
  fogStream.writeBool(fog.m_rangeAdjustEnabled);
  fogStream.writeUint16(fog.m_rangeAdjustCenter);
  fogStream.writeFloat(fog.m_startZ);
  fogStream.writeFloat(fog.m_endZ);
  fogStream.writeFloat(fog.m_nearZ);
  fogStream.writeFloat(fog.m_farZ);
  WriteColor(fogStream, fog.m_color);
  for (auto value : fog.m_rangeAdjustValues) {
    fogStream.writeUint16(value);
  }

  auto& depthStream = subrecord(ChunkId::ZModes);
  const auto& depth = pixel.GetZMode();
  depthStream.writeBool(depth.m_enabled);
  WriteByte(depthStream, depth.m_compareFunc);
  depthStream.writeBool(depth.m_allowUpdates);
  depthStream.writeBool(depth.m_zCompLoc);
}

s64 ChirpBinaryMaterials::SeekToChunk(SectionReader& sectionReader, u8 chunkId, u32 dataOffset) {
  ChunkId chunk = static_cast< ChunkId >(chunkId);

  u32 chunkOffset{0};
  switch (chunk) {
  case ChunkId::CombinerComponents:
    chunkOffset = m_combinerCompEntriesOffset;
    break;
  case ChunkId::ColorComponents:
    chunkOffset = m_colorCompEntriesOffset;
    break;
  case ChunkId::TextureComponents:
    chunkOffset = m_textureComponentsOffset;
    break;
  case ChunkId::TextureNames:
    chunkOffset = m_texNamesOffset;
    break;
  case ChunkId::TexCoordGens:
    chunkOffset = m_texCoordGensOffset;
    break;
  case ChunkId::TexCoordMatrices:
    chunkOffset = m_texCoordMatricesOffset;
    break;
  case ChunkId::LightingComponents:
    chunkOffset = m_lightingCompEntriesOffset;
    break;
  case ChunkId::PixelEngineComponents:
    chunkOffset = m_pixelEngineComponentsOffset;
    break;
  case ChunkId::AlphaCompares:
    chunkOffset = m_alphaComparesOffset;
    break;
  case ChunkId::BlendModes:
    chunkOffset = m_blendModesOffset;
    break;
  case ChunkId::Fog:
    chunkOffset = m_fogOffset;
    break;
  case ChunkId::ZModes:
    chunkOffset = m_zModesOffset;
    break;
  case ChunkId::IndirectTexComponents:
    chunkOffset = m_indirectTexComponentsOffset;
    break;
  case ChunkId::StringTable:
    chunkOffset = m_stringTableOffset;
    break;
  default:
    break;
  }

  s64 curPos = sectionReader.position();
  sectionReader.seek(m_offset + chunkOffset + dataOffset, athena::SeekOrigin::Begin);

  return curPos;
}

std::unique_ptr< ChirpBinarySection > ChirpBinaryMaterials::CreateMATSection(u32 size,
                                                                             u32 elementCount,
                                                                             u16 versionMajor,
                                                                             u16 versionMinor) {
  return std::make_unique< ChirpBinaryMaterials >(size, elementCount, versionMajor, versionMinor);
}

std::unique_ptr< ChirpBinarySection >
ChirpBinaryMaterials::CreateMATSectionWithOffset(u64 offset, u32 size, u32 elementCount,
                                                 u16 versionMajor, u16 versionMinor) {
  return std::make_unique< ChirpBinaryMaterials >(offset, size, elementCount, versionMajor,
                                                  versionMinor);
}
} // namespace chirp::binary
