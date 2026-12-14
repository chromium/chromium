// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/proto/network_traversal_service.h"

namespace remoting::internal {

StunServerStruct::StunServerStruct() = default;
StunServerStruct::~StunServerStruct() = default;
StunServerStruct::StunServerStruct(const StunServerStruct&) = default;
StunServerStruct::StunServerStruct(StunServerStruct&&) noexcept = default;
StunServerStruct& StunServerStruct::operator=(const StunServerStruct&) =
    default;
StunServerStruct& StunServerStruct::operator=(StunServerStruct&&) noexcept =
    default;

TurnServerStruct::TurnServerStruct() = default;
TurnServerStruct::~TurnServerStruct() = default;
TurnServerStruct::TurnServerStruct(const TurnServerStruct&) = default;
TurnServerStruct::TurnServerStruct(TurnServerStruct&&) noexcept = default;
TurnServerStruct& TurnServerStruct::operator=(const TurnServerStruct&) =
    default;
TurnServerStruct& TurnServerStruct::operator=(TurnServerStruct&&) noexcept =
    default;

GenerateIceConfigResponseStruct::GenerateIceConfigResponseStruct() = default;
GenerateIceConfigResponseStruct::~GenerateIceConfigResponseStruct() = default;
GenerateIceConfigResponseStruct::GenerateIceConfigResponseStruct(
    const GenerateIceConfigResponseStruct&) = default;
GenerateIceConfigResponseStruct::GenerateIceConfigResponseStruct(
    GenerateIceConfigResponseStruct&&) noexcept = default;
GenerateIceConfigResponseStruct& GenerateIceConfigResponseStruct::operator=(
    const GenerateIceConfigResponseStruct&) = default;
GenerateIceConfigResponseStruct& GenerateIceConfigResponseStruct::operator=(
    GenerateIceConfigResponseStruct&&) noexcept = default;

}  // namespace remoting::internal
