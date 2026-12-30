// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/component_updater/translate_kit_language_pack_component_installer.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/version.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/component_updater/component_updater_paths.h"
#include "components/component_updater/component_updater_service.h"
#include "components/component_updater/mock_component_updater_service.h"
#include "components/crx_file/id_util.h"
#include "components/on_device_translation/features.h"
#include "components/on_device_translation/public/language_pack.h"
#include "components/on_device_translation/public/paths.h"
#include "components/on_device_translation/public/pref_names.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_store.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"

namespace component_updater {
namespace {

using ::on_device_translation::LanguagePackKey;
using RegistrationResult =
    TranslateKitLanguagePackComponentManager::RegistrationResult;
using ::testing::_;
using ::testing::Return;

constexpr char kFakeTranslateKitVersion[] = "0.0.1";

std::string GetPackComponentId(LanguagePackKey key) {
  return crx_file::id_util::GenerateIdFromHash(
      on_device_translation::GetLanguagePackComponentConfig(key)
          .public_key_sha);
}

void PopulatePackFiles(const base::FilePath& component_dir,
                       LanguagePackKey lang_pack) {
  ASSERT_TRUE(base::CreateDirectory(component_dir));
  static constexpr char kManifestData[] = R"({
    "name": "%s",
    "version": "%s",
    "min_env_version": "%s"
  })";
  for (const std::string& sub_dir :
       on_device_translation::GetPackageInstallSubDirNamesForVerification(
           lang_pack)) {
    const base::FilePath sub_dir_path = component_dir.AppendASCII(sub_dir);
    ASSERT_TRUE(base::CreateDirectory(sub_dir_path));
    ASSERT_TRUE(base::WriteFile(sub_dir_path.AppendASCII("model.bin"), "data"));
  }
  ASSERT_TRUE(base::WriteFile(
      component_dir.AppendASCII("manifest.json"),
      absl::StrFormat(kManifestData, "FakeInstallation",
                      kFakeTranslateKitVersion, kFakeTranslateKitVersion)));
}

void CreateFakeInstallation(const base::FilePath& base_dir,
                            LanguagePackKey lang_pack) {
  base::FilePath component_dir = base_dir.Append(
      on_device_translation::GetLanguagePackRelativeInstallDir().AppendASCII(
          on_device_translation::GetPackageInstallDirName(lang_pack)));
  PopulatePackFiles(component_dir, lang_pack);
}

// Wires a `MockComponentUpdateService` to retain registered `CrxInstaller`s,
// list their IDs from `GetComponentIDs()`, invoke `installer->Uninstall()` on
// `UnregisterComponent()`, and accept `Cancel()` calls.
struct MockServiceState {
  base::flat_map<std::string, scoped_refptr<update_client::CrxInstaller>>
      installers;

  void Wire(MockComponentUpdateService& service) {
    ON_CALL(service, GetComponentIDs()).WillByDefault([this]() {
      std::vector<std::string> ids;
      ids.reserve(installers.size());
      for (const auto& [id, installer] : installers) {
        ids.push_back(id);
      }
      return ids;
    });
    ON_CALL(service, RegisterComponent(_))
        .WillByDefault([this](const ComponentRegistration& reg) {
          installers[reg.app_id] = reg.installer;
          return true;
        });
    ON_CALL(service, Cancel(_, _)).WillByDefault(Return(false));
    ON_CALL(service, UnregisterComponent(_))
        .WillByDefault([this](const std::string& id) {
          auto it = installers.find(id);
          if (it == installers.end()) {
            return false;
          }
          scoped_refptr<update_client::CrxInstaller> installer =
              std::move(it->second);
          installers.erase(it);
          installer->Uninstall();
          return true;
        });
  }
};

}  // namespace

class TranslateKitLanguagePackComponentTest : public ::testing::Test {
 public:
  TranslateKitLanguagePackComponentTest() = default;

