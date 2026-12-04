#include "ChirpTextRecordValidation.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <format>
#include <map>
#include <set>

namespace chirp::text {
namespace {
using Name = std::string_view;
struct Format {
  std::map< Name, Name > sections;
  std::map< Name, std::vector< Name > > records;
  std::map< Name, std::map< Name, int > > enums;
};

const std::map< Name, Format > Formats =
#include "ChirpSchemaData.inc"
    ;

using Tuple = ChirpTextValue::ChirpTextTuple;

bool Matches(const Format& format, const ChirpTextValue& value, std::string_view type);

bool MatchRecord(const Format& format, const Tuple& fields, std::string_view name) {
  const auto& types = format.records.at(name);
  return fields.size() == types.size() &&
         std::equal(fields.begin(), fields.end(), types.begin(),
                    [&](const auto& field, auto type) { return Matches(format, field, type); });
}

bool IntegerIn(const ChirpTextValue& value, s64 low, s64 high) {
  const auto* i = std::get_if< s64 >(&value.mData);
  return i && *i >= low && *i <= high;
}

bool Matches(const Format& format, const ChirpTextValue& value, std::string_view type) {
  const auto* tuple = std::get_if< Tuple >(&value.mData);
  const auto* string = std::get_if< std::string >(&value.mData);
  if (type == "path|(path|previous|root|null)[]") {
    if (string)
      return Matches(format, value, "path");
    return tuple && !tuple->empty() && Matches(format, tuple->front(), "path") &&
           std::ranges::all_of(*tuple, [&](const auto& level) {
             const auto* source = std::get_if< std::string >(&level.mData);
             return (source && (*source == "root" || *source == "previous")) ||
                    std::holds_alternative< std::nullptr_t >(level.mData) ||
                    Matches(format, level, "path");
           });
  }
  if (type.ends_with(']')) {
    if (!tuple)
      return false;
    const auto bracket = type.rfind('[');
    const auto extent = type.substr(bracket + 1, type.size() - bracket - 2);
    size_t size = 0;
    if (!extent.empty()) {
      std::from_chars(extent.data(), extent.data() + extent.size(), size);
      if (size != tuple->size())
        return false;
    }
    return std::ranges::all_of(
        *tuple, [&](const auto& item) { return Matches(format, item, type.substr(0, bracket)); });
  }
  if (format.records.contains(type))
    return tuple && MatchRecord(format, *tuple, type);
  if (auto it = format.enums.find(type); it != format.enums.end()) {
    return string ? it->second.contains(*string) && it->second.at(*string) <= 255
                  : IntegerIn(value, 0, 255);
  }
  if (type == "keyValue") {
    if (!tuple)
      return !string || string->find('\0') == string->npos;
    std::set< std::string_view > names;
    for (const auto& field : *tuple) {
      if (!Matches(format, field, "UserEntry"))
        return false;
      const auto& entry = std::get< Tuple >(field.mData);
      if (!names.insert(std::get< std::string >(entry.front().mData)).second)
        return false;
    }
    return true;
  }
  if (type == "path")
    return string && !string->empty() && string->find('\0') == string->npos &&
           (string->starts_with("$/") || std::filesystem::path(*string).is_absolute());
  if (type == "string")
    return string && string->find('\0') == string->npos;
  if (type == "bool")
    return std::holds_alternative< bool >(value.mData);
  if (type == "f32") {
    const auto* d = std::get_if< double >(&value.mData);
    return std::holds_alternative< s64 >(value.mData) ||
           (d && std::isfinite(*d) && std::abs(*d) <= std::numeric_limits< float >::max());
  }
  if (type == "s8")
    return IntegerIn(value, -128, 127);
  if (type == "s16")
    return IntegerIn(value, -32768, 32767);
  if (type == "u8")
    return IntegerIn(value, 0, 255);
  return type == "u16" && IntegerIn(value, 0, 65535);
}

bool CheckNamespace(const Format& format, const ChirpTextDocument::UserData& ns) {
  std::set< std::string_view > keys;
  for (const auto& prop : ns.mFields) {
    if (!keys.insert(prop.mName).second || !Matches(format, prop.mValue, "keyValue"))
      return false;
  }
  for (const auto& child : ns.mChildren) {
    if (!keys.insert(child.mNamespaceName).second || !CheckNamespace(format, child))
      return false;
  }
  return true;
}
} // namespace

std::optional< u8 > FindBinaryEnumValue(std::string_view documentType, std::string_view enumType,
                                        std::string_view name) {
  const auto format = Formats.find(documentType);
  if (format == Formats.end())
    return {};
  const auto type = format->second.enums.find(enumType);
  if (type == format->second.enums.end())
    return {};
  const auto value = type->second.find(name);
  if (value == type->second.end() || !std::in_range< u8 >(value->second))
    return {};
  return static_cast< u8 >(value->second);
}

bool HasBinarySchema(std::string_view name) { return Formats.contains(name); }

void ValidateBinaryRecords(const ChirpTextDocument& document, ChirpDiagnosticBag& diagnostics,
                           std::string_view type) {
  if (document.mTypeName != type) {
    diagnostics.Error(document.mSpan, std::format("expected {}", type));
    return;
  }
  const auto& format = Formats.at(type);
  std::set< std::string_view > seen;
  std::set< std::string_view > keys;
  bool header = false;
  for (const auto& ns : document.mUserData) {
    if (ns.mNamespaceName == "chirp") {
      if (header || ns.mFields.size() != 1 || ns.mFields[0].mName != "version" ||
          !Matches(format, ns.mFields[0].mValue, "u16[2]") || !ns.mChildren.empty())
        diagnostics.Error(ns.mSpan, "expected one @chirp file version");
      header = true;
    } else if (!keys.insert(ns.mNamespaceName).second || !CheckNamespace(format, ns)) {
      diagnostics.Error(ns.mSpan, "invalid userdata namespace " + ns.mNamespaceName);
    }
  }
  for (const auto& section : document.mSections) {
    const auto found = format.sections.find(section.mName);
    if (found == format.sections.end() && type == "chirp_model") {
      // The original model schema also accepts extension sections and shorthand rows.
      if (section.mCounts.empty()) {
        diagnostics.Warning(section.mSpan, "section has no count declaration");
      } else if (!std::cmp_equal(section.mCounts.front().mValue, section.mRows.size())) {
        diagnostics.Error(section.mSpan, "invalid section count");
      }
      for (const auto& row : section.mRows) {
        if (section.mName == "vertices" && row.mFields.size() != 4)
          diagnostics.Error(row.mSpan, "vertex rows require four fields");
        if (section.mName == "surfaces" && row.mFields.size() != 2)
          diagnostics.Error(row.mSpan, "surface rows require two fields");
      }
      continue;
    }
    if (found == format.sections.end()) {
      diagnostics.Error(section.mSpan,
                        std::format("section {} is unavailable in {}", section.mName, type));
      continue;
    }
    if (!seen.insert(section.mName).second)
      diagnostics.Error(section.mSpan, "duplicate binary section");
    if (section.mCounts.size() > 1 ||
        (!section.mCounts.empty() &&
         !std::cmp_equal(section.mCounts.front().mValue, section.mRows.size())))
      diagnostics.Error(section.mSpan, "invalid section count");
    if (section.mName == "skin" && section.mRows.size() != 1)
      diagnostics.Error(section.mSpan, "skin needs one row");
    bool version = false;
    for (const auto& prop : section.mProperties) {
      if (version || prop.mName != "version" || !Matches(format, prop.mValue, "u16[2]"))
        diagnostics.Error(prop.mSpan, "expected a single version pair");
      version = true;
    }
    for (const auto& row : section.mRows) {
      if (!MatchRecord(format, row.mFields, found->second))
        diagnostics.Error(
            row.mSpan, std::format("row does not match {} in %{}%", found->second, section.mName));
      else if (found->second == "Texture" &&
               std::holds_alternative< Tuple >(row.mFields.back().mData)) {
        const auto count = std::get< s64 >(row.mFields[4].mData);
        const auto width = std::get< s64 >(row.mFields[1].mData);
        const auto height = std::get< s64 >(row.mFields[2].mData);
        if (!width || !height || count > std::bit_width(u16(std::max(width, height))) ||
            !std::cmp_equal(count, std::get< Tuple >(row.mFields.back().mData).size()))
          diagnostics.Error(row.mSpan, "expected one image source per mip level");
      } else if (section.mName == "userdata" &&
                 !keys.insert(std::get< std::string >(row.mFields[0].mData)).second)
        diagnostics.Error(row.mSpan, "duplicate userdata key");
    }
  }
}
} // namespace chirp::text
