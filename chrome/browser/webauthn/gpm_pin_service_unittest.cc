// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm_pin_service.h"

#include <memory>
#include <optional>

#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/webauthn/gpm/gpm_pin.h"
#include "chrome/browser/webauthn/gpm_pin_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "content/public/test/browser_task_environment.h"
#include "crypto/process_bound_string.h"
#include "device/fido/public/features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace webauthn {
namespace {

class GpmPinServiceTest : public testing::Test {
 protected:
  base::test::ScopedFeatureList feature_list_{
      device::kWebAuthnLocalGpmPasskeys};
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

TEST_F(GpmPinServiceTest, NullWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(device::kWebAuthnLocalGpmPasskeys);
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(&profile_));
}

TEST_F(GpmPinServiceTest, NullForOffTheRecordProfile) {
  ASSERT_TRUE(GpmPinServiceFactory::GetForProfile(&profile_));
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(
      profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true)));
}

TEST_F(GpmPinServiceTest, NullForGuestProfile) {
  TestingProfile::Builder builder;
  builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest = builder.Build();
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(guest.get()));
}

TEST_F(GpmPinServiceTest, DoesPinExistResolvesTrueAsynchronously) {
  GpmPinService* service = GpmPinServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<std::optional<bool>> future;
  service->DoesPinExist(CoreAccountInfo(), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Take(), true);
}

TEST_F(GpmPinServiceTest, SetPinResolvesTrueAsynchronously) {
  GpmPinService* service = GpmPinServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<bool> future;
  service->SetPin(CoreAccountInfo(),
                  GpmPin(crypto::ProcessBoundString("123456")),
                  future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_TRUE(future.Take());
}

}  // namespace
}  // namespace webauthn
