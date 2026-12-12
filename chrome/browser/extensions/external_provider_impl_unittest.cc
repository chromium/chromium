// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/external_provider_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/time/time.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/extensions/extension_management.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/extension_service_test_base.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/extensions/external_provider_manager.h"
#include "chrome/browser/extensions/external_testing_loader.h"
#include "chrome/browser/extensions/low_trust_policy_install_block_manager.h"
#include "chrome/browser/extensions/updater/extension_updater.h"
#include "chrome/browser/web_applications/preinstalled_app_install_features.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/extensions/extension_test_util.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/install_flag.h"
#include "extensions/browser/install_verifier.h"
#include "extensions/browser/pending_extension_manager.h"
#include "extensions/browser/permissions/permissions_updater.h"
#include "extensions/browser/pref_names.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/browser/updater/extension_cache_fake.h"
#include "extensions/browser/updater/extension_downloader_test_helper.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_builder.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/customization/customization_document.h"
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "chrome/browser/global_features.h"
#include "chromeos/ash/components/system/fake_statistics_provider.h"
#include "chromeos/ash/components/system/statistics_provider.h"
#include "components/user_manager/scoped_user_manager.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#else
#include "chrome/browser/extensions/preinstalled_extensions.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/test/test_reg_util_win.h"
#include "base/win/registry.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#include "base/test/run_until.h"
#include "chrome/browser/extensions/extension_management_test_util.h"
#include "chrome/browser/extensions/external_policy_loader.h"
#include "chrome/browser/extensions/forced_extensions/install_stage_tracker_factory.h"
#include "chrome/browser/extensions/policy_dse_ntp_override_metrics_reporter.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "extensions/browser/forced_extensions/install_stage_tracker.h"
#include "extensions/browser/install/crx_install_error.h"
#endif

namespace extensions {

namespace {

struct TestServerExtension {
  const char* update_path;
  const char* app_id;
  const char* app_path;
  const char* version;
  const char* crx_path;
};

constexpr const TestServerExtension kInAppPaymentsApp{
    "/update_manifest", extension_misc::kInAppPaymentsSupportAppId,
    "/dummyiap.crx", "1.0.0.4", "extensions/dummyiap.crx"};

constexpr const TestServerExtension kGoodApp{
    "/update_good", "ldnnhddmnhbkjipkidpdiheffobcpfmf", "/good.crx", "1.0.0.0",
    "extensions/good.crx"};

constexpr const TestServerExtension kTestServerExtensions[] = {
    kInAppPaymentsApp,
    kGoodApp,
};

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
const char kExternalExtensionId[] = "ghpipljflpbfljcfjlhfbfcpoklobpji";
#endif

#if BUILDFLAG(IS_WIN)
const char kExternalExtensionCrxPath[] =
    "external_extension\\ghpipljflpbfljcfjlhfbfcpoklobpji.crx";
const wchar_t kExternalExtensionRegistryKey[] =
    L"Software\\Google\\Chrome\\Extensions\\ghpipljflpbfljcfjlhfbfcpoklobpji";
#endif

class ExternalProviderImplTest : public ExtensionServiceTestBase {
 public:
  ExternalProviderImplTest() = default;

  ExternalProviderImplTest(const ExternalProviderImplTest&) = delete;
  ExternalProviderImplTest& operator=(const ExternalProviderImplTest&) = delete;

  ~ExternalProviderImplTest() override = default;

  ExternalProviderManager* external_provider_manager() {
    return ExternalProviderManager::Get(profile());
  }

