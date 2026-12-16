// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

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
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/views/side_panel/side_panel_coordinator.h"
#include "chrome/browser/ui/views/side_panel/side_panel_web_ui_view.h"
#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices.mojom.h"
#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices_side_panel_ui.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_browser_interface_broker_registry.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/test/browser_test.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/browser_interface_broker.mojom.h"
#include "ui/actions/actions.h"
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

  coordinator()->SetNoDelaysForTesting(true);
  coordinator()->Show(SidePanelEntryId::kTabsFromOtherDevices);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return GetSidePanel()->GetVisible(); }));

  views::WebView* side_panel_web_view = views::AsViewClass<views::WebView>(
      GetSidePanel()->GetViewByID(SidePanelWebUIView::kSidePanelWebViewId));
  ASSERT_NE(side_panel_web_view, nullptr);
  content::WebContents* side_panel_contents =
      side_panel_web_view->web_contents();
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
