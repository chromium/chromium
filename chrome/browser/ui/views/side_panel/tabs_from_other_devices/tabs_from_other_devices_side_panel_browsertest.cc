// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/views/side_panel/side_panel_coordinator.h"
#include "chrome/browser/ui/views/side_panel/side_panel_header.h"
#include "chrome/browser/ui/views/side_panel/side_panel_web_ui_view.h"
#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices.mojom.h"
#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices_side_panel_ui.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/sync/base/features.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_browser_interface_broker_registry.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/browser_interface_broker.mojom.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_model.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

namespace {

using base::test::TestFuture;
using send_tab_to_self::FakeSendTabToSelfModel;
using send_tab_to_self::StubSendTabToSelfSyncService;
using syncer::DeviceInfo;
using syncer::RemoteDeviceInfo;
using tabs_from_other_devices::mojom::Page;
using tabs_from_other_devices::mojom::PageHandler;
using tabs_from_other_devices::mojom::PageHandlerFactory;
using tabs_from_other_devices::mojom::SendTabToSelfStatePtr;
using tabs_from_other_devices::mojom::TargetDevice;
using testing::ElementsAre;
using testing::Field;
using testing::NiceMock;
using testing::Pointee;

class MockSendTabToSelfPage : public Page {
 public:
  MockSendTabToSelfPage() = default;
  ~MockSendTabToSelfPage() override = default;

  mojo::PendingRemote<Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  MOCK_METHOD(void,
              OnSendTabToSelfStateChanged,
              (SendTabToSelfStatePtr state),
              (override));

 private:
  mojo::Receiver<Page> receiver_{this};
};

}  // namespace

class TabsFromOtherDevicesSidePanelBrowserTest : public InProcessBrowserTest {
 public:
  TabsFromOtherDevicesSidePanelBrowserTest() {
    features_.InitAndEnableFeature(features::kTabsFromOtherDevicesSidePanel);
  }
  ~TabsFromOtherDevicesSidePanelBrowserTest() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&TabsFromOtherDevicesSidePanelBrowserTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<StubSendTabToSelfSyncService>();
            }));
  }

  SidePanelUI* coordinator() { return SidePanelUI::From(browser()); }

  SidePanel* GetSidePanel() {
    return BrowserView::GetBrowserViewForBrowser(browser())->side_panel();
  }

  StubSendTabToSelfSyncService* GetSttsService() {
    return static_cast<StubSendTabToSelfSyncService*>(
        SendTabToSelfSyncServiceFactory::GetForProfile(GetProfile()));
  }

  content::WebContents* OpenSidePanelAndWaitForWebContents() {
    coordinator()->SetNoDelaysForTesting(true);
    coordinator()->Show(SidePanelEntryId::kTabsFromOtherDevices);
    const bool visible =
        base::test::RunUntil([&]() { return GetSidePanel()->GetVisible(); });
    EXPECT_TRUE(visible);
    if (!visible) {
      return nullptr;
    }

    views::WebView* side_panel_web_view = views::AsViewClass<views::WebView>(
        GetSidePanel()->GetViewByID(SidePanelWebUIView::kSidePanelWebViewId));
    EXPECT_NE(side_panel_web_view, nullptr);
    if (!side_panel_web_view) {
      return nullptr;
    }
    return side_panel_web_view->web_contents();
  }

 private:
  base::test::ScopedFeatureList features_;
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_F(TabsFromOtherDevicesSidePanelBrowserTest,
                       ShowSidePanel) {
  coordinator()->SetNoDelaysForTesting(true);
  coordinator()->Show(SidePanelEntryId::kTabsFromOtherDevices);

  EXPECT_TRUE(
      base::test::RunUntil([&]() { return GetSidePanel()->GetVisible(); }));

  EXPECT_EQ(coordinator()->GetCurrentEntryId(),
            SidePanelEntryId::kTabsFromOtherDevices);

  actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
      kActionSidePanelShowTabsFromOtherDevices,
      BrowserActions::From(browser())->root_action_item());
  EXPECT_NE(action_item, nullptr);
  EXPECT_TRUE(action_item->GetVisible());
  EXPECT_EQ(action_item->GetProperty(actions::kActionItemPinnableKey),
            static_cast<int>(actions::ActionPinnableState::kPinnable));
}

IN_PROC_BROWSER_TEST_F(TabsFromOtherDevicesSidePanelBrowserTest, ShowFromMenu) {
  coordinator()->SetNoDelaysForTesting(true);
  chrome::ExecuteCommandWithContext(
      browser(), IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL,
      actions::ActionInvocationContext::Builder()
          .SetProperty(kSidePanelOpenTriggerKey, SidePanelOpenTrigger::kAppMenu)
          .Build());

  EXPECT_TRUE(
      base::test::RunUntil([&]() { return GetSidePanel()->GetVisible(); }));

  EXPECT_EQ(coordinator()->GetCurrentEntryId(),
            SidePanelEntryId::kTabsFromOtherDevices);
}

