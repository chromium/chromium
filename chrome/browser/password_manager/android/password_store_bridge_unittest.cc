// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/android/password_store_bridge.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/keyed_service/core/refcounted_keyed_service.h"
#include "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using password_manager::MockPasswordStoreInterface;
using testing::_;
using testing::NiceMock;

std::unique_ptr<KeyedService> BuildFakeAffiliationService(
    content::BrowserContext*) {
  return std::make_unique<affiliations::FakeAffiliationService>();
}

scoped_refptr<RefcountedKeyedService> ReturnStore(
    scoped_refptr<RefcountedKeyedService> store,
    content::BrowserContext*) {
  return store;
}

class PasswordStoreBridgeTest : public testing::Test {
 protected:
  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(AffiliationServiceFactory::GetInstance(),
                              base::BindOnce(&BuildFakeAffiliationService));
    builder.AddTestingFactory(ProfilePasswordStoreFactory::GetInstance(),
                              base::NullCallback());
    builder.AddTestingFactory(AccountPasswordStoreFactory::GetInstance(),
                              base::NullCallback());
    profile_ = builder.Build();
  }

  scoped_refptr<MockPasswordStoreInterface> AddMockProfileStore() {
    auto store = base::MakeRefCounted<NiceMock<MockPasswordStoreInterface>>();
    ProfilePasswordStoreFactory::GetInstance()->SetTestingFactory(
        profile_.get(), base::BindOnce(&ReturnStore, store));
    return store;
  }

  scoped_refptr<MockPasswordStoreInterface> AddMockAccountStore() {
    auto store = base::MakeRefCounted<NiceMock<MockPasswordStoreInterface>>();
    AccountPasswordStoreFactory::GetInstance()->SetTestingFactory(
        profile_.get(), base::BindOnce(&ReturnStore, store));
    return store;
  }

  std::unique_ptr<PasswordStoreBridge> CreateBridge() {
    return std::make_unique<PasswordStoreBridge>(nullptr, profile_.get());
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(PasswordStoreBridgeTest,
       ClearAllPasswordsWithNullProfileStoreClearsAccountStore) {
  scoped_refptr<MockPasswordStoreInterface> account_store =
      AddMockAccountStore();
  std::unique_ptr<PasswordStoreBridge> bridge = CreateBridge();

  EXPECT_CALL(*account_store,
              RemoveLoginsCreatedBetween(_, base::Time(), base::Time::Max(), _))
      .Times(1);
  bridge->ClearAllPasswords(/*env=*/nullptr);
}

TEST_F(PasswordStoreBridgeTest,
       ClearAllPasswordsWithNullAccountStoreClearsProfileStore) {
  scoped_refptr<MockPasswordStoreInterface> profile_store =
      AddMockProfileStore();
  std::unique_ptr<PasswordStoreBridge> bridge = CreateBridge();

  EXPECT_CALL(*profile_store,
              RemoveLoginsCreatedBetween(_, base::Time(), base::Time::Max(), _))
      .Times(1);
  bridge->ClearAllPasswords(/*env=*/nullptr);
}

TEST_F(PasswordStoreBridgeTest, ClearAllPasswordsWithBothStoresNullIsNoOp) {
  std::unique_ptr<PasswordStoreBridge> bridge = CreateBridge();
  // Verifies `ClearAllPasswords()` handles null profile and account stores
  // safely.
  bridge->ClearAllPasswords(/*env=*/nullptr);
}

TEST_F(PasswordStoreBridgeTest, ClearAllPasswordsClearsBothStoresWhenPresent) {
  scoped_refptr<MockPasswordStoreInterface> profile_store =
      AddMockProfileStore();
  scoped_refptr<MockPasswordStoreInterface> account_store =
      AddMockAccountStore();
  std::unique_ptr<PasswordStoreBridge> bridge = CreateBridge();

  EXPECT_CALL(*profile_store,
              RemoveLoginsCreatedBetween(_, base::Time(), base::Time::Max(), _))
      .Times(1);
  EXPECT_CALL(*account_store,
              RemoveLoginsCreatedBetween(_, base::Time(), base::Time::Max(), _))
      .Times(1);
  bridge->ClearAllPasswords(/*env=*/nullptr);
}

}  // namespace
