#include "libchirp-text/ChirpTextParser.hpp"

#include <bit>
#include <charconv>
#include <cstdlib>

namespace chirp::text {
namespace {
using Kind = ChirpTextTokenKind;
int Precedence(Kind kind) {
  switch (kind) {
  case Kind::BitOr:
    return 1;
  case Kind::BitXor:
    return 2;
  case Kind::BitAnd:
    return 3;
  case Kind::ShiftLeft:
  case Kind::ShiftRight:
    return 4;
  default:
    return 0;
  }
}

std::optional< s64 > Integer(std::string_view text) {
  const bool negative = text.starts_with('-');
  if (negative || text.starts_with('+'))
    text.remove_prefix(1);
  int base = 10;
  if (text.starts_with("0x") || text.starts_with("0X"))
    base = 16;
  if (text.starts_with("0b") || text.starts_with("0B"))
    base = 2;
  if (base != 10)
    text.remove_prefix(2);
  u64 value = 0;
  auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, base);
  if (error != std::errc{} || end != text.data() + text.size())
    return {};
  constexpr u64 sign = u64{1} << 63;
  if (negative && value > sign)
    return {};
  if (!negative && base == 10 && value >= sign)
    return {};
  return std::bit_cast< s64 >(negative ? u64{0} - value : value);
}
} // namespace

ChirpTextParser::ChirpTextParser(std::vector< ChirpTextToken > tokens,
                                 ChirpIntegerResolver integers)
: mIntegers(std::move(integers)), mTokens(std::move(tokens)) {}

const ChirpTextToken& ChirpTextParser::Peek(const std::size_t offset) const {
  const auto i = mIndex + offset < mTokens.size() ? mIndex + offset : mTokens.size() - 1;
  return mTokens[i];
}

bool ChirpTextParser::Check(const ChirpTextTokenKind kind) const { return Peek().mKind == kind; }

bool ChirpTextParser::Match(const ChirpTextTokenKind kind) {
  if (!Check(kind)) {
    return false;
  }
  ++mIndex;
  return true;
}

const ChirpTextToken& ChirpTextParser::Expect(const ChirpTextTokenKind kind, ChirpDiagnosticBag& diagnostics, const char* message) {
  if (!Check(kind)) {
    Fail(diagnostics, Peek().mSpan, message);
    return Peek();
  }
  return mTokens[mIndex++];
}

void ChirpTextParser::Fail(ChirpDiagnosticBag& diagnostics, const ChirpSourceSpan& span, const char* message) {
  if (!mFailed) {
    diagnostics.Error(span, message);
    mFailed = true;
  }
}

void ChirpTextParser::SkipNewlines() {
  while (Match(ChirpTextTokenKind::Newline)) {}
}

void ChirpTextParser::SkipValueTrivia() {
  while (Match(ChirpTextTokenKind::Newline) || Match(ChirpTextTokenKind::Hash)) {}
}

ChirpTextDocument ChirpTextParser::Parse(ChirpDiagnosticBag& diagnostics) {
  ChirpTextDocument document;
  SkipNewlines();

  if (Check(ChirpTextTokenKind::Identifier)) {
    document.mTypeName = Peek().mText;
    document.mSpan.mBegin = Peek().mSpan.mBegin;
    ++mIndex;
  } else {
    Fail(diagnostics, Peek().mSpan, "expected document type name");
    document.mSpan.mEnd = Peek().mSpan.mEnd;
    return document;
  }

  while (!Check(ChirpTextTokenKind::End)) {
    SkipNewlines();
    if (Check(ChirpTextTokenKind::End))
      break;
    ParseTopLevel(document, diagnostics);
    if (mFailed)
      break;
  }

  document.mSpan.mEnd = Peek().mSpan.mEnd;
  return document;
}

void ChirpTextParser::ParseTopLevel(ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics) {
  if (mFailed)
    return;
  if (Check(ChirpTextTokenKind::At)) {
    if (Peek(1).mKind == ChirpTextTokenKind::Identifier && Peek(1).mText == "include")
      ParseInclude(document, diagnostics);
    else
      ParseUserData(document, diagnostics);
    return;
  }

  if (Check(ChirpTextTokenKind::Percent)) {
    ParseSection(document, diagnostics);
    return;
  }

  if (Check(ChirpTextTokenKind::Hash)) {
    document.mComments.push_back({
        .mText = Peek().mText,
        .mSpan = Peek().mSpan,
    });
    ++mIndex;
    return;
  }

  Fail(diagnostics, Peek().mSpan, "unexpected token at document scope");
}

