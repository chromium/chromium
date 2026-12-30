// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/standalone_trusted_vault_frontend.h"
#include "components/trusted_vault/test/fake_trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/test/browser_task_environment.h"
#include "device/fido/public/features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class TrustedVaultServiceFactoryTest : public testing::Test {
 protected:
  TrustedVaultServiceFactoryTest()
      : TrustedVaultServiceFactoryTest(
            /*enabled_features=*/
            {device::kWebAuthnLocalGpmPasskeys,
             trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption},
            /*disabled_features=*/{}) {}
  TrustedVaultServiceFactoryTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : feature_list_(enabled_features, disabled_features) {}

  // testing::Test:
  void TearDown() override {
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

  std::unique_ptr<TestingProfile> BuildProfileWithDefaultFactory(
      bool is_guest = false) {
    TestingProfile::Builder builder;
    if (is_guest) {
      builder.SetGuestSession();
    }
    builder.AddTestingFactory(TrustedVaultServiceFactory::GetInstance(),
                              TrustedVaultServiceFactory::GetDefaultFactory());
    return builder.Build();
  }

  // Declared before `task_environment_` so feature overrides are installed
  // before `BrowserTaskEnvironment` starts worker threads and torn down after
  // they stop.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
};

class TrustedVaultServiceFactoryLocalGpmPasskeysDisabledTest
    : public TrustedVaultServiceFactoryTest {
 protected:
  TrustedVaultServiceFactoryLocalGpmPasskeysDisabledTest()
      : TrustedVaultServiceFactoryTest(
            /*enabled_features=*/
            {trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption},
            /*disabled_features=*/{device::kWebAuthnLocalGpmPasskeys}) {}
};

class TrustedVaultServiceFactorySharedStorageDisabledTest
    : public TrustedVaultServiceFactoryTest {
 protected:
  TrustedVaultServiceFactorySharedStorageDisabledTest()
      : TrustedVaultServiceFactoryTest(
            /*enabled_features=*/{device::kWebAuthnLocalGpmPasskeys},
            /*disabled_features=*/
            {trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption}) {}
};

TEST_F(TrustedVaultServiceFactoryTest,
       GetFrontendForProfileNullWhileTestingByDefault) {
  TestingProfile profile;
  EXPECT_FALSE(TrustedVaultServiceFactory::GetFrontendForProfile(&profile));
}

TEST_F(TrustedVaultServiceFactoryTest,
       GetFrontendForProfileReturnsSharedFrontendForRegularProfile) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithDefaultFactory();
  scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend> frontend =
      TrustedVaultServiceFactory::GetFrontendForProfile(profile.get());
  ASSERT_TRUE(frontend);
  EXPECT_TRUE(TrustedVaultServiceFactory::GetForProfile(profile.get()));
  EXPECT_EQ(TrustedVaultServiceFactory::GetFrontendForProfile(profile.get()),
            frontend);
}

TEST_F(TrustedVaultServiceFactoryLocalGpmPasskeysDisabledTest,
       GetFrontendForProfileReturnsNullWhenLocalGpmPasskeysDisabled) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithDefaultFactory();
  EXPECT_TRUE(TrustedVaultServiceFactory::GetForProfile(profile.get()));
  EXPECT_FALSE(
      TrustedVaultServiceFactory::GetFrontendForProfile(profile.get()));
}

TEST_F(TrustedVaultServiceFactorySharedStorageDisabledTest,
       GetFrontendForProfileReturnsNullWhenSharedStorageDisabled) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithDefaultFactory();
  EXPECT_TRUE(TrustedVaultServiceFactory::GetForProfile(profile.get()));
  EXPECT_FALSE(
      TrustedVaultServiceFactory::GetFrontendForProfile(profile.get()));
}

TEST_F(TrustedVaultServiceFactoryTest,
       GetFrontendForProfileReturnsNullForOffTheRecordProfile) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithDefaultFactory();
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_FALSE(TrustedVaultServiceFactory::GetFrontendForProfile(otr_profile));
}

