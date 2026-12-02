// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_WEB_APP_DATABASE_H_
#define CHROME_BROWSER_WEB_APPLICATIONS_WEB_APP_DATABASE_H_

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "chrome/browser/web_applications/proto/web_app.pb.h"
#include "chrome/browser/web_applications/proto/web_app_database_metadata.pb.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "components/sync/model/data_type_store.h"
#include "components/sync/protocol/web_app_specifics.pb.h"
#include "components/webapps/common/web_app_id.h"
#include "url/gurl.h"
namespace syncer {
class ModelError;
class MetadataBatch;
class MetadataChangeList;
}  // namespace syncer

namespace web_app {
class AbstractWebAppDatabaseFactory;
class PersistableLog;
class WebApp;
struct RegistryUpdateData;

// LINT.IfChange(WebAppDatabaseOpenResult)
enum class WebAppDatabaseOpenResult {
  kSuccess = 0,
  // There was an error opening the database, so no datastore was created.
  kOpenError = 1,
  // There was an error reading in all of the initial web app data to populate
  // the registry.
  kReadError = 2,
  // A database downgrade was detected via the database version, and the state
  // must be reset.
  kDowngradeDetected = 3,
  kMaxValue = kDowngradeDetected,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/webapps/enums.xml:WebAppDatabaseOpenResult)

// Anomalies encountered during the v7-to-v8 database migration into
// `ManagementData`. These values are persisted to logs. Entries should not be
// renumbered and numeric values should never be reused.
//
// LINT.IfChange(ManagementDataMigrationAnomaly)
enum class ManagementDataMigrationAnomaly {
  kDeprecatedFieldsWithManagementDataPresent = 0,
  kOrphanedExternalConfigWithoutSources = 1,
  kUnknownManagementType = 2,
  kConfigForInactiveSource = 3,
  kConfigForDisallowedSource = 4,
  kDuplicateConfigEntry = 5,
  kInvalidInstallUrl = 6,
  kDisallowedPlaceholder = 7,
  kEmptyAdditionalPolicyId = 8,
  kDisallowedAdditionalPolicyIds = 9,
  kMaxValue = kDisallowedAdditionalPolicyIds,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/webapps/enums.xml:WebAppManagementDataMigrationAnomaly)

namespace proto {
class WebApp;
}  // namespace proto

// Exclusively used from the UI thread.
class WebAppDatabase {
 public:
  using ReportErrorCallback =
      base::RepeatingCallback<void(const syncer::ModelError&)>;

  static constexpr std::string_view kDatabaseMetadataKey = "DATABASE_METADATA";

  WebAppDatabase(AbstractWebAppDatabaseFactory* database_factory,
                 ReportErrorCallback error_callback);
  WebAppDatabase(const WebAppDatabase&) = delete;
  WebAppDatabase& operator=(const WebAppDatabase&) = delete;
  ~WebAppDatabase();

  // Returns nullptr if OpenDatabase() has not been called yet.
  const PersistableLog* log() const;

  void SetProvider(base::PassKey<WebAppProvider>, WebAppProvider& provider);
  using RegistryOpenedCallback = base::OnceCallback<void(
      Registry registry,
      std::unique_ptr<syncer::MetadataBatch> metadata_batch,
      WebAppDatabaseOpenResult result,
      std::vector<std::pair<webapps::AppId, GURL>> salvaged_apps)>;
  // Open existing or create new DB. Read all data and return it via callback.
  void OpenDatabase(RegistryOpenedCallback callback);

  using CompletionCallback = base::OnceCallback<void(bool success)>;
  void Write(const RegistryUpdateData& update_data,
             std::unique_ptr<syncer::MetadataChangeList> metadata_change_list,
             CompletionCallback callback);

  bool is_opened() const { return opened_; }

  // Returns the version that the database will be migrated to when opened.
  // - No version/version 0 is the original version.
  // - Version 1 introduces the UserInstalled install source, migration between
  //   0 and 1 add or remove this source.
  // - Version 2 migrates shortcut apps to DIY apps, ensures platform user
  //   display mode is set, and fixes partial install state inconsistencies.
  // - Version 3 migrates deprecated launch handler fields to client_mode,
  //   removes query/ref from scope, and ensures relative_manifest_id exists
  //   without fragments.
  // - Version 4 initializes `pending_update_info.was_ignored` to `false` if
  //   unset.
  // - Version 5 clears corrupted icon metadata in `pending_update_info`.
  // - Version 6 migrates deprecated `display_mode_override` to
  //   `display_overrides`.
  // - Version 7 updates `scope` to `start_url.GetWithoutFilename()` if
  //   `start_url` is not in scope.
  // - Version 8 migrates `sources` and `management_to_external_config_info`
  //   into per-source `management_data`.
  static int GetCurrentDatabaseVersion();

  void SetDatabaseVersionForTesting(int version, base::OnceClosure callback);

 private:
  struct ProtobufState {
    ProtobufState();
    ~ProtobufState();
    ProtobufState(ProtobufState&&);
    ProtobufState& operator=(ProtobufState&&);

    proto::DatabaseMetadata metadata;
    base::flat_map<webapps::AppId, proto::WebApp> apps;
  };