  void SetUp() override {
    ASSERT_TRUE(fake_install_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(user_dir_.CreateUniqueTempDir());
    SetVersion(kFakeTranslateKitVersion);
    on_device_translation::RegisterLocalStatePrefs(pref_service_.registry());
    scoped_path_override_ = std::make_unique<base::ScopedPathOverride>(
        component_updater::DIR_COMPONENT_PREINSTALLED,
        fake_install_dir_.GetPath());
    user_dir_override_ = std::make_unique<base::ScopedPathOverride>(
        component_updater::DIR_COMPONENT_USER, user_dir_.GetPath());
    service_state_.Wire(service_);
  }

  void TearDown() override {
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

  // Not Copyable.
  TranslateKitLanguagePackComponentTest(
      const TranslateKitLanguagePackComponentTest&) = delete;
  TranslateKitLanguagePackComponentTest& operator=(
      const TranslateKitLanguagePackComponentTest&) = delete;

 protected:
  content::BrowserTaskEnvironment& env() { return env_; }
  PrefService* pref_service() { return &pref_service_; }
  const base::FilePath& install_dir() const {
    return fake_install_dir_.GetPath();
  }
  const base::Version& version() const { return fake_version_; }
  const base::DictValue& manifest() const { return fake_manifest_; }

  static std::string RegisteredPref(LanguagePackKey key) {
    return on_device_translation::GetRegisteredFlagPrefName(
        on_device_translation::GetLanguagePackComponentConfig(key));
  }

  static std::string PathPref(LanguagePackKey key) {
    return on_device_translation::GetComponentPathPrefName(
        on_device_translation::GetLanguagePackComponentConfig(key));
  }

  bool IsRegistered(LanguagePackKey key) const {
    return pref_service_.GetBoolean(RegisteredPref(key));
  }

  bool HasRegisteredPref(LanguagePackKey key) const {
    return pref_service_.HasPrefPath(RegisteredPref(key));
  }

  base::FilePath PackPath(LanguagePackKey key) const {
    return pref_service_.GetFilePath(PathPref(key));
  }

  bool HasPathPref(LanguagePackKey key) const {
    return pref_service_.HasPrefPath(PathPref(key));
  }

  void SetRegistered(LanguagePackKey key, bool registered) {
    if (registered) {
      pref_service_.SetBoolean(RegisteredPref(key), true);
    } else {
      pref_service_.ClearPref(RegisteredPref(key));
    }
  }

  void SetPackPath(LanguagePackKey key, const base::FilePath& path) {
    pref_service_.SetFilePath(PathPref(key), path);
  }

  base::FilePath UserPackDir(LanguagePackKey key) const {
    base::FilePath user_component_dir;
    EXPECT_TRUE(base::PathService::Get(component_updater::DIR_COMPONENT_USER,
                                       &user_component_dir));
    return user_component_dir
        .Append(on_device_translation::GetLanguagePackRelativeInstallDir())
        .AppendASCII(on_device_translation::GetPackageInstallDirName(key));
  }

  base::FilePath UserPackVersionDir(LanguagePackKey key) const {
    return UserPackDir(key).AppendASCII(kFakeTranslateKitVersion);
  }

  void CreateUserPackDir(LanguagePackKey key) {
    PopulatePackFiles(UserPackVersionDir(key), key);
  }

  void SetInstalledPack(LanguagePackKey key, bool registered = true) {
    SetRegistered(key, registered);
    SetPackPath(key, UserPackVersionDir(key));
  }

  void SetVersion(std::string_view version_str) {
    fake_version_ = base::Version(version_str);
    fake_manifest_.Set("version", version_str);
  }

  RegistrationResult RegisterSync(
      LanguagePackKey key,
      base::RepeatingClosure on_ready = base::DoNothing()) {
    base::test::TestFuture<RegistrationResult> future;
    manager_.Register(&service_, pref_service(), key, future.GetCallback(),
                      std::move(on_ready));
    return future.Get();
  }

  void InstallPackOnInstaller(update_client::CrxInstaller& installer,
                              LanguagePackKey key) {
    base::ScopedTempDir unpack_dir;
    ASSERT_TRUE(unpack_dir.CreateUniqueTempDir());
    PopulatePackFiles(unpack_dir.GetPath(), key);
    base::test::TestFuture<const update_client::CrxInstaller::Result&> future;
    installer.Install(unpack_dir.GetPath(), /*public_key=*/"",
                      /*install_params=*/nullptr, base::DoNothing(),
                      future.GetCallback());
    ASSERT_EQ(future.Get().result.category,
              update_client::ErrorCategory::kNone);
  }

  void WaitUntilNotUninstalling(LanguagePackKey key) {
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return !manager_.IsUninstalling(key); }));
  }

  void FlushPendingTasks() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, loop.QuitClosure());
    loop.Run();
  }

  void ExpectOperationsBlocked() {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        on_device_translation::kAutoDownloadTranslateLanguagePacks,
        {{"language_pairs", "de-en"}});
    SetInstalledPack(LanguagePackKey::kEn_Es);
    SetRegistered(LanguagePackKey::kEn_Ja, true);
    base::HistogramTester histogram_tester;

    EXPECT_CALL(service_, RegisterComponent(_)).Times(0);
    EXPECT_CALL(service_, UnregisterComponent(_)).Times(0);

    manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Fr,
                      base::BindOnce([](RegistrationResult) { NOTREACHED(); }),
                      base::BindRepeating([]() { NOTREACHED(); }));
    manager_.RegisterComponentsForUpdate(&service_, pref_service(),
                                         /*resume_unfinished_downloads=*/false);
    manager_.RegisterComponentsForAutoDownload(&service_, pref_service());
    manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);

    EXPECT_FALSE(HasRegisteredPref(LanguagePackKey::kEn_Fr));
    EXPECT_FALSE(HasRegisteredPref(LanguagePackKey::kDe_En));
    EXPECT_TRUE(HasRegisteredPref(LanguagePackKey::kEn_Ja));
    EXPECT_TRUE(HasRegisteredPref(LanguagePackKey::kEn_Es));
    EXPECT_TRUE(HasPathPref(LanguagePackKey::kEn_Es));
    histogram_tester.ExpectTotalCount(
        "Translate.OnDeviceTranslation.InstalledLanguagePackCount", 0);
  }

  sync_preferences::TestingPrefServiceSyncable pref_service_;
  base::ScopedTempDir fake_install_dir_;
  base::ScopedTempDir user_dir_;
  base::Version fake_version_;
  base::DictValue fake_manifest_;
  std::unique_ptr<base::ScopedPathOverride> scoped_path_override_;
  std::unique_ptr<base::ScopedPathOverride> user_dir_override_;
  testing::NiceMock<MockComponentUpdateService> service_;
  MockServiceState service_state_;
  TranslateKitLanguagePackComponentManager manager_;
  // Declared last so `BrowserTaskEnvironment` drains ThreadPool tasks before
  // temp directories, path overrides, `manager_`, and `pref_service_` tear
  // down.
  content::BrowserTaskEnvironment env_;
};

TEST_F(TranslateKitLanguagePackComponentTest, ComponentRegistration) {
  base::RunLoop on_ready_loop;
  EXPECT_CALL(service_, RegisterComponent(_));
  EXPECT_CALL(service_, GetComponentIDs());
  // This is needed for triggering the on_ready callback.
  CreateFakeInstallation(fake_install_dir_.GetPath(), LanguagePackKey::kEn_Es);
  EXPECT_EQ(RegisterSync(LanguagePackKey::kEn_Es, on_ready_loop.QuitClosure()),
            RegistrationResult::kRegistered);
  on_ready_loop.Run();
}

TEST_F(TranslateKitLanguagePackComponentTest, AllowCachedCopies) {
  TranslateKitLanguagePackComponentInstallerPolicy policy(
      pref_service(), LanguagePackKey::kEn_Es, base::DoNothing());
  EXPECT_FALSE(policy.AllowCachedCopies());
}

TEST_F(TranslateKitLanguagePackComponentTest,
       AllowUpdatesOnMeteredConnections) {
  TranslateKitLanguagePackComponentInstallerPolicy policy(
      pref_service(), LanguagePackKey::kEn_Es, base::DoNothing());
  EXPECT_TRUE(policy.AllowUpdatesOnMeteredConnections());

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      on_device_translation::kTranslationAPIBlockDownloadsOnMeteredNetwork);
  EXPECT_FALSE(policy.AllowUpdatesOnMeteredConnections());
}

TEST_F(TranslateKitLanguagePackComponentTest,
       RegisterComponentsForUpdateRecordsInstalledPackCount) {
  {
    base::HistogramTester histogram_tester;
    // Registering a pack without an installed path should not emit the metric.
    SetRegistered(LanguagePackKey::kEn_Fr, true);
    manager_.RegisterComponentsForUpdate(&service_, pref_service(),
                                         /*resume_unfinished_downloads=*/true);
    histogram_tester.ExpectTotalCount(
        "Translate.OnDeviceTranslation.InstalledLanguagePackCount", 0);
  }

  {
    base::HistogramTester histogram_tester;
    SetPackPath(LanguagePackKey::kEn_Es, install_dir().AppendASCII("en_es"));
    SetPackPath(LanguagePackKey::kEn_Ja, install_dir().AppendASCII("en_ja"));
    manager_.RegisterComponentsForUpdate(&service_, pref_service(),
                                         /*resume_unfinished_downloads=*/true);
    env().RunUntilIdle();
    histogram_tester.ExpectUniqueSample(
        "Translate.OnDeviceTranslation.InstalledLanguagePackCount", 2, 1);
  }
}

TEST_F(TranslateKitLanguagePackComponentTest,
       RegisterComponentsForUpdateSkipsUnfinishedDownloads) {
  EXPECT_CALL(service_, RegisterComponent(_)).Times(1);

  // `en_fr` has no installed path yet, while `en_es` is already on disk.
  CreateFakeInstallation(install_dir(), LanguagePackKey::kEn_Es);
  SetRegistered(LanguagePackKey::kEn_Fr, true);
  SetRegistered(LanguagePackKey::kEn_Es, true);
  SetPackPath(LanguagePackKey::kEn_Es, install_dir().AppendASCII("en_es"));

  manager_.RegisterComponentsForUpdate(&service_, pref_service(),
                                       /*resume_unfinished_downloads=*/false);
  FlushPendingTasks();

  EXPECT_FALSE(HasRegisteredPref(LanguagePackKey::kEn_Fr));
  EXPECT_TRUE(IsRegistered(LanguagePackKey::kEn_Es));
  EXPECT_TRUE(pref_service_.user_prefs_store()->committed());
}

