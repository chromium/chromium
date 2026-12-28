// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/boca/boca_session_util.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "base/strings/utf_string_conversion_utils.h"
#include "base/third_party/icu/icu_utf.h"
#include "chromeos/ash/components/boca/proto/session.pb.h"
#include "chromeos/ash/components/boca/session_api/constants.h"
#include "third_party/icu/source/common/unicode/uchar.h"

namespace ash::boca {

std::string SanitizeReceiverName(std::string_view receiver_name) {
  receiver_name = receiver_name.substr(0, kMaxRawReceiverNameBytes);
  std::string cleaned;
  cleaned.reserve(std::min(receiver_name.size(), kMaxReceiverNameLength));
  size_t code_point_count = 0;
  bool pending_space = false;

  for (size_t i = 0;
       i < receiver_name.size() && code_point_count < kMaxReceiverNameLength;
       ++i) {
    base_icu::UChar32 cp = 0;
    if (!base::ReadUnicodeCharacter(receiver_name, &i, &cp) ||
        !base::IsValidCharacter(cp)) {
      continue;
    }
    const int8_t category = u_charType(cp);
    if (category == U_FORMAT_CHAR) {
      continue;
    }
    if (category == U_CONTROL_CHAR || category == U_LINE_SEPARATOR ||
        category == U_PARAGRAPH_SEPARATOR || u_isUWhiteSpace(cp)) {
      // A space only fits if another character can follow it.
      if (code_point_count + 1 >= kMaxReceiverNameLength) {
        break;
      }
      if (!cleaned.empty()) {
        pending_space = true;
      }
      continue;
    }
    if (pending_space) {
      cleaned.push_back(' ');
      ++code_point_count;
      pending_space = false;
    }
    base::WriteUnicodeCharacter(cp, &cleaned);
    ++code_point_count;
  }

  return cleaned;
}

::boca::SessionConfig GetSessionConfigSafe(::boca::Session* session) {
  if (!session) {
    return ::boca::SessionConfig();
  }
  if (session->student_group_configs().empty()) {
    return ::boca::SessionConfig();
  }
  auto it = session->student_group_configs().find(kMainStudentGroupName);
  if (it == session->student_group_configs().end()) {
    return ::boca::SessionConfig();
  }
  return it->second;
}

google::protobuf::RepeatedPtrField<::boca::UserIdentity> GetStudentGroupsSafe(
    ::boca::Session* session) {
  if (!session || session->roster().student_groups().empty()) {
    return google::protobuf::RepeatedPtrField<::boca::UserIdentity>();
  }
  return session->roster().student_groups()[0].students();
}

std::string GetStudentGroupIdSafe(::boca::Session* session) {
  if (!session || session->roster().student_groups().empty()) {
    return "";
  }
  return session->roster().student_groups()[0].student_group_id();
}

::boca::Roster GetRosterSafe(::boca::Session* session) {
  return session ? session->roster() : ::boca::Roster();
}
}  // namespace ash::boca
