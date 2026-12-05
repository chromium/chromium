// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "components/openscreen_platform/net_udp_socket.h"

// Open Screen expects the embedder to provide a link-time implementation of
// UdpSocket::Create. This file provides the //net-backed factory for the
// mutually exclusive `:openscreen_platform_using_net_sockets` target, kept
// separate from `net_udp_socket.cc` so unit tests can link both
// `:openscreen_platform` and `:net_udp_socket` without duplicate symbols.
namespace openscreen {

// static
ErrorOr<std::unique_ptr<UdpSocket>> UdpSocket::Create(
    TaskRunner& task_runner,
    Client* client,
    const IPEndpoint& local_endpoint) {
  return ErrorOr<std::unique_ptr<UdpSocket>>(
      std::make_unique<openscreen_platform::NetUdpSocket>(client,
                                                          local_endpoint));
}

}  // namespace openscreen