TEST_F(TranslateKitLanguagePackComponentTest,
       RegisterComponentsForUpdateClearsStaleMissingPack) {
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  EXPECT_CALL(service_, RegisterComponent(_)).Times(1);
  EXPECT_CALL(service_, Cancel(en_es_id, _)).Times(1);
  EXPECT_CALL(service_, UnregisterComponent(en_es_id)).Times(1);

  SetRegistered(LanguagePackKey::kEn_Es, true);
  SetPackPath(LanguagePackKey::kEn_Es,
              install_dir().AppendASCII("missing_en_es"));

  manager_.RegisterComponentsForUpdate(&service_, pref_service(),
                                       /*resume_unfinished_downloads=*/false);
  FlushPendingTasks();

  EXPECT_FALSE(HasRegisteredPref(LanguagePackKey::kEn_Es));
  EXPECT_FALSE(HasPathPref(LanguagePackKey::kEn_Es));
  EXPECT_TRUE(pref_service_.user_prefs_store()->committed());
}

TEST_F(TranslateKitLanguagePackComponentTest,
       RegisterComponentsForUpdateClearsPackWithMissingManifest) {
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  EXPECT_CALL(service_, RegisterComponent(_)).Times(1);
  EXPECT_CALL(service_, Cancel(en_es_id, _)).Times(1);
  EXPECT_CALL(service_, UnregisterComponent(en_es_id)).Times(1);

  CreateFakeInstallation(install_dir(), LanguagePackKey::kEn_Es);
  const base::FilePath component_dir = install_dir().Append(
      on_device_translation::GetLanguagePackRelativeInstallDir().AppendASCII(
          on_device_translation::GetPackageInstallDirName(
              LanguagePackKey::kEn_Es)));
  ASSERT_TRUE(base::DeleteFile(component_dir.AppendASCII("manifest.json")));

  SetRegistered(LanguagePackKey::kEn_Es, true);
  SetPackPath(LanguagePackKey::kEn_Es, component_dir);

  manager_.RegisterComponentsForUpdate(&service_, pref_service(),
                                       /*resume_unfinished_downloads=*/false);
  FlushPendingTasks();

  EXPECT_FALSE(HasRegisteredPref(LanguagePackKey::kEn_Es));
  EXPECT_FALSE(HasPathPref(LanguagePackKey::kEn_Es));
  EXPECT_TRUE(pref_service_.user_prefs_store()->committed());
}

TEST_F(TranslateKitLanguagePackComponentTest,
       RegisterComponentsForUpdateDoesNotUninstallAlreadyRegisteredPack) {
  SetInstalledPack(LanguagePackKey::kEn_Es);

  EXPECT_CALL(service_, GetComponentIDs())
      .WillOnce(Return(std::vector<std::string>{
          GetPackComponentId(LanguagePackKey::kEn_Es)}));
  EXPECT_CALL(service_, RegisterComponent(_)).Times(0);
  EXPECT_CALL(service_, UnregisterComponent(_)).Times(0);

  manager_.RegisterComponentsForUpdate(&service_, pref_service(),
                                       /*resume_unfinished_downloads=*/false);
  FlushPendingTasks();

  EXPECT_TRUE(IsRegistered(LanguagePackKey::kEn_Es));
  EXPECT_EQ(PackPath(LanguagePackKey::kEn_Es),
            UserPackVersionDir(LanguagePackKey::kEn_Es));
}

TEST_F(TranslateKitLanguagePackComponentTest,
       ComponentReadyCommitsOnlyWhenPathChanges) {
  SetRegistered(LanguagePackKey::kEn_Es, true);
  TranslateKitLanguagePackComponentInstallerPolicy policy(
      pref_service(), LanguagePackKey::kEn_Es, base::RepeatingClosure());
  const base::FilePath pack_dir = install_dir().AppendASCII("en_es");

  policy.ComponentReady(version(), pack_dir, manifest().Clone());
  EXPECT_TRUE(pref_service_.user_prefs_store()->committed());

  // Mark the store dirty via another pref; calling `ComponentReady()` again
  // with the unchanged install path should not trigger another flush.
  SetRegistered(LanguagePackKey::kEn_Fr, true);
  ASSERT_FALSE(pref_service_.user_prefs_store()->committed());

  policy.ComponentReady(version(), pack_dir, manifest().Clone());
  EXPECT_FALSE(pref_service_.user_prefs_store()->committed());
}

TEST_F(TranslateKitLanguagePackComponentTest,
       RegisterAndUninstallCommitPendingWrite) {
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  EXPECT_CALL(service_, RegisterComponent(_)).Times(1);
  EXPECT_CALL(
      service_,
      Cancel(en_es_id, update_client::CancelMode::kDeletePartialDownload))
      .Times(1);
  EXPECT_CALL(service_, UnregisterComponent(en_es_id)).Times(1);

  manager_.Register(
      &service_, pref_service(), LanguagePackKey::kEn_Es,
      TranslateKitLanguagePackComponentManager::RegisteredCallback(),
      base::RepeatingClosure());
  EXPECT_TRUE(pref_service_.user_prefs_store()->committed());
  env().RunUntilIdle();

  SetPackPath(LanguagePackKey::kEn_Es, install_dir().AppendASCII("en_es"));
  ASSERT_FALSE(pref_service_.user_prefs_store()->committed());

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  EXPECT_TRUE(pref_service_.user_prefs_store()->committed());
  EXPECT_FALSE(HasRegisteredPref(LanguagePackKey::kEn_Es));
  EXPECT_FALSE(HasPathPref(LanguagePackKey::kEn_Es));
  WaitUntilNotUninstalling(LanguagePackKey::kEn_Es);
}

TEST_F(TranslateKitLanguagePackComponentTest,
       ComponentRegistrationAlreadyRegistered) {
  EXPECT_CALL(service_, GetComponentIDs())
      .WillRepeatedly(Return(std::vector<std::string>{
          GetPackComponentId(LanguagePackKey::kEn_Es)}));
  EXPECT_CALL(service_, RegisterComponent(_)).Times(0);

  base::test::TestFuture<RegistrationResult> future;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    future.GetCallback(),
                    base::BindRepeating([]() { NOTREACHED(); }));
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Get(), RegistrationResult::kAlreadyRegistered);

  int calls_after_shutdown = 0;
  TranslateKitLanguagePackComponentManager local_manager;
  local_manager.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                         base::BindLambdaForTesting([&](RegistrationResult) {
                           ++calls_after_shutdown;
                         }),
                         base::BindRepeating([]() { NOTREACHED(); }));
  local_manager.Shutdown();
  FlushPendingTasks();
  EXPECT_EQ(calls_after_shutdown, 0);
}

