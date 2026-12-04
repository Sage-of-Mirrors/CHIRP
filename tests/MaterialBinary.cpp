#include "libchirp/ChirpBinary.hpp"
#include "libchirp/libchirp.hpp"
#include "libchirp/section/ChirpBinaryMat.hpp"
#include <athena/MemoryReader.hpp>
#include <athena/VectorWriter.hpp>

using namespace chirp;
using namespace chirp::binary;

namespace {
bool CheckMaterials(athena::Endian endian) {
  ChirpBinary file;
  auto* section = file.CreateSection< ChirpBinaryMaterials >("CMAT");
  for (const std::string name : {"Suit", "Glass"}) {
    auto* material = section->CreateMaterial(name);
    material->GetCombinerComponent().AddTevStage()->m_tevOrder.m_texMapId =
        gx::TexMapId::TexMap_Null;
    if (name == "Glass") {
      continue;
    }
    material->GetCombinerComponent().AddTevStage()->m_tevOrder.m_texMapId = gx::TexMapId::TexMap_1;
    auto& colors = material->GetColorComponent();
    colors.GetTevRegColor(1, gx::TevRegId::TevReg_2)->R() = -317;
    colors.GetTevKonstColor(1, gx::TevKColorId::KColor_0)->B() = 254;
    auto& textures = material->GetTextureComponent();
    textures.AddTexture("Armor");
    textures.AddTexture("Visor");
    textures.AppendTexture("Armor");
    textures.AddTexCoordGen()->m_src = gx::TexGenSrc::Normal;
    textures.AddTexCoordMatrix()->m_mtx[2][3] = -17.5f;
    auto& lighting = material->GetLightingComponent();
    lighting.AddChannel(gx::ChannelId::ColorAlpha_0)->m_lightMask = 0x81;
    lighting.AddChannel(gx::ChannelId::Alpha_1)->m_materialColors[1].A() = 73;
    auto* indirect = material->GetIndirectTexComponent().AddIndirectTexStage(1, 2);
    indirect->GetIndTexMtxScaleExponent() = -7;
    indirect->GetIndTexMtx()[1][2] = 2.5f;
    auto& pixel = material->GetPixelEngineComponent();
    pixel.GetAlphaCompare().m_refB = 19;
    pixel.GetBlendMode().m_dstFactor = gx::BlendFactor::SrcAlpha;
    pixel.GetFog().m_rangeAdjustValues[9] = 0x3412;
    pixel.GetZMode().m_zCompLoc = true;
  }

  ChirpBinaryIOOptions options;
  options.SetEndianness(endian);
  athena::io::VectorWriter writer;
  if (!file.Export(writer, options)) {
    return false;
  }
  const auto& bytes = writer.data();
  athena::io::MemoryReader reader(bytes.data(), bytes.size());
  ChirpBinary restored;
  if (!restored.Import(reader, options)) {
    return false;
  }
  auto* materials = restored.GetSection< ChirpBinaryMaterials >("CMAT");
  if (!materials || materials->GetMaterials().size() != 2) {
    return false;
  }
  auto* suit = materials->GetMaterial("Suit");
  auto* glass = materials->GetMaterial("Glass");
  if (!suit || !glass || glass->GetTevStageCount() != 1 ||
      glass->GetLightingComponent().GetChannelCount() || suit->GetTevStageCount() != 2 ||
      suit->GetLightingComponent().GetChannelCount() != 2) {
    return false;
  }
  auto& textures = suit->GetTextureComponent();
  auto& pixel = suit->GetPixelEngineComponent();
  auto* light = suit->GetLightingComponent().GetLightChannel(gx::ChannelId::ColorAlpha_0);
  auto* alpha = suit->GetLightingComponent().GetLightChannel(gx::ChannelId::Alpha_1);
  auto* indirect = suit->GetIndirectTexComponent().GetIndirectTexStage(1, 2);
  athena::io::VectorWriter rebuilt;
  return textures.GetTextureCount() == 3 && textures.GetTexture(1) == "Visor" &&
         textures.GetTexture(2) == "Armor" && textures.GetTexCoordGenCount() == 1 &&
         textures.GetTexCoordGen(0)->m_src == gx::TexGenSrc::Normal &&
         textures.GetTexCoordMatrixCount() == 1 &&
         textures.GetTexCoordMatrix(0)->m_mtx[2][3] == -17.5f && light &&
         light->m_lightMask == 0x81 && light->m_channelId == gx::ChannelId::ColorAlpha_0 && alpha &&
         alpha->m_materialColors[1].A() == 73 &&
         suit->GetColorComponent().GetTevRegColor(1, gx::TevRegId::TevReg_2)->R() == -317 &&
         suit->GetColorComponent().GetTevKonstColor(1, gx::TevKColorId::KColor_0)->B() == 254 &&
         indirect && indirect->GetIndTexMtxScaleExponent() == -7 &&
         indirect->GetIndTexMtx()[1][2] == 2.5f && pixel.GetAlphaCompare().m_refB == 19 &&
         pixel.GetBlendMode().m_dstFactor == gx::BlendFactor::SrcAlpha &&
         pixel.GetFog().m_rangeAdjustValues[9] == 0x3412 && pixel.GetZMode().m_zCompLoc &&
         restored.Export(rebuilt, options) && rebuilt.data() == bytes;
}
} // namespace

int main() {
  chirp::Init();
  return CheckMaterials(athena::Endian::Little) && CheckMaterials(athena::Endian::Big) ? 0 : 1;
}
