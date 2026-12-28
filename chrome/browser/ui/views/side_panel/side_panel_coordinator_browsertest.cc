// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/side_panel/side_panel_coordinator.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/icu_test_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/extensions/api/side_panel/side_panel_api.h"
#include "chrome/browser/extensions/api/side_panel/side_panel_service.h"
#include "chrome/browser/extensions/extension_service_test_base.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/test_extension_system.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_window.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/animation/browser_animation_types.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/extensions/extension_action_test_helper.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/side_panel/side_panel_content_proxy.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_observer.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_native_view.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_util.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model_factory.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/animations/side_panel_animations.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/layout/browser_view_layout.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/views/side_panel/side_panel_animation_content_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel_coordinator.h"
#include "chrome/browser/ui/views/side_panel/side_panel_header.h"
#include "chrome/browser/ui/views/side_panel/side_panel_zoom_helper.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/contextual_tasks/public/features.h"
#include "components/crx_file/id_util.h"
#include "components/lens/lens_features.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/permissions/permissions_updater.h"
#include "extensions/common/extension_builder.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/separator.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"

using testing::_;

namespace {

// Creates a basic SidePanelEntry for the given `key` that returns an empty view
// when shown.
std::unique_ptr<SidePanelEntry> CreateEntry(const SidePanelEntry::Key& key) {
  return std::make_unique<SidePanelEntry>(
      key, base::BindRepeating([](SidePanelEntryScope&) {
        return SidePanelNativeView(std::make_unique<views::View>());
      }),
      /*default_content_width_callback=*/base::NullCallback());
}

// Hosts a `views::WebView` tagged with `kSidePanelZoomableWebViewKey` in its
// own widget, the way the side panel hosts the content view of an entry.
class ZoomableWebViewHost {
 public:
  explicit ZoomableWebViewHost(BrowserWindowInterface* browser) {
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_POPUP);
    params.parent = BrowserView::GetBrowserViewForBrowser(browser)
                        ->GetWidget()
                        ->GetNativeView();
    widget_.Init(std::move(params));
    content_ = widget_.SetContentsView(std::make_unique<views::View>());
    web_view_ = content_->AddChildView(
        std::make_unique<views::WebView>(browser->GetProfile()));
    web_view_->SetProperty(kSidePanelZoomableWebViewKey, true);
  }

  views::View* content() { return content_; }
  views::WebView* web_view() { return web_view_; }

  void DeleteWebView() {
    content_->RemoveChildViewT(std::exchange(web_view_, nullptr));
  }

 private:
  views::Widget widget_;
  raw_ptr<views::View> content_;
  raw_ptr<views::WebView> web_view_;
};

}  // namespace

class SidePanelCoordinatorTest : public InProcessBrowserTest {
 public:
  SidePanelCoordinatorTest() = default;

  // Creates `WebContents` that the zoom commands can act on.
  std::unique_ptr<content::WebContents> CreateZoomableContents() {
    std::unique_ptr<content::WebContents> contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(browser()->GetProfile()));
    zoom::ZoomController::CreateForWebContents(contents.get());
    return contents;
  }

  virtual void Init() {
    AddTabToBrowser(GURL("http://foo1.com"));
    AddTabToBrowser(GURL("http://foo2.com"));
    browser()->GetTabStripModel()->ActivateTabAt(0);

    // Add some entries to the first tab.
    auto* registry =
        SidePanelRegistry::From(browser()->GetActiveTabInterface());
    registry->Register(std::make_unique<SidePanelEntry>(
        SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights),
        base::BindRepeating([](SidePanelEntryScope&) {
          return SidePanelNativeView(std::make_unique<views::View>());
        }),
        /*default_content_width_callback=*/base::NullCallback()));

    // Add some entries to the second tab.
    browser()->GetTabStripModel()->ActivateTabAt(1);
    registry = SidePanelRegistry::From(browser()->GetActiveTabInterface());
    registry->Register(std::make_unique<SidePanelEntry>(
        SidePanelEntry::Key(SidePanelEntry::Id::kLens),
        base::BindRepeating([](SidePanelEntryScope&) {
          return SidePanelNativeView(std::make_unique<views::View>());
        }),
        /*default_content_width_callback=*/base::NullCallback()));

    // Add a kLensOverlayResults entry to the contextual registry for the second
    // tab.
    registry->Register(std::make_unique<SidePanelEntry>(
        SidePanelEntry::Key(SidePanelEntry::Id::kLensOverlayResults),
        base::BindRepeating([](SidePanelEntryScope&) {
          return SidePanelNativeView(std::make_unique<views::View>());
        }),
        /*open_in_new_tab_url_callback=*/base::NullCallback(),
        base::BindRepeating([]() {
          return std::unique_ptr<ui::MenuModel>(
              new ui::SimpleMenuModel(nullptr));
        }),
        /*default_content_width_callback=*/base::NullCallback()));
    registry->Register(std::make_unique<SidePanelEntry>(
        SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights),
        base::BindRepeating([](SidePanelEntryScope&) {
          return SidePanelNativeView(std::make_unique<views::View>());
        }),
        /*default_content_width_callback=*/base::NullCallback()));

    coordinator()->SetNoDelaysForTesting(true);
  }

  void SetUpPinningTest() {
    content::WebContents* const web_contents =
        browser()->GetTabStripModel()->GetWebContentsAt(0);
    auto* const registry = SidePanelRegistry::GetDeprecated(web_contents);
    registry->Register(std::make_unique<SidePanelEntry>(
        SidePanelEntry::Key(SidePanelEntry::Id::kAboutThisSite),
        base::BindRepeating([](SidePanelEntryScope&) {
          return SidePanelNativeView(std::make_unique<views::View>());
        }),
        /*default_content_width_callback=*/base::NullCallback()));
  }

  void VerifyEntryExistenceAndValue(std::optional<SidePanelEntry*> entry,
                                    SidePanelEntry::Id id) {
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry.value()->key().id(), id);
  }

  void VerifyEntryExistenceAndValue(std::optional<SidePanelEntry*> entry,
                                    const SidePanelEntry::Key& key) {
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry.value()->key(), key);
  }

  void VerifyEntryExistenceAndValue(std::optional<SidePanelEntry::Id> entry,
                                    SidePanelEntry::Id id) {
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry.value(), id);
  }

  SidePanel* GetSidePanel(BrowserWindowInterface* browser = nullptr) {
    if (!browser) {
      browser = this->browser();
    }
    return BrowserView::GetBrowserViewForBrowser(browser)->side_panel();
  }

  SidePanelHeader* GetHeader() {
    return GetSidePanel()->GetHeaderView<SidePanelHeader>();
  }

  std::u16string_view GetTitleText() {
    return GetHeader()->panel_title()->GetText();
  }

  void AddTabToBrowser(const GURL& tab_url) {
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), tab_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

 protected:
  void WaitForExtensionsContainerAnimation() {
    WaitForInitialWebUIToolbar(browser());
    ExtensionActionTestHelper::Create(browser())
        ->WaitForExtensionsContainerLayout();
  }

  void ClickButton(views::Button* button) {
    views::test::ButtonTestApi(button).NotifyClick(ui::MouseEvent(
        ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
        base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  }

  SidePanelEntry::Key GetKeyForExtension(const extensions::ExtensionId& id) {
    return SidePanelEntry::Key(SidePanelEntry::Id::kExtension, id);
  }

  SidePanelRegistry* GetActiveTabRegistry() {
    return SidePanelRegistry::From(browser()->GetActiveTabInterface());
  }

  int GetTabIdAt(int index) {
    return sessions::SessionTabHelper::IdForTab(
               browser()->GetTabStripModel()->GetWebContentsAt(index))
        .id();
  }

  // Calls chrome.sidePanel.setOptions() for the given `extension`, `path` and
  // `enabled` and returns when the API call is complete.
  void RunSetOptions(const extensions::Extension& extension,
                     std::optional<int> tab_id,
                     std::optional<std::string> path,
                     bool enabled) {
    auto function =
        base::MakeRefCounted<extensions::SidePanelSetOptionsFunction>();
    function->set_extension(&extension);

    std::string tab_id_arg =
        tab_id.has_value() ? base::StringPrintf(R"("tabId":%d,)", *tab_id) : "";
    std::string path_arg =
        path.has_value() ? base::StringPrintf(R"("path":"%s",)", path->c_str())
                         : "";
    std::string args =
        base::StringPrintf(R"([{%s%s"enabled":%s}])", tab_id_arg.c_str(),
                           path_arg.c_str(), base::ToString(enabled));
    EXPECT_TRUE(extensions::api_test_utils::RunFunction(
        function.get(), args, browser()->GetProfile()))
        << function->GetError();
  }

  scoped_refptr<const extensions::Extension> LoadSidePanelExtension(
      const std::string& name) {
    scoped_refptr<const extensions::Extension> extension =
        extensions::ExtensionBuilder(name)
            .SetLocation(extensions::mojom::ManifestLocation::kInternal)
            .SetManifestVersion(3)
            .AddAPIPermission("sidePanel")
            .Build();

    extensions::PermissionsUpdater(browser()->GetProfile())
        .GrantActivePermissions(extension.get());
    extensions::ExtensionRegistrar::Get(browser()->GetProfile())
        ->AddExtension(extension);

    return extension;
  }

  scoped_refptr<const extensions::Extension> AddExtensionWithSidePanel(
      const std::string& name,
      std::optional<int> tab_id) {
    scoped_refptr<const extensions::Extension> extension =
        LoadSidePanelExtension(name);
    // Set a global panel with the path to the side panel to use.
    RunSetOptions(*extension, tab_id,
                  /*path=*/"panel.html",
                  /*enabled=*/true);
    return extension;
  }

  SidePanelUI* coordinator() { return SidePanelUI::From(browser()); }

  SidePanelRegistry* global_registry() {
    return SidePanelRegistry::From(browser());
  }

  SidePanelRegistry* contextual_registry(int index) {
    return SidePanelRegistry::From(
        browser()->GetTabStripModel()->GetTabAtIndex(index));
  }
};

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, TestSidePanelUI) {
  Init();
  EXPECT_EQ(SidePanelUI::From(browser()), coordinator());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, ToggleSidePanel) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  EXPECT_TRUE(GetSidePanel()->GetVisible());

  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  EXPECT_FALSE(GetSidePanel()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, VerifyFocusOrder) {
  Init();
  coordinator()->DisableAnimationsForTesting();
  coordinator()->Show(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
  SidePanel* side_panel = GetSidePanel();
  auto children_in_focus_order = side_panel->GetChildrenFocusList();
  auto resize_it =
      std::find(children_in_focus_order.begin(), children_in_focus_order.end(),
                side_panel->resize_area_for_testing());
  EXPECT_NE(resize_it, children_in_focus_order.end());
  auto header_it = std::find(children_in_focus_order.begin(),
                             children_in_focus_order.end(), GetHeader());
  EXPECT_NE(header_it, children_in_focus_order.end());
  auto content_it =
      std::find(children_in_focus_order.begin(), children_in_focus_order.end(),
                side_panel->GetContentParentView());
  EXPECT_NE(content_it, children_in_focus_order.end());
  // Verify the order is resize area -> header -> content.
  EXPECT_LT(resize_it, header_it);
  EXPECT_LT(header_it, content_it);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, OpenWhileClosing) {
  Init();

  class SidePanelEntryObserverFuture : public SidePanelEntryObserver {
   public:
    explicit SidePanelEntryObserverFuture(SidePanelEntry* entry)
        : entry_(entry) {
      entry_->AddObserver(this);
    }

    ~SidePanelEntryObserverFuture() override { entry_->RemoveObserver(this); }

    void OnEntryShown(SidePanelEntry* entry) override {
      shown_future_.SetValue();
    }
    void OnEntryHideCancelled(SidePanelEntry* entry) override {
      hide_cancelled_future_.SetValue();
    }

    bool WaitForShown() { return shown_future_.WaitAndClear(); }
    bool WaitForHideCancelled() {
      return hide_cancelled_future_.WaitAndClear();
    }

   private:
    raw_ptr<SidePanelEntry> entry_;
    base::test::TestFuture<void> shown_future_;
    base::test::TestFuture<void> hide_cancelled_future_;
  };

  auto* entry = global_registry()->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
  ASSERT_TRUE(entry);

  SidePanelEntryObserverFuture observer(entry);

  // Wait for the side panel to be visible and fully shown.
  coordinator()->Show(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
  EXPECT_TRUE(observer.WaitForShown());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetSidePanel()->state() == SidePanel::State::kOpen; }));

  // Closing the side panel is asynchronous.
  coordinator()->Close();
  EXPECT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);

  // Opening the same entry should cancel the close.
  coordinator()->Show(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
  EXPECT_TRUE(observer.WaitForHideCancelled());
  auto state = GetSidePanel()->state();
  EXPECT_TRUE(state == SidePanel::State::kOpen ||
              state == SidePanel::State::kOpening);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, OpenAndCloseWithoutAnimation) {
  coordinator()->DisableAnimationsForTesting();
  Init();
  // Since there is no animation opening/closing the side-panel should be
  // synchronous.
  coordinator()->Show(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
  EXPECT_EQ(GetSidePanel()->state(), SidePanel::State::kOpen);

  coordinator()->Close();
  EXPECT_EQ(GetSidePanel()->state(), SidePanel::State::kClosed);
}

// Entries have no zoomable `views::WebView` unless they tag one, so the zoom
// commands keep acting on the active tab while such an entry is showing.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       EntriesAreNotZoomableByDefault) {
  coordinator()->DisableAnimationsForTesting();
  Init();
  coordinator()->Show(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
  ASSERT_EQ(GetSidePanel()->state(), SidePanel::State::kOpen);

  EXPECT_FALSE(coordinator()->GetFocusedZoomableContents());
}

// The zoom helper follows the `WebContents` hosted by the zoomable
// `views::WebView` without being told when they are swapped.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ZoomHelperFollowsWebContentsOfZoomableWebView) {
  std::unique_ptr<content::WebContents> contents = CreateZoomableContents();
  std::unique_ptr<content::WebContents> other_contents =
      CreateZoomableContents();
  ZoomableWebViewHost host(browser());
  host.web_view()->SetWebContents(contents.get());

  SidePanelZoomHelper helper(*browser());
  helper.SetShowingContent(host.content());
  EXPECT_EQ(contents.get(), helper.web_contents());

  host.web_view()->SetWebContents(other_contents.get());
  EXPECT_EQ(other_contents.get(), helper.web_contents());

  host.web_view()->SetWebContents(nullptr);
  EXPECT_FALSE(helper.web_contents());

  host.web_view()->SetWebContents(contents.get());
  EXPECT_EQ(contents.get(), helper.web_contents());

  // Once the content is no longer showing, its `WebContents` are not followed.
  helper.SetShowingContent(nullptr);
  EXPECT_FALSE(helper.web_contents());
  host.web_view()->SetWebContents(other_contents.get());
  EXPECT_FALSE(helper.web_contents());
}

// Only a `views::WebView` tagged with `kSidePanelZoomableWebViewKey` is
// followed.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ZoomHelperIgnoresWebViewThatIsNotZoomable) {
  std::unique_ptr<content::WebContents> contents = CreateZoomableContents();
  ZoomableWebViewHost host(browser());
  host.web_view()->ClearProperty(kSidePanelZoomableWebViewKey);
  host.web_view()->SetWebContents(contents.get());

  SidePanelZoomHelper helper(*browser());
  helper.SetShowingContent(host.content());
  EXPECT_FALSE(helper.web_contents());
  EXPECT_FALSE(helper.GetFocusedZoomableContents());
}

