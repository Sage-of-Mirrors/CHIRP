#include "libchirp-text/ChirpTextLexer.hpp"
#include "libchirp-text/ChirpTextParser.hpp"
#include <iostream>

using namespace chirp::text;

int main() {
  auto parse = [](std::string expression, chirp::ChirpDiagnosticBag& errors) {
    ChirpTextLexer lexer("sample\n%header%\ncount 1 << 0\n%{ " + expression + " }%");
    ChirpTextParser parser(lexer.tokenize(errors),
                           [](std::string_view name) -> std::optional< s64 > {
                             if (name == "Model.Skinned")
                               return 1;
                             return {};
                           });
    return parser.Parse(errors);
  };
  for (auto [source, expected] :
       std::initializer_list< std::pair< const char*, s64 > >{{"Model.Skinned | 0x04", 5},
                                                              {"1 | 3 ^ 7 & 2 << 1", 7},
                                                              {"(1 | 2) << 3 >> 2", 6},
                                                              {"(1 << 63) >> 63", -1},
                                                              {"~0 & 0b101", 5},
                                                              {"0xFFFFFFFFFFFFFFFF ^ 0xff", -256},
                                                              {"1 | # short UVs\n 4", 5},
                                                              {"8 >> 1 >> 1", 2},
                                                              {"(1 | 4)", 5},
                                                              {"1 & (1)", 1},
                                                              {"((1)) | ((2))", 3}}) {
    chirp::ChirpDiagnosticBag errors;
    auto doc = parse(source, errors);
    if (errors.HasErrors() ||
        std::get< s64 >(doc.mSections[0].mRows[0].mFields[0].mData) != expected) {
      std::cerr << source << '\n';
      return 1;
    }
  }
  for (auto source :
       {"1 |", "1 || 2", "1 < 2", "2 << 64", "2 >> -1", "3.0 & 1", "\"Model.Skinned\" | 4",
        "missing | 1", "(1, 2) ^ 3", "(1,) | 2", "0b12", "0x", "18446744073709551616"}) {
    chirp::ChirpDiagnosticBag errors;
    parse(source, errors);
    if (!errors.HasErrors())
      return 1;
  }
  for (auto source : {"(5)", "(1 | 4,)"}) {
    chirp::ChirpDiagnosticBag errors;
    auto doc = parse(source, errors);
    if (errors.HasErrors())
      return 1;
    const auto& tuple =
        std::get< ChirpTextValue::ChirpTextTuple >(doc.mSections[0].mRows[0].mFields[0].mData);
    if (tuple.size() != 1 || std::get< s64 >(tuple[0].mData) != 5)
      return 1;
  }
}
