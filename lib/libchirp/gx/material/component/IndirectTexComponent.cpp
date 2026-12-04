#include "libchirp/gx/material/component/IndirectTexComponent.hpp"

namespace chirp::gx::material {
IndirectTexComponent::IndirectTexComponent() {}

bool IndirectTexComponent::HasIndirectTexStage(u32 dirStageIndex, u32 indTexIndex) const {
  if (dirStageIndex >= static_cast< u32 >(gx::TevStageId::TevStage_Max) ||
      indTexIndex >= static_cast< u32 >(gx::IndTexStageId::IndTexStage_Max)) {
    return false;
  }

  auto& indStages = m_indTexStages[dirStageIndex];
  return indTexIndex < indStages.size() && indStages[indTexIndex].has_value();
}

u32 IndirectTexComponent::GetIndirectTexStageCount() const {
  u32 result{0};
  for (const auto& indStages : m_indTexStages) {
    for (const auto& stage : indStages) {
      result += stage.has_value();
    }
  }

  return result;
}

IndirectTexStage* IndirectTexComponent::GetIndirectTexStage(u32 dirStageIndex, u32 indTexIndex) {
  return HasIndirectTexStage(dirStageIndex, indTexIndex)
             ? &*m_indTexStages[dirStageIndex][indTexIndex]
             : nullptr;
}

IndirectTexStage* IndirectTexComponent::AddIndirectTexStage(u32 dirStageIndex) {
  if (dirStageIndex >= static_cast< u32 >(gx::TevStageId::TevStage_Max)) {
    return nullptr;
  }

  for (u32 index = 0; index < static_cast< u32 >(gx::IndTexStageId::IndTexStage_Max); ++index) {
    if (!HasIndirectTexStage(dirStageIndex, index)) {
      return AddIndirectTexStage(dirStageIndex, index);
    }
  }
  return nullptr;
}

IndirectTexStage* IndirectTexComponent::AddIndirectTexStage(u32 dirStageIndex, u32 indTexIndex) {
  if (dirStageIndex >= static_cast< u32 >(gx::TevStageId::TevStage_Max) ||
      indTexIndex >= static_cast< u32 >(gx::IndTexStageId::IndTexStage_Max)) {
    return nullptr;
  }

  auto& indStages = m_indTexStages[dirStageIndex];
  if (indTexIndex >= indStages.size()) {
    indStages.resize(indTexIndex + 1);
  }
  auto& slot = indStages[indTexIndex];
  return slot ? nullptr : &slot.emplace(dirStageIndex, indTexIndex);
}

bool IndirectTexComponent::RemoveIndirectTexStage(u32 dirStageIndex, u32 indTexIndex) {
  if (!HasIndirectTexStage(dirStageIndex, indTexIndex)) {
    return false;
  }

  auto& indStages = m_indTexStages[dirStageIndex];
  indStages.erase(indStages.begin() + indTexIndex);

  return true;
}
} // namespace chirp::gx::material