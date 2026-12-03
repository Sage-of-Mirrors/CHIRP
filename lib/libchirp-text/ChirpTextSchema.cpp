#include "libchirp-text/ChirpTextSchema.hpp"

#include "ChirpTextRecordValidation.hpp"

#include <format>

namespace chirp::text {
void ChirpTextModelSchema::Validate(const ChirpTextDocument& document,
                                    ChirpDiagnosticBag& diagnostics) const {
  if (HasBinarySchema("chirp_model")) {
    ValidateBinaryRecords(document, diagnostics, "chirp_model");
    return;
  }
  if (document.mTypeName != "chirp_model") {
    diagnostics.Error(document.mSpan, "expected document type 'chirp_model'");
    return;
  }

  for (const auto& section : document.mSections) {
    if (section.mCounts.empty()) {
      diagnostics.Warning(section.mSpan,
                          std::format("section '{}' has no count declaration", section.mName));
      continue;
    }

    const auto expected = section.mCounts.front().mValue;
    if (expected < 0) {
      diagnostics.Error(section.mCounts.front().mSpan, "count cannot be negative");
      continue;
    }

    if (static_cast< std::size_t >(expected) != section.mRows.size()) {
      diagnostics.Error(section.mSpan, "declared count does not match number of rows");
    }
  }

  if (const auto* vertices = document.FindSection("vertices")) {
    for (const auto& [fields, span] : vertices->mRows) {
      if (fields.size() != 4)
        diagnostics.Error(span, "vertex rows require four fields");
    }
  }

  if (const auto* surfaces = document.FindSection("surfaces")) {
    for (const auto& [fields, span] : surfaces->mRows) {
      if (fields.size() != 2)
        diagnostics.Error(span, "surface rows require two fields");
    }
  }
}

void ChirpTextTextureSchema::Validate(const ChirpTextDocument& document,
                                      ChirpDiagnosticBag& diagnostics) const {
  ValidateBinaryRecords(document, diagnostics, "chirp_texture");
}

void ChirpTextMaterialSchema::Validate(const ChirpTextDocument& document,
                                       ChirpDiagnosticBag& diagnostics) const {
  if (HasBinarySchema("chirp_material"))
    ValidateBinaryRecords(document, diagnostics, "chirp_material");
}

void ChirpTextArmatureSchema::Validate(const ChirpTextDocument& document,
                                       ChirpDiagnosticBag& diagnostics) const {
  if (HasBinarySchema("chirp_armature"))
    ValidateBinaryRecords(document, diagnostics, "chirp_armature");
}

const ChirpTextSchema* FindBinarySchema(std::string_view type) {
  if (!HasBinarySchema(type))
    return nullptr;
  static const ChirpTextModelSchema model;
  static const ChirpTextTextureSchema texture;
  static const ChirpTextMaterialSchema material;
  static const ChirpTextArmatureSchema armature;
  if (type == "chirp_model")
    return &model;
  if (type == "chirp_texture")
    return &texture;
  if (type == "chirp_material")
    return &material;
  if (type == "chirp_armature")
    return &armature;
  return nullptr;
}
} // namespace chirp::text
