#pragma once
#include "libchirp-text/ChirpTextDocument.hpp"
#include "libchirp-text/ChirpTextToken.hpp"
#include "libchirp/ChirpDiagnostic.hpp"
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace chirp::text {
using ChirpIntegerResolver = std::function< std::optional< s64 >(std::string_view) >;

class ChirpTextParser {
public:
  explicit ChirpTextParser(std::vector< ChirpTextToken > tokens,
                           ChirpIntegerResolver integers = {});

  ChirpTextDocument Parse(ChirpDiagnosticBag& diagnostics);

private:
  [[nodiscard]] const ChirpTextToken& Peek(std::size_t offset = 0) const;
  [[nodiscard]] bool Check(ChirpTextTokenKind kind) const;
  bool Match(ChirpTextTokenKind kind);
  const ChirpTextToken& Expect(ChirpTextTokenKind kind, ChirpDiagnosticBag& diagnostics, const char* message);
  void Fail(ChirpDiagnosticBag& diagnostics, const ChirpSourceSpan& span, const char* message);

  void SkipNewlines();
  void SkipValueTrivia();
  void ParseTopLevel(ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics);
  void ParseInclude(ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics);
  void ParseUserData(ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics);
  [[nodiscard]] ChirpTextDocument::UserData ParseUserDataBlock(ChirpDiagnosticBag& diagnostics);
  void ParseSection(ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics);
  void ParseSectionStatement(ChirpTextDocument::Section& section, ChirpDiagnosticBag& diagnostics);

  [[nodiscard]] ChirpTextValue ParseValue(ChirpDiagnosticBag& diagnostics);
  struct ExpressionState {
    bool usedOperator = false;
    // A legacy singleton tuple can serve as a grouped integer when an operator follows.
    std::optional< s64 > groupedInteger;
  };
  ChirpTextValue ParseExpression(ChirpDiagnosticBag& diagnostics, int minPrecedence,
                                 ExpressionState& state);
  ChirpTextValue ParseTuple(ChirpDiagnosticBag& diagnostics, bool operand, ExpressionState& state);
  ChirpIntegerResolver mIntegers;
  [[nodiscard]] ChirpTextValue ParseScalar(ChirpDiagnosticBag& diagnostics);
  [[nodiscard]] ChirpTextDocument::Row ParseRow(ChirpDiagnosticBag& diagnostics);
  std::vector<ChirpTextToken> mTokens;
  std::size_t mIndex = 0;
  bool mFailed = false;
};
} // namespace chirp::text