// The zoomable `views::WebView` can be deleted while its content is showing.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ZoomHelperStopsFollowingDeletedWebView) {
  std::unique_ptr<content::WebContents> contents = CreateZoomableContents();
  ZoomableWebViewHost host(browser());
  host.web_view()->SetWebContents(contents.get());

  SidePanelZoomHelper helper(*browser());
  helper.SetShowingContent(host.content());
  ASSERT_EQ(contents.get(), helper.web_contents());

  host.DeleteWebView();
  EXPECT_FALSE(helper.web_contents());
  EXPECT_FALSE(helper.GetFocusedZoomableContents());
}

// The zoom commands may be targeting the `WebContents` of the zoomable
// `views::WebView`, so they are refreshed when those are destroyed.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ZoomHelperRefreshesCommandsWhenContentsDestroyed) {
  std::unique_ptr<content::WebContents> contents = CreateZoomableContents();
  ZoomableWebViewHost host(browser());
  host.web_view()->SetWebContents(contents.get());

  SidePanelZoomHelper helper(*browser());
  helper.SetShowingContent(host.content());
  ASSERT_EQ(contents.get(), helper.web_contents());

  // The active tab is at its default zoom, so resetting the zoom is disabled.
  // Enable it by hand to tell whether the zoom commands get refreshed.
  auto* const command_controller =
      chrome::BrowserCommandController::From(browser());
  ASSERT_FALSE(command_controller->IsCommandEnabled(IDC_ZOOM_NORMAL));
  command_controller->UpdateCommandEnabled(IDC_ZOOM_NORMAL, true);

  contents.reset();
  EXPECT_FALSE(helper.web_contents());
  EXPECT_FALSE(helper.GetFocusedZoomableContents());
  EXPECT_FALSE(command_controller->IsCommandEnabled(IDC_ZOOM_NORMAL));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, ChangeSidePanelWidth) {
  Init();
  // Set side panel to left-aligned so positive resize increments mean an
  // increase in side panel width.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  coordinator()->DisableAnimationsForTesting();

  const int min_side_panel_width = GetSidePanel()->GetMinimumSize().width();

  // Set the browser width so that two thirds of the browser would be larger
  // than the minimum side panel width.
  gfx::Rect original_browser_bounds(
      BrowserView::GetBrowserViewForBrowser(browser())->GetBounds());
  gfx::Rect new_bounds(original_browser_bounds);
  new_bounds.set_width(min_side_panel_width * 3);
  // Explicitly restore the browser window on ChromeOS, as it would otherwise
  // be maximized and the SetBounds call would be a no-op.
#if BUILDFLAG(IS_CHROMEOS)
  BrowserView::GetBrowserViewForBrowser(browser())->Restore();
#endif
  BrowserView::GetBrowserViewForBrowser(browser())->SetBounds(new_bounds);

  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  int browser_width = BrowserView::GetBrowserViewForBrowser(browser())
                          ->GetLocalBounds()
                          .width();
  int two_thirds_browser_width = browser_width * 2 / 3;
  // Select a starting width less than the min width.
  const int starting_width = min_side_panel_width - 1;
  GetSidePanel()->SetPanelWidth(starting_width);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  // Verify the side panel will is at the min width.
  EXPECT_EQ(GetSidePanel()->width(), min_side_panel_width);

  // Increment the side panel width so that it is larger than the min width but
  // less than two thirds of the browser width.
  int increment = (two_thirds_browser_width - min_side_panel_width) / 2;
  GetSidePanel()->OnResize(increment, true);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  // Verify the side panel is at its preferred width.
  EXPECT_EQ(GetSidePanel()->width(),
            GetSidePanel()->GetPreferredSize().width());

  // Increment the side panel width so that it is larger than two thirds of the
  // browser width.
  increment = (two_thirds_browser_width + 1) - GetSidePanel()->width();
  GetSidePanel()->OnResize(increment, true);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  // Verify the side panel width is capped at two thirds of the browser width.
  EXPECT_EQ(GetSidePanel()->width(), two_thirds_browser_width);
}
// TODO(crbug.com/384507412): Flaky on Linux and ChromeOS.
// Disabled due to new, better layout logic. New tests need to be written.
// These have a tendency to fail on CI because they are highly dependent on e.g.
// the size of the display on the bot.
#define MAYBE_ChangeSidePanelWidthNarrowWindow \
  DISABLED_ChangeSidePanelWidthNarrowWindow
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       MAYBE_ChangeSidePanelWidthNarrowWindow) {
  Init();
  // Set side panel to left-aligned so positive resize increments mean an
  // increase in side panel width.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  coordinator()->DisableAnimationsForTesting();

  const int min_side_panel_width = GetSidePanel()->GetMinimumSize().width();

  // Set the browser width so that two thirds of the browser would be larger
  // than the minimum side panel width.
  gfx::Rect original_browser_bounds(
      BrowserView::GetBrowserViewForBrowser(browser())->GetBounds());
  gfx::Rect new_bounds(original_browser_bounds);
  new_bounds.set_width((min_side_panel_width - 3) * 3 / 2);
  // Explicitly restore the browser window on ChromeOS, as it would otherwise
  // be maximized and the SetBounds call would be a no-op.
#if BUILDFLAG(IS_CHROMEOS)
  BrowserView::GetBrowserViewForBrowser(browser())->Restore();
#endif
  BrowserView::GetBrowserViewForBrowser(browser())->SetBounds(new_bounds);

  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  int browser_width = BrowserView::GetBrowserViewForBrowser(browser())
                          ->GetLocalBounds()
                          .width();
  int two_thirds_browser_width = browser_width * 2 / 3;
  EXPECT_GT(min_side_panel_width, two_thirds_browser_width);

  // Set the side panel width to be less than the min side panel width.
  GetSidePanel()->SetPanelWidth(min_side_panel_width - 1);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  // Verify the side panel width is the minimum width and is greater than two
  // thirds of the browser width.
  EXPECT_GT(GetSidePanel()->width(), two_thirds_browser_width);
  EXPECT_EQ(GetSidePanel()->width(), min_side_panel_width);

  // Set the side panel width to be larger than the min side panel width.
  GetSidePanel()->SetPanelWidth(min_side_panel_width + 1);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  // Verify the side panel width is is the minimum width.
  EXPECT_EQ(GetSidePanel()->width(), min_side_panel_width);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ChangeSidePanelWidthRightAlign) {
  Init();
  // Set side panel to right-aligned
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  const int starting_width = 500;
  GetSidePanel()->SetPanelWidth(starting_width);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  EXPECT_EQ(GetSidePanel()->width(), starting_width);

  const int increment = 50;
  GetSidePanel()->OnResize(increment, true);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  // Verify positive increments reduce the side panel width
  EXPECT_EQ(GetSidePanel()->width(), starting_width - increment);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, ChangeSidePanelWidthMaxMin) {
  Init();
  // Set side panel to left-aligned so positive resize increments mean an
  // increase in side panel width.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  coordinator()->DisableAnimationsForTesting();

  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  const int starting_width = 500;
  auto* const side_panel = GetSidePanel();
  side_panel->SetPanelWidth(starting_width);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  EXPECT_EQ(side_panel->width(), starting_width);

  // Use an increment large enough to hit side panel and browser contents
  // minimum width constraints.
  const int large_increment = 1000000000;
  side_panel->OnResize(large_increment, true);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  const int browser_width = BrowserView::GetBrowserViewForBrowser(browser())
                                ->GetLocalBounds()
                                .width();
  const int two_thirds_browser_width = browser_width * 2 / 3;
  const int expected_width =
      std::max(two_thirds_browser_width, side_panel->GetMinimumSize().width());
  EXPECT_EQ(expected_width, side_panel->width());

  // the web contents width will either be it's min width or 1/3 the browser
  // width minus the side panel separator width.
  const int web_contents_width =
      std::max(BrowserViewLayout::kContentsContainerMinimumWidth,
               (browser_width - two_thirds_browser_width -
                GetLayoutConstant(LayoutConstant::kSidePanelInset)));
  EXPECT_EQ(BrowserView::GetBrowserViewForBrowser(browser())
                ->GetContentsView()
                ->width(),
            web_contents_width);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ChangeSidePanelWidthMaxMinWithSplitView) {
  Init();

  // Create split view.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  browser()->GetTabStripModel()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Set side panel to left-aligned so positive resize increments mean an
  // increase in side panel width.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  coordinator()->DisableAnimationsForTesting();

  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kReadAnything),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  const int starting_width = 500;
  GetSidePanel()->SetPanelWidth(starting_width);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  EXPECT_EQ(GetSidePanel()->width(), starting_width);

  // Use an increment large enough to hit side panel and browser contents
  // minimum width constraints.
  const int large_increment = 1000000000;
  GetSidePanel()->OnResize(large_increment, true);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  const int browser_width = BrowserView::GetBrowserViewForBrowser(browser())
                                ->GetLocalBounds()
                                .width();
  const int two_thirds_browser_width = browser_width * 2 / 3;
  const int expected_side_panel_width = std::max(
      two_thirds_browser_width, GetSidePanel()->GetMinimumSize().width());
  EXPECT_EQ(expected_side_panel_width, GetSidePanel()->width());
  MultiContentsView* multi_contents_view =
      BrowserView::GetBrowserViewForBrowser(browser())->multi_contents_view();
  const int expected_multi_contents_width =
      std::max(BrowserViewLayout::kContentsContainerMinimumWidth +
                   views::Separator::kThickness - 1,
               browser_width - two_thirds_browser_width);
  EXPECT_EQ(multi_contents_view->width(), expected_multi_contents_width);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, ChangeSidePanelWidthRTL) {
  Init();
  // Set side panel to right-aligned
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);
  auto* const side_panel = GetSidePanel();
  const int starting_width = 500;
  const int increment = 20;
  {
    // Set UI direction to LTR
    base::i18n::ScopedRTLForTesting scoped_rtl(false);
    coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                          SidePanelOpenTrigger::kPinnedEntryToolbarButton);
    side_panel->SetPanelWidth(starting_width);
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
    EXPECT_EQ(side_panel->width(), starting_width);

    side_panel->OnResize(increment, true);
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
    EXPECT_EQ(side_panel->width(), starting_width - increment);
  }

  {
    // Set UI direction to RTL
    base::i18n::ScopedRTLForTesting scoped_rtl(true);
    side_panel->SetPanelWidth(starting_width);
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
    EXPECT_EQ(side_panel->width(), starting_width);

    side_panel->OnResize(increment, true);
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
    EXPECT_EQ(side_panel->width(), starting_width + increment);
  }
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, ChangeSidePanelAlignment) {
  Init();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);
  EXPECT_TRUE(GetSidePanel()->IsRightAligned());
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);

  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  EXPECT_FALSE(GetSidePanel()->IsRightAligned());
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, SidePanelAlignmentOverrides) {
  Init();
  PrefService* prefs = BrowserView::GetBrowserViewForBrowser(browser())
                           ->GetProfile()
                           ->GetPrefs();

  // Verify default alignment without overrides (defaults to right).
  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);
  GetSidePanel()->UpdateHorizontalAlignment(
      SidePanelEntryKey(SidePanelEntryId::kReadingList));
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);

  // Verify overridden panels use their overrides despite the default pref.
  // Glic is kRight.
  GetSidePanel()->UpdateHorizontalAlignment(
      SidePanelEntryKey(SidePanelEntryId::kGlic));
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);

  // Toggle the default pref and verify glic alignment is unchanged.
  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);

  GetSidePanel()->UpdateHorizontalAlignment(
      SidePanelEntryKey(SidePanelEntryId::kReadingList));
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);

  GetSidePanel()->UpdateHorizontalAlignment(
      SidePanelEntryKey(SidePanelEntryId::kGlic));
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);

  // Verify changes to glic only apply to that feature.
  base::DictValue new_overrides;
  new_overrides.Set(SidePanelEntryIdToString(SidePanelEntryId::kGlic), false);
  prefs->Set(prefs::kSidePanelAlignmentOverrides,
             base::Value(std::move(new_overrides)));

  GetSidePanel()->UpdateHorizontalAlignment(
      SidePanelEntryKey(SidePanelEntryId::kReadingList));
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);

  GetSidePanel()->UpdateHorizontalAlignment(
      SidePanelEntryKey(SidePanelEntryId::kGlic));
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
}

class SidePanelCoordinatorContextualTasksDefaultRightTest
    : public SidePanelCoordinatorTest,
      public testing::WithParamInterface<bool> {
 public:
  SidePanelCoordinatorContextualTasksDefaultRightTest() {
    scoped_feature_list_.InitWithFeatureState(
        contextual_tasks::kContextualTasksSidePanelDefaultRight, GetParam());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(SidePanelCoordinatorContextualTasksDefaultRightTest,
                       ContextualTasksDefaultAlignment) {
  Init();
  PrefService* prefs = BrowserView::GetBrowserViewForBrowser(browser())
                           ->GetProfile()
                           ->GetPrefs();
  const SidePanel::HorizontalAlignment expected_default_alignment =
      GetParam() ? SidePanel::HorizontalAlignment::kRight
                 : SidePanel::HorizontalAlignment::kLeft;

  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);
  GetSidePanel()->UpdateHorizontalAlignment(
      SidePanelEntryKey(SidePanelEntryId::kContextualTasks));
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(), expected_default_alignment);

  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  GetSidePanel()->UpdateHorizontalAlignment(
      SidePanelEntryKey(SidePanelEntryId::kContextualTasks));
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(), expected_default_alignment);

  base::DictValue new_overrides;
  new_overrides.Set(
      SidePanelEntryIdToString(SidePanelEntryId::kContextualTasks),
      !GetParam());
  prefs->Set(prefs::kSidePanelAlignmentOverrides,
             base::Value(std::move(new_overrides)));

  GetSidePanel()->UpdateHorizontalAlignment(
      SidePanelEntryKey(SidePanelEntryId::kContextualTasks));
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            GetParam() ? SidePanel::HorizontalAlignment::kLeft
                       : SidePanel::HorizontalAlignment::kRight);
}

INSTANTIATE_TEST_SUITE_P(All,
                         SidePanelCoordinatorContextualTasksDefaultRightTest,
                         testing::Bool());

