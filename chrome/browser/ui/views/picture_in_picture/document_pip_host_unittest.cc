// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/picture_in_picture/document_pip_host.h"

#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_bubble.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/recently_audible_helper.h"
#include "chrome/browser/ui/views/exclusive_access/exclusive_access_bubble_views.h"
#include "chrome/browser/ui/views/frame/scrim_view.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_contents_view.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_widget_delegate.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/permissions/permission_request_manager.h"
#include "components/web_modal/modal_dialog_host.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/fullscreen_types.h"
#include "content/public/browser/invalidate_type.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/common/window_container_type.mojom.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/picture_in_picture_window_options/picture_in_picture_window_options.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/non_client_view.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_LINUX)
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_linux.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/policy/dlp/dlp_content_tab_helper.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "content/public/test/scoped_pip_exclusion_override.h"
#include "ui/aura/window.h"
#include "ui/wm/core/window_properties.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/chrome_extension_web_contents_observer.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/tab_helper.h"
#include "chrome/browser/extensions/window_controller_list.h"
#include "chrome/browser/extensions/window_controller_list_observer.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_base_window.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/zoom/zoom_controller.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/view_type.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/base_window.h"
#include "ui/views/test/mock_native_widget.h"
#include "ui/views/window/frame_view.h"
#endif

namespace {

class RecordingOpenURLDelegate : public content::WebContentsDelegate {
 public:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    ++call_count_;
    source_ = source;
    disposition_ = params.disposition;
    url_ = params.url;
    return source;
  }

  int call_count() const { return call_count_; }
  content::WebContents* source() const { return source_; }
  ui::mojom::WindowOpenDisposition disposition() const { return disposition_; }
  const GURL& url() const { return url_; }

 private:
  int call_count_ = 0;
  raw_ptr<content::WebContents> source_ = nullptr;
  ui::mojom::WindowOpenDisposition disposition_ =
      ui::mojom::WindowOpenDisposition::kUnknown;
  GURL url_;
};

class RecordingAddNewContentsDelegate : public content::WebContentsDelegate {
 public:
  content::WebContents* AddNewContents(
      content::WebContents* source,
      std::unique_ptr<content::WebContents> new_contents,
      const GURL& target_url,
      ui::mojom::WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      bool user_gesture,
      bool* was_blocked) override {
    ++call_count_;
    source_ = source;
    disposition_ = disposition;
    // Retain ownership of the forwarded contents so the returned pointer stays
    // valid for the duration of the test.
    new_contents_ = std::move(new_contents);
    return new_contents_.get();
  }

  int call_count() const { return call_count_; }
  content::WebContents* source() const { return source_; }
  ui::mojom::WindowOpenDisposition disposition() const { return disposition_; }

 private:
  int call_count_ = 0;
  raw_ptr<content::WebContents> source_ = nullptr;
  ui::mojom::WindowOpenDisposition disposition_ =
      ui::mojom::WindowOpenDisposition::kUnknown;
  std::unique_ptr<content::WebContents> new_contents_;
};

blink::mojom::PictureInPictureWindowOptions MakeDefaultPipOptions() {
  blink::mojom::PictureInPictureWindowOptions opts;
  opts.width = 400;
  opts.height = 300;
  opts.disallow_return_to_opener = false;
  opts.prefer_initial_window_placement = false;
  return opts;
}

gfx::Rect MakeDefaultInitialBounds() {
  return gfx::Rect(20, 30, 400, 300);
}

class TestModalDialogHostObserver : public web_modal::ModalDialogHostObserver {
 public:
  TestModalDialogHostObserver() = default;
  ~TestModalDialogHostObserver() override = default;

  void OnPositionRequiresUpdate() override {
    ++on_position_requires_update_count_;
  }

  void OnHostDestroying() override { ++on_host_destroying_count_; }

  int on_position_requires_update_count() const {
    return on_position_requires_update_count_;
  }
  int on_host_destroying_count() const { return on_host_destroying_count_; }

 private:
  int on_position_requires_update_count_ = 0;
  int on_host_destroying_count_ = 0;
};

class DialogManagerDelegateTeardownObserver : public views::WidgetObserver {
 public:
  DialogManagerDelegateTeardownObserver(views::Widget* widget,
                                        content::WebContents* child)
      : child_(child) {
    observation_.Observe(widget);
  }
  ~DialogManagerDelegateTeardownObserver() override = default;

  void OnWidgetDestroying(views::Widget* widget) override {
    on_widget_destroying_called_ = true;
    if (child_) {
      if (auto* manager =
              web_modal::WebContentsModalDialogManager::FromWebContents(
                  child_)) {
        was_delegate_null_at_destruction_ = (manager->delegate() == nullptr);
      }
    }
    observation_.Reset();
  }

  bool on_widget_destroying_called() const {
    return on_widget_destroying_called_;
  }
  bool was_delegate_null_at_destruction() const {
    return was_delegate_null_at_destruction_;
  }

 private:
  raw_ptr<content::WebContents, DisableDanglingPtrDetection> child_ = nullptr;
  bool on_widget_destroying_called_ = false;
  bool was_delegate_null_at_destruction_ = false;
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
};

}  // namespace

class DocumentPipHostTest : public ChromeViewsTestBase {
 public:
  DocumentPipHostTest() = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    // In production, ChromeViewsDelegate honours
    // WidgetDelegate::use_desktop_widget_override() and selects
    // DesktopNativeWidgetAura for the PiP widget. The test ViewsDelegate
    // doesn't check that flag, so enable its equivalent here.
    test_views_delegate()->set_use_desktop_native_widgets(true);

    opener_web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    ASSERT_TRUE(opener_web_contents_);

    // Host the opener WebContents inside a test top-level widget so that
    // `opener->GetTopLevelNativeWindow()` returns a real native window -
    // DesktopNativeWidgetAura uses it as `params.parent` when the PiP widget
    // is initialized.
    opener_host_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    auto* web_view = opener_host_widget_->SetContentsView(
        std::make_unique<views::WebView>(&profile_));
    web_view->SetWebContents(opener_web_contents_.get());
    opener_host_widget_->Show();
  }

  void TearDown() override {
    // Resetting the opener destroys the DocumentPipHost (and its widget)
    // automatically, before views tear-down. Must happen before the host
    // widget that owns the WebView referencing it.
    opener_web_contents_.reset();
    opener_host_widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  content::WebContents* opener() { return opener_web_contents_.get(); }

  views::View* GetContentsView(DocumentPipHost* host) {
    return static_cast<DocumentPipWidgetDelegate*>(
               host->GetWidget()->widget_delegate())
        ->GetDocumentPipContentsView();
  }

  // Creates a DocumentPipHost attached to the opener with a PiP widget open.
  DocumentPipHost* CreateHostAndOpenPipWindow(
      DocumentPipShowMode show_mode = DocumentPipShowMode::kActivate) {
    DocumentPipHost::CreateForWebContents(opener());
    auto* host = DocumentPipHost::FromWebContents(opener());
    auto child =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    // Seed the PictureInPictureWindowManager's opener display, which production
    // sets via CalculateInitialPictureInPictureWindowBounds() before the host
    // is created (see
    // PictureInPictureWindowManager::EnterDocumentPictureInPicture).
    // DocumentPipFrameView::UpdateWindowBoundsForRequestedInnerSize(), run
    // during CreateAndShowPipWindow() below, CHECK()s that it is set.
    PictureInPictureWindowManager::GetInstance()
        ->CalculateInitialPictureInPictureWindowBounds(
            MakeDefaultPipOptions(),
            display::Screen::Get()->GetPrimaryDisplay());
    EXPECT_TRUE(
        host->CreateAndShowPipWindow(std::move(child), MakeDefaultPipOptions(),
                                     MakeDefaultInitialBounds(), show_mode));
    return host;
  }

 protected:
  // Must be declared before |profile_| because TestingProfile may post tasks.
  content::RenderViewHostTestEnabler test_render_host_factories_;
  TestingProfile profile_;
  std::unique_ptr<views::Widget> opener_host_widget_;
  std::unique_ptr<content::WebContents> opener_web_contents_;
};

// Verify that CreateForWebContents creates and attaches a host.
TEST_F(DocumentPipHostTest, CreateForWebContents_CreatesHost) {
  EXPECT_FALSE(DocumentPipHost::FromWebContents(opener()));
  CreateHostAndOpenPipWindow();
  EXPECT_TRUE(DocumentPipHost::FromWebContents(opener()));
}

// Calling CreateForWebContents a second time is a no-op.
TEST_F(DocumentPipHostTest, CreateForWebContents_IdempotentWhenExists) {
  DocumentPipHost* first = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(first);

  DocumentPipHost::CreateForWebContents(opener());

  EXPECT_EQ(first, DocumentPipHost::FromWebContents(opener()));
}

// The host should expose the opener, child WebContents, profile, and options.
TEST_F(DocumentPipHostTest, Accessors) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_EQ(opener(), host->GetOpenerWebContents());
  EXPECT_TRUE(host->GetChildWebContents());
  EXPECT_NE(opener(), host->GetChildWebContents());
  EXPECT_TRUE(host->GetProfile());
  EXPECT_EQ(400u, host->GetPipOptions().width);
  EXPECT_EQ(300u, host->GetPipOptions().height);
}

