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

  std::unique_ptr<AssetLedger> LoadLedger(const Manifest& manifest) {
    auto ledger = std::make_unique<AssetLedger>(local_state_);
    ledger->Load();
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

  void InstallAsset(AssetLedger& ledger,
                    const std::string& public_key,
                    const std::string& version) {
    AssetLedger::ComponentContext* context = ledger.GetContext(public_key);
    ASSERT_NE(context, nullptr);
    context->SetRegistering(version);
    context->SetReady(base::FilePath(kTestInstallDir), base::Version(version));
    ledger.SaveContexts({public_key});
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

TEST_F(AssetLedgerTest, InterruptedObsoleteUninstallPreservesObsoleteState) {
  Manifest manifest =
      CreateSingleAssetManifest("obsolete_asset", "obsolete_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "obsolete_key", "1.0");

  ledger->GetContext("obsolete_key")
      ->SetUninstalling(Manifest::UninstallReason::kObsolete);
  ledger->SaveContexts({"obsolete_key"});
  ASSERT_NE(GetPersistedEntry("obsolete_key"), nullptr);
  EXPECT_EQ(
      GetPersistedEntry("obsolete_key")->FindBool("pending_uninstall_obsolete"),
      true);

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  EXPECT_TRUE(reloaded->GetContext("obsolete_key")->NeedsCleanup());
  reloaded->GetContext("obsolete_key")
      ->SetUninstalling(
          Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir);
  EXPECT_TRUE(reloaded->GetContext("obsolete_key")->SetUninstallComplete());
  reloaded->SaveContexts({"obsolete_key"});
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

  ledger->GetContext("upgraded_key")
      ->SetUninstalling(Manifest::UninstallReason::kTargetVersionChanged);
  ledger->SaveContexts({"upgraded_key"});
  ASSERT_NE(GetPersistedEntry("upgraded_key"), nullptr);
  EXPECT_EQ(
      GetPersistedEntry("upgraded_key")->FindBool("pending_uninstall_obsolete"),
      true);

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  reloaded->GetContext("upgraded_key")
      ->SetUninstalling(
          Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir);
  EXPECT_TRUE(reloaded->GetContext("upgraded_key")->SetUninstallComplete());
  EXPECT_EQ(reloaded->GetContext("upgraded_key")->install_state(),
            ModelInstallState::kUninstalledObsolete);
}

TEST_F(AssetLedgerTest, InterruptedObsoleteUninstallIgnoresNewReasonOnResume) {
  Manifest manifest =
      CreateSingleAssetManifest("obsolete_asset", "obsolete_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "obsolete_key", "1.0");

  ledger->GetContext("obsolete_key")
      ->SetUninstalling(Manifest::UninstallReason::kObsolete);
  ledger->SaveContexts({"obsolete_key"});

  // Resuming under an uninstall-manifest reason (e.g. `kInsufficientDisk`)
  // still preserves `kUninstalledObsolete`.
  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  reloaded->GetContext("obsolete_key")
      ->SetUninstalling(Manifest::UninstallReason::kInsufficientDisk);
  EXPECT_TRUE(reloaded->GetContext("obsolete_key")->SetUninstallComplete());
  EXPECT_EQ(reloaded->GetContext("obsolete_key")->install_state(),
            ModelInstallState::kUninstalledObsolete);
}

TEST_F(AssetLedgerTest, InterruptedObsoleteUninstallSurvivesMultipleRestarts) {
  Manifest manifest =
      CreateSingleAssetManifest("obsolete_asset", "obsolete_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "obsolete_key", "1.0");

  ledger->GetContext("obsolete_key")
      ->SetUninstalling(Manifest::UninstallReason::kObsolete);
  ledger->SaveContexts({"obsolete_key"});

  std::unique_ptr<AssetLedger> second_run = LoadLedger(manifest);
  second_run->GetContext("obsolete_key")
      ->SetUninstalling(Manifest::UninstallReason::kInsufficientDisk);
  second_run->SaveContexts({"obsolete_key"});

  std::unique_ptr<AssetLedger> third_run = LoadLedger(manifest);
  third_run->GetContext("obsolete_key")
      ->SetUninstalling(
          Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir);
  EXPECT_TRUE(third_run->GetContext("obsolete_key")->SetUninstallComplete());
  EXPECT_EQ(third_run->GetContext("obsolete_key")->install_state(),
            ModelInstallState::kUninstalledObsolete);
}

TEST_F(AssetLedgerTest, InterruptedUserUninstallPreservesNonObsoleteState) {
  Manifest manifest = CreateSingleAssetManifest("user_asset", "user_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "user_key", "1.0");

  ledger->GetContext("user_key")
      ->SetUninstalling(Manifest::UninstallReason::kUserRequested);
  ledger->SaveContexts({"user_key"});

  // Resuming an interrupted user-requested uninstall keeps the non-obsolete
  // disposition even if a newer manifest classifies the asset as obsolete.
  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  reloaded->GetContext("user_key")
      ->SetUninstalling(Manifest::UninstallReason::kObsolete);
  EXPECT_TRUE(reloaded->GetContext("user_key")->SetUninstallComplete());
  EXPECT_EQ(reloaded->GetContext("user_key")->install_state(),
            ModelInstallState::kUninstalled);
}

TEST_F(AssetLedgerTest,
       InterruptedObsoleteUninstallOfNeverInstalledAssetStaysNeverInstalled) {
  Manifest manifest = CreateSingleAssetManifest("pending_asset", "pending_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  ledger->GetContext("pending_key")->SetRegistering("1.0");
  ledger->GetContext("pending_key")->SetRegistered();
  ledger->GetContext("pending_key")
      ->SetUninstalling(Manifest::UninstallReason::kObsolete);
  ledger->SaveContexts({"pending_key"});

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  reloaded->GetContext("pending_key")
      ->SetUninstalling(
          Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir);
  EXPECT_FALSE(reloaded->GetContext("pending_key")->SetUninstallComplete());
  EXPECT_EQ(reloaded->GetContext("pending_key")->install_state(),
            ModelInstallState::kNeverInstalled);
}

TEST_F(AssetLedgerTest, ReregisteringClearsInterruptedObsoleteDisposition) {
  Manifest manifest =
      CreateSingleAssetManifest("reinstall_asset", "reinstall_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);
  InstallAsset(*ledger, "reinstall_key", "1.0");

  ledger->GetContext("reinstall_key")
      ->SetUninstalling(Manifest::UninstallReason::kTargetVersionChanged);
  ledger->SaveContexts({"reinstall_key"});
  ASSERT_NE(GetPersistedEntry("reinstall_key"), nullptr);
  EXPECT_EQ(GetPersistedEntry("reinstall_key")
                ->FindBool("pending_uninstall_obsolete"),
            true);

  std::unique_ptr<AssetLedger> reloaded = LoadLedger(manifest);
  reloaded->GetContext("reinstall_key")->SetRegistering("1.0");
  reloaded->SaveContexts({"reinstall_key"});
  EXPECT_EQ(GetPersistedEntry("reinstall_key")
                ->FindBool("pending_uninstall_obsolete"),
            std::nullopt);

  reloaded->GetContext("reinstall_key")
      ->SetReady(base::FilePath(kTestInstallDir), base::Version("1.0"));
  // Calling `SetUninstallComplete()` directly simulates an external uninstall
  // without first resetting `pending_uninstall_obsolete_` via
  // `SetUninstalling()`.
  EXPECT_TRUE(reloaded->GetContext("reinstall_key")->SetUninstallComplete());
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
  local_state_.SetDict(model_execution::prefs::localstate::kManifestAssetLedger,
                       std::move(entries));

  Manifest manifest = CreateSingleAssetManifest("active_asset", "active_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);

  // Stale `pending_uninstall_obsolete: true` on an active entry is ignored and
  // dropped on save.
  ledger->SaveContexts({"active_key"});
  ASSERT_NE(GetPersistedEntry("active_key"), nullptr);
  EXPECT_EQ(
      GetPersistedEntry("active_key")->FindBool("pending_uninstall_obsolete"),
      std::nullopt);
  EXPECT_TRUE(ledger->GetContext("active_key")->SetUninstallComplete());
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
  local_state_.SetDict(model_execution::prefs::localstate::kManifestAssetLedger,
                       std::move(entries));

  Manifest manifest =
      CreateSingleAssetManifest("non_bool_asset", "non_bool_key");
  std::unique_ptr<AssetLedger> ledger = LoadLedger(manifest);

  for (const std::string& key : {"non_bool_key", "legacy_key"}) {
    SCOPED_TRACE(key);
    ledger->GetContext(key)->SetUninstalling(
        Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir);
    EXPECT_TRUE(ledger->GetContext(key)->SetUninstallComplete());
    EXPECT_EQ(ledger->GetContext(key)->install_state(),
              ModelInstallState::kUninstalled);
  }
}

}  // namespace
}  // namespace optimization_guide