// Verify that right and left alignment works the same as when in LTR mode.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, ChangeSidePanelAlignmentRTL) {
  Init();
  // Forcing the language to hebrew causes the ui to enter RTL mode.
  base::test::ScopedRestoreICUDefaultLocale scoped_locale_("he");

  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);
  EXPECT_TRUE(GetSidePanel()->IsRightAligned());
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);

  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  EXPECT_FALSE(GetSidePanel()->IsRightAligned());
  EXPECT_EQ(GetSidePanel()->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SidePanelToggleWithEntriesTest) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  // Show reading list sidepanel.
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  EXPECT_TRUE(GetSidePanel()->GetVisible());

  // Toggle reading list sidepanel to close.
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  EXPECT_FALSE(GetSidePanel()->GetVisible());

  // Toggling reading list followed by bookmarks shows the reading list side
  // panel followed by the bookmarks side panel.
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, ShowOpensSidePanel) {
  Init();
  coordinator()->Show(SidePanelEntry::Id::kBookmarks);
  EXPECT_TRUE(GetSidePanel()->GetVisible());

  // Verify that bookmarks is selected.
  EXPECT_EQ(GetTitleText(),
            l10n_util::GetStringUTF16(IDS_BOOKMARK_MANAGER_TITLE));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ChangesTitleWhenActionItemChanges) {
  Init();
  SidePanelEntry* entry = global_registry()->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
  EXPECT_FALSE(coordinator()->IsSidePanelShowing());

  coordinator()->Show(SidePanelEntry::Id::kBookmarks);
  // Bookmarks is showing and selected.
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  EXPECT_EQ(GetTitleText(),
            l10n_util::GetStringUTF16(IDS_BOOKMARK_MANAGER_TITLE));

  actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
      kActionSidePanelShowBookmarks,
      BrowserActions::From(browser())->root_action_item());

  // Update the action item text.
  const std::u16string new_title = u"New Bookmarks title";
  action_item->SetText(new_title);

  // Side panel title is updated.
  EXPECT_EQ(GetTitleText(), new_title);

  // Set property to hide the title and update again.
  entry->SetProperty(kShouldShowTitleInSidePanelHeaderKey, false);
  const std::u16string ignored_title = u"Ignored title";
  action_item->SetText(ignored_title);

  // Side panel title is empty as it's not shown.
  EXPECT_EQ(GetTitleText(), u"");
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SwapBetweenTabsWithBookmarksOpen) {
  Init();
  // Verify side panel opens to kBookmarks by default.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);

  // Verify switching tabs does not change side panel visibility or entry seen
  // if it is in the global registry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SwapBetweenTabsWithReadingListOpen) {
  Init();
  // Open side panel and switch to kReadingList and verify the active entry is
  // updated.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kBookmarks);
  coordinator()->Show(SidePanelEntry::Id::kReadingList);

  // Verify switching tabs does not change entry seen if it is in the global
  // registry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  EXPECT_EQ(coordinator()->GetCurrentEntryId(),
            SidePanelEntry::Id::kReadingList);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, ContextualEntryDeregistered) {
  Init();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);

  // Verify the first tab has kShoppingInsights.
  tabs::TabInterface* tab = BrowserView::GetBrowserViewForBrowser(browser())
                                ->browser()
                                ->GetTabStripModel()
                                ->GetTabAtIndex(0);
  SidePanelRegistry* registry = SidePanelRegistry::From(tab);
  SidePanelEntryKey key(SidePanelEntry::Id::kShoppingInsights);

  EXPECT_TRUE(registry->GetEntryForKey(key));
  registry->Deregister(key);
  EXPECT_FALSE(registry->GetEntryForKey(key));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ContextualEntryDeregisteredWhileVisible) {
  Init();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kReadingList);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);

  // Verify the first tab's registry does not have an active entry.
  tabs::TabInterface* tab = BrowserView::GetBrowserViewForBrowser(browser())
                                ->browser()
                                ->GetTabStripModel()
                                ->GetTabAtIndex(0);
  SidePanelRegistry* tab_registry = SidePanelRegistry::From(tab);
  SidePanelEntryKey key(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(tab_registry->GetActiveEntry().has_value());

  // Show an entry from the first tab's registry
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  VerifyEntryExistenceAndValue(tab_registry->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);

  // Deregister kShoppingInsights from the first tab.
  tab_registry->Deregister(key);

  // Verify the panel is no longer showing.
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(tab_registry->GetActiveEntry().has_value());
}

// Test that the side panel closes if a contextual entry is deregistered while
// visible when no global entries have been shown since the panel was opened.
IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    ContextualEntryDeregisteredWhileVisibleClosesPanelIfNoLastSeenGlobalEntryExists) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());

  // Verify the first tab's registry has an active entry.
  tabs::TabInterface* tab = BrowserView::GetBrowserViewForBrowser(browser())
                                ->browser()
                                ->GetTabStripModel()
                                ->GetTabAtIndex(0);
  SidePanelRegistry* tab_registry = SidePanelRegistry::From(tab);
  SidePanelEntryKey key(SidePanelEntry::Id::kShoppingInsights);
  VerifyEntryExistenceAndValue(tab_registry->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);

  // Deregister kShoppingInsights from the first tab.
  tab_registry->Deregister(key);
  EXPECT_FALSE(tab_registry->GetEntryForKey(key));

  // Verify the panel closes.
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(tab_registry->GetActiveEntry().has_value());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, ShowContextualEntry) {
  Init();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SwapBetweenTwoContextualEntryWithTheSameId) {
  Init();
  // Open shopping insights for the first tab.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kReadingList);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);

  // Switch to the second tab and open shopping insights.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadingList)));
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kShoppingInsights)));

  // Switch back to the first tab.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kShoppingInsights)));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SwapBetweenTabsAfterNavigatingToContextualEntry) {
  Init();
  // Open side panel and verify it opens to kBookmarks by default.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kBookmarks);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to a different global entry and verify the active entry is updated.
  coordinator()->Show(SidePanelEntry::Id::kReadingList);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to a contextual entry and verify the active entry is updated.
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to a tab where this contextual entry is not available and verify we
  // fall back to the last seen global entry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadingList)));

  // Switch back to the tab where the contextual entry was visible and verify it
  // is shown.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kShoppingInsights)));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       TogglePanelWithContextualEntryShowing) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  // Open side panel and verify it opens to kBookmarks by default.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kBookmarks);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntry::Id::kBookmarks)));

  // Switch to a different global entry and verify the active entry is updated.
  coordinator()->Show(SidePanelEntry::Id::kReadingList);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
  EXPECT_EQ(coordinator()->GetCurrentEntryId(),
            SidePanelEntry::Id::kReadingList);

  // Switch to a contextual entry and verify the active entry is updated.
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
  EXPECT_EQ(coordinator()->GetCurrentEntryId(),
            SidePanelEntry::Id::kShoppingInsights);

  // Close the side panel.
  coordinator()->Close();
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       TogglePanelWithGlobalEntryShowingWithTabSwitch) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  // Open side panel and verify it opens to kBookmarks by default.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kBookmarks);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to a contextual entry and verify the active entry is updated.
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kBookmarks);
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
  EXPECT_EQ(coordinator()->GetCurrentEntryId(),
            SidePanelEntry::Id::kShoppingInsights);

  // Switch to a global entry and verify the active entry is updated.
  coordinator()->Show(SidePanelEntry::Id::kReadingList);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
  EXPECT_EQ(coordinator()->GetCurrentEntryId(),
            SidePanelEntry::Id::kReadingList);

  // Close the side panel and verify the active entries are reset.
  coordinator()->Close();
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to another tab and open a contextual entry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(1)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_EQ(coordinator()->GetCurrentEntryId(),
            SidePanelEntry::Id::kShoppingInsights);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       TogglePanelWithContextualEntryShowingWithTabSwitch) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  // Open side panel and verify it opens to kBookmarks by default.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kBookmarks);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to a contextual entry and verify the active entry is updated.
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kBookmarks);
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
  EXPECT_EQ(coordinator()->GetCurrentEntryId(),
            SidePanelEntry::Id::kShoppingInsights);

  // Close the side panel and verify the active entries are reset.
  coordinator()->Close();
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to another tab, open the side panel, and verify the active entries
  // are as expected.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kBookmarks);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Close the side panel and verify the active entries.
  coordinator()->Close();
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
}

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    SwitchBetweenTabWithGlobalEntryAndTabWithLastActiveContextualEntry) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  // Open side panel to kBookmarks.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kBookmarks);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to another global entry and verify the active entry is updated.
  coordinator()->Show(SidePanelEntry::Id::kReadingList);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to another tab and open a contextual entry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(1)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);

  // Close the side panel and verify active entries.
  coordinator()->Close();
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch back to the first tab and open the side panel.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch back to the second tab and verify the active entries.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Close the side panel and verify the active entries.
  coordinator()->Close();
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SwitchBetweenTabWithContextualEntryAndTabWithNoEntry) {
  Init();
  // Open side panel to contextual entry and verify.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to another tab and verify the side panel is closed.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch back to the tab with the contextual entry open and verify the side
  // panel is then open.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
}

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    SwitchBetweenTabWithContextualEntryAndTabWithNoEntryWhenThereIsALastActiveGlobalEntry) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kBookmarks);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  coordinator()->Close();
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Open side panel to contextual entry and verify.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to another tab and verify the side panel is closed.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch back to the tab with the contextual entry open and verify the side
  // panel is then open.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SwitchBackToTabWithPreviouslyVisibleContextualEntry) {
  Init();
  // Open side panel to contextual entry and verify.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to a global entry and verify the contextual entry is no longer
  // active.
  coordinator()->Show(SidePanelEntry::Id::kReadingList);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to a different tab and verify state.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch back to the original tab and verify the contextual entry is not
  // active or showing.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  EXPECT_FALSE(contextual_registry(0)->GetActiveEntry().has_value());
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SwitchBackToTabWithContextualEntryAfterClosingGlobal) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  // Open side panel to contextual entry and verify.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Switch to another tab and verify the side panel is closed.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Open a global entry and verify.
  coordinator()->Show(SidePanelEntry::Id::kReadingList);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Verify the panel closes but the first tab still has an active entry.
  coordinator()->Close();
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());

  // Verify returning to the first tab reopens the side panel to the active
  // contextual entry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               SidePanelEntry::Id::kShoppingInsights);
  EXPECT_FALSE(contextual_registry(1)->GetActiveEntry().has_value());
}

