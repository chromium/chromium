// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/barrier_closure.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/app_service/publishers/publisher_host_factory_impl.h"
#include "chrome/browser/bookmarks/bookmark_merged_surface_service.h"
#include "chrome/browser/bookmarks/bookmark_merged_surface_service_factory.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/bookmark_test_helpers.h"
#include "chrome/browser/bookmarks/managed_bookmark_service_factory.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/gcm/gcm_profile_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_actions.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils_desktop.h"
#include "chrome/browser/ui/bookmarks/controllers/desktop_bookmark_bar_injector.h"
#include "chrome/browser/ui/bookmarks/test_bookmark_navigation_wrapper.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_bar_view.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_bar_view_observer.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_context_menu.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_menu_controller_views.h"
#include "chrome/browser/ui/views/chrome_constrained_window_views_client.h"
#include "chrome/browser/ui/views/test/view_event_test_base.h"
#include "chrome/common/chrome_content_client.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/browser/bookmark_node_children_view.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/browser_apis/ui_controllers/bookmark_bar/bookmark_bar_ui_controller.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/gcm_driver/fake_gcm_profile_service.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/page_navigator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/base/test/ui_controls.h"
#include "ui/compositor/compositor.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/menu_button.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_scroll_view_container.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/drop_helper.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if !BUILDFLAG(IS_MAC)
#include "ui/aura/env.h"
#include "ui/aura/env_observer.h"
#include "ui/aura/window.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "ui/aura/window_tree_host.h"
#endif

using base::ASCIIToUTF16;
using bookmarks::BookmarkModel;
using bookmarks::BookmarkNode;
using bookmarks::BookmarkNodeChildrenView;
using content::BrowserThread;
using content::OpenURLParams;
using content::PageNavigator;
using content::WebContents;

namespace {

#if !BUILDFLAG(IS_MAC)

// Waits for a views::Widget dialog to show up.
class DialogWaiter : public aura::EnvObserver, public views::WidgetObserver {
 public:
  DialogWaiter() { aura::Env::GetInstance()->AddObserver(this); }

  DialogWaiter(const DialogWaiter&) = delete;
  DialogWaiter& operator=(const DialogWaiter&) = delete;

  ~DialogWaiter() override { aura::Env::GetInstance()->RemoveObserver(this); }

  views::Widget* WaitForDialog() {
    if (dialog_created_) {
      return dialog_;
    }
    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
    return dialog_;
  }

 private:
  // aura::EnvObserver:
  void OnWindowInitialized(aura::Window* window) override {
    if (dialog_) {
      return;
    }
    views::Widget* widget = views::Widget::GetWidgetForNativeView(window);
    if (!widget || !widget->IsDialogBox()) {
      return;
    }
    dialog_ = widget;
    dialog_->AddObserver(this);
  }

  // views::WidgetObserver:
  void OnWidgetActivationChanged(views::Widget* widget, bool active) override {
    CHECK_EQ(dialog_, widget);
    if (active) {
      dialog_created_ = true;
      dialog_->RemoveObserver(this);
      if (!quit_closure_.is_null()) {
        quit_closure_.Run();
      }
    }
  }

  bool dialog_created_ = false;
  raw_ptr<views::Widget> dialog_ = nullptr;
  base::RepeatingClosure quit_closure_;
};

// Waits for a dialog to terminate.
class DialogCloseWaiter : public views::WidgetObserver {
 public:
  explicit DialogCloseWaiter(views::Widget* dialog) {
    dialog->AddObserver(this);
  }

  DialogCloseWaiter(const DialogCloseWaiter&) = delete;
  DialogCloseWaiter& operator=(const DialogCloseWaiter&) = delete;

  // It is not necessary to remove |this| from the dialog's observer, since the
  // dialog is destroyed before this waiter.
  ~DialogCloseWaiter() override = default;

  void WaitForDialogClose() {
    if (dialog_closed_) {
      return;
    }
    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

 private:
  // views::WidgetObserver:
  void OnWidgetDestroyed(views::Widget* widget) override {
    dialog_closed_ = true;
    if (!quit_closure_.is_null()) {
      quit_closure_.Run();
    }
  }

  bool dialog_closed_ = false;
  base::RepeatingClosure quit_closure_;
};

// Waits for a views::Widget to receive a Tab key.
class TabKeyWaiter : public ui::EventHandler {
 public:
  explicit TabKeyWaiter(views::Widget* widget) : widget_(widget) {
    widget_->GetNativeWindow()->AddPreTargetHandler(this);
  }

  TabKeyWaiter(const TabKeyWaiter&) = delete;
  TabKeyWaiter& operator=(const TabKeyWaiter&) = delete;

  ~TabKeyWaiter() override {
    widget_->GetNativeWindow()->RemovePreTargetHandler(this);
  }

  void WaitForTab() {
    if (received_tab_) {
      return;
    }
    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

 private:
  // ui::EventHandler:
  void OnKeyEvent(ui::KeyEvent* event) override {
    if (event->type() == ui::EventType::kKeyReleased &&
        event->key_code() == ui::VKEY_TAB) {
      received_tab_ = true;
      if (!quit_closure_.is_null()) {
        quit_closure_.Run();
      }
    }
  }

  raw_ptr<views::Widget> widget_;
  bool received_tab_ = false;
  base::RepeatingClosure quit_closure_;
};

void MoveMouseAndPress(const gfx::Point& screen_pos,
                       ui_controls::MouseButton button,
                       int button_state,
                       base::OnceClosure closure) {
  ASSERT_TRUE(ui_controls::SendMouseMoveNotifyWhenDone(
      screen_pos.x(), screen_pos.y(),
      base::BindOnce(
          [](ui_controls::MouseButton button, int button_state,
             base::OnceClosure closure) {
            ASSERT_TRUE(ui_controls::SendMouseEventsNotifyWhenDone(
                button, button_state, std::move(closure)));
          },
          button, button_state, std::move(closure))));
}

#endif  // !BUILDFLAG(IS_MAC)

// PageNavigator implementation that records the URL.
class TestingPageNavigator : public PageNavigator {
 public:
  TestingPageNavigator() = default;

  TestingPageNavigator(const TestingPageNavigator&) = delete;
  TestingPageNavigator& operator=(const TestingPageNavigator&) = delete;

  ~TestingPageNavigator() override = default;

  WebContents* OpenURL(const OpenURLParams& params,
                       base::OnceCallback<void(content::NavigationHandle&)>
                           navigation_handle_callback) override {
    urls_.push_back(params.url);
    transitions_.push_back(params.transition);
    return nullptr;
  }

  const std::vector<GURL>& urls() const { return urls_; }
  GURL last_url() const { return urls_.empty() ? GURL() : urls_.back(); }

  ui::PageTransition last_transition() const {
    return transitions_.empty() ? ui::PAGE_TRANSITION_LINK
                                : transitions_.back();
  }

 private:
  std::vector<GURL> urls_;
  std::vector<ui::PageTransition> transitions_;
};

}  // namespace

// Base class for event generating bookmark view tests. These test are intended
// to exercise View's menus, but that's easier done with BookmarkBarView rather
// than View's menu itself.
//
// SetUp creates a bookmark model with the following structure.
// All folders are in upper case, all URLs in lower case.
// F1
//   f1a
//   F11
//     f11a
//   f1b
//   *
// a
// b
// c
// d
// F2
// e
// OTHER
//   oa
//   OF
//     ofa
//     ofb
//   OF2
//     of2a
//     of2b
//
// * if CreateBigMenu returns return true, 100 menu items are created here with
//   the names f1-f100.
//
// Subclasses should be sure and invoke super's implementation of SetUp and
// TearDown.
class BookmarkBarViewEventTestBase : public ViewEventTestBase,
                                     public ui::EventHandler,
                                     public views::ViewObserver {
 public:
  BookmarkBarViewEventTestBase()
      : scoped_testing_factory_installer_(
            base::BindRepeating(&gcm::FakeGCMProfileService::Build)) {}
  ~BookmarkBarViewEventTestBase() override = default;

  // ui::EventHandler:
  void OnKeyEvent(ui::KeyEvent* event) override {
    if (!MenuIsShowing()) {
      return;
    }
    if (event->type() == ui::EventType::kKeyPressed) {
      suppress_mouse_moves_ = true;
    }
    // Drop character events (e.g., WM_CHAR on Windows) while a menu is open
    // to prevent unwanted type-ahead/mnemonic item activations via
    // MenuController::SelectByChar() during automated tests.
    if (event->is_char()) {
      event->StopPropagation();
    }
  }

  void OnMouseEvent(ui::MouseEvent* event) override {
    if (event->type() == ui::EventType::kMouseMoved) {
      if (suppress_mouse_moves_ && MenuIsShowing()) {
        event->StopPropagation();
      }
    } else if (event->type() == ui::EventType::kMousePressed ||
               event->type() == ui::EventType::kMouseReleased) {
      suppress_mouse_moves_ = false;
    }
  }

  void SetUp() override {
    ui::TestClipboard::CreateForCurrentThread();

    // Inject the publisher dependency to AppService.
    publisher_host_factory_resetter_ =
        apps::AppServiceProxyFactory::GetInstance()->SetPublisherHostFactory(
            std::make_unique<apps::PublisherHostFactoryImpl>());

    InitializeActionIdStringMapping();
    content_client_ = std::make_unique<ChromeContentClient>();
    content::SetContentClient(content_client_.get());
    browser_content_client_ = std::make_unique<ChromeContentBrowserClient>();
    content::SetBrowserClientForTesting(browser_content_client_.get());

    views::MenuController::TurnOffMenuSelectionHoldForTest();
    BookmarkBarView::DisableAnimationsForTesting(true);
    SetConstrainedWindowViewsClient(CreateChromeConstrainedWindowViewsClient());

    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        BookmarkModelFactory::GetInstance(),
        BookmarkModelFactory::GetDefaultFactory());
    profile_builder.AddTestingFactory(
        ManagedBookmarkServiceFactory::GetInstance(),
        ManagedBookmarkServiceFactory::GetDefaultFactory());
    profile_builder.AddTestingFactory(
        BookmarkMergedSurfaceServiceFactory::GetInstance(),
        BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());
    profile_builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        BrowserContextKeyedServiceFactory::TestingFactory());
    profile_ = profile_builder.Build();
    model_ = BookmarkModelFactory::GetForBrowserContext(profile_.get());
    WaitForBookmarkMergedSurfaceServiceToLoad(
        BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get()));
    profile_->GetPrefs()->SetBoolean(bookmarks::prefs::kShowBookmarkBar, true);

    tab_strip_model_ = std::make_unique<TabStripModel>(
        &tab_strip_model_delegate_, profile_.get());
    tab_strip_model_delegate_.SetBrowserWindowInterface(
        &browser_window_interface_);
    ON_CALL(browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(browser_window_interface_, GetWindow())
        .WillByDefault(testing::Return(&mock_window_));
    ON_CALL(browser_window_interface_, GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model_.get()));
    ON_CALL(browser_window_interface_, GetWeakPtr()).WillByDefault([this]() {
      return browser_weak_ptr_factory_.GetWeakPtr();
    });