TEST_F(DocumentPipHostTest, AttachesRecentlyAudibleHelperToChildWebContents) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  RecentlyAudibleHelper* audible_helper =
      RecentlyAudibleHelper::FromWebContents(host->GetChildWebContents());
  ASSERT_TRUE(audible_helper);
  EXPECT_FALSE(audible_helper->WasRecentlyAudible());

  audible_helper->SetRecentlyAudibleForTesting();
  EXPECT_TRUE(audible_helper->WasRecentlyAudible());
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(DocumentPipHostTest, AttachesDlpContentTabHelperToChildWebContents) {
  auto ignore_dlp_rules_manager =
      policy::DlpContentTabHelper::IgnoreDlpRulesManagerForTesting();

  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_NE(nullptr, policy::DlpContentTabHelper::FromWebContents(
                         host->GetChildWebContents()));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
namespace {

extensions::WindowController* FindExtensionWindow(int window_id) {
  for (extensions::WindowController* controller :
       *extensions::WindowControllerList::GetInstance()) {
    if (controller->GetWindowId() == window_id) {
      return controller;
    }
  }
  return nullptr;
}

class PipExtensionWindowObserver
    : public extensions::WindowControllerListObserver,
      public content::WebContentsObserver {
 public:
  PipExtensionWindowObserver() {
    observation_.Observe(extensions::WindowControllerList::GetInstance());
  }

  void OnWindowControllerAdded(
      extensions::WindowController* controller) override {
    ++added;
    window_id = controller->GetWindowId();
    auto* child = controller->GetActiveTab();
    ASSERT_TRUE(child);
    EXPECT_EQ(window_id,
              sessions::SessionTabHelper::IdForWindowContainingTab(child).id());
    EXPECT_TRUE(extensions::TabHelper::FromWebContents(child));
    EXPECT_TRUE(zoom::ZoomController::FromWebContents(child));
    Observe(child);
  }

  void OnWindowControllerRemoved(
      extensions::WindowController* controller) override {
    ++removed;
    EXPECT_EQ(window_id, controller->GetWindowId());
    EXPECT_EQ(web_contents(), controller->GetActiveTab());
    EXPECT_TRUE(controller->window()->GetNativeWindow());
    EXPECT_FALSE(FindExtensionWindow(window_id));
  }

  void OnWindowBoundsChanged(
      extensions::WindowController* controller) override {
    EXPECT_EQ(window_id, controller->GetWindowId());
    ++bounds_changed;
  }

  void OnWindowFocusChanged(extensions::WindowController* controller,
                            bool has_focus) override {
    EXPECT_EQ(window_id, controller->GetWindowId());
    focus_changes.push_back(has_focus);
  }

  void WebContentsDestroyed() override {
    EXPECT_EQ(added, removed);
    EXPECT_FALSE(FindExtensionWindow(window_id));
    ++children_destroyed;
  }

  int added = 0;
  int removed = 0;
  int children_destroyed = 0;
  int window_id = -1;
  int bounds_changed = 0;
  std::vector<bool> focus_changes;

 private:
  base::ScopedObservation<extensions::WindowControllerList,
                          extensions::WindowControllerListObserver>
      observation_{this};
};

}  // namespace

TEST_F(DocumentPipHostTest, ExtensionWindowIdentityAndHelpers) {
  PipExtensionWindowObserver observer;
  auto* host = CreateHostAndOpenPipWindow();
  auto* child = host->GetChildWebContents();
  auto* controller = FindExtensionWindow(host->GetSessionId().id());
  ASSERT_TRUE(controller);
  EXPECT_EQ(1, observer.added);
  EXPECT_TRUE(host->GetSessionId().is_valid());
  EXPECT_TRUE(sessions::SessionTabHelper::IdForTab(child).is_valid());
  EXPECT_NE(host->GetSessionId(), sessions::SessionTabHelper::IdForTab(child));
  EXPECT_EQ(&profile_, controller->profile());
  EXPECT_FALSE(controller->GetBrowserWindowInterface());
  EXPECT_FALSE(controller->GetBrowser());
  EXPECT_EQ(1, controller->GetTabCount());
  EXPECT_EQ(child, controller->GetActiveTab());
  EXPECT_EQ(child, controller->GetWebContentsAt(0));
  EXPECT_FALSE(controller->GetWebContentsAt(-1));
  EXPECT_FALSE(controller->GetWebContentsAt(1));
  EXPECT_EQ(extensions::mojom::ViewType::kTabContents,
            extensions::GetViewType(child));
  EXPECT_TRUE(
      extensions::ChromeExtensionWebContentsObserver::FromWebContents(child));
  ASSERT_TRUE(extensions::TabHelper::FromWebContents(child));
  EXPECT_TRUE(extensions::TabHelper::FromWebContents(child)->script_executor());
  EXPECT_TRUE(zoom::ZoomController::FromWebContents(child));
  host->Close();
  EXPECT_EQ(1, observer.removed);
  EXPECT_EQ(1, observer.children_destroyed);
  EXPECT_FALSE(host->GetSessionId().is_valid());
}

TEST_F(DocumentPipHostTest, ExtensionWindowSerializationScrubsTabMetadata) {
  auto* host = CreateHostAndOpenPipWindow();
  auto* controller = FindExtensionWindow(host->GetSessionId().id());
  ASSERT_TRUE(controller);
  auto* child = host->GetChildWebContents();
  const GURL url("https://example.test/pip");
  content::WebContentsTester::For(child)->NavigateAndCommit(url);
  child->UpdateTitleForEntry(child->GetController().GetLastCommittedEntry(),
                             u"PiP title");

  using extensions::WindowController;
  constexpr auto context = extensions::mojom::ContextType::kPrivilegedExtension;
  auto value = controller->CreateWindowValueForExtension(
      nullptr, WindowController::kDontPopulateTabs, context);
  EXPECT_EQ(controller->GetWindowId(), value.FindInt("id"));
  EXPECT_EQ("normal", *value.FindString("type"));
  EXPECT_EQ("normal", *value.FindString("state"));
  EXPECT_EQ(false, value.FindBool("incognito"));
  EXPECT_EQ(true, value.FindBool("alwaysOnTop"));
  EXPECT_EQ(host->GetWidget()->IsActive(), value.FindBool("focused"));
  const gfx::Rect bounds = host->GetWidget()->GetWindowBoundsInScreen();
  EXPECT_EQ(bounds.x(), value.FindInt("left"));
  EXPECT_EQ(bounds.y(), value.FindInt("top"));
  EXPECT_EQ(bounds.width(), value.FindInt("width"));
  EXPECT_EQ(bounds.height(), value.FindInt("height"));
  EXPECT_FALSE(value.contains("tabs"));

  value = controller->CreateWindowValueForExtension(
      nullptr, WindowController::kPopulateTabs, context);
  const auto* tabs = value.FindList("tabs");
  ASSERT_TRUE(tabs);
  ASSERT_EQ(1u, tabs->size());
  const auto& tab = (*tabs)[0].GetDict();
  EXPECT_EQ(sessions::SessionTabHelper::IdForTab(child).id(),
            tab.FindInt("id"));
  EXPECT_EQ(controller->GetWindowId(), tab.FindInt("windowId"));
  EXPECT_EQ(0, tab.FindInt("index"));
  EXPECT_EQ(true, tab.FindBool("active"));
  EXPECT_EQ(true, tab.FindBool("selected"));
  EXPECT_EQ(true, tab.FindBool("highlighted"));
  EXPECT_FALSE(tab.contains("url"));
  EXPECT_FALSE(tab.contains("title"));
  EXPECT_FALSE(tab.contains("favIconUrl"));

  auto extension =
      extensions::ExtensionBuilder("tabs").AddAPIPermission("tabs").Build();
  auto permitted_tabs = controller->CreateTabList(extension.get(), context);
  ASSERT_EQ(1u, permitted_tabs.size());
  const auto& permitted_tab = permitted_tabs[0].GetDict();
  EXPECT_EQ(url.spec(), *permitted_tab.FindString("url"));
  EXPECT_EQ("PiP title", *permitted_tab.FindString("title"));
}

TEST_F(DocumentPipHostTest, ExtensionWindowVisibilityAndOptionsWithoutBrowser) {
  auto* host = CreateHostAndOpenPipWindow();
  auto* controller = FindExtensionWindow(host->GetSessionId().id());
  ASSERT_TRUE(controller);
  auto extension = extensions::ExtensionBuilder("extension").Build();
  EXPECT_TRUE(
      controller->IsVisibleToTabsAPIForExtension(extension.get(), false));
  EXPECT_TRUE(controller->IsVisibleToTabsAPIForExtension(nullptr, false));
  auto app = extensions::ExtensionBuilder(
                 "app", extensions::ExtensionBuilder::Type::PLATFORM_APP)
                 .Build();
  EXPECT_FALSE(controller->IsVisibleToTabsAPIForExtension(app.get(), true));
  EXPECT_FALSE(controller->OpenOptionsPage(
      extension.get(), GURL("https://example.test/options"), true));
  using extensions::WindowController;
  EXPECT_TRUE(
      controller->MatchesFilter(WindowController::GetFilterFromWindowTypes(
          {extensions::api::windows::WindowType::kNormal})));
  EXPECT_FALSE(
      controller->MatchesFilter(WindowController::GetFilterFromWindowTypes(
          {extensions::api::windows::WindowType::kPopup})));
}

TEST_F(DocumentPipHostTest,
       ExtensionWindowForwardsBoundsAndFocusNotifications) {
  PipExtensionWindowObserver observer;
  auto* host = CreateHostAndOpenPipWindow();
  auto* controller = FindExtensionWindow(host->GetSessionId().id());
  ASSERT_TRUE(controller);
  observer.bounds_changed = 0;

  // Initial bounds are seeded when the controller is created, so a redundant
  // callback with unchanged bounds does not emit a duplicate notification.
  host->OnWidgetBoundsChanged(host->GetWidget(),
                              host->GetWidget()->GetWindowBoundsInScreen());
  EXPECT_EQ(0, observer.bounds_changed);

  const gfx::Rect bounds(45, 55, 450, 350);
  controller->window()->SetBounds(bounds);
  EXPECT_EQ(bounds, controller->window()->GetBounds());
  EXPECT_EQ(1, observer.bounds_changed);

  // Duplicate bounds updates are suppressed.
  host->GetWidget()->SetBounds(bounds);
  host->OnWidgetBoundsChanged(host->GetWidget(), bounds);
  EXPECT_EQ(1, observer.bounds_changed);

  // Only activation notifies WindowControllerList on desktop; focus leaving all
  // Chrome windows is handled separately by WindowsEventRouter.
  observer.focus_changes.clear();
  host->OnWidgetActivationChanged(host->GetWidget(), false);
  EXPECT_TRUE(observer.focus_changes.empty());
  host->OnWidgetActivationChanged(host->GetWidget(), true);
  EXPECT_EQ(std::vector<bool>{true}, observer.focus_changes);
}

TEST_F(DocumentPipHostTest, ExtensionWindowCoalescesUserBoundsChanges) {
  PipExtensionWindowObserver observer;
  auto* host = CreateHostAndOpenPipWindow();
  views::Widget* widget = host->GetWidget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(FindExtensionWindow(host->GetSessionId().id()));
  observer.bounds_changed = 0;

  TestModalDialogHostObserver modal_observer;
  host->AddObserver(&modal_observer);

  // During an interactive user move/resize, extension bounds notifications are
  // suppressed while modal dialog repositioning still updates live.
  widget->OnNativeWidgetBeginUserBoundsChange();
  const gfx::Rect step1_bounds(50, 60, 420, 310);
  const gfx::Rect step2_bounds(70, 80, 460, 340);
  widget->SetBounds(step1_bounds);
  EXPECT_EQ(0, observer.bounds_changed);
  const int modal_updates_after_step1 =
      modal_observer.on_position_requires_update_count();
  EXPECT_GT(modal_updates_after_step1, 0);

  widget->SetBounds(step2_bounds);
  EXPECT_EQ(0, observer.bounds_changed);
  EXPECT_GT(modal_observer.on_position_requires_update_count(),
            modal_updates_after_step1);

  widget->OnNativeWidgetEndUserBoundsChange();
  EXPECT_EQ(1, observer.bounds_changed);
  EXPECT_EQ(step2_bounds, widget->GetWindowBoundsInScreen());

  // A user drag that returns to the starting bounds before ending does not emit
  // a redundant notification.
  widget->OnNativeWidgetBeginUserBoundsChange();
  widget->SetBounds(step1_bounds);
  widget->SetBounds(step2_bounds);
  EXPECT_EQ(1, observer.bounds_changed);
  widget->OnNativeWidgetEndUserBoundsChange();
  EXPECT_EQ(1, observer.bounds_changed);

  host->RemoveObserver(&modal_observer);
}

TEST_F(DocumentPipHostTest,
       ExtensionWindowCloseMidUserBoundsChangeResetsStateForReopen) {
  PipExtensionWindowObserver observer;
  auto* host = CreateHostAndOpenPipWindow();
  views::Widget* widget = host->GetWidget();
  ASSERT_TRUE(widget);
  observer.bounds_changed = 0;

  // Begin an interactive user bounds change and close the window without ending
  // the drag loop.
  widget->OnNativeWidgetBeginUserBoundsChange();
  widget->SetBounds(gfx::Rect(60, 70, 430, 320));
  EXPECT_EQ(0, observer.bounds_changed);
  host->Close();
  ASSERT_EQ(nullptr, host->GetWidget());

  // Late begin/end callbacks when no widget is open must be safe no-ops.
  host->OnWindowBeginUserBoundsChange();
  host->OnWindowEndUserBoundsChange();
  EXPECT_EQ(0, observer.bounds_changed);

  // Reopening a new PiP window on the same host must start with clean bounds
  // tracking state so subsequent programmatic bounds changes notify normally.
  EXPECT_EQ(host, CreateHostAndOpenPipWindow());
  observer.bounds_changed = 0;
  const gfx::Rect reopened_bounds(85, 95, 470, 360);
  host->GetWidget()->SetBounds(reopened_bounds);
  EXPECT_EQ(1, observer.bounds_changed);
}

TEST_F(DocumentPipHostTest, ExtensionWindowControllerUsesHostWidget) {
  auto* host = CreateHostAndOpenPipWindow();
  auto* controller = FindExtensionWindow(host->GetSessionId().id());
  ASSERT_TRUE(controller);
  EXPECT_EQ(host->GetWidget()->GetNativeWindow(),
            controller->window()->GetNativeWindow());
  controller->SetFullscreenMode(true, GURL("chrome-extension://example/"));
  EXPECT_FALSE(host->GetWidget()->IsFullscreen());
}

TEST_F(DocumentPipHostTest, ExtensionWindowAdapterOperations) {
  // Test adapter forwarding without the native window manager overriding the
  // requested z-order.
  test_views_delegate()->set_use_desktop_native_widgets(false);
  // The in-process activation client needs another window to activate.
  auto other_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  other_widget->Show();
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  DocumentPipBaseWindow base_window(*widget);
  ui::BaseWindow* window = &base_window;
  EXPECT_EQ(widget->GetNativeWindow(), window->GetNativeWindow());
  EXPECT_EQ(widget->GetRestoredBounds(), window->GetRestoredBounds());
  EXPECT_EQ(ui::mojom::WindowShowState::kNormal, window->GetRestoredState());
  EXPECT_EQ(widget->IsActive(), window->IsActive());
  EXPECT_EQ(widget->IsMaximized(), window->IsMaximized());
  EXPECT_EQ(widget->IsMinimized(), window->IsMinimized());
  EXPECT_EQ(widget->IsFullscreen(), window->IsFullscreen());

  EXPECT_FALSE(window->IsVisible());
  window->Show();
  EXPECT_TRUE(window->IsVisible());
  EXPECT_TRUE(window->IsActive());
  window->Hide();
  EXPECT_FALSE(window->IsVisible());
  other_widget->Activate();
  window->ShowInactive();
  EXPECT_TRUE(window->IsVisible());
  EXPECT_FALSE(window->IsActive());
  window->Show();
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_TRUE(window->IsActive());
  window->ShowInactive();
  EXPECT_TRUE(window->IsActive());
  // Native deactivation is unsupported on macOS; forwarding is tested below.
  other_widget->Activate();
  EXPECT_FALSE(window->IsActive());
  window->ShowInactive();
  EXPECT_FALSE(window->IsActive());
  window->Activate();
  EXPECT_TRUE(window->IsActive());
  window->Maximize();
  EXPECT_FALSE(window->IsMaximized());
  EXPECT_FALSE(window->IsFullscreen());
  window->Minimize();
  EXPECT_FALSE(window->IsMinimized());
  window->Restore();
  EXPECT_FALSE(window->IsMinimized());
  window->FlashFrame(true);
  window->FlashFrame(false);
  window->SetZOrderLevel(ui::ZOrderLevel::kNormal);
  EXPECT_EQ(ui::ZOrderLevel::kNormal, widget->GetZOrderLevel());
  window->SetZOrderLevel(ui::ZOrderLevel::kFloatingWindow);
  EXPECT_EQ(ui::ZOrderLevel::kFloatingWindow, window->GetZOrderLevel());
}

TEST_F(DocumentPipHostTest, ExtensionWindowAdapterForwardsDeactivation) {
  auto widget = std::make_unique<views::Widget>();
  auto native_widget =
      std::make_unique<testing::NiceMock<views::MockNativeWidget>>(
          widget.get());
  ON_CALL(*native_widget, CreateFrameView).WillByDefault([]() {
    return std::make_unique<views::FrameView>();
  });
  auto params = CreateParams(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                             views::Widget::InitParams::TYPE_WINDOW);
  params.native_widget = native_widget.get();
  widget->Init(std::move(params));

  {
    DocumentPipBaseWindow window(*widget);
    EXPECT_CALL(*native_widget, Deactivate());
    window.Deactivate();
    EXPECT_CALL(*native_widget, IsActive()).WillOnce(testing::Return(false));
    EXPECT_FALSE(window.IsActive());
  }
  widget.reset();
}

enum class ExtensionClosePath {
  kHost,
  kChild,
  kWidget,
  kNativeWidget,
  kExtension,
  kOpenerNavigation,
  kOpenerDestruction,
};

class DocumentPipExtensionCloseTest
    : public DocumentPipHostTest,
      public testing::WithParamInterface<ExtensionClosePath> {};

TEST_P(DocumentPipExtensionCloseTest,
       UnregistersBeforeDestructionAndCanReopen) {
  PipExtensionWindowObserver observer;
  auto* host = CreateHostAndOpenPipWindow();
  const SessionID window_id = host->GetSessionId();
  const SessionID tab_id =
      sessions::SessionTabHelper::IdForTab(host->GetChildWebContents());
  switch (GetParam()) {
    case ExtensionClosePath::kHost:
      host->Close();
      break;
    case ExtensionClosePath::kChild:
      host->CloseContents(host->GetChildWebContents());
      break;
    case ExtensionClosePath::kWidget:
      host->GetWidget()->Close();
      break;
    case ExtensionClosePath::kNativeWidget:
      host->GetWidget()->CloseNow();
      break;
    case ExtensionClosePath::kExtension:
      FindExtensionWindow(window_id.id())->window()->Close();
      break;
    case ExtensionClosePath::kOpenerNavigation:
      content::WebContentsTester::For(opener())->NavigateAndCommit(
          GURL("https://example.test/next"));
      break;
    case ExtensionClosePath::kOpenerDestruction:
      opener_web_contents_.reset();
      break;
  }
  EXPECT_EQ(1, observer.removed);
  EXPECT_EQ(1, observer.children_destroyed);
  EXPECT_FALSE(FindExtensionWindow(window_id.id()));
  if (opener()) {
    host->Close();
    EXPECT_EQ(1, observer.removed);
    EXPECT_EQ(host, CreateHostAndOpenPipWindow());
    EXPECT_NE(window_id, host->GetSessionId());
    EXPECT_NE(tab_id, sessions::SessionTabHelper::IdForTab(
                          host->GetChildWebContents()));
    EXPECT_EQ(2, observer.added);
    host->Close();
    EXPECT_EQ(2, observer.removed);
    EXPECT_EQ(2, observer.children_destroyed);
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    DocumentPipExtensionCloseTest,
    testing::Values(ExtensionClosePath::kHost,
                    ExtensionClosePath::kChild,
                    ExtensionClosePath::kWidget,
                    ExtensionClosePath::kNativeWidget,
                    ExtensionClosePath::kExtension,
                    ExtensionClosePath::kOpenerNavigation,
                    ExtensionClosePath::kOpenerDestruction));
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

// The host creates a Widget with a DocumentPipWidgetDelegate.
TEST_F(DocumentPipHostTest, WidgetIsCreated) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  views::Widget* w = host->GetWidget();
  ASSERT_TRUE(w);
  EXPECT_FALSE(w->IsClosed());
}

TEST_F(DocumentPipHostTest, WindowTitleUpdatesWithOpener) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://example.com/"));
  auto* entry = opener()->GetController().GetLastCommittedEntry();
  ASSERT_TRUE(entry);
  opener()->UpdateTitleForEntry(entry, u"Original\ntitle");

  auto* host = CreateHostAndOpenPipWindow();
  auto* widget = host->GetWidget();
  ASSERT_TRUE(widget);
  auto& root_accessibility = widget->GetRootView()->GetViewAccessibility();
  EXPECT_EQ(u"Originaltitle", widget->widget_delegate()->GetWindowTitle());
  EXPECT_EQ(u"Originaltitle", root_accessibility.GetCachedName());

  opener()->UpdateTitleForEntry(entry, u"Updated\ntitle");
  EXPECT_EQ(u"Updatedtitle", widget->widget_delegate()->GetWindowTitle());
  EXPECT_EQ(u"Updatedtitle", root_accessibility.GetCachedName());

  content::WebContentsTester::For(host->GetChildWebContents())
      ->SetTitle(u"Child title");
  host->NavigationStateChanged(host->GetChildWebContents(),
                               content::INVALIDATE_TYPE_TITLE);
  EXPECT_EQ(u"Updatedtitle", root_accessibility.GetCachedName());

  host->Close();
  opener()->UpdateTitleForEntry(entry, u"Title after PiP closes");
  EXPECT_FALSE(host->GetWidget());
}

