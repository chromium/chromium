// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/android/synchronous_compositor.h"

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/test/fake_external_begin_frame_source.h"
#include "content/browser/android/synchronous_compositor_host.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/android/synchronous_compositor_client.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/common/input/web_gesture_event.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"

namespace content {

class TestSynchronousCompositorClient : public SynchronousCompositorClient {
 public:
  TestSynchronousCompositorClient() = default;

  TestSynchronousCompositorClient(const TestSynchronousCompositorClient&) =
      delete;
  TestSynchronousCompositorClient& operator=(
      const TestSynchronousCompositorClient&) = delete;

  ~TestSynchronousCompositorClient() override = default;

  // SynchronousCompositorClient overrides.
  void DidInitializeCompositor(SynchronousCompositor* compositor,
                               const viz::FrameSinkId& id) override {
    DCHECK(compositor_map_.count(id) == 0);
    compositor_map_[id] = compositor;
  }

  void DidDestroyCompositor(SynchronousCompositor* compositor,
                            const viz::FrameSinkId& id) override {
    DCHECK(compositor_map_.count(id));
    compositor_map_.erase(id);
  }
  void UpdateRootLayerState(SynchronousCompositor* compositor,
                            const gfx::PointF& total_scroll_offset,
                            const gfx::PointF& max_scroll_offset,
                            const gfx::SizeF& scrollable_size,
                            float page_scale_factor,
                            float min_page_scale_factor,
                            float max_page_scale_factor) override {}
  void DidOverscroll(
      SynchronousCompositor* compositor,
      const gfx::Vector2dF& accumulated_overscroll,
      const gfx::Vector2dF& latest_overscroll_delta,
      const gfx::Vector2dF& current_fling_velocity,
      const cc::OverscrollBehavior& overscroll_behavior) override {}
  void PostInvalidate(SynchronousCompositor* compositor) override {}
  void DidUpdateContent(SynchronousCompositor* compositor) override {}
  ui::TouchHandleDrawable* CreateDrawable() override { return nullptr; }
  void CopyOutput(
      SynchronousCompositor* compositor,
      std::unique_ptr<viz::CopyOutputRequest> copy_request) override {}
  void AddBeginFrameCompletionCallback(base::OnceClosure callback) override {}
  void SetThreads(const std::vector<viz::Thread>& threads) override {}

  SynchronousCompositor* GetCompositor(const viz::FrameSinkId& id) {
    auto itr = compositor_map_.find(id);
    if (itr == compositor_map_.end())
      return nullptr;
    return itr->second;
  }

 private:
  std::map<viz::FrameSinkId, raw_ptr<SynchronousCompositor>> compositor_map_;
};

class SynchronousCompositorBrowserTest : public ContentBrowserTest {
 public:
  SynchronousCompositorBrowserTest() = default;

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    IsolateAllSitesForTesting(command_line);
  }
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    SetupCrossSiteRedirector(embedded_test_server());
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  TestSynchronousCompositorClient compositor_client_;
};