  ExtensionUpdater* extension_updater() {
    return ExtensionUpdater::Get(profile());
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  static constexpr char kTestUpdateUrl[] =
      "https://clients2.google.com/service/update2/crx";

  ExternalProviderImpl* AddTestingExternalProvider(
      const std::string& extension_id,
      mojom::ManifestLocation crx_location,
      mojom::ManifestLocation download_location) {
    const std::string json =
        base::StringPrintf(R"({"%s": {"external_update_url": "%s"}})",
                           extension_id.c_str(), kTestUpdateUrl);
    auto owned_provider = std::make_unique<ExternalProviderImpl>(
        external_provider_manager(),
        base::MakeRefCounted<ExternalTestingLoader>(
            json, base::FilePath(FILE_PATH_LITERAL("//absolute/path"))),
        profile(), crx_location, download_location, Extension::NO_FLAGS);
    ExternalProviderImpl* provider = owned_provider.get();
    external_provider_manager()->AddProviderForTesting(
        std::move(owned_provider));
    return provider;
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

  void InitService(bool autoupdate_enabled) {
#if BUILDFLAG(IS_CHROMEOS)
    user_manager::ScopedUserManager scoped_user_manager(
        std::make_unique<ash::FakeChromeUserManager>());
#endif
    InitializeExtensionServiceWithUpdaterAndPrefs(autoupdate_enabled);

    extension_updater()->SetExtensionCacheForTesting(
        test_extension_cache_.get());

    // For tests using autoupdate, skip preinstalled extension install, which
    // can cause updates to never finish install. Otherwise preinstall the
    // extensions, which allows testing of the preinstalled extension provider.
    profile()->GetPrefs()->SetString(prefs::kPreinstalledExtensions,
                                     autoupdate_enabled ? "" : "install");
  }

  void InitServiceWithExternalProviders(
      const std::optional<bool> block_external = std::nullopt,
      bool autoupdate_enabled = true) {
    InitService(autoupdate_enabled);

    if (block_external.has_value())
      SetExternalExtensionsBlockedByPolicy(block_external.value());

    AddExternalProviders();
  }

  // Creates and adds the external app/extension providers.
  void AddExternalProviders() {
    // This switch is set when creating a TestingProfile, but needs to be
    // removed for some ExternalProviders to be created.
    base::CommandLine::ForCurrentProcess()->RemoveSwitch(
        switches::kDisableDefaultApps);

    ProviderCollection providers;
    ExternalProviderImpl::CreateExternalProviders(external_provider_manager(),
                                                  profile(), &providers);

    for (std::unique_ptr<ExternalProviderInterface>& provider : providers)
      external_provider_manager()->AddProviderForTesting(std::move(provider));
  }

  void OverrideExternalExtensionsPath() {
    // Windows doesn't use the provider that installs the |kExternalAppId|
    // extension implicitly, so to test that the blocking policy works on
    // Windows it is installed through a Windows-specific registry provider.
#if BUILDFLAG(IS_WIN)
    EXPECT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_CURRENT_USER));
    EXPECT_EQ(
        ERROR_SUCCESS,
        external_extension_key_.Create(
            HKEY_CURRENT_USER, kExternalExtensionRegistryKey, KEY_ALL_ACCESS));
    EXPECT_EQ(
        ERROR_SUCCESS,
        external_extension_key_.WriteValue(
            L"path",
            data_dir().AppendASCII(kExternalExtensionCrxPath).value().c_str()));
    EXPECT_EQ(ERROR_SUCCESS,
              external_extension_key_.WriteValue(L"version", L"1"));
#else
    external_externsions_overrides_ =
        std::make_unique<base::ScopedPathOverride>(
            chrome::DIR_EXTERNAL_EXTENSIONS,
            data_dir().AppendASCII("external_extension"));
#endif
  }

  void SetExternalExtensionsBlockedByPolicy(const bool block_external) {
    profile()->GetPrefs()->SetBoolean(pref_names::kBlockExternalExtensions,
                                      block_external);
  }

  void InitializeExtensionServiceWithUpdaterAndPrefs(bool autoupdate_enabled) {
    ExtensionServiceInitParams params;
    // Create prefs file to make the profile not new.
    params.prefs_content = "{}";
    params.autoupdate_enabled = autoupdate_enabled;
    InitializeExtensionService(std::move(params));
    if (autoupdate_enabled) {
      extension_updater()->Start();
    }
    content::RunAllTasksUntilIdle();
  }