// Regression test for crbug.com/519833771: opening the PiP window builds the
// DocumentPipFrameView, which computes the opener's security state to render
// the origin chip security icon. This populated path must complete without
// crashing.
TEST_F(DocumentPipHostTest, OpenPipWindow_PopulatesSecurityStateWithoutCrash) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  views::Widget* widget = host->GetWidget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->non_client_view()->frame_view());
}

// FromChildWebContents resolves the host from the child (PiP) WebContents.
TEST_F(DocumentPipHostTest, FromChildWebContents_ResolvesHost) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::WebContents* child = host->GetChildWebContents();
  ASSERT_TRUE(child);
  EXPECT_EQ(host, DocumentPipHost::FromChildWebContents(child));
}

// FromChildWebContents returns null for the opener and for null input.
TEST_F(DocumentPipHostTest, FromChildWebContents_ReturnsNullForNonChild) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_EQ(nullptr, DocumentPipHost::FromChildWebContents(opener()));
  EXPECT_EQ(nullptr, DocumentPipHost::FromChildWebContents(nullptr));
}

// UpdateContentSettingsIcons forwards to the frame view without crashing.
TEST_F(DocumentPipHostTest, UpdateContentSettingsIcons_DoesNotCrash) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  host->UpdateContentSettingsIcons();
}

