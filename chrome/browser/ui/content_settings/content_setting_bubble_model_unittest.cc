// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/content_settings/content_setting_bubble_model.h"

#include <stddef.h>

#include <memory>

#include "base/auto_reset.h"
#include "base/command_line.h"
#include "base/functional/callback.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/download/download_request_limiter.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/permissions/permission_decision_auto_blocker_factory.h"
#include "chrome/browser/permissions/system/mock_platform_handle.h"
#include "chrome/browser/permissions/system/system_permission_settings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/blocked_content/blocked_window_params.h"
#include "chrome/browser/ui/blocked_content/chrome_popup_navigation_delegate.h"
#include "chrome/browser/ui/content_settings/fake_owner.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_browser_process_platform_part.h"
#include "chrome/test/base/testing_profile.h"
#include "components/blocked_content/popup_blocker.h"
#include "components/blocked_content/popup_blocker_tab_helper.h"
#include "components/blocked_content/popup_navigation_delegate.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/custom_handlers/protocol_handler_registry.h"
#include "components/custom_handlers/test_protocol_handler_registry_delegate.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/permissions/features.h"
#include "components/permissions/permission_decision_auto_blocker.h"
#include "components/permissions/permission_recovery_success_rate_tracker.h"
#include "components/strings/grit/components_strings.h"
#include "components/subresource_filter/content/browser/content_subresource_filter_throttle_manager.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/buildflags/buildflags.h"
#include "net/base/schemeful_site.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/public/cpp/geolocation/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/test/gmock_expected_support.h"
#include "chrome/browser/ui/web_applications/test/isolated_web_app_test_utils.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/permissions/system/system_media_permission_cache_mac_test_helper.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/web_applications/os_integration/mac/app_shim_registry.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "chrome/common/chrome_features.h"
#include "components/tabs/public/mock_tab_interface.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/test_extension_system.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

using content::WebContentsTester;
using content_settings::PageSpecificContentSettings;
using custom_handlers::ProtocolHandler;
using testing::Pair;
using testing::Return;
using testing::UnorderedElementsAre;
using ContentSettingBubbleAction =
    ContentSettingBubbleModel::ContentSettingBubbleAction;

class ContentSettingBubbleModelTest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    PageSpecificContentSettings::CreateForWebContents(
        web_contents(),
        std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
    infobars::ContentInfoBarManager::CreateForWebContents(web_contents());

    permissions::PermissionRecoverySuccessRateTracker::CreateForWebContents(
        web_contents());
#if BUILDFLAG(IS_MAC)
    // The camera/mic bubbles reflect whatever the bot happens to have granted
    // Chrome in macOS System Settings: when the OS denies access,
    // `ContentSettingMediaStreamBubbleModel` swaps in the "turned off in Mac
    // System Settings" bubble instead of the per-site one, leaving the title,
    // message and radio group under test unset.
    system_media_permissions_.SetCameraStatus(/*denied=*/false);
    system_media_permissions_.SetMicStatus(/*denied=*/false);
#endif  // BUILDFLAG(IS_MAC)
  }

  content::Page& page() { return web_contents()->GetPrimaryPage(); }
  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {TestingProfile::TestingFactory{
        HistoryServiceFactory::GetInstance(),
        HistoryServiceFactory::GetDefaultFactory()}};
  }

 protected:
#if BUILDFLAG(IS_MAC)
  // Installs itself as the system media permission source on construction and
  // uninstalls on destruction, so the stubbing is scoped to each test.
  system_permission_settings::SystemMediaPermissionCacheMacTestHelper
      system_media_permissions_;
#endif  // BUILDFLAG(IS_MAC)
};

TEST_F(ContentSettingBubbleModelTest, ImageRadios) {
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  content_settings->OnContentBlocked(ContentSettingsType::IMAGES);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::IMAGES));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();
  EXPECT_FALSE(bubble_content.title.empty());
  EXPECT_EQ(2U, bubble_content.radio_group.radio_items.size());
  EXPECT_EQ(0, bubble_content.radio_group.default_item);
  EXPECT_TRUE(bubble_content.custom_link.empty());
  EXPECT_FALSE(bubble_content.manage_text.empty());
}

void VerifyBubbleContent(
    ContentSetting site_setting,
    const ContentSettingBubbleModel::BubbleContent& bubble_content) {
  EXPECT_FALSE(bubble_content.title.empty());
  ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2u);
  if (site_setting == CONTENT_SETTING_BLOCK) {
    EXPECT_EQ(
        bubble_content.radio_group.radio_items[0],
        l10n_util::GetStringUTF16(IDS_BLOCKED_ON_DEVICE_SITE_DATA_UNBLOCK));
    EXPECT_EQ(
        bubble_content.radio_group.radio_items[1],
        l10n_util::GetStringUTF16(IDS_BLOCKED_ON_DEVICE_SITE_DATA_NO_ACTION));
    EXPECT_EQ(bubble_content.title,
              l10n_util::GetStringUTF16(IDS_BLOCKED_ON_DEVICE_SITE_DATA_TITLE));
  } else {
    EXPECT_EQ(
        bubble_content.radio_group.radio_items[0],
        l10n_util::GetStringUTF16(IDS_ALLOWED_ON_DEVICE_SITE_DATA_NO_ACTION));
    EXPECT_EQ(bubble_content.radio_group.radio_items[1],
              l10n_util::GetStringUTF16(IDS_ALLOWED_ON_DEVICE_SITE_DATA_BLOCK));
    EXPECT_EQ(
        bubble_content.title,
        l10n_util::GetStringUTF16(IDS_ACCESSED_ON_DEVICE_SITE_DATA_TITLE));
  }
  EXPECT_TRUE(bubble_content.custom_link.empty());
  EXPECT_FALSE(bubble_content.custom_link_enabled);
  EXPECT_FALSE(bubble_content.manage_text.empty());
}

TEST_F(ContentSettingBubbleModelTest,
       CookiesContentSettingReflectedWhenCookiesBlocked) {
  const std::string url = "https://www.example.com";
  auto cookie_settings = CookieSettingsFactory::GetForProfile(profile());
  cookie_settings->SetDefaultCookieSetting(CONTENT_SETTING_BLOCK);
  WebContentsTester::For(web_contents())->NavigateAndCommit(GURL(url));
  auto* content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());

  content_settings->OnContentBlocked(ContentSettingsType::COOKIES);
  VerifyBubbleContent(
      CONTENT_SETTING_BLOCK,
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::COOKIES)
          ->bubble_content());
}

class CookiesContentSettingBubbleModelTest
    : public ContentSettingBubbleModelTest,
      public testing::WithParamInterface<
          std::tuple<ContentSetting, ContentSetting>> {};

TEST_P(CookiesContentSettingBubbleModelTest,
       BubbleShowsSiteSettingWhenDifferentFromDefaultSetting) {
  const std::string url = "https://www.example.com";
  ContentSetting site_setting = std::get<1>(GetParam());
  auto cookie_settings = CookieSettingsFactory::GetForProfile(profile());
  cookie_settings->SetDefaultCookieSetting(std::get<0>(GetParam()));
  cookie_settings->SetCookieSetting(GURL(url), site_setting);
  WebContentsTester::For(web_contents())->NavigateAndCommit(GURL(url));
  auto* content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());

  // Even if cookies are blocked on the 1P site, it's still possible for
  // OnContentAllowed() to be called due to 3PC being allowed by the default
  // content setting. This should NOT change how we render the 1PC bubble.
  content_settings->OnContentAllowed(ContentSettingsType::COOKIES);
  VerifyBubbleContent(
      site_setting, ContentSettingBubbleModel::CreateContentSettingBubbleModel(
                        nullptr, page(), ContentSettingsType::COOKIES)
                        ->bubble_content());

  // Even if cookies are allowed on the 1P site, it's still possible for
  // OnContentBlocked() to be called due to 3PC being blocked by the default
  // content setting. This should NOT change how we render the 1PC bubble.
  content_settings->OnContentBlocked(ContentSettingsType::COOKIES);
  VerifyBubbleContent(
      site_setting, ContentSettingBubbleModel::CreateContentSettingBubbleModel(
                        nullptr, page(), ContentSettingsType::COOKIES)
                        ->bubble_content());
}

INSTANTIATE_TEST_SUITE_P(
    CookiesContentSettingBubbleModelTests,
    CookiesContentSettingBubbleModelTest,
    testing::Values(
        std::make_tuple(CONTENT_SETTING_ALLOW, CONTENT_SETTING_BLOCK),
        std::make_tuple(CONTENT_SETTING_BLOCK, CONTENT_SETTING_ALLOW)));

TEST_F(ContentSettingBubbleModelTest, MediastreamMicAndCamera) {
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  // Required to break dependency on BrowserMainLoop.
  MediaCaptureDevicesDispatcher::GetInstance()
      ->DisableDeviceEnumerationForTesting();

  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  std::string request_host = "google.com";
  GURL security_origin("http://" + request_host);
  PageSpecificContentSettings::MicrophoneCameraState microphone_camera_state{
      PageSpecificContentSettings::kMicrophoneAccessed,
      PageSpecificContentSettings::kCameraAccessed,
  };
  content_settings->OnMediaStreamPermissionSet(security_origin,
                                               microphone_camera_state);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      new ContentSettingMediaStreamBubbleModel(nullptr, page()));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();
  EXPECT_EQ(bubble_content.title,
            l10n_util::GetStringUTF16(IDS_MICROPHONE_CAMERA_ALLOWED_TITLE));
  EXPECT_EQ(bubble_content.message,
            l10n_util::GetStringUTF16(IDS_MICROPHONE_CAMERA_ALLOWED));
  EXPECT_EQ(2U, bubble_content.radio_group.radio_items.size());
  EXPECT_EQ(bubble_content.radio_group.radio_items[0],
            l10n_util::GetStringFUTF16(
                IDS_ALLOWED_MEDIASTREAM_MIC_AND_CAMERA_NO_ACTION,
                url_formatter::FormatUrlForSecurityDisplay(security_origin)));
  EXPECT_EQ(
      bubble_content.radio_group.radio_items[1],
      l10n_util::GetStringUTF16(IDS_ALLOWED_MEDIASTREAM_MIC_AND_CAMERA_BLOCK));
  EXPECT_EQ(0, bubble_content.radio_group.default_item);
  EXPECT_TRUE(bubble_content.custom_link.empty());
  EXPECT_FALSE(bubble_content.custom_link_enabled);
  EXPECT_FALSE(bubble_content.manage_text.empty());
}

TEST_F(ContentSettingBubbleModelTest, BlockedMediastreamMicAndCamera) {
  // Required to break dependency on BrowserMainLoop.
  MediaCaptureDevicesDispatcher::GetInstance()
      ->DisableDeviceEnumerationForTesting();

  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  GURL url = web_contents()->GetLastCommittedURL();

  HostContentSettingsMap* host_content_settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());
  ContentSetting setting = CONTENT_SETTING_BLOCK;
  host_content_settings_map->SetContentSettingDefaultScope(
      url, GURL(), ContentSettingsType::MEDIASTREAM_MIC, setting);
  host_content_settings_map->SetContentSettingDefaultScope(
      url, GURL(), ContentSettingsType::MEDIASTREAM_CAMERA, setting);

  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  PageSpecificContentSettings::MicrophoneCameraState microphone_camera_state{
      PageSpecificContentSettings::kMicrophoneAccessed,
      PageSpecificContentSettings::kCameraAccessed,
      PageSpecificContentSettings::kMicrophoneBlocked,
      PageSpecificContentSettings::kCameraBlocked,
  };
  content_settings->OnMediaStreamPermissionSet(url, microphone_camera_state);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      new ContentSettingMediaStreamBubbleModel(nullptr, page()));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();
  // Test if the correct radio item is selected for the blocked mediastream
  // setting.
  EXPECT_EQ(1, bubble_content.radio_group.default_item);

  std::unique_ptr<FakeOwner> owner =
      FakeOwner::Create(*content_setting_bubble_model, 1);
  content_setting_bubble_model->CommitChanges();

  // Test that the media settings where not changed.
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            host_content_settings_map->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            host_content_settings_map->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_CAMERA));

  owner->SetSelectedRadioOptionAndCommit(0);

  // Test that the media setting were change correctly.
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            host_content_settings_map->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            host_content_settings_map->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_CAMERA));
}

