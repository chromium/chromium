// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/extension_url_overrides.h"

#include <memory>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/extensions/extension_service_test_with_install.h"
#include "chrome/browser/extensions/extension_url_overrides_registrar.h"
#include "chrome/browser/extensions/external_provider_manager.h"
#include "chrome/browser/extensions/test_extension_system.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/favicon_base/favicon_callback.h"
#include "components/favicon_base/favicon_types.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/mock_external_provider.h"
#include "extensions/browser/permissions/permissions_updater.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/api/chrome_url_overrides.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/feature_switch.h"
#include "extensions/common/manifest_constants.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/user_manager_delegate_impl.h"
#include "chrome/browser/ash/settings/scoped_cros_settings_test_helper.h"
#include "chrome/browser/browser_process.h"
#include "chromeos/ash/components/settings/cros_settings.h"
#include "components/user_manager/scoped_user_manager.h"
#include "components/user_manager/user_manager_impl.h"
#endif

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

using extensions::mojom::ManifestLocation;

namespace extensions {

namespace {

constexpr char kNtpOverrideExtensionId[] = "feclidjhghfjpipmbpajpkdeemmjhlei";

std::unique_ptr<KeyedService> BuildOverrideRegistrar(
    content::BrowserContext* context) {
  return std::make_unique<ExtensionUrlOverridesRegistrar>(context);
}

class TestOverrideRegistrarObserver
    : public ExtensionUrlOverridesRegistrar::Observer {
 public:
  TestOverrideRegistrarObserver() = default;
  ~TestOverrideRegistrarObserver() override = default;

  void OnExtensionOverrideAdded(const Extension& extension) override {
    loaded_extensions_.push_back(extension.id());
  }

  void OnExtensionOverrideRemoved(const Extension& extension) override {
    unloaded_extensions_.push_back(extension.id());
  }

  const std::vector<ExtensionId>& loaded_extensions() const {
    return loaded_extensions_;
  }
  const std::vector<ExtensionId>& unloaded_extensions() const {
    return unloaded_extensions_;
  }

 private:
  std::vector<ExtensionId> loaded_extensions_;
  std::vector<ExtensionId> unloaded_extensions_;
};

}  // namespace

class ExtensionWebUITest : public testing::Test {
 public:
  ExtensionWebUITest() = default;

 protected:
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    TestExtensionSystem* system =
        static_cast<TestExtensionSystem*>(ExtensionSystem::Get(profile_.get()));
    system->CreateExtensionService(base::CommandLine::ForCurrentProcess(),
                                   base::FilePath(), false);
    ExtensionUrlOverridesRegistrar::GetFactoryInstance()->SetTestingFactory(
        profile_.get(), base::BindRepeating(&BuildOverrideRegistrar));
    ExtensionUrlOverridesRegistrar::GetFactoryInstance()->Get(profile_.get());
  }

  void TearDown() override {
    profile_.reset();
    base::RunLoop().RunUntilIdle();
  }

  ExtensionRegistrar* registrar() {
    return ExtensionRegistrar::Get(profile_.get());
  }

  std::unique_ptr<TestingProfile> profile_;
  content::BrowserTaskEnvironment task_environment_;

#if BUILDFLAG(IS_CHROMEOS)
  ash::ScopedCrosSettingsTestHelper cros_settings_test_helper_;
  user_manager::ScopedUserManager user_manager_{
      std::make_unique<user_manager::UserManagerImpl>(
          std::make_unique<ash::UserManagerDelegateImpl>(),
          g_browser_process->local_state(),
          ash::CrosSettings::Get())};
#endif
};

