#pragma once

#include "libchirp/ChirpCommon.hpp"
#include "libchirp/ChirpKeyValue.hpp"
#include <athena/Global.hpp>

namespace chirp::binary {
class ChirpBinaryIOOptions {
public:
  ChirpBinaryIOOptions() {}

  athena::Endian GetEndianness(athena::Endian fallback) const {
    return Find< athena::Endian >("gx_endianness").value_or(fallback);
  }
  void SetEndianness(athena::Endian order) { Set("gx_endianness", order); }

  template < typename T >
  std::optional< T > Find(const std::string& key) const {
    auto itr = m_options.find(key);
    return itr != m_options.end() ? itr->second.Get< T >() : std::nullopt;
  }

  template < typename T >
  T Get(const std::string& key) const {
    return Find< T >(key).value_or(T{});
  }

  template < typename T >
  void Set(const std::string& key, const T& value) {
    m_options.emplace(key, key);
    m_options[key].Set< T >(value);
  }

private:
  ChirpKeyValueTuple m_options;
};
} // namespace chirp::binary
