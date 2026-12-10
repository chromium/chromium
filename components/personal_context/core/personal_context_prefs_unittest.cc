// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/personal_context/core/personal_context_prefs.h"

#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace personal_context::prefs {
namespace {

#if !BUILDFLAG(IS_CHROMEOS)  // Signing out does not work on ChromeOS.

// Signing out clears the prefs without `PersonalContextFirstRunServiceImpl`,
// which this test doesn't create.
TEST(PersonalContextPrefsTest, NoticePrefsAreClearedOnSignout) {
  base::test::TaskEnvironment task_environment;
  sync_preferences::TestingPrefServiceSyncable pref_service;
  RegisterProfilePrefs(pref_service.registry());
  signin::IdentityTestEnvironment identity_test_env(
      /*test_url_loader_factory=*/nullptr, &pref_service);
  identity_test_env.MakePrimaryAccountAvailable("test@gmail.com",
                                                signin::ConsentLevel::kSignin);
  pref_service.SetBoolean(kPersonalContextAmbientAutofillNoticeShouldBeShown,
                          false);
  pref_service.SetInteger(kPersonalContextAmbientAutofillNoticeImpressionCount,
                          2);
  pref_service.SetTime(kAmbientAutofillNoticeAcknowledgedTimestamp,
                       base::Time::Now());
  pref_service.SetBoolean(kPersonalContextInAutofillSettingsToggleStatus,
                          false);
  pref_service.SetString(kPersonalContextPrivateKey, "private-key");

  identity_test_env.ClearPrimaryAccount();

  EXPECT_FALSE(pref_service.HasPrefPath(
      kPersonalContextAmbientAutofillNoticeShouldBeShown));
  EXPECT_FALSE(pref_service.HasPrefPath(
      kPersonalContextAmbientAutofillNoticeImpressionCount));
  EXPECT_FALSE(
      pref_service.HasPrefPath(kAmbientAutofillNoticeAcknowledgedTimestamp));
  EXPECT_FALSE(
      pref_service.HasPrefPath(kPersonalContextInAutofillSettingsToggleStatus));
  EXPECT_EQ(pref_service.GetString(kPersonalContextPrivateKey), "private-key");
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace personal_context::prefs