  // ExtensionServiceTestBase overrides:
  void SetUp() override {
    // Prevent ExtensionService from creating an initial set of external
    // providers, which has side effects (setting prefs). We create providers in
    // AddExternalProviders() above. Adding this switch is similar to browser
    // test behavior (see chrome/test/base/test_launcher_utils.cc).
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kDisableDefaultApps);
    ExtensionServiceTestBase::SetUp();
    test_server_ = std::make_unique<net::test_server::EmbeddedTestServer>();

    test_server_->RegisterRequestHandler(base::BindRepeating(
        &ExternalProviderImplTest::HandleRequest, base::Unretained(this)));
    ASSERT_TRUE(test_server_->Start());

    test_extension_cache_ = std::make_unique<ExtensionCacheFake>();

    extension_test_util::SetGalleryUpdateURL(
        test_server_->GetURL(kInAppPaymentsApp.update_path));
#if BUILDFLAG(IS_CHROMEOS)
    services_customization_document_ =
        std::make_unique<ash::ServicesCustomizationDocument>(
            TestingBrowserProcess::GetGlobal()->local_state(),
            TestingBrowserProcess::GetGlobal()
                ->GetFeatures()
                ->application_locale_storage(),
            test_url_loader_factory_.GetSafeWeakWrapper());
#endif
  }

  void TearDown() override {
#if BUILDFLAG(IS_CHROMEOS)
    services_customization_document_.reset();
#endif
    // Avoid dangling pointers.
    extension_updater()->SetExtensionCacheForTesting(nullptr);
    test_extension_cache_.reset();
    ExtensionServiceTestBase::TearDown();
  }

  void AwaitCheckForExternalUpdates() {
    base::RunLoop run_loop;
    external_provider_manager()
        ->set_external_updates_finished_callback_for_test(
            run_loop.QuitWhenIdleClosure());
    external_provider_manager()->CheckForExternalUpdates();
    run_loop.Run();
  }

 protected:
  std::unique_ptr<net::test_server::EmbeddedTestServer> test_server_;

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    GURL url = test_server_->GetURL(request.relative_url);
    for (const TestServerExtension& test_extension : kTestServerExtensions) {
      if (url.GetPath() == test_extension.update_path) {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content(CreateUpdateManifest(
            {UpdateManifestItem(test_extension.app_id)
                 .version(test_extension.version)
                 .codebase(
                     test_server_->GetURL(test_extension.app_path).spec())}));
        response->set_content_type("text/xml");
        return std::move(response);
      }
      if (url.GetPath() == test_extension.app_path) {
        base::FilePath test_data_dir;
        base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir);
        std::string contents;
        base::ReadFileToString(
            test_data_dir.AppendASCII(test_extension.crx_path), &contents);
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content(contents);
        return std::move(response);
      }
    }

    return nullptr;
  }

  std::unique_ptr<base::ScopedPathOverride> external_externsions_overrides_;
  std::unique_ptr<ExtensionCacheFake> test_extension_cache_;

#if BUILDFLAG(IS_CHROMEOS)
  // chromeos::ServicesCustomizationExternalLoader is hooked up as an
  // ExternalLoader and depends on a functioning StatisticsProvider.
  ash::system::ScopedFakeStatisticsProvider fake_statistics_provider_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<ash::ServicesCustomizationDocument>
      services_customization_document_;
#endif

#if BUILDFLAG(IS_WIN)
  // Registry key pointing to the external extension for Windows.
  base::win::RegKey external_extension_key_;
  registry_util::RegistryOverrideManager registry_override_manager_;
#endif
};

}  // namespace

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#if !BUILDFLAG(IS_ANDROID)
// The in-app payments app is not bundled on Android, see crbug.com/409396604.
TEST_F(ExternalProviderImplTest, InAppPayments) {
  InitServiceWithExternalProviders();

  AwaitCheckForExternalUpdates();

  EXPECT_TRUE(registry()->GetInstalledExtension(kInAppPaymentsApp.app_id));
  EXPECT_TRUE(registrar()->IsExtensionEnabled(kInAppPaymentsApp.app_id));
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ExternalProviderImplTest, DocsOfflineExtensionIsDefaultInstalled) {
  // No need to test the actual auto update, that's tested above and below.
  // Also, we don't have a dummy test CRX for Docs Offline like we do for
  // In-App Payments above. Attempting to test with the real Docs Offline CRX
  // causes test crashes in service worker setup and isn't really appropriate
  // for a unit test anyway. We just want to ensure the update is scheduled.
  InitServiceWithExternalProviders(std::nullopt, /*autoupdate_enabled=*/false);

  AwaitCheckForExternalUpdates();

  // Verify the loader successfully registered the pending extension.
  auto* manager = PendingExtensionManager::Get(profile());
  ASSERT_TRUE(manager);
  EXPECT_TRUE(manager->IsIdPending(extension_misc::kDocsOfflineExtensionId));
}

