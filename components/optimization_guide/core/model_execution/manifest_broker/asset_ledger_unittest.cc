// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/asset_ledger.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/configs/manifest_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {
namespace {

using ComponentContext = AssetLedger::ComponentContext;
using ModelInstallState = AssetLedger::ModelInstallState;

constexpr base::FilePath::CharType kTestInstallDir[] =
    FILE_PATH_LITERAL("/tmp/model");

BaseModelRecipeArgs GenericRecipeArgs() {
  return BaseModelRecipeArgs(
      proto::BaseModelRecipe::BACKEND_TYPE_CPU,
      proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE, {1}, 1024);
}

void AddUseCaseAsset(ManifestBuilder& builder,
                     const std::string& asset_id,
                     const std::string& public_key,
                     const std::string& version) {
  builder.Add(asset_id, OnDemandComponent(public_key, version))
      .Add(asset_id + "_recipe",
           BaseModelRecipe(FileReference(asset_id, "weights.bin"),
                           GenericRecipeArgs()))
      .Add(asset_id + "_solution",
           SolutionRecipe(asset_id + "_recipe",
                          FileReference(kManifestAssetName, "config.pb")))
      .Add({DeviceCategory::kCpu, asset_id + "_use_case"},
           asset_id + "_solution");
}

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

  void SeedLedger(base::DictValue entries) {
    local_state_.SetDict(
        model_execution::prefs::localstate::kManifestAssetLedger,
        std::move(entries));
  }

  std::unique_ptr<AssetLedger> LoadLedger() {
    auto ledger = std::make_unique<AssetLedger>(local_state_);
    ledger->Load();
    return ledger;
  }

  std::unique_ptr<AssetLedger> LoadLedger(const Manifest& manifest) {
    std::unique_ptr<AssetLedger> ledger = LoadLedger();
    ledger->TrackAssets(manifest);
    return ledger;
  }

  Manifest CreateSingleAssetManifest(const std::string& asset_id,
                                     const std::string& public_key,
                                     const std::string& version = "1.0") {
    ManifestBuilder builder;
    AddUseCaseAsset(builder, asset_id, public_key, version);
    base::expected<Manifest, Manifest::ParseError> manifest = Manifest::Create(
        base::FilePath(), builder.Build(), DeviceCategory::kCpu);
    CHECK(manifest.has_value());
    return std::move(*manifest);
  }

  void InstallAsset(
      AssetLedger& ledger,
      const std::string& public_key,
      const std::string& version,
      const base::FilePath& dir = base::FilePath(kTestInstallDir)) {
    ledger.SetRegistering(public_key, version);
    ledger.OnAssetReady(public_key, dir, base::Version(version));
    ledger.SetRegistered(public_key);
  }