// Tests whether a changed setting in the setting bubble is displayed again when
// the bubble is re-opened.
TEST_F(ContentSettingBubbleModelTest, MediastreamContentBubble) {
  // Required to break dependency on BrowserMainLoop.
  MediaCaptureDevicesDispatcher::GetInstance()
      ->DisableDeviceEnumerationForTesting();

  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  GURL url = web_contents()->GetLastCommittedURL();

  HostContentSettingsMap* host_content_settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());
  ContentSetting setting = CONTENT_SETTING_BLOCK;
  host_content_settings_map->SetContentSettingDefaultScope(
      url, GURL(), ContentSettingsType::MEDIASTREAM_MIC, setting);

  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  PageSpecificContentSettings::MicrophoneCameraState microphone_camera_state{
      PageSpecificContentSettings::kMicrophoneAccessed,
      PageSpecificContentSettings::kMicrophoneBlocked,
  };
  content_settings->OnMediaStreamPermissionSet(url, microphone_camera_state);
  {
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        new ContentSettingMediaStreamBubbleModel(nullptr, page()));
    const ContentSettingBubbleModel::BubbleContent& bubble_content =
        content_setting_bubble_model->bubble_content();
    // Test if the correct radio item is selected for the blocked mediastream
    // setting.
    EXPECT_EQ(1, bubble_content.radio_group.default_item);

    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 1);
    // Change the radio setting.
    owner->SetSelectedRadioOptionAndCommit(0);
  }
  // Test that the setting was changed.
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            host_content_settings_map->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_MIC));

  {
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        new ContentSettingMediaStreamBubbleModel(nullptr, page()));
    const ContentSettingBubbleModel::BubbleContent& bubble_content =
        content_setting_bubble_model->bubble_content();
    // Test that the reload hint is displayed.
    EXPECT_FALSE(bubble_content.custom_link_enabled);
    EXPECT_EQ(
        bubble_content.custom_link,
        l10n_util::GetStringUTF16(IDS_MEDIASTREAM_SETTING_CHANGED_MESSAGE));

    EXPECT_EQ(0, bubble_content.radio_group.default_item);

    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 0);
    // Restore the radio setting (to block).
    owner->SetSelectedRadioOptionAndCommit(1);
  }
  // Test that the media settings were changed again.
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            host_content_settings_map->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_MIC));

  {
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        new ContentSettingMediaStreamBubbleModel(nullptr, page()));
    const ContentSettingBubbleModel::BubbleContent& bubble_content =
        content_setting_bubble_model->bubble_content();
    // Test that the reload hint is not displayed any more.
    EXPECT_FALSE(bubble_content.custom_link_enabled);
    EXPECT_TRUE(bubble_content.custom_link.empty());

    EXPECT_EQ(1, bubble_content.radio_group.default_item);
  }
}

TEST_F(ContentSettingBubbleModelTest, MediastreamMic) {
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  // Required to break dependency on BrowserMainLoop.
  MediaCaptureDevicesDispatcher::GetInstance()
      ->DisableDeviceEnumerationForTesting();

  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  std::string request_host = "google.com";
  GURL security_origin("http://" + request_host);
  PageSpecificContentSettings::MicrophoneCameraState microphone_camera_state{
      PageSpecificContentSettings::kMicrophoneAccessed};
  content_settings->OnMediaStreamPermissionSet(security_origin,
                                               microphone_camera_state);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      new ContentSettingMediaStreamBubbleModel(nullptr, page()));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();
  EXPECT_EQ(bubble_content.title,
            l10n_util::GetStringUTF16(IDS_MICROPHONE_ACCESSED_TITLE));
  EXPECT_EQ(bubble_content.message,
            l10n_util::GetStringUTF16(IDS_MICROPHONE_ACCESSED));
  EXPECT_EQ(2U, bubble_content.radio_group.radio_items.size());
  EXPECT_EQ(bubble_content.radio_group.radio_items[0],
            l10n_util::GetStringFUTF16(
                IDS_ALLOWED_MEDIASTREAM_MIC_NO_ACTION,
                url_formatter::FormatUrlForSecurityDisplay(security_origin)));
  EXPECT_EQ(bubble_content.radio_group.radio_items[1],
            l10n_util::GetStringUTF16(IDS_ALLOWED_MEDIASTREAM_MIC_BLOCK));
  EXPECT_EQ(0, bubble_content.radio_group.default_item);
  EXPECT_TRUE(bubble_content.custom_link.empty());
  EXPECT_FALSE(bubble_content.custom_link_enabled);
  EXPECT_FALSE(bubble_content.manage_text.empty());

  // Change the microphone access.
  content_settings->ResetMediaBlockedState(ContentSettingsType::MEDIASTREAM_MIC,
                                           /*update_indicators=*/false);
  microphone_camera_state.Put(PageSpecificContentSettings::kMicrophoneBlocked);
  content_settings->OnMediaStreamPermissionSet(security_origin,
                                               microphone_camera_state);
  content_setting_bubble_model =
      std::make_unique<ContentSettingMediaStreamBubbleModel>(nullptr, page());
  const ContentSettingBubbleModel::BubbleContent& new_bubble_content =
      content_setting_bubble_model->bubble_content();
  EXPECT_EQ(new_bubble_content.title,
            l10n_util::GetStringUTF16(IDS_MICROPHONE_BLOCKED_TITLE));
  EXPECT_EQ(new_bubble_content.message,
            l10n_util::GetStringUTF16(IDS_MICROPHONE_BLOCKED));
  EXPECT_EQ(2U, new_bubble_content.radio_group.radio_items.size());
  EXPECT_EQ(new_bubble_content.radio_group.radio_items[0],
            l10n_util::GetStringFUTF16(
                IDS_BLOCKED_MEDIASTREAM_MIC_ASK,
                url_formatter::FormatUrlForSecurityDisplay(security_origin)));
  EXPECT_EQ(new_bubble_content.radio_group.radio_items[1],
            l10n_util::GetStringUTF16(IDS_BLOCKED_MEDIASTREAM_MIC_NO_ACTION));
  EXPECT_EQ(1, new_bubble_content.radio_group.default_item);
  EXPECT_TRUE(new_bubble_content.custom_link.empty());
  EXPECT_FALSE(new_bubble_content.custom_link_enabled);
  EXPECT_FALSE(new_bubble_content.manage_text.empty());
}

TEST_F(ContentSettingBubbleModelTest, MediastreamCamera) {
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  // Required to break dependency on BrowserMainLoop.
  MediaCaptureDevicesDispatcher::GetInstance()
      ->DisableDeviceEnumerationForTesting();

  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  std::string request_host = "google.com";
  GURL security_origin("http://" + request_host);
  PageSpecificContentSettings::MicrophoneCameraState microphone_camera_state{
      PageSpecificContentSettings::kCameraAccessed};
  content_settings->OnMediaStreamPermissionSet(security_origin,
                                               microphone_camera_state);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      new ContentSettingMediaStreamBubbleModel(nullptr, page()));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();
  EXPECT_EQ(bubble_content.title,
            l10n_util::GetStringUTF16(IDS_CAMERA_ACCESSED_TITLE));
  EXPECT_EQ(bubble_content.message,
            l10n_util::GetStringUTF16(IDS_CAMERA_ACCESSED));
  EXPECT_EQ(2U, bubble_content.radio_group.radio_items.size());
  EXPECT_EQ(bubble_content.radio_group.radio_items[0],
            l10n_util::GetStringFUTF16(
                IDS_ALLOWED_MEDIASTREAM_CAMERA_NO_ACTION,
                url_formatter::FormatUrlForSecurityDisplay(security_origin)));
  EXPECT_EQ(bubble_content.radio_group.radio_items[1],
            l10n_util::GetStringUTF16(IDS_ALLOWED_MEDIASTREAM_CAMERA_BLOCK));
  EXPECT_EQ(0, bubble_content.radio_group.default_item);
  EXPECT_TRUE(bubble_content.custom_link.empty());
  EXPECT_FALSE(bubble_content.custom_link_enabled);
  EXPECT_FALSE(bubble_content.manage_text.empty());

  // Change the camera access.
  content_settings->ResetMediaBlockedState(
      ContentSettingsType::MEDIASTREAM_CAMERA, /*update_indicators=*/false);
  microphone_camera_state.Put(PageSpecificContentSettings::kCameraBlocked);
  content_settings->OnMediaStreamPermissionSet(security_origin,
                                               microphone_camera_state);
  content_setting_bubble_model =
      std::make_unique<ContentSettingMediaStreamBubbleModel>(nullptr, page());
  const ContentSettingBubbleModel::BubbleContent& new_bubble_content =
      content_setting_bubble_model->bubble_content();
  EXPECT_EQ(new_bubble_content.title,
            l10n_util::GetStringUTF16(IDS_CAMERA_BLOCKED_TITLE));
  EXPECT_EQ(new_bubble_content.message,
            l10n_util::GetStringUTF16(IDS_CAMERA_BLOCKED));
  EXPECT_EQ(2U, new_bubble_content.radio_group.radio_items.size());
  EXPECT_EQ(new_bubble_content.radio_group.radio_items[0],
            l10n_util::GetStringFUTF16(
                IDS_BLOCKED_MEDIASTREAM_CAMERA_ASK,
                url_formatter::FormatUrlForSecurityDisplay(security_origin)));
  EXPECT_EQ(
      new_bubble_content.radio_group.radio_items[1],
      l10n_util::GetStringUTF16(IDS_BLOCKED_MEDIASTREAM_CAMERA_NO_ACTION));
  EXPECT_EQ(1, new_bubble_content.radio_group.default_item);
  EXPECT_TRUE(new_bubble_content.custom_link.empty());
  EXPECT_FALSE(new_bubble_content.custom_link_enabled);
  EXPECT_FALSE(new_bubble_content.manage_text.empty());
}

