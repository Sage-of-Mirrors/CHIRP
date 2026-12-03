#pragma once
#include "libchirp-text/ChirpTextDocument.hpp"
#include "libchirp/ChirpDiagnostic.hpp"
#include <optional>

namespace chirp::text {
class ChirpTextSchema {
public:
  virtual ~ChirpTextSchema() = default;
  virtual void Validate(const ChirpTextDocument& document,
                        ChirpDiagnosticBag& diagnostics) const = 0;
};

class ChirpTextModelSchema final : public ChirpTextSchema {
public:
  void Validate(const ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics) const override;
};

class ChirpTextTextureSchema final : public ChirpTextSchema {
public:
  void Validate(const ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics) const override;
};

class ChirpTextMaterialSchema final : public ChirpTextSchema {
public:
  void Validate(const ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics) const override;
};

class ChirpTextAnimationSchema final : public ChirpTextSchema {
public:
  void Validate(const ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics) const override {
  }
};

class ChirpTextArmatureSchema final : public ChirpTextSchema {
public:
  void Validate(const ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics) const override;
};

class ChirpTextTextureAnimationSchema final : public ChirpTextSchema {
public:
  void Validate(const ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics) const override {
  }
};
std::optional< u8 > FindBinaryEnumValue(std::string_view documentType, std::string_view enumType,
                                        std::string_view name);
const ChirpTextSchema* FindBinarySchema(std::string_view documentType);
} // namespace chirp::text
