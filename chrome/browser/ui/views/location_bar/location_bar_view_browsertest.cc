// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/location_bar/location_bar_view.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_webui_creation.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_icon_type.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/content_setting_image_view.h"
#include "chrome/browser/ui/views/location_bar/location_icon_view.h"
#include "chrome/browser/ui/views/location_bar/webui_content_setting_image_control.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/location_bar/zoom_bubble_coordinator.h"
#include "chrome/browser/ui/views/location_bar/zoom_bubble_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_context_menu.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_aim_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/page_action/page_action_container_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/browser/ui/views/page_action/test_support/page_action_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/contextual_search/input_state_model.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/aim_eligibility_service_features.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/permissions/permission_request_manager.h"
#include "components/security_state/core/security_state.h"
#include "components/tabs/public/tab_interface.h"
#include "components/vector_icons/vector_icons.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/common/content_features.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/device/public/cpp/geolocation/buildflags.h"
#include "services/device/public/cpp/test/scoped_geolocation_overrider.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "ui/actions/actions.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/test/views_test_utils.h"
#include "url/gurl.h"

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
#include "chrome/browser/permissions/system/system_permission_settings.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace {

// Expected icon sizes and inter-item spacing between Content Setting icons and
// Page Action icons in normal vs. touch mode.
gfx::Size GetNormalIconSize() {
  const gfx::Insets insets =
      GetLayoutInsets(LOCATION_BAR_PAGE_ACTION_ICON_PADDING);
  return gfx::Size(20 + insets.width(), 20 + insets.height());
}
constexpr gfx::Size kIconSizeTouch(40, 30);
constexpr int kBetweenIconSpacing = 8;

class TestLocationBarObserver : public LocationBar::Observer {
 public:
  explicit TestLocationBarObserver(base::OnceClosure on_bounds_changed)
      : on_bounds_changed_(std::move(on_bounds_changed)) {}

  void OnLocationBarBoundsChanged() override {
    ASSERT_FALSE(on_bounds_changed_.is_null());
    std::move(on_bounds_changed_).Run();
  }

 private:
  base::OnceClosure on_bounds_changed_;
};

}  // namespace

class LocationBarViewBrowserTest : public InProcessBrowserTest {
 protected:
  LocationBarViewBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(features::kWebUILocationBar);
  }

  LocationBarViewBrowserTest(const LocationBarViewBrowserTest&) = delete;
  LocationBarViewBrowserTest& operator=(const LocationBarViewBrowserTest&) =
      delete;

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    zoom_bubble_coordinator_ = ZoomBubbleCoordinator::From(browser());
  }

  void TearDownOnMainThread() override { zoom_bubble_coordinator_ = nullptr; }

  LocationBarView* GetLocationBarView() {
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    return browser_view->GetLocationBarView();
  }

  page_actions::PageActionTestAccessor GetZoomAccessor() {
    return page_actions::PageActionTestAccessor(browser(),
                                                kActionShowZoomBubble);
  }

  ContentSettingImageView& GetContentSettingImageView(
      ContentSettingImageModel::ImageType image_type) {
    LocationBarView* location_bar_view =
        BrowserView::GetBrowserViewForBrowser(browser())->GetLocationBarView();
    CHECK(location_bar_view);
    return **std::ranges::find(
        location_bar_view->GetContentSettingViewsForTest(), image_type,
        &ContentSettingImageView::GetType);
  }

  bool IsContentSettingImageVisible(
      ContentSettingImageModel::ImageType image_type) {
    auto* location_bar =
        BrowserWindow::FromBrowser(browser())->GetLocationBar();
    CHECK(location_bar);
    auto* testing = location_bar->GetLocationBarForTesting();
    CHECK(testing);
    return testing->IsContentSettingImageVisible(
        ContentSettingImageModel::GetContentSettingImageModelIndexForTesting(
            image_type));
  }

  raw_ptr<ZoomBubbleCoordinator> zoom_bubble_coordinator_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(LocationBarViewBrowserTest,
                       IsUserInputInProgressTracksOmniboxEditModel) {
  LocationBarView* location_bar = GetLocationBarView();
  ASSERT_TRUE(location_bar);
  EXPECT_FALSE(location_bar->IsUserInputInProgress());

  OmniboxEditModel* edit_model =
      location_bar->GetOmniboxController()->edit_model();
  edit_model->SetInputInProgress(true);
  EXPECT_TRUE(location_bar->IsUserInputInProgress());

  edit_model->SetInputInProgress(false);
  EXPECT_FALSE(location_bar->IsUserInputInProgress());
}

// Ensure the location bar decoration is added when zooming, and is removed when
// the bubble is closed, but only if zoom was reset.
IN_PROC_BROWSER_TEST_F(LocationBarViewBrowserTest, LocationBarDecoration) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  zoom::ZoomController* zoom_controller =
      zoom::ZoomController::FromWebContents(web_contents);

  EXPECT_FALSE(GetZoomAccessor().GetVisible());
  EXPECT_FALSE(zoom_bubble_coordinator_->bubble());

  // Altering zoom should display a bubble. Note ZoomBubbleView closes
  // asynchronously, so precede checks with a run loop flush.
  zoom_controller->SetZoomLevel(blink::ZoomFactorToZoomLevel(1.5));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(GetZoomAccessor().GetVisible());
  EXPECT_TRUE(zoom_bubble_coordinator_->bubble());

  // Close the bubble at other than 100% zoom. Icon should remain visible.
  zoom_bubble_coordinator_->Hide();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(GetZoomAccessor().GetVisible());
  EXPECT_FALSE(zoom_bubble_coordinator_->bubble());

  // Show the bubble again.
  zoom_controller->SetZoomLevel(blink::ZoomFactorToZoomLevel(2.0));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(GetZoomAccessor().GetVisible());
  EXPECT_TRUE(zoom_bubble_coordinator_->bubble());

  // Remains visible at 100% until the bubble is closed.
  zoom_controller->SetZoomLevel(blink::ZoomFactorToZoomLevel(1.0));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(GetZoomAccessor().GetVisible());
  EXPECT_TRUE(zoom_bubble_coordinator_->bubble());

  // Closing at 100% hides the icon.
  zoom_bubble_coordinator_->Hide();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(GetZoomAccessor().GetVisible());
  EXPECT_FALSE(zoom_bubble_coordinator_->bubble());
}