TEST_F(ContentSettingBubbleModelTest, AccumulateMediastreamMicAndCamera) {
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  // Required to break dependency on BrowserMainLoop.
  MediaCaptureDevicesDispatcher::GetInstance()
      ->DisableDeviceEnumerationForTesting();

  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  std::string request_host = "google.com";
  GURL security_origin("http://" + request_host);

  // Firstly, add microphone access.
  PageSpecificContentSettings::MicrophoneCameraState microphone_camera_state{
      PageSpecificContentSettings::kMicrophoneAccessed};
  content_settings->OnMediaStreamPermissionSet(security_origin,
                                               microphone_camera_state);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      new ContentSettingMediaStreamBubbleModel(nullptr, page()));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();
  EXPECT_EQ(bubble_content.title,
            l10n_util::GetStringUTF16(IDS_MICROPHONE_ACCESSED_TITLE));
  EXPECT_EQ(bubble_content.message,
            l10n_util::GetStringUTF16(IDS_MICROPHONE_ACCESSED));
  EXPECT_EQ(2U, bubble_content.radio_group.radio_items.size());
  EXPECT_EQ(bubble_content.radio_group.radio_items[0],
            l10n_util::GetStringFUTF16(
                IDS_ALLOWED_MEDIASTREAM_MIC_NO_ACTION,
                url_formatter::FormatUrlForSecurityDisplay(security_origin)));
  EXPECT_EQ(bubble_content.radio_group.radio_items[1],
            l10n_util::GetStringUTF16(IDS_ALLOWED_MEDIASTREAM_MIC_BLOCK));
  EXPECT_EQ(0, bubble_content.radio_group.default_item);

  // Then add camera access.
  content_settings->ResetMediaBlockedState(ContentSettingsType::MEDIASTREAM_MIC,
                                           /*update_indicators=*/false);
  microphone_camera_state.Put(PageSpecificContentSettings::kCameraAccessed);
  content_settings->OnMediaStreamPermissionSet(security_origin,
                                               microphone_camera_state);

  content_setting_bubble_model =
      std::make_unique<ContentSettingMediaStreamBubbleModel>(nullptr, page());
  const ContentSettingBubbleModel::BubbleContent& new_bubble_content =
      content_setting_bubble_model->bubble_content();
  EXPECT_EQ(new_bubble_content.title,
            l10n_util::GetStringUTF16(IDS_MICROPHONE_CAMERA_ALLOWED_TITLE));
  EXPECT_EQ(new_bubble_content.message,
            l10n_util::GetStringUTF16(IDS_MICROPHONE_CAMERA_ALLOWED));
  EXPECT_EQ(2U, new_bubble_content.radio_group.radio_items.size());
  EXPECT_EQ(new_bubble_content.radio_group.radio_items[0],
            l10n_util::GetStringFUTF16(
                IDS_ALLOWED_MEDIASTREAM_MIC_AND_CAMERA_NO_ACTION,
                url_formatter::FormatUrlForSecurityDisplay(security_origin)));
  EXPECT_EQ(
      new_bubble_content.radio_group.radio_items[1],
      l10n_util::GetStringUTF16(IDS_ALLOWED_MEDIASTREAM_MIC_AND_CAMERA_BLOCK));
  EXPECT_EQ(0, new_bubble_content.radio_group.default_item);
}

TEST_F(ContentSettingBubbleModelTest, Geolocation) {
  system_permission_settings::MockPlatformHandle mock_platform_handle;
  system_permission_settings::SetInstanceForTesting(&mock_platform_handle);

  EXPECT_CALL(mock_platform_handle, IsAllowed(ContentSettingsType::GEOLOCATION))
      .WillRepeatedly(Return(false));

  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());

  // Set geolocation to allow.
  settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                         CONTENT_SETTING_ALLOW);
  content_settings->OnContentAllowed(ContentSettingsType::GEOLOCATION);

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
  // System-level geolocation permission is blocked.
  {
    auto content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 0);
    const auto& bubble_content = content_setting_bubble_model->bubble_content();

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
    EXPECT_EQ(bubble_content.title,
              u"Location is turned off in system settings");
#endif
    EXPECT_TRUE(bubble_content.message.empty());
    EXPECT_EQ(bubble_content.radio_group.radio_items.size(), 0U);

    // This should be a no-op.
    content_setting_bubble_model->CommitChanges();
  }

  // System-level geolocation permission is blocked, but allowed while the
  // bubble is visible. The displayed message should not change.
  {
    auto content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 0);
    const auto& bubble_content = content_setting_bubble_model->bubble_content();

    EXPECT_CALL(mock_platform_handle,
                IsAllowed(ContentSettingsType::GEOLOCATION))
        .WillRepeatedly(Return(true));

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
    EXPECT_EQ(bubble_content.title,
              u"Location is turned off in system settings");
#endif
    EXPECT_TRUE(bubble_content.message.empty());
    EXPECT_EQ(bubble_content.radio_group.radio_items.size(), 0U);

    // This should be a no-op.
    content_setting_bubble_model->CommitChanges();
  }
#endif  // BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)

  // Go from allow by default to block by default to allow by default.
  {
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr,
                                                               page()));
    const auto& bubble_content = content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content.title,
              l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_TITLE));
    EXPECT_EQ(bubble_content.message,
              l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_MESSAGE));
    ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(bubble_content.radio_group.radio_items[0],
              l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_NO_ACTION));
    EXPECT_EQ(
        bubble_content.radio_group.radio_items[1],
        l10n_util::GetStringFUTF16(IDS_ALLOWED_GEOLOCATION_BLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content.radio_group.default_item, 0);

    settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                           CONTENT_SETTING_BLOCK);
    content_settings->OnContentBlocked(ContentSettingsType::GEOLOCATION);
    content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    const auto& bubble_content_2 =
        content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content_2.title,
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_TITLE));
    EXPECT_EQ(bubble_content_2.message,
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_MESSAGE));
    EXPECT_EQ(bubble_content_2.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(
        bubble_content_2.radio_group.radio_items[0],
        l10n_util::GetStringFUTF16(IDS_BLOCKED_GEOLOCATION_UNBLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content_2.radio_group.radio_items[1],
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_NO_ACTION));
    EXPECT_EQ(bubble_content_2.radio_group.default_item, 1);

    settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                           CONTENT_SETTING_ALLOW);
    content_settings->OnContentAllowed(ContentSettingsType::GEOLOCATION);
    content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    const auto& bubble_content_3 =
        content_setting_bubble_model->bubble_content();
    EXPECT_EQ(bubble_content_3.title,
              l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_TITLE));
    EXPECT_EQ(bubble_content_3.message,
              l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_MESSAGE));
    ASSERT_EQ(bubble_content_3.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(bubble_content_3.radio_group.radio_items[0],
              l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_NO_ACTION));
    EXPECT_EQ(
        bubble_content_3.radio_group.radio_items[1],
        l10n_util::GetStringFUTF16(IDS_ALLOWED_GEOLOCATION_BLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content_3.radio_group.default_item, 0);
  }

  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());

  // Go from block by default to allow by default to block by default.
  {
    settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                           CONTENT_SETTING_BLOCK);
    content_settings->OnContentBlocked(ContentSettingsType::GEOLOCATION);
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr,
                                                               page()));

    const auto& bubble_content = content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content.title,
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_TITLE));
    EXPECT_EQ(bubble_content.message,
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_MESSAGE));
    ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(
        bubble_content.radio_group.radio_items[0],
        l10n_util::GetStringFUTF16(IDS_BLOCKED_GEOLOCATION_UNBLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content.radio_group.radio_items[1],
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_NO_ACTION));
    EXPECT_EQ(bubble_content.radio_group.default_item, 1);

    settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                           CONTENT_SETTING_ALLOW);
    content_settings->OnContentAllowed(ContentSettingsType::GEOLOCATION);
    content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    const auto& bubble_content_2 =
        content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content_2.title,
              l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_TITLE));
    EXPECT_EQ(bubble_content_2.message,
              l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_MESSAGE));
    EXPECT_EQ(bubble_content_2.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(bubble_content_2.radio_group.radio_items[0],
              l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_NO_ACTION));
    EXPECT_EQ(
        bubble_content_2.radio_group.radio_items[1],
        l10n_util::GetStringFUTF16(IDS_ALLOWED_GEOLOCATION_BLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content_2.radio_group.default_item, 0);

    settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                           CONTENT_SETTING_BLOCK);
    content_settings->OnContentBlocked(ContentSettingsType::GEOLOCATION);
    content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    const auto& bubble_content_3 =
        content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content_3.title,
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_TITLE));
    EXPECT_EQ(bubble_content_3.message,
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_MESSAGE));
    ASSERT_EQ(bubble_content_3.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(
        bubble_content_3.radio_group.radio_items[0],
        l10n_util::GetStringFUTF16(IDS_BLOCKED_GEOLOCATION_UNBLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content_3.radio_group.radio_items[1],
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_NO_ACTION));
    EXPECT_EQ(bubble_content_3.radio_group.default_item, 1);
  }

  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());
  // Clear site-specific exceptions.
  settings_map->ClearSettingsForOneType(ContentSettingsType::GEOLOCATION);

  // Allow by default but block a specific site.
  {
    settings_map->SetDefaultContentSetting(ContentSettingsType::GEOLOCATION,
                                           CONTENT_SETTING_ALLOW);
    settings_map->SetContentSettingDefaultScope(
        web_contents()->GetLastCommittedURL(),
        web_contents()->GetLastCommittedURL(), ContentSettingsType::GEOLOCATION,
        CONTENT_SETTING_BLOCK);
    content_settings->OnContentBlocked(ContentSettingsType::GEOLOCATION);
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr,
                                                               page()));
    const auto& bubble_content = content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content.title,
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_TITLE));
    EXPECT_EQ(bubble_content.message,
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_MESSAGE));
    ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(
        bubble_content.radio_group.radio_items[0],
        l10n_util::GetStringFUTF16(IDS_BLOCKED_GEOLOCATION_UNBLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content.radio_group.radio_items[1],
              l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_NO_ACTION));
    EXPECT_EQ(bubble_content.radio_group.default_item, 1);
  }
  // Ensure the selecting and committing of a radio button successfully commits
  // and becomes the default selection next time a bubble is created.
  {
    auto content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 0);
    const auto& bubble_content = content_setting_bubble_model->bubble_content();
    ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(bubble_content.radio_group.default_item, 1);

    owner->SetSelectedRadioOptionAndCommit(0);
  }
  {
    auto content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 0);
    const auto& bubble_content = content_setting_bubble_model->bubble_content();
    ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(bubble_content.radio_group.default_item, 0);
    owner->SetSelectedRadioOptionAndCommit(1);
  }
  {
    auto content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 0);
    const auto& bubble_content = content_setting_bubble_model->bubble_content();
    ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(bubble_content.radio_group.default_item, 1);
  }
}

TEST_F(ContentSettingBubbleModelTest, FileURL) {
  std::string file_url("file:///tmp/test.html");
  NavigateAndCommit(GURL(file_url));
  PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame())
      ->OnContentBlocked(ContentSettingsType::IMAGES);
  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::IMAGES));
  std::u16string title =
      content_setting_bubble_model->bubble_content().radio_group.radio_items[0];
  ASSERT_NE(std::u16string::npos, title.find(base::UTF8ToUTF16(file_url)));
}

#if !BUILDFLAG(IS_ANDROID)
class ContentSettingBubbleModelIsolatedWebAppTest
    : public ContentSettingBubbleModelTest {
 public:
  void SetUp() override {
    ContentSettingBubbleModelTest::SetUp();
    web_app::test::AwaitStartWebAppProviderAndSubsystems(profile());
  }

 private:
  data_decoder::test::InProcessDataDecoder in_process_data_decoder_;
};