// Test that component extension url overrides have lower priority than
// non-component extension url overrides.
TEST_F(ExtensionWebUITest, ExtensionURLOverride) {
  const char kOverrideResource[] = "1.html";
  // Register a non-component extension.
  auto manifest =
      base::DictValue()
          .Set(manifest_keys::kName, "ext1")
          .Set(manifest_keys::kVersion, "0.1")
          .Set(manifest_keys::kManifestVersion, 2)
          .Set(api::chrome_url_overrides::ManifestKeys::kChromeUrlOverrides,
               base::DictValue().Set("bookmarks", kOverrideResource));
  scoped_refptr<const Extension> ext_unpacked(
      ExtensionBuilder()
          .SetManifest(std::move(manifest))
          .SetLocation(ManifestLocation::kUnpacked)
          .SetID("abcdefghijabcdefghijabcdefghijaa")
          .Build());
  registrar()->AddExtension(ext_unpacked.get());

  const GURL kExpectedUnpackedOverrideUrl =
      ext_unpacked->GetResourceURL(kOverrideResource);
  const GURL kBookmarksUrl(chrome::kChromeUIBookmarksURL);
  GURL changed_url = kBookmarksUrl;
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverride(&changed_url,
                                                             profile_.get()));
  EXPECT_EQ(kExpectedUnpackedOverrideUrl, changed_url);
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverrideReverse(
      &changed_url, profile_.get()));
  EXPECT_EQ(kBookmarksUrl, changed_url);

  GURL url_plus_fragment = kBookmarksUrl.Resolve("#1");
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverride(&url_plus_fragment,
                                                             profile_.get()));
  EXPECT_EQ(kExpectedUnpackedOverrideUrl.Resolve("#1"), url_plus_fragment);
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverrideReverse(
      &url_plus_fragment, profile_.get()));
  EXPECT_EQ(kBookmarksUrl.Resolve("#1"), url_plus_fragment);

  // Register a component extension
  const char kOverrideResource2[] = "2.html";
  auto manifest2 =
      base::DictValue()
          .Set(manifest_keys::kName, "ext2")
          .Set(manifest_keys::kVersion, "0.1")
          .Set(manifest_keys::kManifestVersion, 2)
          .Set(api::chrome_url_overrides::ManifestKeys::kChromeUrlOverrides,
               base::DictValue().Set("bookmarks", kOverrideResource2));
  scoped_refptr<const Extension> ext_component(
      ExtensionBuilder()
          .SetManifest(std::move(manifest2))
          .SetLocation(ManifestLocation::kComponent)
          .SetID("bbabcdefghijabcdefghijabcdefghij")
          .Build());
  registrar()->AddComponentExtension(ext_component.get());

  // Despite being registered more recently, the component extension should
  // not take precedence over the non-component extension.
  changed_url = kBookmarksUrl;
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverride(&changed_url,
                                                             profile_.get()));
  EXPECT_EQ(kExpectedUnpackedOverrideUrl, changed_url);
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverrideReverse(
      &changed_url, profile_.get()));
  EXPECT_EQ(kBookmarksUrl, changed_url);

  GURL kExpectedComponentOverrideUrl =
      ext_component->GetResourceURL(kOverrideResource2);

  // Unregister non-component extension. Only component extension remaining.
  ExtensionUrlOverrides::UnregisterChromeURLOverrides(
      profile_.get(), URLOverrides::GetChromeURLOverrides(ext_unpacked.get()));
  changed_url = kBookmarksUrl;
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverride(&changed_url,
                                                             profile_.get()));
  EXPECT_EQ(kExpectedComponentOverrideUrl, changed_url);
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverrideReverse(
      &changed_url, profile_.get()));
  EXPECT_EQ(kBookmarksUrl, changed_url);

  // This time the non-component extension was registered more recently and
  // should still take precedence.
  ExtensionUrlOverrides::RegisterOrActivateChromeURLOverrides(
      profile_.get(), URLOverrides::GetChromeURLOverrides(ext_unpacked.get()));
  changed_url = kBookmarksUrl;
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverride(&changed_url,
                                                             profile_.get()));
  EXPECT_EQ(kExpectedUnpackedOverrideUrl, changed_url);
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverrideReverse(
      &changed_url, profile_.get()));
  EXPECT_EQ(kBookmarksUrl, changed_url);
}