// Verifies that the live side panel binds `PageHandlerFactory` via the trusted
// per-WebUI broker and returns the active browser tab and target devices.
IN_PROC_BROWSER_TEST_F(TabsFromOtherDevicesSidePanelBrowserTest,
                       BindsPageHandlerAndReturnsSendTabToSelfState) {
  ASSERT_TRUE(embedded_test_server()->Start());
  constexpr char kTargetGuid[] = "pixel_9_guid";
  constexpr char kTargetName[] = "Pixel 9 Pro Fold";
  FakeSendTabToSelfModel* stts_model =
      GetSttsService()->GetFakeSendTabToSelfModel();
  stts_model->SetTargetDeviceInfoSortedList({RemoteDeviceInfo(
      kTargetName, kTargetGuid, DeviceInfo::FormFactor::kPhone,
      DeviceInfo::OsType::kAndroid, base::Time::Now() - base::Minutes(2),
      /*has_high_precision_timestamp=*/true)});

  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initial_url));

  content::WebContents* side_panel_contents =
      OpenSidePanelAndWaitForWebContents();
  ASSERT_NE(side_panel_contents, nullptr);
  ASSERT_NE(side_panel_contents->GetWebUI(), nullptr);
  auto* side_panel_ui = side_panel_contents->GetWebUI()
                            ->GetController()
                            ->GetAs<TabsFromOtherDevicesSidePanelUI>();
  ASSERT_NE(side_panel_ui, nullptr);

  // Bind through the trusted per-WebUI broker so interface registration in
  // `chrome_browser_interface_binders_webui_parts_desktop.cc` is verified.
  std::unique_ptr<blink::mojom::BrowserInterfaceBroker> broker =
      content::WebUIBrowserInterfaceBrokerRegistry::GetTrustedRegistry()
          .CreateInterfaceBroker(*side_panel_ui);
  ASSERT_NE(broker, nullptr);

  NiceMock<MockSendTabToSelfPage> mock_page;
  mojo::Remote<PageHandlerFactory> factory_remote;
  broker->GetInterface(factory_remote.BindNewPipeAndPassReceiver());
  mojo::Remote<PageHandler> handler_remote;
  factory_remote->CreatePageHandler(
      mock_page.BindAndGetRemote(),
      handler_remote.BindNewPipeAndPassReceiver());

  TestFuture<SendTabToSelfStatePtr> initial_state_future;
  handler_remote->GetSendTabToSelfState(initial_state_future.GetCallback());
  SendTabToSelfStatePtr initial_state = initial_state_future.Take();
  ASSERT_TRUE(initial_state->active_tab);
  EXPECT_EQ(initial_state->active_tab->url, initial_url);
  EXPECT_TRUE(initial_state->active_tab->can_send);
  EXPECT_THAT(
      initial_state->target_devices,
      ElementsAre(Pointee(Field(&TargetDevice::cache_guid, kTargetGuid))));
}

// Verifies that the action item, rendered header title, document title,
// search field labels, and no-search-results message use the expected
// localized strings.
IN_PROC_BROWSER_TEST_F(TabsFromOtherDevicesSidePanelBrowserTest,
                       LoadsLocalizedStrings) {
  content::WebContents* side_panel_contents =
      OpenSidePanelAndWaitForWebContents();
  ASSERT_NE(side_panel_contents, nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(side_panel_contents));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               side_panel_contents,
               "Boolean(document.querySelector('tabs-from-other-devices-app')"
               "?.shadowRoot?.querySelector('#search-input'))") == true;
  }));

  const std::string expected_title =
      l10n_util::GetStringUTF8(IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TITLE);
  const std::u16string expected_title_16 =
      l10n_util::GetStringUTF16(IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TITLE);
  const std::string expected_search_prompt = l10n_util::GetStringUTF8(
      IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_SEARCH_PROMPT);
  const std::string expected_clear_search =
      l10n_util::GetStringUTF8(IDS_CLEAR_SEARCH);

  actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
      kActionSidePanelShowTabsFromOtherDevices,
      BrowserActions::From(browser())->root_action_item());
  ASSERT_NE(action_item, nullptr);
  EXPECT_EQ(action_item->GetText(), expected_title_16);
  EXPECT_EQ(action_item->GetTooltipText(), expected_title_16);
  EXPECT_EQ(GetSidePanel()
                ->GetHeaderView<SidePanelHeader>()
                ->panel_title()
                ->GetText(),
            expected_title_16);

  EXPECT_EQ(content::EvalJs(side_panel_contents, "document.title"),
            expected_title);
  EXPECT_EQ(
      content::EvalJs(side_panel_contents,
                      "document.querySelector('tabs-from-other-devices-app')"
                      ".shadowRoot.querySelector('#search-input').label"),
      expected_search_prompt);
  EXPECT_EQ(
      content::EvalJs(side_panel_contents,
                      "document.querySelector('tabs-from-other-devices-app')"
                      ".shadowRoot.querySelector('#search-input').clearLabel"),
      expected_clear_search);

  EXPECT_EQ(content::EvalJs(
                side_panel_contents,
                "import('chrome://resources/js/load_time_data.js').then(m => "
                "m.loadTimeData.getString('noSearchResults'))"),
            l10n_util::GetStringUTF8(IDS_SEARCH_NO_RESULTS));
}