TEST_F(ContentSettingBubbleModelIsolatedWebAppTest, IsolatedWebAppUrl) {
  base::test::ScopedFeatureList scoped_feature_list{features::kIsolatedWebApps};
  const std::string app_name("Test IWA Name");
  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> iwa =
      web_app::IsolatedWebAppBuilder(
          web_app::ManifestBuilder().SetName(app_name))
          .BuildBundle();
  iwa->TrustSigningKey();
  iwa->FakeInstallPageState(profile());
  ASSERT_OK_AND_ASSIGN(web_app::IsolatedWebAppUrlInfo url_info,
                       iwa->Install(profile()));
  web_app::SimulateIsolatedWebAppNavigation(web_contents(),
                                            url_info.origin().GetURL());

  PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame())
      ->OnContentBlocked(ContentSettingsType::IMAGES);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::IMAGES));
  std::u16string title =
      content_setting_bubble_model->bubble_content().radio_group.radio_items[0];
  ASSERT_NE(std::u16string::npos, title.find(base::UTF8ToUTF16(app_name)));
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
// Content setting bubbles identify a chrome-extension:// page by the
// extension's name.
TEST_F(ContentSettingBubbleModelTest, ExtensionUrl) {
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test Extension").Build();
  static_cast<extensions::TestExtensionSystem*>(
      extensions::ExtensionSystem::Get(profile()))
      ->CreateExtensionService(base::CommandLine::ForCurrentProcess(),
                               base::FilePath(), false);
  extensions::ExtensionRegistrar::Get(profile())->AddExtension(extension.get());
  NavigateAndCommit(extension->GetResourceURL("page.html"));
  ASSERT_EQ(extension->GetResourceURL("page.html"),
            web_contents()->GetPrimaryMainFrame()->GetLastCommittedURL());

  PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame())
      ->OnContentBlocked(ContentSettingsType::CLIPBOARD_READ_WRITE);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::CLIPBOARD_READ_WRITE));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();
  ASSERT_FALSE(bubble_content.radio_group.radio_items.empty());
  EXPECT_EQ(bubble_content.radio_group.radio_items[0],
            l10n_util::GetStringFUTF16(IDS_BLOCKED_CLIPBOARD_UNBLOCK,
                                       u"Test Extension"));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

TEST_F(ContentSettingBubbleModelTest, RegisterProtocolHandler) {
  const GURL page_url("https://toplevel.example/");
  NavigateAndCommit(page_url);
  PageSpecificContentSettingsDelegate::FromWebContents(web_contents())
      ->set_pending_protocol_handler(ProtocolHandler::CreateProtocolHandler(
          "mailto", GURL("https://www.toplevel.example/")));

  ContentSettingRPHBubbleModel content_setting_bubble_model(nullptr, page(),
                                                            nullptr);

  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model.bubble_content();
  EXPECT_FALSE(bubble_content.title.empty());
  EXPECT_FALSE(bubble_content.radio_group.radio_items.empty());
  EXPECT_TRUE(bubble_content.list_items.empty());
  EXPECT_TRUE(bubble_content.site_list.empty());
  EXPECT_TRUE(bubble_content.custom_link.empty());
  EXPECT_FALSE(bubble_content.custom_link_enabled);
  EXPECT_FALSE(bubble_content.manage_text.empty());
}

TEST_F(ContentSettingBubbleModelTest, RPHAllow) {
  custom_handlers::ProtocolHandlerRegistry registry(
      profile()->GetPrefs(),
      std::make_unique<custom_handlers::TestProtocolHandlerRegistryDelegate>());
  registry.InitProtocolSettings();

  const GURL page_url("https://toplevel.example/");
  NavigateAndCommit(page_url);
  auto* content_settings =
      PageSpecificContentSettingsDelegate::FromWebContents(web_contents());
  ProtocolHandler test_handler = ProtocolHandler::CreateProtocolHandler(
      "mailto", GURL("https://www.toplevel.example/"));
  content_settings->set_pending_protocol_handler(test_handler);

  ContentSettingRPHBubbleModel content_setting_bubble_model(nullptr, page(),
                                                            &registry);
  std::unique_ptr<FakeOwner> owner =
      FakeOwner::Create(content_setting_bubble_model, 0);

  {
    EXPECT_TRUE(registry.GetHandlerFor("mailto").IsEmpty());
    EXPECT_EQ(CONTENT_SETTING_DEFAULT,
              content_settings->pending_protocol_handler_setting());
  }

  // "0" is the "Allow" radio button.
  owner->SetSelectedRadioOptionAndCommit(0);
  {
    EXPECT_TRUE(registry.IsDefault(test_handler));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              content_settings->pending_protocol_handler_setting());
  }

  // "1" is the "Deny" radio button. Refusing after allowing must leave no
  // trace of the handler among the registered ones, only among the ignored.
  owner->SetSelectedRadioOptionAndCommit(1);
  {
    EXPECT_TRUE(registry.GetHandlerFor("mailto").IsEmpty());
    EXPECT_FALSE(registry.IsRegistered(test_handler));
    EXPECT_TRUE(registry.IsIgnored(test_handler));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              content_settings->pending_protocol_handler_setting());
  }

  // "0" is the "Allow" radio button.
  owner->SetSelectedRadioOptionAndCommit(0);
  {
    EXPECT_TRUE(registry.IsDefault(test_handler));
    EXPECT_FALSE(registry.IsIgnored(test_handler));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              content_settings->pending_protocol_handler_setting());
  }

  registry.Shutdown();
}

TEST_F(ContentSettingBubbleModelTest, RPHDefaultDone) {
  custom_handlers::ProtocolHandlerRegistry registry(
      profile()->GetPrefs(),
      std::make_unique<custom_handlers::TestProtocolHandlerRegistryDelegate>());
  registry.InitProtocolSettings();

  const GURL page_url("https://toplevel.example/");
  NavigateAndCommit(page_url);
  auto* content_settings =
      PageSpecificContentSettingsDelegate::FromWebContents(web_contents());
  ProtocolHandler test_handler = ProtocolHandler::CreateProtocolHandler(
      "mailto", GURL("https://www.toplevel.example/"));
  content_settings->set_pending_protocol_handler(test_handler);

  ContentSettingRPHBubbleModel content_setting_bubble_model(nullptr, page(),
                                                            &registry);
  std::unique_ptr<FakeOwner> owner = FakeOwner::Create(
      content_setting_bubble_model,
      content_setting_bubble_model.bubble_content().radio_group.default_item);

  // If nothing is selected, the default action "Deny" should be performed:
  // dismissing the bubble grants nothing.
  content_setting_bubble_model.CommitChanges();
  {
    EXPECT_TRUE(registry.GetHandlerFor("mailto").IsEmpty());
    EXPECT_FALSE(registry.IsRegistered(test_handler));
    EXPECT_TRUE(registry.IsIgnored(test_handler));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              content_settings->pending_protocol_handler_setting());
  }

  registry.Shutdown();
}

// The handler named as being replaced is the registry's current default, not
// whatever was the default when the registration request arrived.
TEST_F(ContentSettingBubbleModelTest, RPHTitleNamesCurrentDefaultHandler) {
  custom_handlers::ProtocolHandlerRegistry registry(
      profile()->GetPrefs(),
      std::make_unique<custom_handlers::TestProtocolHandlerRegistryDelegate>());
  registry.InitProtocolSettings();
  registry.OnAcceptRegisterProtocolHandler(
      ProtocolHandler::CreateProtocolHandler(
          "mailto", GURL("https://installed.example/?u=%s")));

  const GURL page_url("https://toplevel.example/");
  NavigateAndCommit(page_url);
  PageSpecificContentSettingsDelegate::FromWebContents(web_contents())
      ->set_pending_protocol_handler(ProtocolHandler::CreateProtocolHandler(
          "mailto", GURL("https://www.toplevel.example/?u=%s")));

  {
    ContentSettingRPHBubbleModel content_setting_bubble_model(nullptr, page(),
                                                              &registry);
    EXPECT_EQ(content_setting_bubble_model.bubble_content().title,
              l10n_util::GetStringFUTF16(
                  IDS_REGISTER_PROTOCOL_HANDLER_CONFIRM_REPLACE,
                  u"www.toplevel.example",
                  ProtocolHandler::GetProtocolDisplayName("mailto"),
                  u"installed.example"));
  }

  // Once the installed handler is gone there is nothing left to replace.
  registry.RemoveDefaultHandler("mailto");
  {
    ContentSettingRPHBubbleModel content_setting_bubble_model(nullptr, page(),
                                                              &registry);
    EXPECT_EQ(
        content_setting_bubble_model.bubble_content().title,
        l10n_util::GetStringFUTF16(
            IDS_REGISTER_PROTOCOL_HANDLER_CONFIRM, u"www.toplevel.example",
            ProtocolHandler::GetProtocolDisplayName("mailto")));
  }

  registry.Shutdown();
}

TEST_F(ContentSettingBubbleModelTest, SubresourceFilter) {
  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      new ContentSettingSubresourceFilterBubbleModel(nullptr, page()));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();
  EXPECT_EQ(bubble_content.title,
            l10n_util::GetStringUTF16(IDS_BLOCKED_ADS_PROMPT_TITLE));
  EXPECT_EQ(bubble_content.message,
            l10n_util::GetStringUTF16(IDS_BLOCKED_ADS_PROMPT_EXPLANATION));
  EXPECT_EQ(0U, bubble_content.radio_group.radio_items.size());
  EXPECT_EQ(0, bubble_content.radio_group.default_item);
  EXPECT_TRUE(bubble_content.show_learn_more);
  EXPECT_TRUE(bubble_content.custom_link.empty());
  EXPECT_FALSE(bubble_content.custom_link_enabled);
  EXPECT_EQ(bubble_content.manage_text,
            l10n_util::GetStringUTF16(IDS_ALWAYS_ALLOW_ADS));
}

TEST_F(ContentSettingBubbleModelTest, SubresourceFilterNavigated) {
  base::HistogramTester histogram_tester;
  GURL page_url("https://www.example.com");
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            settings_map->GetContentSetting(page_url, GURL(),
                                            ContentSettingsType::ADS));
  WebContentsTester::For(web_contents())->NavigateAndCommit(page_url);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      new ContentSettingSubresourceFilterBubbleModel(nullptr, page()));

  content_setting_bubble_model->OnManageCheckboxChecked(true);

  // Simulate navigation.
  GURL new_page_url("https://new.example.com");
  WebContentsTester::For(web_contents())->NavigateAndCommit(new_page_url);

  // This should not crash or apply settings to the new page.
  content_setting_bubble_model->CommitChanges();

  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            settings_map->GetContentSetting(page_url, GURL(),
                                            ContentSettingsType::ADS));
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            settings_map->GetContentSetting(new_page_url, GURL(),
                                            ContentSettingsType::ADS));

  histogram_tester.ExpectBucketCount(
      "SubresourceFilter.Actions2",
      subresource_filter::SubresourceFilterAction::kDetailsShown, 1);
  histogram_tester.ExpectBucketCount(
      "SubresourceFilter.Actions2",
      subresource_filter::SubresourceFilterAction::kAllowlistedSite, 1);
}