void ChirpTextParser::ParseInclude(ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics) {
  if (mFailed) {
    return;
  }
  auto at = Expect(ChirpTextTokenKind::At, diagnostics, "expected '@'");
  if (mFailed) {
    return;
  }
  auto keyword = Expect(ChirpTextTokenKind::Identifier, diagnostics, "expected include directive");
  if (mFailed) {
    return;
  }

  if (keyword.mText != "include") {
    diagnostics.Warning(keyword.mSpan, "unknown '@' directive; expected 'include' or namespaced user data");
  }

  Expect(ChirpTextTokenKind::LParen, diagnostics, "expected '(' after include");
  if (mFailed) {
    return;
  }

  const auto& path = Expect(ChirpTextTokenKind::String, diagnostics, "expected include path string");
  if (mFailed) {
    return;
  }
  Expect(ChirpTextTokenKind::RParen, diagnostics, "expected ')' after include path");
  if (mFailed) {
    return;
  }

  ChirpTextDocument::Include include{
      .mPath = path.mText,
      .mSpan =
          {
              .mBegin = at.mSpan.mBegin,
              .mEnd = path.mSpan.mEnd,
          },
  };
  document.mIncludes.push_back(std::move(include));
}

void ChirpTextParser::ParseUserData(ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics) {
  if (mFailed) {
    return;
  }
  ChirpTextDocument::UserData data = ParseUserDataBlock(diagnostics);
  if (mFailed) {
    return;
  }
  document.mUserData.push_back(std::move(data));
}

ChirpTextDocument::UserData ChirpTextParser::ParseUserDataBlock(ChirpDiagnosticBag& diagnostics) {
  ChirpTextDocument::UserData data;
  if (mFailed) {
    return data;
  }

  const auto at = Expect(ChirpTextTokenKind::At, diagnostics, "expected '@'");
  if (mFailed) {
    return data;
  }
  const auto name = Expect(ChirpTextTokenKind::Identifier, diagnostics, "expected user-data namespace");
  if (mFailed) {
    return data;
  }
  SkipNewlines();
  Expect(ChirpTextTokenKind::LBrace, diagnostics, "expected '{' after user-data namespace");
  if (mFailed) {
    return data;
  }

  data.mNamespaceName = name.mText;
  data.mSpan.mBegin = at.mSpan.mBegin;
  SkipNewlines();

  while (!Check(ChirpTextTokenKind::RBrace) && !Check(ChirpTextTokenKind::End)) {
    if (Check(ChirpTextTokenKind::Hash)) {
      ++mIndex;
      SkipNewlines();
      continue;
    }

    // User-data namespaces may contain other user-data namespaces.
    // This keeps the nesting generic: the core parser does not assign
    // any meaning to the namespace names.
    if (Check(ChirpTextTokenKind::At)) {
      data.mChildren.push_back(ParseUserDataBlock(diagnostics));
      if (mFailed) {
        return {};
      }
      SkipNewlines();
      continue;
    }

    const auto key = Expect(ChirpTextTokenKind::Identifier, diagnostics, "expected user-data field name or nested namespace");
    if (mFailed) {
      return data;
    }
    Expect(ChirpTextTokenKind::Equals, diagnostics, "expected '=' after user-data field name");
    if (mFailed) {
      return data;
    }
    ChirpTextValue value = ParseValue(diagnostics);
    if (mFailed) {
      return data;
    }

    data.mFields.push_back(ChirpTextDocument::PropertyStatement{
        .mName = key.mText,
        .mValue = std::move(value),
        .mSpan =
            {
                .mBegin = key.mSpan.mBegin,
                .mEnd = key.mSpan.mEnd,
            },
    });

    SkipNewlines();
  }

  const auto close = Expect(ChirpTextTokenKind::RBrace, diagnostics, "expected '}' after user-data block");
  if (mFailed) {
    return data;
  }
  data.mSpan.mEnd = close.mSpan.mEnd;
  return data;
}

