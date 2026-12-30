// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/page_info/page_info_bubble_view.h"

#include <optional>

#include "base/run_loop.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/permissions/system/system_permission_settings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_icon_test_accessor.h"
#include "chrome/browser/ui/views/location_bar/location_icon_view.h"
#include "chrome/browser/ui/views/page_info/chosen_object_view.h"
#include "chrome/browser/ui/views/page_info/page_info_main_view.h"
#include "chrome/browser/ui/views/page_info/page_info_permission_content_view.h"
#include "chrome/browser/ui/views/page_info/page_info_view_factory.h"
#include "chrome/browser/ui/views/page_info/permission_toggle_row_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/content_settings/core/browser/content_settings_registry.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_enums.mojom.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/events/test/test_event.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/toggle_button.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_SMART_CARD)
#include "chrome/browser/smart_card/smart_card_permission_context.h"
#include "chrome/browser/smart_card/smart_card_permission_context_factory.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/apps/app_shim/app_shim_manager_mac.h"
#include "chrome/browser/web_applications/os_integration/mac/app_shim_registry.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/common/chrome_features.h"
#endif

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWebContentsElementId);
const char kFirstPermissionRow[] = "FirstPermissionRow";
#if BUILDFLAG(ENABLE_SMART_CARD)
const char kSecondPermissionRow[] = "SecondPermissionRow";
#endif

// Tracks focus of an arbitrary UI element.
class FocusTracker {
 public:
  FocusTracker(const FocusTracker&) = delete;
  FocusTracker& operator=(const FocusTracker&) = delete;

  bool focused() const { return focused_; }

  // Wait for focused() to be in state |target_state_is_focused|. If focused()
  // is already in the desired state, returns immediately, otherwise waits until
  // it is.
  void WaitForFocus(bool target_state_is_focused) {
    if (focused_ == target_state_is_focused) {
      return;
    }
    target_state_is_focused_ = target_state_is_focused;
    run_loop_.emplace();
    run_loop_->Run();
    run_loop_.reset();
  }

 protected:
  explicit FocusTracker(bool initially_focused) : focused_(initially_focused) {}
  virtual ~FocusTracker() = default;

  void OnFocused() {
    focused_ = true;
    if (run_loop_ && target_state_is_focused_ == focused_) {
      run_loop_->Quit();
    }
  }

  void OnBlurred() {
    focused_ = false;
    if (run_loop_ && target_state_is_focused_ == focused_) {
      run_loop_->Quit();
    }
  }

 private:
  // Whether the tracked visual element is currently focused.
  bool focused_ = false;

  // Desired state when waiting for focus to change.
  bool target_state_is_focused_ = false;

  std::optional<base::RunLoop> run_loop_;
};

// Watches a WebContents for focus changes.
class WebContentsFocusTracker : public FocusTracker,
                                public content::WebContentsObserver {
 public:
  explicit WebContentsFocusTracker(content::WebContents* web_contents)
      : FocusTracker(IsWebContentsFocused(web_contents)),
        WebContentsObserver(web_contents) {}

  void OnWebContentsFocused(
      content::RenderWidgetHost* render_widget_host) override {
    OnFocused();
  }

  void OnWebContentsLostFocus(
      content::RenderWidgetHost* render_widget_host) override {
    OnBlurred();
  }

 private:
  static bool IsWebContentsFocused(content::WebContents* web_contents) {
    BrowserWindowInterface* const browser =
        GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
            web_contents);
    if (!browser) {
      return false;
    }
    if (browser->GetTabStripModel()->GetActiveWebContents() != web_contents) {
      return false;
    }
    return BrowserView::GetBrowserViewForBrowser(browser)
        ->GetContentsView()
        ->HasFocus();
  }
};

// Watches a LocationBar for focus changes.
class LocationBarFocusTracker : public FocusTracker,
                                public LocationBar::Observer {
 public:
  explicit LocationBarFocusTracker(LocationBar* location_bar)
      : FocusTracker(location_bar->IsFocusWithin()) {
    scoped_observation_.Observe(location_bar);
  }

  void OnLocationBarFocusChanged() override {
    if (scoped_observation_.GetSource()->IsFocusWithin()) {
      OnFocused();
    } else {
      OnBlurred();
    }
  }

 private:
  base::ScopedObservation<LocationBar, LocationBar::Observer>
      scoped_observation_{this};
};

}  // namespace

class PageInfoBubbleViewFocusInteractiveUiTest : public InProcessBrowserTest {
 public:
  PageInfoBubbleViewFocusInteractiveUiTest() = default;
  PageInfoBubbleViewFocusInteractiveUiTest(
      const PageInfoBubbleViewFocusInteractiveUiTest& test) = delete;
  PageInfoBubbleViewFocusInteractiveUiTest& operator=(
      const PageInfoBubbleViewFocusInteractiveUiTest& test) = delete;

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  void TriggerReloadPromptOnClose() const {
    // Set some dummy non-default permissions. This will trigger a reload prompt
    // when the bubble is closed.
    PageInfo::PermissionInfo permission;
    permission.type = ContentSettingsType::NOTIFICATIONS;
    permission.setting = ContentSetting::CONTENT_SETTING_BLOCK;
    permission.default_setting = ContentSetting::CONTENT_SETTING_ASK;
    permission.source = content_settings::SettingSource::kUser;

    PageInfo* presenter =
        static_cast<PageInfoBubbleView*>(
            PageInfoBubbleView::GetPageInfoBubbleForTesting(
                browser()->GetTabStripModel()->GetActiveWebContents()))
            ->presenter_for_testing();
    presenter->OnSitePermissionChanged(permission.type, permission.setting,
                                       permission.requesting_origin,
                                       permission.is_one_time);
  }
};