class GenericSensorContentSettingBubbleModelTest
    : public ContentSettingBubbleModelTest {
 public:
  GenericSensorContentSettingBubbleModelTest() {
    // Enable all sensors just to avoid hardcoding the expected messages to the
    // motion sensor-specific ones.
    scoped_feature_list_.InitAndEnableFeature(
        features::kGenericSensorExtraClasses);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Regression test for https://crbug.com/41454392
// See also: ContentSettingImageModelTest.SensorAccessPermissionsChanged
TEST_F(GenericSensorContentSettingBubbleModelTest,
       SensorAccessPermissionsChanged) {
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());

  // Go from allow by default to block by default to allow by default.
  {
    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_ALLOW);
    content_settings->OnContentAllowed(ContentSettingsType::SENSORS);
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        ContentSettingBubbleModel::CreateContentSettingBubbleModel(
            nullptr, page(), ContentSettingsType::SENSORS));
    const auto& bubble_content = content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content.title,
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_TITLE));
    EXPECT_EQ(bubble_content.message,
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_MESSAGE));
    ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(bubble_content.radio_group.radio_items[0],
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_NO_ACTION));
    EXPECT_EQ(
        bubble_content.radio_group.radio_items[1],
        l10n_util::GetStringFUTF16(IDS_ALLOWED_SENSORS_BLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content.radio_group.default_item, 0);

    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_BLOCK);
    content_settings->OnContentBlocked(ContentSettingsType::SENSORS);
    content_setting_bubble_model =
        ContentSettingBubbleModel::CreateContentSettingBubbleModel(
            nullptr, page(), ContentSettingsType::SENSORS);
    const auto& bubble_content_2 =
        content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content_2.title,
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_TITLE));
    EXPECT_EQ(bubble_content_2.message,
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_MESSAGE));
    EXPECT_EQ(bubble_content_2.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(
        bubble_content_2.radio_group.radio_items[0],
        l10n_util::GetStringFUTF16(IDS_BLOCKED_SENSORS_UNBLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content_2.radio_group.radio_items[1],
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_NO_ACTION));
    EXPECT_EQ(bubble_content_2.radio_group.default_item, 1);

    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_ALLOW);
    content_settings->OnContentAllowed(ContentSettingsType::SENSORS);
    content_setting_bubble_model =
        ContentSettingBubbleModel::CreateContentSettingBubbleModel(
            nullptr, page(), ContentSettingsType::SENSORS);
    const auto& bubble_content_3 =
        content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content_3.title,
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_TITLE));
    EXPECT_EQ(bubble_content_3.message,
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_MESSAGE));
    ASSERT_EQ(bubble_content_3.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(bubble_content_3.radio_group.radio_items[0],
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_NO_ACTION));
    EXPECT_EQ(
        bubble_content_3.radio_group.radio_items[1],
        l10n_util::GetStringFUTF16(IDS_ALLOWED_SENSORS_BLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content_3.radio_group.default_item, 0);
  }

  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());

  // Go from block by default to allow by default to block by default.
  {
    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_BLOCK);
    content_settings->OnContentBlocked(ContentSettingsType::SENSORS);
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        ContentSettingBubbleModel::CreateContentSettingBubbleModel(
            nullptr, page(), ContentSettingsType::SENSORS));
    const auto& bubble_content = content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content.title,
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_TITLE));
    EXPECT_EQ(bubble_content.message,
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_MESSAGE));
    ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(
        bubble_content.radio_group.radio_items[0],
        l10n_util::GetStringFUTF16(IDS_BLOCKED_SENSORS_UNBLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content.radio_group.radio_items[1],
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_NO_ACTION));
    EXPECT_EQ(bubble_content.radio_group.default_item, 1);

    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_ALLOW);
    content_settings->OnContentAllowed(ContentSettingsType::SENSORS);
    content_setting_bubble_model =
        ContentSettingBubbleModel::CreateContentSettingBubbleModel(
            nullptr, page(), ContentSettingsType::SENSORS);
    const auto& bubble_content_2 =
        content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content_2.title,
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_TITLE));
    EXPECT_EQ(bubble_content_2.message,
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_MESSAGE));
    EXPECT_EQ(bubble_content_2.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(bubble_content_2.radio_group.radio_items[0],
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_NO_ACTION));
    EXPECT_EQ(
        bubble_content_2.radio_group.radio_items[1],
        l10n_util::GetStringFUTF16(IDS_ALLOWED_SENSORS_BLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content_2.radio_group.default_item, 0);

    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_BLOCK);
    content_settings->OnContentBlocked(ContentSettingsType::SENSORS);
    content_setting_bubble_model =
        ContentSettingBubbleModel::CreateContentSettingBubbleModel(
            nullptr, page(), ContentSettingsType::SENSORS);
    const auto& bubble_content_3 =
        content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content_3.title,
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_TITLE));
    EXPECT_EQ(bubble_content_3.message,
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_MESSAGE));
    ASSERT_EQ(bubble_content_3.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(
        bubble_content_3.radio_group.radio_items[0],
        l10n_util::GetStringFUTF16(IDS_BLOCKED_SENSORS_UNBLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content_3.radio_group.radio_items[1],
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_NO_ACTION));
    EXPECT_EQ(bubble_content_3.radio_group.default_item, 1);
  }

  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());

  // Block by default but allow a specific site.
  {
    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_BLOCK);
    settings_map->SetContentSettingDefaultScope(
        web_contents()->GetLastCommittedURL(),
        web_contents()->GetLastCommittedURL(), ContentSettingsType::SENSORS,
        CONTENT_SETTING_ALLOW);
    content_settings->OnContentAllowed(ContentSettingsType::SENSORS);
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        ContentSettingBubbleModel::CreateContentSettingBubbleModel(
            nullptr, page(), ContentSettingsType::SENSORS));
    const auto& bubble_content = content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content.title,
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_TITLE));
    EXPECT_EQ(bubble_content.message,
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_MESSAGE));
    ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(bubble_content.radio_group.radio_items[0],
              l10n_util::GetStringUTF16(IDS_ALLOWED_SENSORS_NO_ACTION));
    EXPECT_EQ(
        bubble_content.radio_group.radio_items[1],
        l10n_util::GetStringFUTF16(IDS_ALLOWED_SENSORS_BLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content.radio_group.default_item, 0);
  }

  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());
  // Clear site-specific exceptions.
  settings_map->ClearSettingsForOneType(ContentSettingsType::SENSORS);

  // Allow by default but block a specific site.
  {
    settings_map->SetDefaultContentSetting(ContentSettingsType::SENSORS,
                                           CONTENT_SETTING_ALLOW);
    settings_map->SetContentSettingDefaultScope(
        web_contents()->GetLastCommittedURL(),
        web_contents()->GetLastCommittedURL(), ContentSettingsType::SENSORS,
        CONTENT_SETTING_BLOCK);
    content_settings->OnContentBlocked(ContentSettingsType::SENSORS);
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        ContentSettingBubbleModel::CreateContentSettingBubbleModel(
            nullptr, page(), ContentSettingsType::SENSORS));
    const auto& bubble_content = content_setting_bubble_model->bubble_content();

    EXPECT_EQ(bubble_content.title,
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_TITLE));
    EXPECT_EQ(bubble_content.message,
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_MESSAGE));
    ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
    EXPECT_EQ(
        bubble_content.radio_group.radio_items[0],
        l10n_util::GetStringFUTF16(IDS_BLOCKED_SENSORS_UNBLOCK,
                                   url_formatter::FormatUrlForSecurityDisplay(
                                       web_contents()->GetLastCommittedURL())));
    EXPECT_EQ(bubble_content.radio_group.radio_items[1],
              l10n_util::GetStringUTF16(IDS_BLOCKED_SENSORS_NO_ACTION));
    EXPECT_EQ(bubble_content.radio_group.default_item, 1);
  }
}

TEST_F(ContentSettingBubbleModelTest, PopupBubbleModelListItems) {
  const GURL url("https://www.example.test/");
  WebContentsTester::For(web_contents())->NavigateAndCommit(url);
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  content_settings->OnContentBlocked(ContentSettingsType::POPUPS);

  ui::UnownedUserDataHost user_data_host;
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetUnownedUserDataHost())
      .WillByDefault(::testing::ReturnRef(user_data_host));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(), &tab);
  blocked_content::PopupBlockerTabHelper popup_blocker_tab_helper(
      tab, web_contents());
  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::POPUPS));
  const auto& list_items =
      content_setting_bubble_model->bubble_content().list_items;
  EXPECT_EQ(0U, list_items.size());

  const BlockedWindowParams params(GURL("about:blank"), std::nullopt,
                                   url::Origin(), nullptr, content::Referrer(),
                                   std::string(),
                                   ui::mojom::WindowOpenDisposition::kNewPopup,
                                   blink::mojom::WindowFeatures(), false, true);
  constexpr size_t kItemCount = 3;
  for (size_t i = 1; i <= kItemCount; i++) {
    NavigateParams navigate_params =
        params.CreateNavigateParams(process(), web_contents());
    EXPECT_FALSE(blocked_content::MaybeBlockPopup(
        web_contents(), &url,
        std::make_unique<ChromePopupNavigationDelegate>(
            std::move(navigate_params)),
        nullptr /*=open_url_params*/, params.features(),
        HostContentSettingsMapFactory::GetForProfile(profile())));
    EXPECT_EQ(i, list_items.size());
  }
}

TEST_F(ContentSettingBubbleModelTest, PopupBubbleModelListItemsSpoofing) {
  const GURL url("https://www.example.test/");
  WebContentsTester::For(web_contents())->NavigateAndCommit(url);
  ui::UnownedUserDataHost user_data_host;
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetUnownedUserDataHost())
      .WillByDefault(::testing::ReturnRef(user_data_host));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(), &tab);
  blocked_content::PopupBlockerTabHelper popup_blocker_tab_helper(
      tab, web_contents());

  // Malicious URL
  GURL spoof_url("http://google.com:VeryLongString@evil.com");

  const BlockedWindowParams params(spoof_url, std::nullopt, url::Origin(),
                                   nullptr, content::Referrer(), std::string(),
                                   ui::mojom::WindowOpenDisposition::kNewPopup,
                                   blink::mojom::WindowFeatures(), false, true);

  NavigateParams navigate_params =
      params.CreateNavigateParams(process(), web_contents());
  blocked_content::MaybeBlockPopup(
      web_contents(), &url,
      std::make_unique<ChromePopupNavigationDelegate>(
          std::move(navigate_params)),
      nullptr, params.features(),
      HostContentSettingsMapFactory::GetForProfile(profile()));

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::POPUPS));

  const auto& list_items =
      content_setting_bubble_model->bubble_content().list_items;
  ASSERT_EQ(1U, list_items.size());

  // Check the title
  std::u16string title = list_items[0].title;
  // It should NOT contain "google.com" if it's formatted correctly for
  // security.
  EXPECT_EQ(std::u16string::npos, title.find(u"google.com"));
  EXPECT_NE(std::u16string::npos, title.find(u"evil.com"));
}

// Regression test for https://crbug.com/593950720: clicking a blocked popup
// item in the bubble may synchronously navigate or close the tab, destroying
// the bubble model during `ShowBlockedPopup()`. Ensure the list item is removed
// beforehand and `this` is not accessed afterwards.
TEST_F(ContentSettingBubbleModelTest,
       PopupBubbleModelOnListItemClickedDestroysModel) {
  class CallbackPopupNavigationDelegate
      : public blocked_content::PopupNavigationDelegate {
   public:
    CallbackPopupNavigationDelegate(GURL url, base::OnceClosure on_navigate)
        : url_(std::move(url)), on_navigate_(std::move(on_navigate)) {}

    content::RenderFrameHost* GetOpener() override { return nullptr; }
    bool GetOriginalUserGesture() override { return false; }
    GURL GetURL() override { return url_; }
    NavigateResult NavigateWithGesture(
        const blink::mojom::WindowFeatures& window_features,
        std::optional<ui::mojom::WindowOpenDisposition> updated_disposition)
        override {
      std::move(on_navigate_).Run();
      return NavigateResult{};
    }
    void OnPopupBlocked(content::WebContents* web_contents,
                        int total_popups_blocked_on_page) override {}

   private:
    GURL url_;
    base::OnceClosure on_navigate_;
  };

  class RecordingOwner : public ContentSettingBubbleModel::Owner {
   public:
    int GetSelectedRadioOption() override { return 0; }
    void OnListItemRemovedAt(int index) override {
      removed_indices_.push_back(index);
    }
    const std::vector<int>& removed_indices() const { return removed_indices_; }

   private:
    std::vector<int> removed_indices_;
  };

  const GURL url("https://www.example.test/");
  WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  ui::UnownedUserDataHost user_data_host;
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetUnownedUserDataHost())
      .WillByDefault(::testing::ReturnRef(user_data_host));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(), &tab);
  blocked_content::PopupBlockerTabHelper popup_blocker_tab_helper(
      tab, web_contents());

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model;
  RecordingOwner owner;
  bool navigated = false;
  popup_blocker_tab_helper.AddBlockedPopup(
      std::make_unique<CallbackPopupNavigationDelegate>(
          GURL("https://popup.example.test/"), base::BindLambdaForTesting([&] {
            navigated = true;
            ASSERT_TRUE(content_setting_bubble_model);
            EXPECT_TRUE(content_setting_bubble_model->bubble_content()
                            .list_items.empty());
            EXPECT_THAT(owner.removed_indices(), testing::ElementsAre(0));
            // Simulate `ShowBlockedPopup()` synchronously closing the bubble
            // and destroying the model.
            content_setting_bubble_model.reset();
          })),
      blink::mojom::WindowFeatures(),
      blocked_content::PopupBlockType::kNoGesture);

  content_setting_bubble_model =
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::POPUPS);
  content_setting_bubble_model->set_owner(&owner);
  ASSERT_EQ(1U,
            content_setting_bubble_model->bubble_content().list_items.size());

  ui::MouseEvent click_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  content_setting_bubble_model->OnListItemClicked(0, click_event);

  EXPECT_TRUE(navigated);
  EXPECT_EQ(nullptr, content_setting_bubble_model);
  EXPECT_THAT(owner.removed_indices(), testing::ElementsAre(0));
}

