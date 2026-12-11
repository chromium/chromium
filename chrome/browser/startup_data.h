// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_STARTUP_DATA_H_
#define CHROME_BROWSER_STARTUP_DATA_H_

#include <memory>
#include <string>
#include <utility>

#include "base/memory/scoped_refptr.h"
#include "build/build_config.h"
#include "extensions/buildflags/buildflags.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/files/file_path.h"
#include "components/leveldb_proto/public/proto_database_provider.h"  // nogncheck
#endif

#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
namespace extensions {
class ExtensionsBrowserClient;
}
#endif

namespace base {
class CommandLine;
}  // namespace base

namespace user_prefs {
class PrefRegistrySyncable;
}

namespace policy {
class ProfilePolicyConnector;
class SchemaRegistryService;
class UserCloudPolicyManager;
}  // namespace policy

namespace sync_preferences {
class PrefServiceSyncable;
}

class PrefService;
class ProfileKey;

// `StartupData` owns early browser startup state populated during
// `ChromeMainDelegate::PostEarlyInitialization()` (such as the application
// locale), and on Android also owns the pre-created `ProfileKey` and Profile
// `PrefService` until `ProfileImpl` takes ownership. See doc:
// https://docs.google.com/document/d/1ybmGWRWXu0aYNxA99IcHFesDAslIaO1KFP6eGdHTJaE/edit#heading=h.7bk05syrcom
class StartupData {
 public:
  StartupData();

  StartupData(const StartupData&) = delete;
  StartupData& operator=(const StartupData&) = delete;

  ~StartupData();

  // Records core profile settings into the SystemProfileProto. It is important
  // when Chrome is running in the reduced mode, which doesn't start UMA
  // recording but persists all of the UMA data into a memory mapped file. The
  // file will be picked up by Chrome next time it is launched in the full
  // browser mode.
  void RecordCoreSystemProfile();

  void set_actual_locale(std::string locale) {
    actual_locale_ = std::move(locale);
  }
  const std::string& actual_locale() const { return actual_locale_; }

#if BUILDFLAG(IS_ANDROID)
  // Starts reading and parsing the startup profile's preference files on a
  // background thread so `CreateProfilePrefService()` can adopt the parsed
  // results without blocking on disk I/O or JSON parsing. Guarded by the
  // `PreloadStartupProfilePrefs` feature.
  static void StartPreloadingProfilePrefs();

  // Early initialization of the profile key for reduced mode startup.
  void InitProfileKey();

  // Initializes all necessary parameters to create the Profile's PrefService.
  void CreateProfilePrefService();

  // Returns whether a PrefService has been created.
  bool HasBuiltProfilePrefService();

  ProfileKey* GetProfileKey();

  // Returns the profile directory that the ProfileKey and PrefService are
  // built for. The full browser opens this profile first, so that its
  // ProfileImpl can take over the pre-created objects. Unlike GetProfileKey(),
  // this stays valid after the key has been taken over. Empty before
  // InitProfileKey() is called.
  const base::FilePath& GetProfilePath() const;

  // Returns the base name of the profile directory that `InitProfileKey()`
  // builds the `ProfileKey` and `PrefService` for. With AndroidMultiprofile, it
  // is the profile that `profiles::GetProfileDirFromCommandLine()` returns for
  // `command_line` and `user_data_dir` (unless it is an ephemeral or deleted
  // secondary profile), and the last used profile otherwise. Without the flag,
  // it is the initial profile.
  static base::FilePath GetProfileBaseNameForStartup(
      const PrefService& local_state,
      const base::CommandLine& command_line,
      const base::FilePath& user_data_dir);

  void SetProfilePathForTesting(const base::FilePath& profile_path);

  // Passes ownership of the |key_| to the caller.
  std::unique_ptr<ProfileKey> TakeProfileKey();

  // Passes ownership of the |schema_registry_service_| to the caller.
  std::unique_ptr<policy::SchemaRegistryService> TakeSchemaRegistryService();

  // Passes ownership of the |user_cloud_policy_manager_| to the caller.
  std::unique_ptr<policy::UserCloudPolicyManager> TakeUserCloudPolicyManager();

  // Passes ownership of the |profile_policy_connector_| to the caller.
  std::unique_ptr<policy::ProfilePolicyConnector> TakeProfilePolicyConnector();

  // Passes ownership of the |pref_registry_| to the caller.
  scoped_refptr<user_prefs::PrefRegistrySyncable> TakePrefRegistrySyncable();

  // Passes ownership of the |prefs_| to the caller.
  std::unique_ptr<sync_preferences::PrefServiceSyncable>
  TakeProfilePrefService();

  // Passes ownership of the |proto_db_provider_| to the caller.
  std::unique_ptr<leveldb_proto::ProtoDatabaseProvider>
  TakeProtoDatabaseProvider();
#endif

#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  // Passes ownership of the `extensions_browser_client_` to the caller.
  std::unique_ptr<extensions::ExtensionsBrowserClient>
  TakeExtensionsBrowserClient();
#endif

 private:
  // The locale used by the application, set when initializing the
  // `ResourceBundle`.
  std::string actual_locale_;

#if BUILDFLAG(IS_ANDROID)
  void PreProfilePrefServiceInit();
  void CreateServicesInternal();

  base::FilePath profile_path_;

  std::unique_ptr<ProfileKey> key_;

  std::unique_ptr<policy::SchemaRegistryService> schema_registry_service_;
  std::unique_ptr<policy::UserCloudPolicyManager> user_cloud_policy_manager_;
  std::unique_ptr<policy::ProfilePolicyConnector> profile_policy_connector_;

  scoped_refptr<user_prefs::PrefRegistrySyncable> pref_registry_;

  std::unique_ptr<sync_preferences::PrefServiceSyncable> prefs_;

  std::unique_ptr<leveldb_proto::ProtoDatabaseProvider> proto_db_provider_;
#endif

#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  std::unique_ptr<extensions::ExtensionsBrowserClient>
      extensions_browser_client_;
#endif
};

#endif  // CHROME_BROWSER_STARTUP_DATA_H_