// Verify that side panels maintain individual widths when the
// #side-panel-resizing flag is enabled. In this case, the bookmarks and reading
// list side panels should be able to have independent widths.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, SidePanelWidthPreference) {
  Init();
  ASSERT_TRUE(BrowserView::GetBrowserViewForBrowser(browser()));
  SidePanel* side_panel = GetSidePanel();
  ASSERT_TRUE(side_panel);

  PrefService* prefs = BrowserView::GetBrowserViewForBrowser(browser())
                           ->browser()
                           ->GetProfile()
                           ->GetPrefs();
  auto& dict = prefs->GetDict(prefs::kSidePanelIdToWidth);
  const std::string bookmarks_side_panel_id =
      SidePanelEntryIdToString(SidePanelEntry::Id::kBookmarks);
  const std::string reading_list_side_panel_id =
      SidePanelEntryIdToString(SidePanelEntry::Id::kReadingList);

  // Verify both side panels do not have a stored width value.
  EXPECT_FALSE(dict.FindInt(bookmarks_side_panel_id).has_value());
  EXPECT_FALSE(dict.FindInt(reading_list_side_panel_id).has_value());

  coordinator()->Toggle(SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks),
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  const int initial_side_panel_width = side_panel->width();
  const int expected_bookmark_width = initial_side_panel_width + 100;

  // Resize the bookmarks side panel.
  side_panel->OnResize(-100, false);

  // Ensure the bookmark width is updated accordingly after resizing.
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  EXPECT_EQ(side_panel->width(), expected_bookmark_width);

  // Verify the preference value is updated after resize.
  EXPECT_EQ(expected_bookmark_width, prefs->GetDict(prefs::kSidePanelIdToWidth)
                                         .FindInt(bookmarks_side_panel_id));

  // Show the reading list side panel.
  coordinator()->Show(SidePanelEntry::Id::kReadingList);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  // Verify the reading list side panel keeps the resized width.
  EXPECT_EQ(initial_side_panel_width, side_panel->width());
  const int expected_reading_list_width = initial_side_panel_width + 50;

  // Resize the reading list side panel.
  side_panel->OnResize(-50, false);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  // Ensure the reading list width is updated accordingly after resizing.
  EXPECT_EQ(side_panel->width(), expected_reading_list_width);

  // Verify the preference value is updated after resize.
  EXPECT_EQ(expected_reading_list_width,
            prefs->GetDict(prefs::kSidePanelIdToWidth)
                .FindInt(reading_list_side_panel_id));

  // Show the bookmarks side panel again to verify we use the correct width.
  coordinator()->Show(SidePanelEntry::Id::kBookmarks);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  EXPECT_NE(expected_reading_list_width, side_panel->width());
  EXPECT_EQ(expected_bookmark_width, side_panel->width());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SidePanelUsesEntryDefaultWidth) {
  Init();
  coordinator()->DisableAnimationsForTesting();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = GetSidePanel();
  ASSERT_TRUE(side_panel);

  SidePanelEntry* const bookmarks_entry = global_registry()->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntryId::kBookmarks));
  ASSERT_TRUE(bookmarks_entry);

  // Set a custom default width for the bookmarks side panel.
  const int kTestDefaultContentWidth = 450;
  bookmarks_entry->SetDefaultContentWidthForTesting(kTestDefaultContentWidth);

  // Clear any existing preference for bookmarks.
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ScopedDictPrefUpdate update(prefs, prefs::kSidePanelIdToWidth);
  update->Remove(SidePanelEntryIdToString(SidePanelEntryId::kBookmarks));

  coordinator()->Show(SidePanelEntryId::kBookmarks);
  views::test::RunScheduledLayout(browser_view);

  // Verify the custom width is used instead of the default width.
  EXPECT_TRUE(side_panel->GetVisible());
  EXPECT_EQ(side_panel->width(),
            kTestDefaultContentWidth + side_panel->GetInsets().width());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SidePanelPrefOverridesEntryDefaultWidth) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = GetSidePanel();
  ASSERT_TRUE(side_panel);

  SidePanelEntry* const bookmarks_entry = global_registry()->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntryId::kBookmarks));
  ASSERT_TRUE(bookmarks_entry);

  const int kTestDefaultContentWidth = 450;
  const int kUserPreferredWidth = 510;
  bookmarks_entry->SetDefaultContentWidthForTesting(kTestDefaultContentWidth);

  // Set a user preference for bookmarks.
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ScopedDictPrefUpdate update(prefs, prefs::kSidePanelIdToWidth);
  update->Set(SidePanelEntryIdToString(SidePanelEntryId::kBookmarks),
              base::Value(kUserPreferredWidth));

  coordinator()->Show(SidePanelEntryId::kBookmarks);
  views::test::RunScheduledLayout(browser_view);

  // Verify the side panel uses the users preferred width even if the custom
  // width is set.
  EXPECT_TRUE(side_panel->GetVisible());
  EXPECT_EQ(side_panel->width(), kUserPreferredWidth);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SidePanelUsesMinimumWidthIfNoPrefOrDefault) {
  Init();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = GetSidePanel();
  ASSERT_TRUE(side_panel);
  coordinator()->DisableAnimationsForTesting();

  // Ensure the bookmarks side panel does not have a custom default width.
  SidePanelEntry* const bookmarks_entry = global_registry()->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntryId::kBookmarks));
  ASSERT_TRUE(bookmarks_entry);
  bookmarks_entry->SetDefaultContentWidthForTesting(
      SidePanelEntry::kSidePanelDefaultContentWidth);

  // Clear any existing preference for bookmarks.
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ScopedDictPrefUpdate update(prefs, prefs::kSidePanelIdToWidth);
  update->Remove(SidePanelEntryIdToString(SidePanelEntryId::kBookmarks));

  coordinator()->Show(SidePanelEntryId::kBookmarks);
  views::test::RunScheduledLayout(browser_view);

  // Verify the bookmarks side panel defaults to the minimum size.
  EXPECT_TRUE(side_panel->GetVisible());
  EXPECT_EQ(side_panel->width(), side_panel->GetMinimumSize().width());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       OverrideAndResetContentsWidth) {
  Init();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = GetSidePanel();
  ASSERT_TRUE(side_panel);
  coordinator()->DisableAnimationsForTesting();

  const std::string bookmarks_side_panel_id =
      SidePanelEntryIdToString(SidePanelEntryId::kBookmarks);
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, prefs::kSidePanelIdToWidth);
    update->Remove(bookmarks_side_panel_id);
  }

  coordinator()->Show(SidePanelEntryId::kBookmarks);
  views::test::RunScheduledLayout(browser_view);
  const int default_width = side_panel->width();
  const int default_content_width =
      coordinator()->GetCurrentEntryDefaultContentWidth();

  // OverrideContentsWidth changes the width temporarily without updating the
  // pref.
  const int kExpandedContentWidth = default_content_width + 120;
  const int kExpectedExpandedWidth = default_width + 120;
  coordinator()->OverrideContentsWidth(kExpandedContentWidth);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), kExpectedExpandedWidth);
  EXPECT_FALSE(prefs->GetDict(prefs::kSidePanelIdToWidth)
                   .FindInt(bookmarks_side_panel_id)
                   .has_value());

  // ResetContentsWidthOverride restores the default width when no manual width
  // pref is set.
  coordinator()->ResetContentsWidthOverride();
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), default_width);

  // OverrideContentsWidth clamps widths smaller than the minimum width.
  coordinator()->OverrideContentsWidth(kExpandedContentWidth);
  views::test::RunScheduledLayout(browser_view);
  ASSERT_EQ(side_panel->width(), kExpectedExpandedWidth);
  coordinator()->OverrideContentsWidth(10);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), side_panel->GetMinimumSize().width());

  // If a manual width pref is set, ResetContentsWidthOverride restores the
  // manual width pref.
  const int kManualPrefWidth = default_width + 60;
  {
    ScopedDictPrefUpdate update(prefs, prefs::kSidePanelIdToWidth);
    update->Set(bookmarks_side_panel_id, base::Value(kManualPrefWidth));
  }
  coordinator()->OverrideContentsWidth(kExpandedContentWidth);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), kExpectedExpandedWidth);
  EXPECT_EQ(prefs->GetDict(prefs::kSidePanelIdToWidth)
                .FindInt(bookmarks_side_panel_id),
            kManualPrefWidth);

  coordinator()->ResetContentsWidthOverride();
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), kManualPrefWidth);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       OverrideContentsWidthResetsOnEntrySwitchAndReopen) {
  Init();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = GetSidePanel();
  ASSERT_TRUE(side_panel);
  coordinator()->DisableAnimationsForTesting();

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, prefs::kSidePanelIdToWidth);
    update->Remove(SidePanelEntryIdToString(SidePanelEntryId::kBookmarks));
  }

  coordinator()->Show(SidePanelEntryId::kBookmarks);
  views::test::RunScheduledLayout(browser_view);
  const int default_width = side_panel->width();
  const int default_content_width =
      coordinator()->GetCurrentEntryDefaultContentWidth();
  const int kExpandedContentWidth = default_content_width + 120;
  const int kExpectedExpandedWidth = default_width + 120;

  // Switching to another entry and back resets the temporary width.
  coordinator()->OverrideContentsWidth(kExpandedContentWidth);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), kExpectedExpandedWidth);
  coordinator()->Show(SidePanelEntryId::kReadingList);
  views::test::RunScheduledLayout(browser_view);
  coordinator()->Show(SidePanelEntryId::kBookmarks);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), default_width);

  // Closing and reopening the panel resets the temporary width.
  coordinator()->OverrideContentsWidth(kExpandedContentWidth);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), kExpectedExpandedWidth);
  coordinator()->Close();
  views::test::RunScheduledLayout(browser_view);
  coordinator()->Show(SidePanelEntryId::kBookmarks);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), default_width);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       OverrideAndResetContentsWidthIgnoredDuringManualResize) {
  Init();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = GetSidePanel();
  ASSERT_TRUE(side_panel);
  coordinator()->DisableAnimationsForTesting();

  const std::string bookmarks_side_panel_id =
      SidePanelEntryIdToString(SidePanelEntryId::kBookmarks);
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  const int default_width = side_panel->GetMinimumSize().width();
  const int kManualPrefWidth = default_width + 60;
  {
    ScopedDictPrefUpdate update(prefs, prefs::kSidePanelIdToWidth);
    update->Set(bookmarks_side_panel_id, base::Value(kManualPrefWidth));
  }

  coordinator()->Show(SidePanelEntryId::kBookmarks);
  views::test::RunScheduledLayout(browser_view);
  const int default_content_width =
      coordinator()->GetCurrentEntryDefaultContentWidth();
  const int kExpandedContentWidth = default_content_width + 120;
  const int kExpectedExpandedWidth = default_width + 120;

  coordinator()->OverrideContentsWidth(kExpandedContentWidth);
  views::test::RunScheduledLayout(browser_view);
  ASSERT_EQ(side_panel->width(), kExpectedExpandedWidth);

  const int kResizeAmount = -20;
  const int kManualResizedWidth = kExpectedExpandedWidth - kResizeAmount;
  side_panel->OnResize(kResizeAmount, /*done_resizing=*/false);
  views::test::RunScheduledLayout(browser_view);
  ASSERT_EQ(side_panel->width(), kManualResizedWidth);

  coordinator()->OverrideContentsWidth(default_content_width);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), kManualResizedWidth);
  coordinator()->ResetContentsWidthOverride();
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), kManualResizedWidth);

  side_panel->OnResize(kResizeAmount, /*done_resizing=*/true);
  coordinator()->OverrideContentsWidth(default_content_width);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), default_width);
  coordinator()->ResetContentsWidthOverride();
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), kManualResizedWidth);
}

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    OverrideAndResetContentsWidthIgnoredWhenClosedOrClosing) {
  Init();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = GetSidePanel();
  ASSERT_TRUE(side_panel);

  const std::string bookmarks_side_panel_id =
      SidePanelEntryIdToString(SidePanelEntryId::kBookmarks);
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  const int kManualPrefWidth = side_panel->GetMinimumSize().width() + 60;
  {
    ScopedDictPrefUpdate update(prefs, prefs::kSidePanelIdToWidth);
    update->Set(bookmarks_side_panel_id, base::Value(kManualPrefWidth));
  }

  auto* animation_coordinator = BrowserAnimationController::From(browser());
  auto container = base::MakeRefCounted<gfx::AnimationContainer>();
  animation_coordinator->SetAnimationContainerForTesting(
      SidePanelAnimations::kSidePanel, container.get());
  gfx::AnimationContainerTestApi test_api(container.get());

  coordinator()->Show(SidePanelEntryId::kBookmarks);
  test_api.IncrementTime(base::Seconds(1));
  views::test::RunScheduledLayout(browser_view);
  ASSERT_EQ(side_panel->state(), SidePanel::State::kOpen);

  const int default_content_width =
      coordinator()->GetCurrentEntryDefaultContentWidth();
  const int kExpandedContentWidth = default_content_width + 120;
  coordinator()->OverrideContentsWidth(kExpandedContentWidth);
  views::test::RunScheduledLayout(browser_view);
  const int expanded_width = side_panel->GetPreferredSize().width();
  ASSERT_GT(expanded_width, kManualPrefWidth);

  // Start closing the side panel; OverrideContentsWidth and
  // ResetContentsWidthOverride should be ignored while in State::kClosing.
  coordinator()->Close();
  ASSERT_EQ(side_panel->state(), SidePanel::State::kClosing);
  coordinator()->OverrideContentsWidth(default_content_width);
  EXPECT_EQ(side_panel->GetPreferredSize().width(), expanded_width);
  coordinator()->ResetContentsWidthOverride();
  EXPECT_EQ(side_panel->GetPreferredSize().width(), expanded_width);

  // Finish closing; OverrideContentsWidth and ResetContentsWidthOverride should
  // also be ignored while in State::kClosed.
  test_api.IncrementTime(base::Seconds(1));
  views::test::RunScheduledLayout(browser_view);
  ASSERT_EQ(side_panel->state(), SidePanel::State::kClosed);
  coordinator()->OverrideContentsWidth(default_content_width);
  EXPECT_EQ(side_panel->GetPreferredSize().width(), expanded_width);
  coordinator()->ResetContentsWidthOverride();
  EXPECT_EQ(side_panel->GetPreferredSize().width(), expanded_width);
}

class TestSidePanelObserver : public SidePanelEntryObserver {
 public:
  explicit TestSidePanelObserver(SidePanelRegistry* registry)
      : registry_(registry) {}
  ~TestSidePanelObserver() override = default;

  void OnEntryHidden(SidePanelEntry* entry,
                     SidePanelEntryHideReason reason) override {
    registry_->Deregister(entry->key());
  }

  void OnEntryWillHide(SidePanelEntry* entry,
                       SidePanelEntryHideReason reason) override {
    last_entry_will_hide_entry_id_ = entry->key().id();
    last_entry_will_hide_reason_ = reason;
  }

  std::optional<SidePanelEntry::Id> last_entry_will_hide_entry_id_;
  std::optional<SidePanelEntryHideReason> last_entry_will_hide_reason_;

 private:
  raw_ptr<SidePanelRegistry> registry_;
};

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       EntryDeregistersOnBeingHiddenFromSwitchToOtherEntry) {
  Init();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);

  // Create an observer that deregisters the entry once it is hidden.
  auto observer =
      std::make_unique<TestSidePanelObserver>(contextual_registry(0));
  auto entry = std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntry::Id::kAboutThisSite),
      base::BindRepeating([](SidePanelEntryScope&) {
        return SidePanelNativeView(std::make_unique<views::View>());
      }),
      /*default_content_width_callback=*/base::NullCallback());
  entry->AddObserver(observer.get());
  contextual_registry(0)->Register(std::move(entry));
  coordinator()->Show(SidePanelEntry::Id::kAboutThisSite);

  // Switch to another entry.
  coordinator()->Show(SidePanelEntry::Id::kReadingList);

  // Verify that the previous entry has deregistered and is hidden.
  EXPECT_THAT(observer->last_entry_will_hide_entry_id_,
              testing::Optional(SidePanelEntry::Id::kAboutThisSite));
  EXPECT_THAT(observer->last_entry_will_hide_reason_,
              testing::Optional(SidePanelEntryHideReason::kReplaced));
  EXPECT_FALSE(contextual_registry(0)->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kAboutThisSite)));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       EntryDeregistersOnBeingHiddenFromSidePanelClose) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);

  // Create an observer that deregisters the entry once it is hidden.
  auto observer =
      std::make_unique<TestSidePanelObserver>(contextual_registry(0));
  auto entry = std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntry::Id::kAboutThisSite),
      base::BindRepeating([](SidePanelEntryScope&) {
        return SidePanelNativeView(std::make_unique<views::View>());
      }),
      /*default_content_width_callback=*/base::NullCallback());
  entry->AddObserver(observer.get());
  contextual_registry(0)->Register(std::move(entry));
  coordinator()->Show(SidePanelEntry::Id::kAboutThisSite);

  // Close the side panel.
  coordinator()->Close();

  // Verify that the previous entry has deregistered and is hidden.
  EXPECT_THAT(observer->last_entry_will_hide_entry_id_,
              testing::Optional(SidePanelEntry::Id::kAboutThisSite));
  EXPECT_THAT(observer->last_entry_will_hide_reason_,
              testing::Optional(SidePanelEntryHideReason::kSidePanelClosed));
  EXPECT_FALSE(contextual_registry(0)->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kAboutThisSite)));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ShouldNotRecreateTheSameEntry) {
  Init();
  // Switch to a tab without a contextual entry for lens, so that Show() shows
  // the global entry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);

  int count = 0;
  global_registry()->Register(std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntry::Id::kLens),
      base::BindRepeating(
          [](int* count, SidePanelEntryScope&) {
            (*count)++;
            return SidePanelNativeView(std::make_unique<views::View>());
          },
          &count),
      /*default_content_width_callback=*/base::NullCallback()));
  coordinator()->Show(SidePanelEntry::Id::kLens);
  ASSERT_EQ(1, count);
  coordinator()->Show(SidePanelEntry::Id::kLens);
  ASSERT_EQ(1, count);
}

// Side panel closes if the active entry is de-registered when open.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       GlobalEntryDeregisteredWhenVisible) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  coordinator()->Show(SidePanelEntry::Id::kBookmarks);
  EXPECT_TRUE(GetSidePanel()->GetVisible());

  global_registry()->Deregister(
      SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));

  EXPECT_FALSE(GetSidePanel()->GetVisible());
}

// Test that a crash does not occur when the browser is closed when the side
// panel view is shown but before the entry to be displayed has finished
// loading. Regression for crbug.com/40888772.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       BrowserClosedBeforeEntryLoaded) {
  Init();
  EXPECT_FALSE(GetSidePanel()->GetVisible());

  // Allow content delays to more closely mimic real behavior.
  coordinator()->SetNoDelaysForTesting(false);
  coordinator()->Close();
  BrowserView::GetBrowserViewForBrowser(browser())->Close();
}

// Test that Show() shows the contextual extension entry if available for the
// current tab. Otherwise it shows the global extension entry. Note: only
// extensions will be able to have their entries exist in both the global and
// contextual registries.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ShowGlobalAndContextualExtensionEntries) {
  Init();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  // Add extension
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithSidePanel("extension", /*tab_id=*/std::nullopt);
  SidePanelEntry::Key extension_key(SidePanelEntry::Id::kExtension,
                                    extension->id());
  RunSetOptions(*extension, GetTabIdAt(0), /*path=*/"panel.html",
                /*enabled=*/true);

  coordinator()->Show(extension_key);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/true));

  // Switch to a tab that does not have an extension entry registered for its
  // contextual registry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  coordinator()->Show(extension_key);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/false));
}

// Test that a new contextual extension entry is not shown if it's registered
// for the active tab and the global extension entry is showing.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, RegisterExtensionEntries) {
  Init();

  // Add extension
  scoped_refptr<const extensions::Extension> extension =
      LoadSidePanelExtension("extension");

  // Give extension access to global side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt,
                /*path=*/"panel.html",
                /*enabled=*/true);

  // Show the global side panel.
  SidePanelEntry::Key extension_key(SidePanelEntry::Id::kExtension,
                                    extension->id());
  coordinator()->Show(extension_key);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/false));
  EXPECT_FALSE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/true));

  // Give extension access to tab side panel.
  // Tab entry is not shown.
  RunSetOptions(*extension,
                /*tab_id=*/
                sessions::SessionTabHelper::IdForTab(
                    browser()->GetActiveTabInterface()->GetContents())
                    .id(),
                /*path=*/"panel.html",
                /*enabled=*/true);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/false));
  EXPECT_FALSE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/true));
}

// Test that if global or contextual entries are deregistered, and if it exists,
// the global extension entry is not shown if the active tab's extension entry
// is deregistered.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, DeregisterExtensionEntries) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  // Make sure the second tab is active.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);

  // Add extension.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithSidePanel("extension", /*tab_id=*/std::nullopt);
  SidePanelEntry::Key extension_key(SidePanelEntry::Id::kExtension,
                                    extension->id());

  // Registers an entry in the global and active contextual registry.
  const int active_tab_id =
      sessions::SessionTabHelper::IdForTab(
          browser()->GetActiveTabInterface()->GetContents())
          .id();
  RunSetOptions(*extension, active_tab_id, /*path=*/"panel.html",
                /*enabled=*/true);

  // The contextual entry should be shown.
  coordinator()->Show(extension_key);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/true));

  // If the contextual entry is deregistered while there exists a global entry,
  // the global entry is not shown.
  RunSetOptions(*extension, active_tab_id, /*path=*/std::nullopt,
                /*enabled=*/false);
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_FALSE(GetSidePanel()->GetVisible());
}

// Test that an extension with only contextual entries should behave like other
// contextual entry types when switching tabs.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ExtensionEntriesTabSwitchNoGlobalEntry) {
  Init();
  // Switch to the first tab, then register and show an extension entry on its
  // contextual registry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  // Add extension.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithSidePanel("extension", /*tab_id=*/GetTabIdAt(0));
  SidePanelEntry::Key extension_key(SidePanelEntry::Id::kExtension,
                                    extension->id());
  coordinator()->Show(extension_key);

  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/true));

  // Switch to the second tab. Since there is no active contextual/global entry
  // and no global entry with `extension_key`, the side panel should close.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  EXPECT_FALSE(coordinator()->IsSidePanelEntryShowing(extension_key));
}