class TabsFromOtherDevicesSidePanelVisibilityEnabledBrowserTest
    : public TabsFromOtherDevicesSidePanelBrowserTest {
 public:
  TabsFromOtherDevicesSidePanelVisibilityEnabledBrowserTest() {
    visibility_features_.InitAndEnableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }
  ~TabsFromOtherDevicesSidePanelVisibilityEnabledBrowserTest() override =
      default;

 private:
  base::test::ScopedFeatureList visibility_features_;
};

class TabsFromOtherDevicesSidePanelVisibilityDisabledBrowserTest
    : public TabsFromOtherDevicesSidePanelBrowserTest {
 public:
  TabsFromOtherDevicesSidePanelVisibilityDisabledBrowserTest() {
    visibility_features_.InitAndDisableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }
  ~TabsFromOtherDevicesSidePanelVisibilityDisabledBrowserTest() override =
      default;

 private:
  base::test::ScopedFeatureList visibility_features_;
};

IN_PROC_BROWSER_TEST_F(
    TabsFromOtherDevicesSidePanelVisibilityEnabledBrowserTest,
    SettingsMenuShowsBothItemsAndExecutesCommands) {
  SidePanelEntry* entry = SidePanelRegistry::From(browser())->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kTabsFromOtherDevices));
  ASSERT_NE(entry, nullptr);
  EXPECT_TRUE(entry->SupportsMoreInfoButton());

  coordinator()->SetNoDelaysForTesting(true);
  coordinator()->Show(SidePanelEntryId::kTabsFromOtherDevices);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return GetSidePanel()->GetVisible(); }));

  SidePanelHeader* header = GetSidePanel()->GetHeaderView<SidePanelHeader>();
  ASSERT_NE(header, nullptr);
  views::ImageButton* button = header->header_more_info_button();
  ASSERT_NE(button, nullptr);
  EXPECT_TRUE(button->GetVisible());
  EXPECT_EQ(
      button->GetRenderedTooltipText(gfx::Point()),
      l10n_util::GetStringUTF16(IDS_SIDE_PANEL_HEADER_SETTINGS_BUTTON_TOOLTIP));

  std::unique_ptr<ui::MenuModel> menu_model = entry->GetMoreInfoMenuModel();
  ASSERT_NE(menu_model, nullptr);
  ASSERT_EQ(menu_model->GetItemCount(), 2u);
  EXPECT_EQ(menu_model->GetLabelAt(0),
            l10n_util::GetStringUTF16(
                IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_MANAGE_DEVICES));
  EXPECT_EQ(
      menu_model->GetSecondaryLabelAt(0),
      l10n_util::GetStringUTF16(
          IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_MANAGE_DEVICES_SUBTITLE));
  EXPECT_EQ(menu_model->GetLabelAt(1),
            l10n_util::GetStringUTF16(
                IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TAB_VISIBILITY));
  EXPECT_EQ(
      menu_model->GetSecondaryLabelAt(1),
      l10n_util::GetStringUTF16(
          IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TAB_VISIBILITY_SUBTITLE));
  EXPECT_FALSE(menu_model->GetIconAt(0).IsEmpty());
  EXPECT_FALSE(menu_model->GetIconAt(1).IsEmpty());

  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 1);
  menu_model->ActivatedAt(0);
  EXPECT_EQ(tab_strip_model->count(), 2);
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetVisibleURL(),
            GURL(chrome::kGoogleAccountDeviceActivityURL));

  menu_model->ActivatedAt(1);
  EXPECT_EQ(tab_strip_model->count(), 3);
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetVisibleURL(),
            chrome::GetSettingsUrl(chrome::kDeviceTabVisibilitySubPage));
}

IN_PROC_BROWSER_TEST_F(
    TabsFromOtherDevicesSidePanelVisibilityDisabledBrowserTest,
    SettingsMenuShowsOnlyManageDevicesAndExecutesCommand) {
  SidePanelEntry* entry = SidePanelRegistry::From(browser())->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kTabsFromOtherDevices));
  ASSERT_NE(entry, nullptr);
  EXPECT_TRUE(entry->SupportsMoreInfoButton());

  std::unique_ptr<ui::MenuModel> menu_model = entry->GetMoreInfoMenuModel();
  ASSERT_NE(menu_model, nullptr);
  ASSERT_EQ(menu_model->GetItemCount(), 1u);
  EXPECT_EQ(menu_model->GetLabelAt(0),
            l10n_util::GetStringUTF16(
                IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_MANAGE_DEVICES));
  EXPECT_EQ(
      menu_model->GetSecondaryLabelAt(0),
      l10n_util::GetStringUTF16(
          IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_MANAGE_DEVICES_SUBTITLE));
  EXPECT_FALSE(menu_model->GetIconAt(0).IsEmpty());

  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 1);
  menu_model->ActivatedAt(0);
  EXPECT_EQ(tab_strip_model->count(), 2);
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetVisibleURL(),
            GURL(chrome::kGoogleAccountDeviceActivityURL));
}