    model_->DisableWritesToDiskForTest();
    PinnedToolbarActionsModel::Get(profile_.get())
        ->UpdatePinnedState(kActionShowChromeLabs, false);

    AddTestData(CreateBigMenu());

    // Create the Widget. Note the initial size is given by
    // GetPreferredSizeForContents() during initialization. This occurs after
    // the WidgetDelegate provides |bb_view_| as the contents view and adds it
    // to the hierarchy.
    ViewEventTestBase::SetUp();
    ASSERT_TRUE(bb_view_);
#if !BUILDFLAG(IS_MAC)
    // Priority::kAccessibility is required so this handler runs before
    // MenuPreTargetHandlerAura, which registers on aura::Env with
    // Priority::kSystem when a menu opens.
    aura::Env::GetInstance()->AddPreTargetHandler(
        this, ui::EventTarget::Priority::kAccessibility);
    is_pre_target_handler_registered_ = true;
#endif

    ON_CALL(mock_window_, GetNativeWindow()).WillByDefault([this]() {
      return window() ? window()->GetNativeWindow() : gfx::NativeWindow();
    });

    bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&wrapper_);

    // Verify the layout triggered by the initial size preserves the overflow
    // state calculated in GetPreferredSizeForContents().
    EXPECT_TRUE(GetBookmarkButton(5)->GetVisible());
    EXPECT_FALSE(GetBookmarkButton(6)->GetVisible());
  }

  // views::ViewObserver:
  void OnViewIsDeleting(views::View* observed_view) override {
    if (observed_view == bb_view_) {
      bb_view_observation_.Reset();
      bb_view_ = nullptr;
    }
  }

  void TearDown() override {
#if !BUILDFLAG(IS_MAC)
    if (is_pre_target_handler_registered_) {
      aura::Env::GetInstance()->RemovePreTargetHandler(this);
      is_pre_target_handler_registered_ = false;
    }
#endif
    bb_view_observation_.Reset();
    bb_view_ = nullptr;
    if (window()) {
      // Closing the window ensures |bb_view_| is deleted, which must happen
      // before |model_| is deleted (which happens when |profile_| is reset).
      window()->CloseNow();
    }
    actions::ActionIdMap::ResetMapsForTesting();

    tab_strip_model_->CloseAllTabs();
    tab_strip_model_.reset();
    browser_weak_ptr_factory_.InvalidateWeakPtrs();
    model_ = nullptr;
    profile_.reset();

    // Run the message loop to ensure we delete all tasks and fully shut down.
    base::RunLoop().RunUntilIdle();

    ViewEventTestBase::TearDown();

    BookmarkBarView::DisableAnimationsForTesting(false);
    constrained_window::SetConstrainedWindowViewsClient(nullptr);

    browser_content_client_.reset();
    content_client_.reset();
    content::SetContentClient(nullptr);

    publisher_host_factory_resetter_.reset();
    ui::Clipboard::DestroyClipboardForCurrentThread();
  }

 protected:
  std::unique_ptr<views::View> CreateContentsView() override {
    auto container = std::make_unique<views::View>();
    container->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));
    auto bb_view = std::make_unique<BookmarkBarView>(
        &browser_window_interface_,
        DesktopBookmarkBarInjector::CreateBookmarkBarUIController(
            &browser_window_interface_),
        nullptr);
    // Real bookmark bars get a BookmarkBarViewBackground. Set an opaque
    // background here just to avoid triggering subpixel rendering issues.
    bb_view->SetBackground(views::CreateSolidBackground(SK_ColorWHITE));
    bb_view_ = container->AddChildView(std::move(bb_view));
    bb_view_observation_.Observe(bb_view_.get());
    return container;
  }

  gfx::Size GetPreferredSizeForContents() const override {
    // Calculate the preferred size so that one button doesn't fit, which
    // triggers the overflow button to appear. We have to do this incrementally
    // as there isn't a good way to determine the point at which the overflow
    // button is shown.
    //
    // This code looks a bit hacky, but it is written so that it shouldn't
    // depend on any of the layout code in BookmarkBarView, or extra buttons
    // added to the right of the bookmarks. Instead, brute force search for a
    // size that triggers the overflow button.
    gfx::Size size = bb_view_->GetPreferredSize();
    size.set_width(1000);
    do {
      size.set_width(size.width() - 25);
      bb_view_->SetBounds(0, 0, size.width(), size.height());
      bb_view_->DeprecatedLayoutImmediately();
    } while (bb_view_->bookmark_buttons_[6].first->GetVisible());
    // Give the top-level test window enough height so that window managers with
    // random initial placement (such as Weston) never place the bookmark bar
    // near the bottom edge of the screen where popup menus would be clipped or
    // flipped.
    size.set_height(500);
    return size;
  }

  const views::LabelButton* GetBookmarkButton(size_t view_index) const {
    return bb_view_->bookmark_buttons_[view_index].first;
  }
  views::LabelButton* GetBookmarkButton(size_t view_index) {
    return const_cast<views::LabelButton*>(
        std::as_const(*this).GetBookmarkButton(view_index));
  }

  // See comment above class description for what this does.
  virtual bool CreateBigMenu() { return false; }

  bool MenuIsShowing(const views::MenuItemView* menu) const {
    if (!menu) {
      return false;
    }
    const views::SubmenuView* const submenu = menu->GetSubmenu();
    return submenu && submenu->IsShowing();
  }
  // Sugar for "The main menu is showing". Can't use a default arg to the above
  // since `bb_view_` is non-static.
  bool MenuIsShowing() const { return MenuIsShowing(bb_view_->GetMenu()); }

  // Clicks `view`, which is expected to open a top-level menu from the bookmark
  // bar, then calls `callback`. This is a helper not only because it is common,
  // but because there are subtleties around message loop management (see
  // comments in implementation details) that not everyone should need to worry
  // about.
  void OpenMenuByClick(views::View* view, base::OnceClosure callback) {
    suppress_mouse_moves_ = false;
    ui_test_utils::MoveMouseToCenterAndClick(
        view, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        // On Windows, opening a new top-level menu can produce a new mouse move
        // event (to the same screen coordinates). Leaving this event in the
        // queue can cause test failures. And on Wayland, the menu popup
        // surface must be committed and mapped by the compositor before it can
        // receive hit-tested mouse events. Wait for the menu widget's next
        // frame presentation and then post `callback` after a short delay.
        base::BindOnce(
            &BookmarkBarViewEventTestBase::RunTestMethod,
            base::Unretained(this),
            base::BindLambdaForTesting([&, callback =
                                               std::move(callback)]() mutable {
              ASSERT_TRUE(MenuIsShowing());
              views::Widget* menu_widget =
                  bb_view_->GetMenu()->GetSubmenu()->GetWidget();
              ASSERT_NE(nullptr, menu_widget);
              menu_widget->GetCompositor()
                  ->RequestSuccessfulPresentationTimeForNextFrame(
                      base::BindOnce(
                          [](base::OnceClosure callback,
                             const viz::FrameTimingDetails& details) {
                            // `callback` must be delayed by at least one tick
                            // of the system timer to avoid the chance of
                            // posting it before checking the OS event queue. In
                            // principle this could vary but in practice it's
                            // always 15.625 ms (1/64 sec). Round to 20 Just
                            // Because.
                            base::SingleThreadTaskRunner::GetCurrentDefault()
                                ->PostDelayedTask(FROM_HERE,
                                                  std::move(callback),
                                                  base::Milliseconds(20));
                          },
                          std::move(callback)));
            })));
  }

  gcm::GCMProfileServiceFactory::ScopedTestingFactoryInstaller
      scoped_testing_factory_installer_;

  raw_ptr<BookmarkModel> model_ = nullptr;
  raw_ptr<BookmarkBarView> bb_view_ = nullptr;
  base::ScopedObservation<views::View, views::ViewObserver>
      bb_view_observation_{this};
  TestingBookmarkNavigationWrapper wrapper_;

 private:
  void AddTestData(bool big_menu) {
    const BookmarkNode* bb_node = model_->bookmark_bar_node();
    std::string test_base = "file:///c:/tmp/";
    const BookmarkNode* f1 = model_->AddFolder(bb_node, 0, u"F1");
    model_->AddURL(f1, 0, u"f1a", GURL(test_base + "f1a"));
    const BookmarkNode* f11 = model_->AddFolder(f1, 1, u"F11");
    model_->AddURL(f11, 0, u"f11a", GURL(test_base + "f11a"));
    model_->AddURL(f1, 2, u"f1b", GURL(test_base + "f1b"));
    if (big_menu) {
      for (size_t i = 1; i <= 100; ++i) {
        model_->AddURL(f1, i + 1, u"f" + base::NumberToString16(i),
                       GURL(test_base + "f" + base::NumberToString(i)));
      }
    }
    model_->AddURL(bb_node, 1, u"a", GURL(test_base + "a"));
    model_->AddURL(bb_node, 2, u"b", GURL(test_base + "b"));
    model_->AddURL(bb_node, 3, u"c", GURL(test_base + "c"));
    model_->AddURL(bb_node, 4, u"d", GURL(test_base + "d"));
    model_->AddFolder(bb_node, 5, u"F2");
    model_->AddURL(bb_node, 6, u"d", GURL(test_base + "d"));

    model_->AddURL(model_->other_node(), 0, u"oa", GURL(test_base + "oa"));
    const BookmarkNode* of = model_->AddFolder(model_->other_node(), 1, u"OF");
    model_->AddURL(of, 0, u"ofa", GURL(test_base + "ofa"));
    model_->AddURL(of, 1, u"ofb", GURL(test_base + "ofb"));
    const BookmarkNode* of2 =
        model_->AddFolder(model_->other_node(), 2, u"OF2");
    model_->AddURL(of2, 0, u"of2a", GURL(test_base + "of2a"));
    model_->AddURL(of2, 1, u"of2b", GURL(test_base + "of2b"));
  }

  std::optional<base::AutoReset<std::unique_ptr<apps::PublisherHostFactory>>>
      publisher_host_factory_resetter_;
  std::unique_ptr<ChromeContentClient> content_client_;
  std::unique_ptr<ChromeContentBrowserClient> browser_content_client_;
  std::unique_ptr<TestingProfile> profile_;
  testing::NiceMock<ui::MockBaseWindow> mock_window_;
  TestTabStripModelDelegate tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface_;
  base::WeakPtrFactory<BrowserWindowInterface> browser_weak_ptr_factory_{
      &browser_window_interface_};
  // When true, `OnMouseEvent()` drops `kMouseMoved` events while a menu is
  // showing. Set on `kKeyPressed` while a menu is open (and reset by
  // `OpenMenuByClick()` or mouse press/release) so delayed synthetic Windows
  // `WM_MOUSEMOVE` events at the clicked bookmark bar button do not reset
  // keyboard-selected submenu items via `MenuController::OnMouseMoved()`.
  bool suppress_mouse_moves_ = false;
#if !BUILDFLAG(IS_MAC)
  bool is_pre_target_handler_registered_ = false;
#endif
};