// After CreatePipWidget(), the child WebContents is hosted in the
// DocumentPipContentsView (a views::WebView).
TEST_F(DocumentPipHostTest, ChildWebContentsInWebView) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  auto* delegate = static_cast<DocumentPipWidgetDelegate*>(
      host->GetWidget()->widget_delegate());
  ASSERT_TRUE(delegate);

  auto* contents_view = delegate->GetDocumentPipContentsView();
  ASSERT_TRUE(contents_view);
  EXPECT_EQ(host->GetChildWebContents(), contents_view->web_contents());
}

// The widget delegate has the correct properties.
TEST_F(DocumentPipHostTest, WidgetDelegateProperties) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  auto* delegate = host->GetWidget()->widget_delegate();
  ASSERT_TRUE(delegate);

  EXPECT_TRUE(delegate->CanResize());
  EXPECT_FALSE(delegate->CanMaximize());
  EXPECT_FALSE(delegate->CanMinimize());
  EXPECT_FALSE(delegate->CanFullscreen());
}

// GetDisplayMode returns kPictureInPicture for the child WebContents.
TEST_F(DocumentPipHostTest, GetDisplayMode_ReturnsPictureInPicture) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_EQ(blink::mojom::DisplayMode::kPictureInPicture,
            host->GetDisplayMode(host->GetChildWebContents()));
}

// When the child requests closure, the host tears down the widget (and with it
// the child WebContents) but stays alive on the opener.
TEST_F(DocumentPipHostTest, CloseContents_TearsDownWidgetAndChild) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);
  content::WebContents* child = host->GetChildWebContents();
  content::WebContentsDestroyedWatcher child_destroyed_watcher(child);

  // Simulate the child requesting its own closure.
  host->CloseContents(child);

  // The host remains attached to the opener.
  EXPECT_EQ(host, DocumentPipHost::FromWebContents(opener()));
  // But the widget and child WebContents are gone.
  EXPECT_EQ(nullptr, host->GetWidget());
  EXPECT_EQ(nullptr, host->GetChildWebContents());
  EXPECT_TRUE(child_destroyed_watcher.IsDestroyed());
}

// Destroying the opener WebContents destroys the host cleanly.
// DocumentPipHost is a WebContentsUserData, so it is automatically destroyed
// when the opener WebContents is destroyed. The destructor calls
// ClosePipWindow().
TEST_F(DocumentPipHostTest, OpenerDestroyed_HostClosedCleanly) {
  CreateHostAndOpenPipWindow();
  ASSERT_TRUE(DocumentPipHost::FromWebContents(opener()));

  // Destroy the opener; the host is destroyed as UserData without crashing.
  opener_web_contents_.reset();
}

#if BUILDFLAG(IS_LINUX)
TEST_F(DocumentPipHostTest, LinuxFrameHintsAfterOpenerDestruction) {
  auto* host = CreateHostAndOpenPipWindow();
  auto* native_host = static_cast<views::DesktopWindowTreeHostLinux*>(
      host->GetWidget()->GetNativeWindow()->GetHost());
  auto native_host_weak = native_host->GetWeakPtr();

  opener_web_contents_.reset();

  // The native host closes asynchronously and can still receive X11 events.
  ASSERT_TRUE(native_host_weak);
  native_host->UpdateFrameHints();
}
#endif

#if BUILDFLAG(IS_WIN)
namespace {

bool IsWidgetExcludedFromScreenCapture(DocumentPipHost* host) {
  return host->GetWidget()->GetNativeView()->GetProperty(
      wm::kExcludeFromScreenCaptureKey);
}

}  // namespace

// The opener can already be capturing the screen when the PiP window opens.
TEST_F(DocumentPipHostTest, ScreenCaptureExclusion_AppliedWhenWindowOpens) {
  content::ScopedPipExclusionOverride exclusion_override(true);

  DocumentPipHost* host = CreateHostAndOpenPipWindow();

  EXPECT_TRUE(IsWidgetExcludedFromScreenCapture(host));
  // Close while the override is alive, since the host observes it.
  host->Close();
}

// The capture can also start and stop while the PiP window is open.
TEST_F(DocumentPipHostTest, ScreenCaptureExclusion_FollowsStateChanges) {
  content::ScopedPipExclusionOverride exclusion_override(false);
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  EXPECT_FALSE(IsWidgetExcludedFromScreenCapture(host));

  exclusion_override.SetExcluded(true);
  EXPECT_TRUE(IsWidgetExcludedFromScreenCapture(host));

  exclusion_override.SetExcluded(false);
  EXPECT_FALSE(IsWidgetExcludedFromScreenCapture(host));
  host->Close();
}

// A closed window stops listening, and a reopened one picks up the current
// state again.
TEST_F(DocumentPipHostTest, ScreenCaptureExclusion_ClosedWindowStopsObserving) {
  content::ScopedPipExclusionOverride exclusion_override(false);
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  host->Close();

  // Would reach the destroyed widget if the host were still observing.
  exclusion_override.SetExcluded(true);

  EXPECT_EQ(host, CreateHostAndOpenPipWindow());
  EXPECT_TRUE(IsWidgetExcludedFromScreenCapture(host));
  host->Close();
}
#endif  // BUILDFLAG(IS_WIN)

// After the PiP window is closed, CreateAndShowPipWindow() can be called again
// with a
// new child WebContents to re-open the PiP window.
TEST_F(DocumentPipHostTest, ReopenAfterClose) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  // Close the first PiP window.
  host->CloseContents(host->GetChildWebContents());
  EXPECT_EQ(nullptr, host->GetWidget());
  EXPECT_EQ(nullptr, host->GetChildWebContents());

  // Re-open with a new child WebContents.
  auto new_child =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  host->CreateAndShowPipWindow(std::move(new_child), MakeDefaultPipOptions(),
                               MakeDefaultInitialBounds(),
                               DocumentPipShowMode::kActivate);

  EXPECT_TRUE(host->GetWidget());
  EXPECT_TRUE(host->GetChildWebContents());
}

// Regression test for a leak of the WidgetDelegate: with CLIENT_OWNS_WIDGET
// and without SetOwnedByWidget(), the Widget never deletes its delegate, so
// the host must own and destroy it. Verify the delegate is actually destroyed
// (not just unlinked) both when the PiP window is closed and when the host
// itself goes away.
TEST_F(DocumentPipHostTest, ClosePipWindow_DestroysWidgetDelegate) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  auto* delegate = static_cast<DocumentPipWidgetDelegate*>(
      host->GetWidget()->widget_delegate());
  ASSERT_TRUE(delegate);
  base::WeakPtr<DocumentPipWidgetDelegate> delegate_weak =
      delegate->GetWeakPtr();

  host->CloseContents(host->GetChildWebContents());

  EXPECT_FALSE(delegate_weak);
}

TEST_F(DocumentPipHostTest, OpenerDestroyed_DestroysWidgetDelegate) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  auto* delegate = static_cast<DocumentPipWidgetDelegate*>(
      host->GetWidget()->widget_delegate());
  ASSERT_TRUE(delegate);
  base::WeakPtr<DocumentPipWidgetDelegate> delegate_weak =
      delegate->GetWeakPtr();

  // Destroying the opener WebContents destroys the host (it is UserData),
  // which in turn must destroy the delegate.
  opener_web_contents_.reset();

  EXPECT_FALSE(delegate_weak);
}

// --- WebContentsDelegate surface tests ---

