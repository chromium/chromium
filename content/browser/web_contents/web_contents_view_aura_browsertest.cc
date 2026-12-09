// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/web_contents/web_contents_view_aura.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/run_until.h"
#include "base/test/test_timeouts.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/input/render_widget_host_input_event_router.h"
#include "components/input/render_widget_targeter.h"
#include "content/browser/renderer_host/navigation_controller_impl.h"
#include "content/browser/renderer_host/navigation_entry_impl.h"
#include "content/browser/renderer_host/overscroll_controller.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_aura.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/web_contents/web_contents_view.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/overscroll_configuration.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_view_delegate.h"
#include "content/public/browser/web_drag_dest_delegate.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/popup_test_utils.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/common/input/synthetic_web_input_event_builders.h"
#include "ui/aura/client/window_types.h"
#include "ui/aura/env.h"
#include "ui/aura/env_observer.h"
#include "ui/aura/window.h"
#include "ui/aura/window_observer.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event_sink.h"
#include "ui/events/event_utils.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"

namespace content {

namespace {

// TODO(tdresser): Find a way to avoid sleeping like this. See crbug.com/405282
// for details.
void GiveItSomeTime() {
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(10));
  run_loop.Run();
}

// A test delegate used in drag and drop tests to simulate either good or bad
// deep scans of data.
class TestWebContentsViewDelegate : public WebContentsViewDelegate {
 public:
  explicit TestWebContentsViewDelegate(bool allow_drop)
      : allow_drop_(allow_drop) {}

  void OnPerformingDrop(const DropData& drop_data,
                        DropCompletionCallback callback) override {
    if (allow_drop_) {
      drop_callback_ = base::BindOnce(std::move(callback), drop_data);
    } else {
      drop_callback_ = base::BindOnce(std::move(callback), std::nullopt);
    }

    renderer_told_to_force_default_action_ =
        !drop_data.document_is_handling_drag;
  }

  void FinishOnPerformingDrop() {
    if (drop_callback_) {
      std::move(drop_callback_).Run();
    }
  }

  void DelayedFinishOnPerformingDrop() {
    ASSERT_TRUE(drop_callback_);
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, std::move(drop_callback_), TestTimeouts::tiny_timeout());
  }

  bool IsRendererToldToForceDefaultAction() {
    return renderer_told_to_force_default_action_;
  }

 private:
  bool allow_drop_;
  bool renderer_told_to_force_default_action_ = false;
  base::OnceClosure drop_callback_;
};

// Where ReentrantDestructionRenderWidgetHostViewAura runs the pending
// synchronous callback: from InitAsChild(), while the view is being shown
// (from EnsurePlatformVisibility(), since ShowWithVisibility() is final), or
// while InitAsChild() adds the view's window to its parent.
enum class ReentrantCallbackPoint {
  kInitAsChild,
  kShow,
  kAddChild,
};
ReentrantCallbackPoint g_reentrant_callback_point =
    ReentrantCallbackPoint::kInitAsChild;

// Synchronous callback invoked at `g_reentrant_callback_point` to simulate
// re-entrant destruction or teardown (see content/browser/SECURITY.md).
using ReentrantCallback = base::OnceCallback<void(RenderWidgetHostViewAura*)>;

// If set, the next view created runs this from `g_reentrant_callback_point`.
ReentrantCallback& PendingReentrantCallback() {
  static base::NoDestructor<ReentrantCallback> callback;
  return *callback;
}

ReentrantCallback CloseShellCallback(Shell* shell) {
  return base::BindOnce(
      [](Shell* shell, RenderWidgetHostViewAura*) { shell->Close(); }, shell);
}

// Synchronously initiates destruction of `view` while it is still pinned on the
// stack.
ReentrantCallback DestroyViewCallback() {
  return base::BindOnce(
      [](RenderWidgetHostViewAura* view) { view->DestroyOrDefer(); });
}

// Runs a closure once a window has been added to the observed window, at the
// end of aura::Window::AddChild().
class WindowAddedCallback : public aura::WindowObserver {
 public:
  WindowAddedCallback(aura::Window* window, base::OnceClosure callback)
      : callback_(std::move(callback)) {
    observation_.Observe(window);
  }

  // aura::WindowObserver:
  void OnWindowHierarchyChanged(const HierarchyChangeParams& params) override {
    if (params.new_parent == observation_.GetSource() && callback_) {
      std::move(callback_).Run();
    }
  }

 private:
  base::OnceClosure callback_;
  base::ScopedObservation<aura::Window, aura::WindowObserver> observation_{
      this};
};

// A view that invokes a synchronous callback while it is initialized or shown
// (as can happen via native window, focus, or input-method callbacks; see
// content/browser/SECURITY.md) to exercise re-entrant teardown paths.
class ReentrantDestructionRenderWidgetHostViewAura
    : public RenderWidgetHostViewAura {
 public:
  explicit ReentrantDestructionRenderWidgetHostViewAura(RenderWidgetHost* host)
      : RenderWidgetHostViewAura(host),
        // Only views created after the callback is set run it, so that existing
        // views, like the opener's, don't.
        armed_(!PendingReentrantCallback().is_null()) {}
  ~ReentrantDestructionRenderWidgetHostViewAura() override = default;

  void InitAsChild(gfx::NativeView parent_view) override {
    std::optional<WindowAddedCallback> window_added;
    if (parent_view) {
      window_added.emplace(
          parent_view,
          base::BindOnce(&ReentrantDestructionRenderWidgetHostViewAura::
                             MaybeRunReentrantCallback,
                         base::Unretained(this),
                         ReentrantCallbackPoint::kAddChild));
    }
    base::WeakPtr<RenderWidgetHostViewBase> weak_this = GetWeakPtr();
    RenderWidgetHostViewAura::InitAsChild(parent_view);
    window_added.reset();
    // InitAsChild() deletes this view if it was destroyed while its window was
    // added.
    if (!weak_this) {
      return;
    }
    MaybeRunReentrantCallback(ReentrantCallbackPoint::kInitAsChild);
  }

 protected:
  void EnsurePlatformVisibility(PageVisibilityState page_visibility) override {
    RenderWidgetHostViewAura::EnsurePlatformVisibility(page_visibility);
    MaybeRunReentrantCallback(ReentrantCallbackPoint::kShow);
  }

 private:
  void MaybeRunReentrantCallback(ReentrantCallbackPoint point) {
    if (!armed_ || point != g_reentrant_callback_point ||
        PendingReentrantCallback().is_null()) {
      return;
    }
    std::move(PendingReentrantCallback()).Run(this);
  }

  const bool armed_;
};

void InstallReentrantDestructionRenderWidgetHostViewCreateHook() {
  WebContentsViewAura::InstallCreateHookForTests(
      [](RenderWidgetHost* host) -> RenderWidgetHostViewAura* {
        return new ReentrantDestructionRenderWidgetHostViewAura(host);
      });
}

// Closes the next popup that is created, the way `parent_view` closes its popup
// when it loses focus, synchronously once the popup's window is added to a root
// window while RenderWidgetHostViewAura::InitAsPopup() initializes it.
class PopupClosingObserver : public aura::EnvObserver,
                             public aura::WindowObserver {
 public:
  explicit PopupClosingObserver(RenderWidgetHostViewAura* parent_view)
      : parent_view_(parent_view) {
    env_observation_.Observe(aura::Env::GetInstance());
  }

  bool closed_popup() const { return closed_popup_; }

  // aura::EnvObserver:
  void OnWindowInitialized(aura::Window* window) override {
    // The popup's window is the first menu window created. On desktop Aura, the
    // window it is added to is created later, in a root window of its own.
    if (window->GetType() == aura::client::WINDOW_TYPE_MENU) {
      env_observation_.Reset();
      popup_window_observation_.Observe(window);
    }
  }

  // aura::WindowObserver:
  void OnWindowAddedToRootWindow(aura::Window* window) override {
    popup_window_observation_.Reset();
    closed_popup_ = true;
    parent_view_->OnWindowFocused(/*gained_focus=*/nullptr,
                                  parent_view_->GetNativeView());
  }
  void OnWindowDestroying(aura::Window* window) override {
    popup_window_observation_.Reset();
  }

 private:
  const raw_ptr<RenderWidgetHostViewAura> parent_view_;
  bool closed_popup_ = false;
  base::ScopedObservation<aura::Env, aura::EnvObserver> env_observation_{this};
  base::ScopedObservation<aura::Window, aura::WindowObserver>
      popup_window_observation_{this};
};

}  // namespace