  ProtobufState ParseProtobufs(
      const syncer::DataTypeStore::RecordList& data_records) const;

  enum class MigrationResult {
    kSuccess,
    kDowngradeDetected,
  };

  MigrationResult MigrateDatabase(ProtobufState& state);
  void MigrateInstallSourceAddUserInstalled(
      ProtobufState& state,
      std::set<webapps::AppId>& changed_apps);
  // Migrates apps that were created as shortcuts (empty scope or installed via
  // "Create shortcut") to be DIY apps with a valid scope derived from the start
  // URL.
  void MigrateShortcutAppsToDiyApps(ProtobufState& state,
                                    std::set<webapps::AppId>& changed_apps);
  // Ensures that the user display mode is set for the current platform in the
  // sync proto. If it's missing, it derives it from the other platform's
  // setting or defaults to STANDALONE.
  void MigrateDefaultDisplayModeToPlatformDisplayMode(
      ProtobufState& state,
      std::set<webapps::AppId>& changed_apps);
  // Corrects the install_state for apps that claim OS integration but lack the
  // necessary OS integration state data.
  void MigratePartiallyInstalledAppsToCorrectState(
      ProtobufState& state,
      std::set<webapps::AppId>& changed_apps);
  // Migrates deprecated launch handler fields (`route_to`,
  // `navigate_existing_client`) to the `client_mode` field. Also handles the
  // `client_mode_valid_and_specified` field correctly.
  void MigrateDeprecatedLaunchHandlerToClientMode(
      ProtobufState& state,
      std::set<webapps::AppId>& changed_apps);
  // Migrates the `scope` field by removing any query or ref components.
  void MigrateScopeToRemoveRefAndQuery(ProtobufState& state,
                                       std::set<webapps::AppId>& changed_apps);
  // Ensures the `relative_manifest_id` field exists and does not contain URL
  // fragments. Populates it from the start_url if missing. Records a histogram
  // if an existing fragment needed removal.
  void MigrateToRelativeManifestIdNoFragment(
      ProtobufState& state,
      std::set<webapps::AppId>& changed_apps);

  // Ensures that `pending_update_info.was_ignored` field exists and is default
  // initialized to `false`.
  void MigratePendingUpdateInfoWasIgnored(
      ProtobufState& state,
      std::set<webapps::AppId>& changed_apps);

  // Ensures that if the icon metadata for a pending update is corrupted for the
  // web app, then the icon metadata is cleared. A pending update containing
  // icons is considered to be corrupt if either of the following conditions are
  // true:
  // 1. If manifest_icons exist, but the downloaded_manifest_icons is empty (and
  // vice-versa).
  // 2. If trusted_icons exist, but the downloaded_trusted_icons is empty (and
  // vice-versa).
  // 3. If the data in the icons are corrupt, like they have missing urls or
  // purposes.
  // 4. If the data in the downloaded_<X> fields are corrupt, like missing sizes
  // or purposes.
  void MigratePendingUpdateInfoClearIconMetadataIfCorrupted(
      ProtobufState& state,
      std::set<webapps::AppId>& changed_apps);

  // Migrates the deprecated `display_mode_override` field to the new
  // `display_overrides` field.
  void MigrateDisplayModeOverrideToDisplayOverrides(
      ProtobufState& state,
      std::set<webapps::AppId>& changed_apps);

  // Migration: If start_url is not in scope, sets scope to
  // start_url.GetWithoutFilename().
  void MigrateScopeToStartUrlGetWithoutFilenameIfInvalid(
      ProtobufState& state,
      std::set<webapps::AppId>& changed_apps);

  // Migrates deprecated `sources` and `management_to_external_config_info`
  // fields into per-source `management_data`, stripping ignored legacy config
  // anomalies, preserving rejection of unparsable records, and recording
  // anomalies to UMA and `log_`.
  void MigrateSourcesAndExternalConfigToManagementData(
      ProtobufState& state,
      std::set<webapps::AppId>& changed_apps);

  void OnDatabaseOpened(RegistryOpenedCallback callback,
                        const std::optional<syncer::ModelError>& error,
                        std::unique_ptr<syncer::DataTypeStore> store);

  void OnAllDataAndMetadataRead(
      RegistryOpenedCallback callback,
      const std::optional<syncer::ModelError>& error,
      std::unique_ptr<syncer::DataTypeStore::RecordList> data_records,
      std::unique_ptr<syncer::MetadataBatch> metadata_batch);

  void OnDataWritten(CompletionCallback callback,
                     const std::optional<syncer::ModelError>& error);

  std::unique_ptr<syncer::DataTypeStore> store_;
  const raw_ptr<AbstractWebAppDatabaseFactory, DanglingUntriaged>
      database_factory_;
  ReportErrorCallback error_callback_;

  raw_ptr<WebAppProvider> provider_ = nullptr;
  std::unique_ptr<PersistableLog> log_;

  // Database is opened if store is created and all data read.
  bool opened_ = false;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<WebAppDatabase> weak_ptr_factory_{this};
};

}  // namespace web_app

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_WEB_APP_DATABASE_H_
