// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/extensions/api/content_settings/content_settings_api.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/permissions/permission_manager_factory.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_switches.h"
#include "components/content_settings/core/browser/content_settings_uma_util.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/permissions/permission_manager.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/console_message.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/service_worker_context_observer.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/webplugininfo.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/api/content_settings/content_settings_service.h"
#include "extensions/browser/api/content_settings/content_settings_store.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/extension_host.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/service_worker/service_worker_test_utils.h"
#include "extensions/browser/service_worker/worker_id.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/common/api/types.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/result_catcher.h"
#include "extensions/test/test_extension_dir.h"
#include "net/base/schemeful_site.h"
#include "net/dns/mock_host_resolver.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-shared.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/task/thread_pool/thread_pool_instance.h"
#endif

#if BUILDFLAG(ENABLE_PLUGINS)
#include "content/public/browser/plugin_service.h"
#endif

namespace extensions {

using ContextType = extensions::browser_test_util::ContextType;

class ExtensionContentSettingsApiTest : public ExtensionApiTest {
 public:
  explicit ExtensionContentSettingsApiTest(
      ContextType context_type = ContextType::kNone)
      : ExtensionApiTest(context_type) {}
  ~ExtensionContentSettingsApiTest() override = default;
  ExtensionContentSettingsApiTest(const ExtensionContentSettingsApiTest&) =
      delete;
  ExtensionContentSettingsApiTest& operator=(
      const ExtensionContentSettingsApiTest&) = delete;

  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();

    // The browser might get closed later (and therefore be destroyed), so we
    // save the profile.
    profile_ = profile();
#if !BUILDFLAG(IS_ANDROID)
    // Closing the last browser window also releases a KeepAlive. Make
    // sure it's not the last one, so the message loop doesn't quit
    // unexpectedly.
    keep_alive_ = std::make_unique<ScopedKeepAlive>(
        KeepAliveOrigin::BROWSER_TEST, KeepAliveRestartOption::DISABLED);
#endif

    profile_keep_alive_ = std::make_unique<ScopedProfileKeepAlive>(
        profile_, ProfileKeepAliveOrigin::kBrowserWindow);
  }

  void TearDownOnMainThread() override {
    profile_keep_alive_.reset();
#if !BUILDFLAG(IS_ANDROID)
    // BrowserProcess::Shutdown() needs to be called in a message loop, so we
    // post a task to release the keep alive, then run the message loop.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&std::unique_ptr<ScopedKeepAlive>::reset,
                                  base::Unretained(&keep_alive_), nullptr));
    content::RunAllPendingInMessageLoop();
