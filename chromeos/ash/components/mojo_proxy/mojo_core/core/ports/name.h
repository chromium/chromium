// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_MOJO_PROXY_MOJO_CORE_CORE_PORTS_NAME_H_
#define CHROMEOS_ASH_COMPONENTS_MOJO_PROXY_MOJO_CORE_CORE_PORTS_NAME_H_

#include <stdint.h>

#include <ostream>
#include <tuple>

#include "base/component_export.h"
#include "base/hash/hash.h"

namespace mojo_legacy {
namespace core {
namespace ports {

struct COMPONENT_EXPORT(MOJO_LEGACY_CORE_PORTS) Name {
  constexpr Name(uint64_t v1, uint64_t v2) : v1(v1), v2(v2) {}

  friend bool operator==(const Name&, const Name&) = default;

  uint64_t v1, v2;
};

inline bool operator<(const Name& a, const Name& b) {
  return std::tie(a.v1, a.v2) < std::tie(b.v1, b.v2);
}

COMPONENT_EXPORT(MOJO_LEGACY_CORE_PORTS)
std::ostream& operator<<(std::ostream& stream, const Name& name);

struct COMPONENT_EXPORT(MOJO_LEGACY_CORE_PORTS) PortName : Name {
  constexpr PortName() : Name(0, 0) {}
  constexpr PortName(uint64_t v1, uint64_t v2) : Name(v1, v2) {}
};

extern COMPONENT_EXPORT(MOJO_LEGACY_CORE_PORTS) const PortName kInvalidPortName;

struct COMPONENT_EXPORT(MOJO_LEGACY_CORE_PORTS) NodeName : Name {
  constexpr NodeName() : Name(0, 0) {}
  constexpr NodeName(uint64_t v1, uint64_t v2) : Name(v1, v2) {}
};

extern COMPONENT_EXPORT(MOJO_LEGACY_CORE_PORTS) const NodeName kInvalidNodeName;

}  // namespace ports
}  // namespace core
}  // namespace mojo_legacy

namespace std {

template <>
struct COMPONENT_EXPORT(MOJO_LEGACY_CORE_PORTS)
    hash<mojo_legacy::core::ports::PortName> {
  std::size_t operator()(const mojo_legacy::core::ports::PortName& name) const {
    return base::HashInts64(name.v1, name.v2);
  }
};

template <>
struct COMPONENT_EXPORT(MOJO_LEGACY_CORE_PORTS)
    hash<mojo_legacy::core::ports::NodeName> {
  std::size_t operator()(const mojo_legacy::core::ports::NodeName& name) const {
    return base::HashInts64(name.v1, name.v2);
  }
};

}  // namespace std

#endif  // CHROMEOS_ASH_COMPONENTS_MOJO_PROXY_MOJO_CORE_CORE_PORTS_NAME_H_
