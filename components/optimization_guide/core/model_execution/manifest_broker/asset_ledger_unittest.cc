// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/asset_ledger.h"

#include <optional>
#include <string>
#include <utility>

#include "base/time/time.h"
#include "base/values.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {
namespace {

using ModelInstallState = AssetLedger::ModelInstallState;

class AssetLedgerTest : public testing::Test {
 public:
  AssetLedgerTest() {
    model_execution::prefs::RegisterLocalStatePrefs(local_state_.registry());
  }

 protected:
  void AddLedgerEntry(const std::string& key,
                      const std::string& requested_version,
                      std::optional<ModelInstallState> install_state) {
    base::DictValue entry;
    entry.Set("asset_id", "gemma4_component");
    entry.Set("requested_version", requested_version);
    if (install_state.has_value()) {
      entry.Set("install_state", static_cast<int>(*install_state));
    }
    ScopedDictPrefUpdate update(
        &local_state_,
        model_execution::prefs::localstate::kManifestAssetLedger);
    update->Set(key, std::move(entry));
  }

  TestingPrefServiceSimple local_state_;
};

TEST_F(AssetLedgerTest, HasEverInstalledModelEmptyStateReturnsFalse) {
  EXPECT_FALSE(AssetLedger::HasEverInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasEverInstalledModelNeverInstalledReturnsFalse) {
  AddLedgerEntry("key", "1.0.0.0", ModelInstallState::kNeverInstalled);

  EXPECT_FALSE(AssetLedger::HasEverInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasEverInstalledModelActiveInstalledReturnsTrue) {
  AddLedgerEntry("key", "1.0.0.0", ModelInstallState::kInstalled);

  EXPECT_TRUE(AssetLedger::HasEverInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasEverInstalledModelUninstallingEntryReturnsTrue) {
  AddLedgerEntry("key", "uninstalling", ModelInstallState::kInstalled);

  EXPECT_TRUE(AssetLedger::HasEverInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasEverInstalledModelUninstalledEntryReturnsTrue) {
  AddLedgerEntry("key", "", ModelInstallState::kUninstalled);

  EXPECT_TRUE(AssetLedger::HasEverInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest,
       HasEverInstalledModelUninstalledObsoleteEntryReturnsTrue) {
  AddLedgerEntry("key", "", ModelInstallState::kUninstalledObsolete);

  EXPECT_TRUE(AssetLedger::HasEverInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest,
       HasEverInstalledModelLegacyEntryWithoutInstallStateReturnsTrue) {
  AddLedgerEntry("key", "1.0.0.0", std::nullopt);

  EXPECT_TRUE(AssetLedger::HasEverInstalledModel(local_state_));
}

TEST_F(
    AssetLedgerTest,
    HasEverInstalledModelLegacyUninstallingEntryWithoutInstallStateIsIgnored) {
  AddLedgerEntry("key", "uninstalling", std::nullopt);

  EXPECT_FALSE(AssetLedger::HasEverInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest,
       HasEverInstalledModelLegacyDownloadTimestampReturnsTrue) {
  local_state_.SetTime(model_execution::prefs::localstate::
                           kLastTimeEligibleForOnDeviceModelDownload,
                       base::Time::Now());

  EXPECT_TRUE(AssetLedger::HasEverInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasEverInstalledModelMalformedEntriesAreIgnored) {
  ScopedDictPrefUpdate update(
      &local_state_, model_execution::prefs::localstate::kManifestAssetLedger);
  update->Set("not_a_dict", "bad");
  update->Set("empty_dict", base::DictValue());
  base::DictValue invalid_state;
  invalid_state.Set("requested_version", "1.0.0.0");
  invalid_state.Set("install_state",
                    static_cast<int>(ModelInstallState::kMaxValue) + 1);
  update->Set("out_of_range_state", std::move(invalid_state));

  EXPECT_FALSE(AssetLedger::HasEverInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasAnyInstalledModelEmptyStateReturnsFalse) {
  EXPECT_FALSE(AssetLedger::HasAnyInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasAnyInstalledModelNeverInstalledReturnsFalse) {
  AddLedgerEntry("key", "1.0.0.0", ModelInstallState::kNeverInstalled);

  EXPECT_FALSE(AssetLedger::HasAnyInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasAnyInstalledModelActiveInstalledReturnsTrue) {
  AddLedgerEntry("key", "1.0.0.0", ModelInstallState::kInstalled);

  EXPECT_TRUE(AssetLedger::HasAnyInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasAnyInstalledModelUninstallingEntryReturnsFalse) {
  AddLedgerEntry("key", "uninstalling", ModelInstallState::kInstalled);

  EXPECT_FALSE(AssetLedger::HasAnyInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasAnyInstalledModelUninstalledEntryReturnsFalse) {
  AddLedgerEntry("key", "", ModelInstallState::kUninstalled);

  EXPECT_FALSE(AssetLedger::HasAnyInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest,
       HasAnyInstalledModelUninstalledObsoleteEntryReturnsFalse) {
  AddLedgerEntry("key", "", ModelInstallState::kUninstalledObsolete);

  EXPECT_FALSE(AssetLedger::HasAnyInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest,
       HasAnyInstalledModelLegacyEntryWithoutInstallStateReturnsTrue) {
  AddLedgerEntry("key", "1.0.0.0", std::nullopt);

  EXPECT_TRUE(AssetLedger::HasAnyInstalledModel(local_state_));
}

TEST_F(
    AssetLedgerTest,
    HasAnyInstalledModelLegacyUninstallingEntryWithoutInstallStateIsIgnored) {
  AddLedgerEntry("key", "uninstalling", std::nullopt);

  EXPECT_FALSE(AssetLedger::HasAnyInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasAnyInstalledModelLegacyDownloadTimestampIsIgnored) {
  local_state_.SetTime(model_execution::prefs::localstate::
                           kLastTimeEligibleForOnDeviceModelDownload,
                       base::Time::Now());

  EXPECT_FALSE(AssetLedger::HasAnyInstalledModel(local_state_));
}

TEST_F(AssetLedgerTest, HasAnyInstalledModelMalformedEntriesAreIgnored) {
  ScopedDictPrefUpdate update(
      &local_state_, model_execution::prefs::localstate::kManifestAssetLedger);
  update->Set("not_a_dict", "bad");
  update->Set("empty_dict", base::DictValue());
  base::DictValue invalid_state;
  invalid_state.Set("requested_version", "1.0.0.0");
  invalid_state.Set("install_state",
                    static_cast<int>(ModelInstallState::kMaxValue) + 1);
  update->Set("out_of_range_state", std::move(invalid_state));

  EXPECT_FALSE(AssetLedger::HasAnyInstalledModel(local_state_));
}

}  // namespace
}  // namespace optimization_guide