// IsWebContentsCreationOverridden returns false - popups are forwarded to the
// opener in AddNewContents(), not blocked at creation.
TEST_F(DocumentPipHostTest, IsWebContentsCreationOverridden_ReturnsFalse) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_FALSE(host->IsWebContentsCreationOverridden(
      /*opener=*/nullptr, /*source_site_instance=*/nullptr,
      content::mojom::WindowContainerType::NORMAL, GURL(), std::string(),
      GURL()));
}

// AddNewContents forwards to the opener's delegate. If the opener has no
// delegate, the popup is blocked.
TEST_F(DocumentPipHostTest, AddNewContents_BlocksWhenOpenerHasNoDelegate) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  // The test opener has no delegate set. Popup should be blocked.
  bool was_blocked = false;
  auto popup =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  host->AddNewContents(host->GetChildWebContents(), std::move(popup), GURL(),
                       ui::mojom::WindowOpenDisposition::kNewPopup,
                       blink::mojom::WindowFeatures(), /*user_gesture=*/false,
                       &was_blocked);
  EXPECT_TRUE(was_blocked);
}

// Same-window navigations are not allowed inside standalone Document PiP. The
// PiP window is closed instead of navigating either the PiP or opener contents.
TEST_F(DocumentPipHostTest, OpenURLFromTab_CurrentTabClosesPipWindow) {
  RecordingOpenURLDelegate opener_delegate;
  opener()->SetDelegate(&opener_delegate);
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);
  content::WebContents* child = host->GetChildWebContents();
  content::WebContentsDestroyedWatcher child_destroyed_watcher(child);

  content::OpenURLParams params =
      content::OpenURLParams::CreateRendererInitiated(
          GURL("https://example.test/"),
          ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK, content::Referrer(),
          child->GetPrimaryMainFrame()->GetCurrentInitiatorNavigationState());
  EXPECT_EQ(nullptr, host->OpenURLFromTab(child, params, base::NullCallback()));

  EXPECT_EQ(0, opener_delegate.call_count());
  EXPECT_TRUE(host->GetWidget());
  EXPECT_EQ(child, host->GetChildWebContents());
  EXPECT_FALSE(child_destroyed_watcher.IsDestroyed());

  content::RunAllTasksUntilIdle();

  EXPECT_EQ(nullptr, host->GetWidget());
  EXPECT_EQ(nullptr, host->GetChildWebContents());
  EXPECT_TRUE(child_destroyed_watcher.IsDestroyed());
  opener()->SetDelegate(nullptr);
}

// Cross-window navigations from PiP are routed to the opener delegate.
TEST_F(DocumentPipHostTest, OpenURLFromTab_NewForegroundTabRoutesToOpener) {
  RecordingOpenURLDelegate opener_delegate;
  opener()->SetDelegate(&opener_delegate);
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);
  content::WebContents* child = host->GetChildWebContents();
  const GURL url("https://example.test/");

  content::OpenURLParams params =
      content::OpenURLParams::CreateRendererInitiated(
          url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK, content::Referrer(),
          child->GetPrimaryMainFrame()->GetCurrentInitiatorNavigationState());
  EXPECT_EQ(opener(),
            host->OpenURLFromTab(child, params, base::NullCallback()));

  EXPECT_EQ(1, opener_delegate.call_count());
  EXPECT_EQ(opener(), opener_delegate.source());
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            opener_delegate.disposition());
  EXPECT_EQ(url, opener_delegate.url());
  EXPECT_TRUE(host->GetWidget());
  EXPECT_TRUE(host->GetChildWebContents());
  opener()->SetDelegate(nullptr);
}

// GetFullscreenState returns a default (non-fullscreen) state. This is a
// hot-path method called ~456 times per session.
TEST_F(DocumentPipHostTest, GetFullscreenState_ReturnsNonFullscreen) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::FullscreenState state =
      host->GetFullscreenState(host->GetChildWebContents());
  EXPECT_EQ(content::FullscreenMode::kWindowed, state.target_mode);
}

// IsFullscreenForTabOrPending returns false. Another hot-path method.
TEST_F(DocumentPipHostTest, IsFullscreenForTabOrPending_ReturnsFalse) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_FALSE(host->IsFullscreenForTabOrPending(host->GetChildWebContents()));
}

// CanEnterFullscreenModeForTab returns false - PiP windows cannot go
// fullscreen.
TEST_F(DocumentPipHostTest, CanEnterFullscreenModeForTab_ReturnsFalse) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_FALSE(
      host->CanEnterFullscreenModeForTab(/*requesting_frame=*/nullptr));
}

// GetCanResize returns true - PiP windows are resizable.
TEST_F(DocumentPipHostTest, GetCanResize_ReturnsTrue) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_TRUE(host->GetCanResize());
}

// GetWindowShowState delegates to the widget and returns a valid state.
TEST_F(DocumentPipHostTest, GetWindowShowState_ReturnsNormalState) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  // The widget is not minimized/maximized/fullscreen after creation.
  ui::mojom::WindowShowState state = host->GetWindowShowState();
  EXPECT_EQ(ui::mojom::WindowShowState::kNormal, state);
}

// GetWindowShowState returns kDefault when there is no widget.
TEST_F(DocumentPipHostTest, GetWindowShowState_NoWidget_ReturnsDefault) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);
  host->CloseContents(host->GetChildWebContents());

  EXPECT_EQ(ui::mojom::WindowShowState::kDefault, host->GetWindowShowState());
}

// CanOverscrollContent returns false.
TEST_F(DocumentPipHostTest, CanOverscrollContent_ReturnsFalse) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_FALSE(host->CanOverscrollContent());
}

// IsBackForwardCacheSupported returns true.
TEST_F(DocumentPipHostTest, IsBackForwardCacheSupported_ReturnsTrue) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_TRUE(host->IsBackForwardCacheSupported(*host->GetChildWebContents()));
}

// ShouldFocusLocationBarByDefault returns false - PiP has no location bar.
TEST_F(DocumentPipHostTest, ShouldFocusLocationBarByDefault_ReturnsFalse) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_FALSE(
      host->ShouldFocusLocationBarByDefault(host->GetChildWebContents()));
}

// ShouldUseInstancedSystemMediaControls returns false.
TEST_F(DocumentPipHostTest,
       ShouldUseInstancedSystemMediaControls_ReturnsFalse) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_FALSE(host->ShouldUseInstancedSystemMediaControls());
}

// GetResponsibleWebContents returns the PiP WebContents itself.
TEST_F(DocumentPipHostTest, GetResponsibleWebContents_ReturnsPipContents) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::WebContents* child = host->GetChildWebContents();
  EXPECT_EQ(child, host->GetResponsibleWebContents(child));
}

// GetTitleForMediaControls returns an empty string.
TEST_F(DocumentPipHostTest, GetTitleForMediaControls_ReturnsEmpty) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_TRUE(
      host->GetTitleForMediaControls(host->GetChildWebContents()).empty());
}

// DidAddMessageToConsole returns false - does not consume the message.
TEST_F(DocumentPipHostTest, DidAddMessageToConsole_DoesNotConsume) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_FALSE(host->DidAddMessageToConsole(
      host->GetChildWebContents(), blink::mojom::ConsoleMessageLevel::kInfo,
      u"test message",
      /*line_no=*/1, u"test_source"));
}

// GetJavaScriptDialogManager returns the TabModalDialogManager attached to the
// child WebContents during CreateAndShowPipWindow(), so JS dialogs
// (alert/confirm/prompt) are shown rather than auto-suppressed.
TEST_F(DocumentPipHostTest, GetJavaScriptDialogManager_ReturnsManager) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_NE(nullptr,
            host->GetJavaScriptDialogManager(host->GetChildWebContents()));
}

// IsContentsActive always returns true for PiP.
TEST_F(DocumentPipHostTest, IsContentsActive_ReturnsTrue) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_TRUE(host->IsContentsActive(host->GetChildWebContents()));
}

TEST_F(DocumentPipHostTest, OpenPipWindowFocusesContents) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  auto* contents_view = static_cast<DocumentPipWidgetDelegate*>(
                            host->GetWidget()->widget_delegate())
                            ->GetDocumentPipContentsView();
  ASSERT_TRUE(contents_view);
  if (!host->GetWidget()->IsActive()) {
    host->OnWidgetActivationChanged(host->GetWidget(), /*active=*/true);
  }
  EXPECT_TRUE(contents_view->HasFocus() ||
              contents_view->Contains(
                  host->GetWidget()->GetFocusManager()->GetFocusedView()) ||
              contents_view->Contains(
                  host->GetWidget()->GetFocusManager()->GetStoredFocusView()));
}

// A window opened inactive (e.g. by Auto PiP) must not focus its contents until
// it is activated; the first activation afterwards restores focus as usual.
TEST_F(DocumentPipHostTest, OpenPipWindowInactiveDoesNotFocusContents) {
  DocumentPipHost* host =
      CreateHostAndOpenPipWindow(DocumentPipShowMode::kInactive);
  ASSERT_TRUE(host);

  auto* contents_view = GetContentsView(host);
  ASSERT_TRUE(contents_view);
  EXPECT_FALSE(host->GetWidget()->IsActive());
  EXPECT_FALSE(contents_view->HasFocus());

  host->OnWidgetActivationChanged(host->GetWidget(), /*active=*/true);
  // Whether the focus manager reports the view as focused or only as stored
  // depends on whether the platform activates the test widget synchronously.
  EXPECT_TRUE(contents_view->HasFocus() ||
              contents_view->Contains(
                  host->GetWidget()->GetFocusManager()->GetFocusedView()) ||
              contents_view->Contains(
                  host->GetWidget()->GetFocusManager()->GetStoredFocusView()));
}

// GetWindowBoundsInScreen returns the widget bounds when widget exists.
TEST_F(DocumentPipHostTest, GetWindowBoundsInScreen_ReturnsWidgetBounds) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  std::optional<gfx::Rect> bounds = host->GetWindowBoundsInScreen();
  EXPECT_TRUE(bounds.has_value());
}

// GetWindowBoundsInScreen returns nullopt when there is no widget.
TEST_F(DocumentPipHostTest, GetWindowBoundsInScreen_NoWidget_ReturnsNullopt) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);
  host->CloseContents(host->GetChildWebContents());

  EXPECT_FALSE(host->GetWindowBoundsInScreen().has_value());
}

