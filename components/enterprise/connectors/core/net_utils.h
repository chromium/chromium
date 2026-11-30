// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_CONNECTORS_CORE_NET_UTILS_H_
#define COMPONENTS_ENTERPRISE_CONNECTORS_CORE_NET_UTILS_H_

#include <string>
#include <vector>

namespace enterprise_connectors {

// Returns a list of the local IPv4 and IPv6 addresses of the device.
std::vector<std::string> GetLocalIpAddresses();

}  // namespace enterprise_connectors

#endif  // COMPONENTS_ENTERPRISE_CONNECTORS_CORE_NET_UTILS_H_