// Ensure that middle-clicking the location icon performs a "paste and go".
IN_PROC_BROWSER_TEST_F(LocationBarViewBrowserTest, MiddleClickPasteAndGo) {
  if (!ui::Clipboard::IsMiddleClickPasteEnabled() ||
      !ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    return;
  }

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL paste_url = embedded_test_server()->GetURL("/title1.html");

  LocationBarView* location_bar_view = GetLocationBarView();
  LocationIconView* location_icon_view =
      location_bar_view->location_icon_view();

  // Set some text in the selection clipboard.
  const std::u16string kPasteText = base::UTF8ToUTF16(paste_url.spec());
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kSelection);
    writer.WriteText(kPasteText);
  }

  // Set up an observer to wait for the navigation.
  content::TestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  // Simulate a middle-click on the location icon.
  ui::MouseEvent middle_click_event(ui::EventType::kMousePressed, gfx::Point(),
                                    gfx::Point(), base::TimeTicks::Now(),
                                    ui::EF_MIDDLE_MOUSE_BUTTON,
                                    ui::EF_MIDDLE_MOUSE_BUTTON);
  location_icon_view->OnMousePressed(middle_click_event);

  // Wait for the navigation to finish.
  observer.Wait();

  EXPECT_EQ(paste_url, browser()
                           ->GetTabStripModel()
                           ->GetActiveWebContents()
                           ->GetLastCommittedURL());
}

// Ensure that location bar bubbles close when the webcontents hides.
IN_PROC_BROWSER_TEST_F(LocationBarViewBrowserTest, BubblesCloseOnHide) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  zoom::ZoomController* zoom_controller =
      zoom::ZoomController::FromWebContents(web_contents);

  EXPECT_FALSE(GetZoomAccessor().GetVisible());

  zoom_controller->SetZoomLevel(blink::ZoomFactorToZoomLevel(1.5));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(GetZoomAccessor().GetVisible());
  EXPECT_TRUE(zoom_bubble_coordinator_->bubble());

  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  chrome::SelectNextTab(browser());

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(zoom_bubble_coordinator_->bubble());
}

// Check that the script blocked icon shows up when user disables javascript.
// Regression test for http://crbug.com/41093462
IN_PROC_BROWSER_TEST_F(LocationBarViewBrowserTest, ScriptBlockedIcon) {
  const char kHtml[] =
      "<html>"
      "<head>"
      "<script>document.createElement('div');</script>"
      "</head>"
      "<body>"
      "</body>"
      "</html>";

  GURL url(std::string("data:text/html,") + kHtml);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Check that the script blocked icon on the omnibox is hidden.
  EXPECT_FALSE(IsContentSettingImageVisible(
      ContentSettingImageModel::ImageType::kJavaScript));

  // Disable javascript.
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetDefaultContentSetting(ContentSettingsType::JAVASCRIPT,
                                 CONTENT_SETTING_BLOCK);
  // Reload the page
  chrome::Reload(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);

  // Waits until the script blocked icon is visible, or aborts the tests
  // otherwise.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsContentSettingImageVisible(
        ContentSettingImageModel::ImageType::kJavaScript);
  })) << "Timeout waiting for the script blocked icon to become visible.";
}

IN_PROC_BROWSER_TEST_F(LocationBarViewBrowserTest, BoundsObserver) {
  // Make sure that bounds change observer gets notified.
  base::RunLoop run_loop;
  TestLocationBarObserver bounds_observer(run_loop.QuitClosure());
  base::ScopedObservation<LocationBar, LocationBar::Observer> obs(
      &bounds_observer);
  obs.Observe(GetLocationBarView());
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  browser_view->SetSize(
      gfx::Size(browser_view->width() - 100, browser_view->height()));
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(LocationBarViewBrowserTest,
                       ContentSettingIconBoundsAndSpacingMatchPageActions) {
  LocationBarView* location_bar = GetLocationBarView();
  ASSERT_TRUE(location_bar);
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  auto* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          web_contents->GetPrimaryMainFrame());
  content_settings->OnContentBlocked(ContentSettingsType::IMAGES);
  content_settings->OnContentBlocked(ContentSettingsType::JAVASCRIPT);

  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  auto* page_action_controller = page_actions::PageActionController::From(tab);
  for (views::View* child : location_bar->page_action_container()->children()) {
    if (auto* page_action_view =
            views::AsViewClass<page_actions::PageActionView>(child)) {
      page_action_controller->Hide(page_action_view->GetActionId());
    }
  }
  for (actions::ActionId action_id :
       {kActionShowTranslate, kActionBookmarkThisTab}) {
    actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
        action_id, BrowserActions::From(browser())->root_action_item());
    ASSERT_TRUE(action_item);
    action_item->SetVisible(true);
    action_item->SetEnabled(true);
    if (action_item->GetImage().IsEmpty()) {
      action_item->SetImage(
          ui::ImageModel::FromVectorIcon(vector_icons::kFeedbackIcon));
    }
    page_action_controller->Show(action_id);
  }
  location_bar->Update(web_contents);
  views::test::RunScheduledLayout(location_bar);

  ContentSettingImageView& images_view =
      GetContentSettingImageView(ContentSettingImageModel::ImageType::kImages);
  ContentSettingImageView& js_view = GetContentSettingImageView(
      ContentSettingImageModel::ImageType::kJavaScript);
  ASSERT_TRUE(images_view.GetVisible());
  ASSERT_TRUE(js_view.GetVisible());
  EXPECT_EQ(GetNormalIconSize(), images_view.size());
  EXPECT_EQ(GetNormalIconSize(), js_view.size());
  const int cs_left_right =
      std::min(images_view.bounds().right(), js_view.bounds().right());
  const int cs_right_x = std::max(images_view.x(), js_view.x());
  EXPECT_EQ(kBetweenIconSpacing, cs_right_x - cs_left_right);

  std::vector<page_actions::PageActionView*> visible_page_actions;
  for (views::View* child : location_bar->page_action_container()->children()) {
    auto* page_action_view =
        views::AsViewClass<page_actions::PageActionView>(child);
    if (page_action_view && page_action_view->GetVisible() &&
        !page_action_view->ShouldShowLabel() &&
        page_action_view->GetActionId() != kActionAiMode) {
      visible_page_actions.push_back(page_action_view);
    }
  }
  ASSERT_GE(visible_page_actions.size(), 2u);
  EXPECT_EQ(GetNormalIconSize(), visible_page_actions[0]->size());
  EXPECT_EQ(GetNormalIconSize(), visible_page_actions[1]->size());
  EXPECT_EQ(kBetweenIconSpacing, visible_page_actions[1]->x() -
                                     visible_page_actions[0]->bounds().right());

  {
    ui::TouchUiController::TouchUiScoperForTesting touch_ui_scoper(true);
    views::test::RunScheduledLayout(location_bar);
    EXPECT_EQ(kIconSizeTouch, images_view.size());
    EXPECT_EQ(kIconSizeTouch, js_view.size());
    const int touch_cs_left_right =
        std::min(images_view.bounds().right(), js_view.bounds().right());
    const int touch_cs_right_x = std::max(images_view.x(), js_view.x());
    EXPECT_EQ(kBetweenIconSpacing, touch_cs_right_x - touch_cs_left_right);
    EXPECT_EQ(kBetweenIconSpacing,
              visible_page_actions[1]->x() -
                  visible_page_actions[0]->bounds().right());
  }

  views::test::RunScheduledLayout(location_bar);
  EXPECT_EQ(GetNormalIconSize(), images_view.size());
  EXPECT_EQ(GetNormalIconSize(), js_view.size());
  EXPECT_EQ(GetNormalIconSize(), visible_page_actions[0]->size());
  EXPECT_EQ(GetNormalIconSize(), visible_page_actions[1]->size());
  EXPECT_EQ(kBetweenIconSpacing, visible_page_actions[1]->x() -
                                     visible_page_actions[0]->bounds().right());
}