TEST_F(TranslateKitLanguagePackComponentTest, VerifyInstallation) {
  TranslateKitLanguagePackComponentInstallerPolicy policy(
      pref_service(), LanguagePackKey::kEn_Es, base::RepeatingClosure());

  // Missing sub-directories are rejected.
  EXPECT_FALSE(policy.VerifyInstallation(manifest(), install_dir()));

  // A regular file where a sub-directory is expected is rejected.
  const base::FilePath dict_dir = install_dir().AppendASCII("en_es_dictionary");
  ASSERT_TRUE(base::WriteFile(dict_dir, "not a dir"));
  EXPECT_FALSE(policy.VerifyInstallation(manifest(), install_dir()));
  ASSERT_TRUE(base::DeleteFile(dict_dir));

  // Empty sub-directories and 0-byte files are rejected.
  const base::FilePath en_es_dir = install_dir().AppendASCII("en_es_nmt");
  const base::FilePath es_en_dir = install_dir().AppendASCII("es_en_nmt");
  ASSERT_TRUE(base::CreateDirectory(dict_dir));
  ASSERT_TRUE(base::CreateDirectory(en_es_dir));
  ASSERT_TRUE(base::CreateDirectory(es_en_dir));
  EXPECT_FALSE(policy.VerifyInstallation(manifest(), install_dir()));

  ASSERT_TRUE(base::WriteFile(dict_dir.AppendASCII("dictionary.bin"), ""));
  ASSERT_TRUE(base::WriteFile(en_es_dir.AppendASCII("model.tflite"), "data"));
  ASSERT_TRUE(base::WriteFile(es_en_dir.AppendASCII("model.tflite"), "data"));
  EXPECT_FALSE(policy.VerifyInstallation(manifest(), install_dir()));

  // Non-empty files in every sub-directory pass verification.
  ASSERT_TRUE(base::WriteFile(dict_dir.AppendASCII("dictionary.bin"), "data"));
  EXPECT_TRUE(policy.VerifyInstallation(manifest(), install_dir()));
}

TEST_F(TranslateKitLanguagePackComponentTest, AutoDownloadFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      on_device_translation::kAutoDownloadTranslateLanguagePacks);

  EXPECT_CALL(service_, RegisterComponent(_)).Times(0);
  manager_.RegisterComponentsForAutoDownload(&service_, pref_service());
}

TEST_F(TranslateKitLanguagePackComponentTest, AutoDownloadFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      on_device_translation::kAutoDownloadTranslateLanguagePacks,
      {{"language_pairs", "en-es,en-ja"}});

  // Expect registration for en-es and en-ja.
  base::RunLoop run_loop;
  int call_count = 0;
  EXPECT_CALL(service_, RegisterComponent(_))
      .Times(2)
      .WillRepeatedly([&](const ComponentRegistration& component) {
        service_state_.installers[component.app_id] = component.installer;
        if (++call_count == 2) {
          run_loop.Quit();
        }
        return true;
      });
  EXPECT_CALL(service_, GetComponentIDs()).Times(2);

  manager_.RegisterComponentsForAutoDownload(&service_, pref_service());
  run_loop.Run();
}

TEST_F(TranslateKitLanguagePackComponentTest, AutoDownloadInvalidPair) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      on_device_translation::kAutoDownloadTranslateLanguagePacks,
      {{"language_pairs", "en-es,invalid-pair,en"}});

  // Only en-es is valid.
  base::RunLoop run_loop;
  EXPECT_CALL(service_, RegisterComponent(_))
      .WillOnce([&](const ComponentRegistration& component) {
        service_state_.installers[component.app_id] = component.installer;
        run_loop.Quit();
        return true;
      });
  EXPECT_CALL(service_, GetComponentIDs()).Times(1);

  manager_.RegisterComponentsForAutoDownload(&service_, pref_service());
  run_loop.Run();
}

TEST_F(TranslateKitLanguagePackComponentTest,
       ShutdownBlocksRegisterAndCancelsStaleUninstall) {
  SetRegistered(LanguagePackKey::kEn_Es, true);
  SetPackPath(LanguagePackKey::kEn_Es,
              install_dir().AppendASCII("missing_en_es"));

  EXPECT_CALL(service_, UnregisterComponent(_)).Times(0);

  manager_.RegisterComponentsForUpdate(&service_, pref_service(),
                                       /*resume_unfinished_downloads=*/false);
  manager_.Shutdown();
  FlushPendingTasks();

  EXPECT_TRUE(HasRegisteredPref(LanguagePackKey::kEn_Es));
  EXPECT_TRUE(HasPathPref(LanguagePackKey::kEn_Es));
  ExpectOperationsBlocked();
}

TEST_F(TranslateKitLanguagePackComponentTest,
       UninstallDeletesUnregisteredPackDirectoryOnDisk) {
  // When `cus` is null, prefs are cleared and the pack directory is removed.
  CreateUserPackDir(LanguagePackKey::kEn_Es);
  SetInstalledPack(LanguagePackKey::kEn_Es);
  EXPECT_CALL(service_, UnregisterComponent(_)).Times(0);

  manager_.Uninstall(/*cus=*/nullptr, pref_service(), LanguagePackKey::kEn_Es);
  WaitUntilNotUninstalling(LanguagePackKey::kEn_Es);
  FlushPendingTasks();
  EXPECT_FALSE(HasRegisteredPref(LanguagePackKey::kEn_Es));
  EXPECT_FALSE(HasPathPref(LanguagePackKey::kEn_Es));
  EXPECT_FALSE(base::PathExists(UserPackDir(LanguagePackKey::kEn_Es)));

  // When `cus` does not have the pack registered, `Cancel()` and
  // `UnregisterComponent()` run and fallback `Uninstall()` removes disk files.
  const std::string en_fr_id = GetPackComponentId(LanguagePackKey::kEn_Fr);
  CreateUserPackDir(LanguagePackKey::kEn_Fr);
  SetInstalledPack(LanguagePackKey::kEn_Fr);
  EXPECT_CALL(
      service_,
      Cancel(en_fr_id, update_client::CancelMode::kDeletePartialDownload))
      .Times(1);
  EXPECT_CALL(service_, UnregisterComponent(en_fr_id)).Times(1);

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Fr);
  WaitUntilNotUninstalling(LanguagePackKey::kEn_Fr);
  FlushPendingTasks();
  EXPECT_FALSE(HasRegisteredPref(LanguagePackKey::kEn_Fr));
  EXPECT_FALSE(HasPathPref(LanguagePackKey::kEn_Fr));
  EXPECT_FALSE(base::PathExists(UserPackDir(LanguagePackKey::kEn_Fr)));
}

TEST_F(TranslateKitLanguagePackComponentTest,
       BrowserShutdownBlocksRegisterAndUninstall) {
  TestingBrowserProcess::GetGlobal()->SetShuttingDown(true);
  base::ScopedClosureRunner reset_shutting_down(base::BindOnce(
      []() { TestingBrowserProcess::GetGlobal()->SetShuttingDown(false); }));

  ExpectOperationsBlocked();
}