TEST_F(TrustedVaultServiceFactoryTest,
       GetFrontendForProfileInvalidatesFrontendOnProfileDestruction) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithDefaultFactory();
  base::WeakPtr<trusted_vault::StandaloneTrustedVaultFrontend> weak_frontend;
  {
    scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend> frontend =
        TrustedVaultServiceFactory::GetFrontendForProfile(profile.get());
    ASSERT_TRUE(frontend);
    weak_frontend = frontend->GetWeakPtr();
  }

  profile.reset();
  EXPECT_FALSE(weak_frontend);
}

TEST_F(TrustedVaultServiceFactoryTest,
       GetFrontendForProfileBuildsFrontendForGuestProfile) {
  std::unique_ptr<TestingProfile> guest =
      BuildProfileWithDefaultFactory(/*is_guest=*/true);
  EXPECT_TRUE(TrustedVaultServiceFactory::GetFrontendForProfile(guest.get()));
}

TEST_F(TrustedVaultServiceFactoryTest,
       GetFrontendForProfileReturnsNullWhenTestingFactoryHasNoFrontend) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      TrustedVaultServiceFactory::GetInstance(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::make_unique<trusted_vault::TrustedVaultService>(
                std::make_unique<trusted_vault::FakeTrustedVaultClient>(),
                /*passkeys_security_domain_client=*/nullptr);
          }));
  std::unique_ptr<TestingProfile> profile = builder.Build();

  ASSERT_TRUE(TrustedVaultServiceFactory::GetForProfile(profile.get()));
  EXPECT_FALSE(
      TrustedVaultServiceFactory::GetFrontendForProfile(profile.get()));
}

TEST_F(TrustedVaultServiceFactoryTest,
       GetFrontendForProfileReturnsNullAfterTestingFactoryReplaced) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithDefaultFactory();
  // Retain a reference to the original frontend so its WeakPtr stays alive
  // across `SetTestingFactory()`.
  scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend> old_frontend =
      TrustedVaultServiceFactory::GetFrontendForProfile(profile.get());
  ASSERT_TRUE(old_frontend);

  TrustedVaultServiceFactory::GetInstance()->SetTestingFactory(
      profile.get(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::make_unique<trusted_vault::TrustedVaultService>(
                std::make_unique<trusted_vault::FakeTrustedVaultClient>(),
                /*passkeys_security_domain_client=*/nullptr);
          }));

  ASSERT_TRUE(TrustedVaultServiceFactory::GetForProfile(profile.get()));
  EXPECT_FALSE(
      TrustedVaultServiceFactory::GetFrontendForProfile(profile.get()));
  old_frontend.reset();
}

TEST_F(TrustedVaultServiceFactoryTest,
       BuildServiceWithFrontendForTestingAssociatesFrontendWithProfile) {
  base::WeakPtr<trusted_vault::StandaloneTrustedVaultFrontend> created_frontend;

  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      TrustedVaultServiceFactory::GetInstance(),
      base::BindRepeating(
          [](base::WeakPtr<trusted_vault::StandaloneTrustedVaultFrontend>*
                 out_frontend,
             content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            Profile* prof = Profile::FromBrowserContext(context);
#if BUILDFLAG(IS_MAC)
            static constexpr char kKeychainAccessGroupPrefix[] =
                "test-access-group-prefix";
#endif
            auto frontend =
                trusted_vault::StandaloneTrustedVaultFrontend::CreateForTesting(
#if BUILDFLAG(IS_MAC)
                    kKeychainAccessGroupPrefix,
#endif
                    IdentityManagerFactory::GetForProfile(prof),
                    prof->GetDefaultStoragePartition()
                        ->GetURLLoaderFactoryForBrowserProcess());
            *out_frontend = frontend->GetWeakPtr();
            return TrustedVaultServiceFactory::
                BuildServiceWithFrontendForTesting(prof, std::move(frontend));
          },
          base::Unretained(&created_frontend)));
  std::unique_ptr<TestingProfile> profile = builder.Build();

  scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend> frontend =
      TrustedVaultServiceFactory::GetFrontendForProfile(profile.get());
  ASSERT_TRUE(frontend);
  ASSERT_TRUE(created_frontend);
  EXPECT_EQ(frontend.get(), created_frontend.get());

  frontend.reset();
  profile.reset();
  EXPECT_FALSE(created_frontend);
}

}  // namespace
