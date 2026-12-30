// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/side_panel/side_panel_web_ui_view.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/sessions/core/session_types.h"
#include "components/sync/base/features.h"
#include "components/sync_sessions/fake_open_tabs_ui_delegate.h"
#include "components/sync_sessions/fake_session_sync_service.h"
#include "components/sync_sessions/synced_session.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/interaction/interactive_views_test.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTabsFromOtherDevicesWebContentsId);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kSearchInputVisible);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kSyncedTabVisible);
constexpr std::string_view kSidePanelWebViewName =
    "TabsFromOtherDevicesWebView";

views::MenuItemView* FindMenuItemWithTitle(views::View* root,
                                           std::u16string_view title) {
  if (auto* const menu_item = views::AsViewClass<views::MenuItemView>(root)) {
    if (menu_item->title() == title) {
      return menu_item;
    }
  }
  for (views::View* child : root->children()) {
    if (auto* const result = FindMenuItemWithTitle(child, title)) {
      return result;
    }
  }
  return nullptr;
}

auto NameMenuItemWithTitle(std::string_view name, std::u16string title) {
  return views::test::InteractiveViewsTestApi::NameView(
      name,
      base::BindLambdaForTesting([title = std::move(title)]() -> views::View* {
        for (views::Widget* widget : views::test::WidgetTest::GetAllWidgets()) {
          if (auto* const result =
                  FindMenuItemWithTitle(widget->GetRootView(), title)) {
            return result;
          }
        }
        return nullptr;
      }));
}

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

class TabsFromOtherDevicesSettingsMenuInteractiveUiTest
    : public TabsFromOtherDevicesSidePanelInteractiveUiTest {
 public:
  TabsFromOtherDevicesSettingsMenuInteractiveUiTest() {
    visibility_features_.InitAndEnableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }
  ~TabsFromOtherDevicesSettingsMenuInteractiveUiTest() override = default;

 private:
  base::test::ScopedFeatureList visibility_features_;
  gfx::ScopedAnimationDurationScaleMode zero_duration_{
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION};
};

IN_PROC_BROWSER_TEST_F(TabsFromOtherDevicesSettingsMenuInteractiveUiTest,
                       ShowSettingsMenu) {
  static constexpr char kManageDevicesRow[] = "manage_devices_row";
  static constexpr char kTabVisibilityRow[] = "tab_visibility_row";
  static constexpr char kSkipPixelTestsReason[] =
      "Should only run in pixel_tests.";
  static constexpr char kScreenshotBaselineCl[] = "9024534";

  RunTestSequence(
      ActivateSurface(kBrowserViewElementId),
      // Keeps a cursor left over by an earlier test from hovering the menu.
      MoveMouseTo(kToolbarAppMenuButtonElementId), Do([this]() {
        SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
        side_panel_ui->SetNoDelaysForTesting(true);
        side_panel_ui->Show(SidePanelEntryId::kTabsFromOtherDevices);
      }),
      WaitForShow(kSidePanelMoreInfoButtonElementId),
      PressButton(kSidePanelMoreInfoButtonElementId),
      NameMenuItemWithTitle(
          kManageDevicesRow,
          l10n_util::GetStringUTF16(
              IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_MANAGE_DEVICES)),
      NameMenuItemWithTitle(
          kTabVisibilityRow,
          l10n_util::GetStringUTF16(
              IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TAB_VISIBILITY)),
      CheckViewProperty(
          kManageDevicesRow, &views::MenuItemView::secondary_title,
          l10n_util::GetStringUTF16(
              IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_MANAGE_DEVICES_SUBTITLE)),
      CheckViewProperty(
          kTabVisibilityRow, &views::MenuItemView::secondary_title,
          l10n_util::GetStringUTF16(
              IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TAB_VISIBILITY_SUBTITLE)),
      SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                              kSkipPixelTestsReason),
      ScreenshotSurface(kManageDevicesRow, "settings_menu",
                        kScreenshotBaselineCl));
}