TEST_F(TranslateKitLanguagePackComponentTest,
       PerPackUninstallSerializesAndCoalescesWithoutBlockingOtherPacks) {
  CreateUserPackDir(LanguagePackKey::kEn_Es);
  SetInstalledPack(LanguagePackKey::kEn_Es);
  CreateUserPackDir(LanguagePackKey::kEn_Ja);
  SetInstalledPack(LanguagePackKey::kEn_Ja);

  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  const std::string en_ja_id = GetPackComponentId(LanguagePackKey::kEn_Ja);
  int en_es_register_calls = 0;
  int en_ja_register_calls = 0;
  EXPECT_CALL(service_, RegisterComponent(_))
      .WillRepeatedly([&](const ComponentRegistration& reg) {
        service_state_.installers[reg.app_id] = reg.installer;
        if (reg.app_id == en_es_id) {
          // Direct uninstall must have deleted stale pack files before the
          // queued registration runs.
          EXPECT_FALSE(
              base::PathExists(UserPackVersionDir(LanguagePackKey::kEn_Es)));
          ++en_es_register_calls;
        } else if (reg.app_id == en_ja_id) {
          ++en_ja_register_calls;
        }
        return true;
      });

  // `kEn_Es` is unregistered, so `Uninstall()` deletes directly on ThreadPool.
  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  EXPECT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
  EXPECT_FALSE(manager_.IsUninstalling(LanguagePackKey::kEn_Ja));

  // Unrelated `kEn_Ja` registers immediately, while duplicate `kEn_Es` requests
  // queue and coalesce until the uninstall completes.
  base::test::TestFuture<RegistrationResult> reg1;
  base::test::TestFuture<RegistrationResult> reg2;
  int en_ja_ready_count = 0;
  int en_es_ready_count = 0;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Ja,
                    base::DoNothing(),
                    base::BindLambdaForTesting([&]() { ++en_ja_ready_count; }));
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    reg1.GetCallback(),
                    base::BindLambdaForTesting([&]() { ++en_es_ready_count; }));
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    reg2.GetCallback(),
                    base::BindLambdaForTesting([&]() { ++en_es_ready_count; }));

  // Registered flag is set synchronously so pack caps count queued packs.
  EXPECT_TRUE(IsRegistered(LanguagePackKey::kEn_Es));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return reg1.IsReady() && reg2.IsReady() && en_ja_register_calls == 1 &&
           en_ja_ready_count == 1;
  }));
  EXPECT_EQ(reg1.Get(), RegistrationResult::kRegistered);
  EXPECT_EQ(reg2.Get(), RegistrationResult::kRegistered);
  EXPECT_EQ(en_es_register_calls, 1);
  EXPECT_EQ(en_es_ready_count, 0);
  EXPECT_FALSE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
  EXPECT_FALSE(base::PathExists(UserPackVersionDir(LanguagePackKey::kEn_Es)));
  EXPECT_TRUE(base::IsDirectoryEmpty(UserPackDir(LanguagePackKey::kEn_Es)));
  EXPECT_TRUE(base::PathExists(UserPackVersionDir(LanguagePackKey::kEn_Ja)));
}

TEST_F(TranslateKitLanguagePackComponentTest,
       UninstallDirectCleanupAndCancelsQueuedRegistration) {
  CreateUserPackDir(LanguagePackKey::kEn_Es);
  SetInstalledPack(LanguagePackKey::kEn_Es);

  EXPECT_CALL(service_,
              UnregisterComponent(GetPackComponentId(LanguagePackKey::kEn_Es)))
      .Times(1);
  EXPECT_CALL(service_, RegisterComponent(_)).Times(0);

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  ASSERT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));

  base::test::TestFuture<RegistrationResult> cancelled;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    cancelled.GetCallback(), base::DoNothing());
  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);

  WaitUntilNotUninstalling(LanguagePackKey::kEn_Es);
  FlushPendingTasks();

  EXPECT_EQ(cancelled.Get(), RegistrationResult::kCancelled);
  EXPECT_FALSE(base::PathExists(UserPackDir(LanguagePackKey::kEn_Es)));
  EXPECT_FALSE(HasRegisteredPref(LanguagePackKey::kEn_Es));
}

TEST_F(TranslateKitLanguagePackComponentTest,
       UninstallDuringActiveUpdateQueuesReinstallUntilDelayedUnregister) {
  CreateUserPackDir(LanguagePackKey::kEn_Es);
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);

  int initial_ready_count = 0;
  ASSERT_EQ(RegisterSync(
                LanguagePackKey::kEn_Es,
                base::BindLambdaForTesting([&]() { ++initial_ready_count; })),
            RegistrationResult::kRegistered);
  ASSERT_TRUE(service_state_.installers.contains(en_es_id));
  initial_ready_count = 0;

  // Simulate an active update: `UnregisterComponent()` leaves `en_es_id` in
  // `GetComponentIDs()` and defers `installer->Uninstall()`.
  scoped_refptr<update_client::CrxInstaller> delayed_installer;
  EXPECT_CALL(
      service_,
      Cancel(en_es_id, update_client::CancelMode::kDeletePartialDownload))
      .WillOnce(Return(true));
  EXPECT_CALL(service_, UnregisterComponent(en_es_id))
      .WillOnce([&](const std::string& id) {
        delayed_installer = service_state_.installers.at(id);
        return true;
      });

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  ASSERT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
  ASSERT_TRUE(delayed_installer);
  ASSERT_THAT(service_.GetComponentIDs(), testing::Contains(en_es_id));

  CreateUserPackDir(LanguagePackKey::kEn_Ja);
  const std::string en_ja_id = GetPackComponentId(LanguagePackKey::kEn_Ja);
  EXPECT_CALL(service_, RegisterComponent(testing::Field(
                            &ComponentRegistration::app_id, en_ja_id)))
      .WillOnce([&](const ComponentRegistration& reg) {
        service_state_.installers[reg.app_id] = reg.installer;
        return true;
      });
  int en_ja_ready_count = 0;
  EXPECT_EQ(
      RegisterSync(LanguagePackKey::kEn_Ja,
                   base::BindLambdaForTesting([&]() { ++en_ja_ready_count; })),
      RegistrationResult::kRegistered);
  EXPECT_EQ(en_ja_ready_count, 1);
  EXPECT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));

  // Re-registering during the delayed-unregister window must queue behind
  // `OnCustomUninstall()` rather than treating the pack as already registered.
  int register_calls = 0;
  EXPECT_CALL(service_, RegisterComponent(testing::Field(
                            &ComponentRegistration::app_id, en_es_id)))
      .WillOnce([&](const ComponentRegistration& reg) {
        EXPECT_FALSE(
            base::PathExists(UserPackVersionDir(LanguagePackKey::kEn_Es)));
        EXPECT_TRUE(
            base::IsDirectoryEmpty(UserPackDir(LanguagePackKey::kEn_Es)));
        service_state_.installers[reg.app_id] = reg.installer;
        ++register_calls;
        return true;
      });

  base::test::TestFuture<RegistrationResult> reregister;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    reregister.GetCallback(), base::DoNothing());
  FlushPendingTasks();
  EXPECT_EQ(register_calls, 0);
  EXPECT_FALSE(reregister.IsReady());
  EXPECT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));

  // While uninstalling with matching token and `registered_pref == true`,
  // `ComponentReady()` on the old installer must still be ignored.
  ASSERT_TRUE(IsRegistered(LanguagePackKey::kEn_Es));
  InstallPackOnInstaller(*delayed_installer, LanguagePackKey::kEn_Es);
  EXPECT_EQ(initial_ready_count, 0);
  EXPECT_TRUE(PackPath(LanguagePackKey::kEn_Es).empty());

  // Drain `components_pending_unregistration_`.
  service_state_.installers.erase(en_es_id);
  delayed_installer->Uninstall();
  delayed_installer.reset();

  EXPECT_EQ(reregister.Get(), RegistrationResult::kRegistered);
  EXPECT_EQ(register_calls, 1);
  EXPECT_FALSE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
  EXPECT_TRUE(service_state_.installers.contains(en_es_id));
}