class TouchLocationBarViewBrowserTest : public LocationBarViewBrowserTest {
 public:
  TouchLocationBarViewBrowserTest() = default;

 private:
  ui::TouchUiController::TouchUiScoperForTesting touch_ui_scoper_{true};
};

// Test the corners of the OmniboxViewViews do not get drawn on top of the
// rounded corners of the omnibox in touch mode.
IN_PROC_BROWSER_TEST_F(TouchLocationBarViewBrowserTest, OmniboxViewViewsSize) {
  // Make sure all the LocationBarView children are invisible. This should
  // ensure there are no trailing decorations at the end of the omnibox
  // (currently, the LocationIconView is *always* added as a leading decoration,
  // so it's not possible to test the leading side).
  views::View* omnibox_view_views = GetLocationBarView()->omnibox_view();
  for (views::View* child : GetLocationBarView()->children()) {
    if (child != omnibox_view_views) {
      child->SetVisible(false);
    }
  }

  views::test::RunScheduledLayout(GetLocationBarView());
  // Check |omnibox_view_views| is not wider than the LocationBarView with its
  // rounded ends removed.
  EXPECT_LE(omnibox_view_views->width(),
            GetLocationBarView()->width() - GetLocationBarView()->height());
  // Check the trailing edge of |omnibox_view_views| does not exceed the
  // trailing edge of the LocationBarView with its endcap removed.
  EXPECT_LE(omnibox_view_views->bounds().right(),
            GetLocationBarView()->GetLocalBoundsWithoutEndcaps().right());
}

// Make sure the IME autocomplete selection text is positioned correctly when
// there are no trailing decorations.
IN_PROC_BROWSER_TEST_F(TouchLocationBarViewBrowserTest,
                       IMEInlineAutocompletePosition) {
  // Make sure all the LocationBarView children are invisible. This should
  // ensure there are no trailing decorations at the end of the omnibox.
  OmniboxViewViews* omnibox_view_views = GetLocationBarView()->omnibox_view();
  views::Label* ime_inline_autocomplete_view =
      GetLocationBarView()->ime_inline_autocomplete_view_;
  for (views::View* child : GetLocationBarView()->children()) {
    if (child != omnibox_view_views) {
      child->SetVisible(false);
    }
  }
  omnibox_view_views->SetText(u"谷");
  GetLocationBarView()->SetImeInlineAutocompletion(u"歌");
  EXPECT_TRUE(ime_inline_autocomplete_view->GetVisible());

  GetLocationBarView()->DeprecatedLayoutImmediately();

  // Make sure the IME inline autocomplete view starts at the end of
  // |omnibox_view_views|.
  EXPECT_EQ(omnibox_view_views->bounds().right(),
            ime_inline_autocomplete_view->x());
}

IN_PROC_BROWSER_TEST_F(TouchLocationBarViewBrowserTest, AccessibleProperties) {
  auto* view = GetLocationBarView();
  ui::AXNodeData data;

  view->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kGroup);
}

class SecurityIndicatorTest : public LocationBarViewBrowserTest {
 public:
  SecurityIndicatorTest() = default;

  SecurityIndicatorTest(const SecurityIndicatorTest&) = delete;
  SecurityIndicatorTest& operator=(const SecurityIndicatorTest&) = delete;

  void SetUpOnMainThread() override {
    LocationBarViewBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
  }
};

