// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome_ui.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform.mojom.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform_page_handler.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome.mojom.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome_section.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/network/network_handler_test_helper.h"
#endif

namespace {

using ntp::widget_platform::mojom::PresetDetailsPtr;
using ntp::widget_platform::mojom::WidgetPlatformStatePtr;

class MockWidgetPlatformPage : public ntp::widget_platform::mojom::Page {
 public:
  MockWidgetPlatformPage() = default;
  ~MockWidgetPlatformPage() override = default;

  mojo::PendingRemote<ntp::widget_platform::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void,
              SetWidgetPlatformState,
              (WidgetPlatformStatePtr state),
              (override));
  MOCK_METHOD(void,
              SetWidgetPresetDetails,
              (std::vector<PresetDetailsPtr> presets),
              (override));
  MOCK_METHOD(void, SetFocusModeEnabled, (bool enabled), (override));

 private:
  mojo::Receiver<ntp::widget_platform::mojom::Page> receiver_{this};
};

class MockCustomizeChromePage : public side_panel::mojom::CustomizeChromePage {
 public:
  MockCustomizeChromePage() = default;
  ~MockCustomizeChromePage() override = default;

  mojo::PendingRemote<side_panel::mojom::CustomizeChromePage>
  BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void,
              SetModulesSettings,
              (std::vector<side_panel::mojom::ModuleSettingsPtr>, bool, bool),
              (override));
  MOCK_METHOD(void,
              SetMostVisitedSettings,
              (const std::vector<ntp_tiles::mojom::TileType>&,
               bool,
               bool,
               const std::vector<ntp_tiles::mojom::TileType>&),
              (override));
  MOCK_METHOD(void, SetTheme, (side_panel::mojom::ThemePtr), (override));
  MOCK_METHOD(void, SetThemeEditable, (bool), (override));
  MOCK_METHOD(void, ScrollToSection, (CustomizeChromeSection), (override));
  MOCK_METHOD(void,
              AttachedTabStateUpdated,
              (side_panel::mojom::NewTabPageType),
              (override));
  MOCK_METHOD(void,
              NtpManagedByNameUpdated,
              (const std::string&, const std::string&),
              (override));
  MOCK_METHOD(void,
              SetFooterSettings,
              (bool, bool, side_panel::mojom::ManagementNoticeStatePtr),
              (override));

 private:
  mojo::Receiver<side_panel::mojom::CustomizeChromePage> receiver_{this};
};

class CustomizeChromeUITest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    web_ui_ = std::make_unique<content::TestWebUI>();
    web_ui_->set_web_contents(web_contents());
    customize_chrome_ui_ = std::make_unique<CustomizeChromeUI>(web_ui_.get());
  }

  void TearDown() override {
    // Clear handlers before ~TestWebUI() clears `web_contents_` so
    // ~ThemeHandler() still sees a valid Profile.
    customize_chrome_ui_.reset();
    if (web_ui_) {
      web_ui_->GetHandlersForTesting()->clear();
    }
    web_ui_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  CustomizeChromeUI* customize_chrome_ui() {
    return customize_chrome_ui_.get();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      ntp_features::kNtpWidgetPlatform};
#if BUILDFLAG(IS_CHROMEOS)
  ash::NetworkHandlerTestHelper network_handler_test_helper_;
#endif
  std::unique_ptr<content::TestWebUI> web_ui_;
  std::unique_ptr<CustomizeChromeUI> customize_chrome_ui_;
};

TEST_F(CustomizeChromeUITest,
       BindWidgetPlatformPageHandlerFactoryCreatesHandler) {
  mojo::Remote<ntp::widget_platform::mojom::PageHandlerFactory> factory;
  customize_chrome_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());

  testing::StrictMock<MockWidgetPlatformPage> mock_page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> handler;
  factory->CreatePageHandler(mock_page.BindAndGetRemote(),
                             handler.BindNewPipeAndPassReceiver());

  base::RunLoop run_loop;
  WidgetPlatformStatePtr received_state;
  EXPECT_CALL(mock_page, SetWidgetPlatformState)
      .WillOnce([&](WidgetPlatformStatePtr state) {
        received_state = std::move(state);
        run_loop.Quit();
      });
  handler->UpdateWidgetPlatformState();
  run_loop.Run();
  handler.FlushForTesting();
  mock_page.FlushForTesting();

  EXPECT_TRUE(received_state);
}