IN_PROC_BROWSER_TEST_F(SynchronousCompositorBrowserTest,
                       RenderWidgetHostViewAndroidReuse) {
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/title1.html")));

  // Open a popup and navigate it to a.com.
  Shell* popup = OpenPopup(
      shell(), embedded_test_server()->GetURL("a.com", "/title2.html"), "foo");
  WebContentsImpl* popup_contents =
      static_cast<WebContentsImpl*>(popup->web_contents());
  SynchronousCompositor::SetClientForWebContents(popup_contents,
                                                 &compositor_client_);
  RenderFrameHostImpl* rfh = popup_contents->GetPrimaryMainFrame();
  RenderViewHostImpl* rvh = rfh->render_view_host();
  viz::FrameSinkId id = rvh->GetWidget()->GetFrameSinkId();
  {
    SynchronousCompositorHost* compositor =
        static_cast<SynchronousCompositorHost*>(
            compositor_client_.GetCompositor(id));
    EXPECT_TRUE(compositor);
    EXPECT_TRUE(compositor->GetSynchronousCompositor());
  }

  // Navigate popup to b.com.  Because there's an opener, the RVH for a.com
  // stays around in the inactive state.
  EXPECT_TRUE(NavigateToURLInSameBrowsingInstance(
      popup, embedded_test_server()->GetURL("b.com", "/title3.html")));
  EXPECT_FALSE(rvh->is_active());
  EXPECT_FALSE(compositor_client_.GetCompositor(id));

  // Go back to a.com. This should make the rvh active again and reinitialize
  // SynchronousCompositor.
  TestNavigationObserver back_observer(popup_contents);
  popup_contents->GetController().GoBack();
  back_observer.Wait();
  EXPECT_TRUE(rvh->is_active());
  {
    SynchronousCompositorHost* compositor =
        static_cast<SynchronousCompositorHost*>(
            compositor_client_.GetCompositor(id));
    EXPECT_TRUE(compositor);
    EXPECT_TRUE(compositor->GetSynchronousCompositor());
  }
}

namespace {

class MomentumScrollObserver : public RenderWidgetHost::InputEventObserver {
 public:
  void OnInputEvent(const RenderWidgetHost& rwh,
                    const blink::WebInputEvent& event,
                    input::InputEventSource source) override {
    if (event.GetType() == blink::WebInputEvent::Type::kGestureScrollUpdate) {
      const auto& gesture = static_cast<const blink::WebGestureEvent&>(event);
      if (gesture.data.scroll_update.inertial_phase ==
          blink::WebGestureEvent::InertialPhaseState::kMomentum) {
        ++momentum_scroll_update_count_;
      }
    }
  }

  int momentum_scroll_update_count() const {
    return momentum_scroll_update_count_;
  }

 private:
  int momentum_scroll_update_count_ = 0;
};

}  // namespace

