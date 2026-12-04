#include "libchirp/gx/material/component/IndirectTexComponent.hpp"

namespace chirp::gx::material {
IndirectTexComponent::IndirectTexComponent() {}

bool IndirectTexComponent::HasIndirectTexStage(u32 dirStageIndex, u32 indTexIndex) const {
  if (dirStageIndex >= static_cast< u32 >(gx::TevStageId::TevStage_Max) ||
      indTexIndex >= static_cast< u32 >(gx::IndTexStageId::IndTexStage_Max)) {
    return false;
  }

  auto& indStages = m_indTexStages[dirStageIndex];
  return !indStages.empty() && static_cast< size_t >(indTexIndex) < indStages.size();
}

u32 IndirectTexComponent::GetIndirectTexStageCount() const {
  u32 result{0};
  for (const auto& indStages : m_indTexStages) {
    result += static_cast< u32 >(indStages.size());
  }

  return result;
}

IndirectTexStage* IndirectTexComponent::GetIndirectTexStage(u32 dirStageIndex, u32 indTexIndex) {
  return HasIndirectTexStage(dirStageIndex, indTexIndex)
             ? &m_indTexStages[dirStageIndex][indTexIndex]
             : nullptr;
}

IndirectTexStage* IndirectTexComponent::AddIndirectTexStage(u32 dirStageIndex) {
  if (dirStageIndex >= static_cast< u32 >(gx::TevStageId::TevStage_Max)) {
    return nullptr;
  }

  auto& indStages = m_indTexStages[dirStageIndex];
  if (indStages.size() >= static_cast< size_t >(gx::IndTexStageId::IndTexStage_Max)) {
    return nullptr;
  }

  indStages.emplace_back(dirStageIndex, static_cast< u32 >(indStages.size()));
  return &indStages.back();
}

IndirectTexStage* IndirectTexComponent::AddIndirectTexStage(u32 dirStageIndex, u32 indTexIndex) {
  if (dirStageIndex >= static_cast< u32 >(gx::TevStageId::TevStage_Max) ||
      indTexIndex >= static_cast< u32 >(gx::IndTexStageId::IndTexStage_Max)) {
    return nullptr;
  }

  auto& indStages = m_indTexStages[dirStageIndex];
  if (static_cast< size_t >(indTexIndex) != indStages.size() ||
      indStages.size() >= static_cast< size_t >(gx::IndTexStageId::IndTexStage_Max)) {
    return nullptr;
  }

  indStages.emplace(indStages.begin() + indTexIndex, dirStageIndex, indTexIndex);
  return &indStages[indTexIndex];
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