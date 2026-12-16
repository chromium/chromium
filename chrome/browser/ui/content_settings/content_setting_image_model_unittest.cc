// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/content_settings/content_setting_image_model.h"

#include <optional>
#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/permissions/quiet_notification_permission_ui_state.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_browser_process_platform_part.h"
#include "chrome/test/base/testing_profile.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/features.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_manager.h"
#include "components/permissions/features.h"
#include "components/permissions/permission_request.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/prediction_service/permission_ui_selector.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/mock_permission_prompt_factory.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/permissions/test/permission_test_util.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/cookie_access_details.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/cookies/cookie_options.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/public/cpp/geolocation/buildflags.h"
#include "testing/gmock/include/gmock/gmock-actions.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/paint_vector_icon.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/web_applications/os_integration/mac/app_shim_registry.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "components/tabs/public/mock_tab_interface.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
#include "chrome/browser/permissions/system/system_permission_settings.h"
#endif  // BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)

using content_settings::PageSpecificContentSettings;
using testing::_;
using testing::Return;

namespace {

class ContentSettingImageModelTest : public ChromeRenderViewHostTestHarness {
 public:
  // Some dependencies of this test execute code on the UI thread, while other
  // subsystems that happen to be indirectly triggered expect the IO thread to
  // exist. Passing REAL_IO_THREAD will make sure both threads are available.
  ContentSettingImageModelTest()
      : ChromeRenderViewHostTestHarness(
            content::BrowserTaskEnvironment::REAL_IO_THREAD,
            base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        request_(permissions::RequestType::kNotifications,
                 permissions::PermissionRequestGestureType::GESTURE) {
    scoped_feature_list_.InitWithFeatures(
        {features::kQuietNotificationPrompts,
#if BUILDFLAG(IS_MAC)
         features::kAppShimNotificationAttribution,
#endif
         // Enable all sensors just to avoid hardcoding the expected messages
         // to the motion sensor-specific ones.
         features::kGenericSensorExtraClasses,
         content_settings::features::kLeftHandSideSensorActivityIndicators},
        {});
  }

  ContentSettingImageModelTest(const ContentSettingImageModelTest&) = delete;
  ContentSettingImageModelTest& operator=(const ContentSettingImageModelTest&) =
      delete;

  ~ContentSettingImageModelTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    profile()->SetPermissionControllerDelegate(
        permissions::GetPermissionControllerDelegate(profile()));
#if BUILDFLAG(IS_MAC)
    AppShimRegistry::Get()->SetPrefServiceAndUserDataDirForTesting(
        TestingBrowserProcess::GetGlobal()->local_state(),
        profile()->GetPath().DirName());
#endif
    controller_ = &web_contents()->GetController();
    NavigateAndCommit(GURL("http://www.google.com"));
    PageSpecificContentSettings::CreateForWebContents(
        web_contents(),
        std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
    permissions::PermissionRequestManager::CreateForWebContents(web_contents());
    manager_ =
        permissions::PermissionRequestManager::FromWebContents(web_contents());
  }

  void TearDown() override {
#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
    system_permission_settings::SetInstanceForTesting(nullptr);
#endif
#if BUILDFLAG(IS_MAC)
    AppShimRegistry::Get()->SetPrefServiceAndUserDataDirForTesting(
        nullptr, base::FilePath());
#endif
    ChromeRenderViewHostTestHarness::TearDown();
  }

  void WaitForBubbleToBeShown() {
    manager_->DocumentOnLoadCompletedInPrimaryMainFrame();
    base::RunLoop().RunUntilIdle();
  }

  void UpdateModelAndVerifyStates(ContentSettingImageModel* model,
                                  bool is_visible,
                                  bool tooltip_empty) {
    model->Update(web_contents());
    EXPECT_EQ(model->is_visible(), is_visible);
    EXPECT_EQ(model->get_tooltip().empty(), tooltip_empty);
    EXPECT_EQ(!model->GetIcon(gfx::kPlaceholderColor).IsEmpty(), is_visible);
  }

  void UpdateModelAndVerifyStates(ContentSettingImageModel* model,
                                  bool is_visible,
                                  bool tooltip_empty,
                                  int tooltip_id,
                                  int explanatory_string_id) {
    UpdateModelAndVerifyStates(model, is_visible, tooltip_empty);
    EXPECT_EQ(model->get_tooltip(), l10n_util::GetStringUTF16(tooltip_id));
    EXPECT_EQ(model->explanatory_string_id(), explanatory_string_id);
  }

  PageSpecificContentSettings* NavigateAndGetSettings(
      const GURL& url = GURL("http://www.google.com")) {
    NavigateAndCommit(url);
    PageSpecificContentSettings* settings =
        PageSpecificContentSettings::GetForFrame(
            web_contents()->GetPrimaryMainFrame());
    CHECK(settings);
    return settings;
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  permissions::MockPermissionRequest request_;
  raw_ptr<permissions::PermissionRequestManager, DanglingUntriaged> manager_ =
      nullptr;
  raw_ptr<content::NavigationController, DanglingUntriaged> controller_ =
      nullptr;
};

TEST_F(ContentSettingImageModelTest, Update) {
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kImages);
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  content_settings->OnContentBlocked(ContentSettingsType::IMAGES);
  UpdateModelAndVerifyStates(content_setting_image_model.get(),
                             /* is_visible = */ true,
                             /* tooltip_empty = */ false);
}

TEST_F(ContentSettingImageModelTest, RPHUpdate) {
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kProtocolHandlers);
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());