class WebContentsViewAuraReentrantDestructionTest : public ContentBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    IsolateAllSitesForTesting(command_line);
  }

  void SetUpInProcessBrowserTestFixture() override {
    InstallReentrantDestructionRenderWidgetHostViewCreateHook();
    ContentBrowserTest::SetUpInProcessBrowserTestFixture();
  }

  void SetUpOnMainThread() override {
    g_reentrant_callback_point = ReentrantCallbackPoint::kInitAsChild;
    PendingReentrantCallback().Reset();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  // Synchronously closes the opener at `point` while
  // WebContentsImpl::CreateNewWindow() creates the window it opens.
  void CloseOpenerWhileCreatingNewWindow(ReentrantCallbackPoint point) {
    Shell* opener = CreateBrowser();
    ASSERT_TRUE(NavigateToURL(
        opener, embedded_test_server()->GetURL("a.com", "/title1.html")));
    const size_t web_contents_count = GetAllWebContents().size();

    WebContentsDestroyedWatcher destroyed_watcher(opener->web_contents());
    g_reentrant_callback_point = point;
    PendingReentrantCallback() = CloseShellCallback(opener);
    // Without noopener, the new window's view is created and shown in
    // WebContentsImpl::CreateNewWindow().
    ExecuteScriptAsync(opener, "window.open('about:blank')");
    destroyed_watcher.Wait();

    // Only the opener's WebContents is gone; the new window's was destroyed
    // before it was opened.
    EXPECT_EQ(web_contents_count - 1, GetAllWebContents().size());
  }
};

// WebContentsViewAura::CreateViewForWidget() calls InitAsChild(), which may
// trigger synchronous re-entrant callbacks, and then keeps using the view and
// WebContentsViewAura. Closing the tab inside that callback destroys both, so
// this verifies that destroying the WebContents re-entrantly there fails a
// CHECK instead of using freed memory.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraReentrantDestructionTest,
                       WebContentsDestroyedDuringInitAsChild) {
  Shell* tab = CreateBrowser();

  // The embedded b.com subframe gives this tab a live RenderViewHost for b.com
  // that has no view yet. A same-BrowsingInstance main-frame navigation to
  // b.com reuses it and creates its view during the navigation, rather than
  // when a new RenderViewHost is created.
  const GURL initial_url = embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)");
  ASSERT_TRUE(NavigateToURL(tab, initial_url));

  // Stay in the same BrowsingInstance so the navigation reuses that
  // RenderViewHost.
  static_cast<WebContentsImpl*>(tab->web_contents())
      ->GetPrimaryMainFrame()
      ->DisableProactiveBrowsingInstanceSwapForTesting();

  const GURL target_url =
      embedded_test_server()->GetURL("b.com", "/title1.html");

  // Destroying the WebContents while its view is being created is not
  // supported, so it must fail a CHECK rather than touch freed memory.
  EXPECT_CHECK_DEATH_WITH(
      {
        PendingReentrantCallback() = CloseShellCallback(tab);
        // Not NavigateToURL(), which would use the Shell after it is
        // destroyed.
        tab->web_contents()->GetController().LoadURLWithParams(
            NavigationController::LoadURLParams(target_url));
      },
      "prevent_destruction_");
}

// WebContentsImpl::CreateNewWindow() creates the new window's view via
// InitAsChild() and then keeps using the opener. If the opener is closed
// synchronously during InitAsChild(), the window must not be created, and the
// opener must not be used after it is destroyed.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraReentrantDestructionTest,
                       OpenerDestroyedDuringNewWindowInitAsChild) {
  CloseOpenerWhileCreatingNewWindow(ReentrantCallbackPoint::kInitAsChild);
}

// Same, but with the opener closed synchronously while CreateNewWindow() shows
// the new window's view.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraReentrantDestructionTest,
                       OpenerDestroyedDuringNewWindowShow) {
  CloseOpenerWhileCreatingNewWindow(ReentrantCallbackPoint::kShow);
}

// Same, but with only the opener frame removed synchronously during
// InitAsChild(). The opener's WebContents is still used afterwards, but the
// opener frame must not be.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraReentrantDestructionTest,
                       OpenerFrameRemovedDuringNewWindowInitAsChild) {
  Shell* tab = CreateBrowser();
  ASSERT_TRUE(
      NavigateToURL(tab, embedded_test_server()->GetURL(
                             "a.com", "/cross_site_iframe_factory.html?a(b)")));
  RenderFrameHost* main_frame = tab->web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* opener_frame = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(opener_frame);
  ASSERT_NE(main_frame->GetProcess(), opener_frame->GetProcess());
  const size_t web_contents_count = GetAllWebContents().size();

  RenderFrameDeletedObserver opener_frame_deleted(opener_frame);
  PendingReentrantCallback() = base::BindLambdaForTesting(
      [main_frame, opener_frame](RenderWidgetHostViewAura*) {
        static_cast<RenderFrameHostImpl*>(main_frame)
            ->RemoveChild(static_cast<RenderFrameHostImpl*>(opener_frame)
                              ->frame_tree_node());
      });
  ExecuteScriptAsync(opener_frame, "window.open('about:blank')");
  ASSERT_TRUE(opener_frame_deleted.WaitUntilDeleted());

  // The new window's WebContents was destroyed before it was opened.
  EXPECT_EQ(web_contents_count, GetAllWebContents().size());
  EXPECT_TRUE(main_frame->IsRenderFrameLive());
}

// The new window's view itself may also be destroyed synchronously while
// CreateNewWindow() creates it, e.g. via native window callbacks while
// InitAsChild() adds its window to its parent.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraReentrantDestructionTest,
                       NewWindowViewDestroyedWhileAddedToParent) {
  Shell* opener = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(
      opener, embedded_test_server()->GetURL("a.com", "/title1.html")));
  const size_t web_contents_count = GetAllWebContents().size();

  g_reentrant_callback_point = ReentrantCallbackPoint::kAddChild;
  PendingReentrantCallback() = DestroyViewCallback();
  // window.open() returns null when the window isn't created.
  EXPECT_EQ(true, EvalJs(opener, "window.open('about:blank') === null"));
  // The new window's WebContents was destroyed before it was opened.
  EXPECT_EQ(web_contents_count, GetAllWebContents().size());
}

// A popup may be closed synchronously while ShowCreatedWidget() initializes it,
// e.g. because its parent loses focus, which deletes its RenderWidgetHost.
// Neither may be used after that.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraReentrantDestructionTest,
                       PopupClosedWhileParented) {
  ASSERT_TRUE(NavigateToURL(
      shell(), GURL("data:text/html,<select id='s'><option>a</option>"
                    "<option>b</option></select>")));
  WebContents* web_contents = shell()->web_contents();
  RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  PopupClosingObserver popup_closer(static_cast<RenderWidgetHostViewAura*>(
      web_contents->GetRenderWidgetHostView()));

  ShowPopupWidgetWaiter popup_waiter(web_contents, main_frame);
  ASSERT_TRUE(ExecJs(main_frame, "document.getElementById('s').showPicker();"));
  popup_waiter.Wait();

  EXPECT_TRUE(popup_closer.closed_popup());
  EXPECT_FALSE(
      RenderWidgetHost::FromID(main_frame->GetProcess()->GetDeprecatedID(),
                               popup_waiter.last_routing_id()));
}

class WebContentsViewAuraTest : public ContentBrowserTest {
 public:
  WebContentsViewAuraTest() = default;

  WebContentsViewAuraTest(const WebContentsViewAuraTest&) = delete;
  WebContentsViewAuraTest& operator=(const WebContentsViewAuraTest&) = delete;

  // Starts the test server and navigates to the given url. Sets a large enough
  // size to the root window.  Returns after the navigation to the url is
  // complete.
  void StartTestWithPage(const std::string& url) {
    ASSERT_TRUE(embedded_test_server()->Start());
    GURL test_url;
    if (url == "about:blank") {
      test_url = GURL(url);
    } else {
      test_url = GURL(embedded_test_server()->GetURL(url));
    }
    EXPECT_TRUE(NavigateToURL(shell(), test_url));

    frame_observer_ = std::make_unique<RenderFrameSubmissionObserver>(
        shell()->web_contents());
  }

  void SetUpOnMainThread() override {
    // Setup the server to allow serving separate sites, so we can perform
    // cross-process navigation.
    host_resolver()->AddRule("*", "127.0.0.1");
  }

  void SetUpCommandLine(base::CommandLine* cmd) override {
    cmd->AppendSwitchASCII(switches::kTouchEventFeatureDetection,
                           switches::kTouchEventFeatureDetectionEnabled);
  }

  WebContentsImpl* GetWebContentsImpl() {
    return static_cast<WebContentsImpl*>(shell()->web_contents());
  }

  WebContentsViewAura* GetWebContentsViewAura() {
    WebContentsImpl* contents = GetWebContentsImpl();
    return static_cast<WebContentsViewAura*>(contents->GetView());
  }