class BookmarkBarViewDragTestBase : public BookmarkBarViewEventTestBase,
                                    public BookmarkBarViewObserver,
                                    public views::WidgetObserver {
 public:
  BookmarkBarViewDragTestBase() = default;
  ~BookmarkBarViewDragTestBase() override = default;

  // views::WidgetObserver:
  void OnWidgetDragDropWillStart(views::Widget* widget) override {
    const gfx::Point target = GetDragTargetInScreen();
    GetDragTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(base::IgnoreResult(&ui_controls::SendMouseMove),
                       target.x(), target.y(), gfx::NativeWindow()));
  }

  void OnWidgetDragDropCompleted(views::Widget* widget) override {
    absl::Cleanup done = [&] { Done(); };

    // All drag tests drag node f1a, so at the end of the test, if the node was
    // dropped where it was expected, the dropped node should have f1a's URL.
    const BookmarkNode* dropped_node = GetDroppedNode();
    ASSERT_TRUE(dropped_node);
    EXPECT_EQ(f1a_url_, dropped_node->url());
  }

  void OnWidgetDestroying(views::Widget* widget) override {
    if (widget == window()) {
      CHECK(bookmark_bar_observation_.IsObserving(), base::NotFatalUntil::M162);
      bookmark_bar_observation_.Reset();
    }
  }

  void OnWidgetDestroyed(views::Widget* widget) override {
    widget_observations_.RemoveObservation(widget);
  }

 protected:
  // BookmarkBarViewEventTestBase:
  void DoTestOnMessageLoop() override {
    widget_observations_.AddObservation(window());
    bookmark_bar_observation_.Observe(bb_view_.get());

    // Record the URL for node f1a.
    const auto& f1 = model_->bookmark_bar_node()->children().front();
    f1a_url_ = f1->children().front()->url();

    // Move the mouse to the first folder on the bookmark bar and press the
    // mouse.
    OpenMenuByClick(
        GetBookmarkButton(0),
        CreateEventTask(this, &BookmarkBarViewDragTestBase::OnMenuOpened));
  }

  virtual void OnMenuOpened() {
    // The menu is showing, so it has a widget we can observe now.
    views::SubmenuView* submenu = bb_view_->GetMenu()->GetSubmenu();
    widget_observations_.AddObservation(submenu->GetWidget());

    // Move mouse to center of node f1a and press button.
    views::View* f1a = submenu->GetMenuItemAt(0);
    ASSERT_NE(nullptr, f1a);
    ui_test_utils::MoveMouseToCenterAndClick(
        f1a, ui_controls::LEFT, ui_controls::DOWN,
        CreateEventTask(this, &BookmarkBarViewDragTestBase::StartDrag));
  }

  virtual void OnDragEntered() {
    // Drop the element, which should result in calling
    // OnWidgetDragDropCompleted().
    GetDragTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(base::IgnoreResult(&ui_controls::SendMouseEvents),
                       ui_controls::LEFT, ui_controls::UP,
                       ui_controls::kNoAccelerator, gfx::NativeWindow()));
  }

  // Called after the drag ends; returns the node the test thinks should be the
  // dropped node.  This is used to verify that the dragged node was dropped in
  // the expected position.
  virtual const BookmarkNode* GetDroppedNode() const = 0;

  // Returns the point the node should be dragged to, in screen coordinates.
  virtual gfx::Point GetDragTargetInScreen() const = 0;

  void SetStopDraggingView(const views::View* view) {
    views::DropHelper::SetDragEnteredCallbackForTesting(
        view, base::BindRepeating(&BookmarkBarViewDragTestBase::OnDragEntered,
                                  base::Unretained(this)));
  }

 private:
  void StartDrag() {
    const views::View* drag_view =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(0);
    const gfx::Point current_position =
        ui_test_utils::GetCenterInScreenCoordinates(drag_view);
    EXPECT_TRUE(ui_controls::SendMouseMove(current_position.x() + 10,
                                           current_position.y()));
  }

  GURL f1a_url_;
  base::ScopedObservation<BookmarkBarView, BookmarkBarViewObserver>
      bookmark_bar_observation_{this};
  base::ScopedMultiSourceObservation<views::Widget, views::WidgetObserver>
      widget_observations_{this};
};

#if !BUILDFLAG(IS_MAC)
// The following tests were not enabled on Mac before. Consider enabling those
// that are able to run on Mac (https://crbug.com/41390354).

// Clicks on first menu, makes sure button is depressed. Moves mouse to first
// child, clicks it and makes sure a navigation occurs.
class BookmarkBarViewTest1 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the first folder on the bookmark bar and press the
    // mouse.
    OpenMenuByClick(GetBookmarkButton(0),
                    CreateEventTask(this, &BookmarkBarViewTest1::Step2));
  }

 private:
  void Step2() {
    // Button should be depressed.
    views::LabelButton* button = GetBookmarkButton(0);
    ASSERT_EQ(views::Button::STATE_PRESSED, button->GetState());

    // Click on the 2nd menu item (A URL).
    views::MenuItemView* menu_to_select =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(0);
    ui_test_utils::MoveMouseToCenterAndClick(
        menu_to_select, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest1::Step3));
  }

  void Step3() {
    // We should have navigated to URL f1a.
    const auto& f1 = model_->bookmark_bar_node()->children().front();
    ASSERT_EQ(wrapper_.last_url(), f1->children().front()->url());
    ASSERT_FALSE(PageTransitionIsWebTriggerable(wrapper_.last_transition()));

    // Make sure button is no longer pushed.
    views::LabelButton* button = GetBookmarkButton(0);
    ASSERT_EQ(views::Button::STATE_NORMAL, button->GetState());

    ASSERT_FALSE(MenuIsShowing());
    Done();
  }
};

VIEW_TEST(BookmarkBarViewTest1, Basic)

// Brings up menu, clicks on empty space and make sure menu hides.
class BookmarkBarViewTest2 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the first folder on the bookmark bar and press the
    // mouse.
    OpenMenuByClick(GetBookmarkButton(0),
                    CreateEventTask(this, &BookmarkBarViewTest2::Step2));
  }

 private:
  void Step2() {
    // Click on 0x0 of bb_view_ (the empty left margin), which should trigger
    // closing the menu.
    gfx::Point mouse_loc;
    views::View::ConvertPointToScreen(bb_view_, &mouse_loc);
    ASSERT_TRUE(ui_controls::SendMouseMoveNotifyWhenDone(
        mouse_loc.x(), mouse_loc.y(),
        CreateEventTask(this, &BookmarkBarViewTest2::Step3)));
  }

  void Step3() {
    ASSERT_TRUE(ui_controls::SendMouseEventsNotifyWhenDone(
        ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest2::Step4)));
  }

  void Step4() {
    ASSERT_FALSE(MenuIsShowing());

    // Make sure button is no longer pushed.
    views::LabelButton* button = GetBookmarkButton(0);
    ASSERT_EQ(views::Button::STATE_NORMAL, button->GetState());

    Done();
  }
};

VIEW_TEST(BookmarkBarViewTest2, HideOnDesktopClick)

// Brings up menu. Moves over child to make sure submenu appears, moves over
// another child and make sure next menu appears.
class BookmarkBarViewTest3 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the "All Bookmarks" button and press the mouse.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest3::Step2));
  }

 private:
  void Step2() {
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(2);
    ASSERT_NE(nullptr, child_menu);

    // Click on second child, which has a submenu.
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest3::Step3));
  }

  void Step3() {
    views::SubmenuView* submenu = bb_view_->GetMenu()->GetSubmenu();
    ASSERT_TRUE(MenuIsShowing(submenu->GetMenuItemAt(2)));

    // Click on third child, which has a submenu too.
    views::MenuItemView* child_menu = submenu->GetMenuItemAt(3);
    ASSERT_NE(nullptr, child_menu);
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest3::Step4));
  }

  void Step4() {
    views::MenuItemView* menu = bb_view_->GetMenu();
    views::SubmenuView* submenu = menu->GetSubmenu();
    ASSERT_FALSE(MenuIsShowing(submenu->GetMenuItemAt(2)));
    ASSERT_TRUE(MenuIsShowing(submenu->GetMenuItemAt(3)));

    // Nothing should have been selected.
    EXPECT_EQ(GURL(), wrapper_.last_url());

    menu->GetMenuController()->Cancel(views::MenuController::ExitType::kAll);
    Done();
  }
};

VIEW_TEST(BookmarkBarViewTest3, Submenus)

// Observer that posts a task upon the context menu creation.
// This is necessary for Linux as the context menu has to check the clipboard,
// which invokes the event loop.
// Because |task| is a OnceClosure, callers should use a separate observer
// instance for each successive context menu creation they wish to observe.
class BookmarkContextMenuNotificationObserver {
 public:
  explicit BookmarkContextMenuNotificationObserver(base::OnceClosure task)
      : task_(std::move(task)) {
    BookmarkContextMenu::InstallPreRunCallback(base::BindOnce(
        &BookmarkContextMenuNotificationObserver::ScheduleCallback,
        base::Unretained(this)));
  }

  BookmarkContextMenuNotificationObserver(
      const BookmarkContextMenuNotificationObserver&) = delete;
  BookmarkContextMenuNotificationObserver& operator=(
      const BookmarkContextMenuNotificationObserver&) = delete;

  void ScheduleCallback() {
    CHECK(!task_.is_null(), base::NotFatalUntil::M162);
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(task_));
  }

 private:
  base::OnceClosure task_;
};

// Opens a bookmark folder, right clicks on the first bookmark to get a context
// menu, and selects the first menu item (open in new tab).
class BookmarkBarViewTest4 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest4()
      : observer_(CreateEventTask(this, &BookmarkBarViewTest4::Step3)) {}

 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the "All Bookmarks" button and press the mouse.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest4::Step2));
  }

 private:
  void Step2() {
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1);
    ASSERT_NE(nullptr, child_menu);

    // Right click on the first child to get its context menu.
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::RIGHT, ui_controls::DOWN | ui_controls::UP,
        base::OnceClosure());
    // Step3 will be invoked by BookmarkContextMenuNotificationObserver.
  }

  void Step3() {
    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    // Select the first menu item (open in new tab).
    ui_test_utils::MoveMouseToCenterAndClick(
        context_menu->GetSubmenu()->GetMenuItemAt(0), ui_controls::LEFT,
        ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest4::Step4));
  }

  void Step4() {
    EXPECT_EQ(wrapper_.last_url(),
              model_->other_node()->children().front()->url());
    ASSERT_FALSE(PageTransitionIsWebTriggerable(wrapper_.last_transition()));
    Done();
  }

  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest4, ContextMenus)

// Tests drag and drop within the same menu.
class BookmarkBarViewTest5 : public BookmarkBarViewDragTestBase {
 public:
  void OnWidgetDragDropCompleted(views::Widget* widget) override {
    BookmarkBarViewDragTestBase::OnWidgetDragDropCompleted(widget);
    // TODO(crbug.com/393126961): Check that the menu is still showing.
  }

