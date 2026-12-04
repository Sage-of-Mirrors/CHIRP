#include "libchirp/ChirpTemporaryFolder.hpp"

#include <cstdint>
#include <random>
#include <string>

namespace chirp {

ChirpTemporaryFolder::ChirpTemporaryFolder(const std::filesystem::path& root) {
  const auto parent =
      root.empty() ? std::filesystem::current_path() : std::filesystem::absolute(root);
  std::filesystem::create_directories(parent);

  std::random_device random;
  auto id = std::uniform_int_distribution< std::uint64_t >{}(random);
  for (;; ++id) {
    m_path = parent / (".chirp-" + std::to_string(id));
    std::error_code error;
    if (std::filesystem::create_directory(m_path, error))
      return;
    if (error && error != std::errc::file_exists)
      throw std::filesystem::filesystem_error("cannot create temporary folder", m_path, error);
  }
}

ChirpTemporaryFolder::~ChirpTemporaryFolder() {
  std::error_code error;
  std::filesystem::remove_all(m_path, error);
}

} // namespace chirp