TEST_F(TranslateKitLanguagePackComponentTest,
       ComponentReadyIgnoredWhenNotRegistered) {
  SetRegistered(LanguagePackKey::kEn_Es, false);

  int ready_count = 0;
  TranslateKitLanguagePackComponentInstallerPolicy policy(
      pref_service(), LanguagePackKey::kEn_Es,
      base::BindLambdaForTesting([&]() { ++ready_count; }));
  policy.ComponentReady(version(), install_dir().AppendASCII("en_es"),
                        manifest().Clone());

  EXPECT_EQ(ready_count, 0);
  EXPECT_TRUE(PackPath(LanguagePackKey::kEn_Es).empty());
}

TEST_F(TranslateKitLanguagePackComponentTest,
       StaleTokenComponentReadyIgnoredWhileRegisteredPrefRemainsTrue) {
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);

  int old_ready_count = 0;
  ASSERT_EQ(
      RegisterSync(LanguagePackKey::kEn_Es,
                   base::BindLambdaForTesting([&]() { ++old_ready_count; })),
      RegistrationResult::kRegistered);
  scoped_refptr<update_client::CrxInstaller> old_installer =
      service_state_.installers.at(en_es_id);
  ASSERT_TRUE(old_installer);

  // Uninstall and re-register under a newer token while `registered_pref` is
  // true again.
  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  WaitUntilNotUninstalling(LanguagePackKey::kEn_Es);

  int new_ready_count = 0;
  ASSERT_EQ(
      RegisterSync(LanguagePackKey::kEn_Es,
                   base::BindLambdaForTesting([&]() { ++new_ready_count; })),
      RegistrationResult::kRegistered);
  ASSERT_TRUE(IsRegistered(LanguagePackKey::kEn_Es));
  ASSERT_TRUE(PackPath(LanguagePackKey::kEn_Es).empty());

  InstallPackOnInstaller(*old_installer, LanguagePackKey::kEn_Es);
  EXPECT_EQ(old_ready_count, 0);
  EXPECT_EQ(new_ready_count, 0);
  EXPECT_TRUE(PackPath(LanguagePackKey::kEn_Es).empty());
}

TEST_F(TranslateKitLanguagePackComponentTest,
       ConcurrentRegistersCoalesceAndDowngradeAfterReentrantUninstall) {
  // 1. Two concurrent `Register()` calls coalesce into one CUS registration and
  // deliver `kAlreadyRegistered` to the queued caller once the first succeeds.
  int register_calls = 0;
  EXPECT_CALL(service_, RegisterComponent(_))
      .WillRepeatedly([&](const ComponentRegistration& reg) {
        service_state_.installers[reg.app_id] = reg.installer;
        ++register_calls;
        return true;
      });

  base::test::TestFuture<RegistrationResult> first_reg;
  base::test::TestFuture<RegistrationResult> second_reg;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    first_reg.GetCallback(), base::RepeatingClosure());
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    second_reg.GetCallback(), base::RepeatingClosure());

  EXPECT_EQ(first_reg.Get(), RegistrationResult::kRegistered);
  EXPECT_EQ(second_reg.Get(), RegistrationResult::kAlreadyRegistered);
  EXPECT_EQ(register_calls, 1);

  // 2. When two coalesced callbacks run and the first uninstalls the pack, the
  // second callback is downgraded to `kCancelled`.
  base::test::TestFuture<RegistrationResult> third_reg;
  base::test::TestFuture<RegistrationResult> fourth_reg;
  base::test::TestFuture<RegistrationResult> fifth_reg;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Ja,
                    third_reg.GetCallback(), base::RepeatingClosure());
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Ja,
                    base::BindLambdaForTesting([&](RegistrationResult result) {
                      fourth_reg.SetValue(result);
                      manager_.Uninstall(&service_, pref_service(),
                                         LanguagePackKey::kEn_Ja);
                    }),
                    base::RepeatingClosure());
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Ja,
                    fifth_reg.GetCallback(), base::RepeatingClosure());

  EXPECT_EQ(third_reg.Get(), RegistrationResult::kRegistered);
  EXPECT_EQ(fourth_reg.Get(), RegistrationResult::kAlreadyRegistered);
  EXPECT_EQ(fifth_reg.Get(), RegistrationResult::kCancelled);
  WaitUntilNotUninstalling(LanguagePackKey::kEn_Ja);
}

TEST_F(TranslateKitLanguagePackComponentTest,
       UninstallDuringInFlightRegisterDefersDiskCleanupAndCancels) {
  CreateUserPackDir(LanguagePackKey::kEn_Es);
  EXPECT_CALL(service_, RegisterComponent(_)).Times(0);

  base::test::TestFuture<RegistrationResult> reg;
  int ready_count = 0;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    reg.GetCallback(),
                    base::BindLambdaForTesting([&]() { ++ready_count; }));
  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);

  EXPECT_EQ(reg.Get(), RegistrationResult::kCancelled);
  WaitUntilNotUninstalling(LanguagePackKey::kEn_Es);
  EXPECT_EQ(ready_count, 0);
  EXPECT_FALSE(base::PathExists(UserPackVersionDir(LanguagePackKey::kEn_Es)));
  EXPECT_TRUE(base::IsDirectoryEmpty(UserPackDir(LanguagePackKey::kEn_Es)));
}

TEST_F(TranslateKitLanguagePackComponentTest,
       UninstallDuringInFlightRegisterAndImmediateReregister) {
  CreateUserPackDir(LanguagePackKey::kEn_Es);

  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  int register_calls = 0;
  EXPECT_CALL(service_, RegisterComponent(_))
      .WillRepeatedly([&](const ComponentRegistration& reg) {
        EXPECT_FALSE(
            base::PathExists(UserPackVersionDir(LanguagePackKey::kEn_Es)));
        service_state_.installers[reg.app_id] = reg.installer;
        ++register_calls;
        return true;
      });

  base::test::TestFuture<RegistrationResult> first_reg;
  int first_ready_count = 0;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    first_reg.GetCallback(),
                    base::BindLambdaForTesting([&]() { ++first_ready_count; }));

  // Uninstall before the first `StartRegistration()` returns from ThreadPool,
  // then immediately re-register before `FinishRegistration()` runs.
  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  EXPECT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));

  base::test::TestFuture<RegistrationResult> second_reg;
  int second_ready_count = 0;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    second_reg.GetCallback(), base::BindLambdaForTesting([&]() {
                      ++second_ready_count;
                    }));

  EXPECT_EQ(second_reg.Get(), RegistrationResult::kRegistered);
  EXPECT_EQ(first_reg.Get(), RegistrationResult::kCancelled);
  EXPECT_EQ(first_ready_count, 0);
  EXPECT_EQ(register_calls, 1);
  EXPECT_EQ(second_ready_count, 0);
  EXPECT_FALSE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
  EXPECT_FALSE(base::PathExists(UserPackVersionDir(LanguagePackKey::kEn_Es)));
  EXPECT_TRUE(base::IsDirectoryEmpty(UserPackDir(LanguagePackKey::kEn_Es)));
  EXPECT_TRUE(service_state_.installers.contains(en_es_id));
}