  TestWebContentsViewDelegate* PrepareWebContentsViewForDropTest(
      bool delegate_allows_drop) {
    WebContentsViewAura* view = GetWebContentsViewAura();

    drag_dest_delegate_.Reset();
    view->SetDragDestDelegateForTesting(&drag_dest_delegate_);
    view->drag_in_progress_ = true;

    auto delegate = std::make_unique<TestWebContentsViewDelegate>(
        /*allow_drop=*/delegate_allows_drop);
    TestWebContentsViewDelegate* delegate_ptr = delegate.get();
    view->SetDelegateForTesting(std::move(delegate));
    view->RegisterDropCallbackForTesting(base::BindOnce(
        &WebContentsViewAuraTest::OnDropComplete, base::Unretained(this)));

    return delegate_ptr;
  }

  void SimulateDragEnterAndDrop(bool document_is_handling_drag) {
    WebContentsViewAura* view = GetWebContentsViewAura();
    std::unique_ptr<ui::OSExchangeData> data =
        std::make_unique<ui::OSExchangeData>();
    gfx::PointF point = {10, 10};
    ui::DropTargetEvent event(*data.get(), point, point,
                              ui::DragDropTypes::DRAG_COPY);
    view->OnDragEntered(event);
    view->UpdateDragOperation(
        ui::mojom::DragOperation::kCopy, document_is_handling_drag,
        GetWebContentsImpl()->GetPrimaryMainFrame()->GetRenderWidgetHost());
    EXPECT_TRUE(drag_dest_delegate_.GetDragInitializeCalled());
    auto drop_cb = view->GetDropCallback(event);
    ASSERT_TRUE(drop_cb);
    ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
    std::move(drop_cb).Run(std::move(data), output_drag_op,
                           /*drag_image_layer_owner=*/nullptr);
  }

  void OnDropComplete(RenderWidgetHostImpl* target_rwh,
                      const DropData& drop_data,
                      const gfx::PointF& client_pt,
                      const gfx::PointF& screen_pt,
                      int key_modifiers,
                      bool drop_allowed) {
    // Cache the data for verification.
    drop_target_widget_ = target_rwh;
    std::move(async_drop_closure_).Run();
  }

  RenderWidgetHostImpl* PerformDropAtPoint(const gfx::PointF& point) {
    WebContentsViewAura* view = GetWebContentsViewAura();
    view->SetDragDestDelegateForTesting(&drag_dest_delegate_);
    drop_target_widget_ = nullptr;
    drag_dest_delegate_.Reset();
    auto data = std::make_unique<ui::OSExchangeData>();
    view->RegisterDropCallbackForTesting(base::BindOnce(
        &WebContentsViewAuraTest::OnDropComplete, base::Unretained(this)));
    base::RunLoop run_loop;
    async_drop_closure_ = run_loop.QuitClosure();

    ui::DropTargetEvent event(*data, point, point,
                              ui::DragDropTypes::DRAG_COPY);
    view->OnDragEntered(event);
    EXPECT_TRUE(drag_dest_delegate_.GetDragInitializeCalled());
    auto drop_cb = view->GetDropCallback(event);
    if (!drop_cb) {
      async_drop_closure_.Reset();
      return nullptr;
    }
    ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
    std::move(drop_cb).Run(std::move(data), output_drag_op,
                           /*drag_image_layer_owner=*/nullptr);
    run_loop.Run();
    return drop_target_widget_;
  }

  void EndDrag() {
    ASSERT_FALSE(async_drop_closure_);
    ASSERT_TRUE(async_end_drag_closure_);
    std::move(async_end_drag_closure_).Run();
  }

  void TestOverscrollNavigation(bool touch_handler) {
    ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/overscroll_navigation.html"));
    WebContentsImpl* web_contents = GetWebContentsImpl();
    NavigationController& controller = web_contents->GetController();
    RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

    EXPECT_FALSE(controller.CanGoBack());
    EXPECT_FALSE(controller.CanGoForward());
    EXPECT_EQ(0, EvalJs(main_frame, "get_current()"));

    if (touch_handler) {
      ASSERT_TRUE(content::ExecJs(main_frame, "install_touch_handler()"));
    }

    ASSERT_TRUE(content::ExecJs(main_frame, "navigate_next()"));
    ASSERT_TRUE(content::ExecJs(main_frame, "navigate_next()"));
    EXPECT_EQ(2, EvalJs(main_frame, "get_current()"));
    EXPECT_TRUE(controller.CanGoBack());
    EXPECT_FALSE(controller.CanGoForward());

    aura::Window* content = web_contents->GetContentNativeView();
    gfx::Rect bounds = content->GetBoundsInRootWindow();
    ui::test::EventGenerator generator(content->GetRootWindow(), content);
    const int kScrollDurationMs = 20;
    const int kScrollSteps = 10;

    {
      // Do a swipe-right now. That should navigate backwards.
      std::u16string expected_title = u"Title: #1";
      content::TitleWatcher title_watcher(web_contents, expected_title);
      generator.GestureScrollSequence(
          gfx::Point(bounds.x() + 2, bounds.y() + 10),
          gfx::Point(bounds.right() - 10, bounds.y() + 10),
          base::Milliseconds(kScrollDurationMs), kScrollSteps);
      std::u16string actual_title = title_watcher.WaitAndGetTitle();
      EXPECT_EQ(expected_title, actual_title);
      EXPECT_EQ(1, EvalJs(main_frame, "get_current()"));
      EXPECT_TRUE(controller.CanGoBack());
      EXPECT_TRUE(controller.CanGoForward());
    }

    {
      // Do a fling-right now. That should navigate backwards.
      std::u16string expected_title = u"Title:";
      content::TitleWatcher title_watcher(web_contents, expected_title);
      generator.GestureScrollSequence(
          gfx::Point(bounds.x() + 2, bounds.y() + 10),
          gfx::Point(bounds.right() - 10, bounds.y() + 10),
          base::Milliseconds(kScrollDurationMs), kScrollSteps);
      std::u16string actual_title = title_watcher.WaitAndGetTitle();
      EXPECT_EQ(expected_title, actual_title);
      EXPECT_EQ(0, EvalJs(main_frame, "get_current()"));
      EXPECT_FALSE(controller.CanGoBack());
      EXPECT_TRUE(controller.CanGoForward());
    }

    {
      // Do a swipe-left now. That should navigate forward.
      std::u16string expected_title = u"Title: #1";
      content::TitleWatcher title_watcher(web_contents, expected_title);
      generator.GestureScrollSequence(
          gfx::Point(bounds.right() - 10, bounds.y() + 10),
          gfx::Point(bounds.x() + 2, bounds.y() + 10),
          base::Milliseconds(kScrollDurationMs), kScrollSteps);
      std::u16string actual_title = title_watcher.WaitAndGetTitle();
      EXPECT_EQ(expected_title, actual_title);
      EXPECT_EQ(1, EvalJs(main_frame, "get_current()"));
      EXPECT_TRUE(controller.CanGoBack());
      EXPECT_TRUE(controller.CanGoForward());
    }
  }

  int GetCurrentIndex() {
    WebContentsImpl* web_contents = GetWebContentsImpl();
    RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
    return EvalJs(main_frame, "get_current()").ExtractInt();
  }

  RenderViewHost* GetRenderViewHost() const {
    RenderViewHost* const rvh =
        shell()->web_contents()->GetPrimaryMainFrame()->GetRenderViewHost();
    CHECK(rvh);
    return rvh;
  }

  RenderWidgetHostImpl* GetRenderWidgetHost() const {
    RenderWidgetHostImpl* const rwh =
        RenderWidgetHostImpl::From(shell()
                                       ->web_contents()
                                       ->GetRenderWidgetHostView()
                                       ->GetRenderWidgetHost());
    CHECK(rwh);
    return rwh;
  }

  RenderWidgetHostViewBase* GetRenderWidgetHostView() const {
    return static_cast<RenderWidgetHostViewBase*>(
        GetRenderViewHost()->GetWidget()->GetView());
  }

  void WaitAFrame() {
    while (!GetRenderWidgetHost()->RequestRepaintOnNewSurface()) {
      GiveItSomeTime();
    }
    frame_observer_->WaitForAnyFrameSubmission();
  }

  void StopObserveringFrames() { frame_observer_.reset(); }

 protected:
  class MockWebDragDestDelegate : public WebDragDestDelegate {
   public:
    void DragInitialize(WebContents* contents) override {
      drag_initialize_called_ = true;
    }
    void OnDragOver() override {}
    void OnDragEnter() override {}
    void OnDrop() override { ++on_drop_called_count_; }
    void OnDragLeave() override { on_drag_leave_called_ = true; }
    void OnReceiveDragData(const ui::OSExchangeData& data) override {}

