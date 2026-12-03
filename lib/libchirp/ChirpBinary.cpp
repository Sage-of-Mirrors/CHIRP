#include "libchirp/ChirpBinary.hpp"
#include "libchirp/ChirpBinarySectionManager.hpp"

#include <athena/FileReader.hpp>
#include <athena/FileWriter.hpp>
#include <athena/IStreamReader.hpp>
#include <athena/IStreamWriter.hpp>
#include <athena/VectorWriter.hpp>

namespace {
// A file option can override a caller-owned stream for this operation.
class StreamEndian {
public:
  StreamEndian(athena::io::IStream& stream, const chirp::binary::ChirpBinaryIOOptions& options)
  : m_stream(stream), m_previous(stream.endian()) {
    stream.setEndian(options.GetEndianness(m_previous));
  }
  ~StreamEndian() { m_stream.setEndian(m_previous); }

private:
  athena::io::IStream& m_stream;
  athena::Endian m_previous;
};
} // namespace

namespace chirp::binary {
ChirpBinaryIOOptions ChirpBinary::s_ioOptions{};

bool ChirpBinary::Import(const std::filesystem::path& inFilepath,
                         const ChirpBinaryIOOptions& options) {
  athena::io::FileReader inStream(inFilepath.generic_string());
  inStream.setEndian(athena::Endian::Little);

  return Import(inStream, options);
}

bool ChirpBinary::Export(const std::filesystem::path& outFilepath,
                         const ChirpBinaryIOOptions& options) {
  athena::io::VectorWriter bufferStream;
  bufferStream.setEndian(athena::Endian::Little);
  bool result = Export(bufferStream, options);

  if (!result) {
    return false;
  }

  athena::io::FileWriter outStream(outFilepath.generic_string());
  outStream.writeUBytes(bufferStream.data().data(), bufferStream.length());

  return !outStream.hasError();
}

bool ChirpBinary::Import(athena::io::IStreamReader& inStream, const ChirpBinaryIOOptions& options) {
  StreamEndian byteOrder(inStream, options);
  FourCC headerFourcc;
  inStream.readUBytesToBuf(headerFourcc.getChars(), 4);
  if (headerFourcc != "CHRB") {
    std::cerr << "Import stream for ChirpBinary was not a valid *.chirb file;"
                 " the file magic was incorrect."
              << std::endl;
    return false;
  }

  const u16 major = inStream.readUint16();
  const u16 minor = inStream.readUint16();
  ChirpBinarySectionMap sections;

  u32 totalSize = inStream.readUint32();
  u32 sectionCount = inStream.readUint32();
  if (totalSize < 32 || totalSize > inStream.length())
    return false;

  // The header for a CHIRB file currently only uses 16 bytes,
  // but 32 total bytes are reserved for future use.
  inStream.seek(0x10);

  for (u32 i = 0; i < sectionCount; i++) {
    if (inStream.position() >= totalSize) {
      std::cerr << "ChirpBinary import stream has gone outside the bounds of"
                   " the file."
                << std::endl;
      return false;
    }

    u64 sectionStart = inStream.position();

    FourCC sectionFourcc;
    inStream.readUBytesToBuf(sectionFourcc.getChars(), 4);
    u16 versionMajor = inStream.readUint16();
    u16 versionMinor = inStream.readUint16();
    u32 sectionSize = inStream.readUint32();
    u32 sectionElementCount = inStream.readUint32();

    std::unique_ptr< ChirpBinarySection > newSection =
        ChirpBinarySectionManager::Instance().NewSectionWithOffset(sectionFourcc, sectionStart,
                                                                   sectionSize, sectionElementCount,
                                                                   versionMajor, versionMinor);

    if (sectionSize < 16 || sectionSize > totalSize - sectionStart ||
        sections.contains(sectionFourcc))
      return false;

    if (!newSection) {
      return false;
    }

    SectionReader sectionReader(inStream, sectionStart, sectionStart + sectionSize);
    if (!newSection->Import(sectionReader) || sectionReader.hasError())
      return false;
    sections[sectionFourcc] = std::move(newSection);

    inStream.seek(static_cast< s64 >(sectionStart + sectionSize), athena::SeekOrigin::Begin);
  }

  if (inStream.hasError()) {
    return false;
  }
  m_sections = std::move(sections);
  m_verMajor = major;
  m_verMinor = minor;
  return true;
}

bool ChirpBinary::Export(athena::io::IStreamWriter& outStream,
                         const ChirpBinaryIOOptions& options) {
  StreamEndian byteOrder(outStream, options);
  outStream.writeUBytes(reinterpret_cast< const u8* >("CHRB"), 4);
  outStream.writeUint16(m_verMajor);
  outStream.writeUint16(m_verMinor);
  outStream.writeUint32(0); // Placeholder for total file size.
  outStream.writeUint32(static_cast< u32 >(m_sections.size()));

  outStream.writeZeroTo(outStream.position() + 0x10);

  for (const auto& s : m_sections) {
    SectionWriter sectionWriter(outStream, outStream.position());
    if (!s.second->Export(sectionWriter) || sectionWriter.hasError())
      return false;
  }

  outStream.seek(0x8, athena::SeekOrigin::Begin);
  outStream.writeUint32(static_cast< u32 >(outStream.length()));
  outStream.seek(0, athena::SeekOrigin::End);

  return !outStream.hasError();
}
} // namespace chirp::binary