// Check that the security indicator text is not shown for HTTPS and "Not
// secure" is shown for HTTP.
IN_PROC_BROWSER_TEST_F(SecurityIndicatorTest, CheckIndicatorText) {
  net::EmbeddedTestServer secure_server(net::EmbeddedTestServer::TYPE_HTTPS);
  secure_server.SetSSLConfig(
      net::test_server::EmbeddedTestServer::CERT_TEST_NAMES);
  secure_server.AddDefaultHandlers(GetChromeTestDataDir());
  ASSERT_TRUE(secure_server.Start());
  const GURL kMockSecureURL = secure_server.GetURL("a.test", "/empty.html");

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL kMockNonsecureURL =
      embedded_test_server()->GetURL("example.test", "/empty.html");

  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(tab);
  LocationBarView* location_bar_view = GetLocationBarView();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kMockSecureURL));
  EXPECT_EQ(security_state::SECURE,
            chrome_security_state::GetSecurityLevel(tab));
  EXPECT_FALSE(location_bar_view->location_icon_view()->ShouldShowLabel());
  EXPECT_TRUE(location_bar_view->location_icon_view()->GetText().empty());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kMockNonsecureURL));
  EXPECT_EQ(security_state::WARNING,
            chrome_security_state::GetSecurityLevel(tab));
  EXPECT_TRUE(location_bar_view->location_icon_view()->ShouldShowLabel());
  EXPECT_TRUE(base::EqualsCaseInsensitiveASCII(
      location_bar_view->location_icon_view()->GetText(), "not secure"));
}

// Tests that `LocationBarView::Update()` animates security indicator changes on
// in-tab navigations (`contents == nullptr`), suppresses the animation on tab
// switches (`contents != nullptr`), and invalidates layout.
// TODO(crbug.com/580096852): Flaky across platforms because the security chip
// animation can complete before NavigateToURL returns.
IN_PROC_BROWSER_TEST_F(
    SecurityIndicatorTest,
    DISABLED_UpdateAnimationAndLayoutOnNavigationAndTabSwitch) {
  net::EmbeddedTestServer secure_server(net::EmbeddedTestServer::TYPE_HTTPS);
  secure_server.SetSSLConfig(
      net::test_server::EmbeddedTestServer::CERT_TEST_NAMES);
  secure_server.AddDefaultHandlers(GetChromeTestDataDir());
  ASSERT_TRUE(secure_server.Start());
  const GURL mock_secure_url = secure_server.GetURL("a.test", "/empty.html");

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL mock_nonsecure_url =
      embedded_test_server()->GetURL("example.test", "/empty.html");

  LocationBarView* location_bar_view = GetLocationBarView();
  LocationIconView* icon_view = location_bar_view->location_icon_view();

  // In-tab navigation from SECURE to WARNING (`Update(nullptr)`) animates the
  // security chip.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), mock_secure_url));
  EXPECT_FALSE(icon_view->is_animating_label());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), mock_nonsecure_url));
  EXPECT_TRUE(icon_view->ShouldShowLabel());
  EXPECT_TRUE(icon_view->is_animating_label());

  // Open a second SECURE tab, then switch back to the WARNING tab
  // (`Update(contents)` with non-null `contents`): animation is suppressed and
  // layout is invalidated.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), mock_secure_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  EXPECT_FALSE(icon_view->ShouldShowLabel());
  views::test::RunScheduledLayout(location_bar_view);
  EXPECT_FALSE(location_bar_view->needs_layout());

  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(icon_view->ShouldShowLabel());
  EXPECT_FALSE(icon_view->is_animating_label());
  EXPECT_TRUE(location_bar_view->needs_layout());
}

class LocationBarViewGeolocationBackForwardCacheBrowserTest
    : public LocationBarViewBrowserTest {
 public:
  LocationBarViewGeolocationBackForwardCacheBrowserTest()
      : geo_override_(0.0, 0.0) {
    feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(
            {{blink::features::kLoadingTasksUnfreezable, {}},
             {features::kBackForwardCacheMemoryControls, {}}},
            /*ignore_outstanding_network_request=*/false),
        {});
  }

  void SetUpOnMainThread() override {
    LocationBarViewBrowserTest::SetUpOnMainThread();
    // Replace any hostname to 127.0.0.1. (e.g. b.com -> 127.0.0.1)
    host_resolver()->AddRule("*", "127.0.0.1");
  }

  content::WebContents* web_contents() const {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

 private:
  device::ScopedGeolocationOverrider geo_override_;
  base::test::ScopedFeatureList feature_list_;
};