#if BUILDFLAG(IS_CHROMEOS)
// The "keyboard" and "activationmessage" overrides are only available on
// ChromeOS, and only to component extensions there.
TEST_F(ExtensionWebUITest, NonComponentCannotOverrideKeyboard) {
  const char kOverrideResource[] = "1.html";
  auto manifest =
      base::DictValue()
          .Set(manifest_keys::kName, "ext")
          .Set(manifest_keys::kVersion, "0.1")
          .Set(manifest_keys::kManifestVersion, 2)
          .Set(api::chrome_url_overrides::ManifestKeys::kChromeUrlOverrides,
               base::DictValue().Set("keyboard", kOverrideResource));
  scoped_refptr<const Extension> extension(
      ExtensionBuilder()
          .SetManifest(std::move(manifest))
          .SetLocation(ManifestLocation::kUnpacked)
          .SetID("abcdefghijabcdefghijabcdefghijaa")
          .Build());
  EXPECT_TRUE(URLOverrides::GetChromeURLOverrides(extension.get()).empty());
  registrar()->AddExtension(extension.get());

  GURL keyboard_url("chrome://keyboard");
  GURL changed_url = keyboard_url;
  EXPECT_FALSE(ExtensionUrlOverrides::HandleChromeURLOverride(&changed_url,
                                                              profile_.get()));
  EXPECT_EQ(keyboard_url, changed_url);
}

TEST_F(ExtensionWebUITest, NonComponentCannotOverrideActivationMessage) {
  const char kOverrideResource[] = "1.html";
  auto manifest =
      base::DictValue()
          .Set(manifest_keys::kName, "ext")
          .Set(manifest_keys::kVersion, "0.1")
          .Set(manifest_keys::kManifestVersion, 2)
          .Set(api::chrome_url_overrides::ManifestKeys::kChromeUrlOverrides,
               base::DictValue().Set("activationmessage", kOverrideResource));
  scoped_refptr<const Extension> extension(
      ExtensionBuilder()
          .SetManifest(std::move(manifest))
          .SetLocation(ManifestLocation::kUnpacked)
          .SetID("abcdefghijabcdefghijabcdefghijaa")
          .Build());
  EXPECT_TRUE(URLOverrides::GetChromeURLOverrides(extension.get()).empty());
  registrar()->AddExtension(extension.get());

  GURL activation_url("chrome://activationmessage");
  GURL changed_url = activation_url;
  EXPECT_FALSE(ExtensionUrlOverrides::HandleChromeURLOverride(&changed_url,
                                                              profile_.get()));
  EXPECT_EQ(activation_url, changed_url);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(ExtensionWebUITest, ComponentKeyboardOverride) {
  const char kOverrideResource[] = "1.html";
  auto manifest =
      base::DictValue()
          .Set(manifest_keys::kName, "keyboard_app")
          .Set(manifest_keys::kVersion, "0.1")
          .Set(manifest_keys::kManifestVersion, 2)
          .Set(api::chrome_url_overrides::ManifestKeys::kChromeUrlOverrides,
               base::DictValue().Set("keyboard", kOverrideResource));
  scoped_refptr<const Extension> extension(
      ExtensionBuilder()
          .SetManifest(std::move(manifest))
          .SetLocation(ManifestLocation::kComponent)
          .SetID("bbabcdefghijabcdefghijabcdefghij")
          .Build());
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_FALSE(URLOverrides::GetChromeURLOverrides(extension.get()).empty());
  registrar()->AddComponentExtension(extension.get());

  GURL keyboard_url("chrome://keyboard");
  GURL changed_url = keyboard_url;
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverride(&changed_url,
                                                             profile_.get()));
  EXPECT_EQ(extension->GetResourceURL(kOverrideResource), changed_url);
#else
  EXPECT_TRUE(URLOverrides::GetChromeURLOverrides(extension.get()).empty());
#endif
}

