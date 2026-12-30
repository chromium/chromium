// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"

#include <memory>

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/pref_names.h"
#include "components/contextual_tasks/public/features.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/color/color_provider_key.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "url/gurl.h"

namespace contextual_tasks {
namespace {

using ::testing::NiceMock;
using ::testing::Return;

class FixedColorModeDelegate
    : public ui::WindowAndroid::ColorProviderKeyDelegate {
 public:
  explicit FixedColorModeDelegate(ui::ColorProviderKey::ColorMode color_mode)
      : color_mode_(color_mode) {}

  ui::ColorProviderKey CustomizeColorProviderKey(
      ui::ColorProviderKey base_key) const override {
    base_key.color_mode = color_mode_;
    return base_key;
  }

 private:
  const ui::ColorProviderKey::ColorMode color_mode_;
};

class ContextualTasksUtilsAndroidTest : public testing::Test {
 public:
  void SetUp() override { profile_ = std::make_unique<TestingProfile>(); }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(ContextualTasksUtilsAndroidTest,
       ShouldUseDarkModeForProfile_ReturnsFalseForNull) {
  EXPECT_FALSE(ShouldUseDarkModeForProfile(nullptr));
}

TEST_F(ContextualTasksUtilsAndroidTest,
       ShouldUseDarkModeForProfile_FollowsNativeTheme) {
  ui::MockOsSettingsProvider os_settings_provider;

  os_settings_provider.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  EXPECT_FALSE(ShouldUseDarkModeForProfile(profile_.get()));

  os_settings_provider.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  EXPECT_TRUE(ShouldUseDarkModeForProfile(profile_.get()));
}

TEST_F(ContextualTasksUtilsAndroidTest,
       ShouldUseDarkModeForProfile_ReturnsTrueForIncognito) {
  ui::MockOsSettingsProvider os_settings_provider;
  os_settings_provider.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);

  Profile* incognito_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_TRUE(ShouldUseDarkModeForProfile(incognito_profile));
}

TEST_F(ContextualTasksUtilsAndroidTest,
       ShouldUseDarkModeForWebContents_FallsBackToProfileWhenUnattached) {
  ui::MockOsSettingsProvider os_settings_provider;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);

  os_settings_provider.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  EXPECT_FALSE(ShouldUseDarkModeForWebContents(web_contents.get()));
  EXPECT_TRUE(ShouldUseDarkMode(web_contents.get(),
                                GURL("https://www.google.com/search?cs=1")));

