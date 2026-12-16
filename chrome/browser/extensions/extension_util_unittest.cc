// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/extension_util.h"

#include <optional>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/extension_management_test_util.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/extension_service_test_base.h"
#include "chrome/browser/extensions/external_provider_impl.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_service_impl.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_pref_value_map.h"
#include "extensions/browser/extension_pref_value_map_factory.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/isolated_mode_extension_settings.h"
#include "extensions/browser/management_policy.h"
#include "extensions/browser/pref_names.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/browser/test_management_policy.h"
#include "extensions/browser/ui_util.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_urls.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/constants/pref_names.h"
#endif

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

namespace {

#if BUILDFLAG(IS_CHROMEOS)
constexpr char kExtensionUpdateUrl[] =
    "https://clients2.google.com/service/update2/crx";  // URL of Chrome Web
                                                        // Store backend.
#endif

}  // namespace

class ExtensionUtilUnittest : public ExtensionServiceTestBase {
 public:
  void SetUp() override {
    ExtensionServiceTestBase::SetUp();
    InitializeEmptyExtensionService();
  }
};

TEST_F(ExtensionUtilUnittest, SetAllowFileAccess) {
  constexpr char kManifest[] =
      R"({
           "name": "foo",
           "version": "1.0",
           "manifest_version": 3,
           "host_permissions": ["<all_urls>"]
         })";

  TestExtensionDir dir;
  dir.WriteManifest(kManifest);

  ChromeTestExtensionLoader loader(profile());
  // An unpacked extension would get file access by default, so disabled it on
  // the loader.
  loader.set_allow_file_access(false);

  scoped_refptr<const Extension> extension =
      loader.LoadExtension(dir.UnpackedPath());
  const std::string extension_id = extension->id();

  GURL file_url("file://etc");
  std::unique_ptr<content::WebContents> web_contents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr));
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents.get()).id();

  // Initially the file access pref will be false and the extension will not be
  // able to capture a file URL page.
  EXPECT_FALSE(util::AllowFileAccess(extension_id, profile()));
  EXPECT_FALSE(extension->permissions_data()->CanCaptureVisiblePage(
      file_url, tab_id, nullptr, CaptureRequirement::kActiveTabOrAllUrls));

  // Calling SetAllowFileAccess should reload the extension with file access.
  {
    TestExtensionRegistryObserver observer(registry(), extension_id);
    util::SetAllowFileAccess(extension_id, browser_context(), true);
    extension = observer.WaitForExtensionInstalled();
  }

  EXPECT_TRUE(util::AllowFileAccess(extension_id, profile()));
  EXPECT_TRUE(extension->permissions_data()->CanCaptureVisiblePage(
      file_url, tab_id, nullptr, CaptureRequirement::kActiveTabOrAllUrls));

  // Removing the file access should reload the extension again back to not
  // having file access.
  {
    TestExtensionRegistryObserver observer(registry(), extension_id);
    util::SetAllowFileAccess(extension_id, browser_context(), false);
    extension = observer.WaitForExtensionInstalled();
  }

  EXPECT_FALSE(util::AllowFileAccess(extension_id, profile()));
  EXPECT_FALSE(extension->permissions_data()->CanCaptureVisiblePage(
      file_url, tab_id, nullptr, CaptureRequirement::kActiveTabOrAllUrls));
}