// BeforeUnloadFired always proceeds - PiP has no beforeunload interstitial.
TEST_F(DocumentPipHostTest, BeforeUnloadFired_AlwaysProceeds) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  bool proceed_to_fire_unload = false;
  host->BeforeUnloadFired(host->GetChildWebContents(),
                          /*proceed=*/true, &proceed_to_fire_unload);
  EXPECT_TRUE(proceed_to_fire_unload);
}

// TakeFocus returns false - PiP has a single content area.
TEST_F(DocumentPipHostTest, TakeFocus_ReturnsFalse) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_FALSE(host->TakeFocus(host->GetChildWebContents(), /*reverse=*/false));
  EXPECT_FALSE(host->TakeFocus(host->GetChildWebContents(), /*reverse=*/true));
}

// HandleKeyboardEvent returns false - no browser chrome accelerators.
TEST_F(DocumentPipHostTest, HandleKeyboardEvent_ReturnsFalse) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  input::NativeWebKeyboardEvent event(blink::WebInputEvent::Type::kRawKeyDown,
                                      blink::WebInputEvent::kNoModifiers,
                                      base::TimeTicks::Now());
  EXPECT_FALSE(host->HandleKeyboardEvent(host->GetChildWebContents(), event));
}

// PreHandleKeyboardEvent returns NOT_HANDLED.
TEST_F(DocumentPipHostTest, PreHandleKeyboardEvent_ReturnsNotHandled) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  input::NativeWebKeyboardEvent event(blink::WebInputEvent::Type::kRawKeyDown,
                                      blink::WebInputEvent::kNoModifiers,
                                      base::TimeTicks::Now());
  EXPECT_EQ(content::KeyboardEventProcessingResult::NOT_HANDLED,
            host->PreHandleKeyboardEvent(host->GetChildWebContents(), event));
}

class DocumentPipExclusiveAccessTest : public DocumentPipHostTest {
 public:
  void SetUp() override {
    DocumentPipHostTest::SetUp();
    ExclusiveAccessBubbleViews::set_skip_presentation_delay_for_testing(true);
  }

  void TearDown() override {
    DocumentPipHostTest::TearDown();
    ExclusiveAccessBubbleViews::set_skip_presentation_delay_for_testing(false);
  }

  void ShowBubble(
      DocumentPipHost* host,
      ExclusiveAccessBubbleHideCallback callback = base::NullCallback()) {
    host->GetExclusiveAccessManagerForTesting()
        ->context()
        ->UpdateExclusiveAccessBubble(
            {.origin = url::Origin::Create(GURL("https://example.test")),
             .type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION},
            std::move(callback));
  }

  views::Widget* GetBubbleWidget() {
    for (views::Widget* widget : views::test::WidgetTest::GetAllWidgets()) {
      if (widget->GetContentsView()->GetProperty(
              views::kElementIdentifierKey) ==
          kExclusiveAccessBubbleViewElementId) {
        return widget;
      }
    }
    return nullptr;
  }

 private:
  gfx::AnimationTestApi::RenderModeResetter rich_animation_mode_ =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
};

TEST_F(DocumentPipExclusiveAccessTest, ContextDoesNotAllowFullscreen) {
  auto* host = CreateHostAndOpenPipWindow();
  auto* context = host->GetExclusiveAccessManagerForTesting()->context();
  EXPECT_EQ(host->GetProfile(), context->GetProfile());
  EXPECT_EQ(host->GetChildWebContents(),
            context->GetWebContentsForExclusiveAccess());
  EXPECT_FALSE(context->IsFullscreen());
  EXPECT_FALSE(context->CanUserEnterFullscreen());
  EXPECT_FALSE(host->GetWidget()->widget_delegate()->CanFullscreen());
  EXPECT_FALSE(context->IsExclusiveAccessBubbleDisplayed());
}

TEST_F(DocumentPipExclusiveAccessTest, FullscreenCallbacksAreNoOps) {
  auto* host = CreateHostAndOpenPipWindow();
  auto* context = host->GetExclusiveAccessManagerForTesting()->context();
  const gfx::Rect initial_bounds = host->GetWidget()->GetWindowBoundsInScreen();

  context->EnterFullscreen(
      url::Origin::Create(GURL("https://example.test")),
      EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION, {});
  EXPECT_FALSE(context->IsFullscreen());
  EXPECT_FALSE(host->GetWidget()->IsFullscreen());
  EXPECT_FALSE(context->IsExclusiveAccessBubbleDisplayed());
  EXPECT_EQ(initial_bounds, host->GetWidget()->GetWindowBoundsInScreen());

  context->ExitFullscreen();
  EXPECT_FALSE(context->IsFullscreen());
  EXPECT_FALSE(host->GetWidget()->IsFullscreen());
  EXPECT_FALSE(context->IsExclusiveAccessBubbleDisplayed());
  EXPECT_EQ(initial_bounds, host->GetWidget()->GetWindowBoundsInScreen());
}

TEST_F(DocumentPipExclusiveAccessTest, BubbleIsNotPositionedAsChildDialog) {
  auto* host = CreateHostAndOpenPipWindow();
  ShowBubble(host);
  task_environment()->FastForwardBy(base::Milliseconds(400));
  auto* bubble = GetBubbleWidget();
  ASSERT_TRUE(bubble);
  ASSERT_TRUE(bubble->IsVisible());
  const gfx::Rect bubble_bounds = bubble->GetWindowBoundsInScreen();
  const gfx::Rect window_bounds = host->GetWidget()->GetWindowBoundsInScreen();

  auto* delegate = static_cast<PipChildDialogObserverHelper::Delegate*>(host);
  delegate->PositionChildDialog(bubble);

  EXPECT_EQ(bubble_bounds, bubble->GetWindowBoundsInScreen());
  EXPECT_EQ(window_bounds, host->GetWidget()->GetWindowBoundsInScreen());
}

TEST_F(DocumentPipExclusiveAccessTest, BubbleFollowsWindowBounds) {
  auto* host = CreateHostAndOpenPipWindow();
  ShowBubble(host);
  task_environment()->FastForwardBy(base::Milliseconds(400));
  auto* bubble = GetBubbleWidget();
  ASSERT_TRUE(bubble);
  ASSERT_TRUE(bubble->IsVisible());
  const gfx::Rect old_bubble_bounds = bubble->GetWindowBoundsInScreen();
  const gfx::Point old_client_origin =
      host->GetWidget()->GetClientAreaBoundsInScreen().origin();

  gfx::Rect bounds = host->GetWidget()->GetWindowBoundsInScreen();
  bounds.Offset(50, 60);
  host->GetWidget()->SetBounds(bounds);

  EXPECT_EQ(
      host->GetWidget()->GetClientAreaBoundsInScreen().origin() -
          old_client_origin,
      bubble->GetWindowBoundsInScreen().origin() - old_bubble_bounds.origin());
}

TEST_F(DocumentPipExclusiveAccessTest, ReshowCancelsPendingBubbleDestruction) {
  auto* host = CreateHostAndOpenPipWindow();
  auto* context = host->GetExclusiveAccessManagerForTesting()->context();
  base::test::TestFuture<ExclusiveAccessBubbleHideReason> hidden;
  ShowBubble(host, hidden.GetCallback());
  task_environment()->FastForwardBy(base::Milliseconds(400));
  ASSERT_TRUE(context->IsExclusiveAccessBubbleDisplayed());

  base::test::TestFuture<ExclusiveAccessBubbleHideReason> not_shown;
  context->UpdateExclusiveAccessBubble(
      {.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE}, not_shown.GetCallback());
  EXPECT_EQ(ExclusiveAccessBubbleHideReason::kNotShown, not_shown.Get());
  EXPECT_EQ(ExclusiveAccessBubbleHideReason::kInterrupted, hidden.Get());

  base::test::TestFuture<ExclusiveAccessBubbleHideReason> reshown_hidden;
  ShowBubble(host, reshown_hidden.GetCallback());
  task_environment()->FastForwardBy(base::Milliseconds(400));
  EXPECT_TRUE(context->IsExclusiveAccessBubbleDisplayed());
  EXPECT_FALSE(reshown_hidden.IsReady());
  task_environment()->FastForwardBy(ExclusiveAccessBubble::kShowTime);
  EXPECT_EQ(ExclusiveAccessBubbleHideReason::kTimeout, reshown_hidden.Get());
}

TEST_F(DocumentPipExclusiveAccessTest, NotShownCallbackCanCloseWindow) {
  auto* host = CreateHostAndOpenPipWindow();
  ShowBubble(host);
  host->GetExclusiveAccessManagerForTesting()
      ->context()
      ->UpdateExclusiveAccessBubble(
          {.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE},
          base::BindLambdaForTesting(
              [host](ExclusiveAccessBubbleHideReason reason) {
                EXPECT_EQ(ExclusiveAccessBubbleHideReason::kNotShown, reason);
                host->Close();
              }));
  EXPECT_FALSE(host->GetExclusiveAccessManagerForTesting());
  EXPECT_FALSE(host->GetWidget());
  EXPECT_TRUE(base::test::RunUntil([this] { return !GetBubbleWidget(); }));
}

TEST_F(DocumentPipExclusiveAccessTest, OnlyUserMouseInputReshowsBubble) {
  auto* host = CreateHostAndOpenPipWindow();
  auto* context = host->GetExclusiveAccessManagerForTesting()->context();
  ShowBubble(host);
  task_environment()->FastForwardBy(ExclusiveAccessBubble::kShowTime * 2);
  ASSERT_FALSE(context->IsExclusiveAccessBubbleDisplayed());
  // Advance past the snooze period after the bubble has finished hiding so any
  // native WM_MOUSEMOVE events dispatched while showing/hiding the desktop
  // widgets cannot push `snooze_until_` past `Now()`.
  task_environment()->AdvanceClock(ExclusiveAccessBubble::kSnoozeTime +
                                   base::Seconds(1));

  for (auto type : {ui::EventType::kMouseEntered, ui::EventType::kMouseExited,
                    ui::EventType::kMouseMoved}) {
    const int flags =
        type == ui::EventType::kMouseMoved ? ui::EF_IS_SYNTHESIZED : 0;
    ui::MouseEvent event(type, gfx::PointF(), gfx::PointF(),
                         base::TimeTicks::Now(), flags, 0);
    host->ContentsMouseEvent(host->GetChildWebContents(), event);
    EXPECT_FALSE(context->IsExclusiveAccessBubbleDisplayed());
  }

  ui::MouseEvent event(ui::EventType::kMouseMoved, gfx::PointF(), gfx::PointF(),
                       base::TimeTicks::Now(), 0, 0);
  host->ContentsMouseEvent(host->GetChildWebContents(), event);
  EXPECT_TRUE(context->IsExclusiveAccessBubbleDisplayed());
}