// Check that the geolocation icon on the omnibox is on when
// geolocation is requested. After navigating away, the geolocation
// icon should be turned off even if the page is kept on BFCache. When
// navigating back to the page which requested geolocation, the
// geolocation icon should be turned on again.
IN_PROC_BROWSER_TEST_F(LocationBarViewGeolocationBackForwardCacheBrowserTest,
                       CheckGeolocationIconVisibility) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url_a(embedded_test_server()->GetURL("/title1.html"));
  GURL url_b(embedded_test_server()->GetURL("b.com", "/title1.html"));

  // Give automatic geolocation permission.
  permissions::PermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::AutoResponseType::ACCEPT_ALL);

  // 1) Navigate to A.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_a));
  EXPECT_TRUE(content::WaitForLoadStop(web_contents()));

  // Geolocation icon should be off in the beginning.
  EXPECT_FALSE(IsContentSettingImageVisible(
      ContentSettingImageModel::ImageType::kGeolocation));

  // Query current position, and wait for the query to complete.
  content::RenderFrameHost* rfh_a = web_contents()->GetPrimaryMainFrame();
  EXPECT_EQ("received", EvalJs(rfh_a, R"(
      new Promise(resolve => {
        navigator.geolocation.getCurrentPosition(() => resolve('received'));
      });
  )"));

  // Geolocation icon should be on since geolocation API is used.
  EXPECT_TRUE(IsContentSettingImageVisible(
      ContentSettingImageModel::ImageType::kGeolocation));

  content::RenderFrameDeletedObserver deleted(rfh_a);

  // 2) Navigate away to B.
  EXPECT_TRUE(content::NavigateToURL(web_contents(), url_b));
  EXPECT_TRUE(content::WaitForLoadStop(web_contents()));
  content::RenderFrameHost* rfh_b = web_contents()->GetPrimaryMainFrame();

  // Geolocation icon should be off after navigation.
  EXPECT_FALSE(IsContentSettingImageVisible(
      ContentSettingImageModel::ImageType::kGeolocation));

  // The previous page should be bfcached.
  EXPECT_FALSE(deleted.deleted());
  EXPECT_EQ(rfh_a->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  // 3) Navigate back to A. |RenderFrameHost| have to be restored from
  // BackForwardCache and be the primary main frame.
  web_contents()->GetController().GoBack();
  EXPECT_TRUE(content::WaitForLoadStop(web_contents()));
  EXPECT_TRUE(rfh_a->IsInPrimaryMainFrame());
  EXPECT_EQ(rfh_b->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  // Geolocation icon should be on again.
  EXPECT_TRUE(IsContentSettingImageVisible(
      ContentSettingImageModel::ImageType::kGeolocation));

  // 4) Navigate forward to B. |RenderFrameHost| have to be restored from
  // BackForwardCache and be the primary main frame.
  web_contents()->GetController().GoForward();
  EXPECT_TRUE(content::WaitForLoadStop(web_contents()));
  EXPECT_TRUE(rfh_b->IsInPrimaryMainFrame());

  // Geolocation icon should be off.
  EXPECT_FALSE(IsContentSettingImageVisible(
      ContentSettingImageModel::ImageType::kGeolocation));
}

class LocationBarViewPageActionHideWhileEditingTests
    : public LocationBarViewBrowserTest {
 public:
  LocationBarViewPageActionHideWhileEditingTests() = default;

  void SetUpOnMainThread() override {
    LocationBarViewBrowserTest::SetUpOnMainThread();

    // 1. Ensure the Zoom action is globally visible/enabled.
    auto* zoom_action = actions::ActionManager::Get().FindAction(
        kActionShowZoomBubble,
        BrowserActions::From(browser())->root_action_item());
    ASSERT_TRUE(zoom_action);
    zoom_action->SetVisible(true);
    zoom_action->SetEnabled(true);

    // 2. For the active tab, actually show it in the new PageActionController.
    page_actions::PageActionController* controller =
        page_actions::PageActionController::From(
            browser()->GetActiveTabInterface());
    ASSERT_TRUE(controller);
    controller->Show(kActionShowZoomBubble);

    // 3. Make the Zoom icon visible by actually adjusting page zoom from 100%.
    auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
    auto* zoom_controller = zoom::ZoomController::FromWebContents(web_contents);
    ASSERT_TRUE(zoom_controller);
    zoom_controller->SetZoomLevel(
        blink::ZoomFactorToZoomLevel(/*zoom_factor=*/1.5));
  }

 protected:
  page_actions::PageActionView* GetZoomPageActionView() {
    return GetLocationBarView()->page_action_container()->GetPageActionView(
        kActionShowZoomBubble);
  }

  OmniboxView* GetOmniboxView() {
    return GetLocationBarView()->GetOmniboxView();
  }

  void EnsureLayout() { views::test::RunScheduledLayout(GetLocationBarView()); }
};

IN_PROC_BROWSER_TEST_F(LocationBarViewPageActionHideWhileEditingTests,
                       ZoomHiddenWhenOmniboxIsEdited) {
  page_actions::PageActionView* zoom_view = GetZoomPageActionView();
  ASSERT_TRUE(zoom_view);
  EXPECT_TRUE(zoom_view->GetVisible());

  // Now simulate “editing” the Omnibox:
  OmniboxView* omnibox_view = GetOmniboxView();
  omnibox_view->SetFocus(/*is_user_initiated=*/true);
  omnibox_view->SetUserText(u"Typing in the Omnibox...");
  EnsureLayout();

  // The Zoom page action should now be hidden.
  EXPECT_FALSE(zoom_view->GetVisible());
}

IN_PROC_BROWSER_TEST_F(LocationBarViewPageActionHideWhileEditingTests,
                       ZoomReAppearsAfterEditCleared) {
  page_actions::PageActionView* zoom_view = GetZoomPageActionView();
  ASSERT_TRUE(zoom_view);

  // 1) Confirm visible to start.
  EXPECT_TRUE(zoom_view->GetVisible());

  // 2) Start editing => hidden.
  OmniboxView* omnibox_view = GetOmniboxView();
  omnibox_view->SetFocus(/*is_user_initiated=*/true);
  omnibox_view->SetUserText(u"typing...");
  EnsureLayout();
  EXPECT_FALSE(zoom_view->GetVisible());

  // 3) Clear text.
  omnibox_view->SetUserText(std::u16string());
  EnsureLayout();

  // Force the Omnibox to revert (like pressing ESC).
  omnibox_view->RevertAll();

  EnsureLayout();
  EXPECT_TRUE(zoom_view->GetVisible());
}

class LocationBarViewFullWebUIPopupAppearanceTest
    : public LocationBarViewPageActionHideWhileEditingTests {
 private:
  base::test::ScopedFeatureList feature_list_{
      omnibox::internal::kWebUIOmniboxFullPopup};
};

// Under `kFull`, the native location bar keeps its focused look (focus ring,
// unindented location icon with background, visible page actions) underneath
// the full WebUI popup, while `kAim` uses the popup-open look. The native ring
// stays only until the popup's web content has painted.
IN_PROC_BROWSER_TEST_F(LocationBarViewFullWebUIPopupAppearanceTest,
                       KeepsFocusedLookUnderFullPopupAndNotAimPopup) {
  LocationBarView* location_bar = GetLocationBarView();
  auto* focus_ring = views::FocusRing::Get(location_bar);
  ASSERT_TRUE(focus_ring);
  page_actions::PageActionView* zoom_view = GetZoomPageActionView();
  ASSERT_TRUE(zoom_view);

  auto* state_manager =
      location_bar->GetOmniboxController()->popup_state_manager();
  auto* presenter = location_bar->GetOmniboxPopupPresenterForTesting();
  ASSERT_TRUE(presenter);

  // The initial tab focuses the omnibox, which can open the full popup and
  // paint its web content before the test body runs. Start from a closed
  // popup whose content hasn't painted.
  state_manager->SetPopupState(OmniboxPopupState::kNone);
  presenter->SetCompletedFirstVisuallyNonEmptyPaintForTesting(false);

  // Set focus directly on the edit model rather than via `SetFocus()`, which
  // relies on `RequestFocus()` before the WebUI popup finishes loading and
  // no-ops on inactive windows when `browser_tests` runs in parallel.
  location_bar->GetOmniboxController()->edit_model()->OnSetFocus(
      /*control_down=*/false);
  EnsureLayout();
  const int focused_icon_x = location_bar->location_icon_view()->bounds().x();
  EXPECT_TRUE(focus_ring->ShouldPaintForTesting());
  EXPECT_NE(location_bar->location_icon_view()->GetBackground()->color(),
            SK_ColorTRANSPARENT);
  EXPECT_TRUE(zoom_view->GetVisible());

  state_manager->SetPopupState(OmniboxPopupState::kFull);
  EnsureLayout();
  EXPECT_TRUE(focus_ring->ShouldPaintForTesting());
  EXPECT_EQ(location_bar->location_icon_view()->bounds().x(), focused_icon_x);
  EXPECT_NE(location_bar->location_icon_view()->GetBackground()->color(),
            SK_ColorTRANSPARENT);
  EXPECT_TRUE(zoom_view->GetVisible());

  presenter->SetCompletedFirstVisuallyNonEmptyPaintForTesting(true);
  EnsureLayout();
  EXPECT_FALSE(focus_ring->ShouldPaintForTesting());
  EXPECT_FALSE(focus_ring->GetVisible());
  EXPECT_EQ(location_bar->location_icon_view()->bounds().x(), focused_icon_x);
  EXPECT_NE(location_bar->location_icon_view()->GetBackground()->color(),
            SK_ColorTRANSPARENT);
  EXPECT_TRUE(zoom_view->GetVisible());

  state_manager->SetPopupState(OmniboxPopupState::kAim);
  EnsureLayout();
  EXPECT_FALSE(focus_ring->ShouldPaintForTesting());
  EXPECT_GT(location_bar->location_icon_view()->bounds().x(), focused_icon_x);
  EXPECT_EQ(location_bar->location_icon_view()->GetBackground()->color(),
            SK_ColorTRANSPARENT);
  EXPECT_FALSE(zoom_view->GetVisible());
}

class LocationBarViewAddContextButtonBrowserTest
    : public LocationBarViewBrowserTest {
 public:
  LocationBarViewAddContextButtonBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{omnibox::internal::kWebUIOmniboxAimPopup, {}},
         {omnibox::internal::kWebUIOmniboxSimplification,
          {{omnibox::kWebUIOmniboxAimPopupAddContextButtonVariantParam.name,
            "inline"}}},
         {omnibox::internal::kWebUIOmniboxPopup, {}},
         {omnibox::kAimEnabled, {}}},
        /*disabled_features=*/{omnibox::kAimServerEligibilityEnabled,
                               omnibox::kAimFuseboxEligibilityCheckEnabled});
  }

  ~LocationBarViewAddContextButtonBrowserTest() override = default;

 protected:
  // Waits for the composebox `InputStateModel` and allows browser tab and image
  // inputs, since the button needs an allowed input, these tests get no server
  // config, and `about:blank` does not produce a shareable tab menu item.
  void AllowTabAndImageInputs() {
    LocationBarView* location_bar_view = GetLocationBarView();
    contextual_search::InputStateModel* input_state_model = nullptr;
    ASSERT_TRUE(base::test::RunUntil([&]() {
      OmniboxPopupUI* popup_ui = location_bar_view->GetOmniboxPopupUI();
      if (popup_ui && popup_ui->composebox_handler()) {
        input_state_model = popup_ui->GetComposeboxInputStateModel();
      }
      return input_state_model != nullptr;
    }));
    omnibox::SearchboxConfig config;
    config.add_input_type_configs()->set_input_type(
        omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
    config.add_input_type_configs()->set_input_type(
        omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
    input_state_model->UpdateConfig(config);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  // The inline add-context button reads the AI Mode popup's page while the
  // classic popup is shown, so it needs that page to exist before the AI Mode
  // popup is shown. Browser tests otherwise create it only when shown (see
  // `InProcessBrowserTest`).
  // TODO(crbug.com/542347163): Remove the inline add-context button variant,
  // which is not planned to launch, along with these tests and this override.
  base::AutoReset<bool> create_popup_webui_on_demand_ =
      omnibox::SetCreatePopupWebUIOnDemandForTesting(false);
};

// TODO(crbug.com/459561205): This test is flaky on Linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_AddContextButtonVisibilityAndClick \
  DISABLED_AddContextButtonVisibilityAndClick
#else
#define MAYBE_AddContextButtonVisibilityAndClick \
  AddContextButtonVisibilityAndClick
#endif
IN_PROC_BROWSER_TEST_F(LocationBarViewAddContextButtonBrowserTest,
                       MAYBE_AddContextButtonVisibilityAndClick) {
  LocationBarView* location_bar_view = GetLocationBarView();
  OmniboxViewViews* omnibox_view = location_bar_view->omnibox_view();
  LocationIconView* location_icon_view =
      location_bar_view->location_icon_view();

  // The "Add Context" button doesn't show up when the Omnibox popup is
  // closed.
  EXPECT_FALSE(location_bar_view->GetOmniboxController()->IsPopupOpen());
  EXPECT_FALSE(location_bar_view->ShouldShowAddContextButton());
  const auto icon_when_closed =
      location_icon_view->GetImageModel(views::Button::STATE_NORMAL);

  // The button needs the AI Mode popup's content, which the deferral creates
  // after the window's first frame. The location icon refreshes on popup state
  // changes and typing, so wait for the content before opening the popup.
  OmniboxPopupAimPresenter* aim_presenter =
      location_bar_view->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(aim_presenter);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return aim_presenter->GetWebUIContent() != nullptr; }));

  ASSERT_NO_FATAL_FAILURE(AllowTabAndImageInputs());

  // The "Add Context" button does show up when the Omnibox popup is open.
  location_bar_view->FocusLocation(/*is_user_initiated=*/true,
                                   /*clear_focus_if_failed=*/false);
  omnibox_view->SetUserText(u"test");
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return location_bar_view->GetOmniboxController()->IsPopupOpen() &&
           location_bar_view->ShouldShowAddContextButton();
  }));
  const auto icon_when_open =
      location_icon_view->GetImageModel(views::Button::STATE_NORMAL);
  EXPECT_NE(icon_when_closed->GetVectorIcon().vector_icon(),
            icon_when_open->GetVectorIcon().vector_icon());

  // Clicking on the "Add Context" button causes
  // `OmniboxContextMenu::RunMenuAt()` to get called.
  bool run_menu_called = false;
  location_bar_view->SetRunOmniboxContextMenuForTesting(
      base::BindLambdaForTesting(
          [&](OmniboxContextMenu*, gfx::Point) { run_menu_called = true; }));

  ui::MouseEvent click_event(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  location_icon_view->OnMousePressed(click_event);

  EXPECT_TRUE(run_menu_called);
}