#endif

    ExtensionApiTest::TearDownOnMainThread();
  }

 protected:
  void CheckContentSettingsSet() {
    HostContentSettingsMap* map =
        HostContentSettingsMapFactory::GetForProfile(profile_);
    content_settings::CookieSettings* cookie_settings =
        CookieSettingsFactory::GetForProfile(profile_).get();

    // Check default content settings by using an unknown URL.
    GURL example_url("http://www.example.com");
    EXPECT_TRUE(cookie_settings->IsFullCookieAccessAllowed(
        example_url, net::SiteForCookies::FromUrl(example_url),
        url::Origin::Create(example_url), net::CookieSettingOverrides(),
        /*cookie_partition_key=*/std::nullopt));
    EXPECT_TRUE(cookie_settings->IsCookieSessionOnly(example_url));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::IMAGES));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::JAVASCRIPT));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::POPUPS));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::GEOLOCATION));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::NOTIFICATIONS));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::MEDIASTREAM_MIC));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::AUTOMATIC_DOWNLOADS));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::AUTOPLAY));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::SOUND));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              map->GetContentSetting(example_url, example_url,
                                     ContentSettingsType::ANTI_ABUSE));
    EXPECT_EQ(
        CONTENT_SETTING_ASK,
        map->GetContentSetting(example_url, example_url,
                               ContentSettingsType::CLIPBOARD_READ_WRITE));

    // Check content settings for www.google.com
    GURL url("http://www.google.com");
    EXPECT_FALSE(cookie_settings->IsFullCookieAccessAllowed(
        url, net::SiteForCookies::FromUrl(url), url::Origin::Create(url),
        net::CookieSettingOverrides(), /*cookie_partition_key=*/std::nullopt));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              map->GetContentSetting(url, url, ContentSettingsType::IMAGES));
    EXPECT_EQ(
        CONTENT_SETTING_BLOCK,
        map->GetContentSetting(url, url, ContentSettingsType::JAVASCRIPT));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              map->GetContentSetting(url, url, ContentSettingsType::POPUPS));
    EXPECT_EQ(
        CONTENT_SETTING_BLOCK,
        map->GetContentSetting(url, url, ContentSettingsType::GEOLOCATION));
    EXPECT_EQ(
        CONTENT_SETTING_BLOCK,
        map->GetContentSetting(url, url, ContentSettingsType::NOTIFICATIONS));
    EXPECT_EQ(
        CONTENT_SETTING_BLOCK,
        map->GetContentSetting(url, url, ContentSettingsType::MEDIASTREAM_MIC));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              map->GetContentSetting(url, url,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              map->GetContentSetting(url, url,
                                     ContentSettingsType::AUTOMATIC_DOWNLOADS));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              map->GetContentSetting(url, url, ContentSettingsType::AUTOPLAY));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              map->GetContentSetting(url, url, ContentSettingsType::SOUND));
    EXPECT_EQ(
        CONTENT_SETTING_BLOCK,
        map->GetContentSetting(url, url, ContentSettingsType::ANTI_ABUSE));
    EXPECT_EQ(base::FeatureList::IsEnabled(
                  extensions_features::kApiContentSettingsClipboard)
                  ? CONTENT_SETTING_BLOCK
                  : CONTENT_SETTING_ASK,
              map->GetContentSetting(
                  url, url, ContentSettingsType::CLIPBOARD_READ_WRITE));
  }

  void CheckContentSettingsDefault() {
    HostContentSettingsMap* map =
        HostContentSettingsMapFactory::GetForProfile(profile_);
    content_settings::CookieSettings* cookie_settings =
        CookieSettingsFactory::GetForProfile(profile_).get();

    // Check content settings for www.google.com
    GURL url("http://www.google.com");
    EXPECT_TRUE(cookie_settings->IsFullCookieAccessAllowed(
        url, net::SiteForCookies::FromUrl(url), url::Origin::Create(url),
        net::CookieSettingOverrides(), /*cookie_partition_key=*/std::nullopt));
    EXPECT_FALSE(cookie_settings->IsCookieSessionOnly(url));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              map->GetContentSetting(url, url, ContentSettingsType::IMAGES));
    EXPECT_EQ(
        CONTENT_SETTING_ALLOW,
        map->GetContentSetting(url, url, ContentSettingsType::JAVASCRIPT));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              map->GetContentSetting(url, url, ContentSettingsType::POPUPS));
    EXPECT_EQ(
        CONTENT_SETTING_ASK,
        map->GetContentSetting(url, url, ContentSettingsType::GEOLOCATION));
    EXPECT_EQ(
        CONTENT_SETTING_ASK,
        map->GetContentSetting(url, url, ContentSettingsType::NOTIFICATIONS));
    EXPECT_EQ(
        CONTENT_SETTING_ASK,
        map->GetContentSetting(url, url, ContentSettingsType::MEDIASTREAM_MIC));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              map->GetContentSetting(url, url,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              map->GetContentSetting(url, url,
                                     ContentSettingsType::AUTOMATIC_DOWNLOADS));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              map->GetContentSetting(url, url, ContentSettingsType::AUTOPLAY));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              map->GetContentSetting(url, url, ContentSettingsType::SOUND));
    EXPECT_EQ(
        CONTENT_SETTING_ALLOW,
        map->GetContentSetting(url, url, ContentSettingsType::ANTI_ABUSE));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              map->GetContentSetting(
                  url, url, ContentSettingsType::CLIPBOARD_READ_WRITE));
  }

  // Returns a snapshot of content settings for a given URL.
  std::vector<int> GetContentSettingsSnapshot(const GURL& url) {
    std::vector<int> content_settings;

    HostContentSettingsMap* map =
        HostContentSettingsMapFactory::GetForProfile(profile_);
    content_settings::CookieSettings* cookie_settings =
        CookieSettingsFactory::GetForProfile(profile_).get();

    content_settings.push_back(cookie_settings->IsFullCookieAccessAllowed(
        url, net::SiteForCookies::FromUrl(url), url::Origin::Create(url),
        net::CookieSettingOverrides(), /*cookie_partition_key=*/std::nullopt));
    content_settings.push_back(cookie_settings->IsCookieSessionOnly(url));
    content_settings.push_back(
        map->GetContentSetting(url, url, ContentSettingsType::IMAGES));
    content_settings.push_back(
        map->GetContentSetting(url, url, ContentSettingsType::JAVASCRIPT));
    content_settings.push_back(
        map->GetContentSetting(url, url, ContentSettingsType::POPUPS));
    content_settings.push_back(
        map->GetContentSetting(url, url, ContentSettingsType::GEOLOCATION));
    content_settings.push_back(
        map->GetContentSetting(url, url, ContentSettingsType::NOTIFICATIONS));
    content_settings.push_back(
        map->GetContentSetting(url, url, ContentSettingsType::MEDIASTREAM_MIC));
    content_settings.push_back(map->GetContentSetting(
        url, url, ContentSettingsType::MEDIASTREAM_CAMERA));
    content_settings.push_back(map->GetContentSetting(
        url, url, ContentSettingsType::AUTOMATIC_DOWNLOADS));
    content_settings.push_back(
        map->GetContentSetting(url, url, ContentSettingsType::AUTOPLAY));
    content_settings.push_back(map->GetContentSetting(
        url, url, ContentSettingsType::CLIPBOARD_READ_WRITE));
    return content_settings;
  }

 private:
  raw_ptr<Profile, AcrossTasksDanglingUntriaged> profile_ = nullptr;

