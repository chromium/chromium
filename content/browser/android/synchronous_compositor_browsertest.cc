// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/android/synchronous_compositor.h"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/time/time.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_timing_details.h"
#include "components/viz/common/surfaces/frame_sink_id.h"
#include "components/viz/test/fake_external_begin_frame_source.h"
#include "content/browser/android/synchronous_compositor_host.h"
#include "content/browser/android/synchronous_compositor_sync_call_bridge.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/android/synchronous_compositor_client.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/common/input/web_gesture_event.h"
#include "third_party/blink/public/mojom/input/synchronous_compositor.mojom-test-utils.h"
#include "third_party/blink/public/mojom/input/synchronous_compositor.mojom.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/android/window_android_compositor.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/transform.h"
#include "url/gurl.h"

namespace content {

namespace {

class FakeSynchronousCompositor
    : public blink::mojom::SynchronousCompositorInterceptorForTesting {
 public:
  void Bind(mojo::PendingAssociatedReceiver<blink::mojom::SynchronousCompositor>
                receiver) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }

  // blink::mojom::SynchronousCompositorInterceptorForTesting:
  blink::mojom::SynchronousCompositor* GetForwardingInterface() override {
    NOTREACHED();
  }

  // blink::mojom::SynchronousCompositor:
  void SetMemoryPolicy(uint32_t bytes_limit) override {}
  void SetBeginFrameSourcePaused(bool paused) override {}
  void DemandDrawHwAsync(
      blink::mojom::SyncCompositorDemandDrawHwParamsPtr params) override {}
  void SetScroll(const gfx::PointF& offset) override {
    set_scroll_offsets_.push_back(offset);
  }
  void BeginFrame(const viz::BeginFrameArgs& args,
                  const base::flat_map<uint32_t, viz::FrameTimingDetails>&
                      timing_details) override {}

  const std::vector<gfx::PointF>& set_scroll_offsets() const {
    return set_scroll_offsets_;
  }