// Tests that an override entry left in prefs for a page the extension no
// longer declares an override for (e.g. registered by an older browser version
// that allowed a non-component extension to override chrome://keyboard) is
// not honored, and is removed on startup validation.
TEST_F(ExtensionWebUITest, StaleOverrideEntryIsIgnoredAndRemoved) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder()
          .SetManifest(base::DictValue()
                           .Set(manifest_keys::kName, "ext")
                           .Set(manifest_keys::kVersion, "0.1")
                           .Set(manifest_keys::kManifestVersion, 2)
                           .Set(api::chrome_url_overrides::ManifestKeys::
                                    kChromeUrlOverrides,
                                base::DictValue()
                                    .Set("bookmarks", "bookmarks.html")
                                    .Set("keyboard", "keyboard.html")))
          .SetLocation(ManifestLocation::kInternal)
          .SetID("abcdefghijabcdefghijabcdefghijaa")
          .Build();
  const URLOverrides::URLOverrideMap& overrides =
      URLOverrides::GetChromeURLOverrides(extension.get());
  EXPECT_TRUE(overrides.contains("bookmarks"));
  EXPECT_FALSE(overrides.contains("keyboard"));

  const GURL kKeyboardOverrideUrl = extension->GetResourceURL("keyboard.html");
  const GURL kBookmarksOverrideUrl =
      extension->GetResourceURL("bookmarks.html");

  // Simulate active entries registered by an older browser version.
  PrefService* prefs = profile_->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs,
                                ExtensionUrlOverrides::kExtensionURLOverrides);
    update->Set("keyboard", base::ListValue().Append(
                                base::DictValue()
                                    .Set("entry", kKeyboardOverrideUrl.spec())
                                    .Set("active", true)));
    update->Set("bookmarks", base::ListValue().Append(
                                 base::DictValue()
                                     .Set("entry", kBookmarksOverrideUrl.spec())
                                     .Set("active", true)));
  }

  registrar()->AddExtension(extension.get());

  // The stale keyboard entry must not be honored.
  const GURL kKeyboardUrl("chrome://keyboard/");
  GURL changed_url = kKeyboardUrl;
  EXPECT_FALSE(ExtensionUrlOverrides::HandleChromeURLOverride(&changed_url,
                                                              profile_.get()));
  EXPECT_EQ(kKeyboardUrl, changed_url);
  EXPECT_FALSE(ExtensionUrlOverrides::GetExtensionControllingURL(
      kKeyboardUrl, profile_.get()));
  EXPECT_EQ(0u, ExtensionUrlOverrides::GetNumberOfExtensionsOverridingURL(
                    kKeyboardUrl, profile_.get()));

  // The override that the extension still declares keeps working.
  const GURL kBookmarksUrl(chrome::kChromeUIBookmarksURL);
  changed_url = kBookmarksUrl;
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverride(&changed_url,
                                                             profile_.get()));
  EXPECT_EQ(kBookmarksOverrideUrl, changed_url);

  // Startup validation (in response to ExtensionSystem::ready()) removes the
  // stale entry, and keeps the valid one.
  static_cast<TestExtensionSystem*>(ExtensionSystem::Get(profile_.get()))
      ->SetReady();
  base::RunLoop().RunUntilIdle();

  const base::DictValue& pref_overrides =
      prefs->GetDict(ExtensionUrlOverrides::kExtensionURLOverrides);
  const base::ListValue* keyboard_overrides =
      pref_overrides.FindList("keyboard");
  ASSERT_TRUE(keyboard_overrides);
  EXPECT_TRUE(keyboard_overrides->empty());
  const base::ListValue* bookmarks_overrides =
      pref_overrides.FindList("bookmarks");
  ASSERT_TRUE(bookmarks_overrides);
  ASSERT_EQ(1u, bookmarks_overrides->size());
  EXPECT_EQ(
      kBookmarksOverrideUrl.spec(),
      CHECK_DEREF((*bookmarks_overrides)[0].GetDict().FindString("entry")));
}