TEST_F(ExtensionUtilUnittest, SetAllowFileAccessWhileDisabled) {
  constexpr char kManifest[] =
      R"({
           "name": "foo",
           "version": "1.0",
           "manifest_version": 3,
           "host_permissions": ["<all_urls>"]
         })";

  TestExtensionDir dir;
  dir.WriteManifest(kManifest);

  ChromeTestExtensionLoader loader(profile());
  // An unpacked extension would get file access by default, so disabled it on
  // the loader.
  loader.set_allow_file_access(false);

  scoped_refptr<const Extension> extension =
      loader.LoadExtension(dir.UnpackedPath());
  const std::string extension_id = extension->id();

  GURL file_url("file://etc");
  std::unique_ptr<content::WebContents> web_contents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr));
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents.get()).id();

  // Initially the file access pref will be false and the extension will not be
  // able to capture a file URL page.
  EXPECT_FALSE(util::AllowFileAccess(extension_id, profile()));
  EXPECT_FALSE(extension->permissions_data()->CanCaptureVisiblePage(
      file_url, tab_id, nullptr, CaptureRequirement::kActiveTabOrAllUrls));

  // Disabling the extension then calling SetAllowFileAccess should reload the
  // extension with file access.
  registrar()->DisableExtension(extension_id,
                                {disable_reason::DISABLE_USER_ACTION});
  {
    TestExtensionRegistryObserver observer(registry(), extension_id);
    util::SetAllowFileAccess(extension_id, browser_context(), true);
    extension = observer.WaitForExtensionInstalled();
  }
  // The extension should still be disabled.
  EXPECT_FALSE(registrar()->IsExtensionEnabled(extension_id));

  registrar()->EnableExtension(extension_id);
  EXPECT_TRUE(util::AllowFileAccess(extension_id, profile()));
  EXPECT_TRUE(extension->permissions_data()->CanCaptureVisiblePage(
      file_url, tab_id, nullptr, CaptureRequirement::kActiveTabOrAllUrls));

  // Disabling the extension and then removing the file access should reload it
  // again back to not having file access. Regression test for
  // crbug.com/40061772.
  registrar()->DisableExtension(extension_id,
                                {disable_reason::DISABLE_USER_ACTION});
  {
    TestExtensionRegistryObserver observer(registry(), extension_id);
    util::SetAllowFileAccess(extension_id, browser_context(), false);
    extension = observer.WaitForExtensionInstalled();
  }
  // The extension should still be disabled.
  EXPECT_FALSE(registrar()->IsExtensionEnabled(extension_id));

  registrar()->EnableExtension(extension_id);
  EXPECT_FALSE(util::AllowFileAccess(extension_id, profile()));
  EXPECT_FALSE(extension->permissions_data()->CanCaptureVisiblePage(
      file_url, tab_id, nullptr, CaptureRequirement::kActiveTabOrAllUrls));
}

TEST_F(ExtensionUtilUnittest, HasIsolatedStorage) {
  // Platform apps should have isolated storage.
  scoped_refptr<const Extension> app =
      ExtensionBuilder("foo_app", ExtensionBuilder::Type::PLATFORM_APP).Build();
  EXPECT_TRUE(app->is_platform_app());
  EXPECT_TRUE(util::HasIsolatedStorage(*app.get(), profile()));

  // Extensions should not have isolated storage.
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("foo_ext").Build();
  EXPECT_FALSE(extension->is_platform_app());
  EXPECT_FALSE(util::HasIsolatedStorage(*extension.get(), profile()));
}

TEST_F(ExtensionUtilUnittest, FixupLongExtensionName) {
  const std::string long_extension_name =
      "A very long extension name etc A very long extension name etc A very "
      "long extension name etc A very long extension name etc";
  std::u16string expected_fixup_extension_name =
      u"A very long extension name etc A very long extension name etc A very "
      u"long\u2026";

  std::u16string fixup_extension_name =
      ui_util::GetFixupExtensionNameForUIDisplay(long_extension_name);
  EXPECT_EQ(fixup_extension_name, expected_fixup_extension_name);
}

using ExtensionUtilDeathTest = testing::Test;

TEST_F(ExtensionUtilDeathTest, GetCWSWritingReviewUrl_InvalidId) {
  const ExtensionId kInvalidId = "invalid_id_format";

  for (const char* invalid_id : {kInvalidId.c_str(), "", "../../etc/passwd"}) {
    EXPECT_CHECK_DEATH(util::GetCWSWritingReviewUrl(
        invalid_id, util::CWSReviewSource::kExtensionsMenu));
  }
}

TEST_F(ExtensionUtilUnittest, GetCWSWritingReviewUrl) {
  using util::CWSReviewSource;
  const ExtensionId kValidId = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  const std::string kExpectedBaseUrl =
      base::StrCat({"https://chromewebstore.google.com/detail/", kValidId,
                    "/reviews/my-review?utm_source="});

  EXPECT_EQ(
      util::GetCWSWritingReviewUrl(kValidId, CWSReviewSource::kExtensionsMenu)
          .spec(),
      kExpectedBaseUrl + "ext_review_extensions_menu");
  EXPECT_EQ(
      util::GetCWSWritingReviewUrl(kValidId, CWSReviewSource::kExtensionsPage)
          .spec(),
      kExpectedBaseUrl + "ext_review_extensions_page");
  EXPECT_EQ(
      util::GetCWSWritingReviewUrl(kValidId, CWSReviewSource::kContextMenu)
          .spec(),
      kExpectedBaseUrl + "ext_review_context_menu");
}
#if BUILDFLAG(IS_CHROMEOS)
class ExtensionUtilWithSigninProfileUnittest : public ExtensionUtilUnittest {
 public:
  void SetUp() override {
    ExtensionUtilUnittest::SetUp();

    auto policy_service = std::make_unique<policy::PolicyServiceImpl>(
        std::vector<
            raw_ptr<policy::ConfigurationPolicyProvider, DanglingUntriaged>>{
            policy_provider()});
    signin_profile_ = testing_profile_manager()->CreateTestingProfile(
        chrome::kInitialProfile, /*prefs=*/nullptr,
        base::UTF8ToUTF16(
            base::FilePath::StringViewType(chrome::kInitialProfile)),
        0, TestingProfile::TestingFactories(),
        /*is_supervised_profile=*/false, /*is_new_profile=*/std::nullopt,
        std::move(policy_service));
    signin_profile_prefs_ = signin_profile_->GetTestingPrefService();
  }