 protected:
  // BookmarkBarViewDragTestBase:
  void OnMenuOpened() override {
    BookmarkBarViewDragTestBase::OnMenuOpened();

    // Cause the second menu item to trigger a mouse up when dragged over.
    SetStopDraggingView(bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1));
  }

  const BookmarkNode* GetDroppedNode() const override {
    const BookmarkNodeChildrenView bar_items =
        model_->bookmark_bar_node()->children();
    EXPECT_FALSE(bar_items.empty());
    if (bar_items.empty()) {
      return nullptr;
    }
    const BookmarkNodeChildrenView f1_items = bar_items.front()->children();
    EXPECT_GE(f1_items.size(), 2u);
    return (f1_items.size() >= 2) ? f1_items[1] : nullptr;
  }

  gfx::Point GetDragTargetInScreen() const override {
    const views::View* target_view =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1);
    gfx::Point target(target_view->width() / 2, target_view->height() - 1);
    views::View::ConvertPointToScreen(target_view, &target);
    return target;
  }
};

VIEW_TEST(BookmarkBarViewTest5, DND)

// Tests holding mouse down on overflow button, dragging such that menu pops up
// then selecting an item.
class BookmarkBarViewTest6 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    // Press the mouse button on the overflow button. Don't release it though.
    views::LabelButton* button = bb_view_->overflow_button();
    ui_test_utils::MoveMouseToCenterAndClick(
        button, ui_controls::LEFT, ui_controls::DOWN,
        CreateEventTask(this, &BookmarkBarViewTest6::Step2));
  }

 private:
  void Step2() {
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(0);
    ASSERT_NE(nullptr, child_menu);

    // Move mouse to center of menu and release mouse.
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::LEFT, ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest6::Step3));
  }

  void Step3() {
    ASSERT_EQ(wrapper_.last_url(),
              model_->bookmark_bar_node()->children()[6]->url());
    ASSERT_FALSE(PageTransitionIsWebTriggerable(wrapper_.last_transition()));
    Done();
  }
};

// If this flakes, disable and log details in http://crbug.com/40432443.
TEST_F(BookmarkBarViewTest6, OpenMenuOnClickAndHold) {
#if BUILDFLAG(IS_OZONE)
  // TODO (crbug.com/41496199): This test is failing under wayland.
  // This skips it until it can be fixed.
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Skipping for Wayland";
  }
#endif
  StartMessageLoopAndRunTest();
}

// Tests drag and drop to different menu.
class BookmarkBarViewTest7 : public BookmarkBarViewDragTestBase {
 public:
  // BookmarkBarViewDragTestBase:
  void OnDropMenuShown() override {
    views::MenuItemView* drop_menu = bb_view_->GetDropMenu();
    ASSERT_TRUE(MenuIsShowing(drop_menu));

    // The button should be highlighted now.
    EXPECT_EQ(views::Button::STATE_PRESSED,
              bb_view_->all_bookmarks_button()->GetState());

    // Cause the target view to trigger a mouse up when dragged over.
    const views::View* target_view = drop_menu->GetSubmenu()->GetMenuItemAt(1);
    SetStopDraggingView(target_view);

    // Drag to the top of the target view. Use 2 instead of 0 for target.y
    // so that the mouse event will be in the target view for device scale
    // factors other than 1.0.
    gfx::Point target(target_view->width() / 2, 2);
    views::View::ConvertPointToScreen(target_view, &target);
    GetDragTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(base::IgnoreResult(&ui_controls::SendMouseMove),
                       target.x(), target.y(), gfx::NativeWindow()));
  }

  void OnWidgetDragDropCompleted(views::Widget* widget) override {
    // The button should be in normal state now.
    EXPECT_EQ(views::Button::STATE_NORMAL,
              bb_view_->all_bookmarks_button()->GetState());

    BookmarkBarViewDragTestBase::OnWidgetDragDropCompleted(widget);
    EXPECT_FALSE(MenuIsShowing(bb_view_->GetMenu()));
  }

 protected:
  // BookmarkBarViewDragTestBase:
  const BookmarkNode* GetDroppedNode() const override {
    const BookmarkNodeChildrenView other_bookmarks =
        model_->other_node()->children();
    EXPECT_FALSE(other_bookmarks.empty());
    return other_bookmarks.empty() ? nullptr : other_bookmarks.front();
  }

  gfx::Point GetDragTargetInScreen() const override {
    return ui_test_utils::GetCenterInScreenCoordinates(
        bb_view_->all_bookmarks_button());
  }
};

// TODO(crbug.com/40947483): Flaky on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_DNDToDifferentMenu DISABLED_DNDToDifferentMenu
#else
#define MAYBE_DNDToDifferentMenu DNDToDifferentMenu
#endif
VIEW_TEST(BookmarkBarViewTest7, MAYBE_DNDToDifferentMenu)

// Drags from one menu to next so that original menu closes, then back to
// original menu.
class BookmarkBarViewTest8 : public BookmarkBarViewDragTestBase {
 public:
  // BookmarkBarViewDragTestBase:
  void OnDropMenuShown() override {
    views::MenuItemView* drop_menu = bb_view_->GetDropMenu();
    ASSERT_TRUE(MenuIsShowing(drop_menu));

    const views::View* target_view;
    const auto* controller =
        static_cast<const BookmarkMenuController*>(drop_menu->GetDelegate());
    if (controller->folder().as_permanent_folder() ==
        BookmarkParentFolder::PermanentFolderType::kOtherNode) {
      // Now drag back over first menu.
      target_view = GetBookmarkButton(0);
    } else {
      // Drag to folder F11.
      target_view = drop_menu->GetSubmenu()->GetMenuItemAt(1);

      // Cause folder F11 to trigger a mouse up when dragged over.
      SetStopDraggingView(target_view);
    }
    const gfx::Point target =
        ui_test_utils::GetCenterInScreenCoordinates(target_view);
    GetDragTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(base::IgnoreResult(&ui_controls::SendMouseMove),
                       target.x(), target.y(), gfx::NativeWindow()));
  }

  void OnWidgetDragDropCompleted(views::Widget* widget) override {
    BookmarkBarViewDragTestBase::OnWidgetDragDropCompleted(widget);
    EXPECT_FALSE(MenuIsShowing(bb_view_->GetMenu()));
  }

 protected:
  // BookmarkBarViewDragTestBase:
  const BookmarkNode* GetDroppedNode() const override {
    const BookmarkNodeChildrenView bar_items =
        model_->bookmark_bar_node()->children();
    EXPECT_FALSE(bar_items.empty());
    if (bar_items.empty()) {
      return nullptr;
    }
    const BookmarkNodeChildrenView f1_items = bar_items.front()->children();
    EXPECT_FALSE(f1_items.empty());
    if (f1_items.empty()) {
      return nullptr;
    }
    const BookmarkNodeChildrenView f11_items = f1_items.front()->children();
    EXPECT_GE(f11_items.size(), 2u);
    return (f11_items.size() >= 2) ? f11_items[1] : nullptr;
  }

  gfx::Point GetDragTargetInScreen() const override {
    return ui_test_utils::GetCenterInScreenCoordinates(
        bb_view_->all_bookmarks_button());
  }
};

// TODO(crbug.com/40947483): Flaky on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_DNDBackToOriginatingMenu DISABLED_DNDBackToOriginatingMenu
#else
#define MAYBE_DNDBackToOriginatingMenu DNDBackToOriginatingMenu
#endif
VIEW_TEST(BookmarkBarViewTest8, MAYBE_DNDBackToOriginatingMenu)

// Moves the mouse over the scroll button and makes sure we get scrolling.
class BookmarkBarViewTest9 : public BookmarkBarViewEventTestBase {
 protected:
  bool CreateBigMenu() override { return true; }

  void DoTestOnMessageLoop() override {
    // Move the mouse to the first folder on the bookmark bar and press the
    // mouse.
    OpenMenuByClick(GetBookmarkButton(0),
                    CreateEventTask(this, &BookmarkBarViewTest9::Step2));
  }

 private:
  void Step2() {
    views::SubmenuView* submenu = bb_view_->GetMenu()->GetSubmenu();
    gfx::Point menu_loc;
    views::View::ConvertPointToScreen(submenu->GetMenuItemAt(0), &menu_loc);
    start_y_ = menu_loc.y();

    // Get notified when the scroll up button becomes visible.
    views::View* parent = submenu->parent();
    while (parent &&
           !views::IsViewClass<views::MenuScrollViewContainer>(parent)) {
      parent = parent->parent();
    }
    auto* scroll_container =
        views::AsViewClass<views::MenuScrollViewContainer>(parent);
    ASSERT_NE(nullptr, scroll_container);
    views::View* scroll_up_button = scroll_container->scroll_up_button();
    ASSERT_NE(nullptr, scroll_up_button);
    ASSERT_FALSE(scroll_up_button->GetVisible());
    subscription_ = scroll_up_button->AddVisibleChangedCallback(
        // We'd like to pass CreateEventTask(this, &Step3) directly, but that
        // produces a OnceClosure and AddVisibleChangedCallback() requires a
        // RepeatingClosure.
        base::BindLambdaForTesting([&] {
          CreateEventTask(this, &BookmarkBarViewTest9::Step3).Run();
        }));

    // Move the mouse over the scroll down button.
    views::View* scroll_down_button = scroll_container->scroll_down_button();
    ASSERT_NE(nullptr, scroll_down_button);
    ASSERT_TRUE(scroll_down_button->GetVisible());
    const gfx::Point loc =
        ui_test_utils::GetCenterInScreenCoordinates(scroll_down_button);
    const gfx::NativeWindow window =
        scroll_down_button->GetWidget()->GetNativeWindow();
    ASSERT_TRUE(ui_controls::SendMouseMove(loc.x(), loc.y(), window));
  }

  void Step3() {
    subscription_.reset();

    ASSERT_TRUE(MenuIsShowing());

    gfx::Point menu_loc;
    views::View::ConvertPointToScreen(
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(0), &menu_loc);
    ASSERT_NE(start_y_, menu_loc.y());

    // The Cancel() call in Step4() will synchronously delete the view holding
    // the callback list that is currently calling us, so it must be done after
    // the current call stack unwinds.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, CreateEventTask(this, &BookmarkBarViewTest9::Step4));
  }

  void Step4() {
    bb_view_->GetMenu()->GetMenuController()->Cancel(
        views::MenuController::ExitType::kAll);
    Done();
  }

  int start_y_ = 0;
  std::optional<base::CallbackListSubscription> subscription_;
};

// Something about coordinate transforms is wrong on Wayland -- attempting to
// hover the scroll buttons sends the mouse to the wrong location, so it never
// winds up over the button, so the test times out.
TEST_F(BookmarkBarViewTest9, ScrollButtonScrolls) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Skipping for Wayland";
  }
#endif
  StartMessageLoopAndRunTest();
}