TEST_F(ExtensionWebUITest, OverrideRegistrarObserver) {
  TestOverrideRegistrarObserver observer;
  ExtensionUrlOverridesRegistrar* override_registrar =
      ExtensionUrlOverridesRegistrar::GetFactoryInstance()->Get(profile_.get());
  override_registrar->AddObserver(&observer);

  scoped_refptr<const Extension> extension(
      ExtensionBuilder("ext1")
          .SetManifestKey(
              api::chrome_url_overrides::ManifestKeys::kChromeUrlOverrides,
              base::DictValue().Set("bookmarks", "1.html"))
          .Build());
  const ExtensionId id = extension->id();

  registrar()->AddExtension(extension.get());

  ASSERT_EQ(1u, observer.loaded_extensions().size());
  EXPECT_EQ(id, observer.loaded_extensions()[0]);
  EXPECT_TRUE(observer.unloaded_extensions().empty());

  registrar()->DisableExtension(id, {disable_reason::DISABLE_USER_ACTION});

  ASSERT_EQ(1u, observer.loaded_extensions().size());
  ASSERT_EQ(1u, observer.unloaded_extensions().size());
  EXPECT_EQ(id, observer.unloaded_extensions()[0]);
  override_registrar->RemoveObserver(&observer);
}

TEST_F(ExtensionWebUITest, OverrideRegistrarObserverNoOverride) {
  TestOverrideRegistrarObserver observer;
  ExtensionUrlOverridesRegistrar* override_registrar =
      ExtensionUrlOverridesRegistrar::GetFactoryInstance()->Get(profile_.get());
  override_registrar->AddObserver(&observer);

  scoped_refptr<const Extension> extension(
      ExtensionBuilder("No override").Build());

  registrar()->AddExtension(extension.get());

  EXPECT_TRUE(observer.loaded_extensions().empty());
  EXPECT_TRUE(observer.unloaded_extensions().empty());

  registrar()->DisableExtension(extension->id(),
                                {disable_reason::DISABLE_USER_ACTION});

  EXPECT_TRUE(observer.loaded_extensions().empty());
  EXPECT_TRUE(observer.unloaded_extensions().empty());
  override_registrar->RemoveObserver(&observer);
}

TEST_F(ExtensionWebUITest, TestRemovingDuplicateEntriesForHosts) {
  // Test that duplicate entries for a single extension are removed. This could
  // happen because of https://crbug.com/41354269.
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("extension")
          .SetManifestPath("chrome_url_overrides.newtab", "newtab.html")
          .Build();

  const GURL newtab_url = extension->GetResourceURL("newtab.html");

  PrefService* prefs = profile_->GetPrefs();
  {
    // Add multiple entries for the same extension.
    ScopedDictPrefUpdate update(prefs,
                                ExtensionUrlOverrides::kExtensionURLOverrides);
    base::DictValue& all_overrides = update.Get();

    auto newtab_list =
        base::ListValue()
            .Append(base::DictValue()
                        .Set("entry", newtab_url.spec())
                        .Set("active", true))
            .Append(base::DictValue()
                        .Set("entry",
                             extension->GetResourceURL("oldtab.html").spec())
                        .Set("active", true));

    all_overrides.Set("newtab", std::move(newtab_list));
  }

  registrar()->AddExtension(extension.get());
  static_cast<TestExtensionSystem*>(ExtensionSystem::Get(profile_.get()))
      ->SetReady();
  base::RunLoop().RunUntilIdle();

  // Duplicates should be removed (in response to ExtensionSystem::ready()).
  // Only a single entry should remain.
  const base::DictValue& overrides =
      prefs->GetDict(ExtensionUrlOverrides::kExtensionURLOverrides);
  const base::ListValue* newtab_overrides = overrides.FindList("newtab");
  ASSERT_TRUE(newtab_overrides);
  ASSERT_EQ(1u, newtab_overrides->size());
  const base::DictValue& override_dict = (*newtab_overrides)[0].GetDict();
  EXPECT_EQ(newtab_url.spec(), CHECK_DEREF(override_dict.FindString("entry")));
  EXPECT_TRUE(override_dict.FindBool("active").value_or(false));
}