#if !BUILDFLAG(IS_ANDROID)
  // KeepAlive is not supported nor required on Android.
  std::unique_ptr<ScopedKeepAlive> keep_alive_;
#endif
  std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive_;
};

class ExtensionContentSettingsApiTestWithClipboard
    : public ExtensionContentSettingsApiTest,
      public testing::WithParamInterface<bool> {
 public:
  ExtensionContentSettingsApiTestWithClipboard()
      : ExtensionContentSettingsApiTest() {
    scoped_feature_list_.InitWithFeatureState(
        extensions_features::kApiContentSettingsClipboard, GetParam());
  }
  ~ExtensionContentSettingsApiTestWithClipboard() override = default;
  ExtensionContentSettingsApiTestWithClipboard(
      const ExtensionContentSettingsApiTestWithClipboard&) = delete;
  ExtensionContentSettingsApiTestWithClipboard& operator=(
      const ExtensionContentSettingsApiTestWithClipboard&) = delete;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         ExtensionContentSettingsApiTestWithClipboard,
                         ::testing::Bool());

IN_PROC_BROWSER_TEST_P(ExtensionContentSettingsApiTestWithClipboard, Standard) {
  CheckContentSettingsDefault();

  static constexpr char kExtensionPath[] = "content_settings/standard";

  EXPECT_TRUE(RunExtensionTest(kExtensionPath, {.extension_url = "test.html"}))
      << message_;
  CheckContentSettingsSet();

  // The settings should not be reset when the extension is reloaded.
  ReloadExtension(last_loaded_extension_id());
  CheckContentSettingsSet();

  // Uninstalling and installing the extension (without running the test that
  // calls the extension API) should clear the settings.
  TestExtensionRegistryObserver observer(ExtensionRegistry::Get(profile()),
                                         last_loaded_extension_id());
  UninstallExtension(last_loaded_extension_id());
  observer.WaitForExtensionUninstalled();
  CheckContentSettingsDefault();

  LoadExtension(test_data_dir_.AppendASCII(kExtensionPath));
  CheckContentSettingsDefault();
}

// Tests that content settings controlled by an extension are removed when
// the extension is blocklisted.
IN_PROC_BROWSER_TEST_F(ExtensionContentSettingsApiTest,
                       SettingsRemovedOnBlocklist) {
  CheckContentSettingsDefault();

  static constexpr char kExtensionPath[] = "content_settings/standard";
  ASSERT_TRUE(RunExtensionTest(kExtensionPath, {.extension_url = "test.html"}))
      << message_;
  CheckContentSettingsSet();

  // Blocklist the extension.
  extension_registrar()->BlocklistExtensionForTest(last_loaded_extension_id());

  // Content settings should be reset to default while the extension is
  // blocklisted.
  CheckContentSettingsDefault();
}

IN_PROC_BROWSER_TEST_F(ExtensionContentSettingsApiTest,
                       UnsupportedDefaultSettings) {
  const char kExtensionPath[] = "content_settings/unsupporteddefaultsettings";
  EXPECT_TRUE(RunExtensionTest(kExtensionPath)) << message_;
}

// Tests if an extension clearing content settings for one content type leaves
// the others unchanged.
IN_PROC_BROWSER_TEST_F(ExtensionContentSettingsApiTest, ClearProperlyGranular) {
  const char kExtensionPath[] = "content_settings/clearproperlygranular";
  EXPECT_TRUE(RunExtensionTest(kExtensionPath)) << message_;
}

// Tests if changing permissions in incognito mode keeps the previous state of
// regular mode.
IN_PROC_BROWSER_TEST_F(ExtensionContentSettingsApiTest, IncognitoIsolation) {
  GURL url("http://www.example.com");

  // Record previous state of content settings.
  std::vector<int> content_settings_before = GetContentSettingsSnapshot(url);

  // Run extension, set all permissions to allow, and check if they are changed.
  ASSERT_TRUE(RunExtensionTest("content_settings/incognitoisolation",
                               {.extension_url = "test.html",
                                .custom_arg = "allow",
                                .open_in_incognito = true},
                               {.allow_in_incognito = true}))
      << message_;

  // Get content settings after running extension to ensure nothing is changed.
  std::vector<int> content_settings_after = GetContentSettingsSnapshot(url);
  EXPECT_EQ(content_settings_before, content_settings_after);

  // Run extension, set all permissions to block, and check if they are changed.
  ASSERT_TRUE(RunExtensionTest("content_settings/incognitoisolation",
                               {.extension_url = "test.html",
                                .custom_arg = "block",
                                .open_in_incognito = true},
                               {.allow_in_incognito = true}))
      << message_;

  // Get content settings after running extension to ensure nothing is changed.
  content_settings_after = GetContentSettingsSnapshot(url);
  EXPECT_EQ(content_settings_before, content_settings_after);
}

// Tests if changing incognito mode permissions in regular profile are rejected.
IN_PROC_BROWSER_TEST_F(ExtensionContentSettingsApiTest,
                       IncognitoNotAllowedInRegular) {
  EXPECT_FALSE(
      RunExtensionTest("content_settings/incognitoisolation",
                       {.extension_url = "test.html", .custom_arg = "allow"}))
      << message_;
}