  PageSpecificContentSettingsDelegate::FromWebContents(web_contents())
      ->set_pending_protocol_handler(
          custom_handlers::ProtocolHandler::CreateProtocolHandler(
              "mailto", GURL("https://www.google.com/")));
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
}

TEST_F(ContentSettingImageModelTest, CookieAccessed) {
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  auto* content_settings =
      HostContentSettingsMapFactory::GetForProfile(profile());
  content_settings->SetDefaultContentSetting(ContentSettingsType::COOKIES,
                                             CONTENT_SETTING_BLOCK);
  content_settings->SetContentSettingDefaultScope(
      web_contents()->GetLastCommittedURL(), GURL(),
      ContentSettingsType::COOKIES, CONTENT_SETTING_ALLOW);
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kCookies);
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  GURL origin("http://google.com");
  std::unique_ptr<net::CanonicalCookie> cookie(
      net::CanonicalCookie::CreateForTesting(origin, "A=B", base::Time::Now(),
                                             net::CookieSourceType::kOther));
  ASSERT_TRUE(cookie);
  PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame())
      ->OnCookiesAccessed({content::CookieAccessDetails::Type::kChange,
                           origin,
                           origin,
                           {{*cookie}},
                           /* blocked_by_policy = */ false});
  UpdateModelAndVerifyStates(content_setting_image_model.get(),
                             /* is_visible = */ true,
                             /* tooltip_empty = */ false);
}

TEST_F(ContentSettingImageModelTest, ThirdPartyCookieAccessed) {
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::COOKIES,
                                 CONTENT_SETTING_ALLOW);
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kCookies);
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  GURL top_level_url("https://google.com");
  GURL third_party_url("https://example.com");
  std::unique_ptr<net::CanonicalCookie> cookie(
      net::CanonicalCookie::CreateForTesting(
          third_party_url, "A=B;SameSite=None;Secure", base::Time::Now(),
          net::CookieSourceType::kOther));
  ASSERT_TRUE(cookie);

  // A blocked third-party cookie access, should not cause the indicator to be
  // shown regardless of the CookieControlsMode.
  profile()->GetPrefs()->SetInteger(
      prefs::kCookieControlsMode,
      static_cast<int>(content_settings::CookieControlsMode::kOff));
  PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame())
      ->OnCookiesAccessed({content::CookieAccessDetails::Type::kChange,
                           third_party_url,
                           top_level_url,
                           {{*cookie}},
                           /* blocked_by_policy = */ true,
                           /* is_ad_tagged = */ false,
                           net::CookieSettingOverrides(),
                           net::SiteForCookies::FromUrl(top_level_url)});
  UpdateModelAndVerifyStates(content_setting_image_model.get(),
                             /* is_visible = */ false,
                             /* tooltip_empty = */ true);

  profile()->GetPrefs()->SetInteger(
      prefs::kCookieControlsMode,
      static_cast<int>(content_settings::CookieControlsMode::kBlockThirdParty));
  PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame())
      ->OnCookiesAccessed({content::CookieAccessDetails::Type::kChange,
                           third_party_url,
                           top_level_url,
                           {{*cookie}},
                           /* blocked_by_policy = */ true,
                           /* is_ad_tagged = */ false,
                           net::CookieSettingOverrides(),
                           net::SiteForCookies::FromUrl(top_level_url)});
  UpdateModelAndVerifyStates(content_setting_image_model.get(),
                             /* is_visible = */ false,
                             /* tooltip_empty = */ true);
}

TEST_F(ContentSettingImageModelTest, SensorAccessed) {
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());

  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kSensors);
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  // Allowing by default means sensor access will not cause the indicator to be
  // shown.
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                 CONTENT_SETTING_ALLOW);
  content_settings->SetRequestedSensorIsAvailable(true);
  content_settings->OnSensorStarted();
  content_settings->OnContentAllowed(ContentSettingsType::SENSORS);
  UpdateModelAndVerifyStates(content_setting_image_model.get(),
                             /* is_visible = */ false,
                             /* tooltip_empty = */ true);

  content_settings = NavigateAndGetSettings();

  // Allowing by default but blocking (e.g. due to a permissions policy) causes
  // the indicator to be shown.
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                 CONTENT_SETTING_ALLOW);
  content_settings->SetRequestedSensorIsAvailable(true);
  content_settings->OnContentBlocked(ContentSettingsType::SENSORS);
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_SENSORS_BLOCKED_TOOLTIP,
      /* explanatory_string_id = */ 0);

  content_settings = NavigateAndGetSettings();

  // Blocking by default but allowing (e.g. via a site-specific exception)
  // causes the indicator to be shown.
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                 CONTENT_SETTING_BLOCK);
  content_settings->SetRequestedSensorIsAvailable(true);
  content_settings->OnSensorStarted();
  content_settings->OnContentAllowed(ContentSettingsType::SENSORS);
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_SENSORS_ALLOWED_TOOLTIP,
      /* explanatory_string_id = */ 0);

  content_settings = NavigateAndGetSettings();

  // Blocking access by default also causes the indicator to be shown so users
  // can set an exception.
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                 CONTENT_SETTING_BLOCK);
  content_settings->SetRequestedSensorIsAvailable(true);
  content_settings->OnContentBlocked(ContentSettingsType::SENSORS);
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_SENSORS_BLOCKED_TOOLTIP,
      /* explanatory_string_id = */ 0);
}