TEST_F(ExternalProviderImplTest, DocsOfflineExtensionIsNotReinstalled) {
  InitService(/*autoupdate_enabled=*/false);

  // Simulate external extensions being installed on a previous Chrome run.
  profile()->GetPrefs()->SetInteger(
      prefs::kPreinstalledExtensionsInstallState,
      static_cast<int>(preinstalled_extensions::InstallState::
                           kAlreadyInstalledPreinstalledExtensions));
  AddExternalProviders();

  AwaitCheckForExternalUpdates();

  // The extension should not be pending.
  auto* manager = PendingExtensionManager::Get(profile());
  EXPECT_FALSE(manager->IsIdPending(extension_misc::kDocsOfflineExtensionId));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(ExternalProviderImplTest, BlockedExternalUserProviders) {
  OverrideExternalExtensionsPath();
  InitServiceWithExternalProviders(true);

  AwaitCheckForExternalUpdates();

  EXPECT_FALSE(registry()->GetInstalledExtension(kExternalExtensionId));
}

TEST_F(ExternalProviderImplTest, NotBlockedExternalUserProviders) {
  OverrideExternalExtensionsPath();
  InitServiceWithExternalProviders(false);

  TestExtensionRegistryObserver observer(registry());
  AwaitCheckForExternalUpdates();
  observer.WaitForExtensionInstalled();

  EXPECT_TRUE(registry()->GetInstalledExtension(kExternalExtensionId));
}
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

// Desktop Android does not support web apps.
#if BUILDFLAG(ENABLE_PLATFORM_APPS)
TEST_F(ExternalProviderImplTest, WebAppMigrationFlag) {
  InitService(/*autoupdate_enabled=*/true);

  const std::string json = base::StringPrintf(
      R"(
        {
          "%s": {
            "external_update_url": "%s",
            "web_app_migration_flag": "TestFeature"
          }
        }
      )",
      kGoodApp.app_id,
      test_server_->GetURL(kGoodApp.update_path).spec().c_str());
  external_provider_manager()->AddProviderForTesting(
      std::make_unique<ExternalProviderImpl>(
          external_provider_manager(),
          base::MakeRefCounted<ExternalTestingLoader>(
              json, base::FilePath(FILE_PATH_LITERAL("//absolute/path"))),
          profile(), mojom::ManifestLocation::kExternalPref,
          mojom::ManifestLocation::kExternalPrefDownload, Extension::NO_FLAGS));

  // App is not installed, we should not install if the flag is enabled.
  {
    base::AutoReset<bool> testing_scope =
        web_app::SetPreinstalledAppInstallFeatureAlwaysEnabledForTesting();
    AwaitCheckForExternalUpdates();
    EXPECT_FALSE(registry()->GetInstalledExtension(kGoodApp.app_id));
  }

  // Disable the flag to install the app.
  {
    AwaitCheckForExternalUpdates();
    EXPECT_TRUE(registry()->GetInstalledExtension(kGoodApp.app_id));
  }

  // App is now installed, we should not uninstall if the flag is enabled.
  {
    base::AutoReset<bool> testing_scope =
        web_app::SetPreinstalledAppInstallFeatureAlwaysEnabledForTesting();
    AwaitCheckForExternalUpdates();
    EXPECT_TRUE(registry()->GetInstalledExtension(kGoodApp.app_id));
  }
}
#endif  // BUILDFLAG(ENABLE_PLATFORM_APPS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
// Verifies that cached low-trust-blocked forced policy extensions skip CRX
// downloads and report a terminal policy decline in a low-trust environment,
// and resume queueing once trust is restored.
TEST_F(ExternalProviderImplTest, LowTrustBlockedScannerBypass) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBlockPolicyDseNtpOverridesInLowTrust);

  InitService(/*autoupdate_enabled=*/false);

  // 1. Simulate an unmanaged (low trust) environment.
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::NONE);
  policy::ScopedManagementServiceOverrideForTesting profile_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::NONE);

  ExternalProviderImpl* provider = AddTestingExternalProvider(
      kGoodApp.app_id, mojom::ManifestLocation::kInvalidLocation,
      mojom::ManifestLocation::kExternalPolicyDownload);

  // Run the initial scan.
  provider->VisitRegisteredExtension();

  // First time: Since the extension is NOT yet in the blocked preference cache,
  // it should be added to the pending manager.
  auto* manager = PendingExtensionManager::Get(profile());
  EXPECT_TRUE(manager->IsIdPending(kGoodApp.app_id));

  // Clear it for the next scan.
  manager->Remove(kGoodApp.app_id);

  // 2. Mark the extension as blocked by low trust in preferences.
  ExtensionManagementFactory::GetForBrowserContext(profile())
      ->low_trust_block_manager()
      ->MarkBlocked(
          kGoodApp.app_id,
          BlockedExtensionInfo{
              .override_type = util::DseNtpOverrideType::kDse,
              .update_url = "https://clients2.google.com/service/update2/crx",
              .timestamp = base::Time::Now()});
  EXPECT_TRUE(ExtensionManagementFactory::GetForBrowserContext(profile())
                  ->low_trust_block_manager()
                  ->IsBlocked(kGoodApp.app_id));

  // Run the scan again.
  {
    base::HistogramTester histograms;
    provider->VisitRegisteredExtension();
    histograms.ExpectUniqueSample("Extensions.LowTrustPolicyBlock.Action",
                                  LowTrustPolicyBlockAction::kSkippedDownload,
                                  1);
  }

  // Cached block in a low-trust environment skips the download and reports a
  // terminal policy decline so `ForceInstalledTracker` does not time out.
  EXPECT_FALSE(manager->IsIdPending(kGoodApp.app_id));
  InstallStageTracker::InstallationData install_data =
      InstallStageTrackerFactory::GetForBrowserContext(profile())->Get(
          kGoodApp.app_id);
  EXPECT_EQ(InstallStageTracker::FailureReason::CRX_INSTALL_ERROR_DECLINED,
            install_data.failure_reason);
  EXPECT_EQ(CrxInstallErrorDetail::DISALLOWED_BY_POLICY,
            install_data.install_error_detail);
  // No CRX was unpacked, so the extension type is unknown. Formatting the data
  // (as `ForceInstalledMetrics` does when logging failures) must not crash.
  EXPECT_FALSE(install_data.extension_type);
  EXPECT_FALSE(
      InstallStageTracker::GetFormattedInstallationData(install_data).empty());

  // 3. Simulate transition to a managed (trusted) environment.
  policy::ScopedManagementServiceOverrideForTesting trusted_profile_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::CLOUD);

  // Run the scan again.
  provider->VisitRegisteredExtension();

  // Third time: Since the environment is now trusted, it should not be
  // skipped, and it should be added to the pending manager. The ID remains
  // preserved in the blocked cache.
  EXPECT_TRUE(manager->IsIdPending(kGoodApp.app_id));
  EXPECT_TRUE(ExtensionManagementFactory::GetForBrowserContext(profile())
                  ->low_trust_block_manager()
                  ->IsBlocked(kGoodApp.app_id));
}