// Test that an extension with both contextual and global entries should behave
// like global entries when switching tabs and its entries take precedence over
// all other entries except active contextual entries (this case is covered in
// ExtensionEntriesTabSwitchWithActiveContextualEntry).
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ExtensionEntriesTabSwitchGlobalEntry) {
  Init();
  // Add extension.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithSidePanel("extension", /*tab_id=*/std::nullopt);
  SidePanelEntry::Key extension_key(SidePanelEntry::Id::kExtension,
                                    extension->id());
  RunSetOptions(*extension, GetTabIdAt(0), /*path=*/"panel.html",
                /*enabled=*/true);

  // Switching from a tab showing the extension's active entry to a
  // tab with no active contextual entry should show the extension's entry
  // (global in this case).
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(extension_key);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/true));

  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/false));
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               extension_key);

  // Reset the active entry on the first tab.
  contextual_registry(0)->ResetActiveEntry();

  // Switching from a tab with the global extension entry to a tab with a
  // contextual extension entry should show the contextual entry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/true));
  VerifyEntryExistenceAndValue(contextual_registry(0)->GetActiveEntry(),
                               extension_key);

  // Now register a reading list entry in the global registry and show it on the
  // second tab.
  SidePanelEntry::Key reading_list_key(SidePanelEntry::Id::kReadingList);
  global_registry()->Register(CreateEntry(reading_list_key));
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  coordinator()->Show(reading_list_key);

  // Show the extension's contextual entry on the first tab.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(extension_key);

  // Switch to the second tab. The extension's global entry should show and be
  // the active entry in the global registry.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(extension_key, /*for_tab=*/false));
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               extension_key);

  // Show shopping insights on the second tab.
  coordinator()->Show(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights));
  // Reset the active entry on the first tab.
  contextual_registry(0)->ResetActiveEntry();
}

// Test that when switching tabs while an extension's entry is showing, the new
// tab's active contextual entry should still take precedence over the
// extensions' entries.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ExtensionEntriesTabSwitchWithActiveContextualEntry) {
  Init();
  SidePanelEntry::Key shopping_key(SidePanelEntry::Id::kShoppingInsights);
  // Add extension.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithSidePanel("extension", /*tab_id=*/std::nullopt);
  SidePanelEntry::Key extension_key(SidePanelEntry::Id::kExtension,
                                    extension->id());
  RunSetOptions(*extension, GetTabIdAt(0), /*path=*/"panel.html",
                /*enabled=*/true);

  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(shopping_key);

  // Show the extension's global entry on the second tab.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  coordinator()->Show(extension_key);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, SidePanelTitleUpdates) {
  Init();
  SetUpPinningTest();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kBookmarks);
  EXPECT_EQ(GetTitleText(),
            l10n_util::GetStringUTF16(IDS_BOOKMARK_MANAGER_TITLE));

  coordinator()->Show(SidePanelEntry::Id::kReadingList);
  EXPECT_EQ(GetTitleText(), l10n_util::GetStringUTF16(IDS_READ_LATER_TITLE));

  // Checks that the title updates even for contextual side panels
  coordinator()->Show(SidePanelEntry::Id::kAboutThisSite);
  EXPECT_EQ(GetTitleText(),
            l10n_util::GetStringUTF16(IDS_PAGE_INFO_ABOUT_THIS_PAGE_TITLE));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest, HeaderlessSidePanel) {
  auto* registry = SidePanelRegistry::From(browser()->GetActiveTabInterface());
  std::unique_ptr<SidePanelEntry> entry = std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntry::Id::kAboutThisSite),
      base::BindRepeating([](SidePanelEntryScope&) {
        return SidePanelNativeView(std::make_unique<views::View>());
      }),
      /*default_content_width_callback=*/base::NullCallback());
  entry->set_should_show_header(false);
  registry->Register(std::move(entry));
  coordinator()->SetNoDelaysForTesting(true);

  coordinator()->Show(SidePanelEntry::Id::kAboutThisSite);
  // Verify the side panel is showing with no header.
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  EXPECT_EQ(GetHeader(), nullptr);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       HeaderlessSidePanelOnTabChange) {
  global_registry()->Deregister(
      SidePanelEntry::Key(SidePanelEntry::Id::kAboutThisSite));
  AddTabToBrowser(GURL("http://foo1.com"));
  AddTabToBrowser(GURL("http://foo2.com"));
  browser()->GetTabStripModel()->ActivateTabAt(0);

  auto* registry = SidePanelRegistry::From(browser()->GetActiveTabInterface());
  std::unique_ptr<SidePanelEntry> entry = std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntry::Id::kAboutThisSite),
      base::BindRepeating([](SidePanelEntryScope&) {
        return SidePanelNativeView(std::make_unique<views::View>());
      }),
      /*default_content_width_callback=*/base::NullCallback());
  entry->set_should_show_header(false);
  registry->Register(std::move(entry));
  coordinator()->SetNoDelaysForTesting(true);

  // Open the headerless side panel and verify the side panel is showing with no
  // header.
  coordinator()->Show(SidePanelEntry::Id::kAboutThisSite);
  EXPECT_FALSE(global_registry()->GetActiveEntry().has_value());
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  EXPECT_EQ(GetHeader(), nullptr);

  // Switch tabs and open a different side panel and verify the header is
  // showing.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  coordinator()->Show(SidePanelEntry::Id::kBookmarks);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  ASSERT_NE(GetHeader(), nullptr);
  EXPECT_TRUE(GetHeader()->GetVisible());

  // Verify the header is not showing if we switch back to the tab with the
  // headerless side panel open.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  EXPECT_EQ(GetHeader(), nullptr);
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       SidePanelPinButtonsHideInGuestMode) {
  // Check that pin button shows in normal window.
  coordinator()->SetNoDelaysForTesting(true);
  coordinator()->DisableAnimationsForTesting();
  coordinator()->Show(SidePanelEntry::Id::kBookmarks);
  EXPECT_TRUE(GetHeader()->header_pin_button()->GetVisible());

  // Make a guest window. This process can be either synchronous or
  // asynchronous, so use RunUntil.
  BrowserWindowInterface* guest_browser = nullptr;
  profiles::SwitchToGuestProfile(
      base::BindOnce([](BrowserWindowInterface** output,
                        BrowserWindowInterface* browser) { *output = browser; },
                     &guest_browser));
  ASSERT_TRUE(base::test::RunUntil([&]() { return guest_browser != nullptr; }));
  ASSERT_TRUE(guest_browser);
  ASSERT_TRUE(guest_browser->GetProfile()->IsGuestSession());

  // Check that pin button does not show in guest window.
  auto* const coordinator = SidePanelUI::From(guest_browser);
  coordinator->SetNoDelaysForTesting(true);
  coordinator->DisableAnimationsForTesting();
  coordinator->Show(SidePanelEntry::Id::kBookmarks);
  EXPECT_FALSE(GetSidePanel(guest_browser)
                   ->GetHeaderView<SidePanelHeader>()
                   ->header_pin_button()
                   ->GetVisible());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Verifies that clicking the pin button on an extensions side panel, pins the
// extension in ToolbarActionsModel.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ExtensionSidePanelHasPinButton) {
  Init();
  SetUpPinningTest();

  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithSidePanel("extension", std::nullopt);
  SidePanelEntryKey extension_key = GetKeyForExtension(extension->id());

  EXPECT_FALSE(coordinator()->IsSidePanelEntryShowing(extension_key));
  coordinator()->Show(extension_key);
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(extension_key));

  views::ToggleImageButton* pin_button = GetHeader()->header_pin_button();
  EXPECT_TRUE(pin_button->GetVisible());
  EXPECT_FALSE(pin_button->GetToggled());

  ToolbarActionsModel* model =
      ToolbarActionsModel::Get(browser()->GetProfile());
  EXPECT_TRUE(model->pinned_action_ids().empty());

  WaitForExtensionsContainerAnimation();
  ClickButton(pin_button);
  WaitForExtensionsContainerAnimation();

  EXPECT_TRUE(pin_button->GetVisible());
  EXPECT_TRUE(pin_button->GetToggled());
  EXPECT_EQ(1u, model->pinned_action_ids().size());
}

class SidePanelCoordinatorLensOverlayTest : public SidePanelCoordinatorTest {
 public:
  SidePanelCoordinatorLensOverlayTest() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures({lens::features::kLensOverlay}, {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLensOverlayTest,
                       ShowMoreInfoButtonWhenCallbackProvided) {
  Init();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  coordinator()->Show(SidePanelEntry::Id::kLensOverlayResults);
  VerifyEntryExistenceAndValue(contextual_registry(1)->GetActiveEntry(),
                               SidePanelEntry::Id::kLensOverlayResults);
  views::ImageButton* more_info_button = GetHeader()->header_more_info_button();
  EXPECT_TRUE(more_info_button->GetVisible());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLensOverlayTest,
                       HideMoreInfoButtonWhenNoCallbackProvided) {
  Init();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->browser()
      ->GetTabStripModel()
      ->ActivateTabAt(1);
  coordinator()->Show(SidePanelEntry::Id::kLens);
  VerifyEntryExistenceAndValue(contextual_registry(1)->GetActiveEntry(),
                               SidePanelEntry::Id::kLens);
  views::ImageButton* more_info_button = GetHeader()->header_more_info_button();
  EXPECT_FALSE(more_info_button->GetVisible());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLensOverlayTest,
                       MoreInfoButtonUsesHeaderMenuButtonType) {
  coordinator()->DisableAnimationsForTesting();
  Init();
  SidePanelEntry* const entry = GetActiveTabRegistry()->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kLensOverlayResults));
  ASSERT_TRUE(entry);
  EXPECT_EQ(entry->header_menu_button_type(),
            SidePanelHeaderMenuButtonType::kMoreInfo);

  const int dip_size = ChromeLayoutProvider::Get()->GetDistanceMetric(
      ChromeDistanceMetric::DISTANCE_SIDE_PANEL_HEADER_VECTOR_ICON_SIZE);
  const gfx::VectorIcon& default_icon =
      features::IsRoundedIconsEnabled() ? kHelpCustomIcon : kHelpMenuOldIcon;
  const std::u16string default_tooltip =
      l10n_util::GetStringUTF16(IDS_SIDE_PANEL_HEADER_MORE_INFO_BUTTON_TOOLTIP);
  const gfx::VectorIcon& settings_icon =
      features::IsRoundedIconsEnabled() ? kSettingsIcon : kSettingsMenuOldIcon;
  const std::u16string settings_tooltip =
      l10n_util::GetStringUTF16(IDS_SIDE_PANEL_HEADER_SETTINGS_BUTTON_TOOLTIP);

  auto show_and_expect = [&](const gfx::VectorIcon& expected_icon,
                             const std::u16string& expected_tooltip) {
    coordinator()->Show(SidePanelEntry::Id::kLensOverlayResults);
    views::ImageButton* const button = GetHeader()->header_more_info_button();
    const gfx::ImageSkia expected_image =
        ui::ImageModel::FromVectorIcon(
            expected_icon, kColorSidePanelHeaderButtonIcon, dip_size)
            .Rasterize(button->GetColorProvider());
    EXPECT_FALSE(expected_image.isNull());
    EXPECT_TRUE(gfx::test::AreImagesEqual(
        gfx::Image(button->GetImage(views::Button::STATE_NORMAL)),
        gfx::Image(expected_image)));
    EXPECT_EQ(button->GetRenderedTooltipText(gfx::Point()), expected_tooltip);
    coordinator()->Close();
    EXPECT_EQ(GetSidePanel()->state(), SidePanel::State::kClosed);
  };

  // Default icon and tooltip when type is unset.
  show_and_expect(default_icon, default_tooltip);

  // Settings icon and tooltip set before showing.
  entry->set_header_menu_button_type(SidePanelHeaderMenuButtonType::kSettings);
  show_and_expect(settings_icon, settings_tooltip);

  // Restoring kMoreInfo restores the default icon and tooltip.
  entry->set_header_menu_button_type(SidePanelHeaderMenuButtonType::kMoreInfo);
  show_and_expect(default_icon, default_tooltip);
}

// Test that the SidePanelCoordinator behaves and updates corrected when dealing
// with entries that load/display asynchronously.
class SidePanelCoordinatorLoadingContentTest : public SidePanelCoordinatorTest {
 public:
  void Init() override {
    // Intentionally do not call SidePanelCoordinatorTest::Init().

    AddTabToBrowser(GURL("http://foo1.com"));
    AddTabToBrowser(GURL("http://foo2.com"));

    // Add a kShoppingInsights entry to the global registry with loading content
    // not available.
    std::unique_ptr<SidePanelEntry> entry1 = std::make_unique<SidePanelEntry>(
        SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights),
        base::BindRepeating([](SidePanelEntryScope&) {
          auto view = SidePanelNativeView(std::make_unique<views::View>());
          SidePanelUtil::GetSidePanelContentProxy(view.get())
              ->SetAvailable(false);
          return view;
        }),
        /*default_content_width_callback=*/base::NullCallback());
    EXPECT_TRUE(global_registry()->Register(std::move(entry1)));

    // Add a kLens entry to the global registry with loading content not
    // available.
    std::unique_ptr<SidePanelEntry> entry2 = std::make_unique<SidePanelEntry>(
        SidePanelEntry::Key(SidePanelEntry::Id::kLens),
        base::BindRepeating([](SidePanelEntryScope&) {
          auto view = SidePanelNativeView(std::make_unique<views::View>());
          SidePanelUtil::GetSidePanelContentProxy(view.get())
              ->SetAvailable(false);
          return view;
        }),
        /*default_content_width_callback=*/base::NullCallback());
    EXPECT_TRUE(global_registry()->Register(std::move(entry2)));

