// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/boca/boca_session_util.h"

#include <string>

#include "chromeos/ash/components/boca/proto/roster.pb.h"
#include "chromeos/ash/components/boca/session_api/constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash::boca {
namespace {

using testing::IsEmpty;

class BocaSessionUtilTest : public testing::Test {
 protected:
  BocaSessionUtilTest() = default;
};

TEST_F(BocaSessionUtilTest, TestGetSessionConfigWithNullInputShouldNotCrash) {
  ASSERT_EQ(::boca::SessionConfig().SerializeAsString(),
            GetSessionConfigSafe(nullptr).SerializeAsString());
  ::boca::Session session;
  ASSERT_EQ(::boca::SessionConfig().SerializeAsString(),
            GetSessionConfigSafe(&session).SerializeAsString());
  session.mutable_student_group_configs()->emplace("test",
                                                   ::boca::SessionConfig());
  ASSERT_EQ(::boca::SessionConfig().SerializeAsString(),
            GetSessionConfigSafe(&session).SerializeAsString());

  auto session_config = ::boca::SessionConfig();
  session_config.mutable_captions_config()->set_captions_enabled(true);
  session.mutable_student_group_configs()->emplace(kMainStudentGroupName,
                                                   session_config);

  ASSERT_EQ(session_config.SerializeAsString(),
            GetSessionConfigSafe(&session).SerializeAsString());
}

TEST_F(BocaSessionUtilTest, TestGetStudentGroupsWithNullInputShouldNotCrash) {
  ASSERT_EQ(0, GetStudentGroupsSafe(nullptr).size());

  ::boca::Session session;
  ASSERT_EQ(0, GetStudentGroupsSafe(&session).size());

  auto* student_groups =
      session.mutable_roster()->mutable_student_groups()->Add();
  student_groups->set_title("main");
  auto* student = student_groups->mutable_students()->Add();
  student->set_email("test");
  ASSERT_EQ(1, GetStudentGroupsSafe(&session).size());
}

TEST_F(BocaSessionUtilTest, TestGetStudentGroupIdWithNullInputShouldNotCrash) {
  ASSERT_THAT(GetStudentGroupsSafe(nullptr), IsEmpty());

  ::boca::Session session;
  ASSERT_THAT(GetStudentGroupIdSafe(&session), IsEmpty());

  ::boca::StudentGroup* const student_groups =
      session.mutable_roster()->mutable_student_groups()->Add();
  student_groups->set_title("main");
  student_groups->set_student_group_id("group_id");
  EXPECT_EQ("group_id", GetStudentGroupIdSafe(&session));
}

TEST_F(BocaSessionUtilTest, TestGetRosterWithNullInputShouldNotCrash) {
  ASSERT_EQ(::boca::Roster().SerializeAsString(),
            GetRosterSafe(nullptr).SerializeAsString());

  ::boca::Session session;
  session.mutable_roster()->set_roster_id("123");
  ASSERT_EQ("123", GetRosterSafe(&session).roster_id());
}

TEST_F(BocaSessionUtilTest, SanitizeReceiverNamePreservesValidText) {
  EXPECT_EQ("Classroom 101", SanitizeReceiverName("Classroom 101"));
  EXPECT_EQ("教室 101", SanitizeReceiverName("教室 101"));
  EXPECT_EQ("Café TV 😀", SanitizeReceiverName("Café TV 😀"));
}

TEST_F(BocaSessionUtilTest,
       SanitizeReceiverNameStripsFormatAndCollapsesControlAndWhitespace) {
  // Strips BiDi overrides/embeddings/isolates/marks and zero-width format
  // chars.
  EXPECT_EQ("Room101",
            SanitizeReceiverName("Room\u202e\u202d\u202a\u202b\u202c"
                                 "\u2066\u2067\u2068\u2069"
                                 "\u200e\u200f\u061c\u200b\ufeff101"));
  // Collapses ASCII/C1 control chars, line/paragraph separators, and Unicode
  // whitespace into single spaces and trims ends.
  EXPECT_EQ("Room 101",
            SanitizeReceiverName(" \t\r\nRoom\x1b\x7f\u0085\u2028\u2029\u00a0"
                                 "\u3000101\n "));
  // Drops invalid UTF-8 bytes and Unicode non-characters.
  EXPECT_EQ("Room101",
            SanitizeReceiverName(std::string("Room\xff\xfe\xef\xb7\x90"
                                             "\xef\xbf\xbf"
                                             "101",
                                             15)));
  // Inputs with only whitespace/control/format chars become empty.
  EXPECT_EQ("", SanitizeReceiverName(" \t\r\n\u202e\u200b\x07\u2028"));
}

TEST_F(BocaSessionUtilTest, SanitizeReceiverNameTruncatesByCodePoint) {
  std::string long_emoji;
  for (size_t i = 0; i < kMaxReceiverNameLength + 5; ++i) {
    long_emoji += "😀";
  }
  std::string expected_emoji;
  for (size_t i = 0; i < kMaxReceiverNameLength; ++i) {
    expected_emoji += "😀";
  }
  EXPECT_EQ(expected_emoji, SanitizeReceiverName(long_emoji));

  // Avoid leaving a trailing space right at the truncation boundary.
  std::string boundary_space(kMaxReceiverNameLength - 1, 'a');
  boundary_space += " b";
  EXPECT_EQ(std::string(kMaxReceiverNameLength - 1, 'a'),
            SanitizeReceiverName(boundary_space));

  // Only the first `kMaxRawReceiverNameBytes` bytes are read.
  std::string past_byte_limit(kMaxRawReceiverNameBytes, ' ');
  past_byte_limit += "Room";
  EXPECT_EQ("", SanitizeReceiverName(past_byte_limit));
}
}  // namespace
}  // namespace ash::boca