// Tests that when a user-installed extension overriding NTP settings is already
// present, a subsequent policy update attempting to install the same extension
// in a low-trust environment does not override its location to policy-managed.
TEST_F(ExternalProviderImplTest, LowTrustPolicyTakeoverPrevention) {
  // `InstallVerifier` enforces webstore signatures for non-unpacked extensions
  // in Google Chrome branded Win/Mac builds, which would leave this
  // locally-built extension disabled with DISABLE_NOT_VERIFIED. Bypass it so
  // the test exercises only the low-trust policy logic.
  ScopedInstallVerifierBypassForTest ignore_verification;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBlockPolicyDseNtpOverridesInLowTrust);

  InitService(/*autoupdate_enabled=*/false);

  base::FilePath extension_dir =
      temp_dir().GetPath().AppendASCII("user_extension");
  ASSERT_TRUE(base::CreateDirectory(extension_dir));
  ASSERT_TRUE(base::WriteFile(extension_dir.AppendASCII("custom_newtab.html"),
                              "<html></html>"));

  constexpr char kPublicKey[] =
      "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQDasz2sLsAlmcF0v7/FGwzWVP/T+"
      "CLhvWpojKckVp8RH0bN/x3HvQ8FUweTymsaLbqxMHn8LbMOYt9uvLg7MuUcs0puzo"
      "7vPEwW7FPwLdIke2Fth+uXgkBFUFvtrOoAyIXmiRRFoIi9qfNVQOvIz0nv0c7UEKo"
      "HT3UnT0ekxSl7lwIDAQAB";

  ExtensionBuilder builder("User NTP Override");
  builder.SetLocation(mojom::ManifestLocation::kInternal)
      .SetID("lbgjohhgghbkcgejgklgcmfijhbheflf")
      .SetManifestKey("key", kPublicKey)
      .AddJSON(R"(
           "chrome_url_overrides": {
             "newtab": "custom_newtab.html"
           }
         )")
      .SetPath(extension_dir);

  base::Value manifest_value = builder.BuildManifest();
  std::string manifest_json;
  ASSERT_TRUE(base::JSONWriter::Write(manifest_value, &manifest_json));
  ASSERT_TRUE(base::WriteFile(extension_dir.AppendASCII("manifest.json"),
                              manifest_json));

  auto user_extension = builder.Build();

  // Grant the extension's active permissions to simulate user consent during
  // installation, preventing DISABLE_PERMISSIONS_INCREASE on install.
  PermissionsUpdater perms_updater(profile());
  perms_updater.InitializePermissions(user_extension.get());
  perms_updater.GrantActivePermissions(user_extension.get());

  registrar()->OnExtensionInstalled(user_extension.get(),
                                    syncer::StringOrdinal(),
                                    kInstallFlagInstallImmediately);

  // Verify it is active and has kInternal location.
  ASSERT_TRUE(registry()->enabled_extensions().Contains(user_extension->id()));
  EXPECT_EQ(
      mojom::ManifestLocation::kInternal,
      registry()->GetInstalledExtension(user_extension->id())->location());

  // 2. Simulate an unmanaged (low trust) environment.
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::NONE);
  auto* management_service =
      policy::ManagementServiceFactory::GetForProfile(profile());
  policy::ScopedManagementServiceOverrideForTesting profile_management(
      management_service, policy::EnterpriseManagementAuthority::NONE);

  ExternalProviderImpl* provider = AddTestingExternalProvider(
      user_extension->id(), mojom::ManifestLocation::kInvalidLocation,
      mojom::ManifestLocation::kExternalPolicyDownload);

  // Run the provider update loop. This will synchronously trigger the scan.
  {
    base::HistogramTester histograms;
    provider->VisitRegisteredExtension();
    histograms.ExpectUniqueSample(
        "Extensions.LowTrustPolicyBlock.Action",
        LowTrustPolicyBlockAction::kBlockedPolicyTakeoverOfUserInstall, 1);
  }

  // Verify that in a low-trust environment, policy installation does not
  // override the existing user-installed extension location.
  ASSERT_TRUE(registry()->enabled_extensions().Contains(user_extension->id()));
  EXPECT_EQ(
      mojom::ManifestLocation::kInternal,
      registry()->GetInstalledExtension(user_extension->id())->location());
  ExtensionManagement* extension_management =
      ExtensionManagementFactory::GetForBrowserContext(profile());
  EXPECT_TRUE(extension_management->low_trust_block_manager()->IsBlocked(
      user_extension->id()));
  EXPECT_EQ(ManagedInstallationMode::kAllowed,
            extension_management->GetInstallationMode(user_extension.get()));

  // 3. Simulate transition to a managed (trusted) environment.
  policy::ScopedManagementServiceOverrideForTesting trusted_profile_management(
      management_service, policy::EnterpriseManagementAuthority::CLOUD);

  provider->VisitRegisteredExtension();

  // Verify that in a trusted environment, policy installation is permitted to
  // manage the extension, updating its location to kExternalPolicyDownload.
  ASSERT_TRUE(registry()->enabled_extensions().Contains(user_extension->id()));
  EXPECT_EQ(
      mojom::ManifestLocation::kExternalPolicyDownload,
      registry()->GetInstalledExtension(user_extension->id())->location());
}