  void TearDown() override {
    signin_profile_ = nullptr;
    signin_profile_prefs_ = nullptr;
    ExtensionUtilUnittest::TearDown();
  }

  scoped_refptr<const Extension> BuildPolicyInstalledExtension() {
    return ExtensionBuilder("foo_ext")
        .SetLocation(mojom::ManifestLocation::kExternalPolicyDownload)
        .Build();
  }

  void SetupForceList(const ExtensionIdList& extension_ids) {
    base::DictValue dict = base::DictValue();
    for (const auto& extension_id : extension_ids) {
      dict.Set(extension_id,
               base::DictValue().Set(ExternalProviderImpl::kExternalUpdateUrl,
                                     kExtensionUpdateUrl));
    }
    signin_profile_prefs_->SetManagedPref(pref_names::kInstallForceList,
                                          std::move(dict));
  }

 protected:
  raw_ptr<TestingProfile> signin_profile_;

 private:
  raw_ptr<sync_preferences::TestingPrefServiceSyncable> signin_profile_prefs_;
};

// HasIsolatedStorage() will be called when an extension is disabled, more
// precisely when its service worker is unregistered. At that moment the
// extension is already added to the disabled list of the extension registry.
// The method needs to still be able to correctly specify if the extension's
// storage is isolated or not, even if the extension is disabled.
// Regression test for b/279763783.
TEST_F(ExtensionUtilWithSigninProfileUnittest,
       HasIsolatedStorageOnDisabledExtension) {
  scoped_refptr<const Extension> policy_extension =
      BuildPolicyInstalledExtension();
  const std::string& policy_extension_id = policy_extension->id();
  EXPECT_FALSE(policy_extension->is_platform_app());

  // Extension enabled.
  ExtensionRegistry* extension_registry =
      ExtensionRegistry::Get(signin_profile_);
  extension_registry->AddEnabled(policy_extension);
  EXPECT_TRUE(util::HasIsolatedStorage(policy_extension_id, signin_profile_));

  // Extension disabled.
  extension_registry->RemoveEnabled(policy_extension_id);
  extension_registry->AddDisabled(policy_extension);
  EXPECT_TRUE(util::HasIsolatedStorage(policy_extension_id, signin_profile_));

  // Extension neither enabled, nor disabled.
  extension_registry->RemoveDisabled(policy_extension_id);
  EXPECT_FALSE(util::HasIsolatedStorage(policy_extension_id, signin_profile_));
}

TEST_F(ExtensionUtilWithSigninProfileUnittest,
       HasIsolatedStorageOnTerminatedOrBlockedExtension) {
  scoped_refptr<const Extension> policy_extension =
      BuildPolicyInstalledExtension();
  const std::string& policy_extension_id = policy_extension->id();
  EXPECT_FALSE(policy_extension->is_platform_app());

  // Extension enabled.
  ExtensionRegistry* extension_registry =
      ExtensionRegistry::Get(signin_profile_);
  extension_registry->AddEnabled(policy_extension);
  EXPECT_TRUE(util::HasIsolatedStorage(policy_extension_id, signin_profile_));

  // Extension terminated.
  extension_registry->RemoveEnabled(policy_extension_id);
  extension_registry->AddTerminated(policy_extension);
  EXPECT_TRUE(util::HasIsolatedStorage(policy_extension_id, signin_profile_));

  // Extension blocklisted.
  extension_registry->RemoveTerminated(policy_extension_id);
  extension_registry->AddBlocklisted(policy_extension);
  EXPECT_TRUE(util::HasIsolatedStorage(policy_extension_id, signin_profile_));

  // Extension blocked.
  extension_registry->RemoveBlocklisted(policy_extension_id);
  extension_registry->AddBlocked(policy_extension);
  EXPECT_TRUE(util::HasIsolatedStorage(policy_extension_id, signin_profile_));

  // Extension not found.
  extension_registry->RemoveBlocked(policy_extension_id);
  EXPECT_FALSE(util::HasIsolatedStorage(policy_extension_id, signin_profile_));
}