    // Add a kAboutThisSite entry to the global registry with content available.
    std::unique_ptr<SidePanelEntry> entry3 = std::make_unique<SidePanelEntry>(
        SidePanelEntry::Key(SidePanelEntry::Id::kAboutThisSite),
        base::BindRepeating([](SidePanelEntryScope&) {
          auto view = SidePanelNativeView(std::make_unique<views::View>());
          SidePanelUtil::GetSidePanelContentProxy(view.get())
              ->SetAvailable(true);
          return view;
        }),
        /*default_content_width_callback=*/base::NullCallback());
    EXPECT_TRUE(global_registry()->Register(std::move(entry3)));
  }

  SidePanelEntry* loading_content_entry1() {
    return global_registry()->GetEntryForKey(
        SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights));
  }
  SidePanelEntry* loading_content_entry2() {
    return global_registry()->GetEntryForKey(
        SidePanelEntry::Key(SidePanelEntry::Id::kLens));
  }
  SidePanelEntry* loaded_content_entry1() {
    return global_registry()->GetEntryForKey(
        SidePanelEntry::Key(SidePanelEntry::Id::kAboutThisSite));
  }
};

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLoadingContentTest,
                       ContentDelaysForLoadingContent) {
  Init();
  coordinator()->Show(loading_content_entry1()->key().id());
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  // A loading entry's view should be stored as the cached view and be
  // unavailable.
  views::View* loading_content = loading_content_entry1()->CachedView().get();
  EXPECT_NE(loading_content, nullptr);
  SidePanelContentProxy* loading_content_proxy =
      SidePanelUtil::GetSidePanelContentProxy(loading_content);
  EXPECT_FALSE(loading_content_proxy->IsAvailable());
  // Set the content proxy to available.
  loading_content_proxy->SetAvailable(true);
  EXPECT_TRUE(GetSidePanel()->GetVisible());

  // Switch to another entry that has loading content.
  coordinator()->Show(loading_content_entry2()->key().id());
  loading_content = loading_content_entry2()->CachedView().get();
  EXPECT_NE(loading_content, nullptr);
  loading_content_proxy =
      SidePanelUtil::GetSidePanelContentProxy(loading_content);
  EXPECT_FALSE(loading_content_proxy->IsAvailable());
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry1()->key()));
  // Set as available and make sure the title has updated.
  loading_content_proxy->SetAvailable(true);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry2()->key()));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLoadingContentTest,
                       TriggerSwitchToNewEntryDuringContentLoad) {
  Init();
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  coordinator()->Show(loaded_content_entry1()->key().id());
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loaded_content_entry1()->key()));

  // Switch to loading_content_entry1() that has loading content.
  coordinator()->Show(loading_content_entry1()->key().id());
  views::View* loading_content1 = loading_content_entry1()->CachedView().get();
  EXPECT_NE(loading_content1, nullptr);
  SidePanelContentProxy* loading_content_proxy1 =
      SidePanelUtil::GetSidePanelContentProxy(loading_content1);
  EXPECT_FALSE(loading_content_proxy1->IsAvailable());
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loaded_content_entry1()->key()));
  // Verify the loading_content_entry1() is the loading entry.
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(),
            loading_content_entry1());

  // While that entry is loading, switch to a different entry with content that
  // needs to load.
  coordinator()->Show(loading_content_entry2()->key().id());
  views::View* loading_content2 = loading_content_entry2()->CachedView().get();
  EXPECT_NE(loading_content2, nullptr);
  SidePanelContentProxy* loading_content_proxy2 =
      SidePanelUtil::GetSidePanelContentProxy(loading_content2);
  EXPECT_FALSE(loading_content_proxy2->IsAvailable());
  // Verify the loading_content_entry2() is no longer the loading entry.
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(),
            loading_content_entry2());
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loaded_content_entry1()->key()));

  // Set loading_content_entry1() as available and verify it is not made the
  // active entry.
  loading_content_proxy1->SetAvailable(true);
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(),
            loading_content_entry2());
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loaded_content_entry1()->key()));

  // Set loading_content_entry2() as available and verify it is made the active
  // entry.
  loading_content_proxy2->SetAvailable(true);
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(), nullptr);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry2()->key()));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLoadingContentTest,
                       TriggerSwitchToCurrentVisibleEntryDuringContentLoad) {
  Init();
  coordinator()->Show(loading_content_entry1()->key().id());
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  // A loading entry's view should be stored as the cached view and be
  // unavailable.
  views::View* loading_content = loading_content_entry1()->CachedView().get();
  EXPECT_NE(loading_content, nullptr);
  SidePanelContentProxy* loading_content_proxy1 =
      SidePanelUtil::GetSidePanelContentProxy(loading_content);
  EXPECT_FALSE(loading_content_proxy1->IsAvailable());
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(),
            loading_content_entry1());
  // Set the content proxy to available.
  loading_content_proxy1->SetAvailable(true);
  EXPECT_TRUE(GetSidePanel()->GetVisible());

  // Switch to loading_content_entry2() that has loading content.
  coordinator()->Show(loading_content_entry2()->key().id());
  loading_content = loading_content_entry2()->CachedView().get();
  EXPECT_NE(loading_content, nullptr);
  SidePanelContentProxy* loading_content_proxy2 =
      SidePanelUtil::GetSidePanelContentProxy(loading_content);
  EXPECT_FALSE(loading_content_proxy2->IsAvailable());
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry1()->key()));
  // Verify the loading_content_entry2() is the loading entry.
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(),
            loading_content_entry2());

  // While that entry is loading, switch back to the currently showing entry.
  coordinator()->Show(loading_content_entry1()->key().id());
  // Verify the loading_content_entry2() is no longer the loading entry.
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(), nullptr);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry1()->key()));

  // Set loading_content_entry2() as available and verify it is not made the
  // active entry.
  loading_content_proxy2->SetAvailable(true);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry1()->key()));

  // Show loading_content_entry2() and verify it shows without availability
  // needing to be set again.
  coordinator()->Show(loading_content_entry2()->key().id());
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(), nullptr);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry2()->key()));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLoadingContentTest,
                       ResetLoadingEntryCancelsPendingShow) {
  Init();
  coordinator()->Show(loading_content_entry1()->key().id());
  ASSERT_EQ(coordinator()->GetLoadingEntryForTesting(),
            loading_content_entry1());

  coordinator()->ResetLoadingEntry(loading_content_entry1()->key());
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(), nullptr);
  EXPECT_FALSE(coordinator()->IsSidePanelLoading());

  // The panel doesn't open once the content becomes available.
  SidePanelUtil::GetSidePanelContentProxy(
      loading_content_entry1()->CachedView().get())
      ->SetAvailable(true);
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(coordinator()->IsSidePanelShowing());
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLoadingContentTest,
                       IsSidePanelLoadingTracksWaiterState) {
  Init();
  EXPECT_FALSE(coordinator()->IsSidePanelLoading());

  // Loading a first entry from a closed panel sets `IsSidePanelLoading()`.
  coordinator()->Show(loading_content_entry1()->key().id());
  EXPECT_FALSE(coordinator()->IsSidePanelShowing());
  EXPECT_TRUE(coordinator()->IsSidePanelLoading());

  // Completing the load clears `IsSidePanelLoading()`.
  SidePanelUtil::GetSidePanelContentProxy(
      loading_content_entry1()->CachedView().get())
      ->SetAvailable(true);
  EXPECT_TRUE(coordinator()->IsSidePanelShowing());
  EXPECT_FALSE(coordinator()->IsSidePanelLoading());

  // Loading a replacement entry while another entry is showing also sets
  // `IsSidePanelLoading()` until the replacement becomes available.
  coordinator()->Show(loading_content_entry2()->key().id());
  EXPECT_TRUE(coordinator()->IsSidePanelShowing());
  EXPECT_TRUE(coordinator()->IsSidePanelLoading());

  SidePanelUtil::GetSidePanelContentProxy(
      loading_content_entry2()->CachedView().get())
      ->SetAvailable(true);
  EXPECT_FALSE(coordinator()->IsSidePanelLoading());
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry2()->key()));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLoadingContentTest,
                       ResetLoadingEntryIgnoresOtherKeys) {
  Init();
  coordinator()->Show(loading_content_entry1()->key().id());
  ASSERT_EQ(coordinator()->GetLoadingEntryForTesting(),
            loading_content_entry1());

  coordinator()->ResetLoadingEntry(loading_content_entry2()->key());
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(),
            loading_content_entry1());

  SidePanelUtil::GetSidePanelContentProxy(
      loading_content_entry1()->CachedView().get())
      ->SetAvailable(true);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry1()->key()));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLoadingContentTest,
                       CloseCancelsPendingLoadingEntry) {
  Init();
  coordinator()->Show(loaded_content_entry1()->key().id());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetSidePanel()->state() == SidePanel::State::kOpen; }));

  // Start loading a replacement entry while the panel is open.
  coordinator()->Show(loading_content_entry1()->key().id());
  ASSERT_EQ(coordinator()->GetLoadingEntryForTesting(),
            loading_content_entry1());
  SidePanelContentProxy* loading_content_proxy =
      SidePanelUtil::GetSidePanelContentProxy(
          loading_content_entry1()->CachedView().get());
  ASSERT_FALSE(loading_content_proxy->IsAvailable());

  // Closing the panel cancels the pending load immediately.
  coordinator()->Close();
  EXPECT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(), nullptr);

  // Making the cancelled entry available during the close animation does not
  // swap it in or reopen the panel.
  loading_content_proxy->SetAvailable(true);
  EXPECT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);
  EXPECT_FALSE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry1()->key()));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetSidePanel()->state() == SidePanel::State::kClosed; }));
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(coordinator()->IsSidePanelShowing());
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(), nullptr);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLoadingContentTest,
                       CloseWhileClosingCancelsPendingLoadingEntry) {
  Init();
  coordinator()->Show(loaded_content_entry1()->key().id());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetSidePanel()->state() == SidePanel::State::kOpen; }));

  // Start closing the panel, then start loading a replacement entry while the
  // close animation is in progress.
  coordinator()->Close();
  ASSERT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);
  coordinator()->Show(loading_content_entry1()->key().id());
  ASSERT_EQ(coordinator()->GetLoadingEntryForTesting(),
            loading_content_entry1());
  SidePanelContentProxy* loading_content_proxy =
      SidePanelUtil::GetSidePanelContentProxy(
          loading_content_entry1()->CachedView().get());
  ASSERT_FALSE(loading_content_proxy->IsAvailable());

  // Calling Close() again without suppressing animations still cancels the
  // pending load.
  coordinator()->Close();
  EXPECT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(), nullptr);

  loading_content_proxy->SetAvailable(true);
  EXPECT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);
  EXPECT_FALSE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry1()->key()));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetSidePanel()->state() == SidePanel::State::kClosed; }));
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_FALSE(coordinator()->IsSidePanelShowing());
  EXPECT_EQ(coordinator()->GetLoadingEntryForTesting(), nullptr);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorLoadingContentTest,
                       OverrideAndResetContentsWidthDuringContentLoad) {
  Init();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = GetSidePanel();
  ASSERT_TRUE(side_panel);
  coordinator()->DisableAnimationsForTesting();

  const int default_width = side_panel->GetMinimumSize().width();
  const int default_content_width =
      SidePanelEntry::kSidePanelDefaultContentWidth;
  const int kExpandedContentWidth = default_content_width + 120;
  const int kExpectedExpandedWidth = default_width + 120;

  // Start loading `loading_content_entry1()` while the side panel is closed.
  coordinator()->Show(loading_content_entry1()->key().id());
  ASSERT_FALSE(side_panel->GetVisible());
  ASSERT_EQ(side_panel->state(), SidePanel::State::kClosed);
  views::View* loading_content1 = loading_content_entry1()->CachedView().get();
  ASSERT_NE(loading_content1, nullptr);
  SidePanelContentProxy* loading_content_proxy1 =
      SidePanelUtil::GetSidePanelContentProxy(loading_content1);
  ASSERT_FALSE(loading_content_proxy1->IsAvailable());

  // OverrideContentsWidth and ResetContentsWidthOverride are ignored while the
  // side panel is still closed waiting for the first entry to load.
  coordinator()->OverrideContentsWidth(kExpandedContentWidth);
  EXPECT_EQ(side_panel->GetPreferredSize().width(), default_width);
  coordinator()->ResetContentsWidthOverride();
  EXPECT_EQ(side_panel->GetPreferredSize().width(), default_width);

  // Finish loading `loading_content_entry1()`; the side panel opens at default
  // width.
  loading_content_proxy1->SetAvailable(true);
  views::test::RunScheduledLayout(browser_view);
  ASSERT_TRUE(side_panel->GetVisible());
  EXPECT_EQ(side_panel->width(), default_width);

  // Switch to `loading_content_entry2()`, which loads asynchronously while
  // `loading_content_entry1()` remains open.
  coordinator()->Show(loading_content_entry2()->key().id());
  views::View* loading_content2 = loading_content_entry2()->CachedView().get();
  ASSERT_NE(loading_content2, nullptr);
  SidePanelContentProxy* loading_content_proxy2 =
      SidePanelUtil::GetSidePanelContentProxy(loading_content2);
  ASSERT_FALSE(loading_content_proxy2->IsAvailable());
  ASSERT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry1()->key()));

  // OverrideContentsWidth and ResetContentsWidthOverride resize the currently
  // open entry while the new entry is loading.
  coordinator()->OverrideContentsWidth(kExpandedContentWidth);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), kExpectedExpandedWidth);

  coordinator()->ResetContentsWidthOverride();
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), default_width);

  // If expanded while the new entry is loading, finishing the load resets the
  // width to the new entry's width.
  coordinator()->OverrideContentsWidth(kExpandedContentWidth);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_EQ(side_panel->width(), kExpectedExpandedWidth);

  loading_content_proxy2->SetAvailable(true);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_TRUE(
      coordinator()->IsSidePanelEntryShowing(loading_content_entry2()->key()));
  EXPECT_EQ(side_panel->width(), default_width);
}

namespace {
class HidingReasonObserver : public SidePanelEntryObserver {
 public:
  HidingReasonObserver() = default;
  ~HidingReasonObserver() override = default;

  void OnEntryWillHide(SidePanelEntry* entry,
                       SidePanelEntryHideReason reason) override {
    last_entry_will_hide_reason_ = reason;
  }