TEST_F(ExtensionWebUITest, TestFaviconAlwaysAvailable) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("extension").Build();
  registrar()->AddExtension(extension.get());
  static_cast<TestExtensionSystem*>(ExtensionSystem::Get(profile_.get()))
      ->SetReady();

  const GURL kExtensionManifestURL = extension->GetResourceURL("manifest.json");

  std::vector<favicon_base::FaviconRawBitmapResult> favicon_results;
  auto set_favicon_results =
      [](std::vector<favicon_base::FaviconRawBitmapResult>* favicons_out,
         base::RepeatingClosure quit_closure,
         const std::vector<favicon_base::FaviconRawBitmapResult>& favicons) {
        *favicons_out = favicons;
        std::move(quit_closure).Run();
      };

  base::RunLoop run_loop;
  ExtensionUrlOverrides::GetFaviconForURL(
      profile_.get(), kExtensionManifestURL,
      base::BindOnce(set_favicon_results, &favicon_results,
                     run_loop.QuitClosure()));

  run_loop.Run();
  EXPECT_FALSE(favicon_results.empty());

  // Verify that the favicon bitmaps are not empty and are valid.
  for (const auto& favicon : favicon_results) {
    EXPECT_TRUE(favicon.is_valid());

    SkBitmap bitmap = gfx::PNGCodec::Decode(*favicon.bitmap_data);
    EXPECT_FALSE(bitmap.isNull());
    EXPECT_FALSE(bitmap.drawsNothing());
  }
}

TEST_F(ExtensionWebUITest, TestNumExtensionsOverridingURL) {
  auto load_extension_overriding_newtab = [this](const char* name) {
    base::DictValue chrome_url_overrides =
        base::DictValue().Set("newtab", "newtab.html");
    scoped_refptr<const Extension> extension =
        ExtensionBuilder(name)
            .SetLocation(ManifestLocation::kInternal)
            .SetManifestKey("chrome_url_overrides",
                            std::move(chrome_url_overrides))
            .Build();

    PermissionsUpdater(profile_.get()).GrantActivePermissions(extension.get());
    registrar()->AddExtension(extension.get());
    EXPECT_EQ(extension,
              ExtensionUrlOverrides::GetExtensionControllingURL(
                  chrome::ChromeUINewTabURLAsGURL(), profile_.get()));

    return extension.get();
  };

  const GURL& ntp_url = chrome::ChromeUINewTabURLAsGURL();

  // Load a series of extensions that override the new tab page.
  const Extension* extension1 = load_extension_overriding_newtab("one");
  ASSERT_TRUE(extension1);
  EXPECT_EQ(1u, ExtensionUrlOverrides::GetNumberOfExtensionsOverridingURL(
                    ntp_url, profile_.get()));

  const Extension* extension2 = load_extension_overriding_newtab("two");
  ASSERT_TRUE(extension2);
  EXPECT_EQ(2u, ExtensionUrlOverrides::GetNumberOfExtensionsOverridingURL(
                    ntp_url, profile_.get()));

  const Extension* extension3 = load_extension_overriding_newtab("three");
  ASSERT_TRUE(extension3);
  EXPECT_EQ(3u, ExtensionUrlOverrides::GetNumberOfExtensionsOverridingURL(
                    ntp_url, profile_.get()));

  // Disabling an extension should remove it from the override count.
  registrar()->DisableExtension(extension2->id(),
                                {disable_reason::DISABLE_USER_ACTION});
  EXPECT_EQ(2u, ExtensionUrlOverrides::GetNumberOfExtensionsOverridingURL(
                    ntp_url, profile_.get()));
}

