// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/android/android_sms_otp_backend_factory.h"

#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class AndroidSmsOtpBackendFactoryTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(AndroidSmsOtpBackendFactoryTest, CreatesServiceForRegularProfile) {
  TestingProfile profile;
  EXPECT_NE(nullptr, AndroidSmsOtpBackendFactory::GetForProfile(&profile));
}

TEST_F(AndroidSmsOtpBackendFactoryTest, ReturnsNullptrForIncognitoProfile) {
  TestingProfile profile;
  Profile* otr_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(nullptr, AndroidSmsOtpBackendFactory::GetForProfile(otr_profile));
}

}  // namespace