TEST_F(TranslateKitLanguagePackComponentTest,
       ShutdownAndDestructionCancelInFlightOperations) {
  CreateUserPackDir(LanguagePackKey::kEn_Es);
  CreateUserPackDir(LanguagePackKey::kEn_Ja);
  EXPECT_CALL(service_, RegisterComponent(_)).Times(0);

  int reg_cb_count = 0;
  int ready_count = 0;
  auto count_reg =
      base::BindLambdaForTesting([&](RegistrationResult) { ++reg_cb_count; });
  auto count_ready = base::BindLambdaForTesting([&]() { ++ready_count; });
  {
    TranslateKitLanguagePackComponentManager local_manager;
    local_manager.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                           count_reg, count_ready);
    local_manager.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Ja);
    local_manager.Register(&service_, pref_service(), LanguagePackKey::kEn_Ja,
                           count_reg, count_ready);

    // Explicit `Shutdown()` cancels in-flight and queued work and rejects new
    // calls.
    local_manager.Shutdown();
    local_manager.Register(&service_, pref_service(), LanguagePackKey::kEn_Fr,
                           count_reg, count_ready);
  }
  {
    // Destruction without explicit `Shutdown()` also cancels in-flight and
    // queued work.
    TranslateKitLanguagePackComponentManager local_manager;
    local_manager.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                           count_reg, count_ready);
    local_manager.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                           count_reg, count_ready);
  }

  FlushPendingTasks();
  EXPECT_EQ(reg_cb_count, 0);
  EXPECT_EQ(ready_count, 0);
  EXPECT_TRUE(service_state_.installers.empty());
}

TEST_F(TranslateKitLanguagePackComponentTest,
       UninstallWithUntrackedPolicyDoesNotWedgeUninstalling) {
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  // Pre-listed ID never registered through `manager_` (`policy_token == 0`), so
  // no `OnCustomUninstall()` callback will arrive.
  bool listed = true;
  EXPECT_CALL(service_, GetComponentIDs()).WillRepeatedly([&]() {
    return listed ? std::vector<std::string>{en_es_id}
                  : std::vector<std::string>{};
  });
  EXPECT_CALL(
      service_,
      Cancel(en_es_id, update_client::CancelMode::kDeletePartialDownload))
      .WillOnce(Return(true));
  EXPECT_CALL(service_, UnregisterComponent(en_es_id)).WillOnce([&]() {
    listed = false;
    return true;
  });

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  EXPECT_FALSE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));

  EXPECT_CALL(service_, RegisterComponent(_)).WillOnce(Return(true));
  EXPECT_EQ(RegisterSync(LanguagePackKey::kEn_Es),
            RegistrationResult::kRegistered);
}

TEST_F(TranslateKitLanguagePackComponentTest,
       ComponentReadySkipsOnReadyCallbackWhenObserverUninstalls) {
  SetRegistered(LanguagePackKey::kEn_Es, true);

  bool uninstalled = false;
  PrefChangeRegistrar registrar;
  registrar.Init(pref_service());
  registrar.Add(
      PathPref(LanguagePackKey::kEn_Es), base::BindLambdaForTesting([&]() {
        if (uninstalled || PackPath(LanguagePackKey::kEn_Es).empty()) {
          return;
        }
        uninstalled = true;
        manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
      }));

  int ready_count = 0;
  TranslateKitLanguagePackComponentInstallerPolicy policy(
      pref_service(), LanguagePackKey::kEn_Es,
      base::BindLambdaForTesting([&]() { ++ready_count; }));
  policy.ComponentReady(version(), install_dir().AppendASCII("en_es"),
                        manifest().Clone());
  WaitUntilNotUninstalling(LanguagePackKey::kEn_Es);

  EXPECT_TRUE(uninstalled);
  EXPECT_EQ(ready_count, 0);
}

TEST_F(TranslateKitLanguagePackComponentTest,
       PostedAlreadyRegisteredReportsCancelledAfterUninstall) {
  ASSERT_EQ(RegisterSync(LanguagePackKey::kEn_Es),
            RegistrationResult::kRegistered);

  base::test::TestFuture<RegistrationResult> future;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    future.GetCallback(), base::DoNothing());
  EXPECT_FALSE(future.IsReady());
  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);

  EXPECT_EQ(future.Get(), RegistrationResult::kCancelled);
  WaitUntilNotUninstalling(LanguagePackKey::kEn_Es);
}

TEST_F(TranslateKitLanguagePackComponentTest,
       ReregisterDuringPendingUnregistrationInstallsFreshToken) {
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  int old_ready_count = 0;
  ASSERT_EQ(
      RegisterSync(LanguagePackKey::kEn_Es,
                   base::BindLambdaForTesting([&]() { ++old_ready_count; })),
      RegistrationResult::kRegistered);
  scoped_refptr<update_client::CrxInstaller> old_installer =
      service_state_.installers.at(en_es_id);

  EXPECT_CALL(
      service_,
      Cancel(en_es_id, update_client::CancelMode::kDeletePartialDownload))
      .WillOnce(Return(true));
  EXPECT_CALL(service_, UnregisterComponent(en_es_id)).WillOnce(Return(true));

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  ASSERT_THAT(service_.GetComponentIDs(), testing::Contains(en_es_id));

  int register_calls = 0;
  EXPECT_CALL(service_, RegisterComponent(_))
      .WillOnce([&](const ComponentRegistration& reg) {
        service_state_.installers[reg.app_id] = reg.installer;
        ++register_calls;
        return true;
      });

  int new_ready_count = 0;
  base::test::TestFuture<RegistrationResult> reregister;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    reregister.GetCallback(),
                    base::BindLambdaForTesting([&]() { ++new_ready_count; }));
  EXPECT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
  old_installer->Uninstall();
  EXPECT_EQ(reregister.Get(), RegistrationResult::kRegistered);
  EXPECT_EQ(register_calls, 1);
  EXPECT_TRUE(IsRegistered(LanguagePackKey::kEn_Es));

  InstallPackOnInstaller(*old_installer, LanguagePackKey::kEn_Es);
  EXPECT_EQ(old_ready_count, 0);
  InstallPackOnInstaller(*service_state_.installers.at(en_es_id),
                         LanguagePackKey::kEn_Es);
  EXPECT_EQ(new_ready_count, 1);
}

TEST_F(TranslateKitLanguagePackComponentTest,
       RegisterComponentFailureReportsCancelledAndRunsQueuedScan) {
  int register_calls = 0;
  EXPECT_CALL(service_, RegisterComponent(_))
      .WillOnce([&](const ComponentRegistration&) {
        ++register_calls;
        return false;
      })
      .WillOnce([&](const ComponentRegistration& reg) {
        ++register_calls;
        service_state_.installers[reg.app_id] = reg.installer;
        return true;
      });

  base::test::TestFuture<RegistrationResult> first_reg;
  base::test::TestFuture<RegistrationResult> second_reg;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    first_reg.GetCallback(), base::DoNothing());
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    second_reg.GetCallback(), base::DoNothing());

  EXPECT_EQ(first_reg.Get(), RegistrationResult::kCancelled);
  EXPECT_EQ(second_reg.Get(), RegistrationResult::kRegistered);
  EXPECT_EQ(register_calls, 2);
}