  std::optional<SidePanelEntryHideReason> last_entry_will_hide_reason_;
};
}  // namespace

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    EntryWillHideOnTabSwitchWithBackgroundedReasonToTabWithActiveSidePanel) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  HidingReasonObserver observer;
  SidePanelEntry* first_tab_entry = contextual_registry(0)->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights));
  ASSERT_TRUE(first_tab_entry);
  base::ScopedObservation<SidePanelEntry, SidePanelEntryObserver>
      first_tab_observation(&observer);
  first_tab_observation.Observe(first_tab_entry);

  // Show contextual panel in first tab.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights)));

  // Show contextual panel in second tab.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  coordinator()->Show(SidePanelEntry::Id::kLens);
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kLens)));

  // Switch back to the first tab.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights)));

  // Switch to the second tab and verify the hide reason.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kLens)));
  EXPECT_THAT(observer.last_entry_will_hide_reason_,
              testing::Optional(SidePanelEntryHideReason::kBackgrounded));
}

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    EntryWillHideOnTabSwitchWithBackgroundedReasonToTabWithoutActiveSidePanel) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  HidingReasonObserver observer;
  SidePanelEntry* first_tab_entry = contextual_registry(0)->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights));
  ASSERT_TRUE(first_tab_entry);
  base::ScopedObservation<SidePanelEntry, SidePanelEntryObserver>
      first_tab_observation(&observer);
  first_tab_observation.Observe(first_tab_entry);

  // Show contextual panel in first tab.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights)));

  // Switch to the second tab. The panel should hide as this tab does not have
  // the contextual entry and no global entry has been shown.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  EXPECT_FALSE(coordinator()->IsSidePanelShowing());
  EXPECT_THAT(observer.last_entry_will_hide_reason_,
              testing::Optional(SidePanelEntryHideReason::kBackgrounded));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ShowFromAnimationReparentsContentView) {
  // Deregister and reregister kAboutThisSite side panel with kToolbar
  // SidePanelType.
  global_registry()->Deregister(
      SidePanelEntry::Key(SidePanelEntryId::kAboutThisSite));
  auto* registry = SidePanelRegistry::From(browser()->GetActiveTabInterface());
  std::unique_ptr<SidePanelEntry> entry = std::make_unique<SidePanelEntry>(
      SidePanelType::kToolbar,
      SidePanelEntry::Key(SidePanelEntryId::kAboutThisSite),
      base::BindRepeating([](SidePanelEntryScope&) {
        auto view = SidePanelNativeView(std::make_unique<views::View>());
        view->SetPaintToLayer();
        view->layer()->SetFillsBoundsOpaquely(false);
        return view;
      }),
      /*default_content_width_callback=*/base::NullCallback());
  registry->Register(std::move(entry));
  coordinator()->SetNoDelaysForTesting(true);

  auto* side_panel =
      BrowserView::GetBrowserViewForBrowser(browser())->side_panel();

  // Set a custom container to control the animation time.
  auto* animation_coordinator = BrowserAnimationController::From(browser());
  auto container = base::MakeRefCounted<gfx::AnimationContainer>();
  animation_coordinator->SetAnimationContainerForTesting(
      SidePanelAnimations::kSidePanel, container.get());
  gfx::AnimationContainerTestApi test_api(container.get());

  coordinator()->ShowFrom(SidePanelEntryKey(SidePanelEntryId::kAboutThisSite),
                          gfx::Rect(0, 0, 100, 100));
  // Advance the animation by 150ms, at this point the browser view should own
  // the contents view.
  test_api.IncrementTime(base::Milliseconds(150));
  ASSERT_NE(BrowserView::GetBrowserViewForBrowser(browser())
                ->GetBrowserViewLayoutForTesting()
                ->side_panel_animation_content(),
            nullptr);
  ASSERT_EQ(side_panel->GetContentParentView()->children().size(), 0u);

  // Advance the animation to its end, at this point the contents view should be
  // reparented to the side panel's ContentParentView.
  test_api.IncrementTime(base::Milliseconds(350));
  ASSERT_EQ(BrowserView::GetBrowserViewForBrowser(browser())
                ->GetBrowserViewLayoutForTesting()
                ->side_panel_animation_content(),
            nullptr);
  ASSERT_EQ(side_panel->GetContentParentView()->children().size(), 1u);
}

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    ShowFromAnimationAnimatesContentViewInTheCorrectDirection_RightAligned) {
  // Set the side panel to be right aligned.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);
  ASSERT_TRUE(BrowserView::GetBrowserViewForBrowser(browser())
                  ->side_panel()
                  ->IsRightAligned());
  // Deregister and reregister kAboutThisSite side panel with kToolbar
  // SidePanelType.
  global_registry()->Deregister(
      SidePanelEntry::Key(SidePanelEntryId::kAboutThisSite));
  auto* registry = SidePanelRegistry::From(browser()->GetActiveTabInterface());
  std::unique_ptr<SidePanelEntry> entry = std::make_unique<SidePanelEntry>(
      SidePanelType::kToolbar,
      SidePanelEntry::Key(SidePanelEntryId::kAboutThisSite),
      base::BindRepeating([](SidePanelEntryScope&) {
        auto view = SidePanelNativeView(std::make_unique<views::View>());
        view->SetPaintToLayer();
        view->layer()->SetFillsBoundsOpaquely(false);
        return view;
      }),
      /*default_content_width_callback=*/base::NullCallback());
  registry->Register(std::move(entry));
  coordinator()->SetNoDelaysForTesting(true);

  // Set a custom container to control the animation time.
  auto* animation_coordinator = BrowserAnimationController::From(browser());
  auto container = base::MakeRefCounted<gfx::AnimationContainer>();
  animation_coordinator->SetAnimationContainerForTesting(
      SidePanelAnimations::kSidePanel, container.get());
  gfx::AnimationContainerTestApi test_api(container.get());

  gfx::Rect browser_view_bounds =
      BrowserView::GetBrowserViewForBrowser(browser())->bounds();
  coordinator()->ShowFrom(
      SidePanelEntryKey(SidePanelEntryId::kAboutThisSite),
      gfx::Rect(browser_view_bounds.x(), browser_view_bounds.height() / 2,
                browser_view_bounds.width() / 4,
                browser_view_bounds.height() / 2));
  // Advance the animation by 100ms and check the x value of the animating
  // content.
  test_api.IncrementTime(base::Milliseconds(100));
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  ASSERT_NE(BrowserView::GetBrowserViewForBrowser(browser())
                ->GetBrowserViewLayoutForTesting()
                ->side_panel_animation_content(),
            nullptr);
  int content_x_at_first_step = BrowserView::GetBrowserViewForBrowser(browser())
                                    ->GetBrowserViewLayoutForTesting()
                                    ->side_panel_animation_content()
                                    ->bounds()
                                    .x();

  // Advance the animation by another 100ms, and check the x value of the
  // animating content is heading in the right direction.
  test_api.IncrementTime(base::Milliseconds(100));
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  int content_x_at_second_step =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetBrowserViewLayoutForTesting()
          ->side_panel_animation_content()
          ->bounds()
          .x();

  // Verify the content is moving right.
  ASSERT_LT(content_x_at_first_step, content_x_at_second_step);
}

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    ShowFromAnimationAnimatesContentViewInTheCorrectDirection_LeftAligned) {
  // Set the side panel to be left aligned.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetProfile()
      ->GetPrefs()
      ->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  ASSERT_FALSE(BrowserView::GetBrowserViewForBrowser(browser())
                   ->side_panel()
                   ->IsRightAligned());
  // Deregister and reregister kAboutThisSite side panel with kToolbar
  // SidePanelType.
  global_registry()->Deregister(
      SidePanelEntry::Key(SidePanelEntryId::kAboutThisSite));
  auto* registry = SidePanelRegistry::From(browser()->GetActiveTabInterface());
  std::unique_ptr<SidePanelEntry> entry = std::make_unique<SidePanelEntry>(
      SidePanelType::kToolbar,
      SidePanelEntry::Key(SidePanelEntryId::kAboutThisSite),
      base::BindRepeating([](SidePanelEntryScope&) {
        auto view = SidePanelNativeView(std::make_unique<views::View>());
        view->SetPaintToLayer();
        view->layer()->SetFillsBoundsOpaquely(false);
        return view;
      }),
      /*default_content_width_callback=*/base::NullCallback());
  registry->Register(std::move(entry));
  coordinator()->SetNoDelaysForTesting(true);

  // Set a custom container to control the animation time.
  auto* animation_coordinator = BrowserAnimationController::From(browser());
  auto container = base::MakeRefCounted<gfx::AnimationContainer>();
  animation_coordinator->SetAnimationContainerForTesting(
      SidePanelAnimations::kSidePanel, container.get());
  gfx::AnimationContainerTestApi test_api(container.get());

  gfx::Rect browser_view_bounds =
      BrowserView::GetBrowserViewForBrowser(browser())->bounds();
  coordinator()->ShowFrom(
      SidePanelEntryKey(SidePanelEntryId::kAboutThisSite),
      gfx::Rect(browser_view_bounds.width() - browser_view_bounds.width() / 4,
                browser_view_bounds.height() / 2,
                browser_view_bounds.width() / 4,
                browser_view_bounds.height() / 2));
  // Advance the animation by 100ms and check the x value of the animating
  // content.
  test_api.IncrementTime(base::Milliseconds(100));
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  ASSERT_NE(BrowserView::GetBrowserViewForBrowser(browser())
                ->GetBrowserViewLayoutForTesting()
                ->side_panel_animation_content(),
            nullptr);
  int content_x_at_first_step = BrowserView::GetBrowserViewForBrowser(browser())
                                    ->GetBrowserViewLayoutForTesting()
                                    ->side_panel_animation_content()
                                    ->bounds()
                                    .x();

  // Advance the animation by another 100ms, and check the x value of the
  // animating content is heading in the right direction.
  test_api.IncrementTime(base::Milliseconds(100));
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  int content_x_at_second_step =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetBrowserViewLayoutForTesting()
          ->side_panel_animation_content()
          ->bounds()
          .x();

  // Verify the content is moving left.
  ASSERT_GT(content_x_at_first_step, content_x_at_second_step);
}

// TODO(crbug.com/467727720): Re-enable on Windows when the underlying jank is
// resolved.
#if !BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ClosingMidShowFromAnimationReparentsContentView) {
  // Deregister and reregister kAboutThisSite side panel with kToolbar
  // SidePanelType.
  global_registry()->Deregister(
      SidePanelEntry::Key(SidePanelEntryId::kAboutThisSite));
  auto* registry = SidePanelRegistry::From(browser()->GetActiveTabInterface());
  std::unique_ptr<SidePanelEntry> entry = std::make_unique<SidePanelEntry>(
      SidePanelType::kToolbar,
      SidePanelEntry::Key(SidePanelEntryId::kAboutThisSite),
      base::BindRepeating([](SidePanelEntryScope&) {
        auto view = SidePanelNativeView(std::make_unique<views::View>());
        view->SetPaintToLayer();
        view->layer()->SetFillsBoundsOpaquely(false);
        return view;
      }),
      /*default_content_width_callback=*/base::NullCallback());
  registry->Register(std::move(entry));
  coordinator()->SetNoDelaysForTesting(true);

  auto* side_panel =
      BrowserView::GetBrowserViewForBrowser(browser())->side_panel();

  // Set a custom container to control the animation time.
  auto* animation_coordinator = BrowserAnimationController::From(browser());
  auto container = base::MakeRefCounted<gfx::AnimationContainer>();
  animation_coordinator->SetAnimationContainerForTesting(
      SidePanelAnimations::kSidePanel, container.get());
  gfx::AnimationContainerTestApi test_api(container.get());

  coordinator()->ShowFrom(SidePanelEntryKey(SidePanelEntryId::kAboutThisSite),
                          gfx::Rect(0, 0, 100, 100));
  // Advance the animation by 150ms, at this point the browser view should own
  // the contents view.
  test_api.IncrementTime(base::Milliseconds(150));
  ASSERT_NE(BrowserView::GetBrowserViewForBrowser(browser())
                ->GetBrowserViewLayoutForTesting()
                ->side_panel_animation_content(),
            nullptr);
  ASSERT_EQ(side_panel->GetContentParentView()->children().size(), 0u);

  // Trigger the side panel to close, at this point the contents view should be
  // reparented to the side panel's ContentParentView.
  coordinator()->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/false);
  ASSERT_EQ(BrowserView::GetBrowserViewForBrowser(browser())
                ->GetBrowserViewLayoutForTesting()
                ->side_panel_animation_content(),
            nullptr);
  ASSERT_EQ(side_panel->GetContentParentView()->children().size(), 1u);
}
#endif

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    ShowFromAnimationReparentsContentViewIfInterruptedByADifferentShowAnimation) {
  // Deregister and reregister kAboutThisSite side panel with kToolbar
  // SidePanelType.
  global_registry()->Deregister(
      SidePanelEntry::Key(SidePanelEntryId::kAboutThisSite));
  auto* registry = SidePanelRegistry::From(browser()->GetActiveTabInterface());
  std::unique_ptr<SidePanelEntry> entry = std::make_unique<SidePanelEntry>(
      SidePanelType::kToolbar,
      SidePanelEntry::Key(SidePanelEntryId::kAboutThisSite),
      base::BindRepeating([](SidePanelEntryScope&) {
        auto view = SidePanelNativeView(std::make_unique<views::View>());
        view->SetPaintToLayer();
        view->layer()->SetFillsBoundsOpaquely(false);
        return view;
      }),
      /*default_content_width_callback=*/base::NullCallback());
  registry->Register(std::move(entry));

  // Deregister and reregister kShoppingInsights side panel with kToolbar
  // SidePanelType.
  registry->Deregister(
      SidePanelEntry::Key(SidePanelEntryId::kShoppingInsights));
  std::unique_ptr<SidePanelEntry> shopping_entry =
      std::make_unique<SidePanelEntry>(
          SidePanelType::kToolbar,
          SidePanelEntry::Key(SidePanelEntryId::kShoppingInsights),
          base::BindRepeating([](SidePanelEntryScope&) {
            auto view = SidePanelNativeView(std::make_unique<views::View>());
            view->SetPaintToLayer();
            view->layer()->SetFillsBoundsOpaquely(false);
            return view;
          }),
          /*default_content_width_callback=*/base::NullCallback());
  registry->Register(std::move(shopping_entry));
  coordinator()->SetNoDelaysForTesting(true);

  auto* side_panel =
      BrowserView::GetBrowserViewForBrowser(browser())->side_panel();

  // Set a custom container to control the animation time.
  auto* animation_coordinator = BrowserAnimationController::From(browser());
  auto container = base::MakeRefCounted<gfx::AnimationContainer>();
  animation_coordinator->SetAnimationContainerForTesting(
      SidePanelAnimations::kSidePanel, container.get());
  gfx::AnimationContainerTestApi test_api(container.get());

  coordinator()->ShowFrom(SidePanelEntryKey(SidePanelEntryId::kAboutThisSite),
                          gfx::Rect(0, 0, 100, 100));
  // Advance the animation by 150ms, at this point the browser view should own
  // the contents view.
  test_api.IncrementTime(base::Milliseconds(150));
  ASSERT_NE(BrowserView::GetBrowserViewForBrowser(browser())
                ->GetBrowserViewLayoutForTesting()
                ->side_panel_animation_content(),
            nullptr);
  ASSERT_EQ(side_panel->GetContentParentView()->children().size(), 0u);

  // Show the kShoppingInsights side panel mid content transition animation and
  // verify the content is correctly reparented.
  coordinator()->Show(SidePanelEntryId::kShoppingInsights);
  ASSERT_EQ(BrowserView::GetBrowserViewForBrowser(browser())
                ->GetBrowserViewLayoutForTesting()
                ->side_panel_animation_content(),
            nullptr);
  ASSERT_EQ(side_panel->GetContentParentView()->children().size(), 1u);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ToolbarHeightSidePanelClampsToToolbar) {
  Init();

  // Register a toolbar-height side panel entry.
  auto* registry = SidePanelRegistry::From(browser()->GetActiveTabInterface());
  registry->Deregister(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights));
  registry->Register(std::make_unique<SidePanelEntry>(
      SidePanelType::kToolbar,
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights),
      base::BindRepeating([](SidePanelEntryScope&) {
        return SidePanelNativeView(std::make_unique<views::View>());
      }),
      /*default_content_width_callback=*/base::NullCallback()));

  coordinator()->Show(SidePanelEntry::Id::kShoppingInsights);

  // Ensure the side panel is visible and laid out.
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  coordinator()->DisableAnimationsForTesting();
  views::test::RunScheduledLayout(browser_view);

  auto* side_panel = browser_view->side_panel();
  ASSERT_TRUE(side_panel->GetVisible());

  // Set the browser window to a specific width.
  // We need enough width for the toolbar minimum size + some side panel width.
  int toolbar_min_width = browser_view->toolbar()->GetMinimumSize().width();

  // Set window width to toolbar_min + 400.
  // This ensures remainder >= min_side_panel_width (approx 377), so it stays
  // on the same row, but is small enough to clamp a larger desired width.
  int target_window_width = toolbar_min_width + 400;

  // Resize the browser window.
  gfx::Rect bounds = browser_view->GetWidget()->GetWindowBoundsInScreen();
  bounds.set_width(target_window_width);
  browser_view->GetWidget()->SetBounds(bounds);
  views::test::RunScheduledLayout(browser_view);

  // Try to set side panel to 600.
  int desired_width = 600;
  side_panel->SetPanelWidth(desired_width);
  views::test::RunScheduledLayout(browser_view);

  // It should be clamped.
  EXPECT_LT(side_panel->width(), desired_width);

  // Verify it is taking up the remaining space roughly.
  // It should be around 400 - padding.
  EXPECT_GT(side_panel->width(), 300);
}

namespace {

// Runs `on_removed` inside RemovedFromWidget() while View::DoRemoveChildView()
// is on the stack.
class CallbackOnRemovedFromWidgetView : public views::View {
 public:
  explicit CallbackOnRemovedFromWidgetView(base::OnceClosure on_removed)
      : on_removed_(std::move(on_removed)) {}

  void RemovedFromWidget() override {
    views::View::RemovedFromWidget();
    if (on_removed_) {
      std::move(on_removed_).Run();
    }
  }

 private:
  base::OnceClosure on_removed_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    TabSwitchDeregisterDuringViewRemovalDoesNotUseAfterFree) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  browser()->GetTabStripModel()->ActivateTabAt(0);
  SidePanelRegistry* const tab0_registry = GetActiveTabRegistry();
  const SidePanelEntry::Key key(SidePanelEntry::Id::kShoppingInsights);

  views::ViewTracker content_view;
  bool deregistered = false;
  tab0_registry->Deregister(key);
  tab0_registry->Register(std::make_unique<SidePanelEntry>(
      key, base::BindLambdaForTesting([&](SidePanelEntryScope&) {
        auto view = std::make_unique<CallbackOnRemovedFromWidgetView>(
            base::BindLambdaForTesting(
                [&]() { deregistered = tab0_registry->Deregister(key); }));
        content_view.SetView(view.get());
        return SidePanelNativeView(std::move(view));
      }),
      /*default_content_width_callback=*/base::NullCallback()));
  base::WeakPtr<SidePanelEntry> weak_entry =
      tab0_registry->GetEntryForKey(key)->GetWeakPtr();

  coordinator()->Show(key);
  ASSERT_TRUE(coordinator()->IsSidePanelEntryShowing(key));
  ASSERT_NE(content_view.view(), nullptr);