TEST_F(ContentSettingBubbleModelTest, ValidUrl) {
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));

  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  content_settings->OnContentBlocked(ContentSettingsType::COOKIES);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::COOKIES));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();

  EXPECT_TRUE(bubble_content.is_user_modifiable);
}

TEST_F(ContentSettingBubbleModelTest, InvalidUrl) {
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("about:blank"));

  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  content_settings->OnContentBlocked(ContentSettingsType::COOKIES);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::COOKIES));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();

  EXPECT_FALSE(bubble_content.is_user_modifiable);
}

TEST_F(ContentSettingBubbleModelTest, StorageAccess) {
  base::HistogramTester t;
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  auto* content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());

  net::SchemefulSite site(GURL("https://example.com"));
  auto* map = HostContentSettingsMapFactory::GetForProfile(profile());
  map->SetContentSettingDefaultScope(site.GetURL(), web_contents()->GetURL(),
                                     ContentSettingsType::STORAGE_ACCESS,
                                     CONTENT_SETTING_BLOCK);

  content_settings->OnTwoSitePermissionChanged(
      ContentSettingsType::STORAGE_ACCESS, site, CONTENT_SETTING_BLOCK);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::STORAGE_ACCESS));
  t.ExpectUniqueSample("ContentSettings.Bubble.StorageAccess.Action",
                       ContentSettingBubbleAction::kOpened, 1);
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();

  EXPECT_FALSE(bubble_content.title.empty());
  EXPECT_EQ(0U, bubble_content.radio_group.radio_items.size());
  EXPECT_THAT(bubble_content.site_list,
              UnorderedElementsAre(Pair(site, false)));

  content_setting_bubble_model->OnSiteRowClicked(site, true);
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            map->GetContentSetting(site.GetURL(), web_contents()->GetURL(),
                                   ContentSettingsType::STORAGE_ACCESS));
  t.ExpectTotalCount("ContentSettings.Bubble.StorageAccess.Action", 2);
  t.ExpectBucketCount("ContentSettings.Bubble.StorageAccess.Action",
                      ContentSettingBubbleAction::kPermissionAllowed, 1);
  content_setting_bubble_model->CommitChanges();
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            map->GetContentSetting(site.GetURL(), web_contents()->GetURL(),
                                   ContentSettingsType::STORAGE_ACCESS));
}

TEST_F(ContentSettingBubbleModelTest,
       StorageAccessCommittedWhenNavigatingAway) {
  const GURL page_url("https://not-example.test");
  WebContentsTester::For(web_contents())->NavigateAndCommit(page_url);
  auto* content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());

  net::SchemefulSite site(GURL("https://example.com"));
  auto* map = HostContentSettingsMapFactory::GetForProfile(profile());
  map->SetContentSettingDefaultScope(site.GetURL(), page_url,
                                     ContentSettingsType::STORAGE_ACCESS,
                                     CONTENT_SETTING_BLOCK);

  content_settings->OnTwoSitePermissionChanged(
      ContentSettingsType::STORAGE_ACCESS, site, CONTENT_SETTING_BLOCK);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::STORAGE_ACCESS));
  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model->bubble_content();

  EXPECT_EQ(bubble_content.subtitle,
            url_formatter::FormatUrlForSecurityDisplay(
                page_url, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC));
  EXPECT_EQ(0U, bubble_content.radio_group.radio_items.size());
  EXPECT_THAT(bubble_content.site_list,
              UnorderedElementsAre(Pair(site, false)));

  content_setting_bubble_model->OnSiteRowClicked(site, true);
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            map->GetContentSetting(site.GetURL(), page_url,
                                   ContentSettingsType::STORAGE_ACCESS));
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://another-example.test"));
  // Simulate a CommitChanges call, which in the real implementation is called
  // during the widget's WindowClosing as a result of PrimaryPageChanged().
  content_setting_bubble_model->CommitChanges();
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            map->GetContentSetting(site.GetURL(), page_url,
                                   ContentSettingsType::STORAGE_ACCESS));
}

#if BUILDFLAG(ENABLE_SMART_CARD)
TEST_F(ContentSettingBubbleModelTest, SmartCard) {
  const GURL page_url("https://toplevel.example/");
  NavigateAndCommit(page_url);
  auto* content_settings = PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame());
  content_settings->OnDeviceUsed(ContentSettingsType::SMART_CARD_GUARD);

  ContentSettingSimpleBubbleModel content_setting_bubble_model(
      nullptr, page(), ContentSettingsType::SMART_CARD_GUARD);

  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model.bubble_content();
  EXPECT_EQ(bubble_content.title,
            l10n_util::GetStringUTF16(IDS_ACCESSED_SMART_CARD_READER_TITLE));
  EXPECT_TRUE(bubble_content.radio_group.radio_items.empty());
  EXPECT_TRUE(bubble_content.list_items.empty());
  EXPECT_TRUE(bubble_content.site_list.empty());
  EXPECT_TRUE(bubble_content.custom_link.empty());
  EXPECT_FALSE(bubble_content.custom_link_enabled);
  EXPECT_EQ(bubble_content.manage_text, l10n_util::GetStringUTF16(IDS_MANAGE));
  EXPECT_EQ(bubble_content.message,
            l10n_util::GetStringUTF16(IDS_ACCESSED_SMART_CARD_READER_BODY));
}
#endif

#if BUILDFLAG(IS_WIN)
TEST_F(ContentSettingBubbleModelTest, ProtectedMediaIdentifier_Allowed) {
  // Arrange
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());
  settings_map->SetDefaultContentSetting(
      ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER, CONTENT_SETTING_ALLOW);

  // Act
  content_settings->OnContentAllowed(
      ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER));
  const auto& bubble_content = content_setting_bubble_model->bubble_content();

  // Assert
  EXPECT_EQ(bubble_content.title,
            l10n_util::GetStringUTF16(
                IDS_ALLOWED_PROTECTED_CONTENT_IDENTIFIERS_TITLE));
  EXPECT_EQ(bubble_content.message,
            l10n_util::GetStringUTF16(
                IDS_ALLOWED_PROTECTED_CONTENT_IDENTIFIERS_MESSAGE));
  ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
  EXPECT_EQ(bubble_content.radio_group.radio_items[0],
            l10n_util::GetStringUTF16(
                IDS_ALLOWED_PROTECTED_CONTENT_IDENTIFIERS_NO_ACTION));
  EXPECT_EQ(bubble_content.radio_group.radio_items[1],
            l10n_util::GetStringFUTF16(
                IDS_ALLOWED_PROTECTED_CONTENT_IDENTIFIERS_BLOCK,
                url_formatter::FormatUrlForSecurityDisplay(
                    web_contents()->GetLastCommittedURL())));
  EXPECT_EQ(bubble_content.radio_group.default_item, 0);
}

TEST_F(ContentSettingBubbleModelTest, ProtectedMediaIdentifier_Blocked) {
  // Arrange
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());
  settings_map->SetDefaultContentSetting(
      ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER, CONTENT_SETTING_ALLOW);

  // Act
  content_settings->OnContentBlocked(
      ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER);

  std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
      ContentSettingBubbleModel::CreateContentSettingBubbleModel(
          nullptr, page(), ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER));
  const auto& bubble_content = content_setting_bubble_model->bubble_content();

  // Assert
  EXPECT_EQ(bubble_content.title,
            l10n_util::GetStringUTF16(
                IDS_BLOCKED_PROTECTED_CONTENT_IDENTIFIERS_TITLE));
  EXPECT_EQ(bubble_content.message,
            l10n_util::GetStringUTF16(
                IDS_BLOCKED_PROTECTED_CONTENT_IDENTIFIERS_MESSAGE));
  ASSERT_EQ(bubble_content.radio_group.radio_items.size(), 2U);
  EXPECT_EQ(bubble_content.radio_group.radio_items[0],
            l10n_util::GetStringFUTF16(
                IDS_BLOCKED_PROTECTED_CONTENT_IDENTIFIERS_UNBLOCK,
                url_formatter::FormatUrlForSecurityDisplay(
                    web_contents()->GetLastCommittedURL())));
  EXPECT_EQ(bubble_content.radio_group.radio_items[1],
            l10n_util::GetStringUTF16(
                IDS_BLOCKED_PROTECTED_CONTENT_IDENTIFIERS_NO_ACTION));
  EXPECT_EQ(bubble_content.radio_group.default_item, 0);
}
#endif  // BUILDFLAG(IS_WIN)