// Verifies that the force-installed extension policy is checked in case it
// was not found in the extension registry. When an extension is unloaded, we
// clean up state from the extension. For service worker-based extensions,
// this includes unregistering the worker, which requires access to the
// storage partition. At this point, since the extension is unloaded, it won't
// be present in the registry, but we still need to determine if the extension
// has isolated storage to pinpoint the correct storage partition.
// Regression test for b/287924795.
TEST_F(ExtensionUtilWithSigninProfileUnittest,
       HasIsolatedStorageForForceInstalledExtensions) {
  scoped_refptr<const Extension> extension1 = BuildPolicyInstalledExtension();
  scoped_refptr<const Extension> extension2 = BuildPolicyInstalledExtension();
  ExtensionRegistry* extension_registry =
      ExtensionRegistry::Get(signin_profile_);
  extension_registry->AddEnabled(extension1);
  extension_registry->AddEnabled(extension2);

  // Extensions are found in the registry, are policy-installed and run on the
  // sign-in screen.
  EXPECT_TRUE(util::HasIsolatedStorage(extension1->id(), signin_profile_));
  EXPECT_TRUE(util::HasIsolatedStorage(extension2->id(), signin_profile_));

  extension_registry->RemoveEnabled(extension1->id());
  extension_registry->RemoveEnabled(extension2->id());

  // Extensions are not found in the registry and are not force-installed.
  EXPECT_FALSE(util::HasIsolatedStorage(extension1->id(), signin_profile_));
  EXPECT_FALSE(util::HasIsolatedStorage(extension2->id(), signin_profile_));

  ExtensionIdList extension_ids;
  extension_ids.push_back(extension1->id());
  extension_ids.push_back(extension2->id());
  SetupForceList(extension_ids);

  // Extensions are not found in the registry, but are force-installed and run
  // on the sign-in screen.
  EXPECT_TRUE(util::HasIsolatedStorage(extension1->id(), signin_profile_));
  EXPECT_TRUE(util::HasIsolatedStorage(extension2->id(), signin_profile_));
}

#endif

// The clipboardWrite check behind navigator.clipboard in an extension service
// worker. The renderer-facing permission query and the browser-side write check
// both ask this, so each way it can refuse is covered.
//
// These live chrome-side rather than next to the helper: clipboardWrite is
// declared in chrome/common/extensions/api/_permission_features.json, so
// extensions_unittests cannot build an extension holding it.
TEST_F(ExtensionUtilUnittest, HasClipboardWritePermission) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("allowed")
          .SetManifestVersion(3)
          .AddAPIPermission("clipboardWrite")
          .Build();
  registrar()->AddExtension(extension.get());

  EXPECT_TRUE(util::HasClipboardWritePermission(extension->id(), profile()));
}

TEST_F(ExtensionUtilUnittest, HasClipboardWritePermission_WithoutPermission) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("no-perm").SetManifestVersion(3).Build();
  registrar()->AddExtension(extension.get());

  EXPECT_FALSE(util::HasClipboardWritePermission(extension->id(), profile()));
}

// The permission travels with the extension, so disabling it has to take the
// clipboard away from a worker that is already running.
TEST_F(ExtensionUtilUnittest, HasClipboardWritePermission_Disabled) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("disabled")
          .SetManifestVersion(3)
          .AddAPIPermission("clipboardWrite")
          .Build();
  registrar()->AddExtension(extension.get());
  registrar()->DisableExtension(extension->id(),
                                {disable_reason::DISABLE_USER_ACTION});

  EXPECT_FALSE(util::HasClipboardWritePermission(extension->id(), profile()));
}

TEST_F(ExtensionUtilUnittest, HasClipboardWritePermission_UnknownExtension) {
  EXPECT_FALSE(util::HasClipboardWritePermission(
      "abcdefghijklmnopabcdefghijklmnop", profile()));
}

class ExtensionUtilIsolatedModeUnittest : public ExtensionServiceTestBase {
 public:
  void SetUp() override {
    ExtensionServiceTestBase::SetUp();
    InitializeExtensionService(ExtensionServiceInitParams());
    RegisterPolicyProviders();

    constexpr char kManifest[] =
        R"({
             "name": "foo",
             "version": "1.0",
             "manifest_version": 3
           })";

    test_extension_dir_.WriteManifest(kManifest);

    ChromeTestExtensionLoader loader(profile());
    extension_ = loader.LoadExtension(test_extension_dir_.UnpackedPath());
    ASSERT_TRUE(extension_);
  }

 protected:
  virtual void RegisterPolicyProviders() {}

  const Extension* extension() const { return extension_.get(); }
  const ExtensionId& extension_id() const { return extension_->id(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      extensions_features::kExtensionIsolatedModeSettings};
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
  TestExtensionDir test_extension_dir_;
  scoped_refptr<const Extension> extension_;
};