void ChirpTextParser::ParseSection(ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics) {
  if (mFailed) {
    return;
  }
  const auto begin = Expect(ChirpTextTokenKind::Percent, diagnostics, "expected '%'");
  if (mFailed) {
    return;
  }
  const auto name = Expect(ChirpTextTokenKind::Identifier, diagnostics, "expected section name");
  if (mFailed) {
    return;
  }
  Expect(ChirpTextTokenKind::Percent, diagnostics, "expected closing '%' in section header");
  if (mFailed) {
    return;
  }

  ChirpTextDocument::Section section;
  section.mName = name.mText;
  section.mSpan.mBegin = begin.mSpan.mBegin;

  SkipNewlines();

  while (!Check(ChirpTextTokenKind::End)) {
    if (Check(ChirpTextTokenKind::Percent) && Peek(1).mKind == ChirpTextTokenKind::Identifier && Peek(2).mKind == ChirpTextTokenKind::Percent) {
      break;
    }

    if (Check(ChirpTextTokenKind::Hash)) {
      section.mComments.push_back({
          .mText = Peek().mText,
          .mSpan = Peek().mSpan,
      });
      ++mIndex;
      SkipNewlines();
      continue;
    }

    if (Check(ChirpTextTokenKind::Percent) && Peek(1).mKind == ChirpTextTokenKind::LBrace) {
      section.mRows.push_back(ParseRow(diagnostics));
      if (mFailed) {
        return;
      }
      SkipNewlines();
      continue;
    }

    ParseSectionStatement(section, diagnostics);
    if (mFailed) {
      return;
    }
    SkipNewlines();
  }

  section.mSpan.mEnd = Peek().mSpan.mBegin;
  document.mSections.push_back(std::move(section));
}

void ChirpTextParser::ParseSectionStatement(ChirpTextDocument::Section& section, ChirpDiagnosticBag& diagnostics) {
  if (mFailed) {
    return;
  }

  const auto key = Expect(ChirpTextTokenKind::Identifier, diagnostics, "expected section statement");
  if (mFailed) {
    return;
  }
  if (key.mText == "count") {
    if (Match(ChirpTextTokenKind::Equals)) {}
    auto value = ParseValue(diagnostics);
    if (!std::holds_alternative< s64 >(value.mData))
      Fail(diagnostics, value.mSpan, "expected integer count");
    if (mFailed) {
      return;
    }
    const ChirpTextDocument::CountStatement count{
        .mValue = std::get< s64 >(value.mData),
        .mSpan =
            {
                .mBegin = key.mSpan.mBegin,
                .mEnd = value.mSpan.mEnd,
            },
    };
    section.mCounts.push_back(count);
    return;
  }

  if (Match(ChirpTextTokenKind::Equals)) {
    ChirpTextValue value = ParseValue(diagnostics);
    if (mFailed) {
      return;
    }
    section.mProperties.push_back({
        .mName = key.mText,
        .mValue = std::move(value),
        .mSpan = key.mSpan,
    });
    return;
  }

  Fail(diagnostics, key.mSpan, "expected '=' after section property");
}

ChirpTextValue ChirpTextParser::ParseValue(ChirpDiagnosticBag& diagnostics) {
  ExpressionState state;
  return ParseExpression(diagnostics, 1, state);
}

ChirpTextValue ChirpTextParser::ParseExpression(ChirpDiagnosticBag& diagnostics, int minPrecedence,
                                                ExpressionState& state) {
  const auto begin = Peek().mSpan.mBegin;
  ChirpTextValue value;
  if (Match(Kind::BitNot)) {
    SkipValueTrivia();
    value = ParseExpression(diagnostics, 5, state);
    auto* number = std::get_if< s64 >(&value.mData);
    if (!number) {
      Fail(diagnostics, value.mSpan, "expected integer operand after '~'");
      return {};
    }
    *number = ~*number;
    value.mSpan.mBegin = begin;
    state.usedOperator = true;
  } else if (Check(Kind::LParen)) {
    value = ParseTuple(diagnostics, minPrecedence > 1, state);
  } else {
    value = ParseScalar(diagnostics);
  }

  while (!mFailed && Precedence(Peek().mKind) >= minPrecedence) {
    const auto op = mTokens[mIndex++];
    SkipValueTrivia();
    ExpressionState rhsState;
    auto rhs = ParseExpression(diagnostics, Precedence(op.mKind) + 1, rhsState);
    auto* left = std::get_if< s64 >(&value.mData);
    auto* right = std::get_if< s64 >(&rhs.mData);
    if (!left || !right) {
      Fail(diagnostics, !left ? value.mSpan : rhs.mSpan,
           "bitwise operators require integer operands");
      return {};
    }
    switch (op.mKind) {
    case Kind::BitOr:
      *left |= *right;
      break;
    case Kind::BitXor:
      *left ^= *right;
      break;
    case Kind::BitAnd:
      *left &= *right;
      break;
    case Kind::ShiftLeft:
    case Kind::ShiftRight:
      if (*right < 0 || *right >= 64) {
        Fail(diagnostics, rhs.mSpan, "shift count must be between 0 and 63");
        return {};
      }
      if (op.mKind == Kind::ShiftLeft)
        *left = std::bit_cast< s64 >(static_cast< u64 >(*left) << *right);
      else
        *left >>= *right;
      break;
    default:
      break;
    }
    value.mSpan.mEnd = rhs.mSpan.mEnd;
    state.usedOperator = true;
  }
  return value;
}

