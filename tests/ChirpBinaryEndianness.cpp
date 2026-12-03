#include "libchirp/ChirpBinary.hpp"
#include "libchirp/libchirp.hpp"
#include "libchirp/section/ChirpBinaryVat.hpp"
#include <algorithm>
#include <array>
#include <athena/MemoryReader.hpp>
#include <athena/VectorWriter.hpp>
#include <iostream>

namespace {
using namespace chirp;
using namespace chirp::binary;
bool CheckOrder(athena::Endian order, bool overrideStream) {
  ChirpBinary source;
  source.SetVersion(0x1234, 0x5678);
  auto* vat = source.CreateSection< ChirpBinaryVat >("CVAT");
  auto* positions = vat->CreateVertexAttribute(
      gx::VtxAttribute::Position, gx::VtxComponentSize::PositionXyz, gx::VtxComponentType::Float);
  positions->GetData().emplace_back(1.f, 2.f, 3.f, 0.f);
  bool big = order == athena::Endian::Big;
  athena::Endian streamOrder =
      overrideStream ? (big ? athena::Endian::Little : athena::Endian::Big) : order;
  ChirpBinaryIOOptions options;
  if (overrideStream)
    options.SetEndianness(order);
  athena::io::VectorWriter writer;
  writer.setEndian(streamOrder);
  if (!source.Export(writer, options) || writer.endian() != streamOrder)
    return false;
  const auto& bytes = writer.data();
  if (bytes.size() < 96 ||
      std::string_view(reinterpret_cast< const char* >(bytes.data()), 4) != "CHRB" ||
      std::string_view(reinterpret_cast< const char* >(bytes.data() + 32), 4) != "CVAT")
    return false;
  const std::array< u8, 4 > version = big ? std::array< u8, 4 >{0x12, 0x34, 0x56, 0x78}
                                          : std::array< u8, 4 >{0x34, 0x12, 0x78, 0x56};
  const std::array< u8, 4 > one =
      big ? std::array< u8, 4 >{0x3f, 0x80, 0, 0} : std::array< u8, 4 >{0, 0, 0x80, 0x3f};
  if (!std::equal(version.begin(), version.end(), bytes.begin() + 4) ||
      !std::equal(one.begin(), one.end(), bytes.begin() + 80))
    return false;
  // The CVAT attributes offset points to the first float, measured from the section header.
  if (bytes[48 + (big ? 3 : 0)] != 48 || bytes[12 + (big ? 3 : 0)] != 1)
    return false;
  athena::io::MemoryReader reader(bytes.data(), bytes.size());
  reader.setEndian(streamOrder);
  ChirpBinary decoded;
  if (!decoded.Import(reader, options) || reader.endian() != streamOrder ||
      decoded.GetMajorVersion() != 0x1234 || decoded.GetMinorVersion() != 0x5678)
    return false;
  auto* result = decoded.GetSection< ChirpBinaryVat >("CVAT");
  auto* attribute = result ? result->GetVertexAttribute(gx::VtxAttribute::Position) : nullptr;
  return attribute && attribute->GetData().size() == 1 && attribute->GetData()[0][2] == 3.f;
}
} // namespace
int main() {
  chirp::Init();
  for (auto order : {athena::Endian::Big, athena::Endian::Little})
    for (bool overrideStream : {false, true})
      if (!CheckOrder(order, overrideStream)) {
        std::cerr << "CHIRB byte order mismatch\n";
        return 1;
      }
  return 0;
}
