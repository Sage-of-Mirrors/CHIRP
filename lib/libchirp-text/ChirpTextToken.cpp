#include "libchirp-text/ChirpTextToken.hpp"

namespace chirp::text {
const char* ChirpTextTokenKindName(const ChirpTextTokenKind kind) {
  switch (kind) {
  case ChirpTextTokenKind::End:
    return "end of file";
  case ChirpTextTokenKind::Identifier:
    return "identifier";
  case ChirpTextTokenKind::Integer:
    return "integer";
  case ChirpTextTokenKind::Float:
    return "float";
  case ChirpTextTokenKind::String:
    return "string";
  case ChirpTextTokenKind::At:
    return "@";
  case ChirpTextTokenKind::Percent:
    return "%";
  case ChirpTextTokenKind::Hash:
    return "#";
  case ChirpTextTokenKind::LParen:
    return "(";
  case ChirpTextTokenKind::RParen:
    return ")";
  case ChirpTextTokenKind::LBrace:
    return "{";
  case ChirpTextTokenKind::RBrace:
    return "}";
  case ChirpTextTokenKind::Comma:
    return ",";
  case ChirpTextTokenKind::Equals:
    return "=";
  case ChirpTextTokenKind::BitOr:
    return "|";
  case ChirpTextTokenKind::BitXor:
    return "^";
  case ChirpTextTokenKind::BitAnd:
    return "&";
  case ChirpTextTokenKind::BitNot:
    return "~";
  case ChirpTextTokenKind::ShiftLeft:
    return "<<";
  case ChirpTextTokenKind::ShiftRight:
    return ">>";
  case ChirpTextTokenKind::Newline:
    return "newline";
  }
  return "unknown";
}
} // namespace chirp::text