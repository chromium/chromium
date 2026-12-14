// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/util/management_acceptance_observer_android.h"

#include <memory>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/base/signin_prefs.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_util {

namespace {

using ::testing::StrictMock;

class ManagementAcceptanceObserverTest : public testing::Test {
 protected:
  const GaiaId gaia_id_1_{"gaia_id_1"};
  const GaiaId gaia_id_2_{"gaia_id_2"};
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

TEST_F(ManagementAcceptanceObserverTest, NotifiesWhenAcceptanceFlips) {
  StrictMock<base::MockCallback<
      ManagementAcceptanceObserver::AcceptanceChangedCallback>>
      callback;
  ManagementAcceptanceObserver observer(&profile_, gaia_id_1_, callback.Get());

  EXPECT_CALL(callback, Run(true));
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);
  testing::Mock::VerifyAndClearExpectations(&callback);

  EXPECT_CALL(callback, Run(false));
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, false);
}

TEST_F(ManagementAcceptanceObserverTest, IgnoresRedundantWritesWithSameValue) {
  StrictMock<base::MockCallback<
      ManagementAcceptanceObserver::AcceptanceChangedCallback>>
      callback;
  ManagementAcceptanceObserver observer(&profile_, gaia_id_1_, callback.Get());

  // Already false: setting false again should not notify.
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, false);

  EXPECT_CALL(callback, Run(true)).Times(1);
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);
}

TEST_F(ManagementAcceptanceObserverTest, IgnoresChangesForOtherAccounts) {
  StrictMock<base::MockCallback<
      ManagementAcceptanceObserver::AcceptanceChangedCallback>>
      callback;
  ManagementAcceptanceObserver observer(&profile_, gaia_id_1_, callback.Get());

  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_2_, true);
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_2_, false);
}

TEST_F(ManagementAcceptanceObserverTest, IgnoresUnrelatedSigninPrefsChanges) {
  StrictMock<base::MockCallback<
      ManagementAcceptanceObserver::AcceptanceChangedCallback>>
      callback;
  ManagementAcceptanceObserver observer(&profile_, gaia_id_1_, callback.Get());

  SigninPrefs(*profile_.GetPrefs())
      .IncrementPasswordSigninPromoImpressionCount(gaia_id_1_);
}

TEST_F(ManagementAcceptanceObserverTest, SafeToDestroyObserverFromCallback) {
  std::unique_ptr<ManagementAcceptanceObserver> observer;
  int call_count = 0;
  observer = std::make_unique<ManagementAcceptanceObserver>(
      &profile_, gaia_id_1_,
      base::BindRepeating(
          [](std::unique_ptr<ManagementAcceptanceObserver>* observer_ptr,
             int* count, bool accepted) {
            EXPECT_TRUE(accepted);
            ++(*count);
            observer_ptr->reset();
          },
          &observer, &call_count));

  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);
  EXPECT_EQ(call_count, 1);
  EXPECT_EQ(observer, nullptr);

  // Subsequent changes must not crash or invoke the callback.
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, false);
  EXPECT_EQ(call_count, 1);
}

TEST_F(ManagementAcceptanceObserverTest,
       SafeWhenCallbackFlipsAcceptanceReentrantly) {
  std::vector<bool> observed_values;
  ManagementAcceptanceObserver observer(
      &profile_, gaia_id_1_,
      base::BindRepeating(
          [](TestingProfile* profile, const GaiaId& gaia_id,
             std::vector<bool>* values, bool accepted) {
            values->push_back(accepted);
            if (accepted) {
              SetUserAcceptedAccountManagementAndroid(profile, gaia_id, false);
            }
          },
          &profile_, gaia_id_1_, &observed_values));

  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);
  EXPECT_THAT(observed_values, testing::ElementsAre(true, false));
}

TEST_F(ManagementAcceptanceObserverTest, StopsNotifyingAfterDestruction) {
  StrictMock<base::MockCallback<
      ManagementAcceptanceObserver::AcceptanceChangedCallback>>
      callback;
  {
    ManagementAcceptanceObserver observer(&profile_, gaia_id_1_,
                                          callback.Get());
  }

  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);
}

TEST_F(ManagementAcceptanceObserverTest, SafeIfProfileDestroyedBeforeObserver) {
  StrictMock<base::MockCallback<
      ManagementAcceptanceObserver::AcceptanceChangedCallback>>
      callback;
  auto profile = std::make_unique<TestingProfile>();
  ManagementAcceptanceObserver observer(profile.get(), gaia_id_1_,
                                        callback.Get());

  profile.reset();
}

TEST_F(ManagementAcceptanceObserverTest,
       StopsNotifyingAfterOnProfileWillBeDestroyed) {
  StrictMock<base::MockCallback<
      ManagementAcceptanceObserver::AcceptanceChangedCallback>>
      callback;
  ManagementAcceptanceObserver observer(&profile_, gaia_id_1_, callback.Get());

  // Simulate profile teardown while `PrefService` is still alive: the observer
  // must stop watching prefs and ignore subsequent acceptance changes.
  profile_.MaybeSendDestroyedNotification();
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);
}

TEST_F(ManagementAcceptanceObserverTest,
       DoesNotObserveWhenProfileShutdownStarted) {
  profile_.MaybeSendDestroyedNotification();

  StrictMock<base::MockCallback<
      ManagementAcceptanceObserver::AcceptanceChangedCallback>>
      callback;
  ManagementAcceptanceObserver observer(&profile_, gaia_id_1_, callback.Get());

  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);
}

TEST_F(ManagementAcceptanceObserverTest,
       StartsAccepted_IgnoresRedundantTrueAndNotifiesOnFalse) {
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);

  StrictMock<base::MockCallback<
      ManagementAcceptanceObserver::AcceptanceChangedCallback>>
      callback;
  ManagementAcceptanceObserver observer(&profile_, gaia_id_1_, callback.Get());

  // Already true: setting true again should not notify.
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);

  EXPECT_CALL(callback, Run(false)).Times(1);
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, false);
}

TEST_F(ManagementAcceptanceObserverTest,
       StartsAccepted_NotifiesFalseWhenAccountPrefsPruned) {
  SetUserAcceptedAccountManagementAndroid(&profile_, gaia_id_1_, true);

  StrictMock<base::MockCallback<
      ManagementAcceptanceObserver::AcceptanceChangedCallback>>
      callback;
  ManagementAcceptanceObserver observer(&profile_, gaia_id_1_, callback.Get());

  // Keeping gaia_id_1_ should not affect its acceptance state.
  SigninPrefs(*profile_.GetPrefs()).RemoveAllAccountPrefsExcept({gaia_id_1_});

  EXPECT_CALL(callback, Run(false)).Times(1);
  SigninPrefs(*profile_.GetPrefs()).RemoveAllAccountPrefsExcept({gaia_id_2_});
}

}  // namespace

}  // namespace enterprise_util