TEST_F(ContentSettingImageModelTest, SensorUnavailable) {
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(content_settings);

  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kSensors);

  content_settings->SetRequestedSensorIsAvailable(false);  // Unavailable
  content_settings->OnSensorStarted();
  content_settings->OnContentAllowed(ContentSettingsType::SENSORS);

  UpdateModelAndVerifyStates(content_setting_image_model.get(),
                             /*is_visible=*/false,
                             /*tooltip_empty=*/true);
}

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
// Test the correct ContentSettingImageModel for various permutations of site
// and system level Geolocation permissions
TEST_F(ContentSettingImageModelTest, GeolocationAccessPermissionsChanged) {
  std::optional<system_permission_settings::ScopedSettingsForTesting>
      system_permission_override;
  system_permission_override.emplace(ContentSettingsType::GEOLOCATION,
                                     /*blocked=*/true);

  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  GURL requesting_origin = GURL("https://www.example.com");
  NavigateAndCommit(requesting_origin);
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());

  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kGeolocation);
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  system_permission_override.emplace(ContentSettingsType::GEOLOCATION,
                                     /*blocked=*/false);

  settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                         CONTENT_SETTING_ALLOW);
  content_settings->OnContentAllowed(ContentSettingsType::GEOLOCATION);
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_ALLOWED_GEOLOCATION_MESSAGE,
      /* explanatory_string_id = */ 0);

  settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                         CONTENT_SETTING_BLOCK);
  content_settings->OnContentBlocked(ContentSettingsType::GEOLOCATION);
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_BLOCKED_GEOLOCATION_MESSAGE,
      /* explanatory_string_id = */ 0);

  system_permission_override.emplace(ContentSettingsType::GEOLOCATION,
                                     /*blocked=*/true);

  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_BLOCKED_GEOLOCATION_MESSAGE,
      /* explanatory_string_id = */ 0);

  content_settings->OnContentAllowed(ContentSettingsType::GEOLOCATION);
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_BLOCKED_GEOLOCATION_MESSAGE,
      IDS_GEOLOCATION_TURNED_OFF);
}

// Verifies that when the site-level geolocation permission is allowed, but the
// OS-level permission is initially blocked (triggering an explanatory warning
// string like "Location turned off"), a subsequent transition of the OS-level
// permission to "allowed" correctly updates the model. Specifically, it ensures
// that the explanatory warning string is cleared (reset to 0) while the
// indicator remains visible.
TEST_F(ContentSettingImageModelTest,
       GeolocationSystemPermissionAllowedAfterBlockedClearsExplanatoryString) {
  std::optional<system_permission_settings::ScopedSettingsForTesting>
      system_permission_override;
  system_permission_override.emplace(ContentSettingsType::GEOLOCATION,
                                     /*blocked=*/true);

  PageSpecificContentSettings* content_settings =
      NavigateAndGetSettings(GURL("https://www.example.com"));
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());

  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kGeolocation);

  settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                         CONTENT_SETTING_ALLOW);
  content_settings->OnContentAllowed(ContentSettingsType::GEOLOCATION);
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_BLOCKED_GEOLOCATION_MESSAGE,
      IDS_GEOLOCATION_TURNED_OFF);

  system_permission_override.emplace(ContentSettingsType::GEOLOCATION,
                                     /*blocked=*/false);

  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_ALLOWED_GEOLOCATION_MESSAGE,
      /* explanatory_string_id = */ 0);
}

// Verifies that when geolocation is first allowed at both site and OS levels
// and the OS-level permission is subsequently blocked, the stale allowed
// accessibility string is cleared so the announcement falls back to the
// OS-blocked explanatory string.
TEST_F(
    ContentSettingImageModelTest,
    GeolocationSystemPermissionBlockedAfterAllowedResetsAccessibilityString) {
  std::optional<system_permission_settings::ScopedSettingsForTesting>
      system_permission_override(std::in_place,
                                 ContentSettingsType::GEOLOCATION,
                                 /*blocked=*/false);

  PageSpecificContentSettings* content_settings =
      NavigateAndGetSettings(GURL("https://www.example.com"));
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());

  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kGeolocation);

  settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                         CONTENT_SETTING_ALLOW);
  content_settings->OnContentAllowed(ContentSettingsType::GEOLOCATION);
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_ALLOWED_GEOLOCATION_MESSAGE,
      /* explanatory_string_id = */ 0);
  EXPECT_EQ(content_setting_image_model->AccessibilityAnnouncementStringId(),
            IDS_ALLOWED_GEOLOCATION_MESSAGE);

  system_permission_override.emplace(ContentSettingsType::GEOLOCATION,
                                     /*blocked=*/true);

  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_BLOCKED_GEOLOCATION_MESSAGE,
      IDS_GEOLOCATION_TURNED_OFF);
  EXPECT_EQ(content_setting_image_model->AccessibilityAnnouncementStringId(),
            IDS_GEOLOCATION_TURNED_OFF);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