// Tests up/down/left/enter key messages.
class BookmarkBarViewTest10 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the first folder on the bookmark bar and press the
    // mouse.
    OpenMenuByClick(GetBookmarkButton(0),
                    CreateEventTask(this, &BookmarkBarViewTest10::Step2));
  }

 private:
  void Step2() {
    // Send a down event, which should select the first item.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_DOWN, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest10::Step3)));
  }

  void Step3() {
    ASSERT_TRUE(MenuIsShowing());
    ASSERT_TRUE(
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(0)->IsSelected());

    // Send a key down event, which should select the next item.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_DOWN, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest10::Step4)));
  }

  void Step4() {
    ASSERT_TRUE(MenuIsShowing());
    views::SubmenuView* submenu = bb_view_->GetMenu()->GetSubmenu();
    ASSERT_FALSE(submenu->GetMenuItemAt(0)->IsSelected());
    ASSERT_TRUE(submenu->GetMenuItemAt(1)->IsSelected());

    // Send a right arrow to force the menu to open.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_RIGHT, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest10::Step5)));
  }

  void Step5() {
    ASSERT_TRUE(MenuIsShowing());
    views::MenuItemView* menu_item =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1);
    ASSERT_TRUE(menu_item->IsSelected());
    ASSERT_TRUE(MenuIsShowing(menu_item));

    // Send a left arrow to close the submenu.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_LEFT, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest10::Step6)));
  }

  void Step6() {
    ASSERT_TRUE(MenuIsShowing());
    views::MenuItemView* menu_item =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1);
    ASSERT_TRUE(menu_item->IsSelected());
    ASSERT_FALSE(MenuIsShowing(menu_item));

    // Send a down arrow to go down to f1b.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_DOWN, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest10::Step7)));
  }

  void Step7() {
    ASSERT_TRUE(MenuIsShowing());
    ASSERT_TRUE(
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(2)->IsSelected());

    // Send a down arrow to wrap back to f1a.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_DOWN, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest10::Step8)));
  }

  void Step8() {
    ASSERT_TRUE(MenuIsShowing());
    ASSERT_TRUE(
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(0)->IsSelected());

    // Send enter, which should select the item.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_RETURN, false, false, false,
        false, CreateEventTask(this, &BookmarkBarViewTest10::Step9)));
  }

  void Step9() {
    const auto& f1 = model_->bookmark_bar_node()->children().front();
    ASSERT_EQ(wrapper_.last_url(), f1->children().front()->url());
    ASSERT_FALSE(PageTransitionIsWebTriggerable(wrapper_.last_transition()));
    Done();
  }
};

VIEW_TEST(BookmarkBarViewTest10, KeyEvents)

// Make sure the menu closes with the following sequence: show menu, show
// context menu, close context menu (via escape), then click else where. This
// effectively verifies we maintain mouse capture after the context menu is
// hidden.
class BookmarkBarViewTest11 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest11()
      : step3_barrier_(base::BarrierClosure(
            2,
            CreateEventTask(this, &BookmarkBarViewTest11::Step3))),
        observer_(step3_barrier_) {}

 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the "All Bookmarks" button and press the mouse.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest11::Step2));
  }

 private:
  void Step2() {
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1);
    ASSERT_NE(nullptr, child_menu);

    // Right click on the first child to get its context menu.
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::RIGHT, ui_controls::DOWN | ui_controls::UP,
        step3_barrier_);
  }

  void Step3() {
    // Send escape so that the context menu hides.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_ESCAPE, false, false, false,
        false, CreateEventTask(this, &BookmarkBarViewTest11::Step4)));
  }

  void Step4() {
    ASSERT_FALSE(MenuIsShowing(bb_view_->GetContextMenu()));
    ASSERT_TRUE(MenuIsShowing());

    // Now click on empty space.
    gfx::Point mouse_loc;
    views::View::ConvertPointToScreen(bb_view_, &mouse_loc);
    ASSERT_TRUE(ui_controls::SendMouseMoveNotifyWhenDone(
        mouse_loc.x(), mouse_loc.y(),
        CreateEventTask(this, &BookmarkBarViewTest11::Step5)));
  }

  void Step5() {
    ASSERT_TRUE(ui_controls::SendMouseEventsNotifyWhenDone(
        ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest11::Step6)));
  }

  void Step6() {
    ASSERT_FALSE(MenuIsShowing());
    Done();
  }

  base::RepeatingClosure step3_barrier_;
  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest11, CloseMenuAfterClosingContextMenu)

// Tests showing a modal dialog from a context menu.
class BookmarkBarViewTest12 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest12()
      : step3_barrier_(base::BarrierClosure(
            2,
            CreateEventTask(this, &BookmarkBarViewTest12::Step3))),
        observer_(step3_barrier_) {}

 protected:
  void DoTestOnMessageLoop() override {
    // Open up the "All Bookmarks" folder.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest12::Step2));
  }

 private:
  void Step2() {
    // Right click on the second child (folder OF at index 2 in "All Bookmarks")
    // to get its context menu.
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(2);
    ASSERT_NE(nullptr, child_menu);
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::RIGHT, ui_controls::DOWN | ui_controls::UP,
        step3_barrier_);
  }

  void Step3() {
    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    // Select the first item in the context menu (open all).
    views::MenuItemView* child_menu =
        context_menu->GetSubmenu()->GetMenuItemAt(0);
    ASSERT_NE(nullptr, child_menu);

    // Click and wait until the dialog box appears.
    auto dialog_waiter = std::make_unique<DialogWaiter>();
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        base::BindOnce(&BookmarkBarViewTest12::Step4, base::Unretained(this),
                       std::move(dialog_waiter)));
  }

  void Step4(std::unique_ptr<DialogWaiter> waiter) {
    views::Widget* dialog = waiter->WaitForDialog();
    waiter.reset();

    // Press tab to give focus to the cancel button. Wait until both the widget
    // receives the tab key (via `tab_waiter`) and the OS-level input hook
    // finishes processing (via `key_loop`) before sending VKEY_RETURN in Step5.
    TabKeyWaiter tab_waiter(dialog);
    base::RunLoop key_loop(base::RunLoop::Type::kNestableTasksAllowed);
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        dialog->GetNativeWindow(), ui::VKEY_TAB, false, false, false, false,
        key_loop.QuitClosure()));
    tab_waiter.WaitForTab();
    key_loop.Run();

    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&BookmarkBarViewTest12::Step5, base::Unretained(this),
                       base::Unretained(dialog)));
  }

  void Step5(views::Widget* dialog) {
    DialogCloseWaiter waiter(dialog);
    // And press enter so that the cancel button is selected.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        dialog->GetNativeWindow(), ui::VKEY_RETURN, false, false, false, false,
        base::OnceClosure()));
    waiter.WaitForDialogClose();
    Done();
  }

  base::RepeatingClosure step3_barrier_;
  BookmarkContextMenuNotificationObserver observer_;
  base::AutoReset<size_t> prompt_immediately_resetter_{
      &bookmarks::kNumBookmarkUrlsBeforePrompting, 1};
};

VIEW_TEST(BookmarkBarViewTest12, CloseWithModalDialog)

// Tests clicking on the separator of a context menu (this is for coverage of
// bug 17862).
class BookmarkBarViewTest13 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest13()
      : observer_(CreateEventTask(this, &BookmarkBarViewTest13::Step3)) {}

 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the "All Bookmarks" button and press the mouse.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest13::Step2));
  }

 private:
  void Step2() {
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1);
    ASSERT_NE(nullptr, child_menu);

    // Right click on the first child to get its context menu.
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::RIGHT, ui_controls::DOWN | ui_controls::UP,
        base::OnceClosure());
    // Step3 will be invoked by BookmarkContextMenuNotificationObserver.
  }

  void Step3() {
    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    // Find the first separator.
    views::SubmenuView* submenu = context_menu->GetSubmenu();
    const auto i = std::ranges::find_if_not(
        submenu->children(), views::IsViewClass<views::MenuItemView>);
    ASSERT_FALSE(i == submenu->children().end());

    // Click on the separator. Clicking on the separator shouldn't visually
    // change anything.
    ui_test_utils::MoveMouseToCenterAndClick(
        *i, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest13::Step4));
  }

  void Step4() {
    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    // Select the first context menu item.
    ui_test_utils::MoveMouseToCenterAndClick(
        context_menu->GetSubmenu()->GetMenuItemAt(1), ui_controls::LEFT,
        ui_controls::DOWN | ui_controls::UP,
        base::BindOnce(&ViewEventTestBase::Done, base::Unretained(this)));
  }

  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest13, ClickOnContextMenuSeparator)

// Makes sure right clicking on a folder on the bookmark bar doesn't result in
// both a context menu and showing the menu.
class BookmarkBarViewTest14 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest14()
      : observer_(CreateEventTask(this, &BookmarkBarViewTest14::Step2)) {}

 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the first folder on the bookmark bar and press the
    // right mouse button.
    views::LabelButton* button = GetBookmarkButton(0);
    ui_test_utils::MoveMouseToCenterAndClick(
        button, ui_controls::RIGHT, ui_controls::DOWN | ui_controls::UP,
        base::OnceClosure());
    // Step2 will be invoked by BookmarkContextMenuNotificationObserver.
  }

 private:
  void Step2() {
    ASSERT_FALSE(MenuIsShowing());

    // Send escape so that the context menu hides.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_ESCAPE, false, false, false,
        false,
        base::BindOnce(&ViewEventTestBase::Done, base::Unretained(this))));
  }

  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest14, ContextMenus2)

// Makes sure deleting from the context menu keeps the bookmark menu showing.
class BookmarkBarViewTest15 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest15()
      : observer_(CreateEventTask(this, &BookmarkBarViewTest15::Step3)) {}

 protected:
  void DoTestOnMessageLoop() override {
    // Show the "All Bookmarks" folder.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest15::Step2));
  }

 private:
  void Step2() {
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1);
    ASSERT_NE(nullptr, child_menu);

    deleted_menu_id_ = child_menu->GetCommand();

    // Right click on the second child to get its context menu.
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::RIGHT, ui_controls::DOWN | ui_controls::UP,
        base::OnceClosure());
    // Step3 will be invoked by BookmarkContextMenuNotificationObserver.
  }

  void Step3() {
    // Make sure the context menu is showing.
    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    views::MenuItemView* delete_menu =
        context_menu->GetMenuItemByID(IDC_BOOKMARK_BAR_REMOVE);
    ASSERT_TRUE(delete_menu);

    // Click on the delete button.
    ui_test_utils::MoveMouseToCenterAndClick(
        delete_menu, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest15::Step4));
  }

  void Step4() {
    ASSERT_FALSE(MenuIsShowing(bb_view_->GetContextMenu()));
    ASSERT_TRUE(MenuIsShowing());

    // The deleted_menu_id_ should have been removed.
    views::MenuItemView* menu = bb_view_->GetMenu();
    ASSERT_EQ(nullptr, menu->GetMenuItemByID(deleted_menu_id_));

    menu->GetMenuController()->Cancel(views::MenuController::ExitType::kAll);
    Done();
  }

  int deleted_menu_id_ = 0;
  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest15, MenuStaysVisibleAfterDelete)