    void Reset() { drag_initialize_called_ = false; }
    bool GetDragInitializeCalled() { return drag_initialize_called_; }
    int GetOnDropCalledCount() { return on_drop_called_count_; }
    bool GetOnDragLeaveCalled() { return on_drag_leave_called_; }

   private:
    bool drag_initialize_called_ = false;
    int on_drop_called_count_ = 0;
    bool on_drag_leave_called_ = false;
  };

  // ContentBrowserTest:
  void PostRunTestOnMainThread() override {
    // Delete this before the WebContents is destroyed.
    StopObserveringFrames();
    ContentBrowserTest::PostRunTestOnMainThread();
  }

  raw_ptr<RenderWidgetHostImpl, DanglingUntriaged> drop_target_widget_;

  // A closure indicating that async drop operation has completed.
  base::OnceClosure async_drop_closure_;

  base::OnceClosure async_end_drag_closure_;

  MockWebDragDestDelegate drag_dest_delegate_;

 private:
  std::unique_ptr<RenderFrameSubmissionObserver> frame_observer_;
};

// Flaky on Windows: http://crbug.com/305722
// The test frequently times out on Linux, too. See crbug.com/440043.
// For Fuchsia, see https://crbug.com/1318245.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_FUCHSIA)
#define MAYBE_OverscrollNavigation DISABLED_OverscrollNavigation
#else
#define MAYBE_OverscrollNavigation OverscrollNavigation
#endif

IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest, MAYBE_OverscrollNavigation) {
  TestOverscrollNavigation(false);
}

// Flaky on Windows (might be related to the above test):
// http://crbug.com/305722
// On Linux, the test frequently times out. (See crbug.com/440043).
// For Fuchsia, see https://crbug.com/1318245.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_FUCHSIA)
#define MAYBE_OverscrollNavigationWithTouchHandler \
  DISABLED_OverscrollNavigationWithTouchHandler
#else
#define MAYBE_OverscrollNavigationWithTouchHandler \
  OverscrollNavigationWithTouchHandler
#endif
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       MAYBE_OverscrollNavigationWithTouchHandler) {
  TestOverscrollNavigation(true);
}

namespace {
// This fails the test if it sees any mouse move events.
class SpuriousMouseMoveEventObserver
    : public RenderWidgetHost::InputEventObserver {
 public:
  explicit SpuriousMouseMoveEventObserver(RenderWidgetHost* host)
      : host_(host) {
    host_->AddInputEventObserver(this);
  }

  SpuriousMouseMoveEventObserver(const SpuriousMouseMoveEventObserver&) =
      delete;
  SpuriousMouseMoveEventObserver& operator=(
      const SpuriousMouseMoveEventObserver&) = delete;

  ~SpuriousMouseMoveEventObserver() override {
    host_->RemoveInputEventObserver(this);
  }

  void OnInputEvent(const RenderWidgetHost& widget,
                    const blink::WebInputEvent& event,
                    InputEventSource source) override {
    EXPECT_NE(blink::WebInputEvent::Type::kMouseMove, event.GetType())
        << "Unexpected mouse move event.";
  }

 private:
  raw_ptr<RenderWidgetHost> host_;
};
}  // namespace

// Start an overscroll gesture and then check if the gesture is interrupted by
// a spurious mouse event. Overscrolling may trigger mouse-move events, but
// these should all be marked as synthesized and get dropped while the
// overscroll gesture is in progress.
// See crbug.com/731914
// Disabled due to flakiness: https://crbug.com/807107.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       DISABLED_OverscrollNotInterruptedBySpuriousMouseEvents) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/overscroll_navigation.html"));
  WebContentsImpl* web_contents = GetWebContentsImpl();
  NavigationController& controller = web_contents->GetController();
  RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  EXPECT_FALSE(controller.CanGoBack());
  EXPECT_FALSE(controller.CanGoForward());
  EXPECT_EQ(0, EvalJs(main_frame, "get_current()"));

  ASSERT_TRUE(content::ExecJs(main_frame, "navigate_next()"));
  EXPECT_EQ(1, EvalJs(main_frame, "get_current()"));
  EXPECT_TRUE(controller.CanGoBack());
  EXPECT_FALSE(controller.CanGoForward());

  // We start an overscroll gesture, but pause mid-gesture.

  // Fail the test if the following gesture produces mouse-moves that don't get
  // dropped.
  SpuriousMouseMoveEventObserver mouse_observer(GetRenderWidgetHost());

  blink::WebGestureEvent gesture_scroll_begin(
      blink::WebGestureEvent::Type::kGestureScrollBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  gesture_scroll_begin.data.scroll_begin.delta_hint_units =
      ui::ScrollGranularity::kScrollByPrecisePixel;
  gesture_scroll_begin.data.scroll_begin.delta_x_hint = 0.f;
  gesture_scroll_begin.data.scroll_begin.delta_y_hint = 0.f;
  GetRenderWidgetHost()->ForwardGestureEvent(gesture_scroll_begin);

  blink::WebGestureEvent gesture_scroll_update(
      blink::WebGestureEvent::Type::kGestureScrollUpdate,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  gesture_scroll_update.data.scroll_update.delta_units =
      ui::ScrollGranularity::kScrollByPrecisePixel;
  gesture_scroll_update.data.scroll_update.delta_y = 0.f;
  float start_threshold = OverscrollConfig::kStartTouchscreenThresholdDips;
  gesture_scroll_update.data.scroll_update.delta_x = start_threshold + 1;
  GetRenderWidgetHost()->ForwardGestureEvent(gesture_scroll_update);

  // Wait for the overscroll gesture to start and then allow some time for the
  // spurious mouse event. Since we're testing that an event does not happen,
  // we just have a timeout. This could potentially result in the event
  // happening after the timeout, which would cause the test to succeed
  // incorrectly. That said, the event we're worried about happens almost
  // instantly after the start of the overscroll gesture.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), TestTimeouts::tiny_timeout());
  run_loop.Run();

  // Check that the overscroll gesture was not reset.
  OverscrollController* overscroll_controller =
      static_cast<RenderWidgetHostViewAura*>(GetRenderWidgetHostView())
          ->overscroll_controller();
  EXPECT_NE(OVERSCROLL_NONE, overscroll_controller->overscroll_mode());
}

// Disabled because the test always fails the first time it runs on the Win Aura
// bots, and usually but not always passes second-try (See crbug.com/179532).
// Flaky on CrOS, Linux, and Fuchsia as well: https://crbug.com/856079
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_FUCHSIA)
#define MAYBE_QuickOverscrollDirectionChange \
  DISABLED_QuickOverscrollDirectionChange
