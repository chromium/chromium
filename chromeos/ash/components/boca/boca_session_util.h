// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_BOCA_BOCA_SESSION_UTIL_H_
#define CHROMEOS_ASH_COMPONENTS_BOCA_BOCA_SESSION_UTIL_H_

#include <cstddef>
#include <string>
#include <string_view>

#include "chromeos/ash/components/boca/proto/session.pb.h"

namespace ash::boca {

// Maximum number of Unicode code points preserved in a sanitized receiver name.
inline constexpr size_t kMaxReceiverNameLength = 64;

// Maximum number of bytes of a receiver name that `SanitizeReceiverName()`
// reads. Neither the app nor sync limits the length of a name.
inline constexpr size_t kMaxRawReceiverNameBytes = 64 * 1024;

// Sanitizes a user-supplied or synced kiosk receiver display name for safe
// storage and notification display. Reads at most `kMaxRawReceiverNameBytes`
// bytes, drops invalid UTF-8/characters and Unicode format characters (Cf,
// including BiDi overrides/isolates/marks), collapses control/line-separator/
// whitespace runs into single ASCII spaces, trims leading/trailing whitespace,
// and truncates to `kMaxReceiverNameLength` code points.
std::string SanitizeReceiverName(std::string_view receiver_name);

::boca::SessionConfig GetSessionConfigSafe(::boca::Session* session);

google::protobuf::RepeatedPtrField<::boca::UserIdentity> GetStudentGroupsSafe(
    ::boca::Session* session);

std::string GetStudentGroupIdSafe(::boca::Session* session);

::boca::Roster GetRosterSafe(::boca::Session* session);

}  // namespace ash::boca

#endif  // CHROMEOS_ASH_COMPONENTS_BOCA_BOCA_SESSION_UTIL_H_