// Verifies that syncing the Incognito pref while Isolated Mode is active
// updates only the Incognito pref and does not reload the extension.
TEST_F(ExtensionUtilIsolatedModeUnittest, SetIsIncognitoEnabledForSync) {
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));

  // Simulates update coming from sync.
  util::SetIsIncognitoEnabledForSync(extension_id(), profile(), true);

  // Only the incognito pref should be updated.
  EXPECT_TRUE(util::IsIncognitoEnabledForSync(extension_id(), profile()));
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_TRUE(
      ExtensionPrefs::Get(profile())->IsIncognitoEnabled(extension_id()));
  EXPECT_EQ(ExtensionPrefs::Get(profile())->GetIsolatedModeEnabledPref(
                extension_id()),
            std::nullopt);
  // Pointer identity confirms the extension was not reloaded.
  EXPECT_EQ(extension(),
            registry()->enabled_extensions().GetByID(extension_id()));
}

// Verifies that disabling Isolated Mode access while Isolated Mode is active
// updates only the Isolated Mode pref and reloads the extension.
TEST_F(ExtensionUtilIsolatedModeUnittest, SetIsIncognitoEnabled) {
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));

  // Simulates user disabling isolated mode in the extension settings page.
  util::SetIsIncognitoEnabled(extension_id(), profile(), false);

  // Only the isolated mode pref should be updated.
  EXPECT_FALSE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));
  EXPECT_EQ(ExtensionPrefs::Get(profile())->GetIsolatedModeEnabledPref(
                extension_id()),
            false);
  EXPECT_FALSE(
      ExtensionPrefs::Get(profile())->IsIncognitoEnabled(extension_id()));
  // Pointers should differ as the extension was reloaded.
  EXPECT_NE(extension(),
            registry()->enabled_extensions().GetByID(extension_id()));
}

// Verifies that when `IsolatedModeUserInstalledExtensionsSettings` is
// `kDisabledByDefault`, a user-installed extension starts disabled in Isolated
// Mode and can be enabled via `SetIsIncognitoEnabled()`, without affecting
// `IsIncognitoEnabledForSync()`.
TEST_F(ExtensionUtilIsolatedModeUnittest,
       SetIsIncognitoEnabled_UserInstalledDisabledByDefault) {
  // With `kDisabledByDefault`, the extension starts disabled in Isolated Mode.
  testing_pref_service()->SetManagedPref(
      pref_names::kIsolatedModeUserInstalledExtensionsSettings,
      base::Value(std::to_underlying(
          IsolatedModeUserInstalledExtensionsSetting::kDisabledByDefault)));
  EXPECT_FALSE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));

  // Enabling the extension updates Isolated Mode without affecting sync.
  util::SetIsIncognitoEnabled(extension_id(), profile(), true);
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));
}

// Verifies that `util::IsIsolatedModePrefEnabled()` defaults to true across
// installation modes when no policy or per-extension preference is set, and
// returns the stored preference once set.
TEST_F(ExtensionUtilIsolatedModeUnittest, IsIsolatedModePrefEnabled) {
  // User-installed extensions are enabled by default.
  EXPECT_TRUE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));

  // Policy-recommended extensions are enabled by default.
  {
    ExtensionManagementPrefUpdater<sync_preferences::TestingPrefServiceSyncable>
        pref_updater(testing_pref_service());
    pref_updater.SetIndividualExtensionAutoInstalled(
        extension_id(), extension_urls::kChromeWebstoreUpdateURL,
        /*forced=*/false);
  }
  EXPECT_TRUE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));

  // Force-installed extensions are enabled by default.
  {
    ExtensionManagementPrefUpdater<sync_preferences::TestingPrefServiceSyncable>
        pref_updater(testing_pref_service());
    pref_updater.SetIndividualExtensionAutoInstalled(
        extension_id(), extension_urls::kChromeWebstoreUpdateURL,
        /*forced=*/true);
  }
  EXPECT_TRUE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));

  // Stored preferences take precedence over the default.
  ExtensionPrefs::Get(profile())->SetIsIsolatedModeEnabled(extension_id(),
                                                           false);
  EXPECT_FALSE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));

  ExtensionPrefs::Get(profile())->SetIsIsolatedModeEnabled(extension_id(),
                                                           true);
  EXPECT_TRUE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));
}