// TODO(crbug.com/467998506): This test is flaky on Linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_PrefChangesAddContextButtonVisibility \
  DISABLED_PrefChangesAddContextButtonVisibility
#else
#define MAYBE_PrefChangesAddContextButtonVisibility \
  PrefChangesAddContextButtonVisibility
#endif
IN_PROC_BROWSER_TEST_F(LocationBarViewAddContextButtonBrowserTest,
                       MAYBE_PrefChangesAddContextButtonVisibility) {
  LocationBarView* location_bar_view = GetLocationBarView();
  OmniboxViewViews* omnibox_view = location_bar_view->omnibox_view();
  PrefService* prefs = browser()->GetProfile()->GetPrefs();

  // pref is initially true to show the button.
  prefs->SetBoolean(omnibox::kShowAiModeOmniboxButton, true);

  ASSERT_NO_FATAL_FAILURE(AllowTabAndImageInputs());

  // Force "Add content" button to show by focusing and typing.
  location_bar_view->FocusLocation(/*is_user_initiated=*/true,
                                   /*clear_focus_if_failed=*/false);
  omnibox_view->SetUserText(u"test");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return location_bar_view->GetOmniboxController()->IsPopupOpen();
  }));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return location_bar_view->ShouldShowAddContextButton(); }));

  // Set pref to false.
  prefs->SetBoolean(omnibox::kShowAiModeOmniboxButton, false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !location_bar_view->ShouldShowAddContextButton(); }));
  // Set pref to true again.
  prefs->SetBoolean(omnibox::kShowAiModeOmniboxButton, true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return location_bar_view->ShouldShowAddContextButton(); }));
}

