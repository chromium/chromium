// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/supervised_user_device_metrics_provider.h"

#include "base/test/metrics/histogram_tester.h"
#include "build/build_config.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/supervised_user/core/common/supervised_user_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/supervised_user/core/browser/android/android_parental_controls.h"
#elif BUILDFLAG(IS_CHROMEOS)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#include "chromeos/ash/components/login/login_state/login_state.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/scoped_user_manager.h"
#endif

namespace supervised_user {
namespace {

class SupervisedUserDeviceMetricsProviderTest : public testing::Test {
 protected:
  SupervisedUserDeviceMetricsProvider* metrics_provider() {
    return &metrics_provider_;
  }

#if BUILDFLAG(IS_CHROMEOS)
  ash::StubInstallAttributes* stub_install_attributes() {
    return install_attributes_.Get();
  }
#endif

 private:
  content::BrowserTaskEnvironment task_environment_;
#if BUILDFLAG(IS_CHROMEOS)
  ash::ScopedStubInstallAttributes install_attributes_;
#endif
  SupervisedUserDeviceMetricsProvider metrics_provider_;
};

TEST_F(SupervisedUserDeviceMetricsProviderTest, EmitsDeviceStateAtLogClose) {
  base::HistogramTester histogram_tester;
  metrics_provider()->ProvideCurrentSessionData(/*uma_proto=*/nullptr);
  histogram_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, false,
                                      1);
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(SupervisedUserDeviceMetricsProviderTest, SkipsEmissionInDemoSession) {
  stub_install_attributes()->SetDemoMode();

  base::HistogramTester histogram_tester;
  metrics_provider()->ProvideCurrentSessionData(/*uma_proto=*/nullptr);
  histogram_tester.ExpectTotalCount(kSupervisedByDeviceHistogramName, 0);
}

TEST_F(SupervisedUserDeviceMetricsProviderTest,
       SkipsEmissionInManagedGuestSession) {
  ash::LoginState::Initialize();
  base::ScopedClosureRunner shutdown_login_state(
      base::BindOnce(&ash::LoginState::Shutdown));
  ash::LoginState::Get()->SetLoggedInState(
      ash::LoginState::LOGGED_IN_ACTIVE,
      ash::LoginState::LOGGED_IN_USER_PUBLIC_ACCOUNT);

  base::HistogramTester histogram_tester;
  metrics_provider()->ProvideCurrentSessionData(/*uma_proto=*/nullptr);
  histogram_tester.ExpectTotalCount(kSupervisedByDeviceHistogramName, 0);
}

TEST_F(SupervisedUserDeviceMetricsProviderTest, SkipsEmissionInKioskSession) {
  user_manager::TypedScopedUserManager<ash::FakeChromeUserManager> user_manager(
      std::make_unique<ash::FakeChromeUserManager>());
  const AccountId kiosk_account_id =
      AccountId::FromUserEmail("kiosk@example.com");
  user_manager->AddKioskChromeAppUser(kiosk_account_id);
  user_manager->LoginUser(kiosk_account_id);

  base::HistogramTester histogram_tester;
  metrics_provider()->ProvideCurrentSessionData(/*uma_proto=*/nullptr);
  histogram_tester.ExpectTotalCount(kSupervisedByDeviceHistogramName, 0);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)
TEST_F(SupervisedUserDeviceMetricsProviderTest,
       EmitsAndroidDeviceParentalControlsStateAtLogClose) {
  TestingBrowserProcess::GetGlobal()
      ->android_parental_controls()
      .SetBrowserContentFiltersEnabledForTesting(true);
  {
    base::HistogramTester histogram_tester;
    metrics_provider()->ProvideCurrentSessionData(/*uma_proto=*/nullptr);
    histogram_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, true,
                                        1);
  }

  TestingBrowserProcess::GetGlobal()
      ->android_parental_controls()
      .SetBrowserContentFiltersEnabledForTesting(false);
  base::HistogramTester histogram_tester;
  metrics_provider()->ProvideCurrentSessionData(/*uma_proto=*/nullptr);
  histogram_tester.ExpectUniqueSample(kSupervisedByDeviceHistogramName, false,
                                      1);
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace supervised_user