// Test that when the PageInfo bubble is closed, focus is returned to the web
// contents pane.
IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewFocusInteractiveUiTest,
                       FocusReturnsToContentOnClose) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  WebContentsFocusTracker web_contents_focus_tracker(web_contents());
  web_contents()->Focus();
  web_contents_focus_tracker.WaitForFocus(true);

  LocationIconTestAccessor(browser()).ShowBubble();
  auto* page_info_bubble_view =
      PageInfoBubbleView::GetPageInfoBubbleForTesting(web_contents());
  ASSERT_NE(nullptr, page_info_bubble_view);
  views::test::WaitForWidgetActive(page_info_bubble_view->GetWidget(), true);
  web_contents_focus_tracker.WaitForFocus(false);
  EXPECT_FALSE(web_contents_focus_tracker.focused());

  views::test::WidgetDestroyedWaiter destroyed_waiter(
      page_info_bubble_view->GetWidget());
  page_info_bubble_view->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kEscKeyPressed);
  destroyed_waiter.Wait();
  views::test::WaitForWidgetActive(
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget(), true);
  web_contents_focus_tracker.WaitForFocus(true);
  EXPECT_TRUE(web_contents_focus_tracker.focused());
}

// Test that when the PageInfo bubble is closed and a reload prompt is
// displayed, focus is NOT returned to the web contents pane, but rather returns
// to the location bar so accessibility users must tab through the reload prompt
// before getting back to web contents (see https://crbug.com/41428907).
IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewFocusInteractiveUiTest,
                       FocusDoesNotReturnToContentsOnReloadPrompt) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  WebContentsFocusTracker web_contents_focus_tracker(web_contents());
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  LocationBarFocusTracker location_bar_focus_tracker(
      browser_view->GetLocationBar());
  web_contents()->Focus();
  web_contents_focus_tracker.WaitForFocus(true);

  LocationIconTestAccessor(browser()).ShowBubble();
  auto* page_info_bubble_view =
      PageInfoBubbleView::GetPageInfoBubbleForTesting(web_contents());
  ASSERT_NE(nullptr, page_info_bubble_view);
  views::test::WaitForWidgetActive(page_info_bubble_view->GetWidget(), true);
  web_contents_focus_tracker.WaitForFocus(false);
  EXPECT_FALSE(web_contents_focus_tracker.focused());

  TriggerReloadPromptOnClose();
  views::test::WidgetDestroyedWaiter destroyed_waiter(
      page_info_bubble_view->GetWidget());
  page_info_bubble_view->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kEscKeyPressed);
  destroyed_waiter.Wait();
  views::test::WaitForWidgetActive(browser_view->GetWidget(), true);
  location_bar_focus_tracker.WaitForFocus(true);
  web_contents_focus_tracker.WaitForFocus(false);
  EXPECT_TRUE(location_bar_focus_tracker.focused());
  EXPECT_FALSE(web_contents_focus_tracker.focused());
}

// Regression test for crbug.com/515294767: selecting "Site settings" from the
// PageInfo bubble opens a new foreground Settings tab and closes the bubble,
// which should focus the newly opened tab's web contents rather than advancing
// focus to the first focusable view in Top Chrome (e.g. Tab Search).
IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewFocusInteractiveUiTest,
                       FocusMovesToNewTabOnSiteSettingsClick) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  WebContentsFocusTracker initial_focus_tracker(web_contents());
  web_contents()->Focus();
  initial_focus_tracker.WaitForFocus(true);

  LocationIconTestAccessor(browser()).ShowBubble();
  auto* page_info_bubble_view =
      PageInfoBubbleView::GetPageInfoBubbleForTesting(web_contents());
  ASSERT_NE(nullptr, page_info_bubble_view);
  views::test::WaitForWidgetActive(page_info_bubble_view->GetWidget(), true);

  auto* site_settings_button = views::Button::AsButton(
      page_info_bubble_view->GetWidget()->GetRootView()->GetViewByID(
          PageInfoViewFactory::VIEW_ID_PAGE_INFO_LINK_OR_BUTTON_SITE_SETTINGS));
  ASSERT_NE(nullptr, site_settings_button);

  ui_test_utils::TabAddedWaiter new_tab_waiter(browser());
  views::test::InteractionTestUtilSimulatorViews::PressButton(
      site_settings_button);
  content::WebContents* settings_contents = new_tab_waiter.Wait();
  ASSERT_NE(nullptr, settings_contents);
  WebContentsFocusTracker settings_focus_tracker(settings_contents);
  EXPECT_TRUE(content::WaitForLoadStop(settings_contents));

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::test::WaitForWidgetActive(browser_view->GetWidget(), true);
  settings_focus_tracker.WaitForFocus(true);
  EXPECT_EQ(settings_contents,
            browser()->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(browser_view->GetActiveContentsWebView(),
            browser_view->GetFocusManager()->GetFocusedView());
  EXPECT_TRUE(settings_focus_tracker.focused());
}

