// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/support_tool/support_packet_metadata.h"

#include <optional>
#include <set>
#include <string>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "components/feedback/redaction_tool/pii_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using ::testing::HasSubstr;
using ::testing::Not;

class SupportPacketMetadataTest : public ::testing::Test {
 public:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

 protected:
  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
};

TEST_F(SupportPacketMetadataTest, WritesFormattedMetadataAndRedactsEmail) {
  const std::string description_with_nul("before\0after", 12);
  SupportPacketMetadata metadata("case-123", "user@example.com",
                                 description_with_nul, "packet-guid");

  base::test::TestFuture<void> redacted_future;
  const base::FilePath redacted_dir =
      temp_dir_.GetPath().AppendASCII("redacted");
  ASSERT_TRUE(base::CreateDirectory(redacted_dir));
  metadata.WriteMetadataFile(redacted_dir, /*pii_to_keep=*/{},
                             redacted_future.GetCallback());
  ASSERT_TRUE(redacted_future.Wait());

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(redacted_dir.AppendASCII("metadata.txt"),
                                     &contents));
  EXPECT_THAT(contents, HasSubstr("Support Case ID:\ncase-123\n"));
  EXPECT_THAT(contents, HasSubstr("Support Packet ID:\npacket-guid\n"));
  EXPECT_THAT(contents, HasSubstr("Email Address:\n<REDACTED>\n"));
  EXPECT_THAT(contents, Not(HasSubstr("user@example.com")));
  // Embedded NUL bytes must not truncate metadata fields.
  EXPECT_THAT(contents, HasSubstr(std::string("Issue Description:\n") +
                                  description_with_nul + "\n"));

  // Keeping email PII writes the unredacted email address.
  base::test::TestFuture<void> kept_future;
  const base::FilePath kept_dir = temp_dir_.GetPath().AppendASCII("kept");
  ASSERT_TRUE(base::CreateDirectory(kept_dir));
  metadata.WriteMetadataFile(kept_dir, {redaction::PIIType::kEmail},
                             kept_future.GetCallback());
  ASSERT_TRUE(kept_future.Wait());

  std::string kept_contents;
  ASSERT_TRUE(base::ReadFileToString(kept_dir.AppendASCII("metadata.txt"),
                                     &kept_contents));
  EXPECT_THAT(kept_contents, HasSubstr("Email Address:\nuser@example.com\n"));
}

TEST_F(SupportPacketMetadataTest, HandlesOmittedOptionalEmail) {
  SupportPacketMetadata metadata("case-456", /*email_address=*/"", "desc",
                                 "guid-2");
  base::test::TestFuture<void> future;
  metadata.WriteMetadataFile(temp_dir_.GetPath(), {redaction::PIIType::kEmail},
                             future.GetCallback());
  ASSERT_TRUE(future.Wait());

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(
      temp_dir_.GetPath().AppendASCII("metadata.txt"), &contents));
  EXPECT_THAT(contents, HasSubstr("Email Address:\n\n"));
}

TEST_F(SupportPacketMetadataTest, RefusesExistingMetadataFile) {
  const base::FilePath metadata_path =
      temp_dir_.GetPath().AppendASCII("metadata.txt");
  ASSERT_TRUE(base::WriteFile(metadata_path, "EXISTING-METADATA"));

  SupportPacketMetadata metadata("case-123", "user@example.com", "desc",
                                 "guid");
  base::test::TestFuture<void> future;
  metadata.WriteMetadataFile(temp_dir_.GetPath(), /*pii_to_keep=*/{},
                             future.GetCallback());
  ASSERT_TRUE(future.Wait());

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(metadata_path, &contents));
  EXPECT_EQ(contents, "EXISTING-METADATA");
}

#if BUILDFLAG(IS_POSIX)
TEST_F(SupportPacketMetadataTest, RefusesSymlinkMetadataFile) {
  const base::FilePath victim = temp_dir_.GetPath().AppendASCII("victim.txt");
  ASSERT_TRUE(base::WriteFile(victim, "ORIGINAL-VICTIM"));

  const base::FilePath output_dir = temp_dir_.GetPath().AppendASCII("out");
  ASSERT_TRUE(base::CreateDirectory(output_dir));
  const base::FilePath link = output_dir.AppendASCII("metadata.txt");
  ASSERT_TRUE(base::CreateSymbolicLink(victim, link));

  SupportPacketMetadata metadata("case-123", "user@example.com", "desc",
                                 "guid");
  base::test::TestFuture<void> future;
  metadata.WriteMetadataFile(output_dir, /*pii_to_keep=*/{},
                             future.GetCallback());
  ASSERT_TRUE(future.Wait());

  std::string victim_contents;
  ASSERT_TRUE(base::ReadFileToString(victim, &victim_contents));
  EXPECT_EQ(victim_contents, "ORIGINAL-VICTIM");
  EXPECT_TRUE(base::IsLink(link));
}
#endif  // BUILDFLAG(IS_POSIX)

}  // namespace