  const base::DictValue* GetPersistedEntry(
      const std::string& public_key) const {
    return local_state_
        .GetDict(model_execution::prefs::localstate::kManifestAssetLedger)
        .FindDict(public_key);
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

TEST_F(AssetLedgerTest, PersistedInstallNotReadyUntilConfirmed) {
  SeedLedger(base::DictValue().Set(
      "base_key", base::DictValue()
                      .Set("asset_id", "old_base_name")
                      .Set("requested_version", "1.0")
                      .Set("install_state",
                           static_cast<int>(ModelInstallState::kInstalled))));

  Manifest manifest = CreateSingleAssetManifest("base_component", "base_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);

  // Persisted `base_key` is installed on disk via backfill, but not yet
  // confirmed ready in memory.
  EXPECT_TRUE(ledger->GetContext("base_key")->IsInstalledFor("1.0"));
  EXPECT_FALSE(ledger->GetContext("base_key")->IsReadyFor("1.0"));
  EXPECT_EQ(ledger->GetContext("base_key")->GetReadyInstallDir("1.0"),
            std::nullopt);
  EXPECT_TRUE(ledger->GetContext("base_key")->NeedsCleanup());

  const base::FilePath base_dir(FILE_PATH_LITERAL("/tmp/base_v1"));
  InstallAsset(*ledger, "base_key", "1.0", base_dir);
  EXPECT_TRUE(ledger->GetContext("base_key")->IsReadyFor("1.0"));
  EXPECT_EQ(ledger->GetContext("base_key")->GetReadyInstallDir("1.0"),
            base_dir);
}

TEST_F(AssetLedgerTest, InProgressUpgradePreservesInstalledVersionAcrossLoad) {
  Manifest manifest =
      CreateSingleAssetManifest("adapt_component", "adapt_key", "2.0");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "adapt_key", "1.0");

  // Starting an upgrade from v1.0 to v2.0 must not treat v2.0 as installed
  // either in-session or across a restart before v2.0 finishes.
  ledger->SetRegistering("adapt_key", "2.0");
  EXPECT_FALSE(ledger->GetContext("adapt_key")->IsInstalledFor("2.0"));
  EXPECT_EQ(ledger->GetContext("adapt_key")->installed_version(), "1.0");

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  EXPECT_FALSE(reloaded->GetContext("adapt_key")->IsInstalledFor("2.0"));
  EXPECT_EQ(reloaded->GetContext("adapt_key")->installed_version(), "1.0");
  EXPECT_EQ(reloaded->GetContext("adapt_key")->requested_version(), "2.0");

  // Completing v2.0 persists `installed_version` = "2.0" across reload while
  // in-memory readiness resets on reload.
  const base::FilePath adapt_dir(FILE_PATH_LITERAL("/tmp/adapt_v2"));
  ledger->OnAssetReady("adapt_key", adapt_dir, base::Version("2.0"));
  ledger->SetRegistered("adapt_key");
  EXPECT_TRUE(ledger->GetContext("adapt_key")->IsInstalledFor("2.0"));
  EXPECT_TRUE(ledger->GetContext("adapt_key")->IsReadyFor("2.0"));
  EXPECT_EQ(ledger->GetContext("adapt_key")->GetReadyInstallDir("2.0"),
            adapt_dir);

  std::unique_ptr<AssetLedger> reloaded_after_install = LoadLedger(manifest);
  EXPECT_EQ(
      reloaded_after_install->GetContext("adapt_key")->installed_version(),
      "2.0");
  EXPECT_TRUE(
      reloaded_after_install->GetContext("adapt_key")->IsInstalledFor("2.0"));
  EXPECT_FALSE(
      reloaded_after_install->GetContext("adapt_key")->IsReadyFor("2.0"));
}

TEST_F(AssetLedgerTest, LegacyPrefMissingStateAndVersionBackfillsVersion) {
  SeedLedger(base::DictValue().Set("missing_both_key",
                                   base::DictValue()
                                       .Set("asset_id", "missing_both_asset")
                                       .Set("requested_version", "1.0")));

  std::unique_ptr<AssetLedger> ledger = LoadLedger();
  ASSERT_NE(ledger->GetContext("missing_both_key"), nullptr);
  EXPECT_EQ(ledger->GetContext("missing_both_key")->install_state(),
            ModelInstallState::kInstalled);
  EXPECT_EQ(ledger->GetContext("missing_both_key")->installed_version(), "1.0");
}

TEST_F(AssetLedgerTest, LegacyPrefNonInstalledStatesDoNotBackfillVersion) {
  SeedLedger(
      base::DictValue()
          .Set("never_installed_key",
               base::DictValue()
                   .Set("asset_id", "never_installed_asset")
                   .Set("requested_version", "1.0")
                   .Set("install_state",
                        static_cast<int>(ModelInstallState::kNeverInstalled)))
          .Set("uninstalled_key",
               base::DictValue()
                   .Set("asset_id", "uninstalled_asset")
                   .Set("requested_version", "1.0")
                   .Set("install_state",
                        static_cast<int>(ModelInstallState::kUninstalled))));

  std::unique_ptr<AssetLedger> ledger = LoadLedger();
  ASSERT_NE(ledger->GetContext("never_installed_key"), nullptr);
  EXPECT_EQ(ledger->GetContext("never_installed_key")->install_state(),
            ModelInstallState::kNeverInstalled);
  EXPECT_EQ(ledger->GetContext("never_installed_key")->installed_version(),
            std::nullopt);

  ASSERT_NE(ledger->GetContext("uninstalled_key"), nullptr);
  EXPECT_EQ(ledger->GetContext("uninstalled_key")->install_state(),
            ModelInstallState::kUninstalled);
  EXPECT_EQ(ledger->GetContext("uninstalled_key")->installed_version(),
            std::nullopt);
}

TEST_F(AssetLedgerTest,
       LegacyPrefExplicitEmptyInstalledVersionDoesNotBackfill) {
  SeedLedger(base::DictValue().Set(
      "explicit_empty_key",
      base::DictValue()
          .Set("asset_id", "explicit_empty_asset")
          .Set("requested_version", "1.0")
          .Set("installed_version", "")
          .Set("install_state",
               static_cast<int>(ModelInstallState::kInstalled))));

  std::unique_ptr<AssetLedger> ledger = LoadLedger();
  ASSERT_NE(ledger->GetContext("explicit_empty_key"), nullptr);
  EXPECT_EQ(ledger->GetContext("explicit_empty_key")->install_state(),
            ModelInstallState::kInstalled);
  EXPECT_EQ(ledger->GetContext("explicit_empty_key")->installed_version(),
            std::nullopt);
}

TEST_F(AssetLedgerTest,
       SetRegisteredWithoutOnAssetReadyClearsInstalledVersion) {
  SeedLedger(base::DictValue().Set(
      "installed_key",
      base::DictValue()
          .Set("asset_id", "installed_asset")
          .Set("requested_version", "1.0")
          .Set("installed_version", "1.0")
          .Set("install_state",
               static_cast<int>(ModelInstallState::kInstalled))));

  Manifest manifest =
      CreateSingleAssetManifest("installed_asset", "installed_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  EXPECT_EQ(ledger->GetContext("installed_key")->installed_version(), "1.0");

  // Completing registration without a preceding `OnAssetReady()` means nothing
  // was found on disk, so stale `installed_version` is cleared and persisted as
  // "" (preventing legacy backfill on reload).
  ledger->SetRegistering("installed_key", "1.0");
  ledger->SetRegistered("installed_key");
  EXPECT_EQ(ledger->GetContext("installed_key")->installed_version(),
            std::nullopt);

  std::unique_ptr<AssetLedger> reloaded = LoadLedger();
  EXPECT_EQ(reloaded->GetContext("installed_key")->installed_version(),
            std::nullopt);
}

TEST_F(AssetLedgerTest, AbsentAssetDownloadsAfterRegistrationAndRetries) {
  Manifest manifest = CreateSingleAssetManifest("asset_a", "key_a");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);

  ledger->SetRegistering("key_a", "1.0");
  EXPECT_TRUE(ledger->GetContext("key_a")->is_registering());
  EXPECT_FALSE(ledger->GetContext("key_a")->is_registered());
  ledger->SetRegistered("key_a");
  EXPECT_FALSE(ledger->GetContext("key_a")->is_registering());
  EXPECT_TRUE(ledger->GetContext("key_a")->is_registered());
  EXPECT_FALSE(ledger->GetContext("key_a")->IsReady());
  EXPECT_FALSE(ledger->GetContext("key_a")->HasConfirmedInstall());

  ledger->SetOnDemandDownloading("key_a");
  EXPECT_TRUE(ledger->GetContext("key_a")->is_downloading_on_demand());
  EXPECT_FALSE(
      ledger->OnDownloadIncomplete("key_a", /*is_connection_metered=*/false));
  EXPECT_FALSE(ledger->GetContext("key_a")->is_downloading_on_demand());

  const base::FilePath dir_a(FILE_PATH_LITERAL("/tmp/a_v1"));
  ledger->SetOnDemandDownloading("key_a");
  ledger->OnAssetReady("key_a", dir_a, base::Version("1.0"));
  EXPECT_TRUE(ledger->GetContext("key_a")->is_registered());
  EXPECT_FALSE(ledger->GetContext("key_a")->is_downloading_on_demand());
  EXPECT_TRUE(ledger->GetContext("key_a")->IsReady());
  EXPECT_TRUE(ledger->GetContext("key_a")->HasConfirmedInstall());
}

TEST_F(AssetLedgerTest, AlreadyOnDiskNotifiesReadyBeforeRegistered) {
  Manifest manifest = CreateSingleAssetManifest("asset_b", "key_b");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);

  // Already on disk during registration: `OnAssetReady()` runs before
  // `InstallerRegistered()` (`SetRegistered()`). `SetRegistered()` must
  // preserve the confirmed install and clear `is_registering()`.
  ledger->SetRegistering("key_b", "1.0");
  const base::FilePath dir_b(FILE_PATH_LITERAL("/tmp/b_v1"));
  ledger->OnAssetReady("key_b", dir_b, base::Version("1.0"));
  EXPECT_TRUE(ledger->GetContext("key_b")->is_registering());
  EXPECT_FALSE(ledger->GetContext("key_b")->is_registered());
  EXPECT_TRUE(ledger->GetContext("key_b")->IsReadyFor("1.0"));

  ledger->SetRegistered("key_b");
  EXPECT_FALSE(ledger->GetContext("key_b")->is_registering());
  EXPECT_TRUE(ledger->GetContext("key_b")->is_registered());
  EXPECT_TRUE(ledger->GetContext("key_b")->IsReadyFor("1.0"));
  ASSERT_TRUE(ledger->GetContext("key_b")->confirmed_install().has_value());
  EXPECT_EQ(ledger->GetContext("key_b")->confirmed_install()->dir, dir_b);
}

TEST_F(AssetLedgerTest, UpgradeRetainsOlderConfirmedInstallUntilNewReady) {
  Manifest manifest = CreateSingleAssetManifest("asset_a", "key_a", "2.0");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  const base::FilePath dir_a(FILE_PATH_LITERAL("/tmp/a_v1"));
  InstallAsset(*ledger, "key_a", "1.0", dir_a);

  // Component Updater reports `OnAssetReady()` for older v1.0 before
  // `InstallerRegistered()` (`SetRegistered()`) for v2.0. The older version is
  // not ready for v2.0 and stays available as a confirmed install while v2.0
  // downloads.
  ledger->SetRegistering("key_a", "2.0");
  ledger->OnAssetReady("key_a", dir_a, base::Version("1.0"));
  EXPECT_TRUE(ledger->GetContext("key_a")->is_registering());
  EXPECT_FALSE(ledger->GetContext("key_a")->IsReady());
  EXPECT_TRUE(ledger->GetContext("key_a")->HasConfirmedInstall());

  ledger->SetRegistered("key_a");
  EXPECT_TRUE(ledger->GetContext("key_a")->is_registered());
  EXPECT_FALSE(ledger->GetContext("key_a")->is_registering());
  ASSERT_TRUE(ledger->GetContext("key_a")->confirmed_install().has_value());
  EXPECT_EQ(ledger->GetContext("key_a")->confirmed_install()->dir, dir_a);
  EXPECT_EQ(ledger->GetContext("key_a")->installed_version(), "1.0");
  EXPECT_FALSE(ledger->GetContext("key_a")->IsReadyFor("2.0"));
  EXPECT_FALSE(ledger->GetContext("key_a")->IsInstalledFor("2.0"));
}

TEST_F(AssetLedgerTest,
       MismatchedOnAssetReadyClearsReadinessAndPersistsVersion) {
  Manifest manifest = CreateSingleAssetManifest("asset_b", "key_b");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  const base::FilePath dir_b(FILE_PATH_LITERAL("/tmp/b_v1"));
  InstallAsset(*ledger, "key_b", "1.0", dir_b);

  // A mismatched `OnAssetReady()` arriving on an already-ready component makes
  // `IsReady()` false while staying registered and persists the new
  // `installed_version` even though `install_state` was already `kInstalled`.
  ledger->OnAssetReady("key_b", dir_b, base::Version("2.0"));
  EXPECT_TRUE(ledger->GetContext("key_b")->is_registered());
  EXPECT_FALSE(ledger->GetContext("key_b")->IsReady());
  EXPECT_EQ(ledger->GetContext("key_b")->installed_version(), "2.0");
  const base::DictValue* persisted_b = GetPersistedEntry("key_b");
  ASSERT_NE(persisted_b, nullptr);
  EXPECT_EQ(persisted_b->FindStr("installed_version"), "2.0");
}

TEST_F(
    AssetLedgerTest,
    MismatchedOnAssetReadyDuringForegroundDownloadKeepsDownloadingAndRetries) {
  Manifest manifest = CreateSingleAssetManifest("asset_a", "key_a", "2.0");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  ledger->SetRegistering("key_a", "2.0");
  ledger->SetRegistered("key_a");
  ledger->SetOnDemandDownloading("key_a");
  ASSERT_TRUE(ledger->GetContext("key_a")->is_downloading_on_demand());

  // Receiving an older/mismatched version while an on-demand download for v2.0
  // is active must preserve `is_downloading_on_demand()` so the subsequent
  // `OnDownloadIncomplete()` clears it and arms retry backoff.
  ledger->OnAssetReady("key_a", base::FilePath(kTestInstallDir),
                       base::Version("1.0"));
  EXPECT_TRUE(ledger->GetContext("key_a")->is_downloading_on_demand());
  EXPECT_FALSE(ledger->GetContext("key_a")->IsReady());
  EXPECT_EQ(ledger->GetContext("key_a")->installed_version(), "1.0");

  EXPECT_FALSE(
      ledger->OnDownloadIncomplete("key_a", /*is_connection_metered=*/false));
  EXPECT_FALSE(ledger->GetContext("key_a")->is_downloading_on_demand());
  EXPECT_TRUE(ledger->GetContext("key_a")->retry_backoff().IsActive());
}

TEST_F(AssetLedgerTest, FromValueSanitizesCorruptPrefCombinations) {
  base::DictValue entries;
  entries.Set(
      "empty_requested_key",
      base::DictValue()
          .Set("asset_id", "asset_a")
          .Set("requested_version", "")
          .Set("installed_version", "1.0")
          .Set("install_state", static_cast<int>(ModelInstallState::kInstalled))
          .Set("pending_uninstall_obsolete", true));
  entries.Set("uninstalling_with_installed_key",
              base::DictValue()
                  .Set("asset_id", "asset_b")
                  .Set("requested_version", "uninstalling")
                  .Set("installed_version", "1.0")
                  .Set("install_state",
                       static_cast<int>(ModelInstallState::kInstalled)));
  entries.Set("invalid_state_key", base::DictValue()
                                       .Set("asset_id", "asset_c")
                                       .Set("requested_version", "1.0")
                                       .Set("installed_version", "1.0")
                                       .Set("install_state", 999));
  SeedLedger(std::move(entries));

  std::unique_ptr<AssetLedger> ledger = LoadLedger();

  const ComponentContext* empty_requested =
      ledger->GetContext("empty_requested_key");
  ASSERT_NE(empty_requested, nullptr);
  EXPECT_EQ(empty_requested->installed_version(), std::nullopt);
  EXPECT_FALSE(empty_requested->NeedsCleanup());

  const ComponentContext* uninstalling =
      ledger->GetContext("uninstalling_with_installed_key");
  ASSERT_NE(uninstalling, nullptr);
  EXPECT_EQ(uninstalling->installed_version(), std::nullopt);
  EXPECT_TRUE(uninstalling->NeedsCleanup());

  const ComponentContext* invalid_state =
      ledger->GetContext("invalid_state_key");
  ASSERT_NE(invalid_state, nullptr);
  EXPECT_EQ(invalid_state->install_state(), ModelInstallState::kNeverInstalled);
  EXPECT_EQ(invalid_state->installed_version(), "1.0");
}

TEST_F(AssetLedgerTest, InterruptedObsoleteUninstallPreservesObsoleteState) {
  Manifest manifest =
      CreateSingleAssetManifest("obsolete_asset", "obsolete_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "obsolete_key", "1.0");

  ledger->SetUninstalling("obsolete_key", Manifest::UninstallReason::kObsolete);
  ASSERT_NE(GetPersistedEntry("obsolete_key"), nullptr);
  EXPECT_EQ(
      GetPersistedEntry("obsolete_key")->FindBool("pending_uninstall_obsolete"),
      true);

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  EXPECT_TRUE(reloaded->GetContext("obsolete_key")->NeedsCleanup());
  EXPECT_FALSE(reloaded->GetContext("obsolete_key")->IsInstalledFor("1.0"));
  reloaded->SetUninstalling(
      "obsolete_key",
      Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir);
  EXPECT_TRUE(reloaded->SetUninstallComplete("obsolete_key"));
  EXPECT_EQ(reloaded->GetContext("obsolete_key")->install_state(),
            ModelInstallState::kUninstalledObsolete);
  EXPECT_EQ(
      GetPersistedEntry("obsolete_key")->FindBool("pending_uninstall_obsolete"),
      std::nullopt);
}

TEST_F(AssetLedgerTest,
       InterruptedTargetVersionChangedUninstallPreservesObsoleteState) {
  Manifest manifest =
      CreateSingleAssetManifest("upgraded_asset", "upgraded_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "upgraded_key", "1.0");

  ledger->SetUninstalling("upgraded_key",
                          Manifest::UninstallReason::kTargetVersionChanged);
  ASSERT_NE(GetPersistedEntry("upgraded_key"), nullptr);
  EXPECT_EQ(
      GetPersistedEntry("upgraded_key")->FindBool("pending_uninstall_obsolete"),
      true);

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  reloaded->SetUninstalling(
      "upgraded_key",
      Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir);
  EXPECT_TRUE(reloaded->SetUninstallComplete("upgraded_key"));
  EXPECT_EQ(reloaded->GetContext("upgraded_key")->install_state(),
            ModelInstallState::kUninstalledObsolete);
}

TEST_F(AssetLedgerTest, InterruptedObsoleteUninstallIgnoresNewReasonOnResume) {
  Manifest manifest =
      CreateSingleAssetManifest("obsolete_asset", "obsolete_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "obsolete_key", "1.0");

  ledger->SetUninstalling("obsolete_key", Manifest::UninstallReason::kObsolete);

  // Resuming under an uninstall-manifest reason (e.g. `kInsufficientDisk`)
  // still preserves `kUninstalledObsolete`.
  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  reloaded->SetUninstalling("obsolete_key",
                            Manifest::UninstallReason::kInsufficientDisk);
  EXPECT_TRUE(reloaded->SetUninstallComplete("obsolete_key"));
  EXPECT_EQ(reloaded->GetContext("obsolete_key")->install_state(),
            ModelInstallState::kUninstalledObsolete);
}

TEST_F(AssetLedgerTest, InterruptedObsoleteUninstallSurvivesMultipleRestarts) {
  Manifest manifest =
      CreateSingleAssetManifest("obsolete_asset", "obsolete_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "obsolete_key", "1.0");

  ledger->SetUninstalling("obsolete_key", Manifest::UninstallReason::kObsolete);

  std::unique_ptr<AssetLedger> second_run = LoadLedger(manifest);
  second_run->SetUninstalling("obsolete_key",
                              Manifest::UninstallReason::kInsufficientDisk);

  std::unique_ptr<AssetLedger> third_run = LoadLedger(manifest);
  third_run->SetUninstalling(
      "obsolete_key",
      Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir);
  EXPECT_TRUE(third_run->SetUninstallComplete("obsolete_key"));
  EXPECT_EQ(third_run->GetContext("obsolete_key")->install_state(),
            ModelInstallState::kUninstalledObsolete);
}

TEST_F(AssetLedgerTest, InterruptedUserUninstallPreservesNonObsoleteState) {
  Manifest manifest = CreateSingleAssetManifest("user_asset", "user_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "user_key", "1.0");

  ledger->SetUninstalling("user_key",
                          Manifest::UninstallReason::kUserRequested);

  // Resuming an interrupted user-requested uninstall keeps the non-obsolete
  // disposition even if a newer manifest classifies the asset as obsolete.
  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  reloaded->SetUninstalling("user_key", Manifest::UninstallReason::kObsolete);
  EXPECT_TRUE(reloaded->SetUninstallComplete("user_key"));
  EXPECT_EQ(reloaded->GetContext("user_key")->install_state(),
            ModelInstallState::kUninstalled);
}

TEST_F(AssetLedgerTest,
       InterruptedObsoleteUninstallOfNeverInstalledAssetStaysNeverInstalled) {
  Manifest manifest = CreateSingleAssetManifest("pending_asset", "pending_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  ledger->SetRegistering("pending_key", "1.0");
  ledger->SetRegistered("pending_key");
  ledger->SetUninstalling("pending_key", Manifest::UninstallReason::kObsolete);

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  reloaded->SetUninstalling(
      "pending_key",
      Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir);
  EXPECT_FALSE(reloaded->SetUninstallComplete("pending_key"));
  EXPECT_EQ(reloaded->GetContext("pending_key")->install_state(),
            ModelInstallState::kNeverInstalled);
}

TEST_F(AssetLedgerTest, ReregisteringClearsInterruptedObsoleteDisposition) {
  Manifest manifest =
      CreateSingleAssetManifest("reinstall_asset", "reinstall_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "reinstall_key", "1.0");

  ledger->SetUninstalling("reinstall_key",
                          Manifest::UninstallReason::kTargetVersionChanged);
  ASSERT_NE(GetPersistedEntry("reinstall_key"), nullptr);
  EXPECT_EQ(GetPersistedEntry("reinstall_key")
                ->FindBool("pending_uninstall_obsolete"),
            true);

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  reloaded->SetRegistering("reinstall_key", "1.0");
  EXPECT_EQ(GetPersistedEntry("reinstall_key")
                ->FindBool("pending_uninstall_obsolete"),
            std::nullopt);

  reloaded->OnAssetReady("reinstall_key", base::FilePath(kTestInstallDir),
                         base::Version("1.0"));
  // Calling `SetUninstallComplete()` directly simulates an external uninstall
  // without first resetting `pending_uninstall_obsolete_` via
  // `SetUninstalling()`.
  EXPECT_TRUE(reloaded->SetUninstallComplete("reinstall_key"));
  EXPECT_EQ(reloaded->GetContext("reinstall_key")->install_state(),
            ModelInstallState::kUninstalled);
}

TEST_F(AssetLedgerTest, LoadIgnoresStalePendingUninstallObsoleteOnActiveEntry) {
  base::DictValue entries;
  entries.Set(
      "active_key",
      base::DictValue()
          .Set("asset_id", "active_asset")
          .Set("requested_version", "1.0")
          .Set("install_state", static_cast<int>(ModelInstallState::kInstalled))
          .Set("pending_uninstall_obsolete", true));
  SeedLedger(std::move(entries));

  Manifest manifest = CreateSingleAssetManifest("active_asset", "active_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);

  // Stale `pending_uninstall_obsolete: true` on an active entry is ignored and
  // dropped on save.
  EXPECT_TRUE(ledger->SetUninstallComplete("active_key"));
  ASSERT_NE(GetPersistedEntry("active_key"), nullptr);
  EXPECT_EQ(
      GetPersistedEntry("active_key")->FindBool("pending_uninstall_obsolete"),
      std::nullopt);
  EXPECT_EQ(ledger->GetContext("active_key")->install_state(),
            ModelInstallState::kUninstalled);
}

TEST_F(AssetLedgerTest,
       LoadDefaultsMissingOrMalformedPendingUninstallObsoleteToNonObsolete) {
  base::DictValue entries;
  entries.Set(
      "non_bool_key",
      base::DictValue()
          .Set("asset_id", "non_bool_asset")
          .Set("requested_version", "uninstalling")
          .Set("install_state", static_cast<int>(ModelInstallState::kInstalled))
          .Set("pending_uninstall_obsolete", "true"));
  entries.Set("legacy_key",
              base::DictValue()
                  .Set("asset_id", "legacy_asset")
                  .Set("requested_version", "uninstalling")
                  .Set("install_state",
                       static_cast<int>(ModelInstallState::kInstalled)));
  SeedLedger(std::move(entries));

  Manifest manifest =
      CreateSingleAssetManifest("non_bool_asset", "non_bool_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  for (const std::string& key : {"non_bool_key", "legacy_key"}) {
    SCOPED_TRACE(key);
    ledger->SetUninstalling(
        key, Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir);
    EXPECT_TRUE(ledger->SetUninstallComplete(key));
    EXPECT_EQ(ledger->GetContext(key)->install_state(),
              ModelInstallState::kUninstalled);
  }
}

TEST_F(AssetLedgerTest, SetOrphanedWithValidVersionPersistsInstalledState) {
  Manifest manifest = CreateSingleAssetManifest("valid_asset", "valid_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);

  ledger->SetOrphaned("valid_key", base::Version("1.0"));
  EXPECT_TRUE(ledger->GetContext("valid_key")->IsInstalledFor("1.0"));
  EXPECT_FALSE(ledger->GetContext("valid_key")->IsReady());
  EXPECT_TRUE(ledger->GetContext("valid_key")->NeedsCleanup());
  EXPECT_EQ(ledger->GetContext("valid_key")->install_state(),
            ModelInstallState::kInstalled);

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  EXPECT_EQ(reloaded->GetContext("valid_key")->installed_version(), "1.0");
  EXPECT_TRUE(reloaded->GetContext("valid_key")->IsInstalledFor("1.0"));
}

TEST_F(AssetLedgerTest, SetOrphanedWithoutVersionMarksCleanupOnly) {
  Manifest manifest = CreateSingleAssetManifest("corrupt_asset", "corrupt_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);

  ledger->SetOrphaned("corrupt_key", std::nullopt);
  EXPECT_FALSE(ledger->GetContext("corrupt_key")->IsInstalledFor("1.0"));
  EXPECT_TRUE(ledger->GetContext("corrupt_key")->NeedsCleanup());
  EXPECT_FALSE(ledger->GetContext("corrupt_key")->HasValidRequestedVersion());
  EXPECT_EQ(ledger->GetContext("corrupt_key")->installed_version(),
            std::nullopt);
  EXPECT_EQ(ledger->GetContext("corrupt_key")->install_state(),
            ModelInstallState::kNeverInstalled);

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  EXPECT_FALSE(reloaded->GetContext("corrupt_key")->HasValidRequestedVersion());
  EXPECT_TRUE(reloaded->GetContext("corrupt_key")->NeedsCleanup());
  EXPECT_EQ(reloaded->GetContext("corrupt_key")->install_state(),
            ModelInstallState::kNeverInstalled);
}

}  // namespace
}  // namespace optimization_guide