class PageInfoBubbleViewInteractiveUiTest : public InteractiveBrowserTest {
 public:
  PageInfoBubbleViewInteractiveUiTest() = default;
  ~PageInfoBubbleViewInteractiveUiTest() override = default;
  PageInfoBubbleViewInteractiveUiTest(
      const PageInfoBubbleViewInteractiveUiTest&) = delete;
  void operator=(const PageInfoBubbleViewInteractiveUiTest&) = delete;

  void SetUp() override {
    content_settings::ContentSettingsRegistry::GetInstance()->ResetForTest();
    content_settings::ContentSettingsRegistry::GetInstance();
    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);

    https_server()->SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server()->ServeFilesFromSourceDirectory(GetChromeTestDataDir());

    ASSERT_TRUE(https_server()->InitializeAndListen());
    InteractiveBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    content::SetupCrossSiteRedirector(https_server());
    https_server()->StartAcceptingConnections();
  }

  void TearDownOnMainThread() override {
    EXPECT_TRUE(https_server()->ShutdownAndWaitUntilComplete());
    InteractiveBrowserTest::TearDownOnMainThread();
  }

  net::EmbeddedTestServer* https_server() { return https_server_.get(); }

  // Navigates a tab to `GetURL()` and opens PageInfo.
  auto NavigateAndOpenPageInfo() {
    return Steps(InstrumentTab(kWebContentsElementId),
                 NavigateWebContents(kWebContentsElementId, GetURL()),
                 PressButton(kLocationIconElementId));
  }

  auto TogglePermission(ElementSpecifier row) {
    return WithElement(row, [this](ui::TrackedElement* el) {
      views::test::InteractionTestUtilSimulatorViews::PressButton(
          static_cast<views::Button*>(AsView<PermissionToggleRowView>(el)
                                          ->toggle_button_for_testing()));
    });
  }

  auto DeleteGrant(ElementSpecifier row) {
    return WithElement(row, [this](ui::TrackedElement* el) {
      views::test::InteractionTestUtilSimulatorViews::PressButton(
          static_cast<views::Button*>(
              AsView<ChosenObjectView>(el)->GetDeleteButtonForTesting()));
    });
  }

#if BUILDFLAG(ENABLE_SMART_CARD)
  auto EnsureSmartCardReaderGrantStatus(const std::string& reader_name,
                                        bool is_granted) {
    return CheckResult(
        base::BindLambdaForTesting([this, reader_name]() {
          return SmartCardPermissionContextFactory::GetForProfile(
                     *browser()->GetProfile())
              .HasReaderPermission(url::Origin::Create(GetURL()), reader_name);
        }),
        is_granted,
        "Checking if the smart card reader permission matches the expectation");
  }
#endif

  auto CheckContentSettings(ContentSettingsType type, ContentSetting setting) {
    return CheckResult(
        base::BindLambdaForTesting([type, this]() {
          return host_content_settings_map()->GetContentSetting(GetURL(),
                                                                GetURL(), type);
        }),
        setting,
        "Checking if the content setting value matches the expectation");
  }

  auto CheckContentSettingIsOneTime(ContentSettingsType type,
                                    bool is_one_time) {
    return CheckResult(
        base::BindLambdaForTesting([type, this]() {
          content_settings::SettingInfo info;
          host_content_settings_map()->GetContentSetting(GetURL(), GetURL(),
                                                         type, &info);
          return info.metadata.session_model() ==
                 content_settings::mojom::SessionModel::ONE_TIME;
        }),
        is_one_time,
        "Checking if the content setting is a one-time permission");
  }

 protected:
  GURL GetURL() {
    return https_server()->GetURL("a.test", "/permissions/requests.html");
  }

  HostContentSettingsMap* host_content_settings_map() {
    return HostContentSettingsMapFactory::GetForProfile(
        browser()->GetProfile());
  }

  void SetPermission(ContentSettingsType type, ContentSetting setting) {
    host_content_settings_map()->SetContentSettingDefaultScope(
        GetURL(), GetURL(), type, setting);
  }

  void SetBroadException(ContentSettingsType type, ContentSetting setting) {
    host_content_settings_map()->SetContentSettingCustomScope(
        ContentSettingsPattern::FromString("https://*"),
        ContentSettingsPattern::Wildcard(), type, setting);
  }

#if BUILDFLAG(ENABLE_SMART_CARD)
  void GrantSmartCardReaderPermission(const std::string& reader_name) {
    SmartCardPermissionContextFactory::GetForProfile(*browser()->GetProfile())
        .GrantPersistentReaderPermission(url::Origin::Create(GetURL()),
                                         reader_name);
  }

  void ResetSmartCardReaderGrants() {
    SmartCardPermissionContextFactory::GetForProfile(*browser()->GetProfile())
        .RevokeAllPermissions();
  }
