// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm_pin_service.h"

#include <memory>
#include <optional>

#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/webauthn/gpm/gpm_pin.h"
#include "chrome/browser/webauthn/gpm_pin_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/trusted_vault/features.h"
#include "content/public/test/browser_task_environment.h"
#include "crypto/process_bound_string.h"
#include "device/fido/public/features.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace webauthn {
namespace {

class GpmPinServiceTest : public testing::Test {
 protected:
  base::test::ScopedFeatureList feature_list_{
      {device::kWebAuthnLocalGpmPasskeys,
       trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption}};
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(GpmPinServiceTest, NullWhenLocalGpmPasskeysDisabled) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(device::kWebAuthnLocalGpmPasskeys);
  TestingProfile profile;
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(&profile));
}

TEST_F(GpmPinServiceTest, NullWhenSharedStorageDisabled) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(
      trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption);
  TestingProfile profile;
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(&profile));
}

TEST_F(GpmPinServiceTest, NullForOffTheRecordProfile) {
  TestingProfile profile;
  ASSERT_TRUE(GpmPinServiceFactory::GetForProfile(&profile));
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true)));
}

TEST_F(GpmPinServiceTest, NullForGuestProfile) {
  TestingProfile::Builder builder;
  builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest = builder.Build();
  EXPECT_FALSE(GpmPinServiceFactory::GetForProfile(guest.get()));
}

TEST_F(GpmPinServiceTest, HasCachedPinReturnsNulloptAsPlaceholder) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  GpmPinService service(identity_env.identity_manager());

  base::test::TestFuture<std::optional<bool>> future;
  service.HasCachedPin(account, future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);

  service.Shutdown();
}

TEST_F(GpmPinServiceTest,
       HasCachedPinReturnsNulloptForInvalidNonPrimarySignedOutAndShutdown) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo primary =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  CoreAccountInfo other = primary;
  other.gaia = GaiaId("other-gaia");

  GpmPinService service(identity_env.identity_manager());

  // Empty account asynchronously reports std::nullopt.
  {
    base::test::TestFuture<std::optional<bool>> future;
    service.HasCachedPin(CoreAccountInfo(), future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }

  // Non-primary account asynchronously reports std::nullopt.
  {
    base::test::TestFuture<std::optional<bool>> future;
    service.HasCachedPin(other, future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }

  // Null IdentityManager asynchronously reports std::nullopt.
  {
    GpmPinService null_identity_service(/*identity_manager=*/nullptr);
    base::test::TestFuture<std::optional<bool>> future;
    null_identity_service.HasCachedPin(primary, future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }

  // Signed-out IdentityManager (no primary account) asynchronously reports
  // std::nullopt.
  {
    signin::IdentityTestEnvironment signed_out_env;
    GpmPinService signed_out_service(signed_out_env.identity_manager());
    base::test::TestFuture<std::optional<bool>> future;
    signed_out_service.HasCachedPin(primary, future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
    signed_out_service.Shutdown();
  }

#if !BUILDFLAG(IS_CHROMEOS)
  // Clearing the primary account asynchronously reports std::nullopt.
  identity_env.ClearPrimaryAccount();
  {
    base::test::TestFuture<std::optional<bool>> future;
    service.HasCachedPin(primary, future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }

  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  primary = identity_env.identity_manager()->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // Calling Shutdown() asynchronously reports std::nullopt.
  service.Shutdown();
  {
    base::test::TestFuture<std::optional<bool>> future;
    service.HasCachedPin(primary, future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }
}

TEST_F(GpmPinServiceTest, HasCachedPinChecksNonNullCallback) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  GpmPinService service(identity_env.identity_manager());

  EXPECT_CHECK_DEATH(
      service.HasCachedPin(account, GpmPinService::HasCachedPinCallback()));

  service.Shutdown();
}

TEST_F(GpmPinServiceTest, SetPinResolvesTrueForPrimaryAccount) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  GpmPinService service(identity_env.identity_manager());

  base::test::TestFuture<bool> future;
  service.SetPin(account, GpmPin(crypto::ProcessBoundString("123456")),
                 future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_TRUE(future.Take());

  service.Shutdown();
}

TEST_F(GpmPinServiceTest,
       SetPinReturnsFalseForInvalidInputNonPrimarySignedOutAndShutdown) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo primary =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  CoreAccountInfo other = primary;
  other.gaia = GaiaId("other-gaia");

  GpmPinService service(identity_env.identity_manager());

  // Empty PIN asynchronously reports false.
  {
    base::test::TestFuture<bool> future;
    service.SetPin(primary, GpmPin(crypto::ProcessBoundString()),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }

  // Empty account asynchronously reports false.
  {
    base::test::TestFuture<bool> future;
    service.SetPin(CoreAccountInfo(),
                   GpmPin(crypto::ProcessBoundString("123456")),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }

  // Non-primary account asynchronously reports false.
  {
    base::test::TestFuture<bool> future;
    service.SetPin(other, GpmPin(crypto::ProcessBoundString("123456")),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }

  // Null IdentityManager asynchronously reports false.
  {
    GpmPinService null_identity_service(/*identity_manager=*/nullptr);
    base::test::TestFuture<bool> future;
    null_identity_service.SetPin(primary,
                                 GpmPin(crypto::ProcessBoundString("123456")),
                                 future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }

  // Signed-out IdentityManager (no primary account) asynchronously reports
  // false.
  {
    signin::IdentityTestEnvironment signed_out_env;
    GpmPinService signed_out_service(signed_out_env.identity_manager());
    base::test::TestFuture<bool> future;
    signed_out_service.SetPin(primary,
                              GpmPin(crypto::ProcessBoundString("123456")),
                              future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
    signed_out_service.Shutdown();
  }

#if !BUILDFLAG(IS_CHROMEOS)
  // Clearing the primary account asynchronously reports false.
  identity_env.ClearPrimaryAccount();
  {
    base::test::TestFuture<bool> future;
    service.SetPin(primary, GpmPin(crypto::ProcessBoundString("123456")),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }

  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  primary = identity_env.identity_manager()->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // Calling Shutdown() asynchronously reports false.
  service.Shutdown();
  {
    base::test::TestFuture<bool> future;
    service.SetPin(primary, GpmPin(crypto::ProcessBoundString("123456")),
                   future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_FALSE(future.Take());
  }
}

TEST_F(GpmPinServiceTest, SetPinChecksNonNullCallback) {
  signin::IdentityTestEnvironment identity_env;
  identity_env.MakePrimaryAccountAvailable("user@example.com",
                                           signin::ConsentLevel::kSignin);
  CoreAccountInfo account =
      identity_env.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  GpmPinService service(identity_env.identity_manager());

  EXPECT_CHECK_DEATH(
      service.SetPin(account, GpmPin(crypto::ProcessBoundString("123456")),
                     GpmPinService::SetPinCallback()));

  service.Shutdown();
}

}  // namespace
}  // namespace webauthn