  os_settings_provider.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  EXPECT_TRUE(ShouldUseDarkModeForWebContents(web_contents.get()));
  EXPECT_FALSE(ShouldUseDarkMode(web_contents.get(),
                                 GURL("https://www.google.com/search?cs=0")));
}

TEST_F(ContextualTasksUtilsAndroidTest,
       ShouldUseDarkModeForWebContents_PrefersAttachedWindowColorMode) {
  ui::MockOsSettingsProvider os_settings_provider;
  auto window = ui::WindowAndroid::CreateForTesting();
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  window->get()->AddChild(web_contents->GetNativeView());
  web_contents->SetColorProviderSource(window->get());
  ASSERT_EQ(web_contents->GetTopLevelNativeWindow(), window->get());

  // Light profile, dark window -> dark.
  os_settings_provider.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  window->get()->SetColorProviderKeyDelegate(
      std::make_unique<FixedColorModeDelegate>(
          ui::ColorProviderKey::ColorMode::kDark));
  EXPECT_TRUE(ShouldUseDarkModeForWebContents(web_contents.get()));

  // Dark profile, light window -> light.
  os_settings_provider.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  window->get()->SetColorProviderKeyDelegate(
      std::make_unique<FixedColorModeDelegate>(
          ui::ColorProviderKey::ColorMode::kLight));
  EXPECT_FALSE(ShouldUseDarkModeForWebContents(web_contents.get()));

  web_contents->SetColorProviderSource(nullptr);
  web_contents->GetNativeView()->RemoveFromParent();
}

TEST_F(ContextualTasksUtilsAndroidTest,
       ShouldUseDarkModeForWebContents_UsesHostWindowBeforeAttach) {
  ui::MockOsSettingsProvider os_settings_provider;
  auto window = ui::WindowAndroid::CreateForTesting();
  NiceMock<ui::MockBaseWindow> base_window;
  ON_CALL(base_window, GetNativeWindow()).WillByDefault(Return(window->get()));
  NiceMock<MockBrowserWindowInterface> browser_window;
  ON_CALL(browser_window, GetWindow()).WillByDefault(Return(&base_window));

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  webui::SetBrowserWindowInterface(web_contents.get(), &browser_window);
  ASSERT_EQ(web_contents->GetTopLevelNativeWindow(), nullptr);

  // Light profile, dark host window -> dark.
  os_settings_provider.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  window->get()->SetColorProviderKeyDelegate(
      std::make_unique<FixedColorModeDelegate>(
          ui::ColorProviderKey::ColorMode::kDark));
  EXPECT_TRUE(ShouldUseDarkModeForWebContents(web_contents.get()));

  // Dark profile, light host window -> light.
  os_settings_provider.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  window->get()->SetColorProviderKeyDelegate(
      std::make_unique<FixedColorModeDelegate>(
          ui::ColorProviderKey::ColorMode::kLight));
  EXPECT_FALSE(ShouldUseDarkModeForWebContents(web_contents.get()));

  webui::SetBrowserWindowInterface(web_contents.get(), nullptr);
}

TEST_F(ContextualTasksUtilsAndroidTest,
       GetSearchHandshakeMessageProto_OmitsLensCapabilities) {
  using HandshakePing = lens::ClientToSearchMessage::HandshakePing;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kContextualTasksForceEntryPointEligibility},
      /*disabled_features=*/{kContextualTasksRearchitecture});

  // Regular profile with tab sharing enabled includes only `TABS`.
  lens::ClientToSearchMessage regular_msg =
      GetSearchHandshakeMessageProto(profile_.get());
  ASSERT_TRUE(regular_msg.has_handshake_ping());
  EXPECT_THAT(regular_msg.handshake_ping().capabilities(),
              testing::ElementsAre(HandshakePing::TABS));

  // Incognito (OTR) profile omits `TABS` when rearchitecture is disabled.
  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);
  lens::ClientToSearchMessage otr_msg =
      GetSearchHandshakeMessageProto(otr_profile);
  ASSERT_TRUE(otr_msg.has_handshake_ping());
  EXPECT_THAT(otr_msg.handshake_ping().capabilities(), testing::IsEmpty());
  EXPECT_GT(otr_msg.ByteSizeLong(), 0u);

  // Incognito (OTR) profile includes only `TABS` when rearchitecture is
  // enabled.
  {
    base::test::ScopedFeatureList rearch_feature_list;
    rearch_feature_list.InitAndEnableFeature(kContextualTasksRearchitecture);
    lens::ClientToSearchMessage otr_rearch_msg =
        GetSearchHandshakeMessageProto(otr_profile);
    ASSERT_TRUE(otr_rearch_msg.has_handshake_ping());
    EXPECT_THAT(otr_rearch_msg.handshake_ping().capabilities(),
                testing::ElementsAre(HandshakePing::TABS));
  }

  // Null profile omits both `TABS` and Lens capabilities.
  lens::ClientToSearchMessage null_msg =
      GetSearchHandshakeMessageProto(nullptr);
  ASSERT_TRUE(null_msg.has_handshake_ping());
  EXPECT_THAT(null_msg.handshake_ping().capabilities(), testing::IsEmpty());
  EXPECT_GT(null_msg.ByteSizeLong(), 0u);

  // Disabling context sharing via pref omits both `TABS` and Lens capabilities.
  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));
  lens::ClientToSearchMessage disabled_pref_msg =
      GetSearchHandshakeMessageProto(profile_.get());
  ASSERT_TRUE(disabled_pref_msg.has_handshake_ping());
  EXPECT_THAT(disabled_pref_msg.handshake_ping().capabilities(),
              testing::IsEmpty());
  EXPECT_GT(disabled_pref_msg.ByteSizeLong(), 0u);
}

}  // namespace
}  // namespace contextual_tasks