 private:
  mojo::AssociatedReceiver<blink::mojom::SynchronousCompositor> receiver_{this};
  std::vector<gfx::PointF> set_scroll_offsets_;
};

}  // namespace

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
                            float max_page_scale_factor) override {
    last_scroll_offset_ = total_scroll_offset;
  }
  void DidOverscroll(
      SynchronousCompositor* compositor,
      const gfx::Vector2dF& accumulated_overscroll,
      const gfx::Vector2dF& latest_overscroll_delta,
      const gfx::Vector2dF& current_fling_velocity,
      const cc::OverscrollBehavior& overscroll_behavior) override {}
  void PostInvalidate(SynchronousCompositor* compositor) override {
    post_invalidate_count_++;
  }
  void DidUpdateContent(SynchronousCompositor* compositor) override {}
  ui::TouchHandleDrawable* CreateDrawable() override { return nullptr; }
  void CopyOutput(
      SynchronousCompositor* compositor,
      std::unique_ptr<viz::CopyOutputRequest> copy_request) override {}
  void AddBeginFrameCompletionCallback(base::OnceClosure callback) override {
    begin_frame_completion_count_++;
    begin_frame_completion_callbacks_.push_back(std::move(callback));
  }
  void SetThreads(const std::vector<viz::Thread>& threads) override {}

  SynchronousCompositor* GetCompositor(const viz::FrameSinkId& id) {
    auto itr = compositor_map_.find(id);
    if (itr == compositor_map_.end())
      return nullptr;
    return itr->second;
  }

  int post_invalidate_count() const { return post_invalidate_count_; }
  int begin_frame_completion_count() const {
    return begin_frame_completion_count_;
  }
  const gfx::PointF& last_scroll_offset() const { return last_scroll_offset_; }

  // Runs the callbacks the host queued for the end of the current VSync.
  void RunBeginFrameCompletionCallbacks() {
    std::vector<base::OnceClosure> callbacks;
    callbacks.swap(begin_frame_completion_callbacks_);
    for (auto& callback : callbacks) {
      std::move(callback).Run();
    }
  }

 private:
  std::map<viz::FrameSinkId, raw_ptr<SynchronousCompositor>> compositor_map_;
  gfx::PointF last_scroll_offset_;
  int post_invalidate_count_ = 0;
  int begin_frame_completion_count_ = 0;
  std::vector<base::OnceClosure> begin_frame_completion_callbacks_;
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

  SynchronousCompositorHost* SetUpFakeCompositorHost() {
    EXPECT_TRUE(NavigateToURL(shell(), GURL("about:blank")));
    auto* web_contents = static_cast<WebContentsImpl*>(shell()->web_contents());
    SynchronousCompositor::SetClientForWebContents(web_contents,
                                                   &compositor_client_);
    viz::FrameSinkId id = web_contents->GetPrimaryMainFrame()
                              ->GetRenderWidgetHost()
                              ->GetFrameSinkId();
    auto* host = static_cast<SynchronousCompositorHost*>(
        compositor_client_.GetCompositor(id));
    EXPECT_TRUE(host);

    // ContentShell does not create a synchronous compositor in the renderer.
    host->bridge_->HostDestroyedOnUIThread();
    host->bridge_ =
        base::MakeRefCounted<SynchronousCompositorSyncCallBridge>(host);
    host->host_receiver_.reset();
    host->sync_compositor_.reset();
    fake_compositor_.Bind(
        host->sync_compositor_.BindNewEndpointAndPassDedicatedReceiver());
    static constexpr double kRefreshRateHz = 60.0;
    begin_frame_source_.emplace(kRefreshRateHz, /*tick_automatically=*/false);
    host->SetBeginFrameSource(&*begin_frame_source_);
    host->LayerTreeFrameSinkCreated();
    host->sync_compositor_.FlushForTesting();
    return host;
  }

  blink::mojom::SyncCompositorCommonRendererParamsPtr NextRendererParams(
      const gfx::PointF& scroll_offset,
      uint32_t need_invalidate_count) {
    auto params = blink::mojom::SyncCompositorCommonRendererParams::New();
    params->version = ++next_renderer_version_;
    params->total_scroll_offset = scroll_offset;
    params->page_scale_factor = 1.0f;
    params->need_invalidate_count = need_invalidate_count;
    params->invalidate_needs_draw = true;
    return params;
  }

  // Draws like the embedder would after PostInvalidate(), returning an empty
  // frame.
  void DrawFrame(SynchronousCompositorHost* host) {
    host->DemandDrawHwAsync(gfx::Size(), gfx::Rect(), gfx::Transform(),
                            /*top_controls_visible_height=*/std::nullopt);
    base::RunLoop run_loop;
    GetIOThreadTaskRunner({})->PostTaskAndReply(
        FROM_HERE,
        base::BindOnce(
            [](scoped_refptr<SynchronousCompositorSyncCallBridge> bridge) {
              EXPECT_TRUE(bridge->ReceiveFrameOnIOThread(
                  /*frame_sink_id=*/0, /*metadata_version=*/0, std::nullopt,
                  std::nullopt, std::nullopt));
            },
            host->bridge_),
        run_loop.QuitClosure());
    run_loop.Run();
  }

  void SendBeginFrame(SynchronousCompositorHost* host) {
    host->RequestOneBeginFrame();
    begin_frame_source_->TestOnBeginFrame(
        begin_frame_source_->CreateBeginFrameArgs(BEGINFRAME_FROM_HERE));
    FlushCompositorMojo(host);
  }

  void SendBeginFrameResponse(
      SynchronousCompositorHost* host,
      blink::mojom::SyncCompositorCommonRendererParamsPtr params) {
    base::RunLoop run_loop;
    GetIOThreadTaskRunner({})->PostTaskAndReply(
        FROM_HERE,
        base::BindOnce(
            [](scoped_refptr<SynchronousCompositorSyncCallBridge> bridge,
               blink::mojom::SyncCompositorCommonRendererParamsPtr params) {
              EXPECT_TRUE(
                  bridge->BeginFrameResponseOnIOThread(std::move(params)));
            },
            host->bridge_, std::move(params)),
        run_loop.QuitClosure());
    run_loop.Run();
  }

  void FlushCompositorMojo(SynchronousCompositorHost* host) {
    host->sync_compositor_.FlushForTesting();
  }

  void SimulateRendererGone(SynchronousCompositorHost* host) {
    base::RunLoop run_loop;
    GetIOThreadTaskRunner({})->PostTaskAndReply(
        FROM_HERE,
        base::BindOnce(
            &SynchronousCompositorSyncCallBridge::RemoteClosedOnIOThread,
            host->bridge_),
        run_loop.QuitClosure());
    run_loop.Run();
  }

  TestSynchronousCompositorClient compositor_client_;
  FakeSynchronousCompositor fake_compositor_;
  std::optional<viz::FakeExternalBeginFrameSource> begin_frame_source_;
  uint32_t next_renderer_version_ = 0;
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

