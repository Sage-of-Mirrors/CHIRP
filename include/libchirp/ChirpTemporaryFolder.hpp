#pragma once

#include <filesystem>

namespace chirp {

// Owns a unique working directory under root and removes its contents on destruction.
class ChirpTemporaryFolder {
public:
  explicit ChirpTemporaryFolder(const std::filesystem::path& root);
  ~ChirpTemporaryFolder();

  ChirpTemporaryFolder(const ChirpTemporaryFolder&) = delete;
  ChirpTemporaryFolder& operator=(const ChirpTemporaryFolder&) = delete;

  const std::filesystem::path& GetPath() const { return m_path; }

private:
  std::filesystem::path m_path;
};

} // namespace chirp