TEST_F(CustomizeChromeUITest,
       UpdateWidgetPlatformStateKeepsPreviewingAtImpressionCap) {
  constexpr int kExpectedOnboardingImpressionCap = 30;
  base::DictValue stored;
  stored.Set(ntp::kWidgetPlatformActivePresetIdKey,
             ntp::kClassicWidgetPresetId);
  stored.Set(ntp::kWidgetPlatformPreviewingKey, true);
  profile()->GetPrefs()->SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                                 std::move(stored));
  profile()->GetPrefs()->SetInteger(
      ntp_prefs::kNtpWidgetOnboardingImpressionCount,
      kExpectedOnboardingImpressionCap);

  mojo::Remote<ntp::widget_platform::mojom::PageHandlerFactory> factory;
  customize_chrome_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());

  testing::StrictMock<MockWidgetPlatformPage> mock_page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> handler;
  factory->CreatePageHandler(mock_page.BindAndGetRemote(),
                             handler.BindNewPipeAndPassReceiver());

  base::RunLoop run_loop;
  WidgetPlatformStatePtr received_state;
  EXPECT_CALL(mock_page, SetWidgetPlatformState)
      .WillOnce([&](WidgetPlatformStatePtr state) {
        received_state = std::move(state);
        run_loop.Quit();
      });
  handler->UpdateWidgetPlatformState();
  run_loop.Run();
  handler.FlushForTesting();
  mock_page.FlushForTesting();

  ASSERT_TRUE(received_state);
  EXPECT_EQ(received_state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_TRUE(received_state->previewing);
  const base::DictValue& presets_pref =
      profile()->GetPrefs()->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  EXPECT_EQ(presets_pref.FindStr(ntp::kWidgetPlatformActivePresetIdKey),
            ntp::kClassicWidgetPresetId);
  EXPECT_EQ(presets_pref.FindBool(ntp::kWidgetPlatformPreviewingKey), true);
}

TEST_F(CustomizeChromeUITest,
       BindWidgetPlatformPageHandlerFactoryDropsReceiverWhenPolicyManaged) {
  profile()->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                     base::Value(true));
  mojo::Remote<ntp::widget_platform::mojom::PageHandlerFactory> factory;
  customize_chrome_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());
  factory.FlushForTesting();
  EXPECT_FALSE(factory.is_connected());
}

TEST_F(CustomizeChromeUITest,
       CreatePageHandlerFlushesStateBeforeScrollToSection) {
  // Queue a scroll before tab state and editability, matching
  // SidePanelControllerViews::CreateCustomizeChromeView.
  customize_chrome_ui()->ScrollToSection(CustomizeChromeSection::kPresets);
  customize_chrome_ui()->AttachedTabStateUpdated(
      GURL(chrome::kChromeUINewTabPageURL));
  customize_chrome_ui()->UpdateThemeEditable(true);

  mojo::Remote<side_panel::mojom::CustomizeChromePageHandlerFactory> factory;
  customize_chrome_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());

  testing::StrictMock<MockCustomizeChromePage> mock_page;
  mojo::Remote<side_panel::mojom::CustomizeChromePageHandler> handler;
  {
    testing::InSequence seq;
    EXPECT_CALL(mock_page,
                AttachedTabStateUpdated(
                    side_panel::mojom::NewTabPageType::kFirstPartyWebUI));
    EXPECT_CALL(mock_page, SetThemeEditable(true));
    EXPECT_CALL(mock_page, ScrollToSection(CustomizeChromeSection::kPresets));
  }

  factory->CreatePageHandler(mock_page.BindAndGetRemote(),
                             handler.BindNewPipeAndPassReceiver());
  factory.FlushForTesting();
  mock_page.FlushForTesting();
}

}  // namespace