namespace {

// Test fixture with helpers for tests that check how an extension's incognito
// session-only content settings rules behave.
class ExtensionContentSettingsIncognitoApiTest
    : public ExtensionContentSettingsApiTest {
 public:
  ExtensionContentSettingsIncognitoApiTest() = default;
  ~ExtensionContentSettingsIncognitoApiTest() override = default;
  ExtensionContentSettingsIncognitoApiTest(
      const ExtensionContentSettingsIncognitoApiTest&) = delete;
  ExtensionContentSettingsIncognitoApiTest& operator=(
      const ExtensionContentSettingsIncognitoApiTest&) = delete;

  void TearDown() override {
    ExtensionContentSettingsApiTest::TearDown();
    FlushThreadPoolOnAndroid();
  }

 protected:
  // Loads a minimal extension with the `contentSettings` permission enabled
  // in incognito.
  const Extension* LoadIncognitoContentSettingsExtension() {
    static constexpr char kManifest[] =
        R"({
             "name": "Incognito Content Settings",
             "version": "0.1",
             "manifest_version": 3,
             "permissions": ["contentSettings"],
             "background": {"service_worker": "background.js"}
           })";
    test_extension_dir_.WriteManifest(kManifest);
    test_extension_dir_.WriteFile(FILE_PATH_LITERAL("background.js"),
                                  "// Intentionally blank.");
    return LoadExtension(test_extension_dir_.UnpackedPath(),
                         {.allow_in_incognito = true});
  }

  // Attempts to set a camera allow rule with `scope` for `primary_pattern`
  // from `extension_id`'s background service worker and returns `"ok"` on
  // success or `chrome.runtime.lastError.message` on failure.
  base::Value TrySetCameraAllowSetting(const ExtensionId& extension_id,
                                       std::string_view primary_pattern,
                                       std::string_view scope) {
    std::string script = content::JsReplace(
        R"(chrome.contentSettings.camera.set({
             primaryPattern: $1,
             setting: 'allow',
             scope: $2
           }, () => {
             chrome.test.sendScriptResult(
                 chrome.runtime.lastError ? chrome.runtime.lastError.message
                                          : 'ok');
           });)",
        primary_pattern, scope);
    SCOPED_TRACE("Waiting for extension to set camera rule");
    return BackgroundScriptExecutor::ExecuteScript(
        profile(), extension_id, script,
        BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  }

  // Sets a camera allow rule with `scope` for `primary_pattern` from
  // `extension_id`'s background service worker.
  void SetCameraAllowSetting(const ExtensionId& extension_id,
                             std::string_view primary_pattern,
                             std::string_view scope) {
    ASSERT_EQ("ok",
              TrySetCameraAllowSetting(extension_id, primary_pattern, scope));
  }

  // Updates whether `extension_id` is allowed in incognito and waits for the
  // resulting extension reload to complete.
  void SetIsIncognitoEnabledAndWait(const ExtensionId& extension_id,
                                    bool enabled) {
    ASSERT_NE(enabled, util::IsIncognitoEnabled(extension_id, profile()));
    TestExtensionRegistryObserver observer(ExtensionRegistry::Get(profile()),
                                           extension_id);
    util::SetIsIncognitoEnabled(extension_id, profile(), enabled);
    {
      SCOPED_TRACE("Waiting for extension reload after incognito toggle");
      ASSERT_TRUE(observer.WaitForExtensionLoaded());
    }
    ASSERT_EQ(enabled, util::IsIncognitoEnabled(extension_id, profile()));
  }

  // Returns the camera `ContentSetting` for `url` in `target_profile`.
  ContentSetting GetCameraSetting(Profile* target_profile,
                                  const GURL& url) const {
    return HostContentSettingsMapFactory::GetForProfile(target_profile)
        ->GetContentSetting(url, url, ContentSettingsType::MEDIASTREAM_CAMERA);
  }

  // On Android, the thread pool keeps running after the test body ends. A
  // background task can then check a feature while a base test class destroys
  // its `base::test::ScopedFeatureList`, which crashes in
  // `base::internal::LockImpl::~LockImpl()`. Waiting for queued thread pool
  // tasks to finish prevents this. Other platforms shut down the thread pool
  // before `content::BrowserTestBase::SetUp()` returns.
  // TODO(crbug.com/593476426): Remove once `ExtensionBrowserTest` (or
  // `content::BrowserTestBase`) handles this for every test.
  void FlushThreadPoolOnAndroid() {
#if BUILDFLAG(IS_ANDROID)
    SCOPED_TRACE("Waiting for queued thread pool tasks to finish");
    base::ThreadPoolInstance::Get()->FlushForTesting();
#endif  // BUILDFLAG(IS_ANDROID)
  }

 private:
  TestExtensionDir test_extension_dir_;
};