// Verifies that `util::IsIsolatedModePrefEnabled()` applies
// `IsolatedModeUserInstalledExtensionsSettings` to user-installed and
// recommended extensions, does not apply it to force-installed extensions, and
// prioritizes stored preferences over the policy default.
TEST_F(ExtensionUtilIsolatedModeUnittest,
       IsIsolatedModePrefEnabled_UserInstalledPolicy) {
  // User-installed extensions follow
  // `IsolatedModeUserInstalledExtensionsSettings`.
  testing_pref_service()->SetManagedPref(
      pref_names::kIsolatedModeUserInstalledExtensionsSettings,
      base::Value(std::to_underlying(
          IsolatedModeUserInstalledExtensionsSetting::kEnabledByDefault)));
  EXPECT_TRUE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));

  testing_pref_service()->SetManagedPref(
      pref_names::kIsolatedModeUserInstalledExtensionsSettings,
      base::Value(std::to_underlying(
          IsolatedModeUserInstalledExtensionsSetting::kBlocked)));
  EXPECT_FALSE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));

  testing_pref_service()->SetManagedPref(
      pref_names::kIsolatedModeUserInstalledExtensionsSettings,
      base::Value(std::to_underlying(
          IsolatedModeUserInstalledExtensionsSetting::kDisabledByDefault)));
  EXPECT_FALSE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));

  // Force-installed extensions remain enabled by default under
  // `kDisabledByDefault`.
  {
    ExtensionManagementPrefUpdater<sync_preferences::TestingPrefServiceSyncable>
        pref_updater(testing_pref_service());
    pref_updater.SetIndividualExtensionAutoInstalled(
        extension_id(), extension_urls::kChromeWebstoreUpdateURL,
        /*forced=*/true);
  }
  EXPECT_TRUE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));

  // Policy-recommended extensions follow `kDisabledByDefault`.
  {
    ExtensionManagementPrefUpdater<sync_preferences::TestingPrefServiceSyncable>
        pref_updater(testing_pref_service());
    pref_updater.SetIndividualExtensionAutoInstalled(
        extension_id(), extension_urls::kChromeWebstoreUpdateURL,
        /*forced=*/false);
  }
  EXPECT_FALSE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));

  // A stored preference takes precedence over `kDisabledByDefault`.
  ExtensionPrefs::Get(profile())->SetIsIsolatedModeEnabled(extension_id(),
                                                           true);
  EXPECT_TRUE(util::IsIsolatedModePrefEnabled(extension_id(), profile()));
}

// Verifies that when `IsolatedModeForceInstalledExtensionsSettings` is
// `kEnabledByDefault`, a force-installed extension is enabled in Isolated Mode
// by default when the per-extension preference is unset and can be disabled by
// the user, while `IsIncognitoEnabledForSync` remains unaffected.
TEST_F(ExtensionUtilIsolatedModeUnittest,
       IsolatedModeForceInstalledExtensionsSettings_EnabledByDefault) {
  {
    ExtensionManagementPrefUpdater<sync_preferences::TestingPrefServiceSyncable>
        pref_updater(testing_pref_service());
    pref_updater.SetIndividualExtensionAutoInstalled(
        extension_id(), extension_urls::kChromeWebstoreUpdateURL,
        /*forced=*/true);
  }

  testing_pref_service()->SetManagedPref(
      pref_names::kIsolatedModeForceInstalledExtensionsSettings,
      base::Value(std::to_underlying(
          IsolatedModeForceInstalledExtensionsSetting::kEnabledByDefault)));
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));

  util::SetIsIncognitoEnabled(extension_id(), profile(), false);
  EXPECT_FALSE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));
}

// Verifies that when `kExtensionIsolatedModeSettings` is disabled, extensions
// default to disabled in Isolated Mode and can still be toggled by the user.
TEST_F(ExtensionUtilIsolatedModeUnittest, FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      extensions_features::kExtensionIsolatedModeSettings);

  // User-installed extensions default to disabled.
  EXPECT_FALSE(util::IsIncognitoEnabled(extension(), profile()));

  // A `kBlocked` policy is ignored.
  testing_pref_service()->SetManagedPref(
      pref_names::kIsolatedModeUserInstalledExtensionsSettings,
      base::Value(std::to_underlying(
          IsolatedModeUserInstalledExtensionsSetting::kBlocked)));
  EXPECT_FALSE(util::MustRemainIsolatedModeDisabled(extension(), profile()));

  // Force-installed extensions also default to disabled and are not locked.
  {
    ExtensionManagementPrefUpdater<sync_preferences::TestingPrefServiceSyncable>
        pref_updater(testing_pref_service());
    pref_updater.SetIndividualExtensionAutoInstalled(
        extension_id(), extension_urls::kChromeWebstoreUpdateURL,
        /*forced=*/true);
  }
  EXPECT_FALSE(util::IsIncognitoEnabled(extension(), profile()));
  EXPECT_FALSE(util::MustRemainIsolatedModeEnabled(extension(), profile()));

  // Users can still toggle the extension manually.
  util::SetIsIncognitoEnabled(extension_id(), profile(), true);
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
}