// Test suite for verifying that permissions granted through Omnibox
// bubbles are correctly marked as eligible for Safety Hub auto-revocation
// when the kSafetyHubUnusedPermissionRevocationForAllSurfaces flag is enabled.
//
// Only permissions of certain `ContentSettingType` are eligible. They are
// marked as such upon grant by initializing the `last_visited` timestamp from
// a default null value to the (coarsened) current time. Once initialized, the
// timestamp is updated on each navigation to the origin for which the
// permission was granted. Then permissions with a `last_visited` timestamp
// older than a certain threshold are eventually auto-revoked by Safety Hub.
class ContentSettingBubbleModelUnusedPermissionRevocationForAllSurfacesTest
    : public ContentSettingBubbleModelTest {
 public:
  ContentSettingBubbleModelUnusedPermissionRevocationForAllSurfacesTest() {
    scoped_feature_list_.InitAndEnableFeature(
        permissions::features::
            kSafetyHubUnusedPermissionRevocationForAllSurfaces);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ContentSettingBubbleModelUnusedPermissionRevocationForAllSurfacesTest,
       MediastreamMicAndCamera_LastVisited) {
  // Required to break dependency on BrowserMainLoop.
  MediaCaptureDevicesDispatcher::GetInstance()
      ->DisableDeviceEnumerationForTesting();

  // Navigate to the example origin.
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  GURL url = web_contents()->GetLastCommittedURL();

  // Block both MIC and CAMERA for the site.
  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());
  hcsm->SetContentSettingDefaultScope(
      url, GURL(), ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_BLOCK);
  hcsm->SetContentSettingDefaultScope(url, GURL(),
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_BLOCK);

  // Simulate the site's attempt to access the blocked MIC and CAMERA.
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  PageSpecificContentSettings::MicrophoneCameraState microphone_camera_state{
      PageSpecificContentSettings::kMicrophoneAccessed,
      PageSpecificContentSettings::kCameraAccessed,
      PageSpecificContentSettings::kMicrophoneBlocked,
      PageSpecificContentSettings::kCameraBlocked,
  };
  content_settings->OnMediaStreamPermissionSet(url, microphone_camera_state);

  {
    // Simulate the user choosing the "Allow" radio button and clicking "Done".
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        new ContentSettingMediaStreamBubbleModel(nullptr, page()));
    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 1);
    owner->SetSelectedRadioOptionAndCommit(0);
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              hcsm->GetContentSetting(url, url,
                                      ContentSettingsType::MEDIASTREAM_MIC));
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              hcsm->GetContentSetting(url, url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));

    // Verify that `last_visited` was recorded and lies within the past 7 days.
    //
    // The `last_visited` is coarsed by `GetCoarseVisitedTime` [1] due to
    // privacy. It rounds given timestamp down to the nearest multiple of 7 in
    // the past. [1]
    // components/content_settings/core/browser/content_settings_utils.cc
    base::Time now = base::Time::Now();
    content_settings::SettingInfo info_mic;
    hcsm->GetWebsiteSetting(url, url, ContentSettingsType::MEDIASTREAM_MIC,
                            &info_mic);
    EXPECT_GE(info_mic.metadata.last_visited(), now - base::Days(7));
    EXPECT_LE(info_mic.metadata.last_visited(), now);
    content_settings::SettingInfo info_camera;
    hcsm->GetWebsiteSetting(url, url, ContentSettingsType::MEDIASTREAM_CAMERA,
                            &info_camera);
    EXPECT_GE(info_camera.metadata.last_visited(), now - base::Days(7));
    EXPECT_LE(info_camera.metadata.last_visited(), now);
  }
  {
    // Simulate the user choosing the "Block" radio button and clicking "Done".
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model(
        new ContentSettingMediaStreamBubbleModel(nullptr, page()));
    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 0);
    owner->SetSelectedRadioOptionAndCommit(1);
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              hcsm->GetContentSetting(url, url,
                                      ContentSettingsType::MEDIASTREAM_MIC));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              hcsm->GetContentSetting(url, url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));

    // Verify that `last_visited` is not recorded unless the value is ALLOW.
    content_settings::SettingInfo info_mic;
    hcsm->GetWebsiteSetting(url, url, ContentSettingsType::MEDIASTREAM_MIC,
                            &info_mic);
    EXPECT_EQ(base::Time(), info_mic.metadata.last_visited());
    content_settings::SettingInfo info_camera;
    hcsm->GetWebsiteSetting(url, url, ContentSettingsType::MEDIASTREAM_CAMERA,
                            &info_camera);
    EXPECT_EQ(base::Time(), info_camera.metadata.last_visited());
  }
}

TEST_F(ContentSettingBubbleModelUnusedPermissionRevocationForAllSurfacesTest,
       AutomaticDownloads_LastVisited) {
  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());

  // Navigate to the example origin.
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  GURL url = web_contents()->GetLastCommittedURL();

  // Put the download bubble to a Blocked state by simulating multiple downloads
  // that lead to a temporary block.
  DownloadRequestLimiter* limiter =
      g_browser_process->download_request_limiter();
  DownloadRequestLimiter::TabDownloadState* tab_download_state =
      limiter->GetOrCreateDownloadState(web_contents());
  tab_download_state->set_download_seen();
  tab_download_state->SetDownloadStatusAndNotify(
      url::Origin::Create(url), DownloadRequestLimiter::DOWNLOADS_NOT_ALLOWED);
  EXPECT_EQ(limiter->GetDownloadUiStatus(web_contents()),
            DownloadRequestLimiter::DOWNLOAD_UI_BLOCKED);

  {
    // Simulate the user choosing the "Allow" radio button and clicking "Done".
    auto content_setting_bubble_model =
        std::make_unique<ContentSettingDownloadsBubbleModel>(nullptr, page());
    auto owner =
        FakeOwner::Create(*content_setting_bubble_model, /*default_index=*/1);
    owner->SetSelectedRadioOptionAndCommit(0);
    EXPECT_EQ(hcsm->GetContentSetting(url, url,
                                      ContentSettingsType::AUTOMATIC_DOWNLOADS),
              CONTENT_SETTING_ALLOW);

    // Verify that `last_visited` was recorded and lies within the past 7 days.
    //
    // The `last_visited` is coarsed by `GetCoarseVisitedTime` [1] due to
    // privacy. It rounds given timestamp down to the nearest multiple of 7 in
    // the past. [1]
    // components/content_settings/core/browser/content_settings_utils.cc
    base::Time now = base::Time::Now();
    content_settings::SettingInfo info;
    hcsm->GetWebsiteSetting(url, url, ContentSettingsType::AUTOMATIC_DOWNLOADS,
                            &info);
    EXPECT_GE(info.metadata.last_visited(), now - base::Days(7));
    EXPECT_LE(info.metadata.last_visited(), now);
  }
  {
    // Simulate the user choosing the "Block" radio button and clicking "Done".
    auto content_setting_bubble_model =
        std::make_unique<ContentSettingDownloadsBubbleModel>(nullptr, page());
    auto owner =
        FakeOwner::Create(*content_setting_bubble_model, /*default_index=*/0);
    owner->SetSelectedRadioOptionAndCommit(1);

    // Verify that `last_visited` is not recorded unless the value is ALLOW.
    content_settings::SettingInfo info;
    hcsm->GetWebsiteSetting(url, url, ContentSettingsType::AUTOMATIC_DOWNLOADS,
                            &info);
    EXPECT_EQ(base::Time(), info.metadata.last_visited());
  }
}

TEST_F(ContentSettingBubbleModelUnusedPermissionRevocationForAllSurfacesTest,
       Geolocation_LastVisited) {
  // Required for a system permission check in ChromeOS.
  system_permission_settings::MockPlatformHandle mock_platform_handle;
  system_permission_settings::SetInstanceForTesting(&mock_platform_handle);
  ON_CALL(mock_platform_handle, IsAllowed(ContentSettingsType::GEOLOCATION))
      .WillByDefault(testing::Return(true));

  // Navigate to the example origin.
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  GURL url = web_contents()->GetLastCommittedURL();

  // Block geolocation for the site.
  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());
  hcsm->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::GEOLOCATION, CONTENT_SETTING_BLOCK);
  PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame())
      ->OnContentBlocked(ContentSettingsType::GEOLOCATION);

  {
    // Simulate the user choosing the "Allow" radio button and clicking "Done".
    auto content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 0);
    owner->SetSelectedRadioOptionAndCommit(0);

    // Verify that `last_visited` was recorded and lies within the past 7 days.
    //
    // The `last_visited` is coarsed by `GetCoarseVisitedTime` [1] due to
    // privacy. It rounds given timestamp down to the nearest multiple of 7 in
    // the past. [1]
    // components/content_settings/core/browser/content_settings_utils.cc
    base::Time now = base::Time::Now();
    content_settings::SettingInfo info;
    hcsm->GetWebsiteSetting(url, url, ContentSettingsType::GEOLOCATION, &info);
    EXPECT_GE(info.metadata.last_visited(), now - base::Days(7));
    EXPECT_LE(info.metadata.last_visited(), now);
  }
  {
    // Simulate the user choosing the "Block" radio button and clicking "Done".
    auto content_setting_bubble_model =
        std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
    std::unique_ptr<FakeOwner> owner =
        FakeOwner::Create(*content_setting_bubble_model, 0);
    owner->SetSelectedRadioOptionAndCommit(1);

    // Verify that `last_visited` is not recorded unless the value is ALLOW.
    content_settings::SettingInfo info;
    hcsm->GetWebsiteSetting(url, url, ContentSettingsType::GEOLOCATION, &info);
    EXPECT_EQ(base::Time(), info.metadata.last_visited());
  }
}

TEST_F(ContentSettingBubbleModelUnusedPermissionRevocationForAllSurfacesTest,
       LastVisitedNotTracked_WrongType) {
  // Navigate to the example origin.
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  GURL url = web_contents()->GetLastCommittedURL();

  // Block JavaScript for the site.
  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());
  hcsm->SetContentSettingDefaultScope(url, url, ContentSettingsType::JAVASCRIPT,
                                      CONTENT_SETTING_BLOCK);
  PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame())
      ->OnContentBlocked(ContentSettingsType::JAVASCRIPT);
  EXPECT_EQ(hcsm->GetContentSetting(url, url, ContentSettingsType::JAVASCRIPT),
            CONTENT_SETTING_BLOCK);

  // Assert bubble is in the Blocked state (index 1) and simulate the user
  // choosing Allow radio button (index 0) and clicking Done.
  auto bubble_model = std::make_unique<ContentSettingSingleRadioGroup>(
      nullptr, page(), ContentSettingsType::JAVASCRIPT);
  EXPECT_EQ(bubble_model->bubble_content().radio_group.default_item, 1);
  auto owner = FakeOwner::Create(*bubble_model, /*default_index=*/1);
  owner->SetSelectedRadioOptionAndCommit(0);
  EXPECT_EQ(hcsm->GetContentSetting(url, url, ContentSettingsType::JAVASCRIPT),
            CONTENT_SETTING_ALLOW);

  // Verify that `last_visited` is not recorded for ineligible types
  // (e.g. JAVASCRIPT).
  content_settings::SettingInfo info;
  hcsm->GetWebsiteSetting(url, url, ContentSettingsType::JAVASCRIPT, &info);
  EXPECT_EQ(base::Time(), info.metadata.last_visited());
}

TEST_F(ContentSettingBubbleModelUnusedPermissionRevocationForAllSurfacesTest,
       LastVisitedNotTracked_FeatureOff) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndDisableFeature(
      permissions::features::
          kSafetyHubUnusedPermissionRevocationForAllSurfaces);

  // Required for a system permission check in ChromeOS.
  system_permission_settings::MockPlatformHandle mock_platform_handle;
  system_permission_settings::SetInstanceForTesting(&mock_platform_handle);
  ON_CALL(mock_platform_handle, IsAllowed(ContentSettingsType::GEOLOCATION))
      .WillByDefault(testing::Return(true));

  // Navigate to the example origin.
  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  GURL url = web_contents()->GetLastCommittedURL();

  // Block geolocation for the site.
  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());
  hcsm->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::GEOLOCATION, CONTENT_SETTING_BLOCK);
  PageSpecificContentSettings::GetForFrame(
      web_contents()->GetPrimaryMainFrame())
      ->OnContentBlocked(ContentSettingsType::GEOLOCATION);

  // Simulate the user choosing the "Allow" radio button and clicking "Done".
  auto content_setting_bubble_model =
      std::make_unique<ContentSettingGeolocationBubbleModel>(nullptr, page());
  std::unique_ptr<FakeOwner> owner =
      FakeOwner::Create(*content_setting_bubble_model, 0);
  owner->SetSelectedRadioOptionAndCommit(0);

  // Verify that `last_visited` is not recorded when the feature is off.
  content_settings::SettingInfo info;
  hcsm->GetWebsiteSetting(url, url, ContentSettingsType::GEOLOCATION, &info);
  EXPECT_EQ(base::Time(), info.metadata.last_visited());
}