// This test verifies the UI behavior when OS-level geolocation permission is
// undetermined. This state is only applicable on macOS and Windows.
TEST_F(ContentSettingImageModelTest, GeolocationAccessPermissionsUndetermined) {
  auto mock_prompt = system_permission_settings::MockSystemPromptForTesting();
  std::optional<system_permission_settings::ScopedSettingsForTesting>
      system_permission_override;
  system_permission_override.emplace(ContentSettingsType::GEOLOCATION,
                                     /*blocked=*/true);

  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  GURL requesting_origin = GURL("https://www.example.com");
  NavigateAndCommit(requesting_origin);
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());

  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kGeolocation);
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  // When OS level permission is not determined the UI should show as if it is
  // blocked. However, the explanatory string is not displayed since we aren't
  // completely sure yet.
  settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                         CONTENT_SETTING_ALLOW);
  content_settings->OnContentAllowed(ContentSettingsType::GEOLOCATION);
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_BLOCKED_GEOLOCATION_MESSAGE, 0);

  // When site permission is blocked it should not make any difference what the
  // OS level permission is.
  settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                         CONTENT_SETTING_BLOCK);
  content_settings->OnContentBlocked(ContentSettingsType::GEOLOCATION);
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false, IDS_BLOCKED_GEOLOCATION_MESSAGE, 0);
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

#endif  // BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)

// Regression test for https://crbug.com/41454392
// See also: ContentSettingBubbleModelTest.SensorAccessPermissionsChanged
TEST_F(ContentSettingImageModelTest, SensorAccessPermissionsChanged) {
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  PageSpecificContentSettings* content_settings =
      NavigateAndGetSettings(GURL("https://www.example.com"));
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());

  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kSensors);
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  // Go from allow by default to block by default to allow by default.
  {
    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_ALLOW);
    content_settings->SetRequestedSensorIsAvailable(true);
    content_settings->OnSensorStarted();
    content_settings->OnContentAllowed(ContentSettingsType::SENSORS);

    UpdateModelAndVerifyStates(content_setting_image_model.get(),
                               /* is_visible = */ false,
                               /* tooltip_empty = */ true);

    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_BLOCK);
    content_settings->SetRequestedSensorIsAvailable(true);
    content_settings->OnContentBlocked(ContentSettingsType::SENSORS);
    UpdateModelAndVerifyStates(
        content_setting_image_model.get(), /* is_visible = */ true,
        /* tooltip_empty = */ false, IDS_SENSORS_BLOCKED_TOOLTIP, 0);

    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_ALLOW);
    content_settings->SetRequestedSensorIsAvailable(true);
    content_settings->OnSensorStarted();
    content_settings->OnContentAllowed(ContentSettingsType::SENSORS);
    content_setting_image_model->Update(web_contents());
    // The icon and toolip remain set to the values above, but it is not a
    // problem since the image model is not visible.
    EXPECT_FALSE(content_setting_image_model->is_visible());
  }

  content_settings = NavigateAndGetSettings(GURL("https://www.example.com"));

  // Go from block by default to allow by default to block by default.
  {
    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_BLOCK);
    content_settings->SetRequestedSensorIsAvailable(true);
    content_settings->OnContentBlocked(ContentSettingsType::SENSORS);
    UpdateModelAndVerifyStates(
        content_setting_image_model.get(), /* is_visible = */ true,
        /* tooltip_empty = */ false, IDS_SENSORS_BLOCKED_TOOLTIP, 0);
    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_ALLOW);

    content_settings->OnContentAllowed(ContentSettingsType::SENSORS);
    content_setting_image_model->Update(web_contents());
    // The icon and toolip remain set to the values above, but it is not a
    // problem since the image model is not visible.
    EXPECT_FALSE(content_setting_image_model->is_visible());

    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_BLOCK);
    content_settings->SetRequestedSensorIsAvailable(true);
    content_settings->OnContentBlocked(ContentSettingsType::SENSORS);
    UpdateModelAndVerifyStates(
        content_setting_image_model.get(), /* is_visible = */ true,
        /* tooltip_empty = */ false, IDS_SENSORS_BLOCKED_TOOLTIP, 0);
  }

  content_settings = NavigateAndGetSettings(GURL("https://www.example.com"));

  // Block by default but allow a specific site.
  {
    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_BLOCK);
    settings_map->SetContentSettingDefaultScope(
        web_contents()->GetLastCommittedURL(),
        web_contents()->GetLastCommittedURL(), ContentSettingsType::SENSORS,
        CONTENT_SETTING_ALLOW);
    content_settings->SetRequestedSensorIsAvailable(true);
    content_settings->OnSensorStarted();
    content_settings->OnContentAllowed(ContentSettingsType::SENSORS);

    UpdateModelAndVerifyStates(
        content_setting_image_model.get(), /* is_visible = */ true,
        /* tooltip_empty = */ false, IDS_SENSORS_ALLOWED_TOOLTIP, 0);
  }

  content_settings = NavigateAndGetSettings(GURL("https://www.example.com"));
  // Clear site-specific exceptions.
  settings_map->ClearSettingsForOneType(ContentSettingsType::SENSORS);

  // Allow by default but allow a specific site.
  {
    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_ALLOW);
    settings_map->SetContentSettingDefaultScope(
        web_contents()->GetLastCommittedURL(),
        web_contents()->GetLastCommittedURL(), ContentSettingsType::SENSORS,
        CONTENT_SETTING_BLOCK);
    content_settings->SetRequestedSensorIsAvailable(true);
    content_settings->OnContentBlocked(ContentSettingsType::SENSORS);

    UpdateModelAndVerifyStates(
        content_setting_image_model.get(), /* is_visible = */ true,
        /* tooltip_empty = */ false, IDS_SENSORS_BLOCKED_TOOLTIP, 0);
  }
}

