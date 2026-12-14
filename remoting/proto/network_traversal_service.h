// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_PROTO_NETWORK_TRAVERSAL_SERVICE_H_
#define REMOTING_PROTO_NETWORK_TRAVERSAL_SERVICE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/time/time.h"

// This file defines structs for the NetworkTraversalService. For official
// builds, these structs are populated by code in //remoting/internal. For
// unofficial builds, they are populated by code in internal_stubs.h.
namespace remoting::internal {

struct StunServerStruct {
  StunServerStruct();
  ~StunServerStruct();
  StunServerStruct(const StunServerStruct&);
  StunServerStruct(StunServerStruct&&) noexcept;
  StunServerStruct& operator=(const StunServerStruct&);
  StunServerStruct& operator=(StunServerStruct&&) noexcept;
  friend bool operator==(const StunServerStruct&,
                         const StunServerStruct&) = default;

  std::vector<std::string> urls;
};

struct TurnServerStruct {
  TurnServerStruct();
  ~TurnServerStruct();
  TurnServerStruct(const TurnServerStruct&);
  TurnServerStruct(TurnServerStruct&&) noexcept;
  TurnServerStruct& operator=(const TurnServerStruct&);
  TurnServerStruct& operator=(TurnServerStruct&&) noexcept;
  friend bool operator==(const TurnServerStruct&,
                         const TurnServerStruct&) = default;

  std::vector<std::string> urls;
  std::string username;
  std::string credential;
  std::optional<int64_t> max_rate_kbps;
};

struct GenerateIceConfigResponseStruct {
  GenerateIceConfigResponseStruct();
  ~GenerateIceConfigResponseStruct();
  GenerateIceConfigResponseStruct(const GenerateIceConfigResponseStruct&);
  GenerateIceConfigResponseStruct(GenerateIceConfigResponseStruct&&) noexcept;
  GenerateIceConfigResponseStruct& operator=(
      const GenerateIceConfigResponseStruct&);
  GenerateIceConfigResponseStruct& operator=(
      GenerateIceConfigResponseStruct&&) noexcept;
  friend bool operator==(const GenerateIceConfigResponseStruct&,
                         const GenerateIceConfigResponseStruct&) = default;

  base::TimeDelta lifetime_duration;
  std::vector<StunServerStruct> stun_servers;
  std::vector<TurnServerStruct> turn_servers;
};

}  // namespace remoting::internal

#endif  // REMOTING_PROTO_NETWORK_TRAVERSAL_SERVICE_H_