#endif

  std::unique_ptr<net::EmbeddedTestServer> https_server_;
#if BUILDFLAG(ENABLE_SMART_CARD)
  base::test::ScopedFeatureList feature_list_{blink::features::kSmartCard};
#endif
};

IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewInteractiveUiTest,
                       ToggleTest_DefaultAsk) {
  ASSERT_EQ(host_content_settings_map()->GetDefaultContentSetting(
                ContentSettingsType::NOTIFICATIONS),
            CONTENT_SETTING_ASK);
  // Set Notifications permission to Allow so it becomes visible in PageInfo.
  SetPermission(ContentSettingsType::NOTIFICATIONS, CONTENT_SETTING_ALLOW);

  RunTestSequence(
      NavigateAndOpenPageInfo(),
      CheckViewProperty(PageInfoMainView::kMainLayoutElementId,
                        &PageInfoMainView::GetVisiblePermissionsCountForTesting,
                        1),
      // A view with permissions in PageInfo
      WaitForShow(PageInfoMainView::kPermissionsElementId),
      // Set id to the first children of `kPermissionsElementId` -
      // permissions view in PageInfo.
      NameChildView(PageInfoMainView::kPermissionsElementId,
                    kFirstPermissionRow, 0u),
      // Verify the row label is Notifications
      CheckViewProperty(
          kFirstPermissionRow, &PermissionToggleRowView::GetRowTitleForTesting,
          l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_NOTIFICATIONS)),
      // Verify the toggle is on.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, true),
      // Verify the content setting is Allow.
      CheckContentSettings(ContentSettingsType::NOTIFICATIONS,
                           CONTENT_SETTING_ALLOW),
      // Toggle the button to block.
      TogglePermission(kFirstPermissionRow),
      // Verify the toggle is off.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, false),
      // Verify the content setting is Block.
      CheckContentSettings(ContentSettingsType::NOTIFICATIONS,
                           CONTENT_SETTING_BLOCK),
      // Return to allow.
      TogglePermission(kFirstPermissionRow),
      // Verify the toggle is back on.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, true),
      // Verify the content setting is Allow.
      CheckContentSettings(ContentSettingsType::NOTIFICATIONS,
                           CONTENT_SETTING_ALLOW));
}

IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewInteractiveUiTest,
                       ToggleTest_DefaultBlock) {
  // Set Notifications permission to blocked by default.
  host_content_settings_map()->SetDefaultContentSetting(
      ContentSettingsType::NOTIFICATIONS, CONTENT_SETTING_BLOCK);

  RunTestSequence(
      NavigateAndOpenPageInfo(),
      CheckViewProperty(PageInfoMainView::kMainLayoutElementId,
                        &PageInfoMainView::GetVisiblePermissionsCountForTesting,
                        1),
      // A view with permissions in PageInfo
      WaitForShow(PageInfoMainView::kPermissionsElementId),
      // Set id to the first children of `kPermissionsElementId` -
      // permissions view in PageInfo.
      NameChildView(PageInfoMainView::kPermissionsElementId,
                    kFirstPermissionRow, 0u),
      // Verify the row label is Notifications
      CheckViewProperty(
          kFirstPermissionRow, &PermissionToggleRowView::GetRowTitleForTesting,
          l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_NOTIFICATIONS)),
      // Verify the toggle is off.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, false),
      // Verify the content setting is Block.
      CheckContentSettings(ContentSettingsType::NOTIFICATIONS,
                           CONTENT_SETTING_BLOCK),
      // Verify that the subtitle for the block (default) state.
      CheckViewProperty(kFirstPermissionRow,
                        &PermissionToggleRowView::GetRowSubTitleForTesting,
                        u"Not allowed (default)"),
      // Toggle the button to block.
      TogglePermission(kFirstPermissionRow),
      // Verify the toggle is on.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, true),
      // Verify the content setting is Allow.
      CheckContentSettings(ContentSettingsType::NOTIFICATIONS,
                           CONTENT_SETTING_ALLOW),
      // Go to block (not default!).
      TogglePermission(kFirstPermissionRow),
      // Verify the toggle is back off.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, false),
      // Verify the content setting is Block.
      CheckContentSettings(ContentSettingsType::NOTIFICATIONS,
                           CONTENT_SETTING_BLOCK),
      // Verify that the subtitle is empty (for the block state).
      CheckViewProperty(kFirstPermissionRow,
                        &PermissionToggleRowView::GetRowSubTitleForTesting,
                        u""));
}

IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewInteractiveUiTest,
                       BroadExceptionToggleTest_DefaultAllow) {
  ASSERT_EQ(host_content_settings_map()->GetDefaultContentSetting(
                ContentSettingsType::IMAGES),
            CONTENT_SETTING_ALLOW);
  // Set up a broad content setting exception for IMAGES.
  SetBroadException(ContentSettingsType::IMAGES, CONTENT_SETTING_BLOCK);

  RunTestSequence(
      NavigateAndOpenPageInfo(),
      CheckViewProperty(PageInfoMainView::kMainLayoutElementId,
                        &PageInfoMainView::GetVisiblePermissionsCountForTesting,
                        1),
      // A view with permissions in PageInfo.
      WaitForShow(PageInfoMainView::kPermissionsElementId),
      // Set id to the first children of `kPermissionsElementId` -
      // permissions view in PageInfo.
      NameChildView(PageInfoMainView::kPermissionsElementId,
                    kFirstPermissionRow, 0u),
      // Verify the row label is Images
      CheckViewProperty(
          kFirstPermissionRow, &PermissionToggleRowView::GetRowTitleForTesting,
          l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_IMAGES)),
      // Verify the toggle is off.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, false),
      // Verify the content setting is Block.
      CheckContentSettings(ContentSettingsType::IMAGES, CONTENT_SETTING_BLOCK),
      // Toggle the button to allow.
      TogglePermission(kFirstPermissionRow),
      // Verify the toggle is on.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, true),
      // Verify the content setting is Allow.
      CheckContentSettings(ContentSettingsType::IMAGES, CONTENT_SETTING_ALLOW),
      // Verify that the subtitle is empty (for "Allowed" state, as opposed to
      // "Allowed (default)").
      CheckViewProperty(kFirstPermissionRow,
                        &PermissionToggleRowView::GetRowSubTitleForTesting,
                        u""),
      // Return to block.
      TogglePermission(kFirstPermissionRow),
      // Verify the toggle is off.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, false),
      // Verify the content setting is Block.
      CheckContentSettings(ContentSettingsType::IMAGES, CONTENT_SETTING_BLOCK));
}

IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewInteractiveUiTest,
                       BroadExceptionToggleTest_DefaultBlock) {
  // Set Images permission to blocked by default.
  host_content_settings_map()->SetDefaultContentSetting(
      ContentSettingsType::IMAGES, CONTENT_SETTING_BLOCK);

  RunTestSequence(
      NavigateAndOpenPageInfo(),
      CheckViewProperty(PageInfoMainView::kMainLayoutElementId,
                        &PageInfoMainView::GetVisiblePermissionsCountForTesting,
                        1),
      // A view with permissions in PageInfo.
      WaitForShow(PageInfoMainView::kPermissionsElementId),
      // Set id to the first children of `kPermissionsElementId` -
      // permissions view in PageInfo.
      NameChildView(PageInfoMainView::kPermissionsElementId,
                    kFirstPermissionRow, 0u),
      // Verify the row label is Images
      CheckViewProperty(
          kFirstPermissionRow, &PermissionToggleRowView::GetRowTitleForTesting,
          l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_IMAGES)),
      // Verify the toggle is off.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, false),
      // Verify the content setting is Block.
      CheckContentSettings(ContentSettingsType::IMAGES, CONTENT_SETTING_BLOCK),
      // Verify that the subtitle for the block (default) state.
      CheckViewProperty(kFirstPermissionRow,
                        &PermissionToggleRowView::GetRowSubTitleForTesting,
                        u"Not allowed (default)"),
      // Toggle the button to allow.
      TogglePermission(kFirstPermissionRow),
      // Verify the toggle is on.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, true),
      // Verify the content setting is Allow.
      CheckContentSettings(ContentSettingsType::IMAGES, CONTENT_SETTING_ALLOW),
      // Go to block (not default!).
      TogglePermission(kFirstPermissionRow),
      // Verify the toggle is off.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, false),
      // Verify the content setting is Block.
      CheckContentSettings(ContentSettingsType::IMAGES, CONTENT_SETTING_BLOCK),
      // Verify that the subtitle is empty (for the block state).
      CheckViewProperty(kFirstPermissionRow,
                        &PermissionToggleRowView::GetRowSubTitleForTesting,
                        u""));
}

#if BUILDFLAG(ENABLE_SMART_CARD)
IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewInteractiveUiTest,
                       SmartCardGrantsShowCorrectly) {
  GrantSmartCardReaderPermission("Reader 1");
  GrantSmartCardReaderPermission("Reader 2");

  RunTestSequence(NavigateAndOpenPageInfo(),
                  // A view with permissions in PageInfo.
                  WaitForShow(PageInfoMainView::kPermissionsElementId),
                  // Set id to the first child of `kPermissionsElementId` -
                  // should be first reader grant.
                  NameChildView(PageInfoMainView::kPermissionsElementId,
                                kFirstPermissionRow, 0u),
                  // Verify the first row is the Reader 1 grant.
                  CheckViewProperty(kFirstPermissionRow,
                                    &ChosenObjectView::GetObjectNameForTesting,
                                    u"Reader 1"),
                  // Set id to the second child of `kPermissionsElementId` -
                  // should be the second reader grant.
                  NameChildView(PageInfoMainView::kPermissionsElementId,
                                kSecondPermissionRow, 1u),
                  // Verify the second row is the Reader 2 grant.
                  CheckViewProperty(kSecondPermissionRow,
                                    &ChosenObjectView::GetObjectNameForTesting,
                                    u"Reader 2"),
                  // Click the button deleting grant.
                  DeleteGrant(kFirstPermissionRow),
                  // Row with Reader 1 should disappear.
                  WaitForHide(kFirstPermissionRow),
                  // Permissions should align with what is visible.
                  EnsureSmartCardReaderGrantStatus("Reader 1", false),
                  EnsureSmartCardReaderGrantStatus("Reader 2", true));

  ResetSmartCardReaderGrants();
}
#endif