// Regression test for http://crbug.com/40294555.
TEST_F(ContentSettingImageModelTest, NULLPageSpecificContentSettings) {
  PageSpecificContentSettings::DeleteForWebContentsForTest(web_contents());
  EXPECT_EQ(nullptr, PageSpecificContentSettings::GetForFrame(
                         web_contents()->GetPrimaryMainFrame()));
  // Should not crash.
  ContentSettingImageModel::CreateForContentType(
      ContentSettingImageModel::ImageType::kImages)
      ->Update(web_contents());
}

TEST_F(ContentSettingImageModelTest, SubresourceFilter) {
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kAds);
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  content_settings->OnContentBlocked(ContentSettingsType::ADS);
  UpdateModelAndVerifyStates(content_setting_image_model.get(),
                             /* is_visible = */ true,
                             /* tooltip_empty = */ false);
}

TEST_F(ContentSettingImageModelTest, NotificationsIconVisibility) {
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kNotifications);

  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::NOTIFICATIONS,
                                 CONTENT_SETTING_ALLOW);
  content_settings->OnContentAllowed(ContentSettingsType::NOTIFICATIONS);
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::NOTIFICATIONS,
                                 CONTENT_SETTING_BLOCK);
  content_settings->OnContentBlocked(ContentSettingsType::NOTIFICATIONS);
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());
}

#if BUILDFLAG(IS_MAC)
TEST_F(ContentSettingImageModelTest, NotificationsIconSystemPermission) {
  tabs::MockTabInterface mock_tab;
  MockBrowserWindowInterface mock_browser_window;
  ON_CALL(mock_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile()));

  web_app::test::AwaitStartWebAppProviderAndSubsystems(profile());

  const GURL app_url("https://www.google.com/");
  const webapps::AppId app_id =
      web_app::test::InstallDummyWebApp(profile(), "Web App Title", app_url);
  AppShimRegistry::Get()->OnAppInstalledForProfile(app_id,
                                                   profile()->GetPath());

  web_app::WebAppTabHelper::Create(&mock_tab, web_contents());
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  NavigateAndCommit(app_url);
  web_app::WebAppTabHelper::FromWebContents(web_contents())->SetAppId(app_id);
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kNotifications);

  // Installed app, but it hasn't interacted with notifications yet.
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_FALSE(content_setting_image_model->blocked_on_system_level());

  // Same, but the system level permission has previously been denied.
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kExplicitlyDenied);
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_FALSE(content_setting_image_model->blocked_on_system_level());

  // When notification permission is allowed at the chrome level and the system
  // level permission is kNotDetermined, kPromptPending, or kImplicitlyDenied,
  // the indicator should show as blocked, with the label kept expanded, without
  // auto-opening the bubble unless triggered via
  // SetNotificationsWasDeniedBecauseOfSystemPermission().
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kNotDetermined);
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::NOTIFICATIONS,
                                 CONTENT_SETTING_ALLOW);
  content_settings->OnContentAllowed(ContentSettingsType::NOTIFICATIONS);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->is_blocked());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(),
            IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_TRUE(content_setting_image_model->should_keep_label_expanded());
  EXPECT_TRUE(content_setting_image_model->blocked_on_system_level());

  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kPromptPending);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->is_blocked());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(),
            IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_TRUE(content_setting_image_model->should_keep_label_expanded());
  EXPECT_TRUE(content_setting_image_model->blocked_on_system_level());

  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kImplicitlyDenied);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->is_blocked());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(),
            IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_TRUE(content_setting_image_model->should_keep_label_expanded());
  EXPECT_TRUE(content_setting_image_model->blocked_on_system_level());
  // The quiet notification promo is not shown for system level blocks.
  EXPECT_FALSE(content_setting_image_model->TakePromoParams(web_contents()));

  // When the system permission prompt was explicitly denied
  // (kExplicitlyDenied), the indicator should show as a quiet blocked icon
  // without the label or auto-opening.
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kExplicitlyDenied);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->is_blocked());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(), 0);
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_FALSE(content_setting_image_model->should_keep_label_expanded());
  EXPECT_TRUE(content_setting_image_model->blocked_on_system_level());

  // Granting system permission should remove the indicator.
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kGranted);
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_FALSE(content_setting_image_model->should_keep_label_expanded());
  EXPECT_FALSE(content_setting_image_model->blocked_on_system_level());

  // When notifications are revoked in macOS System Settings after a previous
  // grant (kExplicitlyDenied), the indicator should show as a quiet blocked
  // icon without auto-opening.
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kExplicitlyDenied);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->is_blocked());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(), 0);
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_TRUE(content_setting_image_model->blocked_on_system_level());
}