ChirpTextValue ChirpTextParser::ParseTuple(ChirpDiagnosticBag& diagnostics, bool operand,
                                           ExpressionState& state) {
  const auto open = Expect(ChirpTextTokenKind::LParen, diagnostics, "expected '('");
  if (mFailed) {
    return {};
  }

  ChirpTextValue::ChirpTextTuple values;
  ExpressionState inner;
  bool comma = false;
  SkipValueTrivia();

  if (!Check(ChirpTextTokenKind::RParen)) {
    while (true) {
      inner = {};
      values.push_back(ParseExpression(diagnostics, 1, inner));
      if (mFailed) {
        return {};
      }
      SkipValueTrivia();
      if (!Match(ChirpTextTokenKind::Comma)) {
        break;
      }
      comma = true;
      SkipValueTrivia();
      if (Check(Kind::RParen))
        break;
    }
  }

  SkipValueTrivia();
  const auto close = Expect(ChirpTextTokenKind::RParen, diagnostics, "expected ')'");
  if (mFailed) {
    return {};
  }
  if (values.size() == 1 && !comma) {
    if (const auto* number = std::get_if< s64 >(&values.front().mData))
      state.groupedInteger = *number;
    else
      state.groupedInteger = inner.groupedInteger;
    if (state.groupedInteger && (operand || inner.usedOperator || Precedence(Peek().mKind))) {
      state.usedOperator = inner.usedOperator;
      return ChirpTextValue{*state.groupedInteger, {open.mSpan.mBegin, close.mSpan.mEnd}};
    }
  }
  return ChirpTextValue{
      std::move(values),
      {
          .mBegin = open.mSpan.mBegin,
          .mEnd = close.mSpan.mEnd,
      },
  };
}

ChirpTextValue ChirpTextParser::ParseScalar(ChirpDiagnosticBag& diagnostics) {
  const auto& token = Peek();

  if (Match(ChirpTextTokenKind::Integer)) {
    auto value = Integer(token.mText);
    if (!value) {
      Fail(diagnostics, token.mSpan, "invalid or out-of-range integer");
      return {};
    }
    return ChirpTextValue{*value, token.mSpan};
  }

  if (Match(ChirpTextTokenKind::Float)) {
    return ChirpTextValue{
        std::strtod(token.mText.c_str(), nullptr),
        token.mSpan,
    };
  }

  if (Match(ChirpTextTokenKind::String)) {
    return ChirpTextValue{
        token.mText,
        token.mSpan,
    };
  }

  if (Match(ChirpTextTokenKind::Identifier)) {
    if (mIntegers) {
      if (auto value = mIntegers(token.mText))
        return ChirpTextValue{*value, token.mSpan};
    }
    if (token.mText == "true") {
      return ChirpTextValue{
          true,
          token.mSpan,
      };
    }
    if (token.mText == "false") {
      return ChirpTextValue{
          false,
          token.mSpan,
      };
    }
    if (token.mText == "null") {
      return ChirpTextValue{
          nullptr,
          token.mSpan,
      };
    }
    return ChirpTextValue{
        token.mText,
        token.mSpan,
    };
  }

  Fail(diagnostics, token.mSpan, "expected value");
  return {};
}

ChirpTextDocument::Row ChirpTextParser::ParseRow(ChirpDiagnosticBag& diagnostics) {
  const auto begin = Expect(ChirpTextTokenKind::Percent, diagnostics, "expected '%{' row opener");
  if (mFailed) {
    return {};
  }
  Expect(ChirpTextTokenKind::LBrace, diagnostics, "expected '{' after '%'");
  if (mFailed) {
    return {};
  }

  ChirpTextDocument::Row row;
  row.mSpan.mBegin = begin.mSpan.mBegin;

  SkipValueTrivia();
  if (!Check(ChirpTextTokenKind::Percent)) {
    while (true) {
      row.mFields.push_back(ParseValue(diagnostics));
      if (mFailed) {
        return {};
      }
      SkipValueTrivia();
      if (!Match(ChirpTextTokenKind::Comma)) {
        break;
      }
      SkipValueTrivia();
    }
  }

  SkipValueTrivia();
  Expect(ChirpTextTokenKind::RBrace, diagnostics, "expected '}' in row");
  if (mFailed) {
    return {};
  }
  const auto end = Expect(ChirpTextTokenKind::Percent, diagnostics, "expected '}%' row terminator");
  if (mFailed) {
    return {};
  }
  row.mSpan.mEnd = end.mSpan.mEnd;
  return row;
}
} // namespace chirp::text