// Tests that we don't crash or get stuck if the parent of a menu is closed.
class BookmarkBarViewTest16 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the first folder on the bookmark bar and press the
    // mouse.
    OpenMenuByClick(GetBookmarkButton(0),
                    CreateEventTask(this, &BookmarkBarViewTest16::Step2));
  }

 private:
  void Step2() {
    // Button should be depressed.
    ASSERT_EQ(views::Button::STATE_PRESSED, GetBookmarkButton(0)->GetState());

    // Close the window.
    window()->Close();

    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, CreateEventTask(this, &BookmarkBarViewTest16::Done));
  }
};

VIEW_TEST(BookmarkBarViewTest16, DeleteMenu)

// Makes sure right clicking on an item while a context menu is already showing
// doesn't crash and works.
class BookmarkBarViewTest17 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest17()
      : observer_(std::make_unique<BookmarkContextMenuNotificationObserver>(
            CreateEventTask(this, &BookmarkBarViewTest17::Step3))) {}

 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the "All Bookmarks" button and press the left mouse
    // button.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest17::Step2));
  }

 private:
  void Step2() {
    // Right click on the second item to show its context menu.
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(3);
    ASSERT_NE(nullptr, child_menu);
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::RIGHT, ui_controls::DOWN | ui_controls::UP,
        base::OnceClosure());
    // Step3 will be invoked by BookmarkContextMenuNotificationObserver.
  }

  void Step3() {
    ASSERT_TRUE(MenuIsShowing());
    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    // Right click on the first menu item to trigger its context menu.
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(2);
    ASSERT_NE(nullptr, child_menu);

    // The context menu and child_menu can be overlapped, calculate the
    // non-intersected Rect of the child menu and click on its center to make
    // sure the click is always on the child menu.
    gfx::Rect context_rect = context_menu->GetSubmenu()->GetBoundsInScreen();
    gfx::Rect child_menu_rect = child_menu->GetBoundsInScreen();
    gfx::Rect clickable_rect =
        gfx::SubtractRects(child_menu_rect, context_rect);
    ASSERT_FALSE(clickable_rect.IsEmpty());
    observer_ = std::make_unique<BookmarkContextMenuNotificationObserver>(
        CreateEventTask(this, &BookmarkBarViewTest17::Step4));
    MoveMouseAndPress(clickable_rect.CenterPoint(), ui_controls::RIGHT,
                      ui_controls::DOWN | ui_controls::UP, base::OnceClosure());
    // Step4 will be invoked by BookmarkContextMenuNotificationObserver.
  }

  void Step4() {
    ASSERT_TRUE(MenuIsShowing());
    ASSERT_TRUE(MenuIsShowing(bb_view_->GetContextMenu()));

    bb_view_->GetMenu()->GetMenuController()->Cancel(
        views::MenuController::ExitType::kAll);
    Done();
  }

  std::unique_ptr<BookmarkContextMenuNotificationObserver> observer_;
};

VIEW_TEST(BookmarkBarViewTest17, ContextMenus3)

// Verifies sibling menus works. Clicks on the 'all bookmarks' folder, then
// moves the mouse over the first item on the bookmark bar and makes sure the
// menu appears.
class BookmarkBarViewTest18 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the "All Bookmarks" button and press the mouse.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest18::Step2));
  }

 private:
  void Step2() {
    // The button should be pressed.
    EXPECT_EQ(views::Button::STATE_PRESSED,
              bb_view_->all_bookmarks_button()->GetState());

    // Move the mouse to the first folder on the bookmark bar.
    views::LabelButton* button = GetBookmarkButton(0);
    gfx::Point button_center(button->width() / 2, button->height() / 2);
    views::View::ConvertPointToScreen(button, &button_center);
    ASSERT_TRUE(ui_controls::SendMouseMoveNotifyWhenDone(
        button_center.x(), button_center.y(),
        CreateEventTask(this, &BookmarkBarViewTest18::Step3)));
  }

  void Step3() {
    ASSERT_TRUE(MenuIsShowing());

    // The menu for the first folder should be in the pressed state (since the
    // menu is showing for it)...
    EXPECT_EQ(views::Button::STATE_PRESSED, GetBookmarkButton(0)->GetState());
    // ... And the "all bookmarks" button should no longer be pressed.
    EXPECT_EQ(views::Button::STATE_NORMAL,
              bb_view_->all_bookmarks_button()->GetState());

    bb_view_->GetMenu()->GetMenuController()->Cancel(
        views::MenuController::ExitType::kAll);
    Done();
  }
};

VIEW_TEST(BookmarkBarViewTest18, BookmarkBarViewTest18_SiblingMenu)

// Verifies mousing over an already open sibling menu doesn't prematurely cancel
// the menu.
class BookmarkBarViewTest19 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the "All Bookmarks" button and press the mouse.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest19::Step2));
  }

 private:
  void Step2() {
    // Click on the first folder.
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(2);
    ASSERT_NE(nullptr, child_menu);
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest19::Step3));
  }

  void Step3() {
    ASSERT_TRUE(MenuIsShowing());

    // Move the mouse back to the "All Bookmarks" button.
    views::LabelButton* button = bb_view_->all_bookmarks_button();
    gfx::Point button_center(button->width() / 2, button->height() / 2);
    views::View::ConvertPointToScreen(button, &button_center);
    ASSERT_TRUE(ui_controls::SendMouseMoveNotifyWhenDone(
        button_center.x() + 1, button_center.y() + 1,
        CreateEventTask(this, &BookmarkBarViewTest19::Step4)));
  }

  void Step4() {
    ASSERT_TRUE(MenuIsShowing());

    // Click on the first folder.
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(2);
    ASSERT_NE(nullptr, child_menu);
    ui_test_utils::MoveMouseToCenterAndClick(
        child_menu, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest19::Step5));
  }

  void Step5() {
    ASSERT_TRUE(MenuIsShowing());

    bb_view_->GetMenu()->GetMenuController()->Cancel(
        views::MenuController::ExitType::kAll);
    Done();
  }
};

VIEW_TEST(BookmarkBarViewTest19, BookmarkBarViewTest19_SiblingMenu)

// Verify that when clicking a mouse button outside a context menu,
// the context menu is dismissed *and* the underlying view receives
// the the mouse event (due to event reposting).
class BookmarkBarViewTest20 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest20() = default;

  void TearDown() override {
    test_view_ = nullptr;
    BookmarkBarViewEventTestBase::TearDown();
  }

 protected:
  void DoTestOnMessageLoop() override {
    // Add |test_view_| next to |bb_view_|.
    views::View* parent = bb_view_->parent();
    parent->RemoveChildView(bb_view_);
    auto* const container_view =
        parent->AddChildView(std::make_unique<views::View>());
    auto* const layout =
        container_view->SetLayoutManager(std::make_unique<views::FlexLayout>());
    layout->SetIgnoreDefaultMainAxisMargins(true)
        .SetCollapseMargins(true)
        .SetDefault(views::kMarginsKey, gfx::Insets::VH(0, 2));
    container_view->AddChildViewRaw(bb_view_.get());
    bb_view_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                                 views::MaximumFlexSizeRule::kUnbounded));
    test_view_ =
        container_view->AddChildView(std::make_unique<TestViewForMenuExit>());
    test_view_->SetPreferredSize(gfx::Size(20, 0));
    parent->DeprecatedLayoutImmediately();

    EXPECT_EQ(0, test_view_->press_count());

    // Move the mouse to the Test View and press the left mouse button.
    ui_test_utils::MoveMouseToCenterAndClick(
        test_view_, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest20::Step1));
  }

 private:
  void Step1() {
    EXPECT_EQ(1, test_view_->press_count());
    EXPECT_EQ(nullptr, bb_view_->GetMenu());

    // Move the mouse to the first folder on the bookmark bar and press the
    // left mouse button.
    OpenMenuByClick(GetBookmarkButton(0),
                    CreateEventTask(this, &BookmarkBarViewTest20::Step2));
  }

  void Step2() {
    EXPECT_EQ(1, test_view_->press_count());

    // Move the mouse to the Test View and press the left mouse button.
    // The context menu will consume the event and exit. Thereafter,
    // the event is reposted and delivered to the Test View which
    // increases its press-count.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    ui_test_utils::MoveMouseToCenterAndClick(
        test_view_, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest20::Step3));
#else
    test_view_->set_on_mouse_pressed_callback(
        CreateEventTask(this, &BookmarkBarViewTest20::Step3));
    ui_test_utils::MoveMouseToCenterAndClick(
        test_view_, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        base::OnceClosure());
#endif
  }

  void Step3() {
    EXPECT_EQ(BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ? 1 : 2,
              test_view_->press_count());
    EXPECT_EQ(nullptr, bb_view_->GetMenu());
    Done();
  }

  class TestViewForMenuExit : public views::View {
    METADATA_HEADER(TestViewForMenuExit, views::View)

   public:
    TestViewForMenuExit() = default;

    void set_on_mouse_pressed_callback(base::OnceClosure callback) {
      on_mouse_pressed_callback_ = std::move(callback);
    }

    bool OnMousePressed(const ui::MouseEvent& event) override {
      ++press_count_;
      if (!on_mouse_pressed_callback_.is_null()) {
        std::move(on_mouse_pressed_callback_).Run();
      }
      return true;
    }
    int press_count() const { return press_count_; }

   private:
    int press_count_ = 0;
    base::OnceClosure on_mouse_pressed_callback_;
  };

  raw_ptr<TestViewForMenuExit> test_view_ = nullptr;
};

BEGIN_METADATA(BookmarkBarViewTest20, TestViewForMenuExit)
END_METADATA

TEST_F(BookmarkBarViewTest20, ContextMenuExitTest) {
#if BUILDFLAG(IS_OZONE)
  // TODO (crbug.com/41496199): This test is failing under wayland.
  // This skips it until it can be fixed.
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Skipping for Wayland";
  }
#endif
  StartMessageLoopAndRunTest();
}

// Tests context menu by way of opening a context menu for a empty folder menu.
// The opened context menu should behave as it is from the folder button.
class BookmarkBarViewTest21 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest21()
      : observer_(CreateEventTask(this, &BookmarkBarViewTest21::Step3)) {}

 protected:
  // Move the mouse to the empty folder on the bookmark bar and press the
  // left mouse button.
  void DoTestOnMessageLoop() override {
    OpenMenuByClick(GetBookmarkButton(5),
                    CreateEventTask(this, &BookmarkBarViewTest21::Step2));
  }

 private:
  // Confirm that a menu for empty folder shows and right click the menu.
  void Step2() {
    views::SubmenuView* submenu = bb_view_->GetMenu()->GetSubmenu();
    ASSERT_EQ(1u, submenu->children().size());

    auto* empty_item =
        AsViewClass<views::EmptyMenuMenuItem>(submenu->children().front());
    ASSERT_NE(nullptr, empty_item);

    // Right click on the first child to get its context menu.
    ui_test_utils::MoveMouseToCenterAndClick(
        empty_item, ui_controls::RIGHT, ui_controls::DOWN | ui_controls::UP,
        base::OnceClosure());
    // Step3 will be invoked by BookmarkContextMenuNotificationObserver.
  }

  // Confirm that context menu shows and click REMOVE menu.
  void Step3() {
    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    views::MenuItemView* delete_menu =
        context_menu->GetMenuItemByID(IDC_BOOKMARK_BAR_REMOVE);
    ASSERT_TRUE(delete_menu);

    // Click on the delete menu item.
    ui_test_utils::MoveMouseToCenterAndClick(
        delete_menu, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest21::Step4));
  }

  // Confirm that the empty folder gets removed and menu doesn't show.
  void Step4() {
    views::LabelButton* button = GetBookmarkButton(5);
    ASSERT_TRUE(button);
    EXPECT_EQ(u"d", button->GetText());
    EXPECT_FALSE(MenuIsShowing());
    EXPECT_FALSE(MenuIsShowing(bb_view_->GetContextMenu()));
    Done();
  }

  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest21, ContextMenusForEmptyFolder)