// Tests that an extension's incognito session-only camera setting stops
// applying in incognito after the user disallows the extension in incognito.
// Regression test for crbug.com/517632791.
IN_PROC_BROWSER_TEST_F(
    ExtensionContentSettingsIncognitoApiTest,
    IncognitoSessionOnlyCameraSettingAfterIncognitoDisabled) {
  // Load an extension allowed in incognito and open an incognito session.
  const Extension* extension = LoadIncognitoContentSettingsExtension();
  ASSERT_TRUE(extension);
  const ExtensionId extension_id = extension->id();
  content::WebContents* otr_contents =
      PlatformOpenURLOffTheRecord(profile(), GURL("about:blank"));
  ASSERT_TRUE(otr_contents);
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/false);
  ASSERT_TRUE(otr_profile);

  // Have the extension set a session-only camera allow rule and confirm it
  // applies in incognito.
  ASSERT_NO_FATAL_FAILURE(
      SetCameraAllowSetting(extension_id, "https://incognito-profile.example/*",
                            "incognito_session_only"));
  ASSERT_EQ(CONTENT_SETTING_ALLOW,
            GetCameraSetting(otr_profile,
                             GURL("https://incognito-profile.example/")));

  // Disallow the extension in incognito and wait for it to reload.
  ASSERT_NO_FATAL_FAILURE(
      SetIsIncognitoEnabledAndWait(extension_id, /*enabled=*/false));

  // Disabling incognito access hides the extension's incognito rule, so the
  // setting falls back to the default ask value.
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetCameraSetting(otr_profile,
                             GURL("https://incognito-profile.example/")));
}

// Tests that re-enabling incognito access during the same incognito session
// restores a previously hidden incognito session-only camera rule without the
// extension setting it again. This mirrors how `ExtensionPrefValueMap` hides,
// rather than deletes, an extension's incognito preferences.
IN_PROC_BROWSER_TEST_F(
    ExtensionContentSettingsIncognitoApiTest,
    IncognitoSessionOnlyCameraSettingRestoredOnIncognitoReenabled) {
  // Load an extension allowed in incognito and open an incognito session.
  const Extension* extension = LoadIncognitoContentSettingsExtension();
  ASSERT_TRUE(extension);
  const ExtensionId extension_id = extension->id();
  content::WebContents* otr_contents =
      PlatformOpenURLOffTheRecord(profile(), GURL("about:blank"));
  ASSERT_TRUE(otr_contents);
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/false);
  ASSERT_TRUE(otr_profile);

  // Set a session-only camera allow rule and verify disabling incognito access
  // hides it.
  ASSERT_NO_FATAL_FAILURE(
      SetCameraAllowSetting(extension_id, "https://incognito-profile.example/*",
                            "incognito_session_only"));
  ASSERT_EQ(CONTENT_SETTING_ALLOW,
            GetCameraSetting(otr_profile,
                             GURL("https://incognito-profile.example/")));
  ASSERT_NO_FATAL_FAILURE(
      SetIsIncognitoEnabledAndWait(extension_id, /*enabled=*/false));
  ASSERT_EQ(CONTENT_SETTING_ASK,
            GetCameraSetting(otr_profile,
                             GURL("https://incognito-profile.example/")));

  // Re-enable incognito access in the same incognito session without the
  // extension setting the rule again.
  ASSERT_NO_FATAL_FAILURE(
      SetIsIncognitoEnabledAndWait(extension_id, /*enabled=*/true));

  // Because the rule was hidden rather than deleted, it applies again.
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetCameraSetting(otr_profile,
                             GURL("https://incognito-profile.example/")));
}

// Tests that an extension's incognito session-only camera setting does not
// apply in a new incognito session after the previous one ends.
// Regression test for crbug.com/517632791.
IN_PROC_BROWSER_TEST_F(
    ExtensionContentSettingsIncognitoApiTest,
    IncognitoSessionOnlyCameraSettingAfterIncognitoSessionEnds) {
  // Load an extension allowed in incognito and open an incognito session.
  const Extension* extension = LoadIncognitoContentSettingsExtension();
  ASSERT_TRUE(extension);
  const ExtensionId extension_id = extension->id();
  content::WebContents* otr_contents =
      PlatformOpenURLOffTheRecord(profile(), GURL("about:blank"));
  ASSERT_TRUE(otr_contents);
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/false);
  ASSERT_TRUE(otr_profile);

  // Have the extension set a session-only incognito rule and confirm it
  // applies.
  ASSERT_NO_FATAL_FAILURE(SetCameraAllowSetting(
      extension_id, "https://first-incognito-session.example/*",
      "incognito_session_only"));
  ASSERT_EQ(CONTENT_SETTING_ALLOW,
            GetCameraSetting(otr_profile,
                             GURL("https://first-incognito-session.example/")));

  // Close the incognito tab to end the incognito session and wait for the
  // primary off-the-record profile to be destroyed.
  otr_profile = nullptr;
  CloseTabForWebContents(otr_contents);
  otr_contents = nullptr;
  {
    SCOPED_TRACE("Waiting for incognito profile destruction");
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return !profile()->HasPrimaryOTRProfile(); }));
  }

  // Open a new incognito session while the extension remains allowed in
  // incognito.
  otr_contents = PlatformOpenURLOffTheRecord(profile(), GURL("about:blank"));
  ASSERT_TRUE(otr_contents);
  otr_profile = profile()->GetPrimaryOTRProfile(/*create_if_needed=*/false);
  ASSERT_TRUE(otr_profile);

  // Session-only rules in `ContentSettingsStore` are cleared when the incognito
  // profile is destroyed, so the new session falls back to the default ask
  // value.
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetCameraSetting(otr_profile,
                             GURL("https://first-incognito-session.example/")));
}