#if BUILDFLAG(IS_MAC)
TEST_F(ContentSettingBubbleModelTest, NotificationsBubbleModel_DontAllow) {
  const GURL url("https://www.example.com/");
  WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  HostContentSettingsMap* hcsm =
      HostContentSettingsMapFactory::GetForProfile(profile());
  hcsm->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::NOTIFICATIONS, CONTENT_SETTING_ALLOW);

  base::UserActionTester user_action_tester;
  {
    ContentSettingNotificationsBubbleModel bubble_model(nullptr, page());
    EXPECT_EQ(1, user_action_tester.GetActionCount(
                     "ContentSettings.NotificationsDialog.Shown"));
    const auto& content = bubble_model.bubble_content();
    EXPECT_EQ(content.title,
              l10n_util::GetStringUTF16(IDS_NOTIFICATIONS_TURNED_OFF_IN_MACOS));
    EXPECT_EQ(content.done_button_text,
              l10n_util::GetStringUTF16(IDS_OPEN_SETTINGS_LINK));
    EXPECT_EQ(content.cancel_button_text,
              l10n_util::GetStringUTF16(IDS_PERMISSION_DONT_ALLOW));

    bubble_model.OnCancelButtonClicked();
    EXPECT_EQ(1, user_action_tester.GetActionCount(
                     "ContentSettings.NotificationsDialog.DontAllowClicked"));
    EXPECT_EQ(
        CONTENT_SETTING_BLOCK,
        hcsm->GetContentSetting(url, url, ContentSettingsType::NOTIFICATIONS));
  }
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContentSettings.NotificationsDialog.Closed"));
}

TEST_F(ContentSettingBubbleModelTest,
       NotificationsBubbleModel_OpenSystemSettings) {
  const GURL url("https://www.example.com/");
  WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  system_permission_settings::MockPlatformHandle mock_platform_handle;
  system_permission_settings::SetInstanceForTesting(&mock_platform_handle);

  EXPECT_CALL(
      mock_platform_handle,
      OpenSystemSettings(web_contents(), ContentSettingsType::NOTIFICATIONS));

  base::UserActionTester user_action_tester;
  {
    ContentSettingNotificationsBubbleModel bubble_model(nullptr, page());
    bubble_model.OnDoneButtonClicked();
    EXPECT_EQ(
        1,
        user_action_tester.GetActionCount(
            "ContentSettings.NotificationsDialog.OpenSystemSettingsClicked"));
  }

  system_permission_settings::SetInstanceForTesting(nullptr);
}

TEST_F(ContentSettingBubbleModelTest,
       NotificationsBubbleModel_SystemPermissionNotDetermined) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAppShimNotificationAttribution);

  AppShimRegistry::Get()->SetPrefServiceAndUserDataDirForTesting(
      TestingBrowserProcess::GetGlobal()->local_state(),
      profile()->GetPath().DirName());

  tabs::MockTabInterface mock_tab;
  MockBrowserWindowInterface mock_browser_window;
  ON_CALL(mock_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile()));

  web_app::test::AwaitStartWebAppProviderAndSubsystems(profile());

  const GURL app_url("https://www.example.com/");
  WebContentsTester::For(web_contents())->NavigateAndCommit(app_url);

  const webapps::AppId app_id =
      web_app::test::InstallDummyWebApp(profile(), "Web App Title", app_url);
  AppShimRegistry::Get()->OnAppInstalledForProfile(app_id,
                                                   profile()->GetPath());
  web_app::WebAppTabHelper::Create(&mock_tab, web_contents());
  web_app::WebAppTabHelper::FromWebContents(web_contents())->SetAppId(app_id);

  system_permission_settings::MockPlatformHandle mock_platform_handle;
  system_permission_settings::SetInstanceForTesting(&mock_platform_handle);

  // When Chrome permission is already allowed while system permission is
  // kNotDetermined, the bubble shows the turned-off-in-macOS text with an
  // "Allow" button.
  base::UserActionTester user_action_tester;
  EXPECT_CALL(mock_platform_handle, OpenSystemSettings).Times(0);
  ContentSettingNotificationsBubbleModel bubble_model(nullptr, page());
  const auto& content = bubble_model.bubble_content();
  EXPECT_EQ(content.title,
            l10n_util::GetStringUTF16(IDS_NOTIFICATIONS_TURNED_OFF_IN_MACOS));
  EXPECT_EQ(content.done_button_text,
            l10n_util::GetStringUTF16(IDS_PERMISSION_ALLOW));
  EXPECT_EQ(content.cancel_button_text,
            l10n_util::GetStringUTF16(IDS_PERMISSION_DONT_ALLOW));
  // Even if the system permission status updates in AppShimRegistry while the
  // bubble is open, clicking the "Allow" button should still follow the
  // "Allow" action rather than opening System Settings.
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kGranted);
  bubble_model.OnDoneButtonClicked();
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "ContentSettings.NotificationsDialog.AllowClicked"));
  EXPECT_EQ(
      0, user_action_tester.GetActionCount(
             "ContentSettings.NotificationsDialog.OpenSystemSettingsClicked"));

  system_permission_settings::SetInstanceForTesting(nullptr);
  AppShimRegistry::Get()->SetPrefServiceAndUserDataDirForTesting(
      nullptr, base::FilePath());
}

TEST_F(ContentSettingBubbleModelTest,
       NotificationsBubbleModel_SystemPermissionImplicitlyDenied) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAppShimNotificationAttribution);

  AppShimRegistry::Get()->SetPrefServiceAndUserDataDirForTesting(
      TestingBrowserProcess::GetGlobal()->local_state(),
      profile()->GetPath().DirName());

  tabs::MockTabInterface mock_tab;
  MockBrowserWindowInterface mock_browser_window;
  ON_CALL(mock_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser_window));
  ON_CALL(mock_browser_window, GetProfile())
      .WillByDefault(testing::Return(profile()));

  web_app::test::AwaitStartWebAppProviderAndSubsystems(profile());

  const GURL app_url("https://www.example.com/");
  WebContentsTester::For(web_contents())->NavigateAndCommit(app_url);

  const webapps::AppId app_id =
      web_app::test::InstallDummyWebApp(profile(), "Web App Title", app_url);
  AppShimRegistry::Get()->OnAppInstalledForProfile(app_id,
                                                   profile()->GetPath());
  web_app::WebAppTabHelper::Create(&mock_tab, web_contents());
  web_app::WebAppTabHelper::FromWebContents(web_contents())->SetAppId(app_id);

  system_permission_settings::MockPlatformHandle mock_platform_handle;
  system_permission_settings::SetInstanceForTesting(&mock_platform_handle);

  // When system permission is kImplicitlyDenied, the bubble shows the
  // turned-off-in-macOS text with an "Open System Settings" button.
  AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
      app_id, AppShimRegistry::NotificationPermissionStatus::kImplicitlyDenied);
  base::UserActionTester user_action_tester;
  EXPECT_CALL(
      mock_platform_handle,
      OpenSystemSettings(web_contents(), ContentSettingsType::NOTIFICATIONS));
  ContentSettingNotificationsBubbleModel bubble_model(nullptr, page());
  const auto& content = bubble_model.bubble_content();
  EXPECT_EQ(content.title,
            l10n_util::GetStringUTF16(IDS_NOTIFICATIONS_TURNED_OFF_IN_MACOS));
  EXPECT_EQ(content.done_button_text,
            l10n_util::GetStringUTF16(IDS_OPEN_SETTINGS_LINK));
  bubble_model.OnDoneButtonClicked();
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "ContentSettings.NotificationsDialog.AllowClicked"));
  EXPECT_EQ(
      1, user_action_tester.GetActionCount(
             "ContentSettings.NotificationsDialog.OpenSystemSettingsClicked"));

  system_permission_settings::SetInstanceForTesting(nullptr);
  AppShimRegistry::Get()->SetPrefServiceAndUserDataDirForTesting(
      nullptr, base::FilePath());
}

TEST_F(ContentSettingBubbleModelTest,
       NotificationsBubbleModel_ManagedByPolicy) {
  const GURL url("https://www.example.com/");
  WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  profile()->GetTestingPrefService()->SetManagedPref(
      prefs::kManagedDefaultNotificationsSetting,
      base::Value(CONTENT_SETTING_ALLOW));

  ContentSettingNotificationsBubbleModel bubble_model(nullptr, page());
  const auto& content = bubble_model.bubble_content();
  EXPECT_TRUE(content.is_user_modifiable);
  EXPECT_EQ(content.done_button_text,
            l10n_util::GetStringUTF16(IDS_OPEN_SETTINGS_LINK));
  EXPECT_TRUE(content.cancel_button_text.empty());
}

TEST_F(ContentSettingBubbleModelTest, MediastreamPartialSystemPermissionDenied) {
  MediaCaptureDevicesDispatcher::GetInstance()
      ->DisableDeviceEnumerationForTesting();

  WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://www.example.com"));
  PageSpecificContentSettings* content_settings =
      PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  content_settings->OnMediaStreamPermissionSet(
      GURL("https://www.example.com"),
      {PageSpecificContentSettings::kMicrophoneAccessed,
       PageSpecificContentSettings::kCameraAccessed});

  // Both camera and microphone denied on macOS.
  {
    system_media_permissions_.SetCameraStatus(/*denied=*/true);
    system_media_permissions_.SetMicStatus(/*denied=*/true);
    ContentSettingMediaStreamBubbleModel model(nullptr, page());
    const ContentSettingBubbleModel::BubbleContent& content =
        model.bubble_content();
    EXPECT_EQ(content.title,
              l10n_util::GetStringUTF16(IDS_CAMERA_MIC_TURNED_OFF_IN_MACOS));
    ASSERT_EQ(content.list_items.size(), 2U);
    EXPECT_EQ(content.list_items[0].title,
              l10n_util::GetStringUTF16(IDS_CAMERA));
    EXPECT_EQ(content.list_items[0].description,
              l10n_util::GetStringUTF16(IDS_TURNED_OFF));
    EXPECT_EQ(content.list_items[1].title, l10n_util::GetStringUTF16(IDS_MIC));
    EXPECT_EQ(content.list_items[1].description,
              l10n_util::GetStringUTF16(IDS_TURNED_OFF));
  }

  // Only camera denied on macOS (microphone allowed).
  {
    system_media_permissions_.SetCameraStatus(/*denied=*/true);
    system_media_permissions_.SetMicStatus(/*denied=*/false);
    ContentSettingMediaStreamBubbleModel model(nullptr, page());
    const ContentSettingBubbleModel::BubbleContent& content =
        model.bubble_content();
    EXPECT_EQ(content.title,
              l10n_util::GetStringUTF16(IDS_CAMERA_TURNED_OFF_IN_MACOS));
    ASSERT_EQ(content.list_items.size(), 1U);
    EXPECT_EQ(content.list_items[0].title,
              l10n_util::GetStringUTF16(IDS_CAMERA));
    EXPECT_EQ(content.list_items[0].description,
              l10n_util::GetStringUTF16(IDS_TURNED_OFF));
  }

  // Only microphone denied on macOS (camera allowed).
  {
    system_media_permissions_.SetCameraStatus(/*denied=*/false);
    system_media_permissions_.SetMicStatus(/*denied=*/true);
    ContentSettingMediaStreamBubbleModel model(nullptr, page());
    const ContentSettingBubbleModel::BubbleContent& content =
        model.bubble_content();
    EXPECT_EQ(content.title,
              l10n_util::GetStringUTF16(IDS_MIC_TURNED_OFF_IN_MACOS));
    ASSERT_EQ(content.list_items.size(), 1U);
    EXPECT_EQ(content.list_items[0].title, l10n_util::GetStringUTF16(IDS_MIC));
    EXPECT_EQ(content.list_items[0].description,
              l10n_util::GetStringUTF16(IDS_TURNED_OFF));
  }
}
#endif  // BUILDFLAG(IS_MAC)