#else
#define MAYBE_QuickOverscrollDirectionChange QuickOverscrollDirectionChange
#endif
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       MAYBE_QuickOverscrollDirectionChange) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/overscroll_navigation.html"));
  WebContentsImpl* web_contents = GetWebContentsImpl();
  RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  // This test triggers a large number of animations. Speed them up to ensure
  // the test completes within its time limit.
  gfx::ScopedAnimationDurationScaleMode fast_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::FAST_DURATION);

  // Make sure the page has both back/forward history.
  ASSERT_TRUE(content::ExecJs(main_frame, "navigate_next()"));
  EXPECT_EQ(1, GetCurrentIndex());
  ASSERT_TRUE(content::ExecJs(main_frame, "navigate_next()"));
  EXPECT_EQ(2, GetCurrentIndex());
  web_contents->GetController().GoToOffset(-1);
  EXPECT_EQ(1, GetCurrentIndex());

  aura::Window* content = web_contents->GetContentNativeView();
  ui::EventSink* sink = content->GetHost()->GetEventSink();
  gfx::Rect bounds = content->GetBoundsInRootWindow();

  // Spurious mouse moves interfere with the overscroll gesture which causes
  // this test to fail. This observer will let us know if this is happening.
  SpuriousMouseMoveEventObserver mouse_observer(GetRenderWidgetHost());

  // TODO(crbug.com/40838320): Use a mock timer to generate timestamps for
  // events. This would need injecting the mock timer into
  // `cc::CompositorFrameReportingController`.
  ui::TouchEvent press(
      ui::EventType::kTouchPressed,
      gfx::Point(bounds.x() + bounds.width() / 2, bounds.y() + 5),
      ui::EventTimeForNow(),
      ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  ui::EventDispatchDetails details = sink->OnEventFromSource(&press);
  ASSERT_FALSE(details.dispatcher_destroyed);
  EXPECT_EQ(1, GetCurrentIndex());

  ui::TouchEvent move1(ui::EventType::kTouchMoved,
                       gfx::Point(bounds.right() - 10, bounds.y() + 5),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  details = sink->OnEventFromSource(&move1);
  ASSERT_FALSE(details.dispatcher_destroyed);
  EXPECT_EQ(1, GetCurrentIndex());

  // Swipe back from the right edge, back to the left edge, back to the right
  // edge.

  for (int x = bounds.right() - 10; x >= bounds.x() + 10; x -= 10) {
    ui::TouchEvent inc(ui::EventType::kTouchMoved,
                       gfx::Point(x, bounds.y() + 5), ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
    details = sink->OnEventFromSource(&inc);
    ASSERT_FALSE(details.dispatcher_destroyed);
    EXPECT_EQ(1, GetCurrentIndex());
  }

  for (int x = bounds.x() + 10; x <= bounds.width() - 10; x += 10) {
    ui::TouchEvent inc(ui::EventType::kTouchMoved,
                       gfx::Point(x, bounds.y() + 5), ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
    details = sink->OnEventFromSource(&inc);
    ASSERT_FALSE(details.dispatcher_destroyed);
    EXPECT_EQ(1, GetCurrentIndex());
  }

  for (int x = bounds.width() - 10; x >= bounds.x() + 10; x -= 10) {
    ui::TouchEvent inc(ui::EventType::kTouchMoved,
                       gfx::Point(x, bounds.y() + 5), ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
    details = sink->OnEventFromSource(&inc);
    ASSERT_FALSE(details.dispatcher_destroyed);
    EXPECT_EQ(1, GetCurrentIndex());
  }

  // Do not end the overscroll sequence.
}

// TODO(sadrul): This test is disabled because it reparents in a way the
//               FocusController does not support. This code would crash in
//               a production build. It only passed prior to this revision
//               because testing used the old FocusManager which did some
//               different (osbolete) processing. TODO(sadrul) to figure out
//               how this test should work that mimics production code a bit
//               better.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       DISABLED_ContentWindowReparent) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/overscroll_navigation.html"));

  std::unique_ptr<aura::Window> window(new aura::Window(nullptr));
  window->Init(ui::LAYER_NOT_DRAWN);

  WebContentsImpl* web_contents = GetWebContentsImpl();
  ASSERT_TRUE(
      content::ExecJs(web_contents->GetPrimaryMainFrame(), "navigate_next()"));
  EXPECT_EQ(1, GetCurrentIndex());

  aura::Window* content = web_contents->GetContentNativeView();
  gfx::Rect bounds = content->GetBoundsInRootWindow();
  ui::test::EventGenerator generator(content->GetRootWindow(), content);
  generator.GestureScrollSequence(
      gfx::Point(bounds.x() + 2, bounds.y() + 10),
      gfx::Point(bounds.right() - 10, bounds.y() + 10), base::Milliseconds(20),
      1);

  window->AddChild(shell()->web_contents()->GetContentNativeView());
}

IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest, DragDropOnOopif) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(
      "a.com", "/overlapping_cross_site_iframe.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));

  WebContentsImpl* contents = GetWebContentsImpl();
  WebContentsViewAura* view = GetWebContentsViewAura();

  view->SetDragDestDelegateForTesting(&drag_dest_delegate_);

  // Drop on the root frame.
  {
    drag_dest_delegate_.Reset();
    std::unique_ptr<ui::OSExchangeData> data =
        std::make_unique<ui::OSExchangeData>();
    view->RegisterDropCallbackForTesting(base::BindOnce(
        &WebContentsViewAuraTest::OnDropComplete, base::Unretained(this)));
    base::RunLoop run_loop;
    async_drop_closure_ = run_loop.QuitClosure();

    gfx::PointF point = {10, 10};
    ui::DropTargetEvent event(*data.get(), point, point,
                              ui::DragDropTypes::DRAG_COPY);
    view->OnDragEntered(event);
    EXPECT_TRUE(drag_dest_delegate_.GetDragInitializeCalled());
    auto drop_cb = view->GetDropCallback(event);
    ASSERT_TRUE(drop_cb);
    ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
    std::move(drop_cb).Run(std::move(data), output_drag_op,
                           /*drag_image_layer_owner=*/nullptr);

    run_loop.Run();

    EXPECT_EQ(drop_target_widget_,
              RenderWidgetHostImpl::From(contents->GetPrimaryFrameTree()
                                             .root()
                                             ->current_frame_host()
                                             ->GetRenderWidgetHost()));
  }
  // Drop on the element in the root frame overlapping the embedded OOPIF.
  {
    drag_dest_delegate_.Reset();
    std::unique_ptr<ui::OSExchangeData> data =
        std::make_unique<ui::OSExchangeData>();
    view->RegisterDropCallbackForTesting(base::BindOnce(
        &WebContentsViewAuraTest::OnDropComplete, base::Unretained(this)));
    base::RunLoop run_loop;
    async_drop_closure_ = run_loop.QuitClosure();

    float left =
        EvalJs(contents,
               "document.getElementById('target').getBoundingClientRect().left")
            .ExtractInt();
    float top =
        EvalJs(contents,
               "document.getElementById('target').getBoundingClientRect().top")
            .ExtractInt();
    gfx::PointF point = {left + 5, top + 5};
    ui::DropTargetEvent event(*data.get(), point, point,
                              ui::DragDropTypes::DRAG_COPY);
    view->OnDragEntered(event);
    EXPECT_TRUE(drag_dest_delegate_.GetDragInitializeCalled());
    auto drop_cb = view->GetDropCallback(event);
    ASSERT_TRUE(drop_cb);
    ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
    std::move(drop_cb).Run(std::move(data), output_drag_op,
                           /*drag_image_layer_owner=*/nullptr);

    run_loop.Run();

    EXPECT_EQ(drop_target_widget_,
              RenderWidgetHostImpl::From(contents->GetPrimaryFrameTree()
                                             .root()
                                             ->current_frame_host()
                                             ->GetRenderWidgetHost()));
  }
}

// Regression test for crbug.com/586382052: neither unsolicited autoscroll IPCs
// from a cross-site OOPIF nor a legitimate active OOPIF autoscroll may redirect
// an OS drag-and-drop aimed at an overlapping embedder element to the OOPIF.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       DragDropOnOverlappingElementDuringOopifAutoscroll) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL(
      "a.com", "/overlapping_cross_site_iframe.html");
  ASSERT_TRUE(NavigateToURL(shell(), url));

  WebContentsImpl* contents = GetWebContentsImpl();
  RenderFrameHostImpl* root_rfh = contents->GetPrimaryMainFrame();
  RenderFrameHostImpl* child_rfh =
      static_cast<RenderFrameHostImpl*>(ChildFrameAt(root_rfh, 0));
  ASSERT_TRUE(child_rfh);
  ASSERT_TRUE(child_rfh->IsCrossProcessSubframe());
  WaitForHitTestData(child_rfh);

  RenderWidgetHostImpl* root_rwh = root_rfh->GetRenderWidgetHost();
  RenderWidgetHostImpl* child_rwh = child_rfh->GetRenderWidgetHost();
  ASSERT_NE(root_rwh, child_rwh);
  blink::mojom::FrameWidgetHost* root_frame_widget_host = root_rwh;
  blink::mojom::FrameWidgetHost* child_frame_widget_host = child_rwh;
  input::RenderWidgetTargeter* targeter =
      contents->GetInputEventRouter()->GetRenderWidgetTargeterForTests();

  const float overlap_left =
      EvalJs(contents,
             "document.getElementById('target').getBoundingClientRect().left")
          .ExtractInt();
  const float overlap_top =
      EvalJs(contents,
             "document.getElementById('target').getBoundingClientRect().top")
          .ExtractInt();
  const gfx::PointF overlap_point(overlap_left + 5, overlap_top + 5);

  const float uncovered_x =
      EvalJs(contents,
             "document.getElementById('iframe').getBoundingClientRect().right "
             "- 20")
          .ExtractInt();
  const float uncovered_y =
      EvalJs(contents,
             "document.getElementById('iframe').getBoundingClientRect().bottom "
             "- 20")
          .ExtractInt();
  const gfx::PointF uncovered_child_point(uncovered_x, uncovered_y);

  // Confirm hit-test data for the child frame is active on its uncovered area.
  ASSERT_EQ(child_rwh, PerformDropAtPoint(uncovered_child_point));

  // 1. Unsolicited AutoscrollEnd + AutoscrollStart from the cross-site child
  // widget without a middle click must not arm the autoscroll latch or
  // redirect a drop on the overlapping root element.
  child_frame_widget_host->AutoscrollEnd();
  child_frame_widget_host->AutoscrollStart(gfx::PointF(1, 1));
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_EQ(root_rwh, PerformDropAtPoint(overlap_point));

  // 2. Even while middle-click autoscroll is legitimately active on the child
  // frame, dropping on the overlapping root element must still query the root
  // renderer (`kHitTestAsk`) and deliver the drop to `root_rwh`, while
  // dropping on the uncovered region of the child frame still resolves to
  // `child_rwh`.
  blink::WebMouseEvent middle_down =
      blink::SyntheticWebMouseEventBuilder::Build(
          blink::WebInputEvent::Type::kMouseDown, uncovered_child_point.x(),
          uncovered_child_point.y(), blink::WebInputEvent::kNoModifiers);
  middle_down.button = blink::WebMouseEvent::Button::kMiddle;
  middle_down.SetTimeStamp(ui::EventTimeForNow());
  contents->GetInputEventRouter()->RouteMouseEvent(
      root_rwh->GetView(), &middle_down, ui::LatencyInfo());
  blink::WebMouseEvent middle_up = blink::SyntheticWebMouseEventBuilder::Build(
      blink::WebInputEvent::Type::kMouseUp, uncovered_child_point.x(),
      uncovered_child_point.y(), blink::WebInputEvent::kNoModifiers);
  middle_up.button = blink::WebMouseEvent::Button::kMiddle;
  middle_up.SetTimeStamp(ui::EventTimeForNow());
  contents->GetInputEventRouter()->RouteMouseEvent(
      root_rwh->GetView(), &middle_up, ui::LatencyInfo());
  child_frame_widget_host->AutoscrollStart(gfx::PointF(10, 10));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return targeter->is_auto_scroll_in_progress(); }));

  EXPECT_EQ(root_rwh, PerformDropAtPoint(overlap_point));
  EXPECT_EQ(child_rwh, PerformDropAtPoint(uncovered_child_point));

  // 3. Non-owning root widget cannot clear the child's active autoscroll latch,
  // while the owning child widget can.
  root_frame_widget_host->AutoscrollEnd();
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());

  child_frame_widget_host->AutoscrollEnd();
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  drop_target_widget_ = nullptr;
}

