#include "libchirp/ChirpTemporaryFolder.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;

int main(int argc, char** argv) {
  if (argc != 2)
    return 1;
  try {
    const chirp::ChirpTemporaryFolder workspace(argv[1]);
    const auto root = workspace.GetPath() / "custom-root";
    fs::path removed;
    {
      const chirp::ChirpTemporaryFolder first(root);
      removed = first.GetPath();
      if (removed.parent_path() != root || !fs::is_directory(removed))
        throw std::runtime_error("temporary folder created outside the requested root");
      std::ofstream(removed / "existing").put('x');
      fs::path failed;
      try {
        const chirp::ChirpTemporaryFolder second(root);
        failed = second.GetPath();
        if (failed == removed)
          throw std::runtime_error("temporary folders share a path");
        fs::create_directories(failed / "nested");
        std::ofstream out;
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(failed / "nested");
        throw std::runtime_error("writing to a directory unexpectedly succeeded");
      } catch (const std::ios_base::failure&) {
      }
      if (fs::exists(failed) || !fs::is_regular_file(removed / "existing"))
        throw std::runtime_error("temporary folder cleanup affected the wrong files");
    }
    if (fs::exists(removed) || !fs::is_empty(root))
      throw std::runtime_error("temporary folder survived its owner");
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
