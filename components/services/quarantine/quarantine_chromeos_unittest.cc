// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/services/quarantine/quarantine.h"

#include <optional>
#include <string>

#include "base/files/file_path.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chromeos/dbus/dlp/dlp_client.h"
#include "chromeos/dbus/dlp/dlp_service.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace quarantine {
namespace {

using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Property;

constexpr char kFilePath[] = "/home/chronos/user/MyFiles/Downloads/report.pdf";

class QuarantineChromeOSTest : public testing::Test {
 public:
  void SetUp() override { chromeos::DlpClient::InitializeFake(); }

  void TearDown() override { chromeos::DlpClient::Shutdown(); }

 private:
  base::test::TaskEnvironment task_environment_;
};

TEST_F(QuarantineChromeOSTest, StripsCredentialsFromSourceAndReferrerUrls) {
  base::MockRepeatingCallback<void(const dlp::AddFilesRequest,
                                   chromeos::DlpClient::AddFilesCallback)>
      add_files_cb;
  EXPECT_CALL(
      add_files_cb,
      Run(Property(&dlp::AddFilesRequest::add_file_requests,
                   ElementsAre(AllOf(
                       Property(&dlp::AddFileRequest::file_path, kFilePath),
                       Property(&dlp::AddFileRequest::source_url,
                                "https://example.com/path/report.pdf?q=1#frag"),
                       Property(&dlp::AddFileRequest::referrer_url,
                                "https://referrer.example.com/page")))),
          _))
      .WillOnce(base::test::RunOnceCallback<1>(
          dlp::AddFilesResponse::default_instance()));
  chromeos::DlpClient::Get()->GetTestInterface()->SetAddFilesMock(
      add_files_cb.Get());

  base::test::TestFuture<QuarantineFileResult> future;
  QuarantineFile(
      base::FilePath(kFilePath),
      GURL("https://alice:secret@example.com/path/report.pdf?q=1#frag"),
      GURL("https://refuser:refpass@referrer.example.com/page"),
      /*request_initiator=*/std::nullopt, /*client_guid=*/std::string(),
      future.GetCallback());
  EXPECT_EQ(future.Get(), QuarantineFileResult::OK);
}

TEST_F(QuarantineChromeOSTest, UnwrapsBlobUrlAndStripsCredentials) {
  base::MockRepeatingCallback<void(const dlp::AddFilesRequest,
                                   chromeos::DlpClient::AddFilesCallback)>
      add_files_cb;
  EXPECT_CALL(
      add_files_cb,
      Run(Property(&dlp::AddFilesRequest::add_file_requests,
                   ElementsAre(AllOf(
                       Property(&dlp::AddFileRequest::source_url,
                                "https://example.com/"),
                       Property(&dlp::AddFileRequest::referrer_url, "")))),
          _))
      .WillOnce(base::test::RunOnceCallback<1>(
          dlp::AddFilesResponse::default_instance()));
  chromeos::DlpClient::Get()->GetTestInterface()->SetAddFilesMock(
      add_files_cb.Get());

  base::test::TestFuture<QuarantineFileResult> future;
  QuarantineFile(base::FilePath(kFilePath),
                 GURL("blob:https://alice:secret@example.com/uuid"), GURL(),
                 /*request_initiator=*/std::nullopt,
                 /*client_guid=*/std::string(), future.GetCallback());
  EXPECT_EQ(future.Get(), QuarantineFileResult::OK);
}

TEST_F(QuarantineChromeOSTest, UnwrapsFileSystemUrlAndStripsCredentials) {
  base::MockRepeatingCallback<void(const dlp::AddFilesRequest,
                                   chromeos::DlpClient::AddFilesCallback)>
      add_files_cb;
  EXPECT_CALL(
      add_files_cb,
      Run(Property(&dlp::AddFilesRequest::add_file_requests,
                   ElementsAre(Property(&dlp::AddFileRequest::source_url,
                                        "https://example.com/"))),
          _))
      .WillOnce(base::test::RunOnceCallback<1>(
          dlp::AddFilesResponse::default_instance()));
  chromeos::DlpClient::Get()->GetTestInterface()->SetAddFilesMock(
      add_files_cb.Get());

  base::test::TestFuture<QuarantineFileResult> future;
  QuarantineFile(
      base::FilePath(kFilePath),
      GURL("filesystem:https://alice:secret@example.com/temporary/file"),
      GURL(), /*request_initiator=*/std::nullopt, /*client_guid=*/std::string(),
      future.GetCallback());
  EXPECT_EQ(future.Get(), QuarantineFileResult::OK);
}

TEST_F(QuarantineChromeOSTest, DataUrlYieldsEmptySourceUrl) {
  base::MockRepeatingCallback<void(const dlp::AddFilesRequest,
                                   chromeos::DlpClient::AddFilesCallback)>
      add_files_cb;
  EXPECT_CALL(
      add_files_cb,
      Run(Property(&dlp::AddFilesRequest::add_file_requests,
                   ElementsAre(Property(&dlp::AddFileRequest::source_url, ""))),
          _))
      .WillOnce(base::test::RunOnceCallback<1>(
          dlp::AddFilesResponse::default_instance()));
  chromeos::DlpClient::Get()->GetTestInterface()->SetAddFilesMock(
      add_files_cb.Get());

  base::test::TestFuture<QuarantineFileResult> future;
  QuarantineFile(base::FilePath(kFilePath), GURL("data:text/plain,hello"),
                 GURL(), /*request_initiator=*/std::nullopt,
                 /*client_guid=*/std::string(), future.GetCallback());
  EXPECT_EQ(future.Get(), QuarantineFileResult::OK);
}

}  // namespace
}  // namespace quarantine