TEST_F(
    ContentSettingImageModelTest,
    NotificationsIconSystemPermission_VisibleBeforePageSpecificContentSettings) {
  tabs::MockTabInterface mock_tab;
  MockBrowserWindowInterface mock_browser_window;
  ON_CALL(mock_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile()));

  web_app::test::AwaitStartWebAppProviderAndSubsystems(profile());

  const GURL app_url("https://www.google.com/");
  const webapps::AppId app_id =
      web_app::test::InstallDummyWebApp(profile(), "Web App Title", app_url);
  AppShimRegistry::Get()->OnAppInstalledForProfile(app_id,
                                                   profile()->GetPath());
  PageSpecificContentSettings::DeleteForWebContentsForTest(web_contents());
  web_app::WebAppTabHelper::Create(&mock_tab, web_contents());
  NavigateAndCommit(app_url);
  web_app::WebAppTabHelper::FromWebContents(web_contents())->SetAppId(app_id);

  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::NOTIFICATIONS,
                                 CONTENT_SETTING_ALLOW);

  // Even without `PageSpecificContentSettings` (such as during
  // `NotifyNavigationEntryCommitted` before `DidFinishNavigation` runs),
  // `kNotDetermined` and unintentional OS blocks (`kPromptPending` /
  // `kImplicitlyDenied`) should keep the indicator continuously visible without
  // auto-opening the bubble, while `kExplicitlyDenied` stays hidden unless the
  // page attempts to use notifications.
  ASSERT_FALSE(PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame()));
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kNotifications);

  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kNotDetermined);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(),
            IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_TRUE(content_setting_image_model->should_keep_label_expanded());

  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kImplicitlyDenied);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(),
            IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_TRUE(content_setting_image_model->should_keep_label_expanded());

  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kExplicitlyDenied);
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());
}

TEST_F(ContentSettingImageModelTest,
       NotificationsIconSystemPermission_PermissionRequested) {
  tabs::MockTabInterface mock_tab;
  MockBrowserWindowInterface mock_browser_window;
  ON_CALL(mock_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile()));

  web_app::test::AwaitStartWebAppProviderAndSubsystems(profile());

  const GURL app_url("https://www.google.com/");
  const webapps::AppId app_id =
      web_app::test::InstallDummyWebApp(profile(), "Web App Title", app_url);
  AppShimRegistry::Get()->OnAppInstalledForProfile(app_id,
                                                   profile()->GetPath());

  web_app::WebAppTabHelper::Create(&mock_tab, web_contents());
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  NavigateAndCommit(app_url);
  web_app::WebAppTabHelper::FromWebContents(web_contents())->SetAppId(app_id);
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kNotifications);

  // If the page is marked as having notifications blocked by the system
  // permission while Chrome permission is allowed and system permission is
  // kNotDetermined, kPromptPending, or kImplicitlyDenied, the notification
  // icon should show and the bubble should auto-open.
  base::UserActionTester user_action_tester;
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetContentSettingDefaultScope(app_url, app_url,
                                      ContentSettingsType::NOTIFICATIONS,
                                      CONTENT_SETTING_ALLOW);
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kNotDetermined);
  content_settings->SetNotificationsWasDeniedBecauseOfSystemPermission();
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->is_blocked());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(),
            IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  EXPECT_TRUE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_TRUE(
      content_setting_image_model->ShouldAutoOpenBubble(web_contents()));
  EXPECT_TRUE(content_setting_image_model->should_keep_label_expanded());
  EXPECT_TRUE(content_setting_image_model->blocked_on_system_level());

  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kPromptPending);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->is_blocked());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(),
            IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  EXPECT_TRUE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_TRUE(content_setting_image_model->should_keep_label_expanded());
  EXPECT_TRUE(content_setting_image_model->blocked_on_system_level());

  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kImplicitlyDenied);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->is_blocked());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(),
            IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  EXPECT_TRUE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_TRUE(content_setting_image_model->should_keep_label_expanded());
  EXPECT_TRUE(content_setting_image_model->blocked_on_system_level());
  // The quiet notification promo is not shown for system level blocks.
  EXPECT_FALSE(content_setting_image_model->TakePromoParams(web_contents()));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContentSettings.Notifications.SystemPermissionIconShown"));

  content_setting_image_model->SetBubbleWasAutoOpened(web_contents());
  EXPECT_FALSE(
      content_setting_image_model->ShouldAutoOpenBubble(web_contents()));

  // Subsequent updates while the icon stays visible should not record the
  // action or auto-open the bubble again.
  content_setting_image_model->SetBubbleWasAutoOpened(web_contents());
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_FALSE(
      content_setting_image_model->ShouldAutoOpenBubble(web_contents()));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContentSettings.Notifications.SystemPermissionIconShown"));

  {
    auto bubble =
        content_setting_image_model->CreateBubbleModel(nullptr, web_contents());
    EXPECT_EQ(1, user_action_tester.GetActionCount(
                     "ContentSettings.NotificationsDialog.Shown"));
  }
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContentSettings.NotificationsDialog.Closed"));

  // Once the icon is hidden and shown again, the action should be recorded
  // again and the bubble should auto-open again.
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kGranted);
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kImplicitlyDenied);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_TRUE(
      content_setting_image_model->ShouldAutoOpenBubble(web_contents()));
  EXPECT_EQ(2, user_action_tester.GetActionCount(
                   "ContentSettings.Notifications.SystemPermissionIconShown"));

  // If the system permission was explicitly denied, the icon should show, but
  // without the label or auto-opening the bubble.
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kExplicitlyDenied);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->is_blocked());
  EXPECT_EQ(content_setting_image_model->explanatory_string_id(), 0);
  EXPECT_FALSE(content_setting_image_model->should_auto_open_bubble());
  EXPECT_FALSE(content_setting_image_model->should_keep_label_expanded());
  EXPECT_TRUE(content_setting_image_model->blocked_on_system_level());

  // Revoking Chrome-level permission to CONTENT_SETTING_BLOCK (e.g. clicking
  // "Don't allow" in the bubble) or resetting it to CONTENT_SETTING_ASK (e.g.
  // in Page Info / Site Settings) should immediately hide the indicator even
  // when `SetNotificationsWasDeniedBecauseOfSystemPermission()` or
  // `OnContentAllowed()` was set on the page.
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kNotDetermined);
  content_settings->OnContentAllowed(ContentSettingsType::NOTIFICATIONS);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());

  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetContentSettingDefaultScope(app_url, app_url,
                                      ContentSettingsType::NOTIFICATIONS,
                                      CONTENT_SETTING_BLOCK);
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());

  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetContentSettingDefaultScope(app_url, app_url,
                                      ContentSettingsType::NOTIFICATIONS,
                                      CONTENT_SETTING_ALLOW);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());

  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetContentSettingDefaultScope(app_url, app_url,
                                      ContentSettingsType::NOTIFICATIONS,
                                      CONTENT_SETTING_ASK);
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());
}
#endif

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContentSettingImageModelTest, StorageAccess) {
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kStorageAccess);
  EXPECT_FALSE(content_setting_image_model->is_visible());

  auto* content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());

  // Add an allowed permission.
  content_settings->OnTwoSitePermissionChanged(
      ContentSettingsType::STORAGE_ACCESS,
      net::SchemefulSite(GURL("https://example.com")), CONTENT_SETTING_ALLOW);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_EQ(content_setting_image_model->icon(),
            &(features::IsRoundedIconsEnabled()
                  ? vector_icons::kVr180Create2dIcon
                  : vector_icons::kStorageAccessOldIcon));

  // Add a blocked permission.
  content_settings->OnTwoSitePermissionChanged(
      ContentSettingsType::STORAGE_ACCESS,
      net::SchemefulSite(GURL("https://foo.com")), CONTENT_SETTING_BLOCK);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_EQ(content_setting_image_model->icon(),
            &(features::IsRoundedIconsEnabled()
                  ? vector_icons::kVr180Create2dOffIcon
                  : vector_icons::kStorageAccessOffOldIcon));

  // Change permission to be allowed. E.g. through PageInfo.
  auto* map = HostContentSettingsMapFactory::GetForProfile(profile());
  map->SetContentSettingDefaultScope(
      GURL("https://foo.com"), web_contents()->GetURL(),
      ContentSettingsType::STORAGE_ACCESS, CONTENT_SETTING_ALLOW);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_EQ(content_setting_image_model->icon(),
            &(features::IsRoundedIconsEnabled()
                  ? vector_icons::kVr180Create2dIcon
                  : vector_icons::kStorageAccessOldIcon));

  // Reset permissions.
  map->SetContentSettingDefaultScope(
      GURL("https://foo.com"), web_contents()->GetURL(),
      ContentSettingsType::STORAGE_ACCESS, CONTENT_SETTING_ASK);
  map->SetContentSettingDefaultScope(
      GURL("https://example.com"), web_contents()->GetURL(),
      ContentSettingsType::STORAGE_ACCESS, CONTENT_SETTING_ASK);
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_SMART_CARD)