TEST_F(DocumentPipExclusiveAccessTest, NativeBubbleCloseClearsOwner) {
  auto* host = CreateHostAndOpenPipWindow();
  ShowBubble(host);
  auto* bubble = GetBubbleWidget();
  ASSERT_TRUE(bubble);
  bubble->CloseNow();
  EXPECT_FALSE(host->GetExclusiveAccessManagerForTesting()
                   ->context()
                   ->IsExclusiveAccessBubbleDisplayed());
}

TEST_F(DocumentPipExclusiveAccessTest,
       CloseAndReopenWithPendingBubbleDeletion) {
  auto* host = CreateHostAndOpenPipWindow();
  ShowBubble(host);
  host->GetExclusiveAccessManagerForTesting()
      ->context()
      ->UpdateExclusiveAccessBubble({.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE},
                                    base::NullCallback());
  host->Close();
  EXPECT_FALSE(host->GetExclusiveAccessManagerForTesting());

  EXPECT_EQ(host, CreateHostAndOpenPipWindow());
  ShowBubble(host);
  task_environment()->FastForwardBy(base::Milliseconds(400));
  EXPECT_TRUE(host->GetExclusiveAccessManagerForTesting()
                  ->context()
                  ->IsExclusiveAccessBubbleDisplayed());
}

TEST_F(DocumentPipExclusiveAccessTest, HideCallbackDefersBubbleDeletion) {
  auto* host = CreateHostAndOpenPipWindow();
  auto* context = host->GetExclusiveAccessManagerForTesting()->context();
  base::test::TestFuture<ExclusiveAccessBubbleHideReason> hidden;
  ShowBubble(host, base::BindLambdaForTesting(
                       [this, context, callback = hidden.GetCallback()](
                           ExclusiveAccessBubbleHideReason reason) mutable {
                         context->UpdateExclusiveAccessBubble(
                             {.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE},
                             base::NullCallback());
                         // The bubble must survive until its callback unwinds.
                         EXPECT_TRUE(GetBubbleWidget());
                         std::move(callback).Run(reason);
                       }));

  task_environment()->FastForwardBy(ExclusiveAccessBubble::kShowTime +
                                    base::Milliseconds(400));

  ASSERT_TRUE(hidden.IsReady());
  EXPECT_EQ(ExclusiveAccessBubbleHideReason::kTimeout, hidden.Get());
  EXPECT_FALSE(context->IsExclusiveAccessBubbleDisplayed());
}

// AddNewContents forwards the popup to the opener's delegate (the success
// path) and leaves it unblocked.
TEST_F(DocumentPipHostTest, AddNewContents_ForwardsToOpenerDelegate) {
  RecordingAddNewContentsDelegate opener_delegate;
  opener()->SetDelegate(&opener_delegate);
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  bool was_blocked = false;
  auto popup =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  content::WebContents* popup_ptr = popup.get();
  content::WebContents* result =
      host->AddNewContents(host->GetChildWebContents(), std::move(popup),
                           GURL(), ui::mojom::WindowOpenDisposition::kNewPopup,
                           blink::mojom::WindowFeatures(),
                           /*user_gesture=*/true, &was_blocked);

  EXPECT_EQ(1, opener_delegate.call_count());
  EXPECT_EQ(opener(), opener_delegate.source());
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewPopup,
            opener_delegate.disposition());
  EXPECT_EQ(popup_ptr, result);
  EXPECT_FALSE(was_blocked);
  opener()->SetDelegate(nullptr);
}

// SetContentsBounds resizes the PiP widget to the requested bounds.
TEST_F(DocumentPipHostTest, SetContentsBounds_ResizesWidget) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  const gfx::Rect new_bounds(100, 120, 500, 400);
  host->SetContentsBounds(host->GetChildWebContents(), new_bounds);

  std::optional<gfx::Rect> bounds = host->GetWindowBoundsInScreen();
  ASSERT_TRUE(bounds.has_value());
  EXPECT_EQ(new_bounds.size(), bounds->size());
}

// --- Media permission tests ---

// Opening the PiP window creates a PermissionRequestManager on the child
// WebContents. The standalone PiP child is not a tab, so TabHelpers never runs
// for it; without this wiring a camera/mic request would have no manager to
// drive the prompt.
TEST_F(DocumentPipHostTest, OpenPipWindow_CreatesPermissionRequestManager) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::WebContents* child = host->GetChildWebContents();
  ASSERT_TRUE(child);
  EXPECT_TRUE(permissions::PermissionRequestManager::FromWebContents(child));
}

// CheckMediaAccessPermission routes through the media-permission stack and
// reports no permission for an origin the user has not granted camera access
// to (the default deny path).
TEST_F(DocumentPipHostTest, CheckMediaAccessPermission_NotGrantedByDefault) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::WebContents* child = host->GetChildWebContents();
  const GURL kUrl("https://example.com");
  content::WebContentsTester::For(child)->NavigateAndCommit(kUrl);

  EXPECT_FALSE(host->CheckMediaAccessPermission(
      child->GetPrimaryMainFrame(), url::Origin::Create(kUrl),
      blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE));
}

// --- Web modal dialog tests ---

TEST_F(DocumentPipHostTest,
       OpenPipWindow_CreatesAndWiresWebContentsModalDialogManager) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::WebContents* child = host->GetChildWebContents();
  ASSERT_TRUE(child);
  auto* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(child);
  ASSERT_TRUE(manager);
  EXPECT_EQ(host, manager->delegate());
}

TEST_F(DocumentPipHostTest, SetWebContentsBlocked_FocusesWhenUnblocked) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::WebContents* child = host->GetChildWebContents();
  ASSERT_TRUE(child);

  auto* delegate = static_cast<DocumentPipWidgetDelegate*>(
      host->GetWidget()->widget_delegate());
  ASSERT_TRUE(delegate);
  auto* contents_view = delegate->GetDocumentPipContentsView();
  ASSERT_TRUE(contents_view);

  // Clear focus first to ensure unblocking actively restores it.
  host->GetWidget()->GetFocusManager()->ClearFocus();
  EXPECT_FALSE(contents_view->HasFocus());

  host->SetWebContentsBlocked(child, true);
  EXPECT_FALSE(contents_view->HasFocus());

  host->GetWidget()->Activate();
  host->SetWebContentsBlocked(child, false);
  if (contents_view->IsFocusable() && host->GetWidget()->IsActive()) {
    EXPECT_TRUE(
        contents_view->HasFocus() ||
        contents_view->Contains(
            host->GetWidget()->GetFocusManager()->GetFocusedView()) ||
        contents_view->Contains(
            host->GetWidget()->GetFocusManager()->GetStoredFocusView()));
  }
}

TEST_F(DocumentPipHostTest, SetWebContentsBlocked_InactiveWidgetDoesNotFocus) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::WebContents* child = host->GetChildWebContents();
  ASSERT_TRUE(child);

  auto* delegate = static_cast<DocumentPipWidgetDelegate*>(
      host->GetWidget()->widget_delegate());
  ASSERT_TRUE(delegate);
  auto* contents_view = delegate->GetDocumentPipContentsView();
  ASSERT_TRUE(contents_view);

  host->GetWidget()->GetFocusManager()->ClearFocus();
  host->GetWidget()->Deactivate();

  views::FocusManager* focus_manager = host->GetWidget()->GetFocusManager();
  views::View* focused_view_before_unblock = focus_manager->GetFocusedView();
  views::View* stored_focus_before_unblock =
      focus_manager->GetStoredFocusView();

  host->SetWebContentsBlocked(child, true);
  host->SetWebContentsBlocked(child, false);

  if (!host->GetWidget()->IsActive()) {
    EXPECT_FALSE(contents_view->HasFocus());
    EXPECT_EQ(focused_view_before_unblock, focus_manager->GetFocusedView());
    EXPECT_EQ(stored_focus_before_unblock, focus_manager->GetStoredFocusView());
  }
}

TEST_F(DocumentPipHostTest, SetWebContentsBlocked_TogglesContentsScrim) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::WebContents* child = host->GetChildWebContents();
  ASSERT_TRUE(child);

  auto* delegate = static_cast<DocumentPipWidgetDelegate*>(
      host->GetWidget()->widget_delegate());
  ASSERT_TRUE(delegate);
  auto* contents_view = delegate->GetDocumentPipContentsView();
  ASSERT_TRUE(contents_view);
  ScrimView* scrim = contents_view->dialog_scrim_for_testing();
  ASSERT_TRUE(scrim);

  EXPECT_FALSE(scrim->GetVisible());
  host->SetWebContentsBlocked(child, true);
  EXPECT_TRUE(scrim->GetVisible());
  host->SetWebContentsBlocked(child, false);
  EXPECT_FALSE(scrim->GetVisible());
}

TEST_F(DocumentPipHostTest, GetWebContentsModalDialogHost_ReturnsHost) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::WebContents* child = host->GetChildWebContents();
  ASSERT_TRUE(child);
  EXPECT_EQ(host, host->GetWebContentsModalDialogHost(child));
  EXPECT_TRUE(host->IsWebContentsVisible(child));
}