// When the user drops data onto a web page that does not handle drops and the
// web view delegate allows it, the renderer sees this as a "drop" and not a
// "drag leave".
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       Drop_NoDropZone_DelegateAllows) {
  StartTestWithPage("/simple_page.html");
  WebContentsViewAura* view = GetWebContentsViewAura();

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  TestWebContentsViewDelegate* delegate =
      PrepareWebContentsViewForDropTest(/*delegate_allows_drop=*/true);
  SimulateDragEnterAndDrop(/*document_is_handling_drag=*/false);
  delegate->FinishOnPerformingDrop();

  run_loop.Run();

  ASSERT_FALSE(view->drag_in_progress_);
  EXPECT_TRUE(delegate->IsRendererToldToForceDefaultAction());
  EXPECT_EQ(1, drag_dest_delegate_.GetOnDropCalledCount());
  EXPECT_FALSE(drag_dest_delegate_.GetOnDragLeaveCalled());
}

// When the user drops data onto a web page that does not handle drops and the
// web view delegate blocks it, the renderer sees this as a "drag leave" and not
// a "drop".
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       Drop_NoDropZone_DelegateBlocks) {
  StartTestWithPage("/simple_page.html");
  WebContentsViewAura* view = GetWebContentsViewAura();

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  TestWebContentsViewDelegate* delegate =
      PrepareWebContentsViewForDropTest(/*delegate_allows_drop=*/false);
  SimulateDragEnterAndDrop(/*document_is_handling_drag=*/false);
  delegate->FinishOnPerformingDrop();

  run_loop.Run();

  ASSERT_FALSE(view->drag_in_progress_);
  EXPECT_EQ(0, drag_dest_delegate_.GetOnDropCalledCount());
  EXPECT_TRUE(drag_dest_delegate_.GetOnDragLeaveCalled());
}

// When the user drops data onto a web page that handles drops and the web view
// delegate allows it, the renderer sees this as a "drop" and not a "drag
// leave".
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest, Drop_DropZone_DelegateAllow) {
  StartTestWithPage("/accept-drop.html");
  WebContentsViewAura* view = GetWebContentsViewAura();

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  TestWebContentsViewDelegate* delegate =
      PrepareWebContentsViewForDropTest(/*delegate_allows_drop=*/true);
  SimulateDragEnterAndDrop(/*document_is_handling_drag=*/true);
  delegate->FinishOnPerformingDrop();

  run_loop.Run();

  ASSERT_FALSE(view->drag_in_progress_);
  EXPECT_FALSE(delegate->IsRendererToldToForceDefaultAction());
  EXPECT_EQ(1, drag_dest_delegate_.GetOnDropCalledCount());
  EXPECT_FALSE(drag_dest_delegate_.GetOnDragLeaveCalled());
}

// When the user drops data onto a web page that handles drops and the web view
// delegate blocks it, the renderer sees this as a "drag leave" and not a
// "drop".
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest, Drop_DropZone_DelegateBlocks) {
  StartTestWithPage("/accept-drop.html");
  WebContentsViewAura* view = GetWebContentsViewAura();

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  TestWebContentsViewDelegate* delegate =
      PrepareWebContentsViewForDropTest(/*delegate_allows_drop=*/false);
  SimulateDragEnterAndDrop(/*document_is_handling_drag=*/true);
  delegate->FinishOnPerformingDrop();

  run_loop.Run();

  ASSERT_FALSE(view->drag_in_progress_);
  EXPECT_EQ(0, drag_dest_delegate_.GetOnDropCalledCount());
  EXPECT_TRUE(drag_dest_delegate_.GetOnDragLeaveCalled());
}

IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest, ContentWindowClose) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/overscroll_navigation.html"));

  WebContentsImpl* web_contents = GetWebContentsImpl();
  ASSERT_TRUE(
      content::ExecJs(web_contents->GetPrimaryMainFrame(), "navigate_next()"));
  EXPECT_EQ(1, GetCurrentIndex());

  aura::Window* content = web_contents->GetContentNativeView();
  gfx::Rect bounds = content->GetBoundsInRootWindow();
  ui::test::EventGenerator generator(content->GetRootWindow(), content);
  generator.GestureScrollSequence(
      gfx::Point(bounds.x() + 2, bounds.y() + 10),
      gfx::Point(bounds.right() - 10, bounds.y() + 10), base::Milliseconds(20),
      1);

  delete web_contents->GetContentNativeView();
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_FUCHSIA)
// This appears to be flaky in the same was as the other overscroll
// tests. Enabling for non-Windows platforms.
// See http://crbug.com/369871.
// For linux, see http://crbug.com/381294.
// For ChromeOS, see http://crbug.com/668128.
// For Fuchsia, see https://crbug.com/1318245.
#define MAYBE_RepeatedQuickOverscrollGestures \
  DISABLED_RepeatedQuickOverscrollGestures
#else
#define MAYBE_RepeatedQuickOverscrollGestures RepeatedQuickOverscrollGestures
#endif

IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       MAYBE_RepeatedQuickOverscrollGestures) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/overscroll_navigation.html"));

  WebContentsImpl* web_contents = GetWebContentsImpl();
  NavigationController& controller = web_contents->GetController();
  RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(content::ExecJs(main_frame, "install_touch_handler()"));

  // Navigate twice, then navigate back in history once.
  ASSERT_TRUE(content::ExecJs(main_frame, "navigate_next()"));
  ASSERT_TRUE(content::ExecJs(main_frame, "navigate_next()"));
  EXPECT_EQ(2, GetCurrentIndex());
  EXPECT_TRUE(controller.CanGoBack());
  EXPECT_FALSE(controller.CanGoForward());

  web_contents->GetController().GoBack();
  EXPECT_TRUE(WaitForLoadStop(web_contents));
  EXPECT_EQ(1, GetCurrentIndex());
  EXPECT_EQ(u"Title: #1", web_contents->GetTitle());
  EXPECT_TRUE(controller.CanGoBack());
  EXPECT_TRUE(controller.CanGoForward());

  aura::Window* content = web_contents->GetContentNativeView();
  gfx::Rect bounds = content->GetBoundsInRootWindow();
  ui::test::EventGenerator generator(content->GetRootWindow(), content);

  // Do a swipe left to start a forward navigation. Then quickly do a swipe
  // right.
  std::u16string expected_title = u"Title: #2";
  content::TitleWatcher title_watcher(web_contents, expected_title);
  TestNavigationManager nav_watcher(
      web_contents,
      embedded_test_server()->GetURL("/overscroll_navigation.html#2"));

  generator.GestureScrollSequence(
      gfx::Point(bounds.right() - 10, bounds.y() + 10),
      gfx::Point(bounds.x() + 2, bounds.y() + 10), base::Milliseconds(2000),
      10);
  ASSERT_TRUE(nav_watcher.WaitForNavigationFinished());

  generator.GestureScrollSequence(
      gfx::Point(bounds.x() + 2, bounds.y() + 10),
      gfx::Point(bounds.right() - 10, bounds.y() + 10),
      base::Milliseconds(2000), 10);
  std::u16string actual_title = title_watcher.WaitAndGetTitle();
  EXPECT_EQ(expected_title, actual_title);

  EXPECT_EQ(2, GetCurrentIndex());
  EXPECT_TRUE(controller.CanGoBack());
  EXPECT_FALSE(controller.CanGoForward());
}