// Runs `callback` when the observed profile starts shutting down, while the
// profile still exists.
class ProfileWillBeDestroyedObserver : public ProfileObserver {
 public:
  ProfileWillBeDestroyedObserver(Profile* profile,
                                 base::OnceCallback<void(Profile*)> callback)
      : callback_(std::move(callback)) {
    observation_.Observe(profile);
  }
  ProfileWillBeDestroyedObserver(const ProfileWillBeDestroyedObserver&) =
      delete;
  ProfileWillBeDestroyedObserver& operator=(
      const ProfileWillBeDestroyedObserver&) = delete;
  ~ProfileWillBeDestroyedObserver() override = default;

  // `ProfileObserver`:
  void OnProfileWillBeDestroyed(Profile* profile) override {
    // Stop observing now, because `profile` is destroyed soon after this
    // notification.
    observation_.Reset();
    std::move(callback_).Run(profile);
  }

 private:
  base::OnceCallback<void(Profile*)> callback_;
  base::ScopedObservation<Profile, ProfileObserver> observation_{this};
};

// Tests that `incognito_session_only` writes are rejected when no incognito
// session is open or once the incognito session starts shutting down, even
// while the incognito profile still exists.
// Regression test for crbug.com/517632791.
IN_PROC_BROWSER_TEST_F(
    ExtensionContentSettingsIncognitoApiTest,
    IncognitoSessionOnlyCameraSettingRejectedDuringShutdown) {
  // Load an extension allowed in incognito; writing before an incognito
  // session opens fails.
  const Extension* extension = LoadIncognitoContentSettingsExtension();
  ASSERT_TRUE(extension);
  const ExtensionId extension_id = extension->id();
  EXPECT_EQ(extension_misc::kIncognitoSessionOnlyErrorMessage,
            TrySetCameraAllowSetting(extension_id,
                                     "https://incognito-profile.example/*",
                                     "incognito_session_only"));

  // Open an incognito session.
  content::WebContents* otr_contents =
      PlatformOpenURLOffTheRecord(profile(), GURL("about:blank"));
  ASSERT_TRUE(otr_contents);
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/false);
  ASSERT_TRUE(otr_profile);

  // When the incognito session starts shutting down, try to write an
  // incognito session-only rule while the incognito profile still exists.
  // The `set` function runs directly because the write must happen inside
  // this notification, before the profile is destroyed. The function responds
  // synchronously, so no nested run loop runs here.
  static constexpr char kSetCameraAllowArgs[] = R"(["media-stream-camera", {
    "primaryPattern": "https://incognito-profile.example/*",
    "setting": "allow",
    "scope": "incognito_session_only"
  }])";
  bool had_primary_otr_profile = false;
  bool shutdown_started = false;
  std::string shutdown_write_error;
  ProfileWillBeDestroyedObserver shutdown_observer(
      otr_profile, base::BindLambdaForTesting([&](Profile* shutting_down) {
        had_primary_otr_profile = profile()->HasPrimaryOTRProfile();
        shutdown_started = shutting_down->ShutdownStarted();
        auto function =
            base::MakeRefCounted<ContentSettingsContentSettingSetFunction>();
        function->set_extension(extension);
        shutdown_write_error = api_test_utils::RunFunctionAndReturnError(
            function, kSetCameraAllowArgs, profile());
      }));

  // Close the incognito tab to end the incognito session and wait for the
  // primary off-the-record profile to be destroyed.
  otr_profile = nullptr;
  CloseTabForWebContents(otr_contents);
  otr_contents = nullptr;
  {
    SCOPED_TRACE("Waiting for incognito profile destruction");
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return !profile()->HasPrimaryOTRProfile(); }));
  }

  // The write ran during shutdown while the incognito profile still existed,
  // and it failed instead of persisting after the session-end cleanup.
  ASSERT_TRUE(had_primary_otr_profile);
  ASSERT_TRUE(shutdown_started);
  EXPECT_EQ(extension_misc::kIncognitoSessionOnlyErrorMessage,
            shutdown_write_error);
  EXPECT_TRUE(ContentSettingsService::Get(profile())
                  ->content_settings_store()
                  ->GetSettingsForExtension(
                      extension_id,
                      api::types::ChromeSettingScope::kIncognitoSessionOnly)
                  .empty());

  // A new incognito session starts without the rule.
  otr_contents = PlatformOpenURLOffTheRecord(profile(), GURL("about:blank"));
  ASSERT_TRUE(otr_contents);
  otr_profile = profile()->GetPrimaryOTRProfile(/*create_if_needed=*/false);
  ASSERT_TRUE(otr_profile);
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetCameraSetting(otr_profile,
                             GURL("https://incognito-profile.example/")));
}

}  // namespace