TEST_F(TranslateKitLanguagePackComponentTest,
       RunCallbacksDropsRemainingCallbacksWhenBrowserShuttingDown) {
  base::ScopedClosureRunner reset_shutting_down(base::BindOnce(
      []() { TestingBrowserProcess::GetGlobal()->SetShuttingDown(false); }));

  int first_calls = 0;
  int second_calls = 0;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    base::BindLambdaForTesting([&](RegistrationResult result) {
                      ++first_calls;
                      EXPECT_EQ(result, RegistrationResult::kCancelled);
                      TestingBrowserProcess::GetGlobal()->SetShuttingDown(true);
                    }),
                    base::DoNothing());
  manager_.Register(
      &service_, pref_service(), LanguagePackKey::kEn_Es,
      base::BindLambdaForTesting([&](RegistrationResult) { ++second_calls; }),
      base::DoNothing());

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  FlushPendingTasks();
  EXPECT_EQ(first_calls, 1);
  EXPECT_EQ(second_calls, 0);
}

TEST_F(TranslateKitLanguagePackComponentTest,
       PolicyDestructionWithoutOnCustomUninstallUnblocksQueuedRegister) {
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  ASSERT_EQ(RegisterSync(LanguagePackKey::kEn_Es),
            RegistrationResult::kRegistered);
  scoped_refptr<update_client::CrxInstaller> delayed_installer;
  EXPECT_CALL(
      service_,
      Cancel(en_es_id, update_client::CancelMode::kDeletePartialDownload))
      .WillOnce(Return(true));
  EXPECT_CALL(service_, UnregisterComponent(en_es_id))
      .WillOnce([&](const std::string& id) {
        delayed_installer = service_state_.installers.at(id);
        return true;
      });

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  ASSERT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));

  base::test::TestFuture<RegistrationResult> reregister;
  manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                    reregister.GetCallback(), base::DoNothing());
  FlushPendingTasks();
  EXPECT_FALSE(reregister.IsReady());

  service_state_.installers.erase(en_es_id);
  delayed_installer.reset();
  EXPECT_EQ(reregister.Get(), RegistrationResult::kRegistered);
  EXPECT_FALSE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
}

TEST_F(TranslateKitLanguagePackComponentTest,
       ExternalOnCustomUninstallWhileIdleClearsTrackedRegistration) {
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  ASSERT_EQ(RegisterSync(LanguagePackKey::kEn_Es),
            RegistrationResult::kRegistered);
  scoped_refptr<update_client::CrxInstaller> installer =
      service_state_.installers.at(en_es_id);

  installer->Uninstall();
  FlushPendingTasks();
  ASSERT_THAT(service_.GetComponentIDs(), testing::Contains(en_es_id));

  EXPECT_EQ(RegisterSync(LanguagePackKey::kEn_Es),
            RegistrationResult::kRegistered);
}

// A re-entrant `Register()` during `Cancel()` must queue behind a tracked
// uninstall until the old policy's last reference drops.
TEST_F(TranslateKitLanguagePackComponentTest,
       ReentrantRegisterDuringCancelQueuesBehindTrackedUninstall) {
  ASSERT_EQ(RegisterSync(LanguagePackKey::kEn_Es),
            RegistrationResult::kRegistered);

  int register_calls = 0;
  ON_CALL(service_, RegisterComponent(_))
      .WillByDefault([&](const ComponentRegistration& reg) {
        ++register_calls;
        service_state_.installers[reg.app_id] = reg.installer;
        return true;
      });

  base::test::TestFuture<RegistrationResult> reregister;
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  EXPECT_CALL(
      service_,
      Cancel(en_es_id, update_client::CancelMode::kDeletePartialDownload))
      .WillOnce([&](const std::string&, update_client::CancelMode) {
        EXPECT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
        manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                          reregister.GetCallback(), base::DoNothing());
        return true;
      });

  scoped_refptr<update_client::CrxInstaller> delayed_installer;
  EXPECT_CALL(service_, UnregisterComponent(en_es_id))
      .WillOnce([&](const std::string& id) {
        // Keep the installer alive without calling `Uninstall()` to defer
        // completion.
        delayed_installer = service_state_.installers.at(id);
        return true;
      });

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  FlushPendingTasks();
  EXPECT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
  EXPECT_EQ(register_calls, 0);
  EXPECT_FALSE(reregister.IsReady());

  // Drop the last reference so policy teardown posts `OnUninstallComplete()`.
  service_state_.installers.erase(en_es_id);
  delayed_installer.reset();
  EXPECT_EQ(reregister.Get(), RegistrationResult::kRegistered);
  EXPECT_EQ(register_calls, 1);
  EXPECT_FALSE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
}

// A re-entrant `Register()` during `Cancel()` must wait for
// `StartDirectUninstall()` when `UnregisterComponent()` returns false.
TEST_F(TranslateKitLanguagePackComponentTest,
       ReentrantRegisterDuringCancelQueuesBehindDirectUninstall) {
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  CreateUserPackDir(LanguagePackKey::kEn_Es);
  SetInstalledPack(LanguagePackKey::kEn_Es);

  base::test::TestFuture<RegistrationResult> reregister;
  EXPECT_CALL(
      service_,
      Cancel(en_es_id, update_client::CancelMode::kDeletePartialDownload))
      .WillOnce([&](const std::string&, update_client::CancelMode) {
        EXPECT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
        manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                          reregister.GetCallback(), base::DoNothing());
        return false;
      });
  EXPECT_CALL(service_, UnregisterComponent(en_es_id)).WillOnce(Return(false));
  EXPECT_CALL(service_, RegisterComponent(_))
      .WillOnce([&](const ComponentRegistration& reg) {
        EXPECT_FALSE(
            base::PathExists(UserPackVersionDir(LanguagePackKey::kEn_Es)));
        service_state_.installers[reg.app_id] = reg.installer;
        return true;
      });

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  EXPECT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
  EXPECT_EQ(reregister.Get(), RegistrationResult::kRegistered);
  EXPECT_FALSE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
  EXPECT_TRUE(service_state_.installers.contains(en_es_id));
}

// Without a tracked policy (`policy_token == 0`), a re-entrant `Register()`
// during `UnregisterComponent()` must flush right away once unregister
// succeeds.
TEST_F(TranslateKitLanguagePackComponentTest,
       ReentrantRegisterDuringUntrackedUnregisterFlushesImmediately) {
  const std::string en_es_id = GetPackComponentId(LanguagePackKey::kEn_Es);
  SetRegistered(LanguagePackKey::kEn_Es, true);

  base::test::TestFuture<RegistrationResult> reregister;
  EXPECT_CALL(service_, UnregisterComponent(en_es_id))
      .WillOnce([&](const std::string&) {
        EXPECT_TRUE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
        manager_.Register(&service_, pref_service(), LanguagePackKey::kEn_Es,
                          reregister.GetCallback(), base::DoNothing());
        return true;
      });

  manager_.Uninstall(&service_, pref_service(), LanguagePackKey::kEn_Es);
  EXPECT_FALSE(manager_.IsUninstalling(LanguagePackKey::kEn_Es));
  EXPECT_EQ(reregister.Get(), RegistrationResult::kRegistered);
  EXPECT_TRUE(service_state_.installers.contains(en_es_id));
}

}  // namespace component_updater