// Tests opening a context menu from the "(empty)" item of a nested empty
// folder submenu and executing a command (crbug.com/414635394).
class BookmarkBarViewTest21Nested : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest21Nested()
      : step4_barrier_(base::BarrierClosure(
            2,
            CreateEventTask(this, &BookmarkBarViewTest21Nested::Step4))),
        observer_(step4_barrier_) {}

 protected:
  void DoTestOnMessageLoop() override {
    const BookmarkNode* f1 = model_->bookmark_bar_node()->children().front();
    model_->AddFolder(f1, 3, u"F12");
    OpenMenuByClick(GetBookmarkButton(0),
                    CreateEventTask(this, &BookmarkBarViewTest21Nested::Step2));
  }

 private:
  void Step2() {
    views::MenuItemView* f12_item =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(3);
    ASSERT_NE(nullptr, f12_item);
    ui_test_utils::MoveMouseToCenterAndClick(
        f12_item, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest21Nested::Step3));
  }

  void Step3() {
    views::MenuItemView* f12_item =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(3);
    ASSERT_TRUE(MenuIsShowing(f12_item));
    views::SubmenuView* submenu = f12_item->GetSubmenu();
    ASSERT_EQ(1u, submenu->children().size());
    auto* empty_item =
        AsViewClass<views::EmptyMenuMenuItem>(submenu->children().front());
    ASSERT_NE(nullptr, empty_item);

    // Right-click near the right edge of the "(empty)" item so the resulting
    // context menu does not overlap the parent folder's menu widget.
    gfx::Point right_side(empty_item->width() - 3, empty_item->height() / 2);
    views::View::ConvertPointToScreen(empty_item, &right_side);
    MoveMouseAndPress(right_side, ui_controls::RIGHT,
                      ui_controls::DOWN | ui_controls::UP, step4_barrier_);
  }

  void Step4() {
    // The "(empty)" submenu stays open under the context menu.
    views::MenuItemView* f12_item =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(3);
    EXPECT_TRUE(MenuIsShowing(f12_item));

    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    views::MenuItemView* delete_menu =
        context_menu->GetMenuItemByID(IDC_BOOKMARK_BAR_REMOVE);
    ASSERT_TRUE(delete_menu);

    ui_test_utils::MoveMouseToCenterAndClick(
        delete_menu, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest21Nested::Step5));
  }

  void Step5() {
    const auto& f1 = model_->bookmark_bar_node()->children().front();
    ASSERT_EQ(3u, f1->children().size());
    EXPECT_FALSE(MenuIsShowing(bb_view_->GetContextMenu()));
    bb_view_->GetMenu()->GetMenuController()->Cancel(
        views::MenuController::ExitType::kAll);
    Done();
  }

  base::RepeatingClosure step4_barrier_;
  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest21Nested, ContextMenusForNestedEmptyFolder)

// Tests dismissing a context menu opened from a nested empty folder submenu by
// clicking outside all menus, verifying Wayland popup teardown order.
class BookmarkBarViewTest21NestedDismiss : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest21NestedDismiss()
      : step4_barrier_(base::BarrierClosure(
            2,
            CreateEventTask(this, &BookmarkBarViewTest21NestedDismiss::Step4))),
        observer_(step4_barrier_) {}

 protected:
  void DoTestOnMessageLoop() override {
    const BookmarkNode* f1 = model_->bookmark_bar_node()->children().front();
    model_->AddFolder(f1, 3, u"F12");
    OpenMenuByClick(
        GetBookmarkButton(0),
        CreateEventTask(this, &BookmarkBarViewTest21NestedDismiss::Step2));
  }

 private:
  void Step2() {
    views::MenuItemView* f12_item =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(3);
    ASSERT_NE(nullptr, f12_item);
    ui_test_utils::MoveMouseToCenterAndClick(
        f12_item, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest21NestedDismiss::Step3));
  }

  void Step3() {
    views::MenuItemView* f12_item =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(3);
    ASSERT_TRUE(MenuIsShowing(f12_item));
    views::SubmenuView* submenu = f12_item->GetSubmenu();
    ASSERT_EQ(1u, submenu->children().size());
    auto* empty_item =
        AsViewClass<views::EmptyMenuMenuItem>(submenu->children().front());
    ASSERT_NE(nullptr, empty_item);

    gfx::Point right_side(empty_item->width() - 3, empty_item->height() / 2);
    views::View::ConvertPointToScreen(empty_item, &right_side);
    MoveMouseAndPress(right_side, ui_controls::RIGHT,
                      ui_controls::DOWN | ui_controls::UP, step4_barrier_);
  }

  void Step4() {
    // The "(empty)" submenu stays open under the context menu.
    views::MenuItemView* f12_item =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(3);
    EXPECT_TRUE(MenuIsShowing(f12_item));

    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    gfx::Point mouse_loc;
    views::View::ConvertPointToScreen(bb_view_, &mouse_loc);
    MoveMouseAndPress(
        mouse_loc, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest21NestedDismiss::Step5));
  }

  void Step5() {
    EXPECT_FALSE(MenuIsShowing());
    EXPECT_FALSE(MenuIsShowing(bb_view_->GetContextMenu()));
    Done();
  }

  base::RepeatingClosure step4_barrier_;
  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest21NestedDismiss,
          ContextMenusForNestedEmptyFolderDismiss)

// Tests opening a context menu from a folder row while that folder's submenu
// is open, then executing a command (crbug.com/397490962).
class BookmarkBarViewTest21FolderRow : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest21FolderRow()
      : step4_barrier_(base::BarrierClosure(
            2,
            CreateEventTask(this, &BookmarkBarViewTest21FolderRow::Step4))),
        observer_(step4_barrier_) {}

 protected:
  void DoTestOnMessageLoop() override {
    OpenMenuByClick(
        GetBookmarkButton(0),
        CreateEventTask(this, &BookmarkBarViewTest21FolderRow::Step2));
  }

 private:
  void Step2() {
    views::MenuItemView* f11_item =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1);
    ASSERT_NE(nullptr, f11_item);
    ui_test_utils::MoveMouseToCenterAndClick(
        f11_item, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest21FolderRow::Step3));
  }

  void Step3() {
    views::MenuItemView* f11_item =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1);
    ASSERT_TRUE(MenuIsShowing(f11_item));

    // Right-click near the left edge of the folder row so the context menu
    // is anchored in the outer menu rather than in the open submenu.
    gfx::Point left_side(3, f11_item->height() / 2);
    views::View::ConvertPointToScreen(f11_item, &left_side);
    MoveMouseAndPress(left_side, ui_controls::RIGHT,
                      ui_controls::DOWN | ui_controls::UP, step4_barrier_);
  }

  void Step4() {
    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    views::MenuItemView* delete_menu =
        context_menu->GetMenuItemByID(IDC_BOOKMARK_BAR_REMOVE);
    ASSERT_TRUE(delete_menu);

    ui_test_utils::MoveMouseToCenterAndClick(
        delete_menu, ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest21FolderRow::Step5));
  }

  void Step5() {
    // F11 was removed from F1.
    const auto& f1 = model_->bookmark_bar_node()->children().front();
    ASSERT_EQ(2u, f1->children().size());
    EXPECT_EQ(u"f1b", f1->children()[1]->GetTitle());
    EXPECT_FALSE(MenuIsShowing(bb_view_->GetContextMenu()));
    if (bb_view_->GetMenu()) {
      bb_view_->GetMenu()->GetMenuController()->Cancel(
          views::MenuController::ExitType::kAll);
    }
    Done();
  }

  base::RepeatingClosure step4_barrier_;
  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest21FolderRow, ContextMenuOnOpenFolderRow)

// Test that closing the source browser window while dragging a bookmark does
// not cause a crash.
class BookmarkBarViewTest22 : public BookmarkBarViewDragTestBase {
 public:
  // BookmarkBarViewDragTestBase:
  void OnWidgetDragDropCompleted(views::Widget* widget) override {}

  void OnWidgetDestroyed(views::Widget* widget) override {
    BookmarkBarViewDragTestBase::OnWidgetDestroyed(widget);
    Done();
  }

 protected:
  // BookmarkBarViewDragTestBase:
  void OnMenuOpened() override {
    BookmarkBarViewDragTestBase::OnMenuOpened();

    // Cause the second menu item to close the window when dragged over.
    SetStopDraggingView(bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1));
  }

  void OnDragEntered() override {
    // Stop the drag, so any nested message loop will terminate; closing the
    // window alone may not exit this message loop.
    BookmarkBarViewDragTestBase::OnDragEntered();

    window()->Close();
  }

  const BookmarkNode* GetDroppedNode() const override {
    // This test doesn't check what happens on drop.
    return nullptr;
  }

  gfx::Point GetDragTargetInScreen() const override {
    return ui_test_utils::GetCenterInScreenCoordinates(
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(1));
  }
};

// TODO(crbug.com/40947483): Flaky on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_CloseSourceBrowserDuringDrag DISABLED_CloseSourceBrowserDuringDrag
#else
#define MAYBE_CloseSourceBrowserDuringDrag CloseSourceBrowserDuringDrag
#endif
VIEW_TEST(BookmarkBarViewTest22, MAYBE_CloseSourceBrowserDuringDrag)

// Tests opening a context menu for a bookmark node from the keyboard.
class BookmarkBarViewTest23 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest23()
      : step5_barrier_(base::BarrierClosure(
            2,
            CreateEventTask(this, &BookmarkBarViewTest23::Step5))),
        observer_(step5_barrier_) {}

 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the "All Bookmarks" button and press the mouse.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest23::Step2));
  }

 private:
  void Step2() {
    // Navigate down to highlight the first menu item.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_DOWN, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest23::Step3)));
  }

  void Step3() {
    ASSERT_TRUE(MenuIsShowing());

    // Navigate down to highlight the second menu item (the first bookmark).
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_DOWN, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest23::Step4)));
  }

  void Step4() {
    ASSERT_TRUE(MenuIsShowing());

    // Open the context menu via the keyboard. Wait for both the key release
    // event and the BookmarkContextMenuNotificationObserver before Step5 so
    // that the key-up event does not remain in the Windows message queue.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_APPS, false, false, false, false,
        step5_barrier_));
  }

  void Step5() {
    views::MenuItemView* context_menu = bb_view_->GetContextMenu();
    ASSERT_TRUE(MenuIsShowing(context_menu));

    // Select the first menu item (open in new tab).
    ui_test_utils::MoveMouseToCenterAndClick(
        context_menu->GetSubmenu()->GetMenuItemAt(0), ui_controls::LEFT,
        ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest23::Step6));
  }

  void Step6() {
    EXPECT_EQ(wrapper_.last_url(),
              model_->other_node()->children().front()->url());
    ASSERT_FALSE(PageTransitionIsWebTriggerable(wrapper_.last_transition()));
    Done();
  }

  base::RepeatingClosure step5_barrier_;
  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest23, ContextMenusKeyboard)