namespace {

struct BlockedClipboardUrlTestCase {
  std::string_view test_name;
  std::u16string_view clipboard_text;
};

}  // namespace

class LocationBarViewBlockedClipboardUrlBrowserTest
    : public LocationBarViewBrowserTest,
      public testing::WithParamInterface<BlockedClipboardUrlTestCase> {};

// Tests that non-HTTP(S) schemes (including web-safe schemes such as
// filesystem:, blob:, data:, chrome-extension:, and ws:) are not allowed to be
// opened from middle clicks.
IN_PROC_BROWSER_TEST_P(LocationBarViewBlockedClipboardUrlBrowserTest,
                       MiddleClickPasteAndGoBlocksUnsafeScheme) {
  content::BrowserTestClipboardScope clipboard_scope;
  if (!ui::Clipboard::IsMiddleClickPasteEnabled() ||
      !ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    return;
  }

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL start_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), start_url));

  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kSelection);
    writer.WriteText(GetParam().clipboard_text);
  }

  const ui::MouseEvent middle_click_event(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      base::TimeTicks::Now(), ui::EF_MIDDLE_MOUSE_BUTTON,
      ui::EF_MIDDLE_MOUSE_BUTTON);
  GetLocationBarView()->location_icon_view()->OnMousePressed(
      middle_click_event);

  content::WebContents* const web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_EQ(nullptr, web_contents->GetController().GetPendingEntry());
  EXPECT_EQ(start_url, web_contents->GetVisibleURL());
  EXPECT_EQ(start_url, web_contents->GetLastCommittedURL());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    LocationBarViewBlockedClipboardUrlBrowserTest,
    testing::Values(
        BlockedClipboardUrlTestCase{"File", u"file:///etc/passwd"},
        BlockedClipboardUrlTestCase{"ChromeUI", u"chrome://version"},
        BlockedClipboardUrlTestCase{"ChromeUntrusted",
                                    u"chrome-untrusted://terminal"},
        BlockedClipboardUrlTestCase{
            "ChromeExtension",
            u"chrome-extension://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/"
            u"manifest.json"},
        BlockedClipboardUrlTestCase{
            "ChromeSearch", u"chrome-search://local-ntp/local-ntp.html"},
        BlockedClipboardUrlTestCase{
            "Filesystem", u"filesystem:http://127.0.0.1/temporary/test.html"},
        BlockedClipboardUrlTestCase{
            "Blob",
            u"blob:http://127.0.0.1/550e8400-e29b-41d4-a716-446655440000"},
        BlockedClipboardUrlTestCase{"Data", u"data:text/html,<h1>hi</h1>"},
        BlockedClipboardUrlTestCase{
            "JavascriptFilesystem",
            u"javascript:filesystem:http://127.0.0.1/temporary/test.html"},
        BlockedClipboardUrlTestCase{"JavascriptEmpty", u"javascript:"},
        BlockedClipboardUrlTestCase{"AboutBlank", u"about:blank"},
        BlockedClipboardUrlTestCase{
            "ViewSource", u"view-source:http://127.0.0.1/title1.html"},
        BlockedClipboardUrlTestCase{"Ws", u"ws://127.0.0.1/socket"},
        BlockedClipboardUrlTestCase{"Wss", u"wss://127.0.0.1/socket"},
        BlockedClipboardUrlTestCase{
            "DevTools", u"devtools://devtools/bundled/inspector.html"},
        BlockedClipboardUrlTestCase{"Whitespace", u"   "}),
    [](const testing::TestParamInfo<BlockedClipboardUrlTestCase>& info) {
      return std::string(info.param.test_name);
    });