// Verifies that shared `kExternalPrefDownload` providers skip low-trust-blocked
// extensions only when policy is configured, without double-counting metrics.
TEST_F(ExternalProviderImplTest,
       LowTrustBlockedSkippedBySharedPrefProviderOnlyWhenPolicyConfigured) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBlockPolicyDseNtpOverridesInLowTrust);

  InitService(/*autoupdate_enabled=*/false);

  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::NONE);
  policy::ScopedManagementServiceOverrideForTesting profile_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::NONE);

  auto* extension_management =
      ExtensionManagementFactory::GetForBrowserContext(profile());
  auto set_policy = [&](ManagedInstallationMode mode) {
    {
      ExtensionManagementPolicyUpdater updater(policy_provider());
      if (mode == ManagedInstallationMode::kAllowed) {
        updater.UnsetPerExtensionSettings(kGoodApp.app_id);
      } else {
        updater.SetIndividualExtensionAutoInstalled(
            kGoodApp.app_id, kTestUpdateUrl,
            /*forced=*/mode == ManagedInstallationMode::kForced);
      }
    }
    // Policy updates propagate asynchronously through `PolicyService`.
    return base::test::RunUntil([&] {
      return extension_management->GetConfiguredInstallationMode(
                 kGoodApp.app_id, kTestUpdateUrl) == mode;
    });
  };

  ASSERT_TRUE(set_policy(ManagedInstallationMode::kRecommended));
  LowTrustPolicyInstallBlockManager* block_manager =
      extension_management->low_trust_block_manager();
  const BlockedExtensionInfo blocked_info{
      .override_type = util::DseNtpOverrideType::kDse,
      .update_url = kTestUpdateUrl};
  block_manager->MarkBlocked(kGoodApp.app_id, blocked_info);

  ExternalProviderImpl* recommended_provider = AddTestingExternalProvider(
      kGoodApp.app_id, mojom::ManifestLocation::kInvalidLocation,
      mojom::ManifestLocation::kExternalPrefDownload);
  ExternalProviderImpl* registry_provider = AddTestingExternalProvider(
      kGoodApp.app_id, mojom::ManifestLocation::kExternalRegistry,
      mojom::ManifestLocation::kExternalPrefDownload);

  auto* pending_manager = PendingExtensionManager::Get(profile());

  // Recommended policy: both skip, only the pure policy provider logs metrics.
  {
    base::HistogramTester histograms;
    recommended_provider->VisitRegisteredExtension();
    registry_provider->VisitRegisteredExtension();
    histograms.ExpectUniqueSample("Extensions.LowTrustPolicyBlock.Action",
                                  LowTrustPolicyBlockAction::kSkippedDownload,
                                  1);
  }
  EXPECT_FALSE(pending_manager->IsIdPending(kGoodApp.app_id));

  // Forced policy: shared registry provider skips without logging metrics.
  ASSERT_TRUE(set_policy(ManagedInstallationMode::kForced));
  {
    base::HistogramTester histograms;
    registry_provider->VisitRegisteredExtension();
    histograms.ExpectTotalCount("Extensions.LowTrustPolicyBlock.Action", 0);
  }
  EXPECT_FALSE(pending_manager->IsIdPending(kGoodApp.app_id));

  // No policy: registry provider proceeds even if cached as blocked.
  ASSERT_TRUE(set_policy(ManagedInstallationMode::kAllowed));
  // Removing policy clears the block cache, so re-mark for the non-policy case.
  block_manager->MarkBlocked(kGoodApp.app_id, blocked_info);

  registry_provider->VisitRegisteredExtension();
  EXPECT_TRUE(pending_manager->IsIdPending(kGoodApp.app_id));
}