// Test that pressing escape on a menu opened via the keyboard dismisses the
// context menu but not the parent menu.
class BookmarkBarViewTest24 : public BookmarkBarViewEventTestBase {
 public:
  BookmarkBarViewTest24()
      : step5_barrier_(base::BarrierClosure(
            2,
            CreateEventTask(this, &BookmarkBarViewTest24::Step5))),
        observer_(step5_barrier_) {}

 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the "All Bookmarks" button and press the mouse.
    OpenMenuByClick(bb_view_->all_bookmarks_button(),
                    CreateEventTask(this, &BookmarkBarViewTest24::Step2));
  }

 private:
  void Step2() {
    // Navigate down to highlight the first menu item.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_DOWN, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest24::Step3)));
  }

  void Step3() {
    ASSERT_TRUE(MenuIsShowing());

    // Navigate down to highlight the second menu item (the first bookmark).
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_DOWN, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest24::Step4)));
  }

  void Step4() {
    ASSERT_TRUE(MenuIsShowing());

    // Open the context menu via the keyboard. Wait for both the key release
    // event and the BookmarkContextMenuNotificationObserver before Step5 so
    // that the key-up event does not remain in the Windows message queue.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_APPS, false, false, false, false,
        step5_barrier_));
  }

  void Step5() {
    ASSERT_TRUE(MenuIsShowing(bb_view_->GetContextMenu()));

    // Send escape to close the context menu.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_ESCAPE, false, false, false,
        false, CreateEventTask(this, &BookmarkBarViewTest24::Step6)));
  }

  void Step6() {
    ASSERT_FALSE(MenuIsShowing(bb_view_->GetContextMenu()));
    ASSERT_TRUE(MenuIsShowing());

    // Send escape to close the main menu.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_ESCAPE, false, false, false,
        false, CreateEventTask(this, &BookmarkBarViewTest24::Done)));
  }

  base::RepeatingClosure step5_barrier_;
  BookmarkContextMenuNotificationObserver observer_;
};

VIEW_TEST(BookmarkBarViewTest24, ContextMenusKeyboardEscape)

#if BUILDFLAG(IS_WIN)
// Tests that pressing the key KEYCODE closes the menu.
template <ui::KeyboardCode KEYCODE>
class BookmarkBarViewTest25 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the first folder on the bookmark bar and press the
    // mouse.
    OpenMenuByClick(GetBookmarkButton(0),
                    CreateEventTask(this, &BookmarkBarViewTest25::Step2));
  }

 private:
  void Step2() {
    ASSERT_TRUE(MenuIsShowing());
    views::MenuItemView* child_menu =
        bb_view_->GetMenu()->GetSubmenu()->GetMenuItemAt(0);
    ASSERT_NE(nullptr, child_menu);
    // Move mouse over the first menu item to flush any initial spurious
    // WM_MOUSEMOVE events before sending KEYCODE.
    gfx::Point center = ui_test_utils::GetCenterInScreenCoordinates(child_menu);
    ASSERT_TRUE(ui_controls::SendMouseMoveNotifyWhenDone(
        center.x(), center.y(),
        CreateEventTask(this, &BookmarkBarViewTest25::Step3)));
  }

  void Step3() {
    // Send KEYCODE key event, which should close the menu.
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), KEYCODE, false, false, false, false,
        CreateEventTask(this, &BookmarkBarViewTest25::Step4)));
  }

  void Step4() {
    ASSERT_FALSE(MenuIsShowing());
    Done();
  }
};

// Tests that pressing F10 system key closes the menu.
using BookmarkBarViewTest25F10 = BookmarkBarViewTest25<ui::VKEY_F10>;
VIEW_TEST(BookmarkBarViewTest25F10, F10ClosesMenu)

// Tests that pressing Alt system key closes the menu.
using BookmarkBarViewTest25Alt = BookmarkBarViewTest25<ui::VKEY_MENU>;
VIEW_TEST(BookmarkBarViewTest25Alt, AltClosesMenu)

// Tests that WM_CANCELMODE closes the menu.
class BookmarkBarViewTest26 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    // Move the mouse to the first folder on the bookmark bar and press the
    // mouse.
    OpenMenuByClick(GetBookmarkButton(0),
                    CreateEventTask(this, &BookmarkBarViewTest26::Step2));
  }

 private:
  void Step2() {
    // Send WM_CANCELMODE, which should close the menu. The message is sent
    // synchronously, however, we post a task to make sure that the message is
    // processed completely before finishing the test.
    ::SendMessage(window()->GetNativeView()->GetHost()->GetAcceleratedWidget(),
                  WM_CANCELMODE, 0, 0);

    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&BookmarkBarViewTest26::Step3, base::Unretained(this)));
  }

  void Step3() {
    ASSERT_FALSE(MenuIsShowing());
    Done();
  }
};

VIEW_TEST(BookmarkBarViewTest26, CancelModeClosesMenu)
#endif

class BookmarkBarViewTest27 : public BookmarkBarViewEventTestBase {
 protected:
  void DoTestOnMessageLoop() override {
    views::LabelButton* button = GetBookmarkButton(0);
    ui_test_utils::MoveMouseToCenterAndClick(
        button, ui_controls::MIDDLE, ui_controls::DOWN | ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest27::Step2));
  }

 private:
  void Step2() {
    ASSERT_EQ(2u, wrapper_.urls().size());
    EXPECT_EQ(wrapper_.urls()[0],
              model_->bookmark_bar_node()->children()[0]->children()[0]->url());
    EXPECT_EQ(wrapper_.urls()[1],
              model_->bookmark_bar_node()->children()[0]->children()[2]->url());
    Done();
  }
};

VIEW_TEST(BookmarkBarViewTest27, MiddleClickOnFolderOpensAllBookmarks)

#endif  // BUILDFLAG(IS_MAC)

class BookmarkBarViewTest28 : public BookmarkBarViewEventTestBase {
 protected:
  static constexpr ui_controls::AcceleratorState kAccelatorState =
      BUILDFLAG(IS_MAC) ? ui_controls::kCommand : ui_controls::kControl;

  void DoTestOnMessageLoop() override {
    views::LabelButton* button = GetBookmarkButton(0);
    ui_test_utils::MoveMouseToCenterAndClick(
        button, ui_controls::LEFT, ui_controls::DOWN,
        CreateEventTask(this, &BookmarkBarViewTest28::Step2), kAccelatorState);
  }

 private:
  void Step2() {
    // On Windows, SendMouseEvents with DOWN pressed VK_CONTROL down and left it
    // pressed. Passing kNoAccelerator here ensures VK_CONTROL is not released
    // in the same ::SendInput batch as WM_LBUTTONUP before WM_LBUTTONUP is
    // processed. On other platforms, each SendMouseEvents call sets modifier
    // flags per event, so kAccelatorState must be passed on UP as well.
#if BUILDFLAG(IS_WIN)
    constexpr int kReleaseAccelerator = ui_controls::kNoAccelerator;
#else
    constexpr int kReleaseAccelerator = kAccelatorState;
#endif
    ASSERT_TRUE(ui_controls::SendMouseEventsNotifyWhenDone(
        ui_controls::LEFT, ui_controls::UP,
        CreateEventTask(this, &BookmarkBarViewTest28::Step3),
        kReleaseAccelerator));
  }

  void Step3() {
#if BUILDFLAG(IS_WIN)
    ASSERT_TRUE(ui_controls::SendKeyPressNotifyWhenDone(
        window()->GetNativeWindow(), ui::VKEY_CONTROL, false, false, false,
        false, CreateEventTask(this, &BookmarkBarViewTest28::Step4)));
  }

  void Step4() {
#endif
    ASSERT_EQ(2u, wrapper_.urls().size());
    EXPECT_EQ(wrapper_.urls()[0],
              model_->bookmark_bar_node()->children()[0]->children()[0]->url());
    EXPECT_EQ(wrapper_.urls()[1],
              model_->bookmark_bar_node()->children()[0]->children()[2]->url());
    Done();
  }
};

VIEW_TEST(BookmarkBarViewTest28, ClickWithModifierOnFolderOpensAllBookmarks)

// Tests drag and drop to an empty menu.
class BookmarkBarViewTest29 : public BookmarkBarViewDragTestBase {
 public:
  // BookmarkBarViewDragTestBase:
  void OnDropMenuShown() override {
    // The folder's menu should be open, showing an "(empty)" placeholder.
    views::MenuItemView* drop_menu = bb_view_->GetDropMenu();
    ASSERT_TRUE(MenuIsShowing(drop_menu));
    views::SubmenuView* drop_submenu = drop_menu->GetSubmenu();
    ASSERT_TRUE(drop_submenu->GetEnabled());
    ASSERT_FALSE(drop_submenu->children().empty());
    const views::View* target_view = drop_submenu->children().front();
    EXPECT_TRUE(views::IsViewClass<views::EmptyMenuMenuItem>(target_view));

    // Drag to the "(empty)" placeholder item, then release.
    //
    // Since the EmptyMenuMenuItem is disabled, we need to stop on the
    // containing submenu, not on the item itself.
    SetStopDraggingView(drop_submenu);
    const gfx::Point target =
        ui_test_utils::GetCenterInScreenCoordinates(target_view);
    GetDragTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(base::IgnoreResult(&ui_controls::SendMouseMove),
                       target.x(), target.y(), gfx::NativeWindow()));
  }

 protected:
  // BookmarkBarViewDragTestBase:
  const BookmarkNode* GetDroppedNode() const override {
    // Should be the first (and only) child of folder F2.
    const BookmarkNodeChildrenView bar_items =
        model_->bookmark_bar_node()->children();
    EXPECT_GE(bar_items.size(), 6u);
    if (bar_items.size() < 6) {
      return nullptr;
    }
    const BookmarkNodeChildrenView f2_items = bar_items[5]->children();
    EXPECT_FALSE(f2_items.empty());
    return f2_items.empty() ? nullptr : f2_items.front();
  }

  gfx::Point GetDragTargetInScreen() const override {
    // Drag over folder F2.
    return ui_test_utils::GetCenterInScreenCoordinates(GetBookmarkButton(5));
  }
};

// Fails on Mac. crbug.com/405061054
#if BUILDFLAG(IS_MAC)
#define MAYBE_DNDToEmptyMenu DISABLED_DNDToEmptyMenu
#else
#define MAYBE_DNDToEmptyMenu DNDToEmptyMenu
#endif
VIEW_TEST(BookmarkBarViewTest29, MAYBE_DNDToEmptyMenu)