  browser()->GetTabStripModel()->ActivateTabAt(1);

  EXPECT_TRUE(deregistered);
  EXPECT_FALSE(weak_entry);
  EXPECT_EQ(content_view.view(), nullptr);
  EXPECT_FALSE(coordinator()->IsSidePanelShowing());
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_TRUE(GetSidePanel()->GetContentParentView()->children().empty());
}

namespace {

class CallbackSidePanelEntryObserver : public SidePanelEntryObserver {
 public:
  CallbackSidePanelEntryObserver(base::OnceClosure on_will_hide,
                                 base::OnceClosure on_hidden)
      : on_will_hide_(std::move(on_will_hide)),
        on_hidden_(std::move(on_hidden)) {}

  void OnEntryWillHide(SidePanelEntry* entry,
                       SidePanelEntryHideReason reason) override {
    ++will_hide_count_;
    if (on_will_hide_) {
      std::move(on_will_hide_).Run();
    }
  }

  void OnEntryHidden(SidePanelEntry* entry,
                     SidePanelEntryHideReason reason) override {
    if (on_hidden_) {
      std::move(on_hidden_).Run();
    }
  }

  int will_hide_count() const { return will_hide_count_; }

 private:
  base::OnceClosure on_will_hide_;
  base::OnceClosure on_hidden_;
  int will_hide_count_ = 0;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ReopenSidePanelDuringOnEntryHiddenPreservesNewEntry) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  SidePanelEntry* const bookmarks_entry = global_registry()->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
  CallbackSidePanelEntryObserver observer(
      /*on_will_hide=*/base::NullCallback(), base::BindLambdaForTesting([&]() {
        coordinator()->Show(SidePanelEntry::Id::kReadingList);
      }));
  bookmarks_entry->AddObserver(&observer);

  coordinator()->Show(SidePanelEntry::Id::kBookmarks);
  ASSERT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks)));

  coordinator()->Close();

  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kReadingList)));
  EXPECT_TRUE(GetSidePanel()->GetVisible());
  EXPECT_EQ(GetSidePanel()->GetContentParentView()->children().size(), 1u);
  VerifyEntryExistenceAndValue(global_registry()->GetActiveEntry(),
                               SidePanelEntry::Id::kReadingList);
  bookmarks_entry->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    ReentrantDeregisterActiveEntryDuringViewRemovalCheckFails) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  browser()->GetTabStripModel()->ActivateTabAt(0);
  SidePanelRegistry* const tab0_registry = GetActiveTabRegistry();
  const SidePanelEntry::Key key(SidePanelEntry::Id::kShoppingInsights);

  bool trigger_deregister = false;
  tab0_registry->Deregister(key);
  tab0_registry->Register(std::make_unique<SidePanelEntry>(
      key,
      base::BindLambdaForTesting(
          [&trigger_deregister, tab0_registry, key](SidePanelEntryScope&) {
            return SidePanelNativeView(
                std::make_unique<CallbackOnRemovedFromWidgetView>(
                    base::BindLambdaForTesting(
                        [&trigger_deregister, tab0_registry, key]() {
                          if (trigger_deregister) {
                            tab0_registry->Deregister(key);
                          }
                        })));
          }),
      /*default_content_width_callback=*/base::NullCallback()));

  coordinator()->Show(key);
  ASSERT_TRUE(coordinator()->IsSidePanelEntryShowing(key));

  EXPECT_CHECK_DEATH({
    trigger_deregister = true;
    coordinator()->Show(SidePanelEntry::Id::kReadingList);
  });
  coordinator()->Close();
}

IN_PROC_BROWSER_TEST_F(
    SidePanelCoordinatorTest,
    DeregisterIncomingEntryDuringOnEntryWillHideClosesPanel) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  browser()->GetTabStripModel()->ActivateTabAt(0);
  SidePanelRegistry* const tab0_registry = GetActiveTabRegistry();
  const SidePanelEntry::Key incoming_key(SidePanelEntry::Id::kShoppingInsights);

  SidePanelEntry* const bookmarks_entry = global_registry()->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
  bool deregistered = false;
  CallbackSidePanelEntryObserver observer(
      base::BindLambdaForTesting(
          [&]() { deregistered = tab0_registry->Deregister(incoming_key); }),
      /*on_hidden=*/base::NullCallback());
  bookmarks_entry->AddObserver(&observer);

  coordinator()->Show(SidePanelEntry::Id::kBookmarks);
  ASSERT_TRUE(coordinator()->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks)));

  coordinator()->Show(incoming_key);

  EXPECT_TRUE(deregistered);
  EXPECT_EQ(observer.will_hide_count(), 1);
  EXPECT_FALSE(coordinator()->IsSidePanelShowing());
  EXPECT_FALSE(GetSidePanel()->GetVisible());
  EXPECT_TRUE(GetSidePanel()->GetContentParentView()->children().empty());
  bookmarks_entry->RemoveObserver(&observer);
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ShowWithOptionsWithoutFocusPreservesFocus) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  // Register a focusable entry so `RequestFocus()` on the entry's content view
  // moves `FocusManager`'s stored focus when `focus_on_show` is true.
  const SidePanelEntry::Key key(SidePanelEntry::Id::kAboutThisSite);
  ASSERT_TRUE(global_registry()->Register(std::make_unique<SidePanelEntry>(
      key, base::BindRepeating([](SidePanelEntryScope&) {
        auto view = std::make_unique<views::View>();
        view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
        view->GetViewAccessibility().SetRole(ax::mojom::Role::kRegion);
        view->GetViewAccessibility().SetName(u"Test side panel");
        return SidePanelNativeView(std::move(view));
      }),
      /*default_content_width_callback=*/base::NullCallback())));
  SidePanelEntry* const entry = global_registry()->GetEntryForKey(key);
  ASSERT_TRUE(entry);

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  views::FocusManager* const focus_manager = browser_view->GetFocusManager();
  ASSERT_TRUE(focus_manager);

  views::View* const contents_web_view =
      browser_view->GetActiveContentsWebView();
  ASSERT_TRUE(contents_web_view);
  contents_web_view->RequestFocus();
  ASSERT_EQ(focus_manager->GetStoredFocusView(), contents_web_view);

  SidePanelUI::ShowOptions no_focus_options(SidePanelOpenTrigger::kActorTask);
  no_focus_options.focus_on_show = false;
  coordinator()->Show(key, no_focus_options);

  ASSERT_TRUE(coordinator()->IsSidePanelEntryShowing(key));
  EXPECT_EQ(entry->last_open_trigger(), SidePanelOpenTrigger::kActorTask);
  EXPECT_EQ(focus_manager->GetStoredFocusView(), contents_web_view);
  EXPECT_FALSE(GetSidePanel()->Contains(focus_manager->GetStoredFocusView()));

  coordinator()->Close();
  ASSERT_FALSE(coordinator()->IsSidePanelShowing());
  EXPECT_EQ(focus_manager->GetStoredFocusView(), contents_web_view);

  // Opening with default `ShowOptions` (`focus_on_show = true`) moves focus
  // into the side panel.
  coordinator()->Show(key,
                      SidePanelUI::ShowOptions(
                          SidePanelOpenTrigger::kPinnedEntryToolbarButton));
  ASSERT_TRUE(coordinator()->IsSidePanelEntryShowing(key));
  EXPECT_EQ(entry->last_open_trigger(),
            SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  EXPECT_TRUE(GetSidePanel()->Contains(focus_manager->GetStoredFocusView()));
}

IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ShowWithOptionsSuppressesAnimationsAndCancelsClose) {
  Init();

  const SidePanelEntry::Key bookmarks_key(SidePanelEntry::Id::kBookmarks);
  SidePanelEntry* const bookmarks_entry =
      global_registry()->GetEntryForKey(bookmarks_key);
  ASSERT_TRUE(bookmarks_entry);

  // `suppress_animations = true` opens immediately without entering `kOpening`,
  // even when animations are enabled on the coordinator.
  SidePanelUI::ShowOptions options(
      SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  options.suppress_animations = true;
  coordinator()->Show(SidePanelEntry::Id::kBookmarks, options);

  EXPECT_EQ(GetSidePanel()->state(), SidePanel::State::kOpen);
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(bookmarks_key));
  EXPECT_EQ(bookmarks_entry->last_open_trigger(),
            SidePanelOpenTrigger::kPinnedEntryToolbarButton);

  // Start an animated close, then re-show the closing entry with `ShowOptions`
  // to verify the close is cancelled cleanly without animation.
  class HideCancelledObserver : public SidePanelEntryObserver {
   public:
    void OnEntryHideCancelled(SidePanelEntry* entry) override {
      hide_cancelled_ = true;
    }

    bool hide_cancelled() const { return hide_cancelled_; }

   private:
    bool hide_cancelled_ = false;
  };
  HideCancelledObserver observer;
  base::ScopedObservation<SidePanelEntry, SidePanelEntryObserver> observation(
      &observer);
  observation.Observe(bookmarks_entry);

  coordinator()->Close();
  ASSERT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);

  coordinator()->Show(SidePanelEntry::Id::kBookmarks, options);
  EXPECT_TRUE(observer.hide_cancelled());
  EXPECT_EQ(GetSidePanel()->state(), SidePanel::State::kOpen);
  EXPECT_TRUE(coordinator()->IsSidePanelEntryShowing(bookmarks_key));
}

namespace {

bool RegisterFocusableTestEntry(SidePanelRegistry* registry,
                                const SidePanelEntry::Key& key) {
  return registry->Register(std::make_unique<SidePanelEntry>(
      key, base::BindRepeating([](SidePanelEntryScope&) {
        auto view = std::make_unique<views::View>();
        view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
        view->GetViewAccessibility().SetRole(ax::mojom::Role::kRegion);
        view->GetViewAccessibility().SetName(u"Test side panel");
        return SidePanelNativeView(std::move(view));
      }),
      /*default_content_width_callback=*/base::NullCallback()));
}

}  // namespace

// Verifies crbug.com/593046030: opening an entry from a closed state via
// `kTabChanged` does not steal focus from the active tab.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ShowFromClosedWithTabChangedPreservesFocus) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  const SidePanelEntry::Key key(SidePanelEntry::Id::kAboutThisSite);
  ASSERT_TRUE(RegisterFocusableTestEntry(global_registry(), key));

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  views::FocusManager* const focus_manager = browser_view->GetFocusManager();
  views::View* const contents_web_view =
      browser_view->GetActiveContentsWebView();
  contents_web_view->RequestFocus();
  ASSERT_FALSE(coordinator()->IsSidePanelShowing());

  coordinator()->Show(
      key, SidePanelUI::ShowOptions(SidePanelOpenTrigger::kTabChanged));
  ASSERT_TRUE(coordinator()->IsSidePanelEntryShowing(key));
  EXPECT_EQ(focus_manager->GetStoredFocusView(), contents_web_view);
}

// Verifies crbug.com/593046030: replacing an open entry focuses the new entry
// only for non-tab-change opens with `focus_on_show` enabled.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ShowFocusesOnReplaceUnlessSuppressed) {
  Init();
  coordinator()->DisableAnimationsForTesting();

  const SidePanelEntry::Key key(SidePanelEntry::Id::kAboutThisSite);
  ASSERT_TRUE(RegisterFocusableTestEntry(global_registry(), key));

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  views::FocusManager* const focus_manager = browser_view->GetFocusManager();
  views::View* const contents_web_view =
      browser_view->GetActiveContentsWebView();

  // `focus_on_show = false` preserves focus on the active tab.
  coordinator()->Show(SidePanelEntry::Id::kBookmarks,
                      SidePanelOpenTrigger::kPinnedEntryToolbarButton,
                      /*suppress_animations=*/true);
  contents_web_view->RequestFocus();
  SidePanelUI::ShowOptions no_focus(SidePanelOpenTrigger::kActorTask);
  no_focus.focus_on_show = false;
  coordinator()->Show(key, no_focus);
  EXPECT_EQ(focus_manager->GetStoredFocusView(), contents_web_view);

  // `kTabChanged` preserves focus on the active tab.
  coordinator()->Show(SidePanelEntry::Id::kBookmarks,
                      SidePanelOpenTrigger::kPinnedEntryToolbarButton,
                      /*suppress_animations=*/true);
  contents_web_view->RequestFocus();
  coordinator()->Show(
      key, SidePanelUI::ShowOptions(SidePanelOpenTrigger::kTabChanged));
  EXPECT_EQ(focus_manager->GetStoredFocusView(), contents_web_view);

  // Default `focus_on_show = true` with a non-tab-change trigger focuses the
  // replacement entry.
  coordinator()->Show(SidePanelEntry::Id::kBookmarks,
                      SidePanelOpenTrigger::kPinnedEntryToolbarButton,
                      /*suppress_animations=*/true);
  contents_web_view->RequestFocus();
  coordinator()->Show(key,
                      SidePanelUI::ShowOptions(
                          SidePanelOpenTrigger::kPinnedEntryToolbarButton));
  EXPECT_TRUE(GetSidePanel()->Contains(focus_manager->GetStoredFocusView()));
}

// Verifies crbug.com/593046030: cancelling an animated close focuses the entry
// (including across `ShowFrom()` reparenting) only for non-tab-change opens
// with `focus_on_show` enabled.
IN_PROC_BROWSER_TEST_F(SidePanelCoordinatorTest,
                       ShowFocusesOnCancelCloseAndShowFrom) {
  const auto enable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  Init();

  const SidePanelEntry::Key key(SidePanelEntry::Id::kAboutThisSite);
  ASSERT_TRUE(RegisterFocusableTestEntry(global_registry(), key));

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  views::FocusManager* const focus_manager = browser_view->GetFocusManager();
  views::View* const contents_web_view =
      browser_view->GetActiveContentsWebView();

  coordinator()->Show(key, SidePanelOpenTrigger::kPinnedEntryToolbarButton,
                      /*suppress_animations=*/true);

  // `focus_on_show = false` and `kTabChanged` preserve focus on the active tab.
  SidePanelUI::ShowOptions no_focus(SidePanelOpenTrigger::kActorTask);
  no_focus.focus_on_show = false;
  contents_web_view->RequestFocus();
  coordinator()->Close();
  ASSERT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);
  coordinator()->Show(key, no_focus);
  EXPECT_EQ(focus_manager->GetStoredFocusView(), contents_web_view);

  coordinator()->Close();
  ASSERT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);
  coordinator()->Show(
      key, SidePanelUI::ShowOptions(SidePanelOpenTrigger::kTabChanged));
  EXPECT_EQ(focus_manager->GetStoredFocusView(), contents_web_view);

  // Default `focus_on_show = true` with a non-tab-change trigger focuses it.
  coordinator()->Close();
  ASSERT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);
  coordinator()->Show(key,
                      SidePanelUI::ShowOptions(
                          SidePanelOpenTrigger::kPinnedEntryToolbarButton));
  EXPECT_TRUE(GetSidePanel()->Contains(focus_manager->GetStoredFocusView()));

  // Cancelling via `ShowFrom()` still focuses the tracked content view after
  // `Open()` reparents it into `SidePanelAnimationContentView`.
  views::View* content_parent = GetSidePanel()->GetContentParentView();
  ASSERT_TRUE(content_parent && !content_parent->children().empty());
  views::ViewTracker entry_view_tracker(content_parent->children().front());
  contents_web_view->RequestFocus();
  coordinator()->Close();
  ASSERT_EQ(GetSidePanel()->state(), SidePanel::State::kClosing);
  coordinator()->ShowFrom(key, gfx::Rect(0, 0, 100, 100));
  ASSERT_NE(nullptr, entry_view_tracker.view());
  EXPECT_EQ(focus_manager->GetStoredFocusView(), entry_view_tracker.view());
}