IN_PROC_BROWSER_TEST_F(SynchronousCompositorBrowserTest,
                       AsyncBeginFrameWaitsOnlyForFirstFrame) {
  SynchronousCompositorHost* host = SetUpFakeCompositorHost();
  host->SetBeginFrameMode(SynchronousCompositor::BeginFrameMode::kAsynchronous);
  constexpr gfx::PointF kFirstScroll(0.0f, 40.0f);
  constexpr gfx::PointF kSecondScroll(0.0f, 80.0f);

  // Nothing is drawing, so the first BeginFrame waits for its response and
  // draws it this VSync, like sync mode.
  SendBeginFrame(host);
  SendBeginFrameResponse(
      host, NextRendererParams(kFirstScroll, /*need_invalidate_count=*/1));
  compositor_client_.RunBeginFrameCompletionCallbacks();
  EXPECT_EQ(1, compositor_client_.begin_frame_completion_count());
  EXPECT_EQ(1, compositor_client_.post_invalidate_count());
  EXPECT_EQ(kFirstScroll, compositor_client_.last_scroll_offset());
  DrawFrame(host);

  // The next BeginFrame doesn't wait, but still draws this VSync.
  SendBeginFrame(host);
  EXPECT_EQ(1, compositor_client_.begin_frame_completion_count());
  EXPECT_EQ(2, compositor_client_.post_invalidate_count());
  DrawFrame(host);

  // Its response is applied by the following BeginFrame, which keeps drawing.
  SendBeginFrameResponse(
      host, NextRendererParams(kSecondScroll, /*need_invalidate_count=*/2));
  SendBeginFrame(host);
  EXPECT_EQ(1, compositor_client_.begin_frame_completion_count());
  EXPECT_EQ(3, compositor_client_.post_invalidate_count());
  EXPECT_EQ(kSecondScroll, compositor_client_.last_scroll_offset());
  DrawFrame(host);

  // Without new damage, the next BeginFrame waits again.
  SendBeginFrameResponse(
      host, NextRendererParams(kSecondScroll, /*need_invalidate_count=*/2));
  SendBeginFrame(host);
  EXPECT_EQ(2, compositor_client_.begin_frame_completion_count());
  EXPECT_EQ(3, compositor_client_.post_invalidate_count());
}

IN_PROC_BROWSER_TEST_F(SynchronousCompositorBrowserTest,
                       AsyncBeginFrameFlushesOnModeSwitch) {
  SynchronousCompositorHost* host = SetUpFakeCompositorHost();
  host->SetBeginFrameMode(SynchronousCompositor::BeginFrameMode::kAsynchronous);
  constexpr gfx::PointF kScroll(0.0f, 40.0f);

  // A draw is already coming, so the BeginFrame doesn't wait.
  host->DidInvalidate();
  SendBeginFrame(host);
  SendBeginFrameResponse(
      host, NextRendererParams(kScroll, /*need_invalidate_count=*/1));
  EXPECT_EQ(0, compositor_client_.begin_frame_completion_count());

  host->SetBeginFrameMode(SynchronousCompositor::BeginFrameMode::kSynchronous);
  EXPECT_EQ(1, compositor_client_.post_invalidate_count());
  EXPECT_EQ(kScroll, compositor_client_.last_scroll_offset());

  SendBeginFrame(host);
  EXPECT_EQ(1, compositor_client_.begin_frame_completion_count());
}