class OverscrollWebContentsDelegate : public WebContentsDelegate {
 public:
  void SetCanOverscrollContent(bool can_overscroll_content) {
    can_overscroll_content_ = can_overscroll_content;
  }

  // WebContentsDelegate:
  bool CanOverscrollContent() override { return can_overscroll_content_; }

 private:
  bool can_overscroll_content_ = true;
};

IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest, RenderViewHostChanged) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/overscroll_navigation.html"));

  WebContentsImpl* contents = GetWebContentsImpl();
  WebContentsViewAura* view = GetWebContentsViewAura();
  OverscrollWebContentsDelegate delegate;
  contents->SetDelegate(&delegate);

  delegate.SetCanOverscrollContent(false);
  view->RenderViewHostChanged(nullptr, nullptr);
  EXPECT_FALSE(
      !!static_cast<RenderWidgetHostViewAura*>(GetRenderWidgetHostView())
            ->overscroll_controller());

  delegate.SetCanOverscrollContent(true);
  view->RenderViewHostChanged(nullptr, nullptr);
  EXPECT_TRUE(
      !!static_cast<RenderWidgetHostViewAura*>(GetRenderWidgetHostView())
            ->overscroll_controller());
}

// Ensure that SnapToPhysicalPixelBoundary() is called on WebContentsView parent
// change. This is a regression test for http://crbug.com/388908.
// Disabled due to flakiness: https://crbug.com/807107.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       DISABLED_WebContentsViewReparent) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/overscroll_navigation.html"));

  std::unique_ptr<aura::Window> window(new aura::Window(nullptr));
  window->Init(ui::LAYER_NOT_DRAWN);
  window->AddChild(shell()->web_contents()->GetNativeView());
}

// Flaky on some platforms, likely for the same reason as other flaky overscroll
// tests. http://crbug.com/305722
// TODO(tdresser): Re-enable this once eager GR is back on. See
// crbug.com/410280.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
#define MAYBE_OverscrollNavigationTouchThrottling \
  DISABLED_OverscrollNavigationTouchThrottling
#else
#define MAYBE_OverscrollNavigationTouchThrottling \
  DISABLED_OverscrollNavigationTouchThrottling
#endif

// Tests that touch moves are not throttled when performing a scroll gesture on
// a non-scrollable area, except during gesture-nav.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       MAYBE_OverscrollNavigationTouchThrottling) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/overscroll_navigation.html"));

  WebContentsImpl* web_contents = GetWebContentsImpl();
  aura::Window* content = web_contents->GetContentNativeView();
  gfx::Rect bounds = content->GetBoundsInRootWindow();
  const int dx = 20;

  ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(),
                              "install_touchmove_handler()"));

  WaitAFrame();

  for (int navigated = 0; navigated <= 1; ++navigated) {
    if (navigated) {
      ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(),
                                  "navigate_next()"));
      ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(),
                                  "reset_touchmove_count()"));
    }
    InputEventAckWaiter touch_start_waiter(
        GetRenderWidgetHost(),
        base::BindRepeating([](blink::mojom::InputEventResultSource,
                               blink::mojom::InputEventResultState state,
                               const blink::WebInputEvent& event) {
          return event.GetType() == blink::WebGestureEvent::Type::kTouchStart &&
                 state == blink::mojom::InputEventResultState::kNotConsumed;
        }));
    // Send touch press.
    blink::SyntheticWebTouchEvent touch;
    touch.PressPoint(bounds.x() + 2, bounds.y() + 10);
    GetRenderWidgetHost()
        ->GetRenderInputRouter()
        ->ForwardTouchEventWithLatencyInfo(touch, ui::LatencyInfo());
    touch_start_waiter.Wait();
    WaitAFrame();

    // Send first touch move, and then a scroll begin.
    touch.MovePoint(0, bounds.x() + 20 + 1 * dx, bounds.y() + 100);
    InputEventAckWaiter touch_move_waiter(
        GetRenderWidgetHost(),
        base::BindRepeating([](blink::mojom::InputEventResultSource,
                               blink::mojom::InputEventResultState state,
                               const blink::WebInputEvent& event) {
          return event.GetType() == blink::WebGestureEvent::Type::kTouchMove &&
                 state == blink::mojom::InputEventResultState::kNotConsumed;
        }));
    GetRenderWidgetHost()
        ->GetRenderInputRouter()
        ->ForwardTouchEventWithLatencyInfo(touch, ui::LatencyInfo());
    touch_move_waiter.Wait();

    blink::WebGestureEvent scroll_begin =
        blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
            1, 1, blink::WebGestureDevice::kTouchscreen);
    GetRenderWidgetHost()
        ->GetRenderInputRouter()
        ->ForwardGestureEventWithLatencyInfo(scroll_begin, ui::LatencyInfo());
    // Scroll begin ignores ack disposition, so don't wait for the ack.
    WaitAFrame();

    // First touchmove already sent, start at 2.
    for (int i = 2; i <= 10; ++i) {
      // Send a touch move, followed by a scroll update
      touch.MovePoint(0, bounds.x() + 20 + i * dx, bounds.y() + 100);
      GetRenderWidgetHost()
          ->GetRenderInputRouter()
          ->ForwardTouchEventWithLatencyInfo(touch, ui::LatencyInfo());
      WaitAFrame();

      blink::WebGestureEvent scroll_update =
          blink::SyntheticWebGestureEventBuilder::BuildScrollUpdate(
              dx, 5, 0, blink::WebGestureDevice::kTouchscreen);

      GetRenderWidgetHost()
          ->GetRenderInputRouter()
          ->ForwardGestureEventWithLatencyInfo(scroll_update,
                                               ui::LatencyInfo());

      WaitAFrame();
    }

    touch.ReleasePoint(0);
    GetRenderWidgetHost()
        ->GetRenderInputRouter()
        ->ForwardTouchEventWithLatencyInfo(touch, ui::LatencyInfo());
    WaitAFrame();

    blink::WebGestureEvent scroll_end(
        blink::WebInputEvent::Type::kGestureScrollEnd,
        blink::WebInputEvent::kNoModifiers, ui::EventTimeForNow());
    GetRenderWidgetHost()
        ->GetRenderInputRouter()
        ->ForwardGestureEventWithLatencyInfo(scroll_end, ui::LatencyInfo());
    WaitAFrame();

    if (!navigated) {
      EXPECT_EQ(10, EvalJs(shell(), "touchmoveCount"));
    } else {
      EXPECT_GT(10, EvalJs(shell(), "touchmoveCount"));
    }
  }
}

// Tests that running the drop callback will perform drop.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest, GetDropCallback_Run) {
  StartTestWithPage("/simple_page.html");
  WebContentsImpl* contents = GetWebContentsImpl();
  WebContentsViewAura* view = GetWebContentsViewAura();

  view->SetDragDestDelegateForTesting(&drag_dest_delegate_);
  view->drag_in_progress_ = true;

  std::unique_ptr<ui::OSExchangeData> data =
      std::make_unique<ui::OSExchangeData>();
  view->RegisterDropCallbackForTesting(base::BindOnce(
      &WebContentsViewAuraTest::OnDropComplete, base::Unretained(this)));
  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  gfx::PointF point = {10, 10};
  ui::DropTargetEvent event(*data.get(), point, point,
                            ui::DragDropTypes::DRAG_COPY);
  view->OnDragEntered(event);
  EXPECT_TRUE(drag_dest_delegate_.GetDragInitializeCalled());
  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(std::move(data), output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);

  run_loop.Run();

  ASSERT_FALSE(view->drag_in_progress_);
  EXPECT_EQ(1, drag_dest_delegate_.GetOnDropCalledCount());
  EXPECT_FALSE(drag_dest_delegate_.GetOnDragLeaveCalled());
  EXPECT_EQ(drop_target_widget_,
            RenderWidgetHostImpl::From(contents->GetPrimaryFrameTree()
                                           .root()
                                           ->current_frame_host()
                                           ->GetRenderWidgetHost()));
}

