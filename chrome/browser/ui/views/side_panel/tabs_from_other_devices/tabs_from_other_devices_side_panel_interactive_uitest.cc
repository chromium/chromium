// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string_view>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/side_panel/side_panel_web_ui_view.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/sessions/core/session_types.h"
#include "components/sync_sessions/fake_open_tabs_ui_delegate.h"
#include "components/sync_sessions/fake_session_sync_service.h"
#include "components/sync_sessions/synced_session.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/views/view.h"
#include "url/gurl.h"

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTabsFromOtherDevicesWebContentsId);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kSearchInputVisible);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kSyncedTabVisible);
constexpr std::string_view kSidePanelWebViewName =
    "TabsFromOtherDevicesWebView";

}  // namespace

class TabsFromOtherDevicesSidePanelInteractiveUiTest
    : public InteractiveBrowserTest {
 public:
  TabsFromOtherDevicesSidePanelInteractiveUiTest() {
    features_.InitAndEnableFeature(features::kTabsFromOtherDevicesSidePanel);
  }
  ~TabsFromOtherDevicesSidePanelInteractiveUiTest() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    InteractiveBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(
                    &TabsFromOtherDevicesSidePanelInteractiveUiTest::
                        OnWillCreateBrowserContextServices,
                    base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    SessionSyncServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<sync_sessions::FakeSessionSyncService>();
            }));
  }

 private:
  base::test::ScopedFeatureList features_;
  base::CallbackListSubscription create_services_subscription_;
};

// Seeds a foreign session and tab, opens the side panel, waits for the search
// field and tab row to render, and captures a screenshot.
IN_PROC_BROWSER_TEST_F(TabsFromOtherDevicesSidePanelInteractiveUiTest,
                       ShowAndScreenshot) {
  StateChange search_input_visible;
  search_input_visible.event = kSearchInputVisible;
  search_input_visible.type = StateChange::Type::kExists;
  search_input_visible.where = {"tabs-from-other-devices-app",
                                "#search-input:not([hidden])"};

  StateChange synced_tab_visible;
  synced_tab_visible.event = kSyncedTabVisible;
  synced_tab_visible.type = StateChange::Type::kExists;
  synced_tab_visible.where = {"tabs-from-other-devices-app", ".tab"};

  // Seed the fake session after browser startup so
  // ContentSerializedNavigationDriver is already initialized.
  auto* service = static_cast<sync_sessions::FakeSessionSyncService*>(
      SessionSyncServiceFactory::GetForProfile(GetProfile()));
  sync_sessions::FakeOpenTabsUIDelegate* delegate =
      service->GetOpenTabsUIDelegate();
  sync_sessions::SyncedSession* session =
      delegate->AddForeignSession("pixel_9_tag");
  session->SetSessionName("Pixel 9 Pro");
  sessions::SessionTab* tab = delegate->AddTabToForeignSession(
      "pixel_9_tag", GURL("https://example.com"));
  tab->navigations.back().set_title(u"Example Page");
  tab->current_navigation_index = 0;
  tab->timestamp = base::Time::Now() - base::Days(2);

  RunTestSequence(
      Do([this]() {
        SidePanelUI::From(browser())->Show(
            SidePanelEntryId::kTabsFromOtherDevices);
      }),
      WaitForShow(kSidePanelElementId),
      NameDescendantView(kSidePanelElementId, kSidePanelWebViewName,
                         base::BindRepeating([](const views::View* view) {
                           return view->GetID() ==
                                  SidePanelWebUIView::kSidePanelWebViewId;
                         })),
      InstrumentNonTabWebView(kTabsFromOtherDevicesWebContentsId,
                              kSidePanelWebViewName),
      WaitForStateChange(kTabsFromOtherDevicesWebContentsId,
                         search_input_visible),
      WaitForStateChange(kTabsFromOtherDevicesWebContentsId,
                         synced_tab_visible),
      WaitForWebContentsPainted(kTabsFromOtherDevicesWebContentsId),
      // Wait for pending Lit updates and renderer frames after DOM insertion.
      CheckJsResult(kTabsFromOtherDevicesWebContentsId,
                    R"js(async () => {
            const app = document.querySelector('tabs-from-other-devices-app');
            await app.updateComplete;
            await app.shadowRoot.querySelector('#search-input').updateComplete;
            await new Promise(r => requestAnimationFrame(r));
            await new Promise(r => requestAnimationFrame(r));
            return true;
          })js"),
      SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                              "Screenshots not supported in all environments."),
      Screenshot(kSidePanelElementId, "tabs_from_other_devices_side_panel",
                 "9019888"));
}