IN_PROC_BROWSER_TEST_F(
    SynchronousCompositorBrowserTest,
    DidChangeRootLayerScrollOffsetDrainsPendingAsyncBeginFrame) {
  SynchronousCompositorHost* host = SetUpFakeCompositorHost();
  host->SetBeginFrameMode(SynchronousCompositor::BeginFrameMode::kAsynchronous);
  constexpr gfx::PointF kRendererScroll(0.0f, 50.0f);
  constexpr gfx::PointF kBrowserScroll(0.0f, 300.0f);
  constexpr gfx::PointF kMatchingScroll(0.0f, 350.0f);

  // A draw is already coming, so BeginFrames don't wait.
  host->DidInvalidate();

  // The pending response keeps the browser's offset and isn't applied again by
  // the next BeginFrame.
  SendBeginFrame(host);
  SendBeginFrameResponse(
      host, NextRendererParams(kRendererScroll, /*need_invalidate_count=*/0));
  host->DidChangeRootLayerScrollOffset(kBrowserScroll);
  SendBeginFrame(host);
  ASSERT_EQ(1u, fake_compositor_.set_scroll_offsets().size());
  EXPECT_EQ(kBrowserScroll, fake_compositor_.set_scroll_offsets()[0]);
  EXPECT_EQ(kBrowserScroll, compositor_client_.last_scroll_offset());

  // No SetScroll when the pending response already has the browser's offset.
  SendBeginFrameResponse(
      host, NextRendererParams(kMatchingScroll, /*need_invalidate_count=*/0));
  host->DidChangeRootLayerScrollOffset(kMatchingScroll);
  FlushCompositorMojo(host);
  EXPECT_EQ(1u, fake_compositor_.set_scroll_offsets().size());
  EXPECT_EQ(kMatchingScroll, compositor_client_.last_scroll_offset());
}

// A browser scroll back to a pending response's offset still reaches the
// renderer when a newer renderer update has already superseded that response.
IN_PROC_BROWSER_TEST_F(
    SynchronousCompositorBrowserTest,
    DidChangeRootLayerScrollOffsetIgnoresStalePendingAsyncBeginFrame) {
  SynchronousCompositorHost* host = SetUpFakeCompositorHost();
  host->SetBeginFrameMode(SynchronousCompositor::BeginFrameMode::kAsynchronous);
  constexpr gfx::PointF kTopScroll(0.0f, 0.0f);
  constexpr gfx::PointF kNudgedScroll(0.0f, 30.0f);

  // A draw is already coming, so the BeginFrame doesn't wait.
  host->DidInvalidate();
  SendBeginFrame(host);

  // The renderer answers at the top, then scrolls and reports that with an
  // async UpdateState which lands first.
  blink::mojom::SyncCompositorCommonRendererParamsPtr stale_response =
      NextRendererParams(kTopScroll, /*need_invalidate_count=*/0);
  host->UpdateState(
      NextRendererParams(kNudgedScroll, /*need_invalidate_count=*/0));
  SendBeginFrameResponse(host, std::move(stale_response));

  host->DidChangeRootLayerScrollOffset(kTopScroll);
  FlushCompositorMojo(host);
  ASSERT_EQ(1u, fake_compositor_.set_scroll_offsets().size());
  EXPECT_EQ(kTopScroll, fake_compositor_.set_scroll_offsets()[0]);
}

IN_PROC_BROWSER_TEST_F(SynchronousCompositorBrowserTest,
                       AsyncBeginFrameWaitDoesNotHangWithoutResponse) {
  SynchronousCompositorHost* host = SetUpFakeCompositorHost();
  host->SetBeginFrameMode(SynchronousCompositor::BeginFrameMode::kAsynchronous);

  // The renderer goes away before responding to a pending async BeginFrame.
  host->DidInvalidate();
  SendBeginFrame(host);
  SimulateRendererGone(host);
  host->SetBeginFrameMode(SynchronousCompositor::BeginFrameMode::kSynchronous);
  EXPECT_EQ(0, compositor_client_.post_invalidate_count());
}

}  // namespace content
