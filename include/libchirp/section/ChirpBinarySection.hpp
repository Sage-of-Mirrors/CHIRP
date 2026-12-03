#pragma once

#include "libchirp/ChirpCommon.hpp"

#include <athena/IStreamReader.hpp>
#include <athena/IStreamWriter.hpp>

namespace chirp::math {
class ChirpAabb;
class ChirpMatrix3x4;
class ChirpTransform;
class ChirpVector3;
class ChirpVector4;
class ChirpQuaternion;
} // namespace chirp::math

namespace chirp::binary {
class SectionReader : public athena::io::IStreamReader {
public:
  SectionReader(athena::io::IStreamReader& inStream, u64 start, u64 end)
  : m_inStream(inStream), m_sectionStart(start), m_sectionEnd(end) {
    setEndian(inStream.endian());
  }

  u64 position() const override { return m_inStream.position(); }
  u64 length() const override { return m_sectionEnd - m_sectionStart; }
  void seek(s64 offset, athena::SeekOrigin origin = athena::SeekOrigin::Current) override {
    const s64 base = origin == athena::SeekOrigin::Begin ? 0
                     : origin == athena::SeekOrigin::End ? static_cast< s64 >(m_sectionEnd)
                                                         : static_cast< s64 >(position());
    if (offset < static_cast< s64 >(m_sectionStart) - base ||
        offset > static_cast< s64 >(m_sectionEnd) - base) {
      setError();
      return;
    }
    m_inStream.seek(base + offset, athena::SeekOrigin::Begin);
    if (m_inStream.hasError()) {
      setError();
    }
  }
  u64 readUBytesToBuf(void* buffer, u64 count) override {
    if (position() < m_sectionStart || position() > m_sectionEnd ||
        count > m_sectionEnd - position()) {
      setError();
      return 0;
    }
    const u64 read = m_inStream.readUBytesToBuf(buffer, count);
    if (read != count || m_inStream.hasError()) {
      setError();
    }
    return read;
  }

  math::ChirpMatrix3x4 readMatrix3x4();

private:
  athena::io::IStreamReader& m_inStream;
  u64 m_sectionStart;
  u64 m_sectionEnd;
};

class SectionWriter : public athena::io::IStreamWriter {
public:
  SectionWriter(athena::io::IStreamWriter& outStream, u64 start)
  : m_outStream(outStream), m_sectionStart(start) {
    setEndian(outStream.endian());
  }

  u64 position() const override { return m_outStream.position(); }
  u64 length() const override { return m_outStream.length(); }
  u64 sectionLength() const { return length() - m_sectionStart; }
  void seek(s64 offset, athena::SeekOrigin origin = athena::SeekOrigin::Current) override {
    const s64 base = origin == athena::SeekOrigin::Begin ? m_sectionStart
                     : origin == athena::SeekOrigin::End ? static_cast< s64 >(length())
                                                         : static_cast< s64 >(position());
    if (offset < static_cast< s64 >(m_sectionStart) - base ||
        offset > static_cast< s64 >(length()) - base) {
      setError();
      return;
    }
    m_outStream.seek(base + offset, athena::SeekOrigin::Begin);
    if (m_outStream.hasError()) {
      setError();
    }
  }

  void writeUBytes(const uint8_t* data, uint64_t length) override {
    if (length == 0) {
      return;
    }
    m_outStream.writeUBytes(data, length);
    if (m_outStream.hasError()) {
      setError();
    }
  }

  void writeFourCC(const FourCC& tag) {
    writeUBytes(reinterpret_cast< const u8* >(tag.getChars()), 4);
  }

  void writeAlign4() { writeZeroTo(ROUND_UP_4(position())); }
  void writeAlign8() { writeZeroTo(ROUND_UP_8(position())); }
  void writeAlign16() { writeZeroTo(ROUND_UP_16(position())); }

  void writeOffset(s64 pos) {
    seek(pos, athena::SeekOrigin::Begin);
    writeUint32(static_cast< u32 >(sectionLength()));
    seek(0, athena::SeekOrigin::End);
  }

  void writeSectionSize() {
    seek(0x08, athena::SeekOrigin::Begin);
    writeUint32(static_cast< u32 >(sectionLength()));
    seek(0, athena::SeekOrigin::End);
  }

  void writeVector3(const math::ChirpVector3& vec3);
  void writeVector4(const math::ChirpVector4& vec4);
  void writeQuaternion(const math::ChirpQuaternion& quat);
  void writeTransform(const math::ChirpTransform& transform);
  void writeAabb(const math::ChirpAabb& aabb);

private:
  athena::io::IStreamWriter& m_outStream;
  u64 m_sectionStart;
};

class ChirpBinarySection {
public:
  virtual ~ChirpBinarySection() = default;
  ChirpBinarySection() = default;
  ChirpBinarySection(u32 size, u32 elementCount, u16 versionMajor, u16 versionMinor)
  : m_versionMajor(versionMajor)
  , m_versionMinor(versionMinor)
  , m_size(size)
  , m_elementCount(elementCount) {}
  ChirpBinarySection(u64 offset, u32 size, u32 elementCount, u16 versionMajor, u16 versionMinor)
  : m_versionMajor(versionMajor)
  , m_versionMinor(versionMinor)
  , m_offset(offset)
  , m_size(size)
  , m_elementCount(elementCount) {}

  virtual bool Import(SectionReader& inStream) = 0;
  virtual bool Export(SectionWriter& outStream) = 0;

  void SetVersion(u16 major, u16 minor) {
    m_versionMajor = major;
    m_versionMinor = minor;
  }
  u16 GetMajorVersion() const { return m_versionMajor; }
  u16 GetMinorVersion() const { return m_versionMinor; }
  std::string GetVersionString() const {
    return std::format("{}.{}", m_versionMajor, m_versionMinor);
  }
  u32 GetSize() const { return m_size; }
  u32 GetElementCount() const { return m_elementCount; }

protected:
  virtual s64 SeekToChunk(SectionReader& sectionReader, u8 chunkId, u32 dataOffset = 0) = 0;

  u16 m_versionMajor{0};
  u16 m_versionMinor{0};

  u64 m_offset{0};
  u32 m_size{0};
  u32 m_elementCount{0};
};

} // namespace chirp::binary