IN_PROC_BROWSER_TEST_F(ExtensionContentSettingsApiTest,
                       EmbeddedSettingsMetric) {
  base::HistogramTester histogram_tester;
  const char kExtensionPath[] = "content_settings/embeddedsettingsmetric";
  EXPECT_TRUE(RunExtensionTest(kExtensionPath)) << message_;

  int images_type =
      content_settings_uma_util::ContentSettingTypeToHistogramValue(
          ContentSettingsType::IMAGES);
  int geolocation_type =
      content_settings_uma_util::ContentSettingTypeToHistogramValue(
          ContentSettingsType::GEOLOCATION);
  int cookies_type =
      content_settings_uma_util::ContentSettingTypeToHistogramValue(
          ContentSettingsType::COOKIES);

  histogram_tester.ExpectBucketCount(
      "ContentSettings.ExtensionEmbeddedSettingSet", images_type, 1);
  histogram_tester.ExpectBucketCount(
      "ContentSettings.ExtensionEmbeddedSettingSet", geolocation_type, 1);
  histogram_tester.ExpectTotalCount(
      "ContentSettings.ExtensionEmbeddedSettingSet", 2);

  histogram_tester.ExpectBucketCount(
      "ContentSettings.ExtensionNonEmbeddedSettingSet", images_type, 1);
  histogram_tester.ExpectBucketCount(
      "ContentSettings.ExtensionNonEmbeddedSettingSet", cookies_type, 1);
  histogram_tester.ExpectTotalCount(
      "ContentSettings.ExtensionNonEmbeddedSettingSet", 2);
}

#if BUILDFLAG(ENABLE_PLUGINS)
IN_PROC_BROWSER_TEST_F(ExtensionContentSettingsApiTest, ConsoleErrorTest) {
  constexpr char kExtensionPath[] = "content_settings/disablepluginsapi";
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII(kExtensionPath));
  ASSERT_TRUE(extension);
  auto* web_contents = extensions::ProcessManager::Get(profile())
                           ->GetBackgroundHostForExtension(extension->id())
                           ->host_contents();
  content::WebContentsConsoleObserver console_observer(web_contents);
  console_observer.SetPattern("*contentSettings.plugins is deprecated.*");
  ExecuteScriptInBackgroundPageNoWait(extension->id(), "setPluginsSetting()");
  ASSERT_TRUE(console_observer.Wait());
  EXPECT_EQ(1u, console_observer.messages().size());
}
#endif  // BUILDFLAG(ENABLE_PLUGINS)

// Ensures that calling a deprecated content setting (`plugins`) from an MV3
// service worker does not access the main-thread `ScriptContextSet` (protected
// by `CHECK`s) while an extension page is loaded in the same renderer process.
// The call returns the fixed `block` value that deprecated `plugins` settings
// always report and logs the deprecation warning on the worker, which proves
// the worker performed the lookup. Regression test for crbug.com/587321936.
IN_PROC_BROWSER_TEST_F(ExtensionContentSettingsApiTest,
                       DeprecatedSettingInServiceWorker) {
  // TODO(crbug.com/595301857): Deduplicate with `ConsoleMessageObserver` in
  // `chrome/browser/extensions/service_worker_apitest.cc` (e.g., move to
  // `service_worker_test_utils`).
  class ServiceWorkerConsoleObserver
      : public content::ServiceWorkerContextObserver {
   public:
    ServiceWorkerConsoleObserver(content::BrowserContext* browser_context,
                                 std::u16string expected_message)
        : expected_message_(std::move(expected_message)) {
      scoped_observation_.Observe(
          service_worker_test_utils::GetServiceWorkerContext(browser_context));
    }

    ServiceWorkerConsoleObserver(const ServiceWorkerConsoleObserver&) = delete;
    ServiceWorkerConsoleObserver& operator=(
        const ServiceWorkerConsoleObserver&) = delete;
    ~ServiceWorkerConsoleObserver() override = default;

    void Wait() { run_loop_.Run(); }

    blink::mojom::ConsoleMessageLevel message_level() const {
      return message_level_;
    }

   private:
    void OnReportConsoleMessage(
        int64_t version_id,
        const GURL& scope,
        const content::ConsoleMessage& message) override {
      if (message.message != expected_message_) {
        return;
      }
      message_level_ = message.message_level;
      scoped_observation_.Reset();
      run_loop_.Quit();
    }

    std::u16string expected_message_;
    blink::mojom::ConsoleMessageLevel message_level_ =
        blink::mojom::ConsoleMessageLevel::kInfo;
    base::RunLoop run_loop_;
    base::ScopedObservation<content::ServiceWorkerContext,
                            content::ServiceWorkerContextObserver>
        scoped_observation_{this};
  };

  static constexpr char kManifest[] =
      R"({
           "name": "MV3 Deprecated ContentSetting",
           "version": "0.1",
           "manifest_version": 3,
           "permissions": ["contentSettings"],
           "background": {"service_worker": "background.js"}
         })";
  static constexpr char kBackgroundJs[] =
      R"(
         chrome.test.sendMessage('ready', () => {
           chrome.contentSettings.plugins.get(
               {primaryUrl: 'https://example.com/'},
               (details) => {
                 chrome.test.assertNoLastError();
                 chrome.test.assertEq({setting: 'block'}, details);
                 chrome.test.notifyPass();
               });
         });
       )";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), kBackgroundJs);
  test_dir.WriteFile(
      FILE_PATH_LITERAL("page.html"),
      "<!doctype html><html><body><script src=\"page.js\"></script>"
      "</body></html>");
  test_dir.WriteFile(FILE_PATH_LITERAL("page.js"), "window.loaded = true;");

  ServiceWorkerConsoleObserver console_observer(
      profile(), u"contentSettings.plugins is deprecated.");
  ExtensionTestMessageListener ready_listener("ready",
                                              ReplyBehavior::kWillReply);
  ResultCatcher catcher;

  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  // Load an extension page with script so the main thread's `ScriptContextSet`
  // is populated in the same renderer process as the active service worker.
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(web_contents, extension->GetResourceURL("page.html")));
  ASSERT_EQ(true, content::EvalJs(web_contents, "window.loaded"));

  std::vector<WorkerId> service_workers =
      ProcessManager::Get(profile())->GetServiceWorkersForExtension(
          extension->id());
  ASSERT_EQ(1u, service_workers.size());
  ASSERT_EQ(
      content::RenderProcessHost::FromID(service_workers[0].render_process_id),
      web_contents->GetPrimaryMainFrame()->GetProcess());

  ready_listener.Reply("go");
  EXPECT_TRUE(catcher.GetNextResult()) << catcher.message();
  console_observer.Wait();
  EXPECT_EQ(blink::mojom::ConsoleMessageLevel::kWarning,
            console_observer.message_level());
}