TEST_F(ContentSettingImageModelTest, SmartCard) {
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kSmartCard);
  EXPECT_FALSE(content_setting_image_model->is_visible());

  auto* content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());

  // Connection starts.
  content_settings->OnDeviceUsed(ContentSettingsType::SMART_CARD_GUARD);
  content_setting_image_model->Update(web_contents());
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_EQ(content_setting_image_model->icon(),
            &(features::IsRoundedIconsEnabled()
                  ? vector_icons::kSmartCardReaderIcon
                  : vector_icons::kSmartCardReaderOldIcon));

  // Last connection ends.
  content_settings->OnLastDeviceConnectionLost(
      ContentSettingsType::SMART_CARD_GUARD);
  content_setting_image_model->Update(web_contents());
  // Still visible.
  EXPECT_TRUE(content_setting_image_model->is_visible());

  task_environment()->AdvanceClock(base::Seconds(15));
  content_setting_image_model->Update(web_contents());
  EXPECT_FALSE(content_setting_image_model->is_visible());
}
#endif  // BUILDFLAG(ENABLE_SMART_CARD)

#if BUILDFLAG(IS_WIN)
TEST_F(ContentSettingImageModelTest, ProtectedMediaIdentifier_Allowed) {
  // Arrange
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  NavigateAndCommit(GURL("https://www.example.com"));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kProtectedMediaIdentifier);

  // Guard
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  // Act
  content_settings->OnContentAllowed(
      ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER);
  content_setting_image_model->Update(web_contents());

  // Assert
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_EQ(content_setting_image_model->get_tooltip(),
            l10n_util::GetStringUTF16(
                IDS_ALLOWED_PROTECTED_CONTENT_IDENTIFIERS_MESSAGE));
  EXPECT_EQ(content_setting_image_model->icon(),
            &(features::IsRoundedIconsEnabled()
                  ? vector_icons::kSyncSavedLocallyIcon
                  : vector_icons::kSyncSavedLocallyOldIcon));
}

