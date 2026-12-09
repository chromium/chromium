// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/android/account_manager_facade_android.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/scoped_observation.h"
#include "base/test/task_environment.h"
#include "chrome/browser/signin/android/account_manager_facade_android_impl.h"
#include "chrome/browser/signin/android/test/fake_account_manager_facade_android.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

AccountInfo MakeAccountInfo(const std::string& email, const GaiaId& gaia_id) {
  return AccountInfo::Builder(gaia_id, email).Build();
}

std::vector<CoreAccountInfo> ToCoreAccountInfos(
    const std::vector<AccountInfo>& accounts) {
  std::vector<CoreAccountInfo> core_account_infos;
  for (const AccountInfo& account : accounts) {
    core_account_infos.push_back(account.GetCoreAccountInfo());
  }
  return core_account_infos;
}

class MockObserver : public AccountManagerFacadeAndroid::Observer {
 public:
  MOCK_METHOD(void, OnAccountsChanged, (), (override));
};

// Expectations shared by the implementations of `AccountManagerFacadeAndroid`.
class AccountManagerFacadeAndroidTestBase : public testing::Test {
 protected:
  virtual AccountManagerFacadeAndroid& GetFacade() = 0;
  // Simulates an update of the accounts on the device.
  virtual void UpdateAccounts(std::vector<AccountInfo> accounts,
                              bool did_account_fetch_succeed) = 0;

  void ExpectPassesThroughAccounts() {
    UpdateAccounts({account1_, account2_}, /*did_account_fetch_succeed=*/true);
    EXPECT_TRUE(GetFacade().AreAccountsAvailable());
    EXPECT_THAT(ToCoreAccountInfos(GetFacade().GetAccounts()),
                ElementsAre(account1_.GetCoreAccountInfo(),
                            account2_.GetCoreAccountInfo()));

    UpdateAccounts({}, /*did_account_fetch_succeed=*/true);
    EXPECT_TRUE(GetFacade().AreAccountsAvailable());
    EXPECT_THAT(GetFacade().GetAccounts(), IsEmpty());
  }

  void ExpectUpdatesFetchStatusWithAccounts() {
    UpdateAccounts({}, /*did_account_fetch_succeed=*/false);
    EXPECT_FALSE(GetFacade().DidAccountFetchSucceed());

    UpdateAccounts({account1_}, /*did_account_fetch_succeed=*/true);
    EXPECT_TRUE(GetFacade().DidAccountFetchSucceed());
  }

  void ExpectNotifiesObserverOnEachUpdate() {
    testing::StrictMock<MockObserver> observer;
    base::ScopedObservation<AccountManagerFacadeAndroid,
                            AccountManagerFacadeAndroid::Observer>
        observation(&observer);
    observation.Observe(&GetFacade());

    // The accounts are already updated when the observer is notified.
    EXPECT_CALL(observer, OnAccountsChanged()).WillOnce([&] {
      EXPECT_TRUE(GetFacade().AreAccountsAvailable());
      EXPECT_THAT(ToCoreAccountInfos(GetFacade().GetAccounts()),
                  ElementsAre(account1_.GetCoreAccountInfo()));
    });
    UpdateAccounts({account1_}, /*did_account_fetch_succeed=*/true);
    testing::Mock::VerifyAndClearExpectations(&observer);

    // The observer is notified even if the list is the same.
    EXPECT_CALL(observer, OnAccountsChanged());
    UpdateAccounts({account1_}, /*did_account_fetch_succeed=*/true);
  }

  const AccountInfo account1_ =
      MakeAccountInfo("account1@gmail.com", GaiaId("gaia_id_1"));
  const AccountInfo account2_ =
      MakeAccountInfo("account2@example.com", GaiaId("gaia_id_2"));
};

// Java's `AccountManagerFacade` is replaced by `FakeAccountManagerFacade`,
// which has no accounts. Updates are simulated by calling the method that the
// Java `AccountManagerFacadeBridge` calls.
class AccountManagerFacadeAndroidImplTest
    : public AccountManagerFacadeAndroidTestBase {
 protected:
  // testing::Test:
  void SetUp() override {
    signin::SetUpFakeAccountManagerFacade();
    facade_ = std::make_unique<AccountManagerFacadeAndroidImpl>();
  }

  // AccountManagerFacadeAndroidTestBase:
  AccountManagerFacadeAndroid& GetFacade() override { return *facade_; }

  void UpdateAccounts(std::vector<AccountInfo> accounts,
                      bool did_account_fetch_succeed) override {
    facade_->OnAccountsChanged(base::android::AttachCurrentThread(),
                               std::move(accounts), did_account_fetch_succeed);
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  std::unique_ptr<AccountManagerFacadeAndroidImpl> facade_;
};

TEST_F(AccountManagerFacadeAndroidImplTest,
       GetsAccountsFromJavaOnConstruction) {
  // The accounts of the Java `FakeAccountManagerFacade` (an empty list) are
  // already available, so the Java bridge forwarded them synchronously.
  EXPECT_TRUE(GetFacade().AreAccountsAvailable());
  EXPECT_THAT(GetFacade().GetAccounts(), IsEmpty());
}

TEST_F(AccountManagerFacadeAndroidImplTest, UpdatesFetchStatusWithAccounts) {
  ExpectUpdatesFetchStatusWithAccounts();
}

TEST_F(AccountManagerFacadeAndroidImplTest, PassesThroughAccounts) {
  ExpectPassesThroughAccounts();
}

TEST_F(AccountManagerFacadeAndroidImplTest, NotifiesObserverOnEachUpdate) {
  ExpectNotifiesObserverOnEachUpdate();
}

class FakeAccountManagerFacadeAndroidTest
    : public AccountManagerFacadeAndroidTestBase {
 protected:
  // AccountManagerFacadeAndroidTestBase:
  AccountManagerFacadeAndroid& GetFacade() override { return facade_; }

  void UpdateAccounts(std::vector<AccountInfo> accounts,
                      bool did_account_fetch_succeed) override {
    facade_.SetAccounts(std::move(accounts), did_account_fetch_succeed);
  }

  FakeAccountManagerFacadeAndroid facade_;
};

TEST_F(FakeAccountManagerFacadeAndroidTest, NoAccountsBeforeFirstUpdate) {
  EXPECT_FALSE(GetFacade().AreAccountsAvailable());
  EXPECT_THAT(GetFacade().GetAccounts(), IsEmpty());
}

TEST_F(FakeAccountManagerFacadeAndroidTest, UpdatesFetchStatusWithAccounts) {
  ExpectUpdatesFetchStatusWithAccounts();
}

TEST_F(FakeAccountManagerFacadeAndroidTest, PassesThroughAccounts) {
  ExpectPassesThroughAccounts();
}

TEST_F(FakeAccountManagerFacadeAndroidTest, NotifiesObserverOnEachUpdate) {
  ExpectNotifiesObserverOnEachUpdate();
}

}  // namespace