class ImageContentSettingApiTest : public ExtensionApiTest {
 public:
  void LoadImageContentSettingExtension() {
    static constexpr char kManifest[] =
        R"({
             "name": "MV3 ImageContentSetting",
             "version": "0.1",
             "manifest_version": 3,
             "permissions": ["contentSettings"],
             "background": {"service_worker": "background.js"}
           })";
    static constexpr char kBackgroundJs[] =
        R"(
           chrome.contentSettings['images'].set({
             primaryPattern: 'http://*.example1.com/*',
             setting: 'block',
             scope: 'regular'
           });
          )";

    test_extension_dir_.WriteManifest(kManifest);
    test_extension_dir_.WriteFile(FILE_PATH_LITERAL("background.js"),
                                  kBackgroundJs);

    const Extension* extension =
        LoadExtension(test_extension_dir_.UnpackedPath());
    ASSERT_TRUE(extension);
  }

  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");

    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    embedded_test_server()->ServeFilesFromDirectory(temp_dir_.GetPath());
    ASSERT_TRUE(StartEmbeddedTestServer());
  }

 protected:
  base::ScopedTempDir temp_dir_;
  TestExtensionDir test_extension_dir_;
};

// Tests that image content setting primary pattern can be used to block image
// loads.
IN_PROC_BROWSER_TEST_F(ImageContentSettingApiTest, OriginBlocking) {
  LoadImageContentSettingExtension();
  std::string page_js =
      R"(
         <body onload="console.log('body load');">
         <img src=$2 onload="console.log('example2 load');">
         <img src=$1 onload="console.log('example1 load');">
         </body>
           )";
  GURL example1_img =
      embedded_test_server()->GetURL("example1.com", "/test.png");
  GURL example2_img =
      embedded_test_server()->GetURL("example2.com", "/test.png");
  page_js = content::JsReplace(page_js, example1_img, example2_img);

  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::WriteFile(temp_dir_.GetPath().AppendASCII("index.html"),
                                page_js));

    base::FilePath test_data_dir;
    base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir);

    ASSERT_TRUE(
        base::CopyFile(test_data_dir.AppendASCII("extensions/icon1.png"),
                       temp_dir_.GetPath().AppendASCII("test.png")));
  }

  content::WebContents* web_contents = GetActiveWebContents();
  content::WebContentsConsoleObserver body_load_observer(web_contents);
  body_load_observer.SetPattern("body load");
  content::WebContentsConsoleObserver observer(web_contents);

  GURL example1_index =
      embedded_test_server()->GetURL("example1.com", "/index.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), example1_index));

  // The onload event will fire when there are no more pending image loads. We
  // should then have one messages -- one for the onload event. Neither "example
  // 1" nor "example 2" should have loaded.
  EXPECT_TRUE(body_load_observer.Wait());

  std::vector<std::u16string> message_strings;
  for (const auto& message : observer.messages()) {
    message_strings.push_back(message.message);
  }
  EXPECT_THAT(message_strings, testing::UnorderedElementsAre(u"body load"));
}

}  // namespace extensions
