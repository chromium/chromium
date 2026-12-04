// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_WEBSOCKETS_WEBSOCKET_EXTENSION_PARSER_FFI_H_
#define NET_WEBSOCKETS_WEBSOCKET_EXTENSION_PARSER_FFI_H_

#include <string_view>
#include <vector>

#include "base/compiler_specific.h"
#include "base/memory/stack_allocated.h"

namespace net {
class WebSocketExtension;
}  // namespace net

namespace net::websocket_extension_parser_rust {

// Complete wrapper around `std::vector<WebSocketExtension>&` so it can cross
// `cpp_api_from_rust` (`parse_websocket_extensions`) with lifetime tracking
// while avoiding pulling `!Unpin` `WebSocketExtension` into Crubit bindings.
class Extensions final {
  STACK_ALLOCATED();

 public:
  explicit Extensions(
      std::vector<WebSocketExtension>& extensions LIFETIME_BOUND)
      : extensions_(extensions) {}

  void AddExtension(std::string_view name);
  void AddParameter(std::string_view name);
  void AddParameterWithValue(std::string_view name, std::string_view value);

 private:
  std::vector<WebSocketExtension>& extensions_;
};

}  // namespace net::websocket_extension_parser_rust

#endif  // NET_WEBSOCKETS_WEBSOCKET_EXTENSION_PARSER_FFI_H_