TEST_F(DocumentPipHostTest,
       WebContentsModalDialogHost_CoordinateAndSizeCalculations) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  EXPECT_EQ(host->GetWidget()->GetNativeView(), host->GetHostView());

  auto* delegate = static_cast<DocumentPipWidgetDelegate*>(
      host->GetWidget()->widget_delegate());
  ASSERT_TRUE(delegate);
  auto* contents_view = delegate->GetDocumentPipContentsView();
  ASSERT_TRUE(contents_view);

  gfx::Rect contents_area =
      contents_view->ConvertRectToWidget(contents_view->GetLocalBounds());
  gfx::Size dialog_size(100, 80);
  gfx::Point pos = host->GetDialogPosition(dialog_size);
  int middle_x = contents_area.x() + contents_area.width() / 2;
  int expected_x = middle_x - dialog_size.width() / 2;
  int max_x = contents_area.right() - dialog_size.width();
  expected_x = std::max(std::min(expected_x, max_x), contents_area.x());
  constexpr int kConstrainedWindowOverlap = 3;
  gfx::Size maximum_size = contents_view->size();
  maximum_size.Enlarge(0, kConstrainedWindowOverlap);
  EXPECT_EQ(maximum_size, host->GetMaximumDialogSize());
  EXPECT_EQ(contents_area.bottom(),
            host->GetDialogPosition(maximum_size).y() + maximum_size.height());
  auto* resize_delegate =
      static_cast<PipChildDialogObserverHelper::Delegate*>(host);
  EXPECT_EQ(host->GetWidget()->GetWindowBoundsInScreen().size() - maximum_size,
            resize_delegate->ComputeDialogPadding());
  EXPECT_EQ(
      gfx::Point(expected_x, contents_area.y() - kConstrainedWindowOverlap),
      pos);

  // When the dialog is wider than the contents area, x should clamp to
  // contents_area.x().
  gfx::Size wide_dialog_size(contents_area.width() + 200, 80);
  gfx::Point wide_pos = host->GetDialogPosition(wide_dialog_size);
  EXPECT_EQ(contents_area.x(), wide_pos.x());
  EXPECT_EQ(contents_area.y() - kConstrainedWindowOverlap, wide_pos.y());
}

TEST_F(DocumentPipHostTest, PositionChildDialog_PreservesNonModalBounds) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  auto bubble = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  ASSERT_FALSE(bubble->IsModal());
  bubble->SetBounds(gfx::Rect(45, 65, 100, 80));
  const gfx::Rect original_bounds = bubble->GetWindowBoundsInScreen();

  auto* resize_delegate =
      static_cast<PipChildDialogObserverHelper::Delegate*>(host);
  resize_delegate->PositionChildDialog(bubble.get());

  EXPECT_EQ(original_bounds, bubble->GetWindowBoundsInScreen());
}

TEST_F(DocumentPipHostTest, ClosePipWindow_UnsetsDialogManagerDelegate) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  content::WebContents* child = host->GetChildWebContents();
  ASSERT_TRUE(child);
  auto* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(child);
  ASSERT_TRUE(manager);
  EXPECT_EQ(host, manager->delegate());

  DialogManagerDelegateTeardownObserver teardown_observer(host->GetWidget(),
                                                          child);
  host->CloseContents(child);
  EXPECT_TRUE(teardown_observer.on_widget_destroying_called());
  EXPECT_TRUE(teardown_observer.was_delegate_null_at_destruction());
  EXPECT_EQ(nullptr, host->GetChildWebContents());
}

TEST_F(DocumentPipHostTest, WebContentsModalDialogHost_ObserversNotified) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  TestModalDialogHostObserver test_observer;
  host->AddObserver(&test_observer);

  EXPECT_EQ(0, test_observer.on_position_requires_update_count());
  EXPECT_EQ(0, test_observer.on_host_destroying_count());

  host->GetWidget()->SetBounds(gfx::Rect(50, 50, 500, 400));
  EXPECT_GT(test_observer.on_position_requires_update_count(), 0);
  EXPECT_EQ(0, test_observer.on_host_destroying_count());

  host->CloseContents(host->GetChildWebContents());
  EXPECT_EQ(1, test_observer.on_host_destroying_count());
}

// --- Lifecycle & observer tests ---

// When the opener navigates to a new primary page, the PiP window is torn
// down (its child WebContents destroyed) but the host stays attached to the
// opener.
TEST_F(DocumentPipHostTest, PrimaryPageChanged_ClosesPipWindow) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);
  content::WebContents* child = host->GetChildWebContents();
  content::WebContentsDestroyedWatcher child_destroyed_watcher(child);

  // Navigate the opener to a new primary page; this fires PrimaryPageChanged.
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://opener.test/next"));

  EXPECT_EQ(host, DocumentPipHost::FromWebContents(opener()));
  EXPECT_EQ(nullptr, host->GetWidget());
  EXPECT_EQ(nullptr, host->GetChildWebContents());
  EXPECT_TRUE(child_destroyed_watcher.IsDestroyed());
}

// The public Close() entry point tears down the widget and child but keeps
// the host attached to the opener, so a later CreateAndShowPipWindow() can
// reopen.
TEST_F(DocumentPipHostTest, Close_TearsDownWidgetKeepsHost) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);
  content::WebContents* child = host->GetChildWebContents();
  content::WebContentsDestroyedWatcher child_destroyed_watcher(child);

  host->Close();

  EXPECT_EQ(host, DocumentPipHost::FromWebContents(opener()));
  EXPECT_EQ(nullptr, host->GetWidget());
  EXPECT_EQ(nullptr, host->GetChildWebContents());
  EXPECT_TRUE(child_destroyed_watcher.IsDestroyed());
}

// Close() is idempotent: calling it again after the window is already closed
// is a safe no-op.
TEST_F(DocumentPipHostTest, Close_IsIdempotent) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  host->Close();
  ASSERT_EQ(nullptr, host->GetWidget());

  host->Close();
  EXPECT_EQ(nullptr, host->GetWidget());
}

TEST_F(DocumentPipHostTest, WidgetCloseNow_TearsDownWidgetSynchronously) {
  auto* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);
  ASSERT_TRUE(host->GetWidget());
  auto widget = host->GetWidget()->GetWeakPtr();
  auto* child = host->GetChildWebContents();
  ASSERT_TRUE(child);
  content::WebContentsDestroyedWatcher child_destroyed_watcher(child);
  DialogManagerDelegateTeardownObserver teardown_observer(host->GetWidget(),
                                                          child);
  TestModalDialogHostObserver modal_observer;
  host->AddObserver(&modal_observer);

  host->GetWidget()->CloseNow();

  EXPECT_FALSE(widget);
  EXPECT_EQ(host, DocumentPipHost::FromWebContents(opener()));
  EXPECT_EQ(nullptr, host->GetWidget());
  EXPECT_EQ(nullptr, host->GetChildWebContents());
  EXPECT_TRUE(child_destroyed_watcher.IsDestroyed());
  EXPECT_TRUE(teardown_observer.on_widget_destroying_called());
  EXPECT_TRUE(teardown_observer.was_delegate_null_at_destruction());
  EXPECT_EQ(1, modal_observer.on_host_destroying_count());

  host->Close();
  EXPECT_EQ(1, modal_observer.on_host_destroying_count());

  EXPECT_EQ(host, CreateHostAndOpenPipWindow());
  ASSERT_TRUE(host->GetWidget());
  host->Close();
  EXPECT_EQ(2, modal_observer.on_host_destroying_count());
  host->RemoveObserver(&modal_observer);
}

TEST_F(DocumentPipHostTest, WidgetClose_UsesSynchronousCallback) {
  auto* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);
  ASSERT_TRUE(host->GetWidget());
  auto widget = host->GetWidget()->GetWeakPtr();
  content::WebContentsDestroyedWatcher child_destroyed_watcher(
      host->GetChildWebContents());

  host->GetWidget()->Close();

  EXPECT_FALSE(widget);
  EXPECT_EQ(nullptr, host->GetWidget());
  EXPECT_EQ(nullptr, host->GetChildWebContents());
  EXPECT_TRUE(child_destroyed_watcher.IsDestroyed());
}

// A second CreateAndShowPipWindow() while a window is already open is a
// no-op: the existing widget/child are kept and the newly supplied child is
// dropped.
TEST_F(DocumentPipHostTest, CreateAndShowPipWindow_NoOpWhileAlreadyOpen) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);
  views::Widget* first_widget = host->GetWidget();
  content::WebContents* first_child = host->GetChildWebContents();
  ASSERT_TRUE(first_widget);
  ASSERT_TRUE(first_child);

  auto second_child =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  content::WebContentsDestroyedWatcher second_child_watcher(second_child.get());
  EXPECT_FALSE(host->CreateAndShowPipWindow(
      std::move(second_child), MakeDefaultPipOptions(),
      MakeDefaultInitialBounds(), DocumentPipShowMode::kActivate));

  // The existing widget/child are unchanged, and the second child was
  // dropped.
  EXPECT_EQ(first_widget, host->GetWidget());
  EXPECT_EQ(first_child, host->GetChildWebContents());
  EXPECT_TRUE(second_child_watcher.IsDestroyed());
}

// ActivateContents forwards to the widget without crashing.
TEST_F(DocumentPipHostTest, ActivateContents_DoesNotCrash) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  host->ActivateContents(host->GetChildWebContents());
}

// A title-invalidation NavigationStateChanged refreshes the window title;
// other invalidation types are ignored. Both paths must be crash-free.
TEST_F(DocumentPipHostTest, NavigationStateChanged_TitleInvalidationIsSafe) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  host->NavigationStateChanged(host->GetChildWebContents(),
                               content::INVALIDATE_TYPE_TITLE);
  host->NavigationStateChanged(host->GetChildWebContents(),
                               content::INVALIDATE_TYPE_LOAD);
}

// SetForcedTucking toggles the tuck state (lazily creating the tucker)
// without crashing, and remains safe to call after the window has been
// closed.
TEST_F(DocumentPipHostTest, SetForcedTucking_TogglesWithoutCrash) {
  DocumentPipHost* host = CreateHostAndOpenPipWindow();
  ASSERT_TRUE(host);

  host->SetForcedTucking(true);
  host->SetForcedTucking(false);

  // After teardown there is no widget/tucker, but the call must stay safe.
  host->Close();
  host->SetForcedTucking(true);
}