// Verifies that scanning a recommended policy provider does not trigger a
// reentrant `ExternalProviderImpl::SetPrefs()` call while iterating `prefs_`
// when a low-trust-blocked extension still has deferred management settings.
TEST_F(ExternalProviderImplTest, LowTrustDeferredSettingsReentrancy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBlockPolicyDseNtpOverridesInLowTrust);

  InitService(/*autoupdate_enabled=*/false);

  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::NONE);
  policy::ScopedManagementServiceOverrideForTesting profile_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::NONE);

  constexpr char kId0[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  constexpr char kId1[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
  constexpr char kId2[] = "cccccccccccccccccccccccccccccccc";

  // A multi-ID entry sorting before `kId1` without `installation_mode` puts
  // `kId1` in `ExtensionManagement::deferred_ids_`, while the later
  // `normal_installed` entry populates `kId1` in `settings_by_id_` as
  // recommended without clearing `deferred_ids_`.
  base::DictValue policy_dict;
  policy_dict.Set(base::StringPrintf("%s,%s", kId0, kId1),
                  base::DictValue().Set("toolbar_pin", "default_unpinned"));
  policy_dict.Set(kId1, base::DictValue()
                            .Set("installation_mode", "normal_installed")
                            .Set("update_url", kTestUpdateUrl));
  policy_dict.Set(kId2, base::DictValue()
                            .Set("installation_mode", "normal_installed")
                            .Set("update_url", kTestUpdateUrl));

  policy::PolicyMap policies;
  policies.Set(policy::key::kExtensionSettings, policy::POLICY_LEVEL_MANDATORY,
               policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
               base::Value(std::move(policy_dict)), nullptr);
  policy_provider()->UpdateChromePolicy(policies);

  auto* extension_management =
      ExtensionManagementFactory::GetForBrowserContext(profile());
  // Wait for policy propagation using `GetRecommendedInstallList()` rather than
  // `GetSettingsForId()`, which would flush `deferred_ids_` early.
  {
    SCOPED_TRACE("Waiting for recommended policy extension to propagate");
    ASSERT_TRUE(base::test::RunUntil([&] {
      return extension_management->GetRecommendedInstallList().contains(kId1);
    }));
  }

  // Mark `kId1` blocked after policy propagation so policy refresh cleanup does
  // not flush `deferred_ids_` before the provider scan.
  extension_management->low_trust_block_manager()->MarkBlocked(
      kId1,
      BlockedExtensionInfo{.override_type = util::DseNtpOverrideType::kDse,
                           .update_url = kTestUpdateUrl});
  ASSERT_TRUE(extension_management->IsExtensionBlockedByLowTrust(kId1));

  // Attach a real recommended `ExternalPolicyLoader` provider so any observer
  // notification from `ExtensionManagement` synchronously replaces `prefs_`.
  auto owned_provider = std::make_unique<ExternalProviderImpl>(
      external_provider_manager(),
      base::MakeRefCounted<ExternalPolicyLoader>(
          profile(), extension_management, ExternalPolicyLoader::RECOMMENDED),
      profile(), mojom::ManifestLocation::kInvalidLocation,
      mojom::ManifestLocation::kExternalPrefDownload, Extension::NO_FLAGS);
  ExternalProviderImpl* provider = owned_provider.get();
  external_provider_manager()->AddProviderForTesting(std::move(owned_provider));

  provider->VisitRegisteredExtension();

  auto* pending_manager = PendingExtensionManager::Get(profile());
  EXPECT_FALSE(pending_manager->IsIdPending(kId1));
  EXPECT_TRUE(pending_manager->IsIdPending(kId2));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

}  // namespace extensions