// ChromeOS and Android don't have the System Profile.
// TODO(crbug.com/531575122): Run this test with TopChromeWebUIProfile so that
// it also covers ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
// Overrides are ignored for profiles with extensions disabled (e.g., System
// Profile).
TEST_F(ExtensionWebUITest, OverridesIgnoredWhenExtensionsDisabled) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());
  TestingProfile* system_profile = profile_manager.CreateSystemProfile();

  const char kOverrideResource[] = "1.html";
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("ext")
          .SetManifestKey(
              api::chrome_url_overrides::ManifestKeys::kChromeUrlOverrides,
              base::DictValue().Set("bookmarks", kOverrideResource))
          .Build();
  const GURL kBookmarksUrl(chrome::kChromeUIBookmarksURL);
  const GURL kOverrideUrl = extension->GetResourceURL(kOverrideResource);

  // The regular profile applies the override in both directions.
  registrar()->AddExtension(extension.get());
  GURL url = kBookmarksUrl;
  EXPECT_TRUE(
      ExtensionUrlOverrides::HandleChromeURLOverride(&url, profile_.get()));
  EXPECT_EQ(kOverrideUrl, url);
  EXPECT_TRUE(ExtensionUrlOverrides::HandleChromeURLOverrideReverse(
      &url, profile_.get()));
  EXPECT_EQ(kBookmarksUrl, url);

  // Extensions are disabled for the System Profile, so it can't have overrides
  // in practice. Add the override directly to check that the handlers would
  // ignore it even if it did. With no override, they would return false even
  // without the extensions-disabled check.
  ExtensionUrlOverrides::RegisterOrActivateChromeURLOverrides(
      system_profile, URLOverrides::GetChromeURLOverrides(extension.get()));
  url = kBookmarksUrl;
  EXPECT_FALSE(
      ExtensionUrlOverrides::HandleChromeURLOverride(&url, system_profile));
  EXPECT_EQ(kBookmarksUrl, url);
  url = kOverrideUrl;
  EXPECT_FALSE(ExtensionUrlOverrides::HandleChromeURLOverrideReverse(
      &url, system_profile));
  EXPECT_EQ(kOverrideUrl, url);
}
#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

class ExtensionWebUIOverrideURLTest : public ExtensionServiceTestWithInstall {
 public:
  ExtensionWebUIOverrideURLTest() = default;

  ExtensionWebUIOverrideURLTest(const ExtensionWebUIOverrideURLTest&) = delete;
  ExtensionWebUIOverrideURLTest& operator=(
      const ExtensionWebUIOverrideURLTest&) = delete;

  void SetUp() override;
};

void ExtensionWebUIOverrideURLTest::SetUp() {
  ExtensionServiceTestWithInstall::SetUp();
  InitializeEmptyExtensionService();
}

TEST_F(ExtensionWebUIOverrideURLTest,
       TestUninstallOfURLOverridingExtensionWithoutLoad) {
  FeatureSwitch::ScopedOverride external_prompt_override(
      FeatureSwitch::prompt_for_external_extensions(), true);

  base::FilePath crx_path =
      temp_dir().GetPath().AppendASCII("ntp_override.crx");
  PackCRX(data_dir().AppendASCII("ntp_override"),
          data_dir().AppendASCII("ntp_override.pem"), crx_path);

  ExternalProviderManager* external_provider_manager =
      ExternalProviderManager::Get(profile());
  auto external_provider = std::make_unique<MockExternalProvider>(
      external_provider_manager, ManifestLocation::kExternalPref);
  external_provider->UpdateOrAddExtension(kNtpOverrideExtensionId, "1",
                                          crx_path);
  external_provider_manager->AddProviderForTesting(
      std::move(external_provider));

  TestExtensionRegistryObserver observer(registry(), kNtpOverrideExtensionId);
  external_provider_manager->CheckForExternalUpdates();
  ASSERT_TRUE(observer.WaitForExtensionInstalled());

  // Extension should be disabled by default with right reason.
  EXPECT_TRUE(
      registry()->disabled_extensions().Contains(kNtpOverrideExtensionId));
  EXPECT_FALSE(
      registry()->enabled_extensions().Contains(kNtpOverrideExtensionId));
  EXPECT_THAT(ExtensionPrefs::Get(profile())->GetDisableReasons(
                  kNtpOverrideExtensionId),
              testing::UnorderedElementsAre(
                  disable_reason::DISABLE_EXTERNAL_EXTENSION));

  // URLOverrides pref should not be updated for disabled by default extension.
  PrefService* prefs = profile()->GetPrefs();
  const base::DictValue& overrides =
      prefs->GetDict(ExtensionUrlOverrides::kExtensionURLOverrides);
  const base::ListValue* newtab_overrides = overrides.FindList("newtab");
  EXPECT_FALSE(newtab_overrides);

  EXPECT_TRUE(registrar()->UninstallExtension(
      kNtpOverrideExtensionId, UNINSTALL_REASON_FOR_TESTING, nullptr));
  ASSERT_FALSE(registry()->GetInstalledExtension(kNtpOverrideExtensionId));
}

}  // namespace extensions
