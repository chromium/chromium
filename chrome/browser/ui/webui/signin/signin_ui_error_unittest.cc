// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/signin/signin_ui_error.h"

#include "base/debug/dump_without_crashing.h"
#include "chrome/grit/generated_resources.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/net_errors.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace {

class SigninUIErrorTest : public testing::Test {
 public:
  SigninUIErrorTest() {
    ResetDumpCount();
    base::debug::SetDumpWithoutCrashingFunction(&SigninUIErrorTest::RecordDump);
  }

  ~SigninUIErrorTest() override {
    base::debug::SetDumpWithoutCrashingFunction(nullptr);
    base::debug::ResetDumpWithoutCrashingThrottlingForTesting();
  }

 protected:
  static int dump_count() { return dump_count_; }

  static void ResetDumpCount() {
    dump_count_ = 0;
    base::debug::ResetDumpWithoutCrashingThrottlingForTesting();
  }

 private:
  static void RecordDump() { ++dump_count_; }

  static int dump_count_;
};

int SigninUIErrorTest::dump_count_ = 0;

TEST_F(SigninUIErrorTest, FromGoogleServiceAuthError) {
  static constexpr char kTestEmail[] = "test@example.com";

  // Reachable DICE token exchange error states use localized messages without
  // triggering `DumpWithoutCrashing()`.
  {
    SigninUIError error = SigninUIError::FromGoogleServiceAuthError(
        kTestEmail, GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
                        GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                            CREDENTIALS_REJECTED_BY_SERVER));
    EXPECT_EQ(error.type(), SigninUIError::Type::kFromGoogleServiceAuthError);
    EXPECT_EQ(error.email(), u"test@example.com");
    EXPECT_EQ(error.message(),
              l10n_util::GetStringUTF16(
                  IDS_SIGNIN_ERROR_INVALID_CREDENTIALS_REJECTED_BY_SERVER));
    EXPECT_EQ(error.message(),
              u"Invalid credentials (credentials rejected by server).");
    EXPECT_EQ(dump_count(), 0);
  }

  {
    SigninUIError error = SigninUIError::FromGoogleServiceAuthError(
        kTestEmail, GoogleServiceAuthError::FromConnectionError(
                        net::ERR_INTERNET_DISCONNECTED));
    EXPECT_EQ(error.type(), SigninUIError::Type::kFromGoogleServiceAuthError);
    EXPECT_EQ(error.message(),
              l10n_util::GetStringFUTF16(IDS_SIGNIN_ERROR_CONNECTION_FAILED,
                                         u"-106"));
    EXPECT_EQ(error.message(), u"Connection failed (-106).");
    EXPECT_EQ(dump_count(), 0);
  }

  {
    SigninUIError error = SigninUIError::FromGoogleServiceAuthError(
        kTestEmail, GoogleServiceAuthError::FromServiceUnavailable(""));
    EXPECT_EQ(error.type(), SigninUIError::Type::kFromGoogleServiceAuthError);
    EXPECT_EQ(error.message(),
              l10n_util::GetStringUTF16(IDS_SIGNIN_ERROR_SERVICE_UNAVAILABLE));
    EXPECT_EQ(error.message(), u"Service unavailable; try again later.");
    EXPECT_EQ(dump_count(), 0);
  }

  {
    SigninUIError error = SigninUIError::FromGoogleServiceAuthError(
        kTestEmail, GoogleServiceAuthError::CreateRequestCanceled());
    EXPECT_EQ(error.type(), SigninUIError::Type::kFromGoogleServiceAuthError);
    EXPECT_EQ(error.message(),
              l10n_util::GetStringUTF16(IDS_SIGNIN_ERROR_REQUEST_CANCELED));
    EXPECT_EQ(error.message(), u"Request canceled.");
    EXPECT_EQ(dump_count(), 0);
  }

  // Unreachable states and non-empty service-unavailable messages trigger
  // `DumpWithoutCrashing()` and fall back to
  // `GoogleServiceAuthError::ToString()`.
  {
    ResetDumpCount();
    SigninUIError error = SigninUIError::FromGoogleServiceAuthError(
        kTestEmail,
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
            GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
    EXPECT_EQ(error.message(), u"Invalid credentials (unknown).");
    EXPECT_EQ(dump_count(), 1);
  }

  {
    ResetDumpCount();
    SigninUIError error = SigninUIError::FromGoogleServiceAuthError(
        kTestEmail,
        GoogleServiceAuthError::FromServiceUnavailable("custom error"));
    EXPECT_EQ(error.message(),
              u"Service unavailable; try again later (custom error).");
    EXPECT_EQ(dump_count(), 1);
  }

  {
    ResetDumpCount();
    SigninUIError error = SigninUIError::FromGoogleServiceAuthError(
        kTestEmail, GoogleServiceAuthError::FromServiceError("SomeError"));
    EXPECT_EQ(error.message(), u"Service responded with error: 'SomeError'");
    EXPECT_EQ(dump_count(), 1);
  }
}

}  // namespace