class ExtensionUtilMustRemainIsolatedModeEnabledUnittest
    : public ExtensionUtilIsolatedModeUnittest {
 public:
  void TearDown() override {
    ExtensionSystem::Get(profile())->management_policy()->UnregisterProvider(
        &policy_provider_);
    ExtensionUtilIsolatedModeUnittest::TearDown();
  }

 protected:
  void RegisterPolicyProviders() override {
    ExtensionSystem::Get(profile())->management_policy()->RegisterProvider(
        &policy_provider_);
  }

 private:
  TestManagementPolicyProvider policy_provider_{
      TestManagementPolicyProvider::MUST_REMAIN_ISOLATED_MODE_ENABLED};
};

// Verifies that when Enterprise Isolated Mode is enabled and the extension must
// remain enabled in Isolated Mode, IsIncognitoEnabled returns true and
// ExtensionPrefValueMap is updated even when the stored isolated_mode pref is
// unset, while IsIncognitoEnabledForSync still reflects the incognito pref.
TEST_F(ExtensionUtilMustRemainIsolatedModeEnabledUnittest, IsIncognitoEnabled) {
  ASSERT_EQ(ExtensionPrefs::Get(profile())->GetIsolatedModeEnabledPref(
                extension_id()),
            std::nullopt);

  // Query whether the extension is enabled in Isolated Mode.
  bool is_enabled = util::IsIncognitoEnabled(extension_id(), profile());

  // The extension should be enabled in Isolated Mode and ExtensionPrefValueMap
  // should reflect the effective state set on load, while the incognito state
  // for sync remains false.
  EXPECT_TRUE(is_enabled);
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));
  EXPECT_TRUE(ExtensionPrefValueMapFactory::GetForBrowserContext(profile())
                  ->CanExtensionControlPref(extension_id(), "some_pref",
                                            /*incognito=*/true));
}

// Verifies that when Enterprise Isolated Mode is enabled and the extension must
// remain enabled in Isolated Mode, calling SetIsIncognitoEnabled does not
// modify the stored pref.
TEST_F(ExtensionUtilMustRemainIsolatedModeEnabledUnittest,
       SetIsIncognitoEnabled) {
  ExtensionPrefs* prefs = ExtensionPrefs::Get(profile());
  ASSERT_EQ(prefs->GetIsolatedModeEnabledPref(extension_id()), std::nullopt);

  // Attempt to enable the extension in Isolated Mode when the stored pref is
  // unset.
  util::SetIsIncognitoEnabled(extension_id(), profile(), true);

  // The stored isolated_mode pref should remain unset and the extension should
  // not be reloaded.
  EXPECT_EQ(prefs->GetIsolatedModeEnabledPref(extension_id()), std::nullopt);
  EXPECT_EQ(extension(),
            registry()->enabled_extensions().GetByID(extension_id()));

  // Set the stored isolated_mode pref to true and attempt to disable the
  // extension in Isolated Mode.
  prefs->SetIsIsolatedModeEnabled(extension_id(), true);
  util::SetIsIncognitoEnabled(extension_id(), profile(), false);

  // The extension should remain enabled in Isolated Mode, the stored
  // isolated_mode pref should remain true, and the extension should not be
  // reloaded.
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_EQ(prefs->GetIsolatedModeEnabledPref(extension_id()), true);
  EXPECT_EQ(extension(),
            registry()->enabled_extensions().GetByID(extension_id()));
}

// Verifies that when Enterprise Isolated Mode is enabled and the extension must
// remain enabled in Isolated Mode, SetIsIncognitoEnabledForSync can still
// modify the incognito pref.
TEST_F(ExtensionUtilMustRemainIsolatedModeEnabledUnittest,
       SetIsIncognitoEnabledForSync) {
  ExtensionPrefs* prefs = ExtensionPrefs::Get(profile());
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));

  // Simulate enabling the incognito pref via sync.
  util::SetIsIncognitoEnabledForSync(extension_id(), profile(), true);

  // The incognito pref should be updated even though the extension must remain
  // enabled in Isolated Mode.
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_TRUE(util::IsIncognitoEnabledForSync(extension_id(), profile()));
  EXPECT_TRUE(prefs->IsIncognitoEnabled(extension_id()));
  EXPECT_EQ(prefs->GetIsolatedModeEnabledPref(extension_id()), std::nullopt);

  // Simulate disabling the incognito pref via sync.
  util::SetIsIncognitoEnabledForSync(extension_id(), profile(), false);

  // The incognito pref should be updated to false while the extension remains
  // enabled in Isolated Mode.
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));
  EXPECT_FALSE(prefs->IsIncognitoEnabled(extension_id()));
  EXPECT_EQ(prefs->GetIsolatedModeEnabledPref(extension_id()), std::nullopt);
}

