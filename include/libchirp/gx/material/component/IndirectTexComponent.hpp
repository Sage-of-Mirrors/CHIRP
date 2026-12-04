#pragma once

#include "libchirp/ChirpCommon.hpp"
#include "libchirp/gx/GXEnum.hpp"
#include "libchirp/math/ChirpMatrix3x4.hpp"

#include <optional>
#include <vector>

namespace chirp::gx::material {
class IndirectTexStage {
public:
  IndirectTexStage(u32 dirStageId, u32 indStageId)
  : m_dirStageId(dirStageId), m_indStageId(indStageId) {}

  gx::IndTexFormat& GetIndTexFormat() { return m_indTexFormat; }
  gx::IndTexBiasSel& GetIndTexBiasSel() { return m_indTexBiasSel; }
  gx::IndTexMtxId& GetIndTexMtxSel() { return m_indTexMtxId; }
  gx::IndTexWrap& GetIndTexWrapS() { return m_indTexWrapS; }
  gx::IndTexWrap& GetIndTexWrapT() { return m_indTexWrapT; }
  bool& GetIndTexAddPrev() { return m_indTexAddPrev; }
  bool& GetIndTexLodEnabled() { return m_indTexLodEnabled; }
  gx::IndTexAlphaSel& GetIndTexAlphaSel() { return m_indTexAlphaSel; }

  gx::TexCoordId& GetIndTexCoordId() { return m_indTexCoordId; }
  gx::TexMapId& GetIndTexMapId() { return m_indTexMapId; }

  gx::IndTexScale& GetIndTexCoordScaleS() { return m_indTexScaleS; }
  gx::IndTexScale& GetIndTexCoordScaleT() { return m_indTexScaleT; }

  s8& GetIndTexMtxScaleExponent() { return m_indTexMtxScaleExp; }
  math::ChirpMatrix3x4& GetIndTexMtx() { return m_indTexMtx; }

private:
  u32 m_dirStageId{};
  u32 m_indStageId{};

  gx::IndTexFormat m_indTexFormat{};
  gx::IndTexBiasSel m_indTexBiasSel{};
  gx::IndTexMtxId m_indTexMtxId{};
  gx::IndTexWrap m_indTexWrapS{};
  gx::IndTexWrap m_indTexWrapT{};
  bool m_indTexAddPrev{};
  bool m_indTexLodEnabled{};
  gx::IndTexAlphaSel m_indTexAlphaSel{};

  gx::TexCoordId m_indTexCoordId{};
  gx::TexMapId m_indTexMapId{};

  gx::IndTexScale m_indTexScaleS{};
  gx::IndTexScale m_indTexScaleT{};

  s8 m_indTexMtxScaleExp{};
  math::ChirpMatrix3x4 m_indTexMtx{};
};

class IndirectTexComponent {
public:
  IndirectTexComponent();

  bool HasIndirectTexStage(u32 dirStageIndex, u32 indTexIndex) const;
  u32 GetIndirectTexStageCount() const;
  IndirectTexStage* GetIndirectTexStage(u32 dirStageIndex, u32 indTexIndex);

  IndirectTexStage* AddIndirectTexStage(u32 dirStageIndex);
  IndirectTexStage* AddIndirectTexStage(u32 dirStageIndex, u32 indTexIndex);
  bool RemoveIndirectTexStage(u32 dirStageIndex, u32 indTexIndex);

private:
  std::array< std::vector< std::optional< IndirectTexStage > >, 16 > m_indTexStages;
};
} // namespace chirp::gx::material
