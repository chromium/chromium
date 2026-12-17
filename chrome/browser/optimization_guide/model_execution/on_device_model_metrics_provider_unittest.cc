// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/optimization_guide/model_execution/on_device_model_metrics_provider.h"

#include "base/test/metrics/histogram_tester.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/prefs/testing_pref_service.h"
#include "services/on_device_model/public/cpp/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
#include <string>
#include <utility>

#include "base/time/time.h"
#include "base/values.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/prefs/scoped_user_pref_update.h"
#endif

namespace optimization_guide {
namespace {

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
using UserSettingState = OnDeviceModelMetricsProvider::UserSettingState;
using model_execution::prefs::
    GenAILocalFoundationalModelEnterprisePolicySettings;
using model_execution::prefs::localstate::
    kGenAILocalFoundationalModelEnterprisePolicySettings;
using model_execution::prefs::localstate::
    kLastTimeEligibleForOnDeviceModelDownload;
using model_execution::prefs::localstate::kManifestAssetLedger;
using model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled;
#endif

constexpr char kUserSettingStateHistogram[] =
    "OptimizationGuide.OnDeviceModel.UserSettingState";
constexpr char kUserSettingStateEverInstalledHistogram[] =
    "OptimizationGuide.OnDeviceModel.UserSettingState.EverInstalled";

class OnDeviceModelMetricsProviderTest : public testing::Test {
 public:
  OnDeviceModelMetricsProviderTest() : provider_(&local_state_) {
    model_execution::prefs::RegisterLocalStatePrefs(local_state_.registry());
  }

 protected:
#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
  void AddLedgerEntry(const std::string& key,
                      const std::string& requested_version,
                      OnDeviceModelControl::ModelInstallState install_state) {
    base::DictValue entry;
    entry.Set("asset_id", "gemma4_component");
    entry.Set("requested_version", requested_version);
    entry.Set("install_state", static_cast<int>(install_state));
    ScopedDictPrefUpdate update(&local_state_, kManifestAssetLedger);
    update->Set(key, std::move(entry));
  }

  void DisallowByPolicy() {
    local_state_.SetInteger(
        kGenAILocalFoundationalModelEnterprisePolicySettings,
        static_cast<int>(
            GenAILocalFoundationalModelEnterprisePolicySettings::kDisallowed));
  }
#endif

  TestingPrefServiceSimple local_state_;
  OnDeviceModelMetricsProvider provider_;
};

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
TEST_F(OnDeviceModelMetricsProviderTest, RecordsEnabledByDefault) {
  base::HistogramTester histogram_tester;
  provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);

  histogram_tester.ExpectUniqueSample(kUserSettingStateHistogram,
                                      UserSettingState::kEnabledByDefault, 1);
  histogram_tester.ExpectTotalCount(kUserSettingStateEverInstalledHistogram, 0);
}

TEST_F(OnDeviceModelMetricsProviderTest, RecordsDisabledByDefault) {
  local_state_.SetDefaultPrefValue(kOnDeviceAiUserSettingsEnabled,
                                   base::Value(false));

  base::HistogramTester histogram_tester;
  provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);

  histogram_tester.ExpectUniqueSample(kUserSettingStateHistogram,
                                      UserSettingState::kDisabledByDefault, 1);
  histogram_tester.ExpectTotalCount(kUserSettingStateEverInstalledHistogram, 0);
}

TEST_F(OnDeviceModelMetricsProviderTest, RecordsEnabledByUser) {
  local_state_.SetDefaultPrefValue(kOnDeviceAiUserSettingsEnabled,
                                   base::Value(false));
  local_state_.SetBoolean(kOnDeviceAiUserSettingsEnabled, true);

  base::HistogramTester histogram_tester;
  provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);

  histogram_tester.ExpectUniqueSample(kUserSettingStateHistogram,
                                      UserSettingState::kEnabledByUser, 1);
}

TEST_F(OnDeviceModelMetricsProviderTest, RecordsDisabledByUser) {
  local_state_.SetBoolean(kOnDeviceAiUserSettingsEnabled, false);

  base::HistogramTester histogram_tester;
  provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);

  histogram_tester.ExpectUniqueSample(kUserSettingStateHistogram,
                                      UserSettingState::kDisabledByUser, 1);
}

TEST_F(OnDeviceModelMetricsProviderTest, PolicyTakesPrecedenceOverUserSetting) {
  local_state_.SetBoolean(kOnDeviceAiUserSettingsEnabled, true);
  DisallowByPolicy();

  base::HistogramTester histogram_tester;
  provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);

  histogram_tester.ExpectUniqueSample(kUserSettingStateHistogram,
                                      UserSettingState::kDisabledByPolicy, 1);
}

TEST_F(OnDeviceModelMetricsProviderTest,
       EverInstalledSliceRecordedForActiveInstall) {
  AddLedgerEntry("key", "1.0.0.0",
                 OnDeviceModelControl::ModelInstallState::kInstalled);

  base::HistogramTester histogram_tester;
  provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);

  histogram_tester.ExpectUniqueSample(kUserSettingStateHistogram,
                                      UserSettingState::kEnabledByDefault, 1);
  histogram_tester.ExpectUniqueSample(kUserSettingStateEverInstalledHistogram,
                                      UserSettingState::kEnabledByDefault, 1);
}

TEST_F(OnDeviceModelMetricsProviderTest,
       EverInstalledSliceRetainsUninstalledOptOut) {
  AddLedgerEntry("key", "",
                 OnDeviceModelControl::ModelInstallState::kUninstalled);
  local_state_.SetBoolean(kOnDeviceAiUserSettingsEnabled, false);

  base::HistogramTester histogram_tester;
  provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);

  histogram_tester.ExpectUniqueSample(kUserSettingStateHistogram,
                                      UserSettingState::kDisabledByUser, 1);
  histogram_tester.ExpectUniqueSample(kUserSettingStateEverInstalledHistogram,
                                      UserSettingState::kDisabledByUser, 1);
}

TEST_F(OnDeviceModelMetricsProviderTest,
       EverInstalledSliceRecordedForLegacyTimestamp) {
  local_state_.SetTime(kLastTimeEligibleForOnDeviceModelDownload,
                       base::Time::Now());

  base::HistogramTester histogram_tester;
  provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);

  histogram_tester.ExpectUniqueSample(kUserSettingStateEverInstalledHistogram,
                                      UserSettingState::kEnabledByDefault, 1);
}

TEST_F(OnDeviceModelMetricsProviderTest,
       EverInstalledSliceOmittedForNeverInstalledEntry) {
  AddLedgerEntry("key", "1.0.0.0",
                 OnDeviceModelControl::ModelInstallState::kNeverInstalled);

  base::HistogramTester histogram_tester;
  provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);

  histogram_tester.ExpectTotalCount(kUserSettingStateHistogram, 1);
  histogram_tester.ExpectTotalCount(kUserSettingStateEverInstalledHistogram, 0);
}
#else
TEST_F(OnDeviceModelMetricsProviderTest, NoOpWhenServiceDisabled) {
  base::HistogramTester histogram_tester;
  provider_.ProvideCurrentSessionData(/*uma_proto=*/nullptr);

  histogram_tester.ExpectTotalCount(kUserSettingStateHistogram, 0);
  histogram_tester.ExpectTotalCount(kUserSettingStateEverInstalledHistogram, 0);
}
#endif  // BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)

}  // namespace
}  // namespace optimization_guide