class LocationBarViewElevatedToolbarBrowserTest
    : public LocationBarViewBrowserTest {
 public:
  LocationBarViewElevatedToolbarBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kPageActionsElevatedToolbar);
  }

  ~LocationBarViewElevatedToolbarBrowserTest() override = default;

 protected:
  LocationBarView* GetLocationBarView() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->GetLocationBarView();
  }

  void EnsureLayout() { views::test::RunScheduledLayout(GetLocationBarView()); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(LocationBarViewElevatedToolbarBrowserTest,
                       LayoutWithElevatedToolbarActiveAndInactive) {
  LocationBarView* location_bar = GetLocationBarView();
  ASSERT_TRUE(location_bar);

  auto* controller = page_actions::PageActionController::From(
      browser()->GetActiveTabInterface());
  ASSERT_TRUE(controller);
  auto* const root_action_item =
      BrowserActions::From(browser())->root_action_item();

  // Hide any default actions to test clean transitions.
  for (views::View* child : location_bar->page_action_container()->children()) {
    if (auto* page_action_view =
            views::AsViewClass<page_actions::PageActionView>(child)) {
      controller->Hide(page_action_view->GetActionId());
    }
  }
  EnsureLayout();

  // Layout when no page actions are visible.
  EXPECT_FALSE(location_bar->page_action_container()->IsCapsuleActive());
  EnsureLayout();

  // Make Zoom page action visible (capsule inactive, not a chip).
  auto* zoom_action = actions::ActionManager::Get().FindAction(
      kActionShowZoomBubble, root_action_item);
  ASSERT_TRUE(zoom_action);
  zoom_action->SetVisible(true);
  zoom_action->SetEnabled(true);
  controller->Show(kActionShowZoomBubble);

  auto* web_contents = browser()->tab_strip_model()->GetActiveWebContents();
  auto* zoom_controller = zoom::ZoomController::FromWebContents(web_contents);
  ASSERT_TRUE(zoom_controller);
  zoom_controller->SetZoomLevel(
      blink::ZoomFactorToZoomLevel(/*zoom_factor=*/1.5));

  EnsureLayout();
  EXPECT_TRUE(location_bar->page_action_container()->GetVisible());
  EXPECT_FALSE(location_bar->page_action_container()->IsCapsuleActive());
  EXPECT_FALSE(location_bar->page_action_container()->IsFirstVisibleViewChip());

  // Make a second action visible (capsule active).
  auto* cookie_action = actions::ActionManager::Get().FindAction(
      kActionShowCookieControls, root_action_item);
  if (cookie_action) {
    cookie_action->SetVisible(true);
    cookie_action->SetEnabled(true);
    controller->Show(kActionShowCookieControls);
    EnsureLayout();
    EXPECT_TRUE(location_bar->page_action_container()->IsCapsuleActive());
  }

  // Test suggestion chip branch when capsule is inactive.
  if (cookie_action) {
    controller->Hide(kActionShowCookieControls);
  }
  controller->ShowSuggestionChip(kActionShowZoomBubble);
  EnsureLayout();
  EXPECT_TRUE(location_bar->page_action_container()->IsFirstVisibleViewChip());
  EXPECT_FALSE(location_bar->page_action_container()->IsCapsuleActive());
}

IN_PROC_BROWSER_TEST_F(LocationBarViewBrowserTest,
                       ContentSettingImageViewUsesSemanticColorId) {
  LocationBarView* location_bar_view = GetLocationBarView();
  ASSERT_TRUE(location_bar_view);

  for (ContentSettingImageView* image_view :
       location_bar_view->GetContentSettingViewsForTest()) {
    EXPECT_EQ(image_view->GetIconColor(),
              ui::ColorVariant(kColorOmniboxActionIcon));
  }
}

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)

// Verifies that the E2E production call chain from OS-level permission changes
// (e.g. system geolocation permission going from blocked to allowed) correctly
// propagates to ContentSettingImageModel::Update() and updates the UI state.
IN_PROC_BROWSER_TEST_F(LocationBarViewBrowserTest,
                       GeolocationSystemPermissionTransitionsUpdateUI) {
  device::ScopedGeolocationOverrider geo_override(0.0, 0.0);
  std::optional<system_permission_settings::ScopedSettingsForTesting>
      system_permission_override;
  system_permission_override.emplace(ContentSettingsType::GEOLOCATION,
                                     /*blocked=*/true);

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url(embedded_test_server()->GetURL("/title1.html"));

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  permissions::PermissionRequestManager::FromWebContents(web_contents)
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::AutoResponseType::ACCEPT_ALL);

  EXPECT_TRUE(content::NavigateToURL(web_contents, url));
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  EXPECT_EQ("received", EvalJs(rfh, R"(
      new Promise(resolve => {
        navigator.geolocation.getCurrentPosition(
            () => resolve('received'), () => resolve('received'));
      });
  )"));

  EXPECT_TRUE(IsContentSettingImageVisible(
      ContentSettingImageModel::ImageType::kGeolocation));

  ContentSettingImageView& icon_view = GetContentSettingImageView(
      ContentSettingImageModel::ImageType::kGeolocation);

  // When OS permission is blocked, it shows the blocked icon message.
  EXPECT_EQ(icon_view.GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_MESSAGE));

  // Transition to allowed.
  system_permission_override.emplace(ContentSettingsType::GEOLOCATION,
                                     /*blocked=*/false);

  // In production, when the OS-level permission changes,
  // `device::GeolocationSystemPermissionManager` notifies its observers.
  // `LocationBarView::OnSystemPermissionUpdated` receives this notification and
  // calls `UpdateContentSettingsIcons()`. We simulate that UI refresh here.
  static_cast<LocationBar*>(GetLocationBarView())->UpdateContentSettingsIcons();

  // The tooltip should update.
  EXPECT_EQ(icon_view.GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_MESSAGE));
}

#endif  // BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