class ExtensionUtilMustRemainIsolatedModeDisabledUnittest
    : public ExtensionUtilIsolatedModeUnittest {
 public:
  void TearDown() override {
    ExtensionSystem::Get(profile())->management_policy()->UnregisterProvider(
        &policy_provider_);
    ExtensionUtilIsolatedModeUnittest::TearDown();
  }

 protected:
  void RegisterPolicyProviders() override {
    ExtensionSystem::Get(profile())->management_policy()->RegisterProvider(
        &policy_provider_);
  }

 private:
  TestManagementPolicyProvider policy_provider_{
      TestManagementPolicyProvider::MUST_REMAIN_ISOLATED_MODE_DISABLED};
};

// Verifies that when Enterprise Isolated Mode is enabled and the extension must
// remain disabled in Isolated Mode, IsIncognitoEnabled returns false even if
// the stored isolated_mode pref is true, and ExtensionPrefValueMap reflects the
// disabled state on load.
TEST_F(ExtensionUtilMustRemainIsolatedModeDisabledUnittest,
       IsIncognitoEnabled) {
  ExtensionPrefs* prefs = ExtensionPrefs::Get(profile());
  ASSERT_EQ(prefs->GetIsolatedModeEnabledPref(extension_id()), std::nullopt);

  // The extension should start disabled in Isolated Mode and
  // ExtensionPrefValueMap.
  EXPECT_FALSE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabledForSync(extension_id(), profile()));
  EXPECT_FALSE(ExtensionPrefValueMapFactory::GetForBrowserContext(profile())
                   ->CanExtensionControlPref(extension_id(), "some_pref",
                                             /*incognito=*/true));

  // Even when the stored isolated_mode pref is true, it remains disabled.
  prefs->SetIsIsolatedModeEnabled(extension_id(), true);
  EXPECT_FALSE(util::IsIncognitoEnabled(extension_id(), profile()));
}

// Verifies that when Enterprise Isolated Mode is enabled and the extension must
// remain disabled in Isolated Mode, SetIsIncognitoEnabled is a no-op while
// SetIsIncognitoEnabledForSync still updates the incognito pref.
TEST_F(ExtensionUtilMustRemainIsolatedModeDisabledUnittest,
       SetIsIncognitoEnabled) {
  ExtensionPrefs* prefs = ExtensionPrefs::Get(profile());
  ASSERT_EQ(prefs->GetIsolatedModeEnabledPref(extension_id()), std::nullopt);

  // Attempt to enable the extension in Isolated Mode when the stored pref is
  // unset; the pref should remain unset and the extension should not reload.
  util::SetIsIncognitoEnabled(extension_id(), profile(), true);
  EXPECT_FALSE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_EQ(prefs->GetIsolatedModeEnabledPref(extension_id()), std::nullopt);
  EXPECT_EQ(extension(),
            registry()->enabled_extensions().GetByID(extension_id()));

  // Set the stored isolated_mode pref to true and attempt to disable the
  // extension; the stored pref should be preserved and no reload should occur.
  prefs->SetIsIsolatedModeEnabled(extension_id(), true);
  util::SetIsIncognitoEnabled(extension_id(), profile(), false);
  EXPECT_FALSE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_EQ(prefs->GetIsolatedModeEnabledPref(extension_id()), true);
  EXPECT_EQ(extension(),
            registry()->enabled_extensions().GetByID(extension_id()));

  // Syncing the incognito pref should still update it while Isolated Mode
  // remains disabled.
  util::SetIsIncognitoEnabledForSync(extension_id(), profile(), true);
  EXPECT_FALSE(util::IsIncognitoEnabled(extension_id(), profile()));
  EXPECT_TRUE(util::IsIncognitoEnabledForSync(extension_id(), profile()));
  EXPECT_TRUE(prefs->IsIncognitoEnabled(extension_id()));
  EXPECT_EQ(prefs->GetIsolatedModeEnabledPref(extension_id()), true);
}

#if BUILDFLAG(IS_CHROMEOS)
// Verifies that captive portal signin profiles keep extensions enabled even
// when MustRemainIsolatedModeDisabled is active.
TEST_F(ExtensionUtilMustRemainIsolatedModeDisabledUnittest,
       CaptivePortalSignin) {
  EXPECT_FALSE(util::IsIncognitoEnabled(extension(), profile()));
  EXPECT_FALSE(util::IsIncognitoEnabled(extension_id(), profile()));

  testing_pref_service()->SetBoolean(chromeos::prefs::kCaptivePortalSignin,
                                     true);

  EXPECT_TRUE(util::IsIncognitoEnabled(extension(), profile()));
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_id(), profile()));
}
#endif

}  // namespace extensions