// Tests that resetting the drop callback won't complete the drop and will exit
// the drag insead.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest, GetDropCallback_Cancelled) {
  StartTestWithPage("/simple_page.html");
  WebContentsViewAura* view = GetWebContentsViewAura();

  view->SetDragDestDelegateForTesting(&drag_dest_delegate_);
  view->drag_in_progress_ = true;

  std::unique_ptr<ui::OSExchangeData> data =
      std::make_unique<ui::OSExchangeData>();
  view->RegisterDropCallbackForTesting(base::BindOnce(
      &WebContentsViewAuraTest::OnDropComplete, base::Unretained(this)));

  gfx::PointF point = {10, 10};
  ui::DropTargetEvent event(*data.get(), point, point,
                            ui::DragDropTypes::DRAG_COPY);
  view->OnDragEntered(event);
  EXPECT_TRUE(drag_dest_delegate_.GetDragInitializeCalled());
  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  drop_cb.Reset();

  ASSERT_FALSE(view->drag_in_progress_);
  EXPECT_EQ(0, drag_dest_delegate_.GetOnDropCalledCount());
  EXPECT_TRUE(drag_dest_delegate_.GetOnDragLeaveCalled());
}

// This test simulates a drag and drop scenario where input events start being
// ignored after the drag started. When this happens, we still need to keep
// track of whether or not a drag and drop is ongoing in the window irrespective
// of our intentions for the result of the drop.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       IgnoreInputs_OngoingDropGetsCleared) {
  StartTestWithPage("/simple_page.html");
  WebContentsImpl* contents = GetWebContentsImpl();
  WebContentsViewAura* view = GetWebContentsViewAura();

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  PrepareWebContentsViewForDropTest(/*delegate_allows_drop=*/true);
  SimulateDragEnterAndDrop(/*document_is_handling_drag=*/false);
  EXPECT_TRUE(view->drag_in_progress_);
  std::optional<WebContents::ScopedIgnoreInputEvents> ignore_inputs =
      contents->IgnoreInputEvents(std::nullopt);
  view->OnDragExited();
  // Even though input events are being ignored, the flag should still be
  // cleared.
  EXPECT_FALSE(view->drag_in_progress_);
  EXPECT_EQ(0, drag_dest_delegate_.GetOnDropCalledCount());
  ignore_inputs.reset();
}

// Tests that the content is not focusable when inputs are ignored, and that it
// is focusable when inputs are not ignored.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest, IgnoreInputs_Focus) {
  ASSERT_NO_FATAL_FAILURE(StartTestWithPage("/simple_page.html"));
  WebContentsImpl* contents = GetWebContentsImpl();
  aura::WindowDelegate* view = GetWebContentsViewAura();

  std::optional<WebContents::ScopedIgnoreInputEvents> ignore_inputs =
      contents->IgnoreInputEvents(std::nullopt);
  EXPECT_FALSE(view->CanFocus());
  ignore_inputs.reset();
  EXPECT_TRUE(view->CanFocus());
}

IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       DragInProgressFinishesAfterDrop) {
  StartTestWithPage("/simple_page.html");
  WebContentsImpl* contents = GetWebContentsImpl();
  WebContentsViewAura* view = GetWebContentsViewAura();

  base::RunLoop async_drop_run_loop;
  async_drop_closure_ = async_drop_run_loop.QuitClosure();

  base::RunLoop end_drag_run_loop;
  async_end_drag_closure_ = end_drag_run_loop.QuitClosure();
  view->end_drag_runner_.ReplaceClosure(base::BindOnce(
      &WebContentsViewAuraTest::EndDrag, base::Unretained(this)));

  TestWebContentsViewDelegate* delegate =
      PrepareWebContentsViewForDropTest(/*delegate_allows_drop=*/true);
  SimulateDragEnterAndDrop(/*document_is_handling_drag=*/true);
  view->end_drag_runner_session_id_ = view->drag_session_id_;
  // `drag_in_progress_` should still be true before `CompleteDrop()` is called.
  ASSERT_TRUE(view->drag_in_progress_);

  delegate->DelayedFinishOnPerformingDrop();
  async_drop_run_loop.Run();
  EXPECT_EQ(1, drag_dest_delegate_.GetOnDropCalledCount());
  ASSERT_FALSE(view->drag_in_progress_);
  end_drag_run_loop.Run();

  EXPECT_EQ(drop_target_widget_,
            RenderWidgetHostImpl::From(contents->GetPrimaryFrameTree()
                                           .root()
                                           ->current_frame_host()
                                           ->GetRenderWidgetHost()));
}

// This test is the same as `DragInProgressFinishesAfterDrop`, but it tests the
// scenario where drag_in_progress_ should still be flipped even when drop is
// blocked.
IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTest,
                       DragInProgressFinishesAfterNoDrop) {
  StartTestWithPage("/simple_page.html");
  WebContentsImpl* contents = GetWebContentsImpl();
  WebContentsViewAura* view = GetWebContentsViewAura();

  base::RunLoop async_drop_run_loop;
  async_drop_closure_ = async_drop_run_loop.QuitClosure();

  base::RunLoop end_drag_run_loop;
  async_end_drag_closure_ = end_drag_run_loop.QuitClosure();
  view->end_drag_runner_.ReplaceClosure(base::BindOnce(
      &WebContentsViewAuraTest::EndDrag, base::Unretained(this)));

  TestWebContentsViewDelegate* delegate =
      PrepareWebContentsViewForDropTest(/*delegate_allows_drop=*/false);
  SimulateDragEnterAndDrop(/*document_is_handling_drag=*/true);
  view->end_drag_runner_session_id_ = view->drag_session_id_;
  // `drag_in_progress_` should still be true before `CompleteDrop()` is called.
  ASSERT_TRUE(view->drag_in_progress_);

  delegate->DelayedFinishOnPerformingDrop();
  async_drop_run_loop.Run();
  EXPECT_EQ(0, drag_dest_delegate_.GetOnDropCalledCount());
  ASSERT_FALSE(view->drag_in_progress_);
  end_drag_run_loop.Run();

  EXPECT_EQ(drop_target_widget_,
            RenderWidgetHostImpl::From(contents->GetPrimaryFrameTree()
                                           .root()
                                           ->current_frame_host()
                                           ->GetRenderWidgetHost()));
}

class WebContentsViewAuraTransformTest : public WebContentsViewAuraTest {
 public:
  void SetUpCommandLine(base::CommandLine* cmd) override {
    WebContentsViewAuraTest::SetUpCommandLine(cmd);
#if BUILDFLAG(IS_WIN)
    cmd->AppendSwitch(switches::kDisableLegacyIntermediateWindow);
#endif
  }
};

IN_PROC_BROWSER_TEST_F(WebContentsViewAuraTransformTest,
                       WindowTransformDoesNotUpdateScreenRects) {
  StartTestWithPage("/simple_page.html");
  WebContentsImpl* contents = GetWebContentsImpl();

  aura::Window* top_level = contents->GetNativeView()->GetToplevelWindow();
  ASSERT_TRUE(top_level);
  auto wait_for_coordinate = [this](const std::string& prop, int expected) {
    static constexpr char script[] =
        R"(new Promise((resolve) => {
             function check() {
               if (window.$1 === $2) {
                 resolve(window.$1);
               } else {
                 requestAnimationFrame(check);
               }
             }
             check();
           });)";
    std::string js = base::ReplaceStringPlaceholders(
        script, {prop, base::NumberToString(expected)}, nullptr);
    return EvalJs(shell(), js).ExtractInt();
  };

  int initial_x = EvalJs(shell(), "window.screenX").ExtractInt();
  int initial_y = EvalJs(shell(), "window.screenY").ExtractInt();

  gfx::Transform transform;
  transform.Translate(100, 50);
  top_level->SetTransform(transform);

  // Move the window slightly to trigger the bounds update.
  gfx::Rect new_bounds = top_level->bounds();
  new_bounds.Offset(10, 10);
  top_level->SetBounds(new_bounds);

  // The new coordinates should remove the slight move, but not the transform.
  int transformed_x = wait_for_coordinate("screenX", initial_x + 10);
  int transformed_y = wait_for_coordinate("screenY", initial_y + 10);
  EXPECT_EQ(transformed_x, initial_x + 10);
  EXPECT_EQ(transformed_y, initial_y + 10);

  top_level->SetTransform(gfx::Transform());
  new_bounds.Offset(-10, -10);
  top_level->SetBounds(new_bounds);

  int restored_x = wait_for_coordinate("screenX", initial_x);
  int restored_y = wait_for_coordinate("screenY", initial_y);
  EXPECT_EQ(restored_x, initial_x);
  EXPECT_EQ(restored_y, initial_y);
}

}  // namespace content
