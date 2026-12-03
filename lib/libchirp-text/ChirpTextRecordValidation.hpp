#pragma once
#include "libchirp-text/ChirpTextSchema.hpp"

namespace chirp::text {
bool HasBinarySchema(std::string_view name);
void ValidateBinaryRecords(const ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics,
                           std::string_view type);
} // namespace chirp::text