#if BUILDFLAG(IS_MAC)
// Test that when clipboard permission is denied at the platform level (e.g.,
// macOS pasteboard permission), the Page Info bubble shows the correct system
// settings message with a link to open system settings. This verifies the
// clipboard platform permission UI integration works like camera/microphone.
// This test is restricted to macOS as clipboard system permissions are only
// supported on that platform.
IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewInteractiveUiTest,
                       ClipboardPermissionSystemSettingsTest) {
  // Mock clipboard permission denied at platform level
  system_permission_settings::ScopedSettingsForTesting clipboard_denied(
      ContentSettingsType::CLIPBOARD_READ_WRITE, /*blocked=*/true);

  // Set clipboard permission to Allow in content settings to trigger
  // the system permission check
  SetPermission(ContentSettingsType::CLIPBOARD_READ_WRITE,
                CONTENT_SETTING_ALLOW);

  RunTestSequence(
      NavigateAndOpenPageInfo(),
      CheckViewProperty(PageInfoMainView::kMainLayoutElementId,
                        &PageInfoMainView::GetVisiblePermissionsCountForTesting,
                        1),
      // A view with permissions in PageInfo
      WaitForShow(PageInfoMainView::kPermissionsElementId),
      // Set id to the first children of `kPermissionsElementId` -
      // permissions view in PageInfo.
      NameChildView(PageInfoMainView::kPermissionsElementId,
                    kFirstPermissionRow, 0u),
      // Verify the row label is Clipboard
      CheckViewProperty(
          kFirstPermissionRow, &PermissionToggleRowView::GetRowTitleForTesting,
          l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_CLIPBOARD)),
      // Verify the toggle is on (content setting is Allow)
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, true),
      // Verify the content setting is Allow
      CheckContentSettings(ContentSettingsType::CLIPBOARD_READ_WRITE,
                           CONTENT_SETTING_ALLOW),
      // Verify that the system settings description appears in the blocked at
      // system level label
      WaitForShow(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      CheckViewProperty(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId,
          &views::StyledLabel::GetText,
          u"To use your clipboard, give Chrome access in system settings."));
}

class PageInfoBubbleViewWebAppNotificationInteractiveUiTest
    : public PageInfoBubbleViewInteractiveUiTest {
 public:
  PageInfoBubbleViewWebAppNotificationInteractiveUiTest() {
    // Disable auto-opening the omnibox recovery bubble so it does not steal
    // focus from the Page Info bubble under test.
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kAppShimNotificationAttribution,
        {{features::kAppShimNotificationAttributionMaxAutoOpenBubbleCount.name,
          "0"}});
  }

  void SetUpOnMainThread() override {
    PageInfoBubbleViewInteractiveUiTest::SetUpOnMainThread();
    override_registration_ =
        web_app::OsIntegrationTestOverrideImpl::OverrideForTesting();
    app_id_ = web_app::test::InstallDummyWebApp(browser()->GetProfile(),
                                                "Web App", GetURL());
    AppShimRegistry::Get()->OnAppInstalledForProfile(
        app_id_, browser()->GetProfile()->GetPath());
  }

  void TearDownOnMainThread() override {
    web_app::test::UninstallAllWebApps(browser()->GetProfile());
    override_registration_.reset();
    PageInfoBubbleViewInteractiveUiTest::TearDownOnMainThread();
  }

 protected:
  const webapps::AppId& app_id() const { return app_id_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<web_app::OsIntegrationTestOverrideImpl::BlockingRegistration>
      override_registration_;
  webapps::AppId app_id_;
};

IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewWebAppNotificationInteractiveUiTest,
                       WebAppNotificationSystemSettingsAndToggleStates) {
  base::HistogramTester histogram_tester;
  int request_count = 0;
  webapps::AppId requested_app_id;
  apps::AppShimManager::RequestNotificationPermissionCallback pending_callback;
  apps::AppShimManager::Get()
      ->SetNotificationPermissionRequestHandlerForTesting(
          base::BindLambdaForTesting(
              [&](const webapps::AppId& app_id,
                  apps::AppShimManager::RequestNotificationPermissionCallback
                      callback) {
                ++request_count;
                requested_app_id = app_id;
                pending_callback = std::move(callback);
              }));
  base::ScopedClosureRunner reset_handler(base::BindOnce([]() {
    apps::AppShimManager::Get()
        ->SetNotificationPermissionRequestHandlerForTesting(
            base::NullCallback());
  }));

  SetPermission(ContentSettingsType::NOTIFICATIONS, CONTENT_SETTING_ALLOW);

  RunTestSequence(
      NavigateAndOpenPageInfo(),
      WaitForShow(PageInfoMainView::kPermissionsElementId),
      NameChildView(PageInfoMainView::kPermissionsElementId,
                    kFirstPermissionRow, 0u),
      CheckViewProperty(
          kFirstPermissionRow, &PermissionToggleRowView::GetRowTitleForTesting,
          l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_NOTIFICATIONS)),
      // When Chrome permission is Allow and macOS permission is kNotDetermined
      // (default), the toggle is on and enabled and the system settings
      // subtitle is shown.
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, true),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonEnabledForTesting, true),
      WaitForShow(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      // Clicking the system settings link while macOS permission is
      // kNotDetermined triggers ShowNotificationPermissionRequest. When the
      // request completes with kGranted, the subtitle hides while Page Info
      // stays open.
      WithView(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId,
          [](views::StyledLabel* label) { label->ClickFirstLinkForTesting(); }),
      CheckResult([&]() { return request_count; }, 1),
      CheckResult([&]() { return requested_app_id; }, app_id()),
      EnsurePresent(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      Do([&]() {
        AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
            app_id(), AppShimRegistry::NotificationPermissionStatus::kGranted);
        std::move(pending_callback)
            .Run(mac_notifications::mojom::RequestPermissionResult::
                     kPermissionGranted);
      }),
      WaitForHide(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      // Toggling off (Block) and back on (Allow) while macOS permission is
      // kGranted does not trigger an OS prompt or show the subtitle.
      TogglePermission(kFirstPermissionRow),
      EnsureNotPresent(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      TogglePermission(kFirstPermissionRow),
      CheckResult([&]() { return request_count; }, 1),
      EnsureNotPresent(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      // Toggle off (Block), reset macOS status to kNotDetermined, and toggle
      // back on (Allow). Flipping ON while kNotDetermined triggers
      // ShowNotificationPermissionRequest and shows the subtitle.
      TogglePermission(kFirstPermissionRow), Do([this]() {
        AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
            app_id(),
            AppShimRegistry::NotificationPermissionStatus::kNotDetermined);
      }),
      TogglePermission(kFirstPermissionRow),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, true),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonEnabledForTesting, true),
      CheckContentSettings(ContentSettingsType::NOTIFICATIONS,
                           CONTENT_SETTING_ALLOW),
      CheckResult([&]() { return request_count; }, 2),
      WaitForShow(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      // Toggling off (Block) while macOS permission is still kNotDetermined
      // hides the subtitle while keeping the toggle enabled.
      TogglePermission(kFirstPermissionRow),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, false),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonEnabledForTesting, true),
      CheckContentSettings(ContentSettingsType::NOTIFICATIONS,
                           CONTENT_SETTING_BLOCK),
      WaitForHide(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      // When the pending OS prompt completes with kExplicitlyDenied, the
      // subtitle is shown for both Block and Allow while keeping the toggle
      // enabled, and toggling ON again does not re-request OS permission.
      Do([&]() {
        AppShimRegistry::Get()->SaveNotificationPermissionStatusForApp(
            app_id(),
            AppShimRegistry::NotificationPermissionStatus::kExplicitlyDenied);
        std::move(pending_callback)
            .Run(mac_notifications::mojom::RequestPermissionResult::
                     kPermissionDenied);
      }),
      WaitForShow(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonEnabledForTesting, true),
      TogglePermission(kFirstPermissionRow),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, true),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonEnabledForTesting, true),
      CheckContentSettings(ContentSettingsType::NOTIFICATIONS,
                           CONTENT_SETTING_ALLOW),
      CheckResult([&]() { return request_count; }, 2),
      EnsurePresent(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId));

  histogram_tester.ExpectBucketCount(
      "Notifications.Permissions.AppShim.OSPermissionRequestResult."
      "FromPageInfo",
      mac_notifications::mojom::RequestPermissionResult::kPermissionGranted, 1);
  histogram_tester.ExpectBucketCount(
      "Notifications.Permissions.AppShim.OSPermissionRequestResult."
      "FromPageInfo",
      mac_notifications::mojom::RequestPermissionResult::kPermissionDenied, 1);
  histogram_tester.ExpectTotalCount(
      "Notifications.Permissions.AppShim.OSPermissionRequestResult."
      "FromPageInfo",
      2);
}
#endif  // BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewInteractiveUiTest,
                       MicrophoneAllowOnEveryVisitToggleTest) {
  content_settings::ContentSettingConstraints constraints;
  constraints.set_session_model(
      content_settings::mojom::SessionModel::ONE_TIME);
  host_content_settings_map()->SetPermissionSettingDefaultScope(
      GetURL(), GetURL(), ContentSettingsType::MEDIASTREAM_MIC,
      CONTENT_SETTING_ALLOW, constraints);

  RunTestSequence(
      NavigateAndOpenPageInfo(),
      WaitForShow(PermissionToggleRowView::kRowSubTitleMicrophoneElementId),
      CheckViewProperty(
          PermissionToggleRowView::kRowSubTitleMicrophoneElementId,
          &views::Label::GetText,
          l10n_util::GetStringUTF16(IDS_PAGE_INFO_STATE_TEXT_ALLOWED_ONCE)),
      NameChildView(PageInfoMainView::kPermissionsElementId,
                    kFirstPermissionRow, 0u),
      PressButton(PermissionToggleRowView::kSubpageButtonElementId),
      WaitForShow(PageInfoPermissionContentView::kRememberCheckboxElementId),
      CheckContentSettingIsOneTime(ContentSettingsType::MEDIASTREAM_MIC, true),
      CheckViewProperty(
          PageInfoPermissionContentView::kStateLabelElementId,
          &views::Label::GetText,
          l10n_util::GetStringUTF16(IDS_PAGE_INFO_STATE_TEXT_ALLOWED_ONCE)),
      PressButton(PageInfoPermissionContentView::kRememberCheckboxElementId),
      CheckContentSettingIsOneTime(ContentSettingsType::MEDIASTREAM_MIC, false),
      CheckViewProperty(
          PageInfoPermissionContentView::kStateLabelElementId,
          &views::Label::GetText,
          l10n_util::GetStringUTF16(IDS_PAGE_INFO_STATE_TEXT_ALLOWED)),
      PressButton(PageInfoViewFactory::kBackButtonElementId),
      WaitForShow(PageInfoMainView::kMainLayoutElementId),
      // The main page is recreated, so we need to name the row again.
      NameChildView(PageInfoMainView::kPermissionsElementId,
                    kFirstPermissionRow, 0u),
      // For permanent allow, subtitle is empty if not used recently.
      CheckViewProperty(kFirstPermissionRow,
                        &PermissionToggleRowView::GetRowSubTitleForTesting,
                        u""),
      PressButton(PermissionToggleRowView::kSubpageButtonElementId),
      WaitForShow(PageInfoPermissionContentView::kRememberCheckboxElementId),
      PressButton(PageInfoPermissionContentView::kRememberCheckboxElementId),
      CheckContentSettingIsOneTime(ContentSettingsType::MEDIASTREAM_MIC, true),
      CheckViewProperty(
          PageInfoPermissionContentView::kStateLabelElementId,
          &views::Label::GetText,
          l10n_util::GetStringUTF16(IDS_PAGE_INFO_STATE_TEXT_ALLOWED_ONCE)),
      PressButton(PageInfoViewFactory::kBackButtonElementId),
      WaitForShow(PageInfoMainView::kMainLayoutElementId),
      NameChildView(PageInfoMainView::kPermissionsElementId,
                    kFirstPermissionRow, 0u),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetRowSubTitleForTesting,
          l10n_util::GetStringUTF16(IDS_PAGE_INFO_STATE_TEXT_ALLOWED_ONCE)));
}

IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewInteractiveUiTest,
                       ResetPermissionsHidesSystemDisabledSubtitle) {
  system_permission_settings::ScopedSettingsForTesting mic_denied(
      ContentSettingsType::MEDIASTREAM_MIC, /*blocked=*/true);

  SetPermission(ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_ALLOW);

  RunTestSequence(
      NavigateAndOpenPageInfo(),
      WaitForShow(PageInfoMainView::kPermissionsElementId),
      NameChildView(PageInfoMainView::kPermissionsElementId,
                    kFirstPermissionRow, 0u),
      CheckViewProperty(kFirstPermissionRow,
                        &PermissionToggleRowView::GetRowTitleForTesting,
                        l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_MIC)),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, true),
      CheckContentSettings(ContentSettingsType::MEDIASTREAM_MIC,
                           CONTENT_SETTING_ALLOW),
      WaitForShow(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      PressButton(PageInfoMainView::kResetPermissionsButtonElementId),
      WaitForHide(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      CheckViewProperty(
          kFirstPermissionRow,
          &PermissionToggleRowView::GetToggleButtonStateForTesting, false),
      CheckContentSettings(ContentSettingsType::MEDIASTREAM_MIC,
                           CONTENT_SETTING_ASK));
}

IN_PROC_BROWSER_TEST_F(PageInfoBubbleViewInteractiveUiTest,
                       ResetMultiplePermissionsHidesSystemDisabledSubtitles) {
  system_permission_settings::ScopedSettingsForTesting mic_denied(
      ContentSettingsType::MEDIASTREAM_MIC, /*blocked=*/true);
  system_permission_settings::ScopedSettingsForTesting camera_denied(
      ContentSettingsType::MEDIASTREAM_CAMERA, /*blocked=*/true);

  SetPermission(ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_ALLOW);
  SetPermission(ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);

  RunTestSequence(
      NavigateAndOpenPageInfo(),
      WaitForShow(PageInfoMainView::kPermissionsElementId),
      WaitForShow(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      PressButton(PageInfoMainView::kResetPermissionsButtonElementId),
      WaitForHide(
          PermissionToggleRowView::kPermissionDisabledAtSystemLevelElementId),
      CheckContentSettings(ContentSettingsType::MEDIASTREAM_MIC,
                           CONTENT_SETTING_ASK),
      CheckContentSettings(ContentSettingsType::MEDIASTREAM_CAMERA,
                           CONTENT_SETTING_ASK));
}