TEST_F(ContentSettingImageModelTest, ProtectedMediaIdentifier_Blocked) {
  // Arrange
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  NavigateAndCommit(GURL("https://www.example.com"));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kProtectedMediaIdentifier);

  // Guard
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  // Act
  content_settings->OnContentBlocked(
      ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER);
  content_setting_image_model->Update(web_contents());

  // Assert
  EXPECT_TRUE(content_setting_image_model->is_visible());
  EXPECT_EQ(content_setting_image_model->get_tooltip(),
            l10n_util::GetStringUTF16(
                IDS_BLOCKED_PROTECTED_CONTENT_IDENTIFIERS_MESSAGE));
  EXPECT_EQ(content_setting_image_model->icon(),
            &(features::IsRoundedIconsEnabled()
                  ? vector_icons::kSyncSavedLocallyOffIcon
                  : vector_icons::kSyncSavedLocallyOffOldIcon));
}

TEST_F(ContentSettingImageModelTest, ProtectedMediaIdentifier_Reconciled) {
  // This test simulates the conflict state (allowed=1 and blocked=1 at the same
  // time) by the following steps:
  // a) Change PageSpecificContentSettings to Allowed or Blocked.
  // b) Update HostContentSettingMap with the same state.
  // c) Call HostContentSettingMap::OnContentSettingChanged() to trigger
  // PageSpecificContentSettings::OnContentSettingChanged() so that it can
  // reconcile the conflict state.
  // d) Update ContentSettingImageModel to verify if the state is reconciled.

  // Arrange
  GURL host("https://example.com/");
  const auto type = ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER;
  PageSpecificContentSettings::CreateForWebContents(
      web_contents(),
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
  auto* map = HostContentSettingsMapFactory::GetForProfile(
      Profile::FromBrowserContext(web_contents()->GetBrowserContext()));
  NavigateAndCommit(host);
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  auto content_setting_image_model =
      ContentSettingImageModel::CreateForContentType(
          ContentSettingImageModel::ImageType::kProtectedMediaIdentifier);

  // Guard
  map->SetContentSettingDefaultScope(host, host, type, CONTENT_SETTING_ALLOW);
  EXPECT_EQ(CONTENT_SETTING_ALLOW, map->GetContentSetting(host, host, type));
  EXPECT_FALSE(content_setting_image_model->is_visible());
  EXPECT_TRUE(content_setting_image_model->get_tooltip().empty());

  // 1-1. Act: Allowed
  content_settings->OnProtectedMediaIdentifierPermissionSet(host,
                                                            /*allowed=*/true);
  map->SetContentSettingDefaultScope(host, host, type, CONTENT_SETTING_ALLOW);
  map->OnContentSettingChanged(ContentSettingsPattern::Wildcard(),
                               ContentSettingsPattern::Wildcard(),
                               ContentSettingsTypeSet(type));

  // 1-2. Assert: Allowed
  EXPECT_EQ(CONTENT_SETTING_ALLOW, map->GetContentSetting(host, host, type));
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false,
      IDS_ALLOWED_PROTECTED_CONTENT_IDENTIFIERS_MESSAGE, 0);

  // 2-1. Act: Blocked
  content_settings->OnProtectedMediaIdentifierPermissionSet(host,
                                                            /*allowed=*/false);
  map->SetContentSettingDefaultScope(host, host, type, CONTENT_SETTING_BLOCK);
  map->OnContentSettingChanged(ContentSettingsPattern::Wildcard(),
                               ContentSettingsPattern::Wildcard(),
                               ContentSettingsTypeSet(type));

  // 2-2. Assert: Blocked
  EXPECT_EQ(CONTENT_SETTING_BLOCK, map->GetContentSetting(host, host, type));
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false,
      IDS_BLOCKED_PROTECTED_CONTENT_IDENTIFIERS_MESSAGE, 0);

  // 3-1. Act: Allowed (Conflict reconciled)
  content_settings->OnProtectedMediaIdentifierPermissionSet(host,
                                                            /*allowed=*/true);
  map->SetContentSettingDefaultScope(host, host, type, CONTENT_SETTING_ALLOW);
  // At this point, there is a conflict with status.allowed=1 and
  // status.blocked=1 in PageSpecificContentSettings::OnContentSettingChanged().
  // The conflict should be reconciled.
  map->OnContentSettingChanged(ContentSettingsPattern::Wildcard(),
                               ContentSettingsPattern::Wildcard(),
                               ContentSettingsTypeSet(type));

  // 3-1. Act: Allowed (Conflict reconciled)
  EXPECT_EQ(CONTENT_SETTING_ALLOW, map->GetContentSetting(host, host, type));
  UpdateModelAndVerifyStates(
      content_setting_image_model.get(), /* is_visible = */ true,
      /* tooltip_empty = */ false,
      IDS_ALLOWED_PROTECTED_CONTENT_IDENTIFIERS_MESSAGE, 0);
}

#endif  // BUILDFLAG(IS_WIN)

}  // namespace