// Regression test for b/594441927: touch fling inside an OOPIF when using
// SynchronousCompositor (Android WebView, where WindowAndroid has no browser
// compositor) must schedule BeginFrames on the root SynchronousCompositorHost
// and progress the child frame's fling on subsequent BeginFrames.
IN_PROC_BROWSER_TEST_F(SynchronousCompositorBrowserTest,
                       ChildFrameTouchFlingProgresses) {
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/title1.html")));

  // Open a popup with a cross-site OOPIF (a.com embedding b.com).
  Shell* popup = OpenPopup(shell(),
                           embedded_test_server()->GetURL(
                               "a.com", "/cross_site_iframe_factory.html?a(b)"),
                           "oopif_fling");
  WebContentsImpl* popup_contents =
      static_cast<WebContentsImpl*>(popup->web_contents());

  viz::FakeExternalBeginFrameSource begin_frame_source(60.0, false);
  SynchronousCompositor::SetClientForWebContents(popup_contents,
                                                 &compositor_client_);

  RenderFrameHostImpl* main_rfh = popup_contents->GetPrimaryMainFrame();
  viz::FrameSinkId root_id = main_rfh->GetRenderWidgetHost()->GetFrameSinkId();
  SynchronousCompositor* sync_compositor =
      compositor_client_.GetCompositor(root_id);
  ASSERT_NE(nullptr, sync_compositor);
  sync_compositor->SetBeginFrameSource(&begin_frame_source);
  // Destroy the popup (and its SynchronousCompositorHost) before
  // `begin_frame_source` goes out of scope, even on early ASSERT failure.
  base::ScopedClosureRunner close_popup(
      base::BindOnce(&Shell::Close, base::Unretained(popup)));

  RenderFrameHostImpl* child_rfh =
      static_cast<RenderFrameHostImpl*>(ChildFrameAt(main_rfh, 0));
  ASSERT_NE(nullptr, child_rfh);
  ASSERT_TRUE(child_rfh->IsCrossProcessSubframe());
  RenderWidgetHostImpl* child_rwh = child_rfh->GetRenderWidgetHost();
  ASSERT_NE(nullptr, child_rwh);
  ASSERT_NE(nullptr, child_rwh->GetView());
  ASSERT_TRUE(child_rwh->GetView()->IsRenderWidgetHostViewChildFrame());

  // Detach ContentShell's browser compositor from WindowAndroid to match
  // Android WebView (where WindowAndroid::GetCompositor() is null).
  ui::WindowAndroid* window =
      child_rwh->GetView()->GetNativeView()->GetWindowAndroid();
  ASSERT_NE(nullptr, window);
  ui::WindowAndroidCompositor* saved_compositor = window->GetCompositor();
  if (saved_compositor) {
    window->DetachCompositor();
  }
  base::ScopedClosureRunner restore_compositor(base::BindOnce(
      [](ui::WindowAndroid* win, ui::WindowAndroidCompositor* comp) {
        if (comp) {
          win->AttachCompositor(comp);
        }
      },
      window, saved_compositor));
  ASSERT_EQ(nullptr, window->GetCompositor());

  MomentumScrollObserver scroll_observer;
  child_rwh->AddInputEventObserver(&scroll_observer);
  base::ScopedClosureRunner remove_observer(
      base::BindOnce(&RenderWidgetHostImpl::RemoveInputEventObserver,
                     base::Unretained(child_rwh), &scroll_observer));

  // Start a touch fling on the child OOPIF.
  const base::TimeTicks start_time = base::TimeTicks::Now();
  blink::WebGestureEvent scroll_begin(
      blink::WebInputEvent::Type::kGestureScrollBegin,
      blink::WebInputEvent::kNoModifiers, start_time,
      blink::WebGestureDevice::kTouchscreen);
  child_rwh->ForwardGestureEvent(scroll_begin);

  blink::WebGestureEvent fling_start(
      blink::WebInputEvent::Type::kGestureFlingStart,
      blink::WebInputEvent::kNoModifiers, start_time,
      blink::WebGestureDevice::kTouchscreen);
  fling_start.data.fling_start.velocity_x = 0.0f;
  fling_start.data.fling_start.velocity_y = -2000.0f;
  child_rwh->ForwardGestureEvent(fling_start);

  // FlingSchedulerAndroid should have requested a BeginFrame on the root
  // SynchronousCompositorHost.
  EXPECT_EQ(1u, begin_frame_source.num_observers());

  // Deliver two BeginFrames and verify the child OOPIF receives inertial
  // GestureScrollUpdate events and keeps requesting BeginFrames.
  constexpr base::TimeDelta kInterval = base::Milliseconds(16);
  base::TimeTicks frame_time = start_time + kInterval;
  begin_frame_source.TestOnBeginFrame(
      begin_frame_source.CreateBeginFrameArgsWithGenerator(
          frame_time, frame_time + kInterval, kInterval));
  EXPECT_GT(scroll_observer.momentum_scroll_update_count(), 0);
  EXPECT_EQ(1u, begin_frame_source.num_observers());

  int updates_after_first_frame =
      scroll_observer.momentum_scroll_update_count();
  frame_time += kInterval;
  begin_frame_source.TestOnBeginFrame(
      begin_frame_source.CreateBeginFrameArgsWithGenerator(
          frame_time, frame_time + kInterval, kInterval));
  EXPECT_GT(scroll_observer.momentum_scroll_update_count(),
            updates_after_first_frame);
  EXPECT_EQ(1u, begin_frame_source.num_observers());

  // Stopping the fling should stop emitting momentum updates and unsubscribe
  // from BeginFrames after the pending tick drains.
  int updates_before_stop = scroll_observer.momentum_scroll_update_count();
  child_rwh->StopFling();
  frame_time += kInterval;
  begin_frame_source.TestOnBeginFrame(
      begin_frame_source.CreateBeginFrameArgsWithGenerator(
          frame_time, frame_time + kInterval, kInterval));
  EXPECT_EQ(updates_before_stop,
            scroll_observer.momentum_scroll_update_count());
  EXPECT_EQ(0u, begin_frame_source.num_observers());
}

}  // namespace content
