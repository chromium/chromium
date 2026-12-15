// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/input/render_widget_host_input_event_router.h"

#include <limits>
#include <memory>
#include <vector>

#include "base/check_deref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/input/features.h"
#include "components/input/render_widget_targeter.h"
#include "components/viz/common/hit_test/hit_test_query.h"
#include "components/viz/host/host_frame_sink_manager.h"
#include "components/viz/test/host_frame_sink_manager_test_api.h"
#include "content/browser/compositor/surface_utils.h"
#include "content/browser/renderer_host/agent_scheduling_group_host.h"
#include "content/browser/renderer_host/cross_process_frame_connector.h"
#include "content/browser/renderer_host/frame_token_message_queue.h"
#include "content/browser/renderer_host/input/mouse_wheel_phase_handler.h"
#include "content/browser/renderer_host/input/touch_emulator_impl.h"
#include "content/browser/renderer_host/render_widget_host_factory.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_child_frame.h"
#include "content/browser/site_instance_group.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_image_transport_factory.h"
#include "content/test/mock_render_widget_host_delegate.h"
#include "content/test/test_render_view_host.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/viz/public/mojom/hit_test/input_target_client.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/synthetic_web_input_event_builders.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/mojom/input/touch_event.mojom.h"
#include "ui/base/mojom/menu_source_type.mojom.h"

#if defined(USE_AURA)
#include "ui/aura/test/aura_test_helper.h"
#include "ui/aura/test/test_screen.h"
#include "ui/aura/window_tree_host.h"
#include "ui/gfx/mojom/delegated_ink_point_renderer.mojom.h"
#endif  // defined(USE_AURA)

#if BUILDFLAG(IS_WIN)
#include "ui/display/win/test/scoped_screen_win.h"
#elif BUILDFLAG(IS_CHROMEOS)
#include "ui/display/test/test_screen.h"
#endif

namespace content {

namespace {

class MockFrameConnector : public CrossProcessFrameConnector {
 public:
  MockFrameConnector(RenderWidgetHostViewChildFrame* view,
                     RenderWidgetHostViewBase* parent_view,
                     RenderWidgetHostViewBase* root_view)
      : CrossProcessFrameConnector(nullptr),
        parent_view_(parent_view),
        root_view_(root_view) {
    view_ = view;
    view_->SetFrameConnector(this);
  }

  MockFrameConnector(const MockFrameConnector&) = delete;
  MockFrameConnector& operator=(const MockFrameConnector&) = delete;

  ~MockFrameConnector() override {
    if (view_) {
      view_->SetFrameConnector(nullptr);
      view_ = nullptr;
    }
  }

  RenderWidgetHostViewBase* GetParentRenderWidgetHostView() override {
    return parent_view_;
  }

  RenderWidgetHostViewBase* GetRootRenderWidgetHostView() override {
    return root_view_;
  }

  input::RenderWidgetHostViewInput* GetPinchZoomTarget() override {
    if (!is_surface_embed_) {
      return parent_view_ ? parent_view_->GetPinchZoomTarget() : nullptr;
    }
    if (should_handle_pinch_zoom_) {
      return view_;
    }
    return parent_view_ ? parent_view_->GetPinchZoomTarget() : root_view_;
  }

  void set_should_handle_pinch_zoom(bool should_handle) {
    should_handle_pinch_zoom_ = should_handle;
  }

  void set_is_surface_embed(bool is_surface_embed) {
    is_surface_embed_ = is_surface_embed;
  }

  void ClearViews() {
    parent_view_ = nullptr;
    root_view_ = nullptr;
  }

 private:
  raw_ptr<RenderWidgetHostViewBase> parent_view_ = nullptr;
  raw_ptr<RenderWidgetHostViewBase> root_view_ = nullptr;
  bool should_handle_pinch_zoom_ = false;
  bool is_surface_embed_ = true;
};

class StubHitTestQuery : public viz::HitTestQuery {
 public:
  StubHitTestQuery(RenderWidgetHostViewBase* hittest_result,
                   bool query_renderer,
                   gfx::PointF location_in_target = gfx::PointF())
      : HitTestQuery(std::nullopt),
        hittest_result_(hittest_result->GetWeakPtr()),
        query_renderer_(query_renderer),
        location_in_target_(location_in_target) {}
  ~StubHitTestQuery() override = default;

  viz::Target FindTargetForLocationStartingFromImpl(
      viz::EventSource event_source,
      const gfx::PointF& location,
      const viz::FrameSinkId& sink_id,
      bool is_location_relative_to_parent) const override {
    CHECK(hittest_result_);

    return {hittest_result_->GetFrameSinkId(), location_in_target_,
            viz::HitTestRegionFlags::kHitTestMouse |
                viz::HitTestRegionFlags::kHitTestTouch |
                viz::HitTestRegionFlags::kHitTestMine |
                (query_renderer_ ? viz::HitTestRegionFlags::kHitTestAsk : 0)};
  }

 private:
  base::WeakPtr<const RenderWidgetHostViewBase> hittest_result_;
  const bool query_renderer_;
  const gfx::PointF location_in_target_;
};

// The RenderWidgetHostInputEventRouter uses the root RWHV for hittesting, so
// here we stub out the hittesting logic so we can control which RWHV will be
// the result of a hittest by the RWHIER. Note that since the hittesting is
// stubbed out, the event coordinates and view bounds are irrelevant for these
// tests.
class MockRootRenderWidgetHostView : public TestRenderWidgetHostView {
 public:
  MockRootRenderWidgetHostView(RenderWidgetHost* rwh)
      : TestRenderWidgetHostView(rwh) {}
  ~MockRootRenderWidgetHostView() override = default;

  bool TransformPointToCoordSpaceForView(
      const gfx::PointF& point,
      input::RenderWidgetHostViewInput* target_view,
      gfx::PointF* transformed_point) override {
    if (transform_should_fail_ && target_view != this) {
      // Simulates HitTestQuery::TransformLocationForTarget() returning false
      // because a (compromised) embedding renderer submitted a
      // HitTestRegionList that omits the child OOPIF's FrameSinkId.
      return false;
    }
    if (target_view == this) {
      *transformed_point = point;
    } else {
      *transformed_point = point - offset_;
    }
    return true;
  }

  bool TransformPointToLocalCoordSpace(
      const gfx::PointF& point,
      const viz::FrameSinkId& original_frame_sink_id,
      gfx::PointF* transformed_point) override {
    *transformed_point = point + offset_;
    return true;
  }

  void SetOffset(const gfx::Vector2dF& offset) { offset_ = offset; }
  void SetTransformShouldFail(bool fail) { transform_should_fail_ = fail; }

  void ProcessMouseEvent(const blink::WebMouseEvent& event,
                         const ui::LatencyInfo& latency) override {
    last_mouse_event_seen_ = event.GetType();
    if (event.GetType() == blink::WebInputEvent::Type::kMouseUp) {
      ++mouse_up_count_;
    }
    TestRenderWidgetHostView::ProcessMouseEvent(event, latency);
  }
  void ProcessGestureEvent(const blink::WebGestureEvent& event,
                           const ui::LatencyInfo&) override {
    last_gesture_seen_ = event.GetType();
  }

  void GestureEventAck(
      const blink::WebGestureEvent& event,
      blink::mojom::InputEventResultSource ack_source,
      blink::mojom::InputEventResultState ack_result) override {
    last_gesture_ack_result_ = ack_result;
    TestRenderWidgetHostView::GestureEventAck(event, ack_source, ack_result);
  }

  std::optional<blink::mojom::InputEventResultState> last_gesture_ack_result()
      const {
    return last_gesture_ack_result_;
  }

  void ProcessTouchEvent(const blink::WebTouchEvent& touch,
                         const ui::LatencyInfo& latency) override {
    TestRenderWidgetHostView::ProcessTouchEvent(touch, latency);
    if (on_process_touch_event_callback_) {
      on_process_touch_event_callback_.Run(touch);
    }
  }

  void set_on_process_touch_event_callback(
      base::RepeatingCallback<void(const blink::WebTouchEvent&)> callback) {
    on_process_touch_event_callback_ = std::move(callback);
  }

  void OnAutoscrollTargetResolved(bool success) override {
    autoscroll_target_resolved_result_ = success;
    if (on_autoscroll_target_resolved_callback_) {
      std::move(on_autoscroll_target_resolved_callback_).Run();
    }
    TestRenderWidgetHostView::OnAutoscrollTargetResolved(success);
  }

  void set_on_autoscroll_target_resolved_callback(base::OnceClosure callback) {
    on_autoscroll_target_resolved_callback_ = std::move(callback);
  }

  std::optional<bool> autoscroll_target_resolved_result() const {
    return autoscroll_target_resolved_result_;
  }

  blink::WebInputEvent::Type last_mouse_event_seen() const {
    return last_mouse_event_seen_;
  }

  void ProcessAckedTouchEvent(
      const input::TouchEventWithLatencyInfo& touch,
      blink::mojom::InputEventResultState ack_result) override {
    unique_id_for_last_touch_ack_ = touch.event.unique_touch_event_id;
    if (on_process_acked_touch_event_callback_) {
      std::move(on_process_acked_touch_event_callback_).Run();
    }
  }

  void set_on_process_acked_touch_event_callback(base::OnceClosure callback) {
    on_process_acked_touch_event_callback_ = std::move(callback);
  }

  viz::FrameSinkId GetRootFrameSinkId() override { return GetFrameSinkId(); }

  blink::WebInputEvent::Type last_gesture_seen() { return last_gesture_seen_; }
  uint32_t last_id_for_touch_ack() { return unique_id_for_last_touch_ack_; }
  int mouse_up_count() const { return mouse_up_count_; }

  input::RenderInputRouter* GetViewRenderInputRouter() override {
    if (force_null_rir_) {
      return nullptr;
    }
    return TestRenderWidgetHostView::GetViewRenderInputRouter();
  }

  void set_force_null_rir(bool force) { force_null_rir_ = force; }

  void SetHittestResult(RenderWidgetHostViewBase* result_view,
                        bool query_renderer,
                        gfx::PointF location_in_target = gfx::PointF()) {
    DCHECK(GetHostFrameSinkManager());

    viz::DisplayHitTestQueryMap hit_test_map;
    hit_test_map[GetFrameSinkId()] = std::make_unique<StubHitTestQuery>(
        result_view, query_renderer, location_in_target);

    viz::HostFrameSinkManagerTestApi(GetHostFrameSinkManager())
        .SetDisplayHitTestQuery(std::move(hit_test_map));
  }

  MouseWheelPhaseHandler* GetMouseWheelPhaseHandler() override {
    return mouse_wheel_phase_handler_.get();
  }

  MouseWheelPhaseHandler* EnableMouseWheelPhaseHandler() {
    mouse_wheel_phase_handler_ = std::make_unique<MouseWheelPhaseHandler>(this);
    return mouse_wheel_phase_handler_.get();
  }

  void Reset() {
    last_gesture_seen_ = blink::WebInputEvent::Type::kUndefined;
    last_mouse_event_seen_ = blink::WebInputEvent::Type::kUndefined;
    mouse_up_count_ = 0;
  }

 private:
  std::unique_ptr<MouseWheelPhaseHandler> mouse_wheel_phase_handler_;
  blink::WebInputEvent::Type last_gesture_seen_ =
      blink::WebInputEvent::Type::kUndefined;
  std::optional<blink::mojom::InputEventResultState> last_gesture_ack_result_;
  blink::WebInputEvent::Type last_mouse_event_seen_ =
      blink::WebInputEvent::Type::kUndefined;
  int mouse_up_count_ = 0;
  uint32_t unique_id_for_last_touch_ack_ = 0;
  bool force_null_rir_ = false;
  bool transform_should_fail_ = false;
  std::optional<bool> autoscroll_target_resolved_result_;
  gfx::Vector2dF offset_;
  base::RepeatingCallback<void(const blink::WebTouchEvent&)>
      on_process_touch_event_callback_;
  base::OnceClosure on_process_acked_touch_event_callback_;
  base::OnceClosure on_autoscroll_target_resolved_callback_;
};

class MockInputTargetClient : public viz::mojom::InputTargetClient {
 public:
  explicit MockInputTargetClient(
      mojo::PendingReceiver<viz::mojom::InputTargetClient> pending_receiver)
      : receiver_(this, std::move(pending_receiver)) {}
  ~MockInputTargetClient() override = default;

  // viz::mojom::InputTargetClient:
  void FrameSinkIdAt(const gfx::PointF& point,
                     const uint64_t trace_id,
                     FrameSinkIdAtCallback callback) override {
    last_point_ = point;
    if (forward_callback_) {
      std::move(forward_callback_).Run(std::move(callback));
    } else if (callback) {
      std::move(callback).Run(viz::FrameSinkId(), point);
    }
  }

  gfx::PointF last_point_;
  base::OnceCallback<void(FrameSinkIdAtCallback)> forward_callback_;
  mojo::Receiver<viz::mojom::InputTargetClient> receiver_;
};

class RecordingTouchEmulatorClient : public input::TouchEmulatorClient {
 public:
  void SetEmulator(TouchEmulatorImpl* emulator) { emulator_ = emulator; }

  void ForwardEmulatedGestureEvent(
      const blink::WebGestureEvent& event) override {
    gesture_events_.push_back(event);
  }

  void ForwardEmulatedTouchEvent(
      const blink::WebTouchEvent& event,
      input::RenderWidgetHostViewInput* target) override {
    touch_events_.push_back(event);
    emulator_->HandleTouchEventAck(
        event, blink::mojom::InputEventResultState::kNoConsumerExists);
  }

  void SetCursor(const ui::Cursor& cursor) override {}

  void ShowContextMenuAtPoint(
      const gfx::Point& point,
      const ui::mojom::MenuSourceType source_type,
      input::RenderWidgetHostViewInput* target) override {}

  const std::vector<blink::WebTouchEvent>& touch_events() const {
    return touch_events_;
  }

  const std::vector<blink::WebGestureEvent>& gesture_events() const {
    return gesture_events_;
  }

 private:
  raw_ptr<TouchEmulatorImpl> emulator_ = nullptr;
  std::vector<blink::WebTouchEvent> touch_events_;
  std::vector<blink::WebGestureEvent> gesture_events_;
};

class MockChildRenderWidgetHostView
    : public TestRenderWidgetHostViewChildFrame {
 public:
  explicit MockChildRenderWidgetHostView(RenderWidgetHost* rwh)
      : TestRenderWidgetHostViewChildFrame(rwh) {}
  ~MockChildRenderWidgetHostView() override = default;

  void ProcessMouseEvent(const blink::WebMouseEvent& event,
                         const ui::LatencyInfo& latency) override {
    TestRenderWidgetHostViewChildFrame::ProcessMouseEvent(event, latency);
    if (on_process_mouse_event_callback_) {
      on_process_mouse_event_callback_.Run(event);
    }
  }

  void ProcessTouchEvent(const blink::WebTouchEvent& event,
                         const ui::LatencyInfo& latency) override {
    TestRenderWidgetHostViewChildFrame::ProcessTouchEvent(event, latency);
    if (on_process_touch_event_callback_) {
      on_process_touch_event_callback_.Run(event);
    }
  }

  void set_on_process_mouse_event_callback(
      base::RepeatingCallback<void(const blink::WebMouseEvent&)> callback) {
    on_process_mouse_event_callback_ = std::move(callback);
  }

  void set_on_process_touch_event_callback(
      base::RepeatingCallback<void(const blink::WebTouchEvent&)> callback) {
    on_process_touch_event_callback_ = std::move(callback);
  }

 private:
  base::RepeatingCallback<void(const blink::WebMouseEvent&)>
      on_process_mouse_event_callback_;
  base::RepeatingCallback<void(const blink::WebTouchEvent&)>
      on_process_touch_event_callback_;
};

}  // namespace

class RenderWidgetHostInputEventRouterTest : public testing::Test {
 public:
  RenderWidgetHostInputEventRouterTest(
      const RenderWidgetHostInputEventRouterTest&) = delete;
  RenderWidgetHostInputEventRouterTest& operator=(
      const RenderWidgetHostInputEventRouterTest&) = delete;

 protected:
  RenderWidgetHostInputEventRouterTest() = default;

  input::RenderWidgetHostInputEventRouter* rwhier() {
    return delegate_->GetInputEventRouter();
  }

  input::RenderWidgetHostViewInput* mouse_capture_target() {
    return rwhier()->mouse_capture_target_;
  }

  input::RenderWidgetHostViewInput* last_mouse_down_target() {
    return rwhier()->last_mouse_down_target_;
  }

  input::RenderWidgetHostViewInput* additional_mouse_up_target() {
    return rwhier()->additional_mouse_up_target_;
  }

  input::RenderWidgetHostViewInput* last_emulated_event_root_view() {
    return rwhier()->last_emulated_event_root_view_;
  }

  // testing::Test:
  void SetUp() override {
    browser_context_ = std::make_unique<TestBrowserContext>();
    delegate_ = std::make_unique<MockRenderWidgetHostDelegate>();

// ImageTransportFactory doesn't exist on Android. This is needed to create
// a RenderWidgetHostViewChildFrame in the test.
#if !BUILDFLAG(IS_ANDROID)
    ImageTransportFactory::SetFactory(
        std::make_unique<TestImageTransportFactory>());
#endif

    delegate_->CreateInputEventRouter();

    process_host_root_ =
        std::make_unique<MockRenderProcessHost>(browser_context_.get());
    site_instance_group_root_ =
        base::WrapRefCounted(SiteInstanceGroup::CreateForTesting(
            browser_context_.get(), process_host_root_.get()));
    auto routing_id = process_host_root_->GetNextRoutingID();
    widget_host_root_ = RenderWidgetHostFactory::Create(
        /*frame_tree=*/nullptr, delegate_.get(),
        RenderWidgetHostImpl::DefaultFrameSinkId(*site_instance_group_root_,
                                                 routing_id),
        site_instance_group_root_->GetSafeRef(), routing_id,
        /*hidden=*/false, /*renderer_initiated_creation=*/false);
    widget_host_root_->SetViewIsFrameSinkIdOwner(true);

    mojo::AssociatedRemote<blink::mojom::WidgetHost> blink_widget_host;
    mojo::AssociatedRemote<blink::mojom::Widget> blink_widget;
    auto blink_widget_receiver =
        blink_widget.BindNewEndpointAndPassDedicatedReceiver();
    widget_host_root_->BindWidgetInterfaces(
        blink_widget_host.BindNewEndpointAndPassDedicatedReceiver(),
        blink_widget.Unbind());

    mojo::AssociatedRemote<blink::mojom::FrameWidgetHost> frame_widget_host;
    mojo::AssociatedRemote<blink::mojom::FrameWidget> frame_widget;
    auto frame_widget_receiver =
        frame_widget.BindNewEndpointAndPassDedicatedReceiver();
    widget_host_root_->BindFrameWidgetInterfaces(
        frame_widget_host.BindNewEndpointAndPassDedicatedReceiver(),
        frame_widget.Unbind());

    view_root_ =
        std::make_unique<MockRootRenderWidgetHostView>(widget_host_root_.get());

    // We need to set up a comm pipe, or else the targeter will crash when it
    // tries to query the renderer. It doesn't matter that the pipe isn't
    // connected on the other end, as we really don't want it to respond
    // anyways.
    mojo::Remote<viz::mojom::InputTargetClient> input_target_client;
    input_target_client_root_ = std::make_unique<MockInputTargetClient>(
        input_target_client.BindNewPipeAndPassReceiver());
    widget_host_root_->GetRenderInputRouter()->SetInputTargetClientForTesting(
        std::move(input_target_client));

    EXPECT_EQ(view_root_.get(),
              rwhier()->FindViewFromFrameSinkId(view_root_->GetFrameSinkId()));
  }

  struct ChildViewState {
    std::unique_ptr<MockRenderProcessHost> process_host;
    scoped_refptr<SiteInstanceGroup> site_instance_group;
    std::unique_ptr<RenderWidgetHostImpl> widget_host;
    std::unique_ptr<MockChildRenderWidgetHostView> view;
    std::unique_ptr<MockFrameConnector> frame_connector;

    ChildViewState() = default;
    ChildViewState(ChildViewState&&) = default;
    ~ChildViewState() { process_host->Cleanup(); }
  };

  ChildViewState MakeChildView(RenderWidgetHostViewBase* parent_view) {
    ChildViewState child;

    child.process_host =
        std::make_unique<MockRenderProcessHost>(browser_context_.get());
    child.site_instance_group =
        base::WrapRefCounted(SiteInstanceGroup::CreateForTesting(
            site_instance_group_root_.get(), child.process_host.get()));
    auto routing_id = child.process_host->GetNextRoutingID();
    child.widget_host = RenderWidgetHostFactory::Create(
        /*frame_tree=*/nullptr, delegate_.get(),
        RenderWidgetHostImpl::DefaultFrameSinkId(*child.site_instance_group,
                                                 routing_id),
        child.site_instance_group->GetSafeRef(), routing_id,
        /*hidden=*/false, /*renderer_initiated_creation=*/false);
    child.widget_host->SetViewIsFrameSinkIdOwner(true);
    child.view = std::make_unique<MockChildRenderWidgetHostView>(
        child.widget_host.get());
    child.frame_connector = std::make_unique<MockFrameConnector>(
        child.view.get(), parent_view, view_root_.get());

    EXPECT_EQ(child.view.get(),
              rwhier()->FindViewFromFrameSinkId(child.view->GetFrameSinkId()));

    return child;
  }

  struct RootViewState {
    std::unique_ptr<MockRenderProcessHost> process_host;
    scoped_refptr<SiteInstanceGroup> site_instance_group;
    std::unique_ptr<RenderWidgetHostImpl> widget_host;
    std::unique_ptr<MockRootRenderWidgetHostView> view;
    std::unique_ptr<MockInputTargetClient> input_target_client;

    RootViewState() = default;
    RootViewState(RootViewState&&) = default;
    ~RootViewState() {
      input_target_client.reset();
      view.reset();
      widget_host.reset();
      if (process_host) {
        process_host->Cleanup();
      }
      site_instance_group.reset();
      process_host.reset();
    }
  };

  RootViewState MakeRootView() {
    RootViewState root;
    root.process_host =
        std::make_unique<MockRenderProcessHost>(browser_context_.get());
    root.site_instance_group =
        base::WrapRefCounted(SiteInstanceGroup::CreateForTesting(
            browser_context_.get(), root.process_host.get()));
    auto routing_id = root.process_host->GetNextRoutingID();
    root.widget_host = RenderWidgetHostFactory::Create(
        /*frame_tree=*/nullptr, delegate_.get(),
        RenderWidgetHostImpl::DefaultFrameSinkId(*root.site_instance_group,
                                                 routing_id),
        root.site_instance_group->GetSafeRef(), routing_id,
        /*hidden=*/false, /*renderer_initiated_creation=*/false);
    root.widget_host->SetViewIsFrameSinkIdOwner(true);

    mojo::AssociatedRemote<blink::mojom::WidgetHost> blink_widget_host;
    mojo::AssociatedRemote<blink::mojom::Widget> blink_widget;
    auto blink_widget_receiver =
        blink_widget.BindNewEndpointAndPassDedicatedReceiver();
    root.widget_host->BindWidgetInterfaces(
        blink_widget_host.BindNewEndpointAndPassDedicatedReceiver(),
        blink_widget.Unbind());

    mojo::AssociatedRemote<blink::mojom::FrameWidgetHost> frame_widget_host;
    mojo::AssociatedRemote<blink::mojom::FrameWidget> frame_widget;
    auto frame_widget_receiver =
        frame_widget.BindNewEndpointAndPassDedicatedReceiver();
    root.widget_host->BindFrameWidgetInterfaces(
        frame_widget_host.BindNewEndpointAndPassDedicatedReceiver(),
        frame_widget.Unbind());

    root.view =
        std::make_unique<MockRootRenderWidgetHostView>(root.widget_host.get());

    mojo::Remote<viz::mojom::InputTargetClient> input_target_client;
    root.input_target_client = std::make_unique<MockInputTargetClient>(
        input_target_client.BindNewPipeAndPassReceiver());
    root.widget_host->GetRenderInputRouter()->SetInputTargetClientForTesting(
        std::move(input_target_client));

    EXPECT_EQ(root.view.get(),
              rwhier()->FindViewFromFrameSinkId(root.view->GetFrameSinkId()));
    return root;
  }

  void TearDown() override {
    view_root_.reset();
    widget_host_root_.reset();
    process_host_root_->Cleanup();
    site_instance_group_root_.reset();
    process_host_root_.reset();
    delegate_.reset();

    base::RunLoop().RunUntilIdle();

#if !BUILDFLAG(IS_ANDROID)
    ImageTransportFactory::Terminate();
#endif
  }

  input::RenderWidgetHostViewInput* touch_target() {
    return rwhier()->touch_target_;
  }
  input::RenderWidgetHostViewInput* touchscreen_gesture_target() {
    return rwhier()->touchscreen_gesture_target_.get();
  }
  void SetTouchscreenGestureTarget(input::RenderWidgetHostViewInput* target) {
    rwhier()->SetTouchscreenGestureTarget(target, /*moved_recently=*/false,
                                          /*moved_recently_for_iov2=*/false);
  }
  void DispatchTouchscreenGestureEvent(input::RenderWidgetHostViewInput* target,
                                       const blink::WebGestureEvent& event) {
    rwhier()->DispatchTouchscreenGestureEvent(
        view_root_.get(), target, event, ui::LatencyInfo(),
        event.PositionInWidget(), /*is_emulated=*/true);
  }
  input::RenderWidgetHostViewInput* bubbling_gesture_scroll_origin() {
    return rwhier()->bubbling_gesture_scroll_origin_;
  }
  input::RenderWidgetHostViewInput* bubbling_gesture_scroll_target() {
    return rwhier()->bubbling_gesture_scroll_target_;
  }
  input::RenderWidgetHostViewInput* wheel_target() {
    return rwhier()->wheel_target_;
  }
  input::RenderWidgetHostViewInput* last_fling_start_target() {
    return rwhier()->last_fling_start_target_;
  }

  void TestSendNewGestureWhileBubbling(
      TestRenderWidgetHostViewChildFrame* bubbling_origin,
      RenderWidgetHostViewBase* gesture_target,
      bool should_cancel);

  void FlushInkRenderer() { delegate_->FlushInkRenderer(); }

  BrowserTaskEnvironment task_environment_;

  std::unique_ptr<MockRenderWidgetHostDelegate> delegate_;
  std::unique_ptr<BrowserContext> browser_context_;

  std::unique_ptr<MockRenderProcessHost> process_host_root_;
  scoped_refptr<SiteInstanceGroup> site_instance_group_root_;
  std::unique_ptr<RenderWidgetHostImpl> widget_host_root_;
  std::unique_ptr<MockRootRenderWidgetHostView> view_root_;
  std::unique_ptr<MockInputTargetClient> input_target_client_root_;
};

// Regression test for crbug.com/537416055. Injected touch points and
// synthesized gestures use root-view coordinates.
TEST_F(RenderWidgetHostInputEventRouterTest,
       InjectedTouchCoordinatesAreInRootSpace) {
  ChildViewState child = MakeChildView(view_root_.get());
  constexpr gfx::Vector2dF kChildOffset(80, 100);
  constexpr gfx::PointF kPointInChild(200, 180);
  constexpr gfx::PointF kPointInRoot(280, 280);
  view_root_->SetOffset(kChildOffset);
  EXPECT_EQ(child.view->TransformPointToRootCoordSpaceF(kPointInChild),
            kPointInRoot);

  RecordingTouchEmulatorClient client;
  TouchEmulatorImpl emulator(&client, 1.0f);
  client.SetEmulator(&emulator);
  emulator.SetDoubleTapSupportForPageEnabled(false);
  emulator.Enable(input::TouchEmulator::Mode::kInjectingTouchEvents,
                  ui::GestureProviderConfigType::GENERIC_MOBILE);

  blink::WebTouchEvent touch_start(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_start.touches_length = 1;
  touch_start.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_start.touches[0].SetPositionInWidget(kPointInRoot);
  emulator.InjectTouchEvent(touch_start, child.view.get(), base::OnceClosure());

  blink::WebTouchEvent touch_end = touch_start;
  touch_end.SetType(blink::WebInputEvent::Type::kTouchEnd);
  touch_end.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  emulator.InjectTouchEvent(touch_end, child.view.get(), base::OnceClosure());

  ASSERT_EQ(2u, client.touch_events().size());
  EXPECT_EQ(client.touch_events()[0].touches[0].PositionInWidget(),
            kPointInRoot);
  EXPECT_EQ(client.touch_events()[1].touches[0].PositionInWidget(),
            kPointInRoot);

  const blink::WebGestureEvent* tap = nullptr;
  for (const auto& gesture : client.gesture_events()) {
    if (gesture.GetType() == blink::WebInputEvent::Type::kGestureTap) {
      tap = &gesture;
      break;
    }
  }
  ASSERT_TRUE(tap);
  EXPECT_EQ(tap->PositionInWidget(), kPointInRoot);
  emulator.Disable();
}

// Regression coverage for crbug.com/537416055: both events in the touch
// sequence must continue to route through the target root view.
TEST_F(RenderWidgetHostInputEventRouterTest, EmulatedTouchUsesTargetRootView) {
  ChildViewState child = MakeChildView(view_root_.get());
  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;

  rwhier()->ForwardEmulatedTouchEvent(touch_event, child.view.get());

  EXPECT_EQ(view_root_.get(), last_emulated_event_root_view());

  touch_event.SetType(blink::WebInputEvent::Type::kTouchEnd);
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  touch_event.unique_touch_event_id = 2;
  rwhier()->ForwardEmulatedTouchEvent(touch_event, child.view.get());

  EXPECT_EQ(view_root_.get(), last_emulated_event_root_view());
}

// Emulated multi-touch sequences must keep |touch_target_| alive until all
// fingers are released, and then clear it so subsequent touch sequences route
// to their new target view.
TEST_F(RenderWidgetHostInputEventRouterTest,
       EmulatedMultiTouchReleasesTargetAfterAllTouchesEnd) {
  ChildViewState child = MakeChildView(view_root_.get());

  // First finger down on root view.
  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;
  rwhier()->ForwardEmulatedTouchEvent(touch_event, view_root_.get());
  EXPECT_EQ(view_root_.get(), touch_target());

  // Second finger down on root view.
  touch_event.touches_length = 2;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateStationary;
  touch_event.touches[1].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 2;
  rwhier()->ForwardEmulatedTouchEvent(touch_event, view_root_.get());
  EXPECT_EQ(view_root_.get(), touch_target());

  // First finger up keeps |touch_target_| alive.
  touch_event.SetType(blink::WebInputEvent::Type::kTouchEnd);
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  touch_event.touches[1].state = blink::WebTouchPoint::State::kStateStationary;
  touch_event.unique_touch_event_id = 3;
  rwhier()->ForwardEmulatedTouchEvent(touch_event, view_root_.get());
  EXPECT_EQ(view_root_.get(), touch_target());

  // Second finger up ends the sequence and releases |touch_target_|.
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  touch_event.unique_touch_event_id = 4;
  rwhier()->ForwardEmulatedTouchEvent(touch_event, view_root_.get());
  EXPECT_EQ(nullptr, touch_target());

  // A subsequent emulated touch sequence targeting another view must route to
  // the new view instead of the previous target.
  touch_event.SetType(blink::WebInputEvent::Type::kTouchStart);
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 5;
  rwhier()->ForwardEmulatedTouchEvent(touch_event, child.view.get());
  EXPECT_EQ(child.view.get(), touch_target());

  touch_event.SetType(blink::WebInputEvent::Type::kTouchEnd);
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  touch_event.unique_touch_event_id = 6;
  rwhier()->ForwardEmulatedTouchEvent(touch_event, child.view.get());
  EXPECT_EQ(nullptr, touch_target());
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchscreenPinchCanTargetEmbeddedView) {
  ChildViewState child = MakeChildView(view_root_.get());
  blink::WebGestureEvent pinch_begin(
      blink::WebInputEvent::Type::kGesturePinchBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  pinch_begin.SetPositionInWidget(gfx::PointF(10, 10));

  EXPECT_EQ(blink::mojom::InputEventResultState::kConsumed,
            child.view->FilterInputEvent(pinch_begin));

  child.frame_connector->set_should_handle_pinch_zoom(true);
  child.view->GetViewRenderInputRouter()
      ->input_router()
      ->ForceSetTouchActionAuto();
  SetTouchscreenGestureTarget(child.view.get());

  EXPECT_EQ(blink::mojom::InputEventResultState::kNotConsumed,
            child.view->FilterInputEvent(pinch_begin));
  DispatchTouchscreenGestureEvent(child.view.get(), pinch_begin);

  EXPECT_EQ(blink::WebInputEvent::Type::kGesturePinchBegin,
            child.view->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGesturePinchBegin,
            view_root_->last_gesture_seen());
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchpadPinchCanTargetEmbeddedView) {
  ChildViewState child = MakeChildView(view_root_.get());
  blink::WebGestureEvent pinch_begin(
      blink::WebInputEvent::Type::kGesturePinchBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchpad);

  EXPECT_EQ(view_root_.get(), child.view->GetPinchZoomTarget());
  EXPECT_EQ(blink::mojom::InputEventResultState::kConsumed,
            child.view->FilterInputEvent(pinch_begin));

  child.frame_connector->set_should_handle_pinch_zoom(true);

  EXPECT_EQ(child.view.get(), child.view->GetPinchZoomTarget());
  EXPECT_EQ(blink::mojom::InputEventResultState::kNotConsumed,
            child.view->FilterInputEvent(pinch_begin));
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchscreenPinchDefaultsToRootView) {
  ChildViewState middle = MakeChildView(view_root_.get());
  ChildViewState inner = MakeChildView(middle.view.get());
  blink::WebGestureEvent pinch_begin(
      blink::WebInputEvent::Type::kGesturePinchBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  pinch_begin.SetPositionInWidget(gfx::PointF(10, 10));

  inner.view->GetViewRenderInputRouter()
      ->input_router()
      ->ForceSetTouchActionAuto();
  SetTouchscreenGestureTarget(inner.view.get());
  DispatchTouchscreenGestureEvent(inner.view.get(), pinch_begin);

  EXPECT_EQ(blink::WebInputEvent::Type::kGesturePinchBegin,
            view_root_->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGesturePinchBegin,
            middle.view->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGesturePinchBegin,
            inner.view->last_gesture_seen());
}

TEST_F(RenderWidgetHostInputEventRouterTest, TouchpadPinchDefaultsToRootView) {
  ChildViewState middle = MakeChildView(view_root_.get());
  ChildViewState inner = MakeChildView(middle.view.get());
  blink::WebGestureEvent pinch_begin(
      blink::WebInputEvent::Type::kGesturePinchBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchpad);

  EXPECT_EQ(view_root_.get(), inner.view->GetPinchZoomTarget());
  EXPECT_EQ(blink::mojom::InputEventResultState::kConsumed,
            middle.view->FilterInputEvent(pinch_begin));
  EXPECT_EQ(blink::mojom::InputEventResultState::kConsumed,
            inner.view->FilterInputEvent(pinch_begin));
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchscreenPinchInOopifTargetsEmbeddedView) {
  ChildViewState embedded = MakeChildView(view_root_.get());
  embedded.frame_connector->set_should_handle_pinch_zoom(true);
  ChildViewState oopif = MakeChildView(embedded.view.get());
  oopif.frame_connector->set_is_surface_embed(false);
  blink::WebGestureEvent pinch_begin(
      blink::WebInputEvent::Type::kGesturePinchBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  pinch_begin.SetPositionInWidget(gfx::PointF(10, 10));

  oopif.view->GetViewRenderInputRouter()
      ->input_router()
      ->ForceSetTouchActionAuto();
  SetTouchscreenGestureTarget(oopif.view.get());
  DispatchTouchscreenGestureEvent(oopif.view.get(), pinch_begin);

  EXPECT_EQ(blink::WebInputEvent::Type::kGesturePinchBegin,
            embedded.view->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGesturePinchBegin,
            oopif.view->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGesturePinchBegin,
            view_root_->last_gesture_seen());

  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          0.f, 10.f, blink::WebGestureDevice::kTouchscreen);
  EXPECT_TRUE(rwhier()->BubbleScrollEvent(embedded.view.get(), oopif.view.get(),
                                          scroll_begin));
  EXPECT_EQ(oopif.view.get(), bubbling_gesture_scroll_origin());
  EXPECT_EQ(embedded.view.get(), bubbling_gesture_scroll_target());

  blink::WebGestureEvent pinch_end(pinch_begin);
  pinch_end.SetType(blink::WebInputEvent::Type::kGesturePinchEnd);
  DispatchTouchscreenGestureEvent(oopif.view.get(), pinch_end);

  blink::WebGestureEvent scroll_end(scroll_begin);
  scroll_end.SetType(blink::WebInputEvent::Type::kGestureScrollEnd);
  EXPECT_TRUE(rwhier()->BubbleScrollEvent(embedded.view.get(), oopif.view.get(),
                                          scroll_end));
  EXPECT_EQ(nullptr, bubbling_gesture_scroll_origin());
  EXPECT_EQ(nullptr, bubbling_gesture_scroll_target());
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchpadPinchInOopifTargetsEmbeddedView) {
  ChildViewState embedded = MakeChildView(view_root_.get());
  embedded.frame_connector->set_should_handle_pinch_zoom(true);
  ChildViewState oopif = MakeChildView(embedded.view.get());
  oopif.frame_connector->set_is_surface_embed(false);
  blink::WebGestureEvent pinch_begin(
      blink::WebInputEvent::Type::kGesturePinchBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchpad);

  EXPECT_EQ(blink::mojom::InputEventResultState::kConsumed,
            oopif.view->FilterInputEvent(pinch_begin));
  EXPECT_EQ(blink::mojom::InputEventResultState::kNotConsumed,
            embedded.view->FilterInputEvent(pinch_begin));
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchscreenPinchTargetsNearestOptedInEmbeddedView) {
  ChildViewState outer = MakeChildView(view_root_.get());
  outer.frame_connector->set_should_handle_pinch_zoom(true);
  ChildViewState middle = MakeChildView(outer.view.get());
  middle.frame_connector->set_should_handle_pinch_zoom(true);
  ChildViewState inner = MakeChildView(middle.view.get());
  ChildViewState oopif = MakeChildView(inner.view.get());
  oopif.frame_connector->set_is_surface_embed(false);
  blink::WebGestureEvent pinch_begin(
      blink::WebInputEvent::Type::kGesturePinchBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  pinch_begin.SetPositionInWidget(gfx::PointF(10, 10));

  oopif.view->GetViewRenderInputRouter()
      ->input_router()
      ->ForceSetTouchActionAuto();
  SetTouchscreenGestureTarget(oopif.view.get());
  DispatchTouchscreenGestureEvent(oopif.view.get(), pinch_begin);

  EXPECT_EQ(blink::WebInputEvent::Type::kGesturePinchBegin,
            middle.view->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGesturePinchBegin,
            outer.view->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGesturePinchBegin,
            inner.view->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGesturePinchBegin,
            view_root_->last_gesture_seen());
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchpadPinchTargetsNearestOptedInEmbeddedView) {
  ChildViewState outer = MakeChildView(view_root_.get());
  outer.frame_connector->set_should_handle_pinch_zoom(true);
  ChildViewState middle = MakeChildView(outer.view.get());
  middle.frame_connector->set_should_handle_pinch_zoom(true);
  ChildViewState inner = MakeChildView(middle.view.get());
  ChildViewState oopif = MakeChildView(inner.view.get());
  oopif.frame_connector->set_is_surface_embed(false);
  blink::WebGestureEvent pinch_begin(
      blink::WebInputEvent::Type::kGesturePinchBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchpad);

  EXPECT_EQ(middle.view.get(), oopif.view->GetPinchZoomTarget());
  EXPECT_EQ(blink::mojom::InputEventResultState::kConsumed,
            oopif.view->FilterInputEvent(pinch_begin));
  EXPECT_EQ(blink::mojom::InputEventResultState::kNotConsumed,
            middle.view->FilterInputEvent(pinch_begin));
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchscreenPinchIsFilteredWithoutFrameConnector) {
  ChildViewState child = MakeChildView(view_root_.get());
  child.view->SetFrameConnector(nullptr);
  blink::WebGestureEvent pinch_begin(
      blink::WebInputEvent::Type::kGesturePinchBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);

  EXPECT_EQ(blink::mojom::InputEventResultState::kConsumed,
            child.view->FilterInputEvent(pinch_begin));
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchpadPinchIsFilteredWithoutFrameConnector) {
  ChildViewState child = MakeChildView(view_root_.get());
  child.view->SetFrameConnector(nullptr);
  blink::WebGestureEvent pinch_begin(
      blink::WebInputEvent::Type::kGesturePinchBegin,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchpad);

  EXPECT_EQ(nullptr, child.view->GetPinchZoomTarget());
  EXPECT_EQ(blink::mojom::InputEventResultState::kConsumed,
            child.view->FilterInputEvent(pinch_begin));
}

// Make sure that when a touch scroll crosses out of the area for a
// RenderWidgetHostView, the RenderWidgetHostInputEventRouter continues to
// route gesture events to the same RWHV until the end of the gesture.
// See crbug.com/739831
TEST_F(RenderWidgetHostInputEventRouterTest,
       DoNotChangeTargetViewDuringTouchScrollGesture) {
  ChildViewState child = MakeChildView(view_root_.get());
  // Simulate the touch and gesture events produced from scrolling on a
  // touchscreen.

  // We start the touch in the area for |child.view|.
  view_root_->SetHittestResult(child.view.get(), false);

  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), touch_target());

  blink::WebGestureEvent gesture_event(
      blink::WebInputEvent::Type::kGestureTapDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  gesture_event.unique_touch_event_id = touch_event.unique_touch_event_id;

  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), touchscreen_gesture_target());
  EXPECT_EQ(blink::WebInputEvent::Type::kGestureTapDown,
            child.view->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGestureTapDown,
            view_root_->last_gesture_seen());

  touch_event.SetType(blink::WebInputEvent::Type::kTouchMove);
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateMoved;
  touch_event.unique_touch_event_id += 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());

  gesture_event.SetType(blink::WebInputEvent::Type::kGestureTapCancel);
  gesture_event.unique_touch_event_id = touch_event.unique_touch_event_id;
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());

  gesture_event.SetType(blink::WebInputEvent::Type::kGestureScrollBegin);
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());

  gesture_event.SetType(blink::WebInputEvent::Type::kGestureScrollUpdate);
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());

  touch_event.unique_touch_event_id += 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  gesture_event.unique_touch_event_id = touch_event.unique_touch_event_id;
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());

  // The continuation of the touch moves should maintain their current target of
  // |child.view|, even if they move outside of that view, and into
  // |view_root_|.
  // If the target is maintained through the gesture this will pass. If instead
  // the hit testing logic is refered to, then this test will fail.
  view_root_->SetHittestResult(view_root_.get(), false);
  view_root_->Reset();
  child.view->Reset();

  touch_event.unique_touch_event_id += 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  gesture_event.unique_touch_event_id = touch_event.unique_touch_event_id;
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());

  EXPECT_EQ(child.view.get(), touch_target());
  EXPECT_EQ(child.view.get(), touchscreen_gesture_target());
  EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollUpdate,
            child.view->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGestureScrollUpdate,
            view_root_->last_gesture_seen());

  touch_event.SetType(blink::WebInputEvent::Type::kTouchEnd);
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  touch_event.unique_touch_event_id += 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());

  gesture_event.SetType(blink::WebInputEvent::Type::kGestureScrollEnd);
  gesture_event.unique_touch_event_id = touch_event.unique_touch_event_id;
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());

  EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollEnd,
            child.view->last_gesture_seen());
  EXPECT_NE(blink::WebInputEvent::Type::kGestureScrollEnd,
            view_root_->last_gesture_seen());
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       EnsureRendererDestroyedHandlesUnAckedTouchEvents) {
  ChildViewState child = MakeChildView(view_root_.get());

  // Tell the child that it has event handlers, to prevent the touch event
  // queue in the renderer host from acking the touch events immediately.
  auto touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      /*has_touch_event_handlers=*/true, /*has_hit_testable_scrollbar=*/false);
  child.widget_host->SetHasTouchEventConsumers(
      std::move(touch_event_consumers));

  // Make sure we route touch events to child. This will cause the RWH's
  // InputRouter to IPC the event into the ether, from which it will never
  // return, which is perfect for this test.
  view_root_->SetHittestResult(child.view.get(), false);

  // Send a TouchStart/End sequence.
  blink::WebTouchEvent touch_start_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_start_event.touches_length = 1;
  touch_start_event.touches[0].state =
      blink::WebTouchPoint::State::kStatePressed;
  touch_start_event.unique_touch_event_id = 1;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_start_event,
                            ui::LatencyInfo());

  blink::WebTouchEvent touch_end_event(
      blink::WebInputEvent::Type::kTouchEnd, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_end_event.touches_length = 1;
  touch_end_event.touches[0].state =
      blink::WebTouchPoint::State::kStateReleased;
  touch_end_event.unique_touch_event_id = 2;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_end_event,
                            ui::LatencyInfo());

  // Make sure both touch events were added to the TEAQ.
  EXPECT_EQ(2u, rwhier()->TouchEventAckQueueLengthForTesting());

  // Now, tell the router that the child view was destroyed, and verify the
  // acks.
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  EXPECT_EQ(view_root_->last_id_for_touch_ack(), 2lu);
  EXPECT_EQ(0u, rwhier()->TouchEventAckQueueLengthForTesting());
}

// Ensure that when RenderWidgetHostInputEventRouter receives an unexpected
// touch event, it calls the root view's method to Ack the event before
// dropping it.
TEST_F(RenderWidgetHostInputEventRouterTest, EnsureDroppedTouchEventsAreAcked) {
  // Send a touch move without a touch start.
  blink::WebTouchEvent touch_move_event(
      blink::WebInputEvent::Type::kTouchMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_move_event.touches_length = 1;
  touch_move_event.touches[0].state =
      blink::WebTouchPoint::State::kStatePressed;
  touch_move_event.unique_touch_event_id = 1;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_move_event,
                            ui::LatencyInfo());
  EXPECT_EQ(view_root_->last_id_for_touch_ack(), 1lu);

  // Send a touch cancel without a touch start.
  blink::WebTouchEvent touch_cancel_event(
      blink::WebInputEvent::Type::kTouchCancel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_cancel_event.touches_length = 1;
  touch_cancel_event.touches[0].state =
      blink::WebTouchPoint::State::kStateCancelled;
  touch_cancel_event.unique_touch_event_id = 2;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_cancel_event,
                            ui::LatencyInfo());
  EXPECT_EQ(view_root_->last_id_for_touch_ack(), 2lu);
}

// Regression test for crbug.com/515367462. A platform gesture can turn the
// ACTION_POINTER_DOWN of a third finger into an ACTION_CANCEL that carries all
// three pointers, so the TouchCancel reports more cancelled points than were
// routed as pressed. The cancel must still end the sequence, and the next
// sequence must keep its target until its TouchEnd.
TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchCancelWithUnroutedPointsEndsSequence) {
  view_root_->SetHittestResult(view_root_.get(), false);

  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), touch_target());

  // Second finger down.
  touch_event.touches_length = 2;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateStationary;
  touch_event.touches[1].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 2;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), touch_target());

  // The third finger arrives as a cancel of all three pointers.
  blink::WebTouchEvent touch_cancel_event(
      blink::WebInputEvent::Type::kTouchCancel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_cancel_event.touches_length = 3;
  for (unsigned i = 0; i < touch_cancel_event.touches_length; ++i) {
    touch_cancel_event.touches[i].state =
        blink::WebTouchPoint::State::kStateCancelled;
  }
  touch_cancel_event.unique_touch_event_id = 3;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_cancel_event,
                            ui::LatencyInfo());
  EXPECT_EQ(nullptr, touch_target());

  // A new single-finger sequence keeps its target until the TouchEnd.
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 4;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), touch_target());

  touch_event.SetType(blink::WebInputEvent::Type::kTouchMove);
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateMoved;
  touch_event.unique_touch_event_id = 5;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), touch_target());

  touch_event.SetType(blink::WebInputEvent::Type::kTouchEnd);
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  touch_event.unique_touch_event_id = 6;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(nullptr, touch_target());
}

// Tests that FindViewFromFrameSinkId correctly verifies the descendant
// relationship when an expected ancestor is provided. It should return
// nullptr if the found view is not a descendant of the expected ancestor.
TEST_F(RenderWidgetHostInputEventRouterTest,
       FindViewFromFrameSinkIdWithAncestorVerification) {
  ChildViewState child1 = MakeChildView(view_root_.get());
  ChildViewState child2 = MakeChildView(view_root_.get());
  ChildViewState grandchild = MakeChildView(child1.view.get());

  // child2 is NOT a direct child of child1.
  EXPECT_EQ(nullptr, rwhier()->FindViewFromFrameSinkId(
                         child2.view->GetFrameSinkId(), child1.view.get()));

  // child2 IS a direct child of view_root_.
  EXPECT_EQ(child2.view.get(),
            rwhier()->FindViewFromFrameSinkId(child2.view->GetFrameSinkId(),
                                              view_root_.get()));

  // child1 IS a direct child of view_root_.
  EXPECT_EQ(child1.view.get(),
            rwhier()->FindViewFromFrameSinkId(child1.view->GetFrameSinkId(),
                                              view_root_.get()));

  // grandchild is a descendant of view_root_ but NOT a direct child.
  // Under strict direct-child validation, it should return nullptr.
  EXPECT_EQ(nullptr, rwhier()->FindViewFromFrameSinkId(
                         grandchild.view->GetFrameSinkId(), view_root_.get()));

  // grandchild IS a direct child of child1.
  EXPECT_EQ(grandchild.view.get(),
            rwhier()->FindViewFromFrameSinkId(grandchild.view->GetFrameSinkId(),
                                              child1.view.get()));
}

// Verifies that during async hit testing, the browser validates that
// coordinates returned by the renderer match the expected forward transform.
// Confirms that honest coordinates are accepted and spoofed coordinates
// (clickjacking attempts) are rejected and safely fall back.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AsyncTargetingCoordinateValidation) {
  ChildViewState child = MakeChildView(view_root_.get());

  // Set child offset in the root view.
  gfx::Vector2dF offset(10.f, 20.f);
  view_root_->SetOffset(offset);

  // Set root hit-test result to ask renderer (trigger async path).
  view_root_->SetHittestResult(view_root_.get(), true);

  // Case 1: Valid coordinate returned by renderer.
  // Click at (100, 100) in root. Child local should be (90, 80).
  gfx::PointF click_point(100.f, 100.f);
  gfx::PointF valid_local_point(90.f, 80.f);

  input_target_client_root_->forward_callback_ = base::BindOnce(
      [](viz::FrameSinkId ret, gfx::PointF local_point,
         MockInputTargetClient::FrameSinkIdAtCallback callback) {
        if (callback) {
          std::move(callback).Run(ret, local_point);
        }
      },
      child.view->GetFrameSinkId(), valid_local_point);

  // Simulate mouse event.
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebPointerProperties::Button::kLeft;
  mouse_event.SetPositionInWidget(click_point.x(), click_point.y());

  // Route event. The targeter should query the client.
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_event, ui::LatencyInfo());

  // Wait for callback.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return last_mouse_down_target() == child.view.get(); }));

  // The event should be successfully dispatched to the child view.
  EXPECT_EQ(child.view.get(), last_mouse_down_target());

  // Case 2: Spoofed coordinate returned by renderer.
  // Click at (100, 100). Child returns (50, 50) which is far outside epsilon
  // (2.0).
  gfx::PointF spoofed_local_point(50.f, 50.f);

  input_target_client_root_->forward_callback_ = base::BindOnce(
      [](viz::FrameSinkId ret, gfx::PointF local_point,
         MockInputTargetClient::FrameSinkIdAtCallback callback) {
        if (callback) {
          std::move(callback).Run(ret, local_point);
        }
      },
      child.view->GetFrameSinkId(), spoofed_local_point);

  // Route event again.
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_event, ui::LatencyInfo());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return last_mouse_down_target() == view_root_.get(); }));

  // Validation should fail, and we should fall back to targeting the parent
  // (view_root_).
  EXPECT_EQ(view_root_.get(), last_mouse_down_target());
}

TEST_F(RenderWidgetHostInputEventRouterTest, DoNotCoalesceTouchEvents) {
  // We require the presence of a child view, otherwise targeting is short
  // circuited.
  ChildViewState child = MakeChildView(view_root_.get());

  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  view_root_->SetHittestResult(view_root_.get(), true);

  // Send TouchStart, TouchMove, TouchMove, TouchMove, TouchEnd and make sure
  // the targeter doesn't attempt to coalesce.
  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;

  EXPECT_EQ(0u, targeter->num_requests_in_queue_for_testing());
  EXPECT_FALSE(targeter->is_request_in_flight_for_testing());
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(0u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());

  touch_event.SetType(blink::WebInputEvent::Type::kTouchMove);
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateMoved;
  touch_event.unique_touch_event_id += 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(1u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());

  touch_event.unique_touch_event_id += 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(2u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());

  touch_event.SetType(blink::WebInputEvent::Type::kTouchEnd);
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  touch_event.unique_touch_event_id += 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());

  EXPECT_EQ(3u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());
}

TEST_F(RenderWidgetHostInputEventRouterTest, DoNotCoalesceGestureEvents) {
  // We require the presence of a child view, otherwise targeting is short
  // circuited.
  ChildViewState child = MakeChildView(view_root_.get());

  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  view_root_->SetHittestResult(view_root_.get(), true);

  // Send TouchStart, GestureTapDown, TouchEnd, GestureScrollBegin,
  // GestureScrollUpdate (x2), GestureScrollEnd and make sure
  // the targeter doesn't attempt to coalesce.
  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;

  EXPECT_EQ(0u, targeter->num_requests_in_queue_for_testing());
  EXPECT_FALSE(targeter->is_request_in_flight_for_testing());
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(0u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());

  blink::WebGestureEvent gesture_event(
      blink::WebInputEvent::Type::kGestureTapDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  gesture_event.unique_touch_event_id = touch_event.unique_touch_event_id;
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());
  EXPECT_EQ(1u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());

  touch_event.SetType(blink::WebInputEvent::Type::kTouchEnd);
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  touch_event.unique_touch_event_id += 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(2u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());

  gesture_event.SetType(blink::WebInputEvent::Type::kGestureScrollBegin);
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());
  EXPECT_EQ(3u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());

  gesture_event.SetType(blink::WebInputEvent::Type::kGestureScrollUpdate);
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());
  EXPECT_EQ(4u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());

  gesture_event.SetType(blink::WebInputEvent::Type::kGestureScrollUpdate);
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());
  EXPECT_EQ(5u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());

  gesture_event.SetType(blink::WebInputEvent::Type::kGestureScrollEnd);
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());
  EXPECT_EQ(6u, targeter->num_requests_in_queue_for_testing());
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());
}

// Test that when a child view involved in scroll bubbling detaches, scroll
// bubbling is canceled.
TEST_F(RenderWidgetHostInputEventRouterTest,
       CancelScrollBubblingWhenChildDetaches) {
  gfx::Vector2dF delta(0.f, 10.f);
  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          delta.x(), delta.y(), blink::WebGestureDevice::kTouchscreen);

  {
    ChildViewState child = MakeChildView(view_root_.get());

    ASSERT_TRUE(rwhier()->BubbleScrollEvent(view_root_.get(), child.view.get(),
                                            scroll_begin));
    EXPECT_EQ(child.view.get(), bubbling_gesture_scroll_origin());
    EXPECT_EQ(view_root_.get(), bubbling_gesture_scroll_target());
    EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
              view_root_->last_gesture_seen());

    rwhier()->WillDetachChildView(child.view.get());
    EXPECT_EQ(nullptr, bubbling_gesture_scroll_origin());
    EXPECT_EQ(nullptr, bubbling_gesture_scroll_target());
    EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollEnd,
              view_root_->last_gesture_seen());
  }

  {
    ChildViewState outer = MakeChildView(view_root_.get());
    ChildViewState inner = MakeChildView(outer.view.get());

    ASSERT_TRUE(rwhier()->BubbleScrollEvent(outer.view.get(), inner.view.get(),
                                            scroll_begin));
    EXPECT_EQ(inner.view.get(), bubbling_gesture_scroll_origin());
    EXPECT_EQ(outer.view.get(), bubbling_gesture_scroll_target());
    EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
              outer.view->last_gesture_seen());
    ASSERT_TRUE(rwhier()->BubbleScrollEvent(view_root_.get(), outer.view.get(),
                                            scroll_begin));
    EXPECT_EQ(inner.view.get(), bubbling_gesture_scroll_origin());
    EXPECT_EQ(view_root_.get(), bubbling_gesture_scroll_target());
    EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollEnd,
              outer.view->last_gesture_seen());
    EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
              view_root_->last_gesture_seen());

    rwhier()->WillDetachChildView(outer.view.get());
    EXPECT_EQ(nullptr, bubbling_gesture_scroll_origin());
    EXPECT_EQ(nullptr, bubbling_gesture_scroll_target());
    EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollEnd,
              view_root_->last_gesture_seen());
  }
}

// Losing the root while touchscreen scrolling bubbles to it must not leave
// pinch state behind when the same router receives a replacement root.
TEST_F(RenderWidgetHostInputEventRouterTest,
       RestartTouchscreenBubblingAfterRootUnregisters) {
  const blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          0.f, 10.f, blink::WebGestureDevice::kTouchscreen);
  ChildViewState child = MakeChildView(view_root_.get());

  ASSERT_TRUE(rwhier()->BubbleScrollEvent(view_root_.get(), child.view.get(),
                                          scroll_begin));
  ASSERT_EQ(view_root_.get(), bubbling_gesture_scroll_target());

  const viz::FrameSinkId root_frame_sink_id = view_root_->GetFrameSinkId();
  rwhier()->RemoveFrameSinkIdOwner(root_frame_sink_id);
  EXPECT_EQ(nullptr, bubbling_gesture_scroll_target());
  EXPECT_EQ(nullptr, bubbling_gesture_scroll_origin());
  EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
            view_root_->last_gesture_seen());

  rwhier()->AddFrameSinkIdOwner(root_frame_sink_id, view_root_.get());
  view_root_->Reset();

  EXPECT_TRUE(rwhier()->BubbleScrollEvent(view_root_.get(), child.view.get(),
                                          scroll_begin));
  EXPECT_EQ(child.view.get(), bubbling_gesture_scroll_origin());
  EXPECT_EQ(view_root_.get(), bubbling_gesture_scroll_target());
  EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
            view_root_->last_gesture_seen());
}

// Losing its parent must not make an intermediate bubbling target look like
// the root when it is unregistered.
TEST_F(RenderWidgetHostInputEventRouterTest,
       UnregisterDetachedIntermediateScrollBubblingTarget) {
  const blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          0.f, 10.f, blink::WebGestureDevice::kTouchscreen);
  ChildViewState outer = MakeChildView(view_root_.get());
  ChildViewState inner = MakeChildView(outer.view.get());

  ASSERT_TRUE(rwhier()->BubbleScrollEvent(outer.view.get(), inner.view.get(),
                                          scroll_begin));
  ASSERT_EQ(outer.view.get(), bubbling_gesture_scroll_target());

  outer.frame_connector.reset();
  ASSERT_EQ(nullptr, outer.view->GetParentViewInput());

  rwhier()->RemoveFrameSinkIdOwner(outer.view->GetFrameSinkId());
  EXPECT_EQ(nullptr, bubbling_gesture_scroll_target());
  EXPECT_EQ(nullptr, bubbling_gesture_scroll_origin());
  EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
            outer.view->last_gesture_seen());
}

// Test that when a child view that is irrelevant to any ongoing scroll
// bubbling detaches, scroll bubbling is not canceled.
TEST_F(RenderWidgetHostInputEventRouterTest,
       ContinueScrollBubblingWhenIrrelevantChildDetaches) {
  gfx::Vector2dF delta(0.f, 10.f);
  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          delta.x(), delta.y(), blink::WebGestureDevice::kTouchscreen);

  ChildViewState outer = MakeChildView(view_root_.get());
  ChildViewState inner = MakeChildView(outer.view.get());

  ASSERT_TRUE(rwhier()->BubbleScrollEvent(view_root_.get(), outer.view.get(),
                                          scroll_begin));
  EXPECT_EQ(outer.view.get(), bubbling_gesture_scroll_origin());
  EXPECT_EQ(view_root_.get(), bubbling_gesture_scroll_target());
  EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
            view_root_->last_gesture_seen());

  rwhier()->WillDetachChildView(inner.view.get());
  EXPECT_EQ(outer.view.get(), bubbling_gesture_scroll_origin());
  EXPECT_EQ(view_root_.get(), bubbling_gesture_scroll_target());
  EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
            view_root_->last_gesture_seen());
}

// Test that if a parent view is destroyed during browser-side page teardown
// or frame detaches (where its RenderWidgetHostImpl is destroyed) while an
// active child scroll bubbling ACK is in-flight, the defensive checks inside
// BubbleScrollEvent catch the null parent RIR and return false cleanly,
// preventing a Null Pointer Dereference crash.
TEST_F(RenderWidgetHostInputEventRouterTest,
       BubbleScrollEventNullSafetyDuringTeardown) {
  gfx::Vector2dF delta(0.f, 10.f);
  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          delta.x(), delta.y(), blink::WebGestureDevice::kTouchscreen);

  ChildViewState child = MakeChildView(view_root_.get());

  // Force parent view (view_root_) to return a null RenderInputRouter.
  view_root_->set_force_null_rir(true);

  // Simulate GestureEventAck on child view.
  // In the buggy version, this would call BubbleScrollEvent(), dereference the
  // null parent RIR, and crash the test runner. In the fixed version, it
  // catches the null parent RIR, returns false, and cancels bubbling.
  child.view->GestureEventAck(
      scroll_begin, blink::mojom::InputEventResultSource::kCompositorThread,
      blink::mojom::InputEventResultState::kNotConsumed);

  // We should not crash, and scroll bubbling should not be active on the child
  // view or RWHIER.
  EXPECT_FALSE(child.view->input_helper_->IsScrollSequenceBubbling());
  EXPECT_EQ(nullptr, bubbling_gesture_scroll_origin());
  EXPECT_EQ(nullptr, bubbling_gesture_scroll_target());

  view_root_->set_force_null_rir(false);

  // Cleanup child view.
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Ensure filtered scroll events while a scroll bubble is in progress don't
// affect the scroll bubbling state.
TEST_F(RenderWidgetHostInputEventRouterTest,
       FilteredGestureDoesntInterruptBubbling) {
  gfx::Vector2dF delta(0.f, 10.f);
  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          delta.x(), delta.y(), blink::WebGestureDevice::kTouchscreen);
  blink::WebGestureEvent scroll_end =
      blink::SyntheticWebGestureEventBuilder::BuildScrollEnd(
          blink::WebGestureDevice::kTouchscreen);

  ChildViewState child = MakeChildView(view_root_.get());

  // Start a scroll that gets bubbled up from the child view.
  {
    ASSERT_FALSE(child.view.get()->input_helper_->IsScrollSequenceBubbling());

    child.view->GestureEventAck(
        scroll_begin, blink::mojom::InputEventResultSource::kCompositorThread,
        blink::mojom::InputEventResultState::kNotConsumed);

    EXPECT_EQ(child.view.get(), bubbling_gesture_scroll_origin());
    EXPECT_EQ(view_root_.get(), bubbling_gesture_scroll_target());
    ASSERT_TRUE(child.view.get()->input_helper_->IsScrollSequenceBubbling());
  }

  // Simulate a debounce filtered GSE/GSB pair which looks like an ACK consumed
  // by the browser.
  {
    child.view->GestureEventAck(scroll_end,
                                blink::mojom::InputEventResultSource::kBrowser,
                                blink::mojom::InputEventResultState::kConsumed);
    child.view->GestureEventAck(scroll_begin,
                                blink::mojom::InputEventResultSource::kBrowser,
                                blink::mojom::InputEventResultState::kConsumed);

    EXPECT_EQ(child.view.get(), bubbling_gesture_scroll_origin());
    EXPECT_EQ(view_root_.get(), bubbling_gesture_scroll_target());
    EXPECT_TRUE(child.view.get()->input_helper_->IsScrollSequenceBubbling());
  }

  // An unfiltered GSE should now clear state.
  {
    // Note: scroll end is always sent non-blocking which means the ACK comes
    // from the browser.
    child.view->GestureEventAck(scroll_end,
                                blink::mojom::InputEventResultSource::kBrowser,
                                blink::mojom::InputEventResultState::kIgnored);
    EXPECT_FALSE(child.view.get()->input_helper_->IsScrollSequenceBubbling());
    EXPECT_EQ(bubbling_gesture_scroll_origin(), nullptr);
    EXPECT_EQ(bubbling_gesture_scroll_target(), nullptr);
  }

  // A new scroll should once again establish bubbling.
  {
    ASSERT_FALSE(child.view.get()->input_helper_->IsScrollSequenceBubbling());

    child.view->GestureEventAck(
        scroll_begin, blink::mojom::InputEventResultSource::kCompositorThread,
        blink::mojom::InputEventResultState::kNotConsumed);

    EXPECT_EQ(child.view.get(), bubbling_gesture_scroll_origin());
    EXPECT_EQ(view_root_.get(), bubbling_gesture_scroll_target());
    ASSERT_TRUE(child.view.get()->input_helper_->IsScrollSequenceBubbling());
  }
}

void RenderWidgetHostInputEventRouterTest::TestSendNewGestureWhileBubbling(
    TestRenderWidgetHostViewChildFrame* bubbling_origin,
    RenderWidgetHostViewBase* gesture_target,
    bool should_cancel) {
  gfx::Vector2dF delta(0.f, 10.f);
  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          delta.x(), delta.y(), blink::WebGestureDevice::kTouchscreen);

  TestRenderWidgetHostViewChildFrame* cur_target = bubbling_origin;
  RenderWidgetHostViewBase* parent = bubbling_origin->GetParentViewInput();
  while (parent) {
    ASSERT_TRUE(rwhier()->BubbleScrollEvent(parent, cur_target, scroll_begin));
    EXPECT_EQ(bubbling_origin, bubbling_gesture_scroll_origin());
    EXPECT_EQ(parent, bubbling_gesture_scroll_target());
    if (cur_target != bubbling_origin) {
      EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollEnd,
                cur_target->last_gesture_seen());
    }

    if (parent->IsRenderWidgetHostViewChildFrame()) {
      TestRenderWidgetHostViewChildFrame* next_child =
          static_cast<TestRenderWidgetHostViewChildFrame*>(parent);
      EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
                next_child->last_gesture_seen());
      cur_target = next_child;
      parent = next_child->GetParentViewInput();
    } else {
      MockRootRenderWidgetHostView* root =
          static_cast<MockRootRenderWidgetHostView*>(parent);
      EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
                root->last_gesture_seen());
      parent = nullptr;
    }
  }

  // While bubbling scroll, a new gesture is targeted to |gesture_target|.

  view_root_->SetHittestResult(gesture_target, false);

  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 123;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(gesture_target, touch_target());

  blink::WebGestureEvent gesture_event(
      blink::WebInputEvent::Type::kGestureTapDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  gesture_event.unique_touch_event_id = touch_event.unique_touch_event_id;

  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());
  EXPECT_EQ(gesture_target, touchscreen_gesture_target());

  if (should_cancel) {
    EXPECT_EQ(nullptr, bubbling_gesture_scroll_origin());
    EXPECT_EQ(nullptr, bubbling_gesture_scroll_target());
  } else {
    EXPECT_NE(nullptr, bubbling_gesture_scroll_origin());
    EXPECT_NE(nullptr, bubbling_gesture_scroll_target());
  }
}

// If we're bubbling scroll to a view and a new gesture is to be targeted to
// that view, cancel scroll bubbling, so that the view does not have multiple
// gestures happening at the same time.
TEST_F(RenderWidgetHostInputEventRouterTest,
       CancelBubblingOnNewGestureToBubblingTarget) {
  ChildViewState child = MakeChildView(view_root_.get());

  TestSendNewGestureWhileBubbling(child.view.get(), view_root_.get(), true);
}

// Like CancelBubblingOnNewGestureToBubblingTarget, but tests that we also
// cancel in the case of nested bubbling.
TEST_F(RenderWidgetHostInputEventRouterTest,
       CancelNestedBubblingOnNewGestureToBubblingTarget) {
  ChildViewState outer = MakeChildView(view_root_.get());
  ChildViewState inner = MakeChildView(outer.view.get());

  TestSendNewGestureWhileBubbling(inner.view.get(), view_root_.get(), true);
}

// If we're bubbling scroll and a new gesture is to be targeted to an
// intermediate bubbling target, cancel scroll bubbling.
TEST_F(RenderWidgetHostInputEventRouterTest,
       CancelNestedBubblingOnNewGestureToIntermediateTarget) {
  ChildViewState outer = MakeChildView(view_root_.get());
  ChildViewState inner = MakeChildView(outer.view.get());

  TestSendNewGestureWhileBubbling(inner.view.get(), outer.view.get(), true);
}

// If we're bubbling scroll, the child that is bubbling may receive a new
// gesture. Since this doesn't conflict with the bubbling, we should not
// cancel it.
TEST_F(RenderWidgetHostInputEventRouterTest,
       ContinueBubblingOnNewGestureToBubblingOrigin) {
  ChildViewState child = MakeChildView(view_root_.get());

  TestSendNewGestureWhileBubbling(child.view.get(), child.view.get(), false);
}

// If a view tries to bubble a scroll sequence while we are already bubbling
// a scroll sequence from another view, do not bubble the conflicting sequence.
TEST_F(RenderWidgetHostInputEventRouterTest, DoNotBubbleMultipleSequences) {
  gfx::Vector2dF delta(0.f, 10.f);
  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          delta.x(), delta.y(), blink::WebGestureDevice::kTouchscreen);

  ChildViewState outer1 = MakeChildView(view_root_.get());
  ChildViewState inner1 = MakeChildView(outer1.view.get());
  ChildViewState outer2 = MakeChildView(view_root_.get());
  ChildViewState inner2 = MakeChildView(outer2.view.get());

  ASSERT_TRUE(rwhier()->BubbleScrollEvent(outer1.view.get(), inner1.view.get(),
                                          scroll_begin));
  EXPECT_EQ(inner1.view.get(), bubbling_gesture_scroll_origin());
  EXPECT_EQ(outer1.view.get(), bubbling_gesture_scroll_target());
  EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
            outer1.view->last_gesture_seen());

  EXPECT_FALSE(rwhier()->BubbleScrollEvent(outer2.view.get(), inner2.view.get(),
                                           scroll_begin));

  EXPECT_EQ(inner1.view.get(), bubbling_gesture_scroll_origin());
  EXPECT_EQ(outer1.view.get(), bubbling_gesture_scroll_target());
}

// If a view tries to bubble scroll and the target view has an unrelated
// gesture in progress, do not bubble the conflicting sequence.
TEST_F(RenderWidgetHostInputEventRouterTest,
       DoNotBubbleIfUnrelatedGestureInTarget) {
  gfx::Vector2dF delta(0.f, 10.f);
  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          delta.x(), delta.y(), blink::WebGestureDevice::kTouchscreen);

  ChildViewState child = MakeChildView(view_root_.get());

  view_root_->SetHittestResult(view_root_.get(), false);

  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 123;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), touch_target());

  blink::WebGestureEvent gesture_event(
      blink::WebInputEvent::Type::kGestureTapDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  gesture_event.unique_touch_event_id = touch_event.unique_touch_event_id;

  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), touchscreen_gesture_target());

  // Now that we have a gesture in |view_root_|, suppose that there was a
  // previous gesture in |child.view| that has resulted in a scroll which we
  // will now attempt to bubble.

  EXPECT_FALSE(rwhier()->BubbleScrollEvent(view_root_.get(), child.view.get(),
                                           scroll_begin));

  EXPECT_EQ(nullptr, bubbling_gesture_scroll_origin());
  EXPECT_EQ(nullptr, bubbling_gesture_scroll_target());
}

// Same as DoNotBubbleIfUnrelatedGestureInTarget, except this time the unrelated
// gesture is from a different source device, so allow the bubbling to proceed.
// This tests the fix for https://crbug.com/346629231.
TEST_F(RenderWidgetHostInputEventRouterTest, DoBubbleIfSourceDeviceMismatch) {
  if (!base::FeatureList::IsEnabled(
          input::features::kIgnoreBubblingCollisionIfSourceDevicesMismatch)) {
    return;
  }

  gfx::Vector2dF delta(0.f, 10.f);
  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          delta.x(), delta.y(), blink::WebGestureDevice::kTouchpad);

  ChildViewState child = MakeChildView(view_root_.get());

  view_root_->SetHittestResult(view_root_.get(), false);

  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 123;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), touch_target());

  blink::WebGestureEvent gesture_event(
      blink::WebInputEvent::Type::kGestureTapDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  gesture_event.unique_touch_event_id = touch_event.unique_touch_event_id;

  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), touchscreen_gesture_target());

  // Send a TouchCancel so the touch_target will be cleared before we attempt
  // to do the bubbling.
  blink::WebTouchEvent touch_cancel_event(
      blink::WebInputEvent::Type::kTouchCancel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_cancel_event.touches_length = 1;
  touch_cancel_event.touches[0].state =
      blink::WebTouchPoint::State::kStateCancelled;
  touch_cancel_event.unique_touch_event_id = 124;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_cancel_event,
                            ui::LatencyInfo());

  // Now that we have a gesture in |view_root_|, suppose that there was a
  // previous gesture from a different source device in |child.view| that has
  // resulted in a scroll which we will now attempt to bubble. This should
  // succeed.
  EXPECT_TRUE(rwhier()->BubbleScrollEvent(view_root_.get(), child.view.get(),
                                          scroll_begin));
}

// Like DoNotBubbleIfUnrelatedGestureInTarget, but considers bubbling from a
// nested view.
TEST_F(RenderWidgetHostInputEventRouterTest,
       NestedDoNotBubbleIfUnrelatedGestureInTarget) {
  gfx::Vector2dF delta(0.f, 10.f);
  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          delta.x(), delta.y(), blink::WebGestureDevice::kTouchscreen);

  ChildViewState outer = MakeChildView(view_root_.get());
  ChildViewState inner = MakeChildView(outer.view.get());

  view_root_->SetHittestResult(view_root_.get(), false);

  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 123;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), touch_target());

  blink::WebGestureEvent gesture_event(
      blink::WebInputEvent::Type::kGestureTapDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  gesture_event.unique_touch_event_id = touch_event.unique_touch_event_id;

  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), touchscreen_gesture_target());

  // Now that we have a gesture in |view_root_|, suppose that there was a
  // previous gesture in |inner.view| that has resulted in a scroll which we
  // will now attempt to bubble.

  // Bubbling to |outer.view| is fine, since it doesn't interfere with the
  // gesture in |view_root_|.
  ASSERT_TRUE(rwhier()->BubbleScrollEvent(outer.view.get(), inner.view.get(),
                                          scroll_begin));
  EXPECT_EQ(inner.view.get(), bubbling_gesture_scroll_origin());
  EXPECT_EQ(outer.view.get(), bubbling_gesture_scroll_target());
  EXPECT_EQ(blink::WebInputEvent::Type::kGestureScrollBegin,
            outer.view->last_gesture_seen());

  // We cannot bubble any further, as that would interfere with the gesture in
  // |view_root_|.
  EXPECT_FALSE(rwhier()->BubbleScrollEvent(view_root_.get(), outer.view.get(),
                                           scroll_begin));
  EXPECT_NE(view_root_.get(), bubbling_gesture_scroll_target());
}

// Ensure that when the RenderWidgetHostChildFrameView handling mouse events is
// rooted by GuestView which is not connected to WebContents, we return early
// and when it's connected, we do update mouse move related states in RWHIER.
TEST_F(RenderWidgetHostInputEventRouterTest,
       DoNotSendMouseLeaveEventsForDisconnectedGuestView) {
  ChildViewState child = MakeChildView(view_root_.get());

  // We start the touch in the area for |child.view|.
  view_root_->SetHittestResult(child.view.get(), false);

  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), touch_target());

  // Need to send a new mouse event after ending the previous touch.
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseLeave,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.SetPositionInWidget(gfx::PointF(20, 21));

  {  // Simulates GuestView not yet attached to WebContents.
    ChildViewState guest_view = MakeChildView(nullptr);
    ChildViewState child1 = MakeChildView(guest_view.view.get());
    ChildViewState child2 = MakeChildView(child1.view.get());

    // We start the input event in the area for |child1.view|.
    view_root_->SetHittestResult(child1.view.get(), false);

    rwhier()->RouteMouseEvent(view_root_.get(), &mouse_event,
                              ui::LatencyInfo());

    DCHECK_EQ(rwhier()->GetLastMouseMoveTargetForTest(), nullptr);
    DCHECK_EQ(rwhier()->GetLastMouseMoveRootViewForTest(), nullptr);
  }
  {  // Simulates GuestView attached to WebContents.
    ChildViewState guest_view = MakeChildView(view_root_.get());
    ChildViewState child1 = MakeChildView(guest_view.view.get());
    ChildViewState child2 = MakeChildView(child1.view.get());

    // We start the input event in the area for |child2.view|.
    view_root_->SetHittestResult(child1.view.get(), false);
    rwhier()->RouteMouseEvent(view_root_.get(), &mouse_event,
                              ui::LatencyInfo());

    DCHECK_EQ(rwhier()->GetLastMouseMoveTargetForTest(), child1.view.get());
    DCHECK_EQ(rwhier()->GetLastMouseMoveRootViewForTest(), view_root_.get());
  }
}

// Removing an ancestor of the remembered mouse target promotes the remembered
// target to the closest surviving view above the removed subtree.
TEST_F(RenderWidgetHostInputEventRouterTest,
       PromotesMouseTargetPastUnregisteredAncestor) {
  ChildViewState parent = MakeChildView(view_root_.get());
  ChildViewState ancestor = MakeChildView(parent.view.get());
  ChildViewState target = MakeChildView(ancestor.view.get());

  blink::WebMouseEvent mouse_move(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  view_root_->SetHittestResult(target.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());
  ASSERT_EQ(target.view.get(), rwhier()->GetLastMouseMoveTargetForTest());

  rwhier()->RemoveFrameSinkIdOwner(ancestor.view->GetFrameSinkId());
  EXPECT_EQ(parent.view.get(), rwhier()->GetLastMouseMoveTargetForTest());
  EXPECT_EQ(view_root_.get(), rwhier()->GetLastMouseMoveRootViewForTest());

  rwhier()->RemoveFrameSinkIdOwner(target.view->GetFrameSinkId());
  EXPECT_EQ(parent.view.get(), rwhier()->GetLastMouseMoveTargetForTest());
  EXPECT_EQ(view_root_.get(), rwhier()->GetLastMouseMoveRootViewForTest());

  rwhier()->RemoveFrameSinkIdOwner(parent.view->GetFrameSinkId());
  EXPECT_EQ(view_root_.get(), rwhier()->GetLastMouseMoveTargetForTest());
  EXPECT_EQ(view_root_.get(), rwhier()->GetLastMouseMoveRootViewForTest());

  rwhier()->RemoveFrameSinkIdOwner(view_root_->GetFrameSinkId());
  EXPECT_EQ(nullptr, rwhier()->GetLastMouseMoveTargetForTest());
  EXPECT_EQ(nullptr, rwhier()->GetLastMouseMoveRootViewForTest());
}

// A physical parent may already be unregistered even though it remains in the
// view tree. It must not become the remembered target.
TEST_F(RenderWidgetHostInputEventRouterTest,
       DoesNotPromoteMouseTargetToUnregisteredParent) {
  ChildViewState parent = MakeChildView(view_root_.get());
  ChildViewState ancestor = MakeChildView(parent.view.get());
  ChildViewState target = MakeChildView(ancestor.view.get());

  blink::WebMouseEvent mouse_move(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  view_root_->SetHittestResult(target.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());
  ASSERT_EQ(target.view.get(), rwhier()->GetLastMouseMoveTargetForTest());

  rwhier()->RemoveFrameSinkIdOwner(parent.view->GetFrameSinkId());
  ASSERT_EQ(view_root_.get(), rwhier()->GetLastMouseMoveTargetForTest());

  // Simulate a stale hit test recaching the descendant after its ancestor has
  // unregistered.
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());
  ASSERT_EQ(target.view.get(), rwhier()->GetLastMouseMoveTargetForTest());

  rwhier()->RemoveFrameSinkIdOwner(ancestor.view->GetFrameSinkId());

  EXPECT_EQ(nullptr, rwhier()->GetLastMouseMoveTargetForTest());
  EXPECT_EQ(nullptr, rwhier()->GetLastMouseMoveRootViewForTest());
}

// Calling ShowContextMenuAtPoint without other events will happen when desktop
// devtools connect to a browser instance running on a mobile.  It should not
// crash.
TEST_F(RenderWidgetHostInputEventRouterTest, CanCallShowContextMenuAtPoint) {
  rwhier()->ShowContextMenuAtPoint(
      gfx::Point(0, 0), ui::mojom::MenuSourceType::kMouse, view_root_.get());
}

// Input events get latched to a target when middle click autoscroll is in
// progress. This tests enusres that autoscroll latched target state is cleared
// when the view, input events are latched to is destroyed.
TEST_F(RenderWidgetHostInputEventRouterTest,
       EnsureAutoScrollLatchedTargetIsCleared) {
  ChildViewState child = MakeChildView(view_root_.get());

  // Simulate middle click mouse event.
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebPointerProperties::Button::kMiddle;

  view_root_->SetHittestResult(child.view.get(), false);
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_event, ui::LatencyInfo());
  // Set middle click autoscroll in progress to true.
  rwhier()->SetAutoScrollInProgress(child.view.get(), true);
  // Destroy the view/target, middle click autoscroll is latched to.
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());

  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
}

// Tests that SetMouseCaptureTarget only allows a frame to capture the mouse if
// it was the target of the most recent MouseDown event.
TEST_F(RenderWidgetHostInputEventRouterTest, SetMouseCaptureTargetValidation) {
  ChildViewState child = MakeChildView(view_root_.get());

  // 1. Request capture without a prior MouseDown. Should be rejected.
  rwhier()->SetMouseCaptureTarget(child.view.get(), true);
  EXPECT_EQ(nullptr, mouse_capture_target());

  // 2. Simulate a MouseDown on the child view.
  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;

  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());

  // Verify the child is now the last mouse down target.
  EXPECT_EQ(child.view.get(), last_mouse_down_target());

  // 3. Request capture again. Should be accepted.
  rwhier()->SetMouseCaptureTarget(child.view.get(), true);
  EXPECT_EQ(child.view.get(), mouse_capture_target());

  // 4. Simulate a MouseUp. The capture and last mouse down target should be
  // cleared.
  blink::WebMouseEvent mouse_up_event(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up_event,
                            ui::LatencyInfo());
  EXPECT_EQ(nullptr, last_mouse_down_target());
  EXPECT_EQ(nullptr, mouse_capture_target());
}

// Tests that RootViewReceivesMouseUpIfNecessary rejects requests without a
// prior MouseDown.
TEST_F(RenderWidgetHostInputEventRouterTest,
       RootViewReceivesMouseUpRejectedWithoutMouseDown) {
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  EXPECT_EQ(nullptr, additional_mouse_up_target());
}

// Tests that RootViewReceivesMouseUpIfNecessary rejects requests from the root
// view when the last MouseDown targeted a child view.
TEST_F(RenderWidgetHostInputEventRouterTest,
       RootViewReceivesMouseUpRejectedWhenMouseDownInChild) {
  ChildViewState child = MakeChildView(view_root_.get());

  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  ASSERT_EQ(child.view.get(), last_mouse_down_target());

  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  EXPECT_EQ(nullptr, additional_mouse_up_target());

  blink::WebMouseEvent mouse_up_event(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up_event,
                            ui::LatencyInfo());
  EXPECT_EQ(0, view_root_->mouse_up_count());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Tests that a legitimate drag starting on the root view mirrors MouseUp to
// the root view when released over a child view, clears the latch even without
// an explicit false IPC, and does not mirror subsequent clicks in the child.
TEST_F(RenderWidgetHostInputEventRouterTest,
       RootViewReceivesMouseUpDispatchedToRootOnChildMouseUpAndCleared) {
  ChildViewState child = MakeChildView(view_root_.get());

  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  ASSERT_EQ(view_root_.get(), last_mouse_down_target());

  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  EXPECT_EQ(view_root_.get(), additional_mouse_up_target());

  blink::WebMouseEvent mouse_drag_event(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_drag_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_drag_event,
                            ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), additional_mouse_up_target());

  blink::WebMouseEvent mouse_up_event(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up_event,
                            ui::LatencyInfo());
  EXPECT_EQ(1, view_root_->mouse_up_count());
  EXPECT_EQ(nullptr, additional_mouse_up_target());
  EXPECT_EQ(nullptr, last_mouse_down_target());

  // Subsequent click inside child must not mirror MouseUp to root.
  view_root_->Reset();
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up_event,
                            ui::LatencyInfo());
  EXPECT_EQ(0, view_root_->mouse_up_count());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Tests that MouseUp landing directly on root_view while armed delivers only
// one MouseUp to root_view and clears additional_mouse_up_target_.
TEST_F(RenderWidgetHostInputEventRouterTest,
       RootViewReceivesMouseUpNotDuplicatedWhenMouseUpOnRoot) {
  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  ASSERT_EQ(view_root_.get(), additional_mouse_up_target());

  blink::WebMouseEvent mouse_up_event(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up_event,
                            ui::LatencyInfo());
  EXPECT_EQ(1, view_root_->mouse_up_count());
  EXPECT_EQ(nullptr, additional_mouse_up_target());
}

// Tests that passing false to RootViewReceivesMouseUpIfNecessary only clears
// additional_mouse_up_target_ when the requesting target matches.
TEST_F(RenderWidgetHostInputEventRouterTest,
       RootViewReceivesMouseUpFalseClearsOnlyMatchingTarget) {
  ChildViewState child = MakeChildView(view_root_.get());

  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  ASSERT_EQ(view_root_.get(), additional_mouse_up_target());

  // A non-matching target cannot clear the armed root view.
  rwhier()->RootViewReceivesMouseUpIfNecessary(child.view.get(), false);
  EXPECT_EQ(view_root_.get(), additional_mouse_up_target());

  // The matching target clears it.
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), false);
  EXPECT_EQ(nullptr, additional_mouse_up_target());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Tests that ResetMouseTargets clears capture, last_mouse_down_target_, and
// additional_mouse_up_target_, preventing re-arming without a new MouseDown.
TEST_F(RenderWidgetHostInputEventRouterTest,
       RootViewReceivesMouseUpClearedOnResetMouseTargets) {
  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  rwhier()->SetMouseCaptureTarget(view_root_.get(), true);
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  ASSERT_EQ(view_root_.get(), mouse_capture_target());
  ASSERT_EQ(view_root_.get(), last_mouse_down_target());
  ASSERT_EQ(view_root_.get(), additional_mouse_up_target());

  rwhier()->ResetMouseTargets();
  EXPECT_EQ(nullptr, mouse_capture_target());
  EXPECT_EQ(nullptr, last_mouse_down_target());
  EXPECT_EQ(nullptr, additional_mouse_up_target());

  // Attempting to re-arm without a new MouseDown must be rejected.
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  EXPECT_EQ(nullptr, additional_mouse_up_target());
}

// Tests that additional_mouse_up_target_ is cleared when the view is destroyed
// (e.g. during a main-frame navigation swap while dragging).
TEST_F(RenderWidgetHostInputEventRouterTest,
       RootViewReceivesMouseUpClearedOnViewDestroyed) {
  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());

  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  ASSERT_EQ(view_root_.get(), additional_mouse_up_target());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(view_root_.get());
  EXPECT_EQ(nullptr, additional_mouse_up_target());
  EXPECT_EQ(nullptr, last_mouse_down_target());
}

// Tests that additional_mouse_up_target_ is cleared on a buttonless MouseMove
// (e.g. if MouseUp occurred outside the browser window).
TEST_F(RenderWidgetHostInputEventRouterTest,
       RootViewReceivesMouseUpClearedOnButtonlessMouseMove) {
  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  ASSERT_EQ(view_root_.get(), additional_mouse_up_target());

  blink::WebMouseEvent hover_move_event(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  rwhier()->RouteMouseEvent(view_root_.get(), &hover_move_event,
                            ui::LatencyInfo());
  EXPECT_EQ(nullptr, additional_mouse_up_target());
  EXPECT_EQ(nullptr, last_mouse_down_target());
}

// Tests that additional_mouse_up_target_ is cleared on a new MouseDown in a
// child view (e.g. release outside the window followed by clicking an OOPIF).
TEST_F(RenderWidgetHostInputEventRouterTest,
       RootViewReceivesMouseUpClearedOnNewMouseDown) {
  ChildViewState child = MakeChildView(view_root_.get());

  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  ASSERT_EQ(view_root_.get(), additional_mouse_up_target());

  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  EXPECT_EQ(nullptr, additional_mouse_up_target());
  EXPECT_EQ(child.view.get(), last_mouse_down_target());

  blink::WebMouseEvent mouse_up_event(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up_event,
                            ui::LatencyInfo());
  EXPECT_EQ(0, view_root_->mouse_up_count());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Tests that a MouseDown whose target resolution fails (null target) clears
// last_mouse_down_target_.
TEST_F(RenderWidgetHostInputEventRouterTest,
       TargetlessMouseDownClearsLastMouseDownTarget) {
  ChildViewState child = MakeChildView(view_root_.get());

  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  rwhier()->SetMouseCaptureTarget(child.view.get(), true);
  ASSERT_EQ(child.view.get(), last_mouse_down_target());
  ASSERT_EQ(child.view.get(), mouse_capture_target());

  // Force coordinate transformation to fail so FindMouseEventTarget resolves
  // the captured MouseDown to a null target.
  view_root_->SetTransformShouldFail(true);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  EXPECT_EQ(nullptr, last_mouse_down_target());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Tests that a non-root view is rejected by RootViewReceivesMouseUpIfNecessary
// even when it was the last MouseDown target.
TEST_F(RenderWidgetHostInputEventRouterTest,
       RootViewReceivesMouseUpIgnoresNonRootTarget) {
  ChildViewState child = MakeChildView(view_root_.get());

  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down_event,
                            ui::LatencyInfo());
  ASSERT_EQ(child.view.get(), last_mouse_down_target());

  rwhier()->RootViewReceivesMouseUpIfNecessary(child.view.get(), true);
  EXPECT_EQ(nullptr, additional_mouse_up_target());

  blink::WebMouseEvent mouse_up_event(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up_event,
                            ui::LatencyInfo());
  EXPECT_EQ(0, view_root_->mouse_up_count());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

TEST_F(RenderWidgetHostInputEventRouterTest, QueryResultAfterChildViewDead) {
  ChildViewState child = MakeChildView(view_root_.get());

  view_root_->SetHittestResult(child.view.get(), true);

  input_target_client_root_->forward_callback_ = base::BindOnce(
      [](viz::FrameSinkId ret,
         base::WeakPtrFactory<RenderWidgetHostViewBase>* factory,
         MockInputTargetClient::FrameSinkIdAtCallback callback) {
        // Simulate destruction of the view.
        factory->InvalidateWeakPtrs();

        if (callback) {
          std::move(callback).Run(ret, gfx::PointF());
        }
      },
      child.view->GetFrameSinkId(),
      &view_root_->RenderWidgetHostViewBase::weak_factory_);

  // Simulate mouse event.
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_event, ui::LatencyInfo());

  // Wait for the callback.
  base::RunLoop().RunUntilIdle();
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       RouteMouseWheelEventMayBeginPhase) {
  ChildViewState child = MakeChildView(view_root_.get());
  // Simulate the mouse wheel event in MayBegin phase

  // We start the touch in the area for |child.view|.
  view_root_->SetHittestResult(child.view.get(), false);

  blink::WebMouseWheelEvent wheel_event(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  wheel_event.SetPositionInWidget(gfx::PointF(20, 21));
  wheel_event.delta_x = 0;
  wheel_event.delta_y = 0;
  wheel_event.phase = blink::WebMouseWheelEvent::kPhaseMayBegin;

  rwhier()->RouteMouseWheelEvent(view_root_.get(), &wheel_event,
                                 ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), wheel_target());
}

// Verifies that when synchronous touch-ack dispatch destroys the owning router,
// subsequent queued acks do not trigger a use-after-free.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AckedTouchEventsAfterRouterDestroyed) {
  view_root_->SetHittestResult(view_root_.get(), false);

  blink::WebTouchEvent touch_start_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_start_event.touches_length = 1;
  touch_start_event.touches[0].state =
      blink::WebTouchPoint::State::kStatePressed;
  touch_start_event.unique_touch_event_id = 1;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_start_event,
                            ui::LatencyInfo());

  blink::WebTouchEvent touch_end_event(
      blink::WebInputEvent::Type::kTouchEnd, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_end_event.touches_length = 1;
  touch_end_event.touches[0].state =
      blink::WebTouchPoint::State::kStateReleased;
  touch_end_event.unique_touch_event_id = 2;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_end_event,
                            ui::LatencyInfo());

  EXPECT_EQ(2u, rwhier()->TouchEventAckQueueLengthForTesting());

  // Simulate synchronous destruction during touch ACK dispatch: when
  // the first touch event is acked, release the delegate's router reference.
  view_root_->set_on_process_acked_touch_event_callback(
      base::BindLambdaForTesting(
          [&]() { delegate_->ResetInputEventRouter(); }));

  // Trigger ACK for the first event. This enters ProcessAckedTouchEvents()
  // where the first ack callback executes router reset.
  // The queue should safely exit without reading from the freed ack_queue_.
  rwhier()->ProcessAckedTouchEvent(
      input::TouchEventWithLatencyInfo(touch_start_event),
      blink::mojom::InputEventResultState::kConsumed, view_root_.get());
}

// Verifies that when a view receives a GestureFlingStart and is subsequently
// destroyed, a subsequent GestureFlingCancel does not crash on a dangling
// ScopedInputDispatchPin.
TEST_F(RenderWidgetHostInputEventRouterTest, FlingCancelAfterTargetDestroyed) {
  ChildViewState child = MakeChildView(view_root_.get());
  view_root_->SetHittestResult(child.view.get(), false);

  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;

  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), touch_target());

  blink::WebGestureEvent tap_down(
      blink::WebInputEvent::Type::kGestureTapDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  tap_down.unique_touch_event_id = 1;
  rwhier()->RouteGestureEvent(view_root_.get(), &tap_down, ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), touchscreen_gesture_target());

  blink::WebGestureEvent fling_start(
      blink::WebInputEvent::Type::kGestureFlingStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  fling_start.unique_touch_event_id = 1;

  rwhier()->RouteGestureEvent(view_root_.get(), &fling_start,
                              ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), last_fling_start_target());

  // When the child view is destroyed with an unacked touch event in the queue,
  // UpdateQueueAfterTargetDestroyed() synchronously calls
  // root_view->ProcessAckedTouchEvent(), which can synthesize and route a
  // GestureFlingCancel. Verify that |last_fling_start_target_| has already been
  // cleared before that synchronous callback runs.
  bool ack_callback_ran = false;
  child.view->Reset();
  view_root_->set_on_process_acked_touch_event_callback(
      base::BindLambdaForTesting([&]() {
        ack_callback_ran = true;
        EXPECT_EQ(nullptr, last_fling_start_target());
        blink::WebGestureEvent sync_fling_cancel(
            blink::WebInputEvent::Type::kGestureFlingCancel,
            blink::WebInputEvent::kNoModifiers,
            blink::WebInputEvent::GetStaticTimeStampForTests(),
            blink::WebGestureDevice::kTouchscreen);
        rwhier()->RouteGestureEvent(view_root_.get(), &sync_fling_cancel,
                                    ui::LatencyInfo());
      }));

  // Destroy the child view.
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  EXPECT_TRUE(ack_callback_ran);
  EXPECT_EQ(nullptr, last_fling_start_target());
  EXPECT_EQ(blink::WebInputEvent::Type::kUndefined,
            child.view->last_gesture_seen());

  // Route a subsequent GestureFlingCancel; this must not crash or pin a
  // dangling pointer.
  blink::WebGestureEvent fling_cancel(
      blink::WebInputEvent::Type::kGestureFlingCancel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  rwhier()->RouteGestureEvent(view_root_.get(), &fling_cancel,
                              ui::LatencyInfo());
}

// Regression test for crbug.com/567673405. When a view that is the current
// |wheel_target_| is destroyed with an unacked touch event in the queue,
// flushing the queue can generate a GestureScrollBegin, which synchronously
// dispatches a pending synthetic wheel-end event. That event must not be
// routed to, and pin, the view being destroyed.
TEST_F(RenderWidgetHostInputEventRouterTest, WheelEndAfterTargetDestroyed) {
  ChildViewState child = MakeChildView(view_root_.get());
  view_root_->SetHittestResult(child.view.get(), false);

  blink::WebMouseWheelEvent wheel_begin(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  wheel_begin.SetPositionInWidget(gfx::PointF(20, 21));
  wheel_begin.delta_y = 10;
  wheel_begin.phase = blink::WebMouseWheelEvent::kPhaseBegan;
  rwhier()->RouteMouseWheelEvent(view_root_.get(), &wheel_begin,
                                 ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), wheel_target());

  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), touch_target());

  bool ack_callback_ran = false;
  view_root_->set_on_process_acked_touch_event_callback(
      base::BindLambdaForTesting([&]() {
        ack_callback_ran = true;
        EXPECT_EQ(nullptr, wheel_target());
        // Simulate MouseWheelPhaseHandler::DispatchPendingWheelEndEvent().
        blink::WebMouseWheelEvent wheel_end(
            blink::WebInputEvent::Type::kMouseWheel,
            blink::WebInputEvent::kNoModifiers,
            blink::WebInputEvent::GetStaticTimeStampForTests());
        wheel_end.SetPositionInWidget(gfx::PointF(20, 21));
        wheel_end.phase = blink::WebMouseWheelEvent::kPhaseEnded;
        rwhier()->RouteMouseWheelEvent(view_root_.get(), &wheel_end,
                                       ui::LatencyInfo());
      }));

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  EXPECT_TRUE(ack_callback_ran);
  EXPECT_EQ(nullptr, wheel_target());
}

// Regression test for crbug.com/567673405. When a view that is the current
// scroll bubbling target is destroyed with an unacked touch event in the
// queue, events generated while flushing the queue must not cancel scroll
// bubbling by sending a GestureScrollEnd to the view being destroyed.
TEST_F(RenderWidgetHostInputEventRouterTest,
       WheelEndAfterBubblingTargetDestroyed) {
  // Bubbling a touchpad scroll to a view with an active touch sequence relies
  // on this feature.
  if (!base::FeatureList::IsEnabled(
          input::features::kIgnoreBubblingCollisionIfSourceDevicesMismatch)) {
    return;
  }

  ChildViewState outer = MakeChildView(view_root_.get());
  ChildViewState inner = MakeChildView(outer.view.get());

  view_root_->SetHittestResult(outer.view.get(), false);
  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  ASSERT_EQ(outer.view.get(), touch_target());

  // Start bubbling after the touch sequence starts, since a touch start on
  // the bubbling target would otherwise cancel bubbling.
  ASSERT_TRUE(rwhier()->BubbleScrollEvent(
      outer.view.get(), inner.view.get(),
      blink::SyntheticWebGestureEventBuilder::BuildScrollBegin(
          0.f, 10.f, blink::WebGestureDevice::kTouchpad)));
  ASSERT_EQ(outer.view.get(), bubbling_gesture_scroll_target());

  view_root_->SetHittestResult(view_root_.get(), false);
  outer.view->Reset();

  bool ack_callback_ran = false;
  view_root_->set_on_process_acked_touch_event_callback(
      base::BindLambdaForTesting([&]() {
        ack_callback_ran = true;
        EXPECT_EQ(nullptr, bubbling_gesture_scroll_target());
        EXPECT_EQ(nullptr, bubbling_gesture_scroll_origin());
        // With no |wheel_target_|, a wheel-end cancels any ongoing scroll
        // bubbling, which sends a GestureScrollEnd to the bubbling target.
        blink::WebMouseWheelEvent wheel_end(
            blink::WebInputEvent::Type::kMouseWheel,
            blink::WebInputEvent::kNoModifiers,
            blink::WebInputEvent::GetStaticTimeStampForTests());
        wheel_end.SetPositionInWidget(gfx::PointF(20, 21));
        wheel_end.phase = blink::WebMouseWheelEvent::kPhaseEnded;
        rwhier()->RouteMouseWheelEvent(view_root_.get(), &wheel_end,
                                       ui::LatencyInfo());
      }));

  rwhier()->OnRenderWidgetHostViewInputDestroyed(outer.view.get());
  EXPECT_TRUE(ack_callback_ran);
  EXPECT_EQ(nullptr, bubbling_gesture_scroll_target());
  EXPECT_EQ(blink::WebInputEvent::Type::kUndefined,
            outer.view->last_gesture_seen());
}

// Regression test for crbug.com/567673405. While middle click autoscroll is in
// progress, the targeter routes every event to the view that received the
// middle click. When that view is destroyed with an unacked touch event in the
// queue, events generated while flushing the queue must not be targeted at the
// view being destroyed.
TEST_F(RenderWidgetHostInputEventRouterTest,
       WheelEndDuringAutoscrollAfterTargetDestroyed) {
  ChildViewState child = MakeChildView(view_root_.get());
  view_root_->SetHittestResult(child.view.get(), false);

  blink::WebTouchEvent touch_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_event.touches_length = 1;
  touch_event.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_event.unique_touch_event_id = 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_event, ui::LatencyInfo());
  ASSERT_EQ(child.view.get(), touch_target());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  middle_down_event.SetPositionInWidget(50, 50);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  rwhier()->SetAutoScrollInProgress(child.view.get(), true);
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  view_root_->SetHittestResult(view_root_.get(), false);

  bool ack_callback_ran = false;
  view_root_->set_on_process_acked_touch_event_callback(
      base::BindLambdaForTesting([&]() {
        ack_callback_ran = true;
        // The targeter must have already dropped the view being destroyed as
        // the autoscroll target, so the wheel event below is hit tested
        // rather than sent to, and pinning, that view.
        EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
        blink::WebMouseWheelEvent wheel_end(
            blink::WebInputEvent::Type::kMouseWheel,
            blink::WebInputEvent::kNoModifiers,
            blink::WebInputEvent::GetStaticTimeStampForTests());
        wheel_end.SetPositionInWidget(gfx::PointF(20, 21));
        wheel_end.phase = blink::WebMouseWheelEvent::kPhaseEnded;
        rwhier()->RouteMouseWheelEvent(view_root_.get(), &wheel_end,
                                       ui::LatencyInfo());
      }));

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  EXPECT_TRUE(ack_callback_ran);
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
}

// Verifies that FoundFrameSinkId flushes queued requests for other live root
// views when the in-flight root view's RenderInputRouter becomes null.
TEST_F(RenderWidgetHostInputEventRouterTest,
       FlushQueuedEventsWhenInFlightRootViewRirBecomesNull) {
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  RootViewState second_root = MakeRootView();

  blink::WebMouseEvent move_event(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  move_event.SetPositionInWidget(10, 10);

  blink::WebMouseEvent down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  down_event.button = blink::WebPointerProperties::Button::kLeft;
  down_event.SetPositionInWidget(15, 15);

  MockInputTargetClient::FrameSinkIdAtCallback saved_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        saved_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(view_root_.get(), &move_event, ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !saved_callback.is_null(); }));
  ASSERT_TRUE(targeter->is_request_in_flight_for_testing());

  // Queue `second_root` before `view_root_` so that asserting
  // `last_mouse_down_target() == second_root.view.get()` also verifies
  // `view_root_`'s stale event was dropped rather than dispatched.
  rwhier()->RouteMouseEvent(second_root.view.get(), &down_event,
                            ui::LatencyInfo());
  rwhier()->RouteMouseEvent(view_root_.get(), &down_event, ui::LatencyInfo());
  ASSERT_EQ(2u, targeter->num_requests_in_queue_for_testing());

  view_root_->set_force_null_rir(true);
  std::move(saved_callback).Run(view_root_->GetFrameSinkId(), gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));
  view_root_->set_force_null_rir(false);

  EXPECT_EQ(0u, targeter->num_requests_in_queue_for_testing());
  EXPECT_EQ(second_root.view.get(), last_mouse_down_target());
}

// Verifies that when the in-flight root view is unregistered via
// RemoveFrameSinkIdOwner while its WeakPtr and RenderInputRouter remain valid,
// the reply drops unregistered root events and flushes live root events.
TEST_F(RenderWidgetHostInputEventRouterTest,
       FlushQueuedEventsWhenInFlightRootViewUnregistered) {
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  RootViewState second_root = MakeRootView();

  blink::WebMouseEvent move_event(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  move_event.SetPositionInWidget(10, 10);

  blink::WebMouseEvent down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  down_event.button = blink::WebPointerProperties::Button::kLeft;
  down_event.SetPositionInWidget(15, 15);

  const viz::FrameSinkId first_root_sink_id = view_root_->GetFrameSinkId();
  MockInputTargetClient::FrameSinkIdAtCallback saved_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        saved_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(view_root_.get(), &move_event, ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !saved_callback.is_null(); }));

  // Queue `second_root` before `view_root_` so that asserting
  // `last_mouse_down_target() == second_root.view.get()` also verifies
  // `view_root_`'s stale event was dropped rather than dispatched.
  rwhier()->RouteMouseEvent(second_root.view.get(), &down_event,
                            ui::LatencyInfo());
  rwhier()->RouteMouseEvent(view_root_.get(), &down_event, ui::LatencyInfo());
  ASSERT_EQ(2u, targeter->num_requests_in_queue_for_testing());

  rwhier()->RemoveFrameSinkIdOwner(first_root_sink_id);
  std::move(saved_callback).Run(first_root_sink_id, gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));

  EXPECT_EQ(0u, targeter->num_requests_in_queue_for_testing());
  EXPECT_EQ(second_root.view.get(), last_mouse_down_target());
}

// Verifies that when both the queried target and root view are destroyed before
// FoundFrameSinkId runs, queued events for other live root views are flushed.
TEST_F(RenderWidgetHostInputEventRouterTest,
       FlushQueuedEventsWhenInFlightRootViewDestroyedBeforeReply) {
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  RootViewState second_root = MakeRootView();

  blink::WebMouseEvent move_event(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  move_event.SetPositionInWidget(10, 10);

  blink::WebMouseEvent down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  down_event.button = blink::WebPointerProperties::Button::kLeft;
  down_event.SetPositionInWidget(15, 15);

  const viz::FrameSinkId first_root_sink_id = view_root_->GetFrameSinkId();
  MockInputTargetClient::FrameSinkIdAtCallback saved_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        saved_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(view_root_.get(), &move_event, ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !saved_callback.is_null(); }));

  rwhier()->RouteMouseEvent(second_root.view.get(), &down_event,
                            ui::LatencyInfo());
  ASSERT_EQ(1u, targeter->num_requests_in_queue_for_testing());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(view_root_.get());
  view_root_.reset();
  std::move(saved_callback).Run(first_root_sink_id, gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));

  EXPECT_EQ(0u, targeter->num_requests_in_queue_for_testing());
  EXPECT_EQ(second_root.view.get(), last_mouse_down_target());
}

// Verifies that a stale Mojo disconnect from an earlier request does not cancel
// a newer in-flight request, while disconnecting the active request's pipe
// after its root view is destroyed flushes queued events.
TEST_F(RenderWidgetHostInputEventRouterTest,
       FlushQueuedEventsOnMojoDisconnectAndIgnoreStaleDisconnect) {
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  RootViewState second_root = MakeRootView();
  RootViewState third_root = MakeRootView();

  blink::WebMouseEvent move_event(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  move_event.SetPositionInWidget(10, 10);

  blink::WebMouseEvent down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  down_event.button = blink::WebPointerProperties::Button::kLeft;
  down_event.SetPositionInWidget(15, 15);

  // Start and complete an initial async query on `view_root_` after destroying
  // it, leaving its receiver still bound to test stale disconnect handling.
  MockInputTargetClient::FrameSinkIdAtCallback first_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        first_callback = std::move(callback);
      });
  const viz::FrameSinkId first_root_sink_id = view_root_->GetFrameSinkId();
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(view_root_.get(), &move_event, ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !first_callback.is_null(); }));
  rwhier()->OnRenderWidgetHostViewInputDestroyed(view_root_.get());
  view_root_.reset();
  std::move(first_callback).Run(first_root_sink_id, gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));

  MockInputTargetClient::FrameSinkIdAtCallback second_callback;
  second_root.input_target_client->forward_callback_ =
      base::BindLambdaForTesting(
          [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
            second_callback = std::move(callback);
          });
  second_root.view->SetHittestResult(second_root.view.get(),
                                     /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(second_root.view.get(), &move_event,
                            ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !second_callback.is_null(); }));
  ASSERT_TRUE(targeter->is_request_in_flight_for_testing());

  input_target_client_root_->receiver_.reset();
  widget_host_root_->GetRenderInputRouter()
      ->input_target_client()
      .FlushForTesting();
  EXPECT_TRUE(targeter->is_request_in_flight_for_testing());

  rwhier()->RouteMouseEvent(third_root.view.get(), &down_event,
                            ui::LatencyInfo());
  ASSERT_EQ(1u, targeter->num_requests_in_queue_for_testing());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(second_root.view.get());
  second_root.view.reset();
  second_root.input_target_client->receiver_.reset();
  second_callback.Reset();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));
  EXPECT_EQ(0u, targeter->num_requests_in_queue_for_testing());
  EXPECT_EQ(third_root.view.get(), last_mouse_down_target());
}

// Regression test for crbug.com/589852963: when an in-flight async hit test
// times out after its root view has been destroyed, RenderWidgetTargeter must
// still flush any remaining queued events targeting other live root views.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AsyncHitTestTimeoutFlushesQueueWhenRootViewDestroyed) {
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  RootViewState second_root = MakeRootView();
  targeter->set_async_hit_test_timeout_delay_for_testing(base::Milliseconds(5));

  MockInputTargetClient::FrameSinkIdAtCallback held_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        held_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);

  blink::WebMouseEvent move_event(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  move_event.SetPositionInWidget(10, 10);
  rwhier()->RouteMouseEvent(view_root_.get(), &move_event, ui::LatencyInfo());
  ASSERT_TRUE(targeter->is_request_in_flight_for_testing());

  // Queue a Back-button MouseUp and a Left-button MouseDown on `second_root`
  // while the hit test on `view_root_` is in flight.
  second_root.view->SetHittestResult(second_root.view.get(),
                                     /*query_renderer=*/false);
  blink::WebMouseEvent back_up_event(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  back_up_event.button = blink::WebPointerProperties::Button::kBack;
  rwhier()->RouteMouseEvent(second_root.view.get(), &back_up_event,
                            ui::LatencyInfo());

  blink::WebMouseEvent down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  down_event.button = blink::WebPointerProperties::Button::kLeft;
  down_event.SetPositionInWidget(15, 15);
  rwhier()->RouteMouseEvent(second_root.view.get(), &down_event,
                            ui::LatencyInfo());
  ASSERT_EQ(2u, targeter->num_requests_in_queue_for_testing());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(view_root_.get());
  view_root_.reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));
  EXPECT_EQ(0u, targeter->num_requests_in_queue_for_testing());
  EXPECT_EQ(second_root.view.get(), last_mouse_down_target());

  input_target_client_root_->receiver_.reset();
  held_callback.Reset();
}

class RenderWidgetHostInputEventRouterDisabledKillSwitchTest
    : public RenderWidgetHostInputEventRouterTest {
 protected:
  RenderWidgetHostInputEventRouterDisabledKillSwitchTest() {
    scoped_feature_list_.InitAndDisableFeature(
        input::features::kFlushTargeterQueueOnDroppedRequest);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that disabling `kFlushTargeterQueueOnDroppedRequest` restores the
// legacy early-return behavior when an in-flight request times out after its
// root view is destroyed.
TEST_F(RenderWidgetHostInputEventRouterDisabledKillSwitchTest,
       DisabledKillSwitchSkipsFlushWhenInFlightRootViewDestroyed) {
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  RootViewState second_root = MakeRootView();
  targeter->set_async_hit_test_timeout_delay_for_testing(base::Milliseconds(5));

  MockInputTargetClient::FrameSinkIdAtCallback held_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        held_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);

  blink::WebMouseEvent move_event(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  rwhier()->RouteMouseEvent(view_root_.get(), &move_event, ui::LatencyInfo());
  ASSERT_TRUE(targeter->is_request_in_flight_for_testing());

  blink::WebMouseEvent down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  down_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(second_root.view.get(), &down_event,
                            ui::LatencyInfo());
  ASSERT_EQ(1u, targeter->num_requests_in_queue_for_testing());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(view_root_.get());
  view_root_.reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));
  EXPECT_EQ(1u, targeter->num_requests_in_queue_for_testing());
  EXPECT_EQ(nullptr, last_mouse_down_target());

  input_target_client_root_->receiver_.reset();
  held_callback.Reset();
}

// Verifies that synchronous sub-events routed during FoundTarget or
// FlushEventQueue execute immediately in causal order without draining queued
// requests onto an inner C++ stack frame.
TEST_F(RenderWidgetHostInputEventRouterTest,
       PreventNestedQueueFlushPreservesCallbackOrder) {
  ChildViewState child = MakeChildView(view_root_.get());
  ASSERT_NE(nullptr, child.view.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  MockInputTargetClient::FrameSinkIdAtCallback saved_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        saved_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);

  std::vector<int> execution_order;
  rwhier()->GetRenderWidgetHostAtPointAsynchronously(
      view_root_.get(), gfx::PointF(10, 10),
      base::BindLambdaForTesting(
          [&](base::WeakPtr<input::RenderWidgetHostViewInput>,
              std::optional<gfx::PointF>) {
            execution_order.push_back(0);
            blink::WebMouseEvent leave_event(
                blink::WebInputEvent::Type::kMouseLeave,
                blink::WebInputEvent::kNoModifiers,
                blink::WebInputEvent::GetStaticTimeStampForTests());
            rwhier()->RouteMouseEvent(view_root_.get(), &leave_event,
                                      ui::LatencyInfo());
            rwhier()->GetRenderWidgetHostAtPointAsynchronously(
                view_root_.get(), gfx::PointF(12, 12),
                base::BindLambdaForTesting(
                    [&](base::WeakPtr<input::RenderWidgetHostViewInput>,
                        std::optional<gfx::PointF>) {
                      execution_order.push_back(3);
                    }));
            EXPECT_EQ(2u, targeter->num_requests_in_queue_for_testing());
            EXPECT_EQ((std::vector<int>{0, 3}), execution_order);
          }));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !saved_callback.is_null(); }));

  rwhier()->GetRenderWidgetHostAtPointAsynchronously(
      view_root_.get(), gfx::PointF(15, 15),
      base::BindLambdaForTesting(
          [&](base::WeakPtr<input::RenderWidgetHostViewInput>,
              std::optional<gfx::PointF>) {
            execution_order.push_back(1);
            blink::WebMouseEvent leave_event(
                blink::WebInputEvent::Type::kMouseLeave,
                blink::WebInputEvent::kNoModifiers,
                blink::WebInputEvent::GetStaticTimeStampForTests());
            rwhier()->RouteMouseEvent(view_root_.get(), &leave_event,
                                      ui::LatencyInfo());
            rwhier()->GetRenderWidgetHostAtPointAsynchronously(
                view_root_.get(), gfx::PointF(18, 18),
                base::BindLambdaForTesting(
                    [&](base::WeakPtr<input::RenderWidgetHostViewInput>,
                        std::optional<gfx::PointF>) {
                      execution_order.push_back(4);
                    }));
            EXPECT_EQ(1u, targeter->num_requests_in_queue_for_testing());
            EXPECT_EQ((std::vector<int>{0, 3, 1, 4}), execution_order);
          }));
  rwhier()->GetRenderWidgetHostAtPointAsynchronously(
      view_root_.get(), gfx::PointF(20, 20),
      base::BindLambdaForTesting(
          [&](base::WeakPtr<input::RenderWidgetHostViewInput>,
              std::optional<gfx::PointF>) { execution_order.push_back(2); }));
  ASSERT_EQ(2u, targeter->num_requests_in_queue_for_testing());

  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/false);
  std::move(saved_callback).Run(view_root_->GetFrameSinkId(), gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !targeter->is_request_in_flight_for_testing() &&
           targeter->num_requests_in_queue_for_testing() == 0;
  }));

  EXPECT_EQ((std::vector<int>{0, 3, 1, 4, 2}), execution_order);
}

// Verifies TouchStart -> GestureTapDown -> TouchEnd -> GestureTap causal order
// when TouchEnd is queued behind an async TouchStart.
TEST_F(RenderWidgetHostInputEventRouterTest,
       PreventNestedQueueFlushPreservesTouchGestureOrder) {
  ChildViewState child = MakeChildView(view_root_.get());
  ASSERT_NE(nullptr, child.view.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  MockInputTargetClient::FrameSinkIdAtCallback saved_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        saved_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);

  blink::WebTouchEvent touch_start(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_start.touches_length = 1;
  touch_start.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_start.touches[0].SetPositionInWidget(10, 10);
  touch_start.unique_touch_event_id = 101;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_start, ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !saved_callback.is_null(); }));

  blink::WebTouchEvent touch_end = touch_start;
  touch_end.SetType(blink::WebInputEvent::Type::kTouchEnd);
  touch_end.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  touch_end.unique_touch_event_id = 102;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_end, ui::LatencyInfo());
  ASSERT_EQ(1u, targeter->num_requests_in_queue_for_testing());

  std::vector<blink::WebInputEvent::Type> touch_gesture_sequence;
  view_root_->set_on_process_acked_touch_event_callback(
      base::BindLambdaForTesting([&]() {
        touch_gesture_sequence.push_back(
            blink::WebInputEvent::Type::kTouchStart);
        EXPECT_EQ(1u, targeter->num_requests_in_queue_for_testing());
        blink::WebGestureEvent tap_down(
            blink::WebInputEvent::Type::kGestureTapDown,
            blink::WebInputEvent::kNoModifiers,
            blink::WebInputEvent::GetStaticTimeStampForTests(),
            blink::WebGestureDevice::kTouchscreen);
        tap_down.unique_touch_event_id = 101;
        rwhier()->RouteGestureEvent(view_root_.get(), &tap_down,
                                    ui::LatencyInfo());
        touch_gesture_sequence.push_back(view_root_->last_gesture_seen());
        EXPECT_EQ(1u, targeter->num_requests_in_queue_for_testing());

        view_root_->set_on_process_acked_touch_event_callback(
            base::BindLambdaForTesting([&]() {
              touch_gesture_sequence.push_back(
                  blink::WebInputEvent::Type::kTouchEnd);
              blink::WebGestureEvent tap(
                  blink::WebInputEvent::Type::kGestureTap,
                  blink::WebInputEvent::kNoModifiers,
                  blink::WebInputEvent::GetStaticTimeStampForTests(),
                  blink::WebGestureDevice::kTouchscreen);
              tap.unique_touch_event_id = 102;
              rwhier()->RouteGestureEvent(view_root_.get(), &tap,
                                          ui::LatencyInfo());
              touch_gesture_sequence.push_back(view_root_->last_gesture_seen());
            }));
      }));

  view_root_->set_on_process_touch_event_callback(base::BindLambdaForTesting(
      [&](const blink::WebTouchEvent& dispatched_touch) {
        rwhier()->ProcessAckedTouchEvent(
            input::TouchEventWithLatencyInfo(dispatched_touch),
            blink::mojom::InputEventResultState::kNoConsumerExists,
            view_root_.get());
      }));
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/false);
  std::move(saved_callback).Run(view_root_->GetFrameSinkId(), gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !targeter->is_request_in_flight_for_testing() &&
           targeter->num_requests_in_queue_for_testing() == 0;
  }));
  view_root_->set_on_process_touch_event_callback({});
  view_root_->set_on_process_acked_touch_event_callback({});

  EXPECT_EQ((std::vector<blink::WebInputEvent::Type>{
                blink::WebInputEvent::Type::kTouchStart,
                blink::WebInputEvent::Type::kGestureTapDown,
                blink::WebInputEvent::Type::kTouchEnd,
                blink::WebInputEvent::Type::kGestureTap}),
            touch_gesture_sequence);
}

// Verifies that deferred middle-click autoscroll (`pending_autoscroll_view_`)
// is rejected with `false` when async hit testing times out, and that a late
// reply arriving afterward is safely ignored.
TEST_F(RenderWidgetHostInputEventRouterTest,
       DeferredAutoscrollRejectedOnAsyncHitTestTimeout) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  targeter->set_async_hit_test_timeout_delay_for_testing(base::Milliseconds(5));
  MockInputTargetClient::FrameSinkIdAtCallback held_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        held_callback = std::move(callback);
      });
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/true);

  blink::WebMouseEvent middle_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down.button = blink::WebPointerProperties::Button::kMiddle;
  middle_down.SetPositionInWidget(10, 10);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down, ui::LatencyInfo());
  ASSERT_TRUE(targeter->is_request_in_flight_for_testing());

  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kDeferred,
            rwhier()->SetAutoScrollInProgress(view_root_.get(), true));

  ASSERT_TRUE(base::test::RunUntil([&]() { return !held_callback.is_null(); }));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));
  EXPECT_EQ(std::optional<bool>(false),
            view_root_->autoscroll_target_resolved_result());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  std::move(held_callback).Run(view_root_->GetFrameSinkId(), gfx::PointF());
  view_root_->GetViewRenderInputRouter()
      ->input_target_client()
      .FlushForTesting();
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
}

// Verifies that a null-RIR target invokes point callbacks with
// `(nullptr, std::nullopt)` rather than dropping the callback.
TEST_F(RenderWidgetHostInputEventRouterTest,
       NullRirTargetInvokesPointCallbackWithNull) {
  RootViewState second_root = MakeRootView();
  view_root_->SetHittestResult(second_root.view.get(),
                               /*query_renderer=*/false);
  second_root.view->set_force_null_rir(true);
  bool point_callback_ran = false;
  base::WeakPtr<input::RenderWidgetHostViewInput> point_target;
  rwhier()->GetRenderWidgetHostAtPointAsynchronously(
      view_root_.get(), gfx::PointF(5, 5),
      base::BindLambdaForTesting(
          [&](base::WeakPtr<input::RenderWidgetHostViewInput> view,
              std::optional<gfx::PointF> point) {
            point_callback_ran = true;
            point_target = std::move(view);
            EXPECT_FALSE(point.has_value());
          }));
  second_root.view->set_force_null_rir(false);

  EXPECT_TRUE(point_callback_ran);
  EXPECT_EQ(nullptr, point_target.get());
}

// Verifies that non-synthetic touchscreen gestures (`unique_touch_event_id ==
// 0`) handle null-RIR targets without hitting a DCHECK.
TEST_F(RenderWidgetHostInputEventRouterTest,
       NullRirTargetHandlesAndroidTouchscreenGestureWithoutDcheck) {
  RootViewState second_root = MakeRootView();
  view_root_->SetHittestResult(second_root.view.get(),
                               /*query_renderer=*/false);
  second_root.view->set_force_null_rir(true);

  blink::WebGestureEvent android_gesture(
      blink::WebInputEvent::Type::kGestureTapDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests(),
      blink::WebGestureDevice::kTouchscreen);
  android_gesture.unique_touch_event_id = 0;
  rwhier()->RouteGestureEvent(view_root_.get(), &android_gesture,
                              ui::LatencyInfo());
  second_root.view->set_force_null_rir(false);

  EXPECT_EQ(std::optional<blink::mojom::InputEventResultState>(
                blink::mojom::InputEventResultState::kNoConsumerExists),
            view_root_->last_gesture_ack_result());
}

// Verifies that a null root view invokes point callbacks with
// `(nullptr, std::nullopt)` rather than crashing or dropping the callback.
TEST_F(RenderWidgetHostInputEventRouterTest,
       NullRootViewInvokesPointCallbackWithNull) {
  bool null_root_callback_ran = false;
  rwhier()->GetRenderWidgetHostAtPointAsynchronously(
      /*root_view=*/nullptr, gfx::PointF(1, 1),
      base::BindLambdaForTesting(
          [&](base::WeakPtr<input::RenderWidgetHostViewInput> view,
              std::optional<gfx::PointF> point) {
            null_root_callback_ran = true;
            EXPECT_EQ(nullptr, view.get());
            EXPECT_FALSE(point.has_value());
          }));
  EXPECT_TRUE(null_root_callback_ran);
}

// Verifies that stale non-autoscrolling `middle_click_result_` is cleared on a
// new async middle-click, point callbacks queued on an invalidated root view
// still run with `(nullptr, std::nullopt)`, and cross-root MouseMove events do
// not coalesce into invalidated requests.
TEST_F(RenderWidgetHostInputEventRouterTest,
       StaleMiddleClickResultClearedAndCrossRootMouseMoveDoesNotCoalesce) {
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  RootViewState second_root = MakeRootView();

  blink::WebMouseEvent middle_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down.button = blink::WebPointerProperties::Button::kMiddle;
  middle_down.SetPositionInWidget(10, 10);

  second_root.view->SetHittestResult(second_root.view.get(),
                                     /*query_renderer=*/false);
  rwhier()->RouteMouseEvent(second_root.view.get(), &middle_down,
                            ui::LatencyInfo());
  ASSERT_FALSE(targeter->is_auto_scroll_in_progress());

  MockInputTargetClient::FrameSinkIdAtCallback second_held_callback;
  second_root.input_target_client->forward_callback_ =
      base::BindLambdaForTesting(
          [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
            second_held_callback = std::move(callback);
          });
  second_root.view->SetHittestResult(second_root.view.get(),
                                     /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(second_root.view.get(), &middle_down,
                            ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !second_held_callback.is_null(); }));
  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kDeferred,
            rwhier()->SetAutoScrollInProgress(second_root.view.get(), true));

  bool invalidated_queued_callback_ran = false;
  rwhier()->GetRenderWidgetHostAtPointAsynchronously(
      second_root.view.get(), gfx::PointF(3, 3),
      base::BindLambdaForTesting(
          [&](base::WeakPtr<input::RenderWidgetHostViewInput> view,
              std::optional<gfx::PointF> point) {
            invalidated_queued_callback_ran = true;
            EXPECT_EQ(nullptr, view.get());
            EXPECT_FALSE(point.has_value());
          }));
  blink::WebMouseEvent move_event(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  rwhier()->RouteMouseEvent(second_root.view.get(), &move_event,
                            ui::LatencyInfo());
  rwhier()->RemoveFrameSinkIdOwner(second_root.view->GetFrameSinkId());
  // A subsequent MouseMove on `view_root_` must not coalesce into
  // `second_root`'s invalidated request.
  rwhier()->RouteMouseEvent(view_root_.get(), &move_event, ui::LatencyInfo());
  EXPECT_EQ(3u, targeter->num_requests_in_queue_for_testing());

  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/false);
  std::move(second_held_callback)
      .Run(second_root.view->GetFrameSinkId(), gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return invalidated_queued_callback_ran &&
           targeter->num_requests_in_queue_for_testing() == 0;
  }));
}

// Verifies that synchronous router destruction during FlushEventQueue exits
// cleanly without dispatching subsequent queued callbacks.
TEST_F(RenderWidgetHostInputEventRouterTest,
       SynchronousRouterDestructionDuringFlushExitsCleanly) {
  ChildViewState child = MakeChildView(view_root_.get());
  ASSERT_NE(nullptr, child.view.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  MockInputTargetClient::FrameSinkIdAtCallback held_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        held_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);

  blink::WebMouseEvent move_event(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  rwhier()->RouteMouseEvent(view_root_.get(), &move_event, ui::LatencyInfo());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !held_callback.is_null(); }));

  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/false);
  bool first_callback_ran = false;
  bool second_callback_ran = false;
  rwhier()->GetRenderWidgetHostAtPointAsynchronously(
      view_root_.get(), gfx::PointF(10, 10),
      base::BindLambdaForTesting(
          [&](base::WeakPtr<input::RenderWidgetHostViewInput>,
              std::optional<gfx::PointF>) {
            first_callback_ran = true;
            delegate_->ResetInputEventRouter();
          }));
  rwhier()->GetRenderWidgetHostAtPointAsynchronously(
      view_root_.get(), gfx::PointF(20, 20),
      base::BindLambdaForTesting(
          [&](base::WeakPtr<input::RenderWidgetHostViewInput>,
              std::optional<gfx::PointF>) { second_callback_ran = true; }));
  ASSERT_EQ(2u, targeter->num_requests_in_queue_for_testing());

  std::move(held_callback).Run(view_root_->GetFrameSinkId(), gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return first_callback_ran && rwhier() == nullptr; }));

  EXPECT_FALSE(second_callback_ran);
}

// Verifies that coalescing a queued MouseMove refreshes the targeting request's
// cached location so subsequent hit testing uses the second event's position.
TEST_F(RenderWidgetHostInputEventRouterTest,
       CoalescedMouseMoveUsesUpdatedEventLocation) {
  ChildViewState child = MakeChildView(view_root_.get());
  ASSERT_NE(nullptr, child.view.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  MockInputTargetClient::FrameSinkIdAtCallback first_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        first_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);

  blink::WebMouseEvent initial_move(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  initial_move.SetPositionInWidget(5, 5);
  rwhier()->RouteMouseEvent(view_root_.get(), &initial_move, ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !first_callback.is_null(); }));

  blink::WebMouseEvent queued_move_1 = initial_move;
  queued_move_1.SetPositionInWidget(10, 20);
  rwhier()->RouteMouseEvent(view_root_.get(), &queued_move_1,
                            ui::LatencyInfo());

  blink::WebMouseEvent queued_move_2 = initial_move;
  queued_move_2.SetPositionInWidget(42, 84);
  rwhier()->RouteMouseEvent(view_root_.get(), &queued_move_2,
                            ui::LatencyInfo());
  ASSERT_EQ(1u, targeter->num_requests_in_queue_for_testing());

  MockInputTargetClient::FrameSinkIdAtCallback coalesced_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        coalesced_callback = std::move(callback);
      });
  std::move(first_callback).Run(view_root_->GetFrameSinkId(), gfx::PointF());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !coalesced_callback.is_null(); }));
  EXPECT_EQ(gfx::PointF(42, 84), input_target_client_root_->last_point_);

  std::move(coalesced_callback)
      .Run(view_root_->GetFrameSinkId(), gfx::PointF(42, 84));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));
}

// Verifies that when a queried child OOPIF is unregistered before its
// FoundFrameSinkId reply arrives, RenderWidgetTargeter falls back to
// `last_request_target` (its live parent) rather than dropping the event.
TEST_F(RenderWidgetHostInputEventRouterTest,
       FoundFrameSinkIdFallsBackToParentWhenQueriedChildUnregistered) {
  ChildViewState child = MakeChildView(view_root_.get());
  ChildViewState grandchild = MakeChildView(child.view.get());
  ASSERT_NE(nullptr, child.view.get());
  ASSERT_NE(nullptr, grandchild.view.get());

  mojo::Remote<viz::mojom::InputTargetClient> child_client_remote;
  auto child_client = std::make_unique<MockInputTargetClient>(
      child_client_remote.BindNewPipeAndPassReceiver());
  child.widget_host->GetRenderInputRouter()->SetInputTargetClientForTesting(
      std::move(child_client_remote));

  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  MockInputTargetClient::FrameSinkIdAtCallback root_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        root_callback = std::move(callback);
      });
  MockInputTargetClient::FrameSinkIdAtCallback child_callback;
  child_client->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        child_callback = std::move(callback);
      });

  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);
  blink::WebMouseEvent down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  down_event.button = blink::WebPointerProperties::Button::kLeft;
  down_event.SetPositionInWidget(15, 15);
  rwhier()->RouteMouseEvent(view_root_.get(), &down_event, ui::LatencyInfo());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !root_callback.is_null(); }));

  // Root replies with `child`, which has an embedded grandchild so targeting
  // continues asynchronously into `child` with `last_request_target = root`.
  const viz::FrameSinkId child_sink_id = child.view->GetFrameSinkId();
  std::move(root_callback).Run(child_sink_id, gfx::PointF(15, 15));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !child_callback.is_null(); }));

  // Unregister `child` before its reply arrives.
  rwhier()->RemoveFrameSinkIdOwner(child_sink_id);
  std::move(child_callback).Run(child_sink_id, gfx::PointF(15, 15));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));

  EXPECT_EQ(view_root_.get(), last_mouse_down_target());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(grandchild.view.get());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Verifies that if OnAutoscrollTargetResolved unregisters the root view during
// FoundFrameSinkId while the resolved child target remains registered, the
// middle-click request is dropped cleanly and queued events for other live root
// views are flushed.
TEST_F(RenderWidgetHostInputEventRouterTest,
       UnregisteringRootViewDuringFoundFrameSinkIdAutoscrollDropsEvent) {
  ChildViewState child = MakeChildView(view_root_.get());
  ASSERT_NE(nullptr, child.view.get());
  RootViewState second_root = MakeRootView();
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  bool child_received_middle_down = false;
  child.view->set_on_process_mouse_event_callback(
      base::BindLambdaForTesting([&](const blink::WebMouseEvent& event) {
        if (event.GetType() == blink::WebInputEvent::Type::kMouseDown) {
          child_received_middle_down = true;
        }
      }));

  MockInputTargetClient::FrameSinkIdAtCallback held_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        held_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);

  blink::WebMouseEvent middle_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down.button = blink::WebPointerProperties::Button::kMiddle;
  middle_down.SetPositionInWidget(10, 10);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down, ui::LatencyInfo());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !held_callback.is_null(); }));

  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kDeferred,
            rwhier()->SetAutoScrollInProgress(view_root_.get(), true));

  blink::WebMouseEvent left_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  left_down.button = blink::WebPointerProperties::Button::kLeft;
  left_down.SetPositionInWidget(15, 15);
  rwhier()->RouteMouseEvent(second_root.view.get(), &left_down,
                            ui::LatencyInfo());
  ASSERT_EQ(1u, targeter->num_requests_in_queue_for_testing());

  const viz::FrameSinkId root_sink_id = view_root_->GetFrameSinkId();
  view_root_->set_on_autoscroll_target_resolved_callback(
      base::BindLambdaForTesting(
          [&]() { rwhier()->RemoveFrameSinkIdOwner(root_sink_id); }));

  // Resolve to the still-registered child view so only
  // `request.ResetRootView()` prevents dispatching `middle_down` to
  // `child.view`.
  std::move(held_callback)
      .Run(child.view->GetFrameSinkId(), gfx::PointF(10, 10));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !targeter->is_request_in_flight_for_testing() &&
           targeter->num_requests_in_queue_for_testing() == 0;
  }));

  EXPECT_FALSE(child_received_middle_down);
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_EQ(second_root.view.get(), last_mouse_down_target());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Verifies that if OnAutoscrollTargetResolved unregisters a distinct child
// target view during FoundTarget while `root_view` remains registered, the
// unregistered target is not dispatched to or stored in
// `last_mouse_down_target_`.
TEST_F(
    RenderWidgetHostInputEventRouterTest,
    UnregisteringTargetDuringFoundTargetAutoscrollDoesNotStoreDanglingTarget) {
  ChildViewState child = MakeChildView(view_root_.get());
  ChildViewState grandchild = MakeChildView(child.view.get());
  ASSERT_NE(nullptr, child.view.get());
  ASSERT_NE(nullptr, grandchild.view.get());

  mojo::Remote<viz::mojom::InputTargetClient> child_client_remote;
  auto child_client = std::make_unique<MockInputTargetClient>(
      child_client_remote.BindNewPipeAndPassReceiver());
  child.widget_host->GetRenderInputRouter()->SetInputTargetClientForTesting(
      std::move(child_client_remote));

  bool child_received_middle_down = false;
  child.view->set_on_process_mouse_event_callback(
      base::BindLambdaForTesting([&](const blink::WebMouseEvent& event) {
        if (event.GetType() == blink::WebInputEvent::Type::kMouseDown) {
          child_received_middle_down = true;
        }
      }));

  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  MockInputTargetClient::FrameSinkIdAtCallback root_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        root_callback = std::move(callback);
      });
  MockInputTargetClient::FrameSinkIdAtCallback child_callback;
  child_client->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        child_callback = std::move(callback);
      });

  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);

  blink::WebMouseEvent middle_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down.button = blink::WebPointerProperties::Button::kMiddle;
  middle_down.SetPositionInWidget(10, 10);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down, ui::LatencyInfo());
  ASSERT_TRUE(targeter->is_request_in_flight_for_testing());

  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kDeferred,
            rwhier()->SetAutoScrollInProgress(view_root_.get(), true));

  ASSERT_TRUE(base::test::RunUntil([&]() { return !root_callback.is_null(); }));

  // Root replies with `child`, continuing async hit testing into `child`.
  const viz::FrameSinkId child_sink_id = child.view->GetFrameSinkId();
  std::move(root_callback).Run(child_sink_id, gfx::PointF(10, 10));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !child_callback.is_null(); }));

  // Keep `view_root_` registered and unregister `child` inside
  // OnAutoscrollTargetResolved when `child`'s InputTargetClient disconnects and
  // enters FoundTarget(child.view, ...).
  view_root_->set_on_autoscroll_target_resolved_callback(
      base::BindLambdaForTesting(
          [&]() { rwhier()->RemoveFrameSinkIdOwner(child_sink_id); }));

  child_client->receiver_.reset();
  child_callback.Reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));

  EXPECT_FALSE(child_received_middle_down);
  EXPECT_EQ(nullptr, last_mouse_down_target());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(grandchild.view.get());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Verifies that dropping an in-flight kTouchStart when its root view is
// destroyed does not leak `active_touches_` or wedge subsequent kTouchStart
// routing on another live root view.
TEST_F(RenderWidgetHostInputEventRouterTest,
       DroppedInFlightTouchStartDoesNotWedgeActiveTouches) {
  RootViewState second_root = MakeRootView();
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  MockInputTargetClient::FrameSinkIdAtCallback held_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        held_callback = std::move(callback);
      });
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);

  blink::WebTouchEvent touch_start_1(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_start_1.touches_length = 1;
  touch_start_1.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_start_1.touches[0].SetPositionInWidget(10, 10);
  touch_start_1.unique_touch_event_id = 201;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_start_1,
                            ui::LatencyInfo());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !held_callback.is_null(); }));

  int second_root_touches = 0;
  second_root.view->set_on_process_touch_event_callback(
      base::BindLambdaForTesting(
          [&](const blink::WebTouchEvent&) { ++second_root_touches; }));
  second_root.view->SetHittestResult(second_root.view.get(),
                                     /*query_renderer=*/false);

  blink::WebTouchEvent touch_start_2 = touch_start_1;
  touch_start_2.unique_touch_event_id = 202;
  rwhier()->RouteTouchEvent(second_root.view.get(), &touch_start_2,
                            ui::LatencyInfo());
  ASSERT_EQ(1u, targeter->num_requests_in_queue_for_testing());

  const viz::FrameSinkId first_sink_id = view_root_->GetFrameSinkId();
  rwhier()->OnRenderWidgetHostViewInputDestroyed(view_root_.get());
  view_root_.reset();
  std::move(held_callback).Run(first_sink_id, gfx::PointF(10, 10));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !targeter->is_request_in_flight_for_testing() &&
           targeter->num_requests_in_queue_for_testing() == 0;
  }));

  EXPECT_EQ(1, second_root_touches);

  // Ending the sequence on `second_root` and starting another touch sequence
  // must continue to route normally.
  blink::WebTouchEvent touch_end_2 = touch_start_2;
  touch_end_2.SetType(blink::WebInputEvent::Type::kTouchEnd);
  touch_end_2.touches[0].state = blink::WebTouchPoint::State::kStateReleased;
  touch_end_2.unique_touch_event_id = 203;
  rwhier()->RouteTouchEvent(second_root.view.get(), &touch_end_2,
                            ui::LatencyInfo());
  EXPECT_EQ(2, second_root_touches);

  blink::WebTouchEvent touch_start_3 = touch_start_1;
  touch_start_3.unique_touch_event_id = 204;
  rwhier()->RouteTouchEvent(second_root.view.get(), &touch_start_3,
                            ui::LatencyInfo());
  EXPECT_EQ(3, second_root_touches);
}

// Verifies that a sequence-start kTouchStart whose resolved target has a null
// RenderInputRouter does not double-increment `active_touches_` or wedge
// subsequent touch routing.
TEST_F(RenderWidgetHostInputEventRouterTest,
       NullRirTouchStartDoesNotWedgeActiveTouches) {
  RootViewState second_root = MakeRootView();
  view_root_->SetHittestResult(second_root.view.get(),
                               /*query_renderer=*/false);
  second_root.view->set_force_null_rir(true);

  blink::WebTouchEvent touch_start_1(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_start_1.touches_length = 1;
  touch_start_1.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_start_1.touches[0].SetPositionInWidget(10, 10);
  touch_start_1.unique_touch_event_id = 301;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_start_1,
                            ui::LatencyInfo());
  second_root.view->set_force_null_rir(false);

  int root_touches = 0;
  view_root_->set_on_process_touch_event_callback(base::BindLambdaForTesting(
      [&](const blink::WebTouchEvent&) { ++root_touches; }));
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/false);

  blink::WebTouchEvent touch_start_2 = touch_start_1;
  touch_start_2.unique_touch_event_id = 302;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_start_2,
                            ui::LatencyInfo());
  EXPECT_EQ(1, root_touches);
}

// Verifies that when |root_view| receives additional MouseUp events and
// survives dispatch to a child target, |root_view| receives the MouseUp.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AdditionalMouseUpDispatchedToRootViewWhenTargetIsChild) {
  ChildViewState child = MakeChildView(view_root_.get());
  view_root_->SetHittestResult(view_root_.get(), false);
  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down, ui::LatencyInfo());
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  ASSERT_EQ(view_root_.get(), additional_mouse_up_target());

  view_root_->SetHittestResult(child.view.get(), false);
  blink::WebMouseEvent mouse_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up.button = blink::WebPointerProperties::Button::kBack;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up, ui::LatencyInfo());

  EXPECT_EQ(blink::WebInputEvent::Type::kMouseUp,
            view_root_->last_mouse_event_seen());
}

// Regression test for crbug.com/592265120. When root_view receives additional
// MouseUp events (e.g. during main-frame autoscroll selection), dispatching
// MouseUp to a child target can synchronously destroy |root_view|.
// DispatchMouseEvent must not dereference the destroyed |root_view|.
TEST_F(RenderWidgetHostInputEventRouterTest,
       MouseUpDestroysRootViewWithAdditionalMouseUpEnabled) {
  ChildViewState child = MakeChildView(view_root_.get());
  view_root_->SetHittestResult(view_root_.get(), false);
  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down, ui::LatencyInfo());
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  ASSERT_EQ(view_root_.get(), additional_mouse_up_target());

  view_root_->SetHittestResult(child.view.get(), false);
  bool child_processed_mouse_up = false;
  child.view->set_on_process_mouse_event_callback(
      base::BindLambdaForTesting([&](const blink::WebMouseEvent& event) {
        if (event.GetType() == blink::WebInputEvent::Type::kMouseUp) {
          child_processed_mouse_up = true;
          child.frame_connector->ClearViews();
          view_root_.release()->DestroyOrDefer();
        }
      }));

  blink::WebMouseEvent mouse_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up.button = blink::WebPointerProperties::Button::kBack;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up, ui::LatencyInfo());

  EXPECT_TRUE(child_processed_mouse_up);
}

// Regression test for crbug.com/592265120. Exercises the queued-event flush
// path where completing an in-flight async hit test flushes a queued MouseUp
// to a child view whose synchronous handling destroys |root_view|.
TEST_F(RenderWidgetHostInputEventRouterTest,
       QueuedMouseUpDestroysRootViewOnFlush) {
  ChildViewState child = MakeChildView(view_root_.get());
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/false);
  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down, ui::LatencyInfo());
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  ASSERT_EQ(view_root_.get(), additional_mouse_up_target());

  // Start an async hit test with a dragged MouseMove so the active gesture and
  // additional MouseUp target remain armed while subsequent events queue.
  base::RunLoop hit_test_loop;
  MockInputTargetClient::FrameSinkIdAtCallback pending_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        pending_callback = std::move(callback);
        hit_test_loop.Quit();
      });
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/true);

  blink::WebMouseEvent mouse_drag(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_drag, ui::LatencyInfo());
  hit_test_loop.Run();
  ASSERT_TRUE(pending_callback);

  // Enqueue a MouseUp and a trailing MouseMove behind the in-flight query.
  blink::WebMouseEvent mouse_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up.button = blink::WebPointerProperties::Button::kBack;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up, ui::LatencyInfo());

  blink::WebMouseEvent mouse_move(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());
  ASSERT_EQ(2u, rwhier()
                    ->GetRenderWidgetTargeterForTests()
                    ->num_requests_in_queue_for_testing());

  // Make subsequent hit tests resolve synchronously to |child.view|.
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/false);

  bool child_processed_mouse_up = false;
  child.view->set_on_process_mouse_event_callback(
      base::BindLambdaForTesting([&](const blink::WebMouseEvent& event) {
        if (event.GetType() == blink::WebInputEvent::Type::kMouseUp) {
          child_processed_mouse_up = true;
          child.frame_connector->ClearViews();
          view_root_.release()->DestroyOrDefer();
        }
      }));

  // Complete the in-flight hit test so RenderWidgetTargeter::FlushEventQueue()
  // dispatches the queued MouseUp and trailing MouseMove.
  std::move(pending_callback).Run(child.view->GetFrameSinkId(), gfx::PointF());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return child_processed_mouse_up &&
           rwhier()->GetRenderWidgetTargeterForTests()
                   ->num_requests_in_queue_for_testing() == 0u;
  }));
}

// Verifies that destroying the input event router (and its targeter) during
// queued MouseUp dispatch does not cause a use-after-free in
// DispatchMouseEvent or RenderWidgetTargeter::FlushEventQueue.
TEST_F(RenderWidgetHostInputEventRouterTest,
       MouseUpDestroysRouterDuringFlushWithAdditionalMouseUpEnabled) {
  ChildViewState child = MakeChildView(view_root_.get());
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/false);
  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down, ui::LatencyInfo());
  rwhier()->RootViewReceivesMouseUpIfNecessary(view_root_.get(), true);
  ASSERT_EQ(view_root_.get(), additional_mouse_up_target());
  view_root_->Reset();

  base::RunLoop hit_test_loop;
  MockInputTargetClient::FrameSinkIdAtCallback pending_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        pending_callback = std::move(callback);
        hit_test_loop.Quit();
      });
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/true);

  blink::WebMouseEvent mouse_drag(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_drag, ui::LatencyInfo());
  hit_test_loop.Run();
  ASSERT_TRUE(pending_callback);

  blink::WebMouseEvent mouse_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up, ui::LatencyInfo());

  blink::WebMouseEvent mouse_move(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());

  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/false);

  bool router_destroyed = false;
  child.view->set_on_process_mouse_event_callback(
      base::BindLambdaForTesting([&](const blink::WebMouseEvent& event) {
        if (event.GetType() == blink::WebInputEvent::Type::kMouseUp) {
          router_destroyed = true;
          delegate_->ResetInputEventRouter();
        }
      }));

  std::move(pending_callback).Run(child.view->GetFrameSinkId(), gfx::PointF());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return router_destroyed && rwhier() == nullptr; }));
  EXPECT_EQ(0, view_root_->mouse_up_count());
  EXPECT_NE(blink::WebInputEvent::Type::kMouseUp,
            view_root_->last_mouse_event_seen());
}

// Verifies that SendMouseEnterOrLeaveEvents and DispatchMouseEvent safely
// handle synchronous destruction of |root_view| during a MouseLeave dispatch.
TEST_F(RenderWidgetHostInputEventRouterTest,
       SendMouseEnterOrLeaveDestroysRootView) {
  ChildViewState child1 = MakeChildView(view_root_.get());
  ChildViewState child2 = MakeChildView(view_root_.get());

  blink::WebMouseEvent mouse_move(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  view_root_->SetHittestResult(child1.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());
  ASSERT_EQ(child1.view.get(), rwhier()->GetLastMouseMoveTargetForTest());

  bool destroyed_root = false;
  bool child2_processed_event = false;
  child2.view->set_on_process_mouse_event_callback(base::BindLambdaForTesting(
      [&](const blink::WebMouseEvent&) { child2_processed_event = true; }));
  child1.view->set_on_process_mouse_event_callback(
      base::BindLambdaForTesting([&](const blink::WebMouseEvent& event) {
        if (event.GetType() == blink::WebInputEvent::Type::kMouseLeave) {
          destroyed_root = true;
          child1.frame_connector->ClearViews();
          child2.frame_connector->ClearViews();
          view_root_.release()->DestroyOrDefer();
        }
      }));

  view_root_->SetHittestResult(child2.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());

  EXPECT_TRUE(destroyed_root);
  EXPECT_FALSE(child2_processed_event);
  EXPECT_EQ(nullptr, rwhier()->GetLastMouseMoveTargetForTest());
  EXPECT_EQ(nullptr, rwhier()->GetLastMouseMoveRootViewForTest());
}

// Verifies that SendMouseEnterOrLeaveEvents and DispatchMouseEvent safely
// handle synchronous destruction of the target view during a MouseLeave
// dispatch.
TEST_F(RenderWidgetHostInputEventRouterTest,
       SendMouseEnterOrLeaveDestroysTarget) {
  ChildViewState child1 = MakeChildView(view_root_.get());
  ChildViewState child2 = MakeChildView(view_root_.get());

  blink::WebMouseEvent mouse_move(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  view_root_->SetHittestResult(child1.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());
  ASSERT_EQ(child1.view.get(), rwhier()->GetLastMouseMoveTargetForTest());

  bool destroyed_target = false;
  bool target_processed_event = false;
  child2.view->set_on_process_mouse_event_callback(base::BindLambdaForTesting(
      [&](const blink::WebMouseEvent&) { target_processed_event = true; }));
  child1.view->set_on_process_mouse_event_callback(
      base::BindLambdaForTesting([&](const blink::WebMouseEvent& event) {
        if (event.GetType() == blink::WebInputEvent::Type::kMouseLeave) {
          destroyed_target = true;
          child2.frame_connector.reset();
          child2.view.release()->DestroyOrDefer();
        }
      }));

  view_root_->SetHittestResult(child2.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());

  EXPECT_TRUE(destroyed_target);
  EXPECT_FALSE(target_processed_event);
  // Ensure |last_mouse_move_target_| was not set to the destroyed target.
  EXPECT_EQ(child1.view.get(), rwhier()->GetLastMouseMoveTargetForTest());
}

// Verifies that releasing mouse capture on MouseUp does not dangle
// |hit_test_result.view| or dereference it in UpdateViewUnderCursor when
// SendMouseEnterOrLeaveEvents synchronously destroys the hit-test view.
TEST_F(RenderWidgetHostInputEventRouterTest,
       MouseUpCaptureReleaseDestroysHitTestView) {
  ChildViewState child1 = MakeChildView(view_root_.get());
  ChildViewState child2 = MakeChildView(view_root_.get());

  // Move over |child1|, press mouse down, and establish mouse capture.
  view_root_->SetHittestResult(child1.view.get(), false);
  blink::WebMouseEvent mouse_move(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());
  ASSERT_EQ(child1.view.get(), rwhier()->GetLastMouseMoveTargetForTest());

  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_down, ui::LatencyInfo());
  rwhier()->SetMouseCaptureTarget(child1.view.get(), true);
  ASSERT_EQ(child1.view.get(), mouse_capture_target());

  // On MouseUp, hit testing finds |child2| while capture targets |child1|.
  // Destroying |child2| during |child1|'s MouseLeave must not leave a dangling
  // raw_ptr or pass the destroyed view to CursorManager.
  bool destroyed_hit_test_view = false;
  bool child1_processed_mouse_up = false;
  bool child2_processed_event = false;
  child2.view->set_on_process_mouse_event_callback(base::BindLambdaForTesting(
      [&](const blink::WebMouseEvent&) { child2_processed_event = true; }));
  child1.view->set_on_process_mouse_event_callback(
      base::BindLambdaForTesting([&](const blink::WebMouseEvent& event) {
        if (event.GetType() == blink::WebInputEvent::Type::kMouseLeave) {
          destroyed_hit_test_view = true;
          child2.frame_connector.reset();
          child2.view.release()->DestroyOrDefer();
        } else if (event.GetType() == blink::WebInputEvent::Type::kMouseUp) {
          child1_processed_mouse_up = true;
        }
      }));

  view_root_->SetHittestResult(child2.view.get(), false);
  blink::WebMouseEvent mouse_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_up, ui::LatencyInfo());

  EXPECT_TRUE(destroyed_hit_test_view);
  EXPECT_FALSE(child2_processed_event);
  EXPECT_TRUE(child1_processed_mouse_up);
  EXPECT_EQ(nullptr, mouse_capture_target());
  EXPECT_EQ(child1.view.get(), rwhier()->GetLastMouseMoveTargetForTest());
}

// Regression test for crbug.com/586382052: asynchronous point/callback
// hit-testing (used by OS drag-and-drop) must still query the embedding
// renderer on `kHitTestAsk` regions while middle-click autoscroll is active,
// while routed WebInputEvents stay latched to the autoscroll target.
TEST_F(RenderWidgetHostInputEventRouterTest,
       PointTargetingQueriesRendererDuringAutoscroll) {
  ChildViewState child = MakeChildView(view_root_.get());
  constexpr gfx::Vector2dF kChildOffset(20, 30);
  view_root_->SetOffset(kChildOffset);

  // 1. Route a middle-click MouseDown to `child` and start autoscroll.
  blink::WebMouseEvent middle_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down.button = blink::WebPointerProperties::Button::kMiddle;
  middle_down.SetPositionInWidget(50, 60);
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down, ui::LatencyInfo());

  ASSERT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kProcessed,
            rwhier()->SetAutoScrollInProgress(child.view.get(), true));
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  // 2. When an element in the embedding frame overlaps `child` (`kHitTestAsk`),
  // point-based targeting must still query the renderer and resolve to
  // `view_root_` when the root claims the point.
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/true);
  constexpr gfx::PointF kOverlapPoint(70, 80);
  bool queried_root_client = false;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        queried_root_client = true;
        std::move(callback).Run(view_root_->GetFrameSinkId(), kOverlapPoint);
      });

  base::WeakPtr<input::RenderWidgetHostViewInput> resolved_target;
  std::optional<gfx::PointF> resolved_point;
  base::RunLoop loop1;
  rwhier()->GetRenderWidgetHostAtPointAsynchronously(
      view_root_.get(), kOverlapPoint,
      base::BindLambdaForTesting(
          [&](base::WeakPtr<input::RenderWidgetHostViewInput> view,
              std::optional<gfx::PointF> point) {
            resolved_target = view;
            resolved_point = point;
            loop1.Quit();
          }));
  loop1.Run();
  EXPECT_TRUE(queried_root_client);
  EXPECT_EQ(view_root_.get(), resolved_target.get());
  EXPECT_EQ(kOverlapPoint, resolved_point);

  // 3. Routed WebInputEvents remain latched to `child` during autoscroll.
  blink::WebMouseEvent mouse_move(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_move.SetPositionInWidget(kOverlapPoint.x(), kOverlapPoint.y());
  rwhier()->RouteMouseEvent(view_root_.get(), &mouse_move, ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), rwhier()->GetLastMouseMoveTargetForTest());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  // 4. Non-regression: when the embedding renderer confirms the point hits
  // `child`, point-based targeting resolves to `child` with transformed local
  // coordinates.
  constexpr gfx::PointF kChildLocalPoint = kOverlapPoint - kChildOffset;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        std::move(callback).Run(child.view->GetFrameSinkId(), kChildLocalPoint);
      });

  resolved_target = nullptr;
  resolved_point.reset();
  base::RunLoop loop2;
  rwhier()->GetRenderWidgetHostAtPointAsynchronously(
      view_root_.get(), kOverlapPoint,
      base::BindLambdaForTesting(
          [&](base::WeakPtr<input::RenderWidgetHostViewInput> view,
              std::optional<gfx::PointF> point) {
            resolved_target = view;
            resolved_point = point;
            loop2.Quit();
          }));
  loop2.Run();
  EXPECT_EQ(child.view.get(), resolved_target.get());
  EXPECT_EQ(kChildLocalPoint, resolved_point);

  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kProcessed,
            rwhier()->SetAutoScrollInProgress(child.view.get(), false));
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Regression test for crbug.com/586382052: verifies stale middle-click target
// invalidation on TouchStart and pending slot protection during async
// middle-click hit testing.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AutoscrollTouchInvalidationAndPendingSlotOwnership) {
  ChildViewState child = MakeChildView(view_root_.get());
  ChildViewState other_child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  blink::WebMouseEvent middle_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down.button = blink::WebPointerProperties::Button::kMiddle;
  middle_down.SetPositionInWidget(50, 50);

  // 1. An unconsumed middle click on `child` is cleared by a subsequent
  // TouchStart so `child` cannot arm autoscroll later.
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down, ui::LatencyInfo());
  blink::WebTouchEvent touch_start(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_start.touches_length = 1;
  touch_start.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_start.unique_touch_event_id = 1;
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/false);
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_start, ui::LatencyInfo());
  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kFailed,
            rwhier()->SetAutoScrollInProgress(child.view.get(), true));

  // 2. While async middle-click targeting is in flight, another view cannot
  // overwrite or clear the pending autoscroll slot.
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/true);
  MockInputTargetClient::FrameSinkIdAtCallback held_callback;
  base::RunLoop query_loop;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        held_callback = std::move(callback);
        query_loop.Quit();
      });
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down, ui::LatencyInfo());
  query_loop.Run();
  ASSERT_TRUE(held_callback);

  auto* child_frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());
  child_frame_widget_host->AutoscrollStart(gfx::PointF(50, 50));
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());
  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kFailed,
            rwhier()->SetAutoScrollInProgress(other_child.view.get(), true));
  rwhier()->SetAutoScrollInProgress(other_child.view.get(), false);

  std::move(held_callback)
      .Run(child.view->GetFrameSinkId(), gfx::PointF(50, 50));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));
  EXPECT_TRUE(child.widget_host->IsAutoscrollInProgress());
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());
  child_frame_widget_host->AutoscrollEnd();
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(other_child.view.get());
}

#if defined(USE_AURA)
// Mock the DelegatedInkPointRenderer to grab the delegated ink points as they
// are shipped off to viz from the browser process.
class MockDelegatedInkPointRenderer
    : public gfx::mojom::DelegatedInkPointRenderer {
 public:
  explicit MockDelegatedInkPointRenderer(
      mojo::PendingReceiver<gfx::mojom::DelegatedInkPointRenderer> receiver)
      : receiver_(this, std::move(receiver)) {}

  void StoreDelegatedInkPoint(const gfx::DelegatedInkPoint& point) override {
    delegated_ink_point_ = point;
  }

  bool HasDelegatedInkPoint() { return delegated_ink_point_.has_value(); }

  gfx::DelegatedInkPoint GetDelegatedInkPoint() {
    gfx::DelegatedInkPoint point = delegated_ink_point_.value();
    delegated_ink_point_.reset();
    return point;
  }

  void ClearDelegatedInkPoint() { delegated_ink_point_.reset(); }

  void ResetPrediction() override { prediction_reset_ = true; }
  bool GetPredictionState() {
    bool state = prediction_reset_;
    prediction_reset_ = false;
    return state;
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  void ResetReceiver() { receiver_.reset(); }
  bool ReceiverIsBound() { return receiver_.is_bound(); }

 private:
  mojo::Receiver<gfx::mojom::DelegatedInkPointRenderer> receiver_;
  std::optional<gfx::DelegatedInkPoint> delegated_ink_point_;
  bool prediction_reset_ = false;
};

// MockCompositor class binds the mojo interfaces so that the ink points are
// shipped to the browser process. Uses values from the real compositor to be
// created, but a fake FrameSinkId must be used so that it hasn't already been
// registered.
class MockCompositor : public ui::Compositor {
 public:
  explicit MockCompositor(ui::Compositor* compositor)
      : ui::Compositor(viz::FrameSinkId(5, 5),
                       compositor->context_factory(),
                       compositor->task_runner(),
                       compositor->is_pixel_canvas()) {}

  void SetDelegatedInkPointRenderer(
      mojo::PendingReceiver<gfx::mojom::DelegatedInkPointRenderer> receiver)
      override {
    delegated_ink_point_renderer_ =
        std::make_unique<MockDelegatedInkPointRenderer>(std::move(receiver));
  }

  MockDelegatedInkPointRenderer* delegated_ink_point_renderer() {
    return delegated_ink_point_renderer_.get();
  }

 private:
  std::unique_ptr<MockDelegatedInkPointRenderer> delegated_ink_point_renderer_;
};

enum TestEvent { kMouseEvent, kTouchEvent };
enum HoveringState { kHovering, kNotHovering };

class DelegatedInkPointTest
    : public RenderWidgetHostInputEventRouterTest,
      public testing::WithParamInterface<std::tuple<TestEvent, HoveringState>> {
 public:
  DelegatedInkPointTest() = default;

  void SetUp() override {
    RenderWidgetHostInputEventRouterTest::SetUp();

    aura_test_helper_ = std::make_unique<aura::test::AuraTestHelper>(
        ImageTransportFactory::GetInstance()->GetContextFactory());
    aura_test_helper_->SetUp();

    compositor_ = std::make_unique<MockCompositor>(
        aura_test_helper_->GetHost()->compositor());
    view_root_->SetCompositor(compositor_.get());
  }

  void TearDown() override {
    aura_test_helper_->TearDown();
    compositor_.reset();
    RenderWidgetHostInputEventRouterTest::TearDown();
  }

  TestEvent GetEventParam() { return std::get<0>(GetParam()); }
  HoveringState GetHoverParam() { return std::get<1>(GetParam()); }

  void SetInkMetadataFlagOnRenderFrameMetadata(bool delegated_ink) {
    SetInkMetadataFlagOnSpecificHost(delegated_ink, widget_host_root_.get());
  }

  void SetInkMetadataFlagOnSpecificHost(bool delegated_ink,
                                        RenderWidgetHostImpl* widget_host) {
    cc::RenderFrameMetadata metadata;
    if (delegated_ink) {
      metadata.delegated_ink_metadata = cc::DelegatedInkBrowserMetadata(
          GetHoverParam() == HoveringState::kHovering);
    }
    widget_host->render_frame_metadata_provider()
        ->SetLastRenderFrameMetadataForTest(metadata);
  }

  void SendEvent(bool match_test_hovering_state,
                 gfx::PointF point,
                 base::TimeTicks timestamp = base::TimeTicks::Now()) {
    SendEvent(match_test_hovering_state, point, timestamp,
              /*use_enter_event*/ false, /*use_exit_event*/ false);
  }

  void SendEvent(bool match_test_hovering_state,
                 const gfx::PointF& point,
                 base::TimeTicks timestamp,
                 bool use_enter_event,
                 bool use_exit_event) {
    DCHECK(!(use_enter_event && use_exit_event));

    // Hovering creates and sends ui::MouseEvents with
    // EventType::kMouse{Moved,Entered,Exited} types, so do the same here in
    // hovering scenarios.
    if (GetEventParam() == TestEvent::kTouchEvent &&
        !Hovering(match_test_hovering_state)) {
      blink::WebInputEvent::Type event_type =
          blink::WebInputEvent::Type::kTouchMove;
      blink::WebTouchPoint::State touch_state =
          blink::WebTouchPoint::State::kStateMoved;
      if (use_enter_event) {
        event_type = blink::WebInputEvent::Type::kTouchStart;
        touch_state = blink::WebTouchPoint::State::kStatePressed;
        // Set this now so that if we are going to send a enter event anyway,
        // we don't send two.
        sent_touch_press_ = true;
      }
      if (use_exit_event) {
        event_type = blink::WebInputEvent::Type::kTouchEnd;
        touch_state = blink::WebTouchPoint::State::kStateReleased;
      }

      // Touch needs a pressed event first to properly handle future move
      // events.
      SendTouchPress(point);

      blink::WebTouchEvent touch_event(
          event_type, blink::WebInputEvent::kNoModifiers, timestamp);
      touch_event.touches_length = 1;
      touch_event.touches[0].id = kPointerId;
      touch_event.touches[0].SetPositionInWidget(point);
      touch_event.touches[0].state = touch_state;
      touch_event.unique_touch_event_id = GetTouchId();

      rwhier()->RouteTouchEvent(view_root_.get(), &touch_event,
                                ui::LatencyInfo());

      // Need to send a new press event after ending the previous touch.
      if (use_exit_event) {
        sent_touch_press_ = false;
      }
    } else {
      blink::WebInputEvent::Type event_type =
          blink::WebInputEvent::Type::kMouseMove;
      if (use_enter_event) {
        event_type = blink::WebInputEvent::Type::kMouseEnter;
      }
      if (use_exit_event) {
        event_type = blink::WebInputEvent::Type::kMouseLeave;
      }

      int modifiers = 0;
      if (!Hovering(match_test_hovering_state)) {
        modifiers = blink::WebInputEvent::kLeftButtonDown;
      }

      blink::WebMouseEvent mouse_event(event_type, modifiers, timestamp,
                                       kPointerId);
      mouse_event.SetPositionInWidget(point);

      rwhier()->RouteMouseEvent(view_root_.get(), &mouse_event,
                                ui::LatencyInfo());
    }
  }

  void SetDeviceScaleFactor(float dsf) {
    aura_test_helper_->GetTestScreen()->SetDeviceScaleFactor(dsf);

    // Normally, WebContentsImpl owns a ScreenChangeMonitor that observes
    // display::DisplayList changes like this and indirectly calls
    // UpdateScreenInfo via a callback.  Since there's no WebContentsImpl
    // in this unittest, make this call directly.
    view_root_->UpdateScreenInfo();
  }

  MockCompositor* compositor() { return compositor_.get(); }

  int32_t GetExpectedPointerId() const { return kPointerId; }

 private:
  void SendTouchPress(const gfx::PointF& requested_touch_location) {
    DCHECK(GetEventParam() == TestEvent::kTouchEvent);
    if (sent_touch_press_) {
      return;
    }

    // Location of the press event doesn't matter, so long as it doesn't exactly
    // match the location of the subsequent move event. If they match, then the
    // move event is dropped.
    gfx::PointF point(requested_touch_location.x() + 2.f,
                      requested_touch_location.y() + 2.f);

    // Send a TouchStart/End sequence.
    blink::WebTouchEvent press(
        blink::WebInputEvent::Type::kTouchStart,
        blink::WebInputEvent::kNoModifiers,
        blink::WebInputEvent::GetStaticTimeStampForTests());
    press.touches_length = 1;
    press.touches[0].id = kPointerId;
    press.touches[0].SetPositionInWidget(point);
    press.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
    press.unique_touch_event_id = GetTouchId();

    rwhier()->RouteTouchEvent(view_root_.get(), &press, ui::LatencyInfo());
    sent_touch_press_ = true;
  }

  bool Hovering(bool match_test_hovering_state) {
    return (GetHoverParam() == HoveringState::kHovering &&
            match_test_hovering_state) ||
           (GetHoverParam() == HoveringState::kNotHovering &&
            !match_test_hovering_state);
  }

  // Unique touch id is unique per event, so always increment before providing
  // a new one.
  int GetTouchId() { return ++unique_touch_id_; }

  // Pointer id to use in these tests. It must be consistent throughout a single
  // test for some of the touch variations.
  const int32_t kPointerId = 5;

  // Touch events are ignored if a press isn't sent first, so use this to track
  // if we have already sent a touch press event yet or not.
  bool sent_touch_press_ = false;

  // Most recently used unique touch id for blink::WebTouchEvents
  int unique_touch_id_ = 0;

  // Helper for creating a compositor and setting the device scale factor.
  std::unique_ptr<aura::test::AuraTestHelper> aura_test_helper_;

  // Mock compositor used for getting the delegated ink points that are
  // forwarded.
  std::unique_ptr<MockCompositor> compositor_;
};

struct DelegatedInkPointTestPassToString {
  std::string operator()(
      const testing::TestParamInfo<std::tuple<TestEvent, HoveringState>> type)
      const {
    std::string suffix;

    if (std::get<0>(type.param) == TestEvent::kMouseEvent) {
      suffix.append("Mouse");
    } else {
      suffix.append("Touch");
    }

    if (std::get<1>(type.param) == HoveringState::kHovering) {
      suffix.append("Hovering");
    } else {
      suffix.append("NotHovering");
    }

    return suffix;
  }
};

INSTANTIATE_TEST_SUITE_P(
    DelegatedInkTrails,
    DelegatedInkPointTest,
    testing::Combine(
        testing::Values(TestEvent::kMouseEvent, TestEvent::kTouchEvent),
        testing::Values(HoveringState::kHovering, HoveringState::kNotHovering)),
    DelegatedInkPointTestPassToString());

// Tests to confirm that input events are correctly forwarded to the UI
// Compositor when DelegatedInkTrails should be drawn, and stops forwarding when
// they no longer should be drawn.
TEST_P(DelegatedInkPointTest, EventForwardedToCompositor) {
  // First confirm that the flag is false by default and the point is not sent.
  SendEvent(true, gfx::PointF(15, 15));
  MockDelegatedInkPointRenderer* delegated_ink_point_renderer =
      compositor()->delegated_ink_point_renderer();

  EXPECT_FALSE(delegated_ink_point_renderer);

  // Then set it to true and confirm that the DelegatedInkPointRenderer is
  // initialized, the connection is made and the point makes it to the renderer.
  SetInkMetadataFlagOnRenderFrameMetadata(true);
  gfx::DelegatedInkPoint expected_point(
      gfx::PointF(10, 10), base::TimeTicks::Now(), GetExpectedPointerId());
  SendEvent(true, expected_point.point(), expected_point.timestamp());

  delegated_ink_point_renderer = compositor()->delegated_ink_point_renderer();
  EXPECT_TRUE(delegated_ink_point_renderer);
  delegated_ink_point_renderer->FlushForTesting();

  EXPECT_TRUE(delegated_ink_point_renderer->HasDelegatedInkPoint());
  gfx::DelegatedInkPoint actual_point =
      delegated_ink_point_renderer->GetDelegatedInkPoint();
  EXPECT_EQ(expected_point.point(), actual_point.point());
  EXPECT_EQ(expected_point.timestamp(), actual_point.timestamp());
  EXPECT_EQ(GetExpectedPointerId(), actual_point.pointer_id());

  // Then try changing the scale factor to confirm it affects the point
  // correctly.
  const float scale = 2.6f;
  SetDeviceScaleFactor(scale);
  gfx::PointF unscaled_point(15, 15);
  base::TimeTicks unscaled_time = base::TimeTicks::Now();

  SendEvent(true, unscaled_point, unscaled_time);
  delegated_ink_point_renderer->FlushForTesting();

  unscaled_point.Scale(scale);
  expected_point = gfx::DelegatedInkPoint(unscaled_point, unscaled_time,
                                          GetExpectedPointerId());

  EXPECT_TRUE(delegated_ink_point_renderer->HasDelegatedInkPoint());
  actual_point = delegated_ink_point_renderer->GetDelegatedInkPoint();
  EXPECT_EQ(expected_point.point(), actual_point.point());
  EXPECT_EQ(expected_point.timestamp(), actual_point.timestamp());
  EXPECT_EQ(GetExpectedPointerId(), actual_point.pointer_id());

  // Confirm that prediction is reset when the API is no longer being used and
  // |delegated_ink_metadata| is not set.
  SetInkMetadataFlagOnRenderFrameMetadata(false);

  SendEvent(true, gfx::PointF(25, 25));
  delegated_ink_point_renderer->FlushForTesting();

  EXPECT_FALSE(delegated_ink_point_renderer->HasDelegatedInkPoint());
  EXPECT_TRUE(delegated_ink_point_renderer->GetPredictionState());

  // Finally, confirm that nothing is sent after the prediction has been reset
  // when the delegated ink flag on the render frame metadata is false.
  SendEvent(true, gfx::PointF(46, 46));
  delegated_ink_point_renderer->FlushForTesting();

  EXPECT_FALSE(delegated_ink_point_renderer->HasDelegatedInkPoint());
  EXPECT_FALSE(delegated_ink_point_renderer->GetPredictionState());
}

// Confirm that the interface is rebound if the receiver disconnects.
TEST_P(DelegatedInkPointTest, MojoInterfaceReboundOnDisconnect) {
  // First make sure the connection exists.
  SetInkMetadataFlagOnRenderFrameMetadata(true);
  SendEvent(true, gfx::PointF(15, 15));

  MockDelegatedInkPointRenderer* delegated_ink_point_renderer =
      compositor()->delegated_ink_point_renderer();

  EXPECT_TRUE(delegated_ink_point_renderer);
  EXPECT_TRUE(delegated_ink_point_renderer->ReceiverIsBound());

  // Reset the receiver and flush the remote to confirm it is no longer bound.
  delegated_ink_point_renderer->ResetReceiver();
  FlushInkRenderer();

  EXPECT_FALSE(delegated_ink_point_renderer->ReceiverIsBound());

  // Confirm that it now gets reconnected correctly.
  SendEvent(true, gfx::PointF(25, 25));

  delegated_ink_point_renderer = compositor()->delegated_ink_point_renderer();

  EXPECT_TRUE(delegated_ink_point_renderer);
  EXPECT_TRUE(delegated_ink_point_renderer->ReceiverIsBound());
}

// Test to confirm that forwarding points to viz will stop and prediction is
// reset if the state of hovering differs between what is expected and the
// received points.
TEST_P(DelegatedInkPointTest, StopForwardingOnHoverStateChange) {
  // First send a point and make sure it makes it to the renderer.
  SetInkMetadataFlagOnRenderFrameMetadata(true);
  SendEvent(true, gfx::PointF(15, 15));

  MockDelegatedInkPointRenderer* delegated_ink_point_renderer =
      compositor()->delegated_ink_point_renderer();
  EXPECT_TRUE(delegated_ink_point_renderer);
  delegated_ink_point_renderer->FlushForTesting();

  EXPECT_TRUE(delegated_ink_point_renderer->HasDelegatedInkPoint());
  delegated_ink_point_renderer->ClearDelegatedInkPoint();

  // Now send a point that doesn't match the state of hovering on the metadata
  // to confirm that it isn't sent and ResetPrediction is called.
  SendEvent(false, gfx::PointF(20, 20));
  delegated_ink_point_renderer->FlushForTesting();

  EXPECT_FALSE(delegated_ink_point_renderer->HasDelegatedInkPoint());
  EXPECT_TRUE(delegated_ink_point_renderer->GetPredictionState());

  // Send another that doesn't match to confirm the end trail point is only sent
  // once.
  SendEvent(false, gfx::PointF(25, 25));
  delegated_ink_point_renderer->FlushForTesting();
  EXPECT_FALSE(delegated_ink_point_renderer->HasDelegatedInkPoint());

  // Send one that does match again to confirm that points will start sending
  // again if the hovering state starts matching again.
  SendEvent(true, gfx::PointF(30, 30));
  delegated_ink_point_renderer->FlushForTesting();

  EXPECT_TRUE(delegated_ink_point_renderer->HasDelegatedInkPoint());
  EXPECT_FALSE(delegated_ink_point_renderer->GetPredictionState());
}

// Confirm that only move events are forwarded, not enter/exit or equivalent
// events.
TEST_P(DelegatedInkPointTest, IgnoreEnterAndExitEvents) {
  // First set everything up and try forwarding a point, confirming that it is
  // sent as expected.
  SetInkMetadataFlagOnRenderFrameMetadata(true);
  gfx::DelegatedInkPoint expected_point(
      gfx::PointF(10, 10), base::TimeTicks::Now(), GetExpectedPointerId());
  SendEvent(true, expected_point.point(), expected_point.timestamp());

  MockDelegatedInkPointRenderer* delegated_ink_point_renderer =
      compositor()->delegated_ink_point_renderer();
  EXPECT_TRUE(delegated_ink_point_renderer);
  delegated_ink_point_renderer->FlushForTesting();

  EXPECT_TRUE(delegated_ink_point_renderer->HasDelegatedInkPoint());
  gfx::DelegatedInkPoint actual_point =
      delegated_ink_point_renderer->GetDelegatedInkPoint();
  EXPECT_EQ(expected_point.point(), actual_point.point());
  EXPECT_EQ(expected_point.timestamp(), actual_point.timestamp());
  EXPECT_EQ(GetExpectedPointerId(), actual_point.pointer_id());

  // Now try with an exit event.
  SendEvent(true, gfx::PointF(42, 19), base::TimeTicks::Now(),
            /*use_enter_event=*/false, /*use_exit_event=*/true);
  delegated_ink_point_renderer->FlushForTesting();
  EXPECT_FALSE(delegated_ink_point_renderer->HasDelegatedInkPoint());

  // Try sending an enter event and confirm it is not forwarded.
  SendEvent(true, gfx::PointF(12, 12), base::TimeTicks::Now(),
            /*use_enter_event=*/true, /*use_exit_event=*/false);
  delegated_ink_point_renderer->FlushForTesting();
  EXPECT_FALSE(delegated_ink_point_renderer->HasDelegatedInkPoint());

  // Finally, confirm that sending move events will work again without issue.
  expected_point = gfx::DelegatedInkPoint(
      gfx::PointF(20, 21), base::TimeTicks::Now(), GetExpectedPointerId());
  SendEvent(true, expected_point.point(), expected_point.timestamp());

  delegated_ink_point_renderer->FlushForTesting();

  EXPECT_TRUE(delegated_ink_point_renderer->HasDelegatedInkPoint());
  actual_point = delegated_ink_point_renderer->GetDelegatedInkPoint();
  EXPECT_EQ(expected_point.point(), actual_point.point());
  EXPECT_EQ(expected_point.timestamp(), actual_point.timestamp());
  EXPECT_EQ(GetExpectedPointerId(), actual_point.pointer_id());
}

// This test confirms that points can be forwarded when using delegated ink in
// a child frame, such as an OOPIF.
TEST_P(DelegatedInkPointTest, ForwardPointsToChildFrame) {
  // Make the child frame, set the delegated ink flag on it, give it a
  // compositor, and set it as the hit test result so that the input router
  // sends points to it.
  ChildViewState child = MakeChildView(view_root_.get());
  SetInkMetadataFlagOnSpecificHost(true, child.widget_host.get());
  child.view->SetCompositor(compositor());
  view_root_->SetHittestResult(child.view.get(), false);

  // Send a point and confirm that it is forwarded, meaning that it correctly
  // checked the metadata flag on the child frame's widget.
  gfx::DelegatedInkPoint expected_point(
      gfx::PointF(10, 10), base::TimeTicks::Now(), GetExpectedPointerId());
  SendEvent(true, expected_point.point(), expected_point.timestamp(), false,
            false);

  MockDelegatedInkPointRenderer* delegated_ink_point_renderer =
      compositor()->delegated_ink_point_renderer();
  EXPECT_TRUE(delegated_ink_point_renderer);
  delegated_ink_point_renderer->FlushForTesting();

  EXPECT_TRUE(delegated_ink_point_renderer->HasDelegatedInkPoint());
  gfx::DelegatedInkPoint actual_point =
      delegated_ink_point_renderer->GetDelegatedInkPoint();
  EXPECT_EQ(expected_point.point(), actual_point.point());
  EXPECT_EQ(expected_point.timestamp(), actual_point.timestamp());
  EXPECT_EQ(GetExpectedPointerId(), actual_point.pointer_id());

  // Reset's the hit test result on the root so that we don't crash on
  // destruction.
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  view_root_->GetCursorManager()->ViewBeingDestroyed(child.view.get());
}

// This test reproduces the bug where autoscroll coordinate transformation is
// bypassed, leading to incorrect coordinates being sent to the target view.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AutoscrollCoordinateTransformation) {
  ChildViewState child = MakeChildView(view_root_.get());
  // Set an offset for the child view.
  view_root_->SetOffset(gfx::Vector2dF(10, 10));

  // 1. Simulate middle click mouse event on child view.
  // This should populate middle_click_result_ in the targeter.
  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  middle_down_event.SetPositionInWidget(50, 50);

  // Set up hit testing to return the child view.
  view_root_->SetHittestResult(child.view.get(), false);

  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());

  // 2. Set autoscroll in progress to true.
  rwhier()->SetAutoScrollInProgress(child.view.get(), true);

  // 3. Send a left click mouse event at a different coordinate in the root
  // view.
  blink::WebMouseEvent left_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  left_down_event.button = blink::WebPointerProperties::Button::kLeft;
  // Use a coordinate that is clearly different from the middle click.
  left_down_event.SetPositionInWidget(100, 100);

  rwhier()->RouteMouseEvent(view_root_.get(), &left_down_event,
                            ui::LatencyInfo());

  // Verify that the event was routed to the child view.
  EXPECT_EQ(child.view.get(), last_mouse_down_target());

  // Verify the coordinates.
  // With the fix, they should be transformed to (90, 90).
  // Without the fix, they will be (100, 100).
  EXPECT_EQ(gfx::PointF(90, 90),
            rwhier()->mouse_down_post_transformed_coordinate_for_testing());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// POC for the autoscroll transform-failure fallback.
//
// When `is_autoscroll_in_progress_` is true, RenderWidgetTargeter reuses the
// cached `middle_click_result_` (which may be a cross-origin OOPIF) and tries
// to transform the incoming root-view coordinate into the target's local
// space. If that transform fails — which a compromised embedding renderer can
// force by submitting a CompositorFrame whose HitTestRegionList omits the
// child's FrameSinkId — the code falls back to the *untransformed* root
// coordinate but still dispatches to the cached cross-origin target:
//
//   } else {
//     result.target_location = request_target_location;  // root coords!
//   }
//
// Every sibling call site in the input router *drops* the event when this
// transform fails. This test demonstrates that the autoscroll path instead
// delivers root-space coordinates to the child view.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AutoscrollTransformFailureDispatchesRootCoordsToChild) {
  ChildViewState child = MakeChildView(view_root_.get());

  // Child OOPIF is embedded at root offset (200,150).
  constexpr gfx::Vector2dF kChildOffset(200, 150);
  view_root_->SetOffset(kChildOffset);

  // 1. User middle-clicks inside the child at root (350,250) =
  //    child-local (150,100). This caches middle_click_result_.view = child.
  constexpr gfx::PointF kRootClick(350, 250);
  blink::WebMouseEvent middle_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down.button = blink::WebPointerProperties::Button::kMiddle;
  middle_down.SetPositionInWidget(kRootClick.x(), kRootClick.y());
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down, ui::LatencyInfo());

  // Send Middle MouseUp to clear last_mouse_down_target_
  blink::WebMouseEvent middle_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_up.button = blink::WebPointerProperties::Button::kMiddle;
  middle_up.SetPositionInWidget(kRootClick.x(), kRootClick.y());
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_up, ui::LatencyInfo());
  ASSERT_EQ(nullptr, last_mouse_down_target());

  // 2. Child's renderer sends FrameWidgetHost::AutoscrollStart →
  //    SetIsAutoScrollInProgress(child, true) succeeds because
  //    child == middle_click_result_.view.
  rwhier()->SetAutoScrollInProgress(child.view.get(), true);
  ASSERT_TRUE(rwhier()
                  ->GetRenderWidgetTargeterForTests()
                  ->is_auto_scroll_in_progress());

  // 3. The compromised parent renderer now submits a CompositorFrame whose
  //    HitTestRegionList omits the child's FrameSinkId. The aggregated
  //    hit-test data no longer contains the child, so
  //    HitTestQuery::TransformLocationForTarget() (and therefore
  //    TransformPointToCoordSpaceForView(root → child)) returns false.
  //    The child's RenderWidgetHostViewChildFrame is *not* destroyed, so
  //    ViewWillBeDestroyed does not clear middle_click_result_.
  view_root_->SetTransformShouldFail(true);

  // 4. User left-clicks at root (350,250). RenderWidgetTargeter takes the
  //    autoscroll branch, the transform fails.
  //    - Vulnerable: falls back to root coords and dispatches to child.
  //    - Fixed: drops the event.
  blink::WebMouseEvent left_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  left_down.button = blink::WebPointerProperties::Button::kLeft;
  left_down.SetPositionInWidget(kRootClick.x(), kRootClick.y());
  rwhier()->RouteMouseEvent(view_root_.get(), &left_down, ui::LatencyInfo());

  // With the fix, the event is dropped, so the child should NOT receive the
  // event. Since we cleared last_mouse_down_target_ with middle_up, it should
  // remain nullptr. Vulnerable implementation will route to child, setting
  // last_mouse_down_target_ to child.
  EXPECT_EQ(nullptr, last_mouse_down_target())
      << "VULNERABLE: event routed to child OOPIF after transform failure";

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// This test verifies that autoscroll can only be started by the view that
// received the middle click.
TEST_F(RenderWidgetHostInputEventRouterTest, AutoscrollValidation) {
  ChildViewState child = MakeChildView(view_root_.get());
  ChildViewState other_child = MakeChildView(view_root_.get());

  // 1. Middle click on child.
  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());

  // 2. Try to start autoscroll from other_child. Should be rejected.
  rwhier()->SetAutoScrollInProgress(other_child.view.get(), true);
  EXPECT_FALSE(rwhier()
                   ->GetRenderWidgetTargeterForTests()
                   ->is_auto_scroll_in_progress());

  // 3. Start autoscroll from child. Should be accepted.
  rwhier()->SetAutoScrollInProgress(child.view.get(), true);
  EXPECT_TRUE(rwhier()
                  ->GetRenderWidgetTargeterForTests()
                  ->is_auto_scroll_in_progress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(other_child.view.get());
}

namespace {

// Records the gesture events that are sent to a widget.
class GestureEventRecorder : public RenderWidgetHost::InputEventObserver {
 public:
  explicit GestureEventRecorder(RenderWidgetHostImpl* host) : host_(host) {
    host_->AddInputEventObserver(this);
  }
  ~GestureEventRecorder() override { host_->RemoveInputEventObserver(this); }

  void OnInputEvent(const RenderWidgetHost& host,
                    const blink::WebInputEvent& event,
                    InputEventSource source) override {
    if (blink::WebInputEvent::IsGestureEventType(event.GetType())) {
      events_.push_back(static_cast<const blink::WebGestureEvent&>(event));
    }
  }

  const std::vector<blink::WebGestureEvent>& events() const { return events_; }

 private:
  const raw_ptr<RenderWidgetHostImpl> host_;
  std::vector<blink::WebGestureEvent> events_;
};

}  // namespace

// A child frame can only start autoscroll after the browser targeted a middle
// click to it. A registered, visible root view can also start it without one,
// which tests that inject their input in the renderer rely on.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AutoscrollWithoutMiddleClickIsRejectedForChildFrame) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get())
      ->AutoscrollStart(gfx::PointF(10, 10));
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  // A child frame's view that is not attached to an embedder has no parent
  // either. It is still a child frame.
  ChildViewState detached_child = MakeChildView(view_root_.get());
  detached_child.frame_connector.reset();
  static_cast<blink::mojom::FrameWidgetHost*>(detached_child.widget_host.get())
      ->AutoscrollStart(gfx::PointF(10, 10));
  EXPECT_FALSE(detached_child.widget_host->IsAutoscrollInProgress());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  static_cast<blink::mojom::FrameWidgetHost*>(widget_host_root_.get())
      ->AutoscrollStart(gfx::PointF(10, 10));
  EXPECT_TRUE(widget_host_root_->IsAutoscrollInProgress());
  widget_host_root_->AutoscrollEnd();

  // An unregistered root view (e.g., speculative or prerendered) cannot use
  // the no-middle-click fallback.
  rwhier()->RemoveFrameSinkIdOwner(view_root_->GetFrameSinkId());
  static_cast<blink::mojom::FrameWidgetHost*>(widget_host_root_.get())
      ->AutoscrollStart(gfx::PointF(10, 10));
  EXPECT_FALSE(widget_host_root_->IsAutoscrollInProgress());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  // A hidden root view (e.g., BFCached) cannot start autoscroll even if it is
  // still registered as a frame sink owner.
  rwhier()->AddFrameSinkIdOwner(view_root_->GetFrameSinkId(), view_root_.get());
  widget_host_root_->WasHidden();
  static_cast<blink::mojom::FrameWidgetHost*>(widget_host_root_.get())
      ->AutoscrollStart(gfx::PointF(10, 10));
  EXPECT_FALSE(widget_host_root_->IsAutoscrollInProgress());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(detached_child.view.get());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// A view without a parent can start autoscroll without a targeted middle
// click. There is then no view to send every event to, so events keep being
// hit tested.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AutoscrollWithoutMiddleClickKeepsHitTesting) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  static_cast<blink::mojom::FrameWidgetHost*>(widget_host_root_.get())
      ->AutoscrollStart(gfx::PointF(10, 10));
  ASSERT_TRUE(widget_host_root_->IsAutoscrollInProgress());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  blink::WebMouseEvent left_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  left_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &left_down_event,
                            ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), last_mouse_down_target());

  widget_host_root_->AutoscrollEnd();
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// While middle click autoscroll is in progress, every event is sent to the
// autoscrolling view. The browser ends the autoscroll at the next mouse press
// without waiting for the renderer to end it.
TEST_F(RenderWidgetHostInputEventRouterTest, AutoscrollEndsOnNextMouseDown) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get())
      ->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());
  ASSERT_TRUE(child.widget_host->IsAutoscrollInProgress());

  // The next press is over the root view. It still goes to the autoscrolling
  // view, and it ends the autoscroll in the targeter and in the widget.
  blink::WebMouseEvent left_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  left_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &left_down_event,
                            ui::LatencyInfo());
  EXPECT_EQ(child.view.get(), last_mouse_down_target());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  // The press after that is hit tested.
  rwhier()->RouteMouseEvent(view_root_.get(), &left_down_event,
                            ui::LatencyInfo());
  EXPECT_EQ(view_root_.get(), last_mouse_down_target());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// The press that ends an autoscroll is dispatched before the widget is told
// that its autoscroll ended. The renderer is told to leave autoscroll at the
// same time as the widget, and it has to get the press before that.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AutoscrollIsCancelledAfterMouseDownIsDispatched) {
  ChildViewState child = MakeChildView(view_root_.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get())
      ->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(child.widget_host->IsAutoscrollInProgress());

  class MouseDownObserver : public RenderWidgetHost::InputEventObserver {
   public:
    explicit MouseDownObserver(RenderWidgetHostImpl* host) : host_(host) {}
    void OnInputEvent(const RenderWidgetHost& host,
                      const blink::WebInputEvent& event,
                      InputEventSource source) override {
      if (event.GetType() == blink::WebInputEvent::Type::kMouseDown) {
        autoscroll_in_progress_at_mouse_down_ = host_->IsAutoscrollInProgress();
      }
    }
    const raw_ptr<RenderWidgetHostImpl> host_;
    std::optional<bool> autoscroll_in_progress_at_mouse_down_;
  } observer(child.widget_host.get());
  child.widget_host->AddInputEventObserver(&observer);

  blink::WebMouseEvent left_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  left_down_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &left_down_event,
                            ui::LatencyInfo());
  child.widget_host->RemoveInputEventObserver(&observer);

  EXPECT_EQ(true, observer.autoscroll_in_progress_at_mouse_down_);
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// An event that is routed while the press that ends an autoscroll is being
// dispatched does not tell the widget that its autoscroll ended. Only the
// press does, after its own dispatch.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AutoscrollIsNotCancelledByEventRoutedDuringMouseDownDispatch) {
  ChildViewState child = MakeChildView(view_root_.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get())
      ->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(child.widget_host->IsAutoscrollInProgress());

  // Routes a mouse move from inside the dispatch of the first mouse press.
  class ReentrantObserver : public RenderWidgetHost::InputEventObserver {
   public:
    ReentrantObserver(RenderWidgetHostImpl* host,
                      base::RepeatingClosure route_event)
        : host_(host), route_event_(std::move(route_event)) {}
    void OnInputEvent(const RenderWidgetHost& host,
                      const blink::WebInputEvent& event,
                      InputEventSource source) override {
      if (event.GetType() != blink::WebInputEvent::Type::kMouseDown ||
          autoscroll_in_progress_after_reentry_) {
        return;
      }
      route_event_.Run();
      autoscroll_in_progress_after_reentry_ = host_->IsAutoscrollInProgress();
    }
    const raw_ptr<RenderWidgetHostImpl> host_;
    base::RepeatingClosure route_event_;
    std::optional<bool> autoscroll_in_progress_after_reentry_;
  } observer(child.widget_host.get(), base::BindLambdaForTesting([&]() {
               blink::WebMouseEvent move_event(
                   blink::WebInputEvent::Type::kMouseMove,
                   blink::WebInputEvent::kNoModifiers,
                   blink::WebInputEvent::GetStaticTimeStampForTests());
               rwhier()->RouteMouseEvent(view_root_.get(), &move_event,
                                         ui::LatencyInfo());
             }));
  child.widget_host->AddInputEventObserver(&observer);

  blink::WebMouseEvent left_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  left_down_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &left_down_event,
                            ui::LatencyInfo());
  child.widget_host->RemoveInputEventObserver(&observer);

  EXPECT_EQ(true, observer.autoscroll_in_progress_after_reentry_);
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// The press that ends an autoscroll goes to the autoscrolling view. When it is
// a middle click, it does not let that view start another autoscroll.
TEST_F(RenderWidgetHostInputEventRouterTest,
       MouseDownThatEndsAutoscrollDoesNotAllowAnother) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  ASSERT_FALSE(targeter->is_auto_scroll_in_progress());

  frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// A middle click lets the view that it was targeted to start autoscroll, but
// only until the next mouse press.
TEST_F(RenderWidgetHostInputEventRouterTest,
       MiddleClickAllowsAutoscrollUntilNextMouseDown) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());

  blink::WebMouseEvent left_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  left_down_event.button = blink::WebPointerProperties::Button::kLeft;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &left_down_event,
                            ui::LatencyInfo());
  ASSERT_EQ(view_root_.get(), last_mouse_down_target());

  static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get())
      ->AutoscrollStart(gfx::PointF());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Only the view that an autoscroll belongs to can end it.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AutoscrollEndFromAnotherViewIsIgnored) {
  ChildViewState child = MakeChildView(view_root_.get());
  ChildViewState other_child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get())
      ->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  rwhier()->SetAutoScrollInProgress(other_child.view.get(), false);
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());

  child.widget_host->AutoscrollEnd();
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(other_child.view.get());
}

// When the browser ends an autoscroll at a mouse press, the renderer reports
// the end of that autoscroll later. If a new middle click was targeted to the
// same view in between, the late report must not stop that view from starting
// the next autoscroll.
TEST_F(RenderWidgetHostInputEventRouterTest,
       LateAutoscrollEndDoesNotClearNewerMiddleClick) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  // This press ends the autoscroll in the browser.
  blink::WebMouseEvent left_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  left_down_event.button = blink::WebPointerProperties::Button::kLeft;
  rwhier()->RouteMouseEvent(view_root_.get(), &left_down_event,
                            ui::LatencyInfo());
  ASSERT_FALSE(targeter->is_auto_scroll_in_progress());

  // A new middle click, then the renderer's report for the first autoscroll.
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollEnd();

  frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());
  EXPECT_TRUE(child.widget_host->IsAutoscrollInProgress());

  child.widget_host->AutoscrollEnd();
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Autoscroll uses the browser-targeted middle-click location when available,
// clamps renderer-supplied positions in the no-middle-click fallback, and
// clamps finite fling velocities to prevent downstream float overflow.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AutoscrollStartPositionIsClampedToView) {
#if BUILDFLAG(IS_WIN)
  display::win::test::ScopedScreenWin scoped_screen_win;
#elif BUILDFLAG(IS_CHROMEOS)
  display::test::TestScreen test_screen{/*create_display=*/true,
                                        /*register_screen=*/true};
#endif

  view_root_->SetBounds(gfx::Rect(0, 0, 200, 100));
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(widget_host_root_.get());

  // A position that is not finite does not start an autoscroll.
  frame_widget_host->AutoscrollStart(
      gfx::PointF(std::numeric_limits<float>::quiet_NaN(), 10));
  EXPECT_FALSE(widget_host_root_->IsAutoscrollInProgress());

  // Without a browser-targeted middle click, the root view fallback clamps the
  // renderer-supplied start position to the view bounds.
  GestureEventRecorder recorder(widget_host_root_.get());
  frame_widget_host->AutoscrollStart(gfx::PointF(1000, -50));
  ASSERT_TRUE(widget_host_root_->IsAutoscrollInProgress());

  // A velocity that is not finite is ignored.
  frame_widget_host->AutoscrollFling(
      gfx::Vector2dF(0, std::numeric_limits<float>::infinity()));
  EXPECT_TRUE(recorder.events().empty());

  // Extreme finite velocities are clamped so downstream fling math cannot
  // overflow to Infinity or NaN.
  frame_widget_host->AutoscrollFling(gfx::Vector2dF(1e37f, -1e37f));
  ASSERT_FALSE(recorder.events().empty());
  for (const blink::WebGestureEvent& event : recorder.events()) {
    EXPECT_EQ(gfx::PointF(199, 0), event.PositionInWidget());
    if (event.GetType() == blink::WebInputEvent::Type::kGestureScrollBegin) {
      EXPECT_EQ(1e4f, event.data.scroll_begin.delta_x_hint);
      EXPECT_EQ(-1e4f, event.data.scroll_begin.delta_y_hint);
    } else if (event.GetType() ==
               blink::WebInputEvent::Type::kGestureFlingStart) {
      EXPECT_EQ(1e4f, event.data.fling_start.velocity_x);
      EXPECT_EQ(-1e4f, event.data.fling_start.velocity_y);
    }
  }
  widget_host_root_->AutoscrollEnd();

  // For a child frame with a browser-targeted middle click, the browser uses
  // the targeted middle-click location rather than the renderer's position.
  ChildViewState child = MakeChildView(view_root_.get());
  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  middle_down_event.SetPositionInWidget(25, 30);
  view_root_->SetHittestResult(child.view.get(), false, gfx::PointF(25, 30));
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());

  GestureEventRecorder child_recorder(child.widget_host.get());
  auto* child_frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());
  child_frame_widget_host->AutoscrollStart(gfx::PointF(1000, -50));
  ASSERT_TRUE(child.widget_host->IsAutoscrollInProgress());
  child_frame_widget_host->AutoscrollFling(gfx::Vector2dF(0, 1));
  ASSERT_FALSE(child_recorder.events().empty());
  for (const blink::WebGestureEvent& event : child_recorder.events()) {
    EXPECT_EQ(gfx::PointF(25, 30), event.PositionInWidget());
  }

  child.widget_host->AutoscrollEnd();
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Non-mouse input (mouse wheel, touch) ends an active autoscroll, clears any
// armed middle-click target, and is hit-tested normally rather than being
// routed to the autoscrolling view.
TEST_F(RenderWidgetHostInputEventRouterTest,
       WheelAndTouchEndAutoscrollAndHitTestNormally) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;

  // Mouse wheel ends active autoscroll and routes to the hit-tested view.
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());
  ASSERT_TRUE(child.widget_host->IsAutoscrollInProgress());

  blink::WebMouseWheelEvent wheel_event(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  wheel_event.delta_y = -10.0f;
  wheel_event.phase = blink::WebMouseWheelEvent::kPhaseBegan;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseWheelEvent(view_root_.get(), &wheel_event,
                                 ui::LatencyInfo());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());
  EXPECT_EQ(view_root_.get(), wheel_target());

  // TouchStart ends active autoscroll and routes to the hit-tested view.
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  blink::WebTouchEvent touch_start_event(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_start_event.touches_length = 1;
  touch_start_event.touches[0].state =
      blink::WebTouchPoint::State::kStatePressed;
  touch_start_event.unique_touch_event_id = 1;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_start_event,
                            ui::LatencyInfo());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());
  EXPECT_EQ(view_root_.get(), touch_target());

  // Non-mouse input also clears an armed middle-click before AutoscrollStart.
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseWheelEvent(view_root_.get(), &wheel_event,
                                 ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// A key press ends an active autoscroll and clears the cached middle click.
TEST_F(RenderWidgetHostInputEventRouterTest,
       KeyDownEndsAutoscrollAndClearsMiddleClick) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());
  ASSERT_TRUE(child.widget_host->IsAutoscrollInProgress());

  process_host_root_->Init();
  input::NativeWebKeyboardEvent key_down(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  widget_host_root_->ForwardKeyboardEvent(key_down);
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  // The cached middle click was cleared, so the child cannot restart.
  frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Hiding the autoscrolling view or losing page focus ends autoscroll, while
// hiding an unrelated child view does not.
TEST_F(RenderWidgetHostInputEventRouterTest, WasHiddenAndBlurEndAutoscroll) {
  ChildViewState child = MakeChildView(view_root_.get());
  ChildViewState other_child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;

  auto bind_widget = [](RenderWidgetHostImpl* host) {
    mojo::AssociatedRemote<blink::mojom::WidgetHost> widget_host;
    mojo::AssociatedRemote<blink::mojom::Widget> widget;
    auto widget_receiver = widget.BindNewEndpointAndPassDedicatedReceiver();
    host->BindWidgetInterfaces(
        widget_host.BindNewEndpointAndPassDedicatedReceiver(), widget.Unbind());
  };
  bind_widget(child.widget_host.get());
  bind_widget(other_child.widget_host.get());

  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  // Hiding an unrelated child does not cancel `child`'s autoscroll.
  other_child.widget_host->WasHidden();
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());
  EXPECT_TRUE(child.widget_host->IsAutoscrollInProgress());

  // Hiding the autoscrolling child ends its autoscroll.
  child.widget_host->WasHidden();
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  // Losing page focus via Blur() ends autoscroll and clears the cached middle
  // click.
  child.widget_host->WasShown(/*record_tab_switch_time_request=*/std::nullopt);
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  widget_host_root_->Blur();
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(other_child.view.get());
}

// If an async hit test for a middle click times out while an autoscroll is
// waiting on it, the pending autoscroll and pending targeting flag are cleared.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AsyncMiddleClickTimeoutCancelsPendingAutoscroll) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  targeter->set_async_hit_test_timeout_delay_for_testing(base::Milliseconds(5));
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  MockInputTargetClient::FrameSinkIdAtCallback saved_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        saved_callback = std::move(callback);
      });

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  ASSERT_TRUE(targeter->is_request_in_flight_for_testing());

  frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !saved_callback.is_null(); }));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));

  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());
  EXPECT_EQ(std::nullopt,
            rwhier()->GetMiddleClickTargetLocation(view_root_.get()));
  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kFailed,
            rwhier()->SetAutoScrollInProgress(child.view.get(), true));

  // Verify `middle_click_targeting_pending_` was cleared so a subsequent valid
  // middle click allows `child` to autoscroll.
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());
  EXPECT_TRUE(child.widget_host->IsAutoscrollInProgress());
  child.widget_host->AutoscrollEnd();

  if (saved_callback) {
    std::move(saved_callback).Run(viz::FrameSinkId(), gfx::PointF());
  }
  input_target_client_root_.reset();
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// If the InputTargetClient disconnects during an async middle-click hit test,
// the pending autoscroll and pending targeting flag are cleared.
TEST_F(RenderWidgetHostInputEventRouterTest,
       AsyncMiddleClickDisconnectCancelsPendingAutoscroll) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  ASSERT_TRUE(targeter->is_request_in_flight_for_testing());

  frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  input_target_client_root_.reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));

  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());
  EXPECT_EQ(std::nullopt,
            rwhier()->GetMiddleClickTargetLocation(view_root_.get()));
  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kFailed,
            rwhier()->SetAutoScrollInProgress(child.view.get(), true));

  // Verify `middle_click_targeting_pending_` was cleared so a subsequent valid
  // middle click allows `child` to autoscroll.
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());
  EXPECT_TRUE(child.widget_host->IsAutoscrollInProgress());
  child.widget_host->AutoscrollEnd();

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// If StopAutoscroll() runs (e.g. on blur/hide/keydown) while an async middle-
// click hit test is in flight, the reply must not re-arm the middle-click
// target or allow the child to start autoscroll.
TEST_F(RenderWidgetHostInputEventRouterTest,
       StopAutoscrollInvalidatesInFlightAsyncMiddleClick) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();

  MockInputTargetClient::FrameSinkIdAtCallback saved_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        saved_callback = std::move(callback);
      });

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !saved_callback.is_null(); }));

  // Blurring the page invalidates the in-flight async middle click.
  widget_host_root_->Blur();
  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kFailed,
            rwhier()->SetAutoScrollInProgress(child.view.get(), true));

  // Replying to the invalidated hit test must not re-arm middle_click_result_.
  std::move(saved_callback).Run(child.view->GetFrameSinkId(), gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));

  EXPECT_EQ(input::RenderWidgetTargeter::AutoscrollStatus::kFailed,
            rwhier()->SetAutoScrollInProgress(child.view.get(), true));
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

namespace {

class WheelEndCounter : public RenderWidgetHost::InputEventObserver {
 public:
  // `host` must be non-null and outlive this counter.
  explicit WheelEndCounter(RenderWidgetHostImpl* host)
      : host_(CHECK_DEREF(host)) {
    host_->AddInputEventObserver(this);
  }
  ~WheelEndCounter() override { host_->RemoveInputEventObserver(this); }

  void OnInputEvent(const RenderWidgetHost& widget,
                    const blink::WebInputEvent& event,
                    InputEventSource source) override {
    if (input::RenderWidgetTargeter::IsWheelScrollEndEvent(event)) {
      ++count_;
    }
  }

  int count() const { return count_; }

 private:
  const raw_ref<RenderWidgetHostImpl> host_;
  int count_ = 0;
};

}  // namespace

// When a wheel scroll sequence has a pending wheel-end timer, starting
// autoscroll flushes the synthetic wheel-end to the latched wheel target
// before locking routing, and does not cancel the autoscroll.
TEST_F(RenderWidgetHostInputEventRouterTest,
       WheelEndOnAutoscrollStartRoutesToWheelTargetAndKeepsAutoscroll) {
  ChildViewState child = MakeChildView(view_root_.get());
  child.process_host->Init();
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  MouseWheelPhaseHandler* phase_handler =
      view_root_->EnableMouseWheelPhaseHandler();
  auto* root_frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(widget_host_root_.get());

  // Latch wheel scrolling to `child.view` with a pending wheel-end timer on
  // the root view's MouseWheelPhaseHandler.
  blink::WebMouseWheelEvent wheel_event(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  wheel_event.delta_y = -10.0f;
  wheel_event.dispatch_type =
      blink::WebInputEvent::DispatchType::kEventNonBlocking;
  phase_handler->AddPhaseIfNeededAndScheduleEndEvent(
      wheel_event, /*should_route_event=*/true, /*is_fling_capable=*/true);
  ASSERT_TRUE(phase_handler->HasPendingWheelEndEvent());

  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseWheelEvent(view_root_.get(), &wheel_event,
                                 ui::LatencyInfo());
  ASSERT_EQ(child.view.get(), wheel_target());

  WheelEndCounter root_wheel_ends(widget_host_root_.get());
  WheelEndCounter child_wheel_ends(child.widget_host.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());

  root_frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_FALSE(phase_handler->HasPendingWheelEndEvent());
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());
  EXPECT_TRUE(widget_host_root_->IsAutoscrollInProgress());
  EXPECT_EQ(nullptr, wheel_target());
  EXPECT_EQ(0, root_wheel_ends.count());
  EXPECT_EQ(1, child_wheel_ends.count());

  widget_host_root_->AutoscrollEnd();
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Same as above on the deferred path (async middle-click hit test resolving to
// the root view).
TEST_F(RenderWidgetHostInputEventRouterTest,
       WheelEndOnDeferredAutoscrollStartRoutesToWheelTarget) {
  ChildViewState child = MakeChildView(view_root_.get());
  child.process_host->Init();
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  MouseWheelPhaseHandler* phase_handler =
      view_root_->EnableMouseWheelPhaseHandler();
  auto* root_frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(widget_host_root_.get());

  blink::WebMouseWheelEvent wheel_event(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  wheel_event.delta_y = -10.0f;
  wheel_event.dispatch_type =
      blink::WebInputEvent::DispatchType::kEventNonBlocking;
  phase_handler->AddPhaseIfNeededAndScheduleEndEvent(
      wheel_event, /*should_route_event=*/true, /*is_fling_capable=*/true);
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseWheelEvent(view_root_.get(), &wheel_event,
                                 ui::LatencyInfo());
  ASSERT_EQ(child.view.get(), wheel_target());

  WheelEndCounter root_wheel_ends(widget_host_root_.get());
  WheelEndCounter child_wheel_ends(child.widget_host.get());

  MockInputTargetClient::FrameSinkIdAtCallback saved_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        saved_callback = std::move(callback);
      });

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(view_root_.get(), /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !saved_callback.is_null(); }));

  // Deferred AutoscrollStart does not flush the pending wheel-end until target
  // resolution succeeds.
  root_frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_TRUE(phase_handler->HasPendingWheelEndEvent());

  std::move(saved_callback).Run(view_root_->GetFrameSinkId(), gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));

  EXPECT_FALSE(phase_handler->HasPendingWheelEndEvent());
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());
  EXPECT_TRUE(widget_host_root_->IsAutoscrollInProgress());
  EXPECT_EQ(nullptr, wheel_target());
  EXPECT_EQ(0, root_wheel_ends.count());
  EXPECT_EQ(1, child_wheel_ends.count());

  widget_host_root_->AutoscrollEnd();
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// If the wheel-end timer fires after a middle click is targeted but before
// AutoscrollStart arrives, the cached middle-click target is preserved.
TEST_F(RenderWidgetHostInputEventRouterTest,
       WheelEndBeforeAutoscrollStartPreservesMiddleClickTarget) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  MouseWheelPhaseHandler* phase_handler =
      view_root_->EnableMouseWheelPhaseHandler();
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  blink::WebMouseWheelEvent wheel_event(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  wheel_event.delta_y = -10.0f;
  phase_handler->AddPhaseIfNeededAndScheduleEndEvent(
      wheel_event, /*should_route_event=*/true, /*is_fling_capable=*/true);
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteMouseWheelEvent(view_root_.get(), &wheel_event,
                                 ui::LatencyInfo());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());

  // Wheel-end timer fires before AutoscrollStart arrives.
  phase_handler->DispatchPendingWheelEndEvent();

  frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());
  EXPECT_TRUE(child.widget_host->IsAutoscrollInProgress());

  child.widget_host->AutoscrollEnd();
  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// A deferred autoscroll from an ancestor of the resolved middle-click target
// fails resolution instead of reporting success and failing immediately after.
TEST_F(RenderWidgetHostInputEventRouterTest,
       DeferredAutoscrollAncestorOfResolvedTargetFails) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* root_frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(widget_host_root_.get());

  MockInputTargetClient::FrameSinkIdAtCallback saved_callback;
  input_target_client_root_->forward_callback_ = base::BindLambdaForTesting(
      [&](MockInputTargetClient::FrameSinkIdAtCallback callback) {
        saved_callback = std::move(callback);
      });

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/true);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !saved_callback.is_null(); }));

  // Root (ancestor of `child`) speculatively starts autoscroll while hit test
  // is in flight.
  root_frame_widget_host->AutoscrollStart(gfx::PointF());
  EXPECT_FALSE(widget_host_root_->IsAutoscrollInProgress());

  // Hit test resolves to `child`, not `view_root_`.
  std::move(saved_callback).Run(child.view->GetFrameSinkId(), gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !targeter->is_request_in_flight_for_testing(); }));

  EXPECT_EQ(false, view_root_->autoscroll_target_resolved_result());
  EXPECT_FALSE(widget_host_root_->IsAutoscrollInProgress());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Non-viewport gesture events routed via RouteGestureEvent() end autoscroll.
TEST_F(RenderWidgetHostInputEventRouterTest, GestureEventEndsAutoscroll) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());
  ASSERT_TRUE(child.widget_host->IsAutoscrollInProgress());

  blink::WebGestureEvent gesture_event =
      blink::SyntheticWebGestureEventBuilder::Build(
          blink::WebInputEvent::Type::kGestureScrollBegin,
          blink::WebGestureDevice::kTouchscreen);
  view_root_->SetHittestResult(view_root_.get(), false);
  rwhier()->RouteGestureEvent(view_root_.get(), &gesture_event,
                              ui::LatencyInfo());

  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// Zero-delta momentum wheel-end events are exempted from stopping autoscroll,
// whereas non-zero-delta wheel-end events end autoscroll.
TEST_F(RenderWidgetHostInputEventRouterTest,
       MomentumWheelEndExemptedAndNonZeroWheelEndStopsAutoscroll) {
  ChildViewState child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  // Zero-delta momentum_phase == kPhaseEnded must not end autoscroll.
  blink::WebMouseWheelEvent momentum_end(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  momentum_end.momentum_phase = blink::WebMouseWheelEvent::kPhaseEnded;
  rwhier()->RouteMouseWheelEvent(view_root_.get(), &momentum_end,
                                 ui::LatencyInfo());
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());
  EXPECT_TRUE(child.widget_host->IsAutoscrollInProgress());

  // Non-zero-delta kPhaseEnded is real user input and must end autoscroll.
  blink::WebMouseWheelEvent non_zero_end(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  non_zero_end.phase = blink::WebMouseWheelEvent::kPhaseEnded;
  non_zero_end.delta_y = -10.0f;
  rwhier()->RouteMouseWheelEvent(view_root_.get(), &non_zero_end,
                                 ui::LatencyInfo());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
}

// SetPageFocus(false) only stops autoscroll for that specific view.
TEST_F(RenderWidgetHostInputEventRouterTest, SetPageFocusFalseIsViewScoped) {
  ChildViewState child = MakeChildView(view_root_.get());
  ChildViewState other_child = MakeChildView(view_root_.get());
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(child.widget_host.get());

  blink::WebMouseEvent middle_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  middle_down_event.button = blink::WebPointerProperties::Button::kMiddle;
  view_root_->SetHittestResult(child.view.get(), false);
  rwhier()->RouteMouseEvent(view_root_.get(), &middle_down_event,
                            ui::LatencyInfo());
  frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(targeter->is_auto_scroll_in_progress());

  other_child.widget_host->SetPageFocus(false);
  EXPECT_TRUE(targeter->is_auto_scroll_in_progress());
  EXPECT_TRUE(child.widget_host->IsAutoscrollInProgress());

  child.widget_host->SetPageFocus(false);
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());
  EXPECT_FALSE(child.widget_host->IsAutoscrollInProgress());

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(other_child.view.get());
}

// KeyUp leaves autoscroll active, while a browser-consumed KeyDown stops both
// router-locked autoscroll and the unlocked root-view fallback.
TEST_F(RenderWidgetHostInputEventRouterTest,
       KeyPressListenerAndKeyUpAutoscrollBehavior) {
  process_host_root_->Init();
  input::RenderWidgetTargeter* targeter =
      rwhier()->GetRenderWidgetTargeterForTests();
  auto* root_frame_widget_host =
      static_cast<blink::mojom::FrameWidgetHost*>(widget_host_root_.get());

  // Start unlocked root-view fallback autoscroll (no middle-click routed).
  root_frame_widget_host->AutoscrollStart(gfx::PointF());
  ASSERT_TRUE(widget_host_root_->IsAutoscrollInProgress());
  ASSERT_FALSE(targeter->is_auto_scroll_in_progress());

  // kKeyUp must leave autoscroll active.
  input::NativeWebKeyboardEvent key_up(
      blink::WebInputEvent::Type::kKeyUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  widget_host_root_->ForwardKeyboardEvent(key_up);
  EXPECT_TRUE(widget_host_root_->IsAutoscrollInProgress());

  // A keypress listener consuming kRawKeyDown must cancel the unlocked
  // fallback.
  auto consume_key = base::BindRepeating(
      [](const input::NativeWebKeyboardEvent&) { return true; });
  widget_host_root_->AddKeyPressEventCallback(consume_key);

  input::NativeWebKeyboardEvent key_down(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  widget_host_root_->ForwardKeyboardEvent(key_down);
  EXPECT_FALSE(widget_host_root_->IsAutoscrollInProgress());
  EXPECT_FALSE(targeter->is_auto_scroll_in_progress());

  widget_host_root_->RemoveKeyPressEventCallback(consume_key);
}

#endif  // defined(USE_AURA)

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchTargetClearedWhenRootViewDestroyed) {
  ChildViewState child = MakeChildView(view_root_.get());
  int child_touch_count = 0;
  child.view->set_on_process_touch_event_callback(base::BindLambdaForTesting(
      [&](const blink::WebTouchEvent&) { ++child_touch_count; }));

  view_root_->SetHittestResult(child.view.get(), /*query_renderer=*/false);

  blink::WebTouchEvent touch_start(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_start.touches_length = 1;
  touch_start.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_start.touches[0].SetPositionInWidget(10, 10);
  touch_start.unique_touch_event_id = 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_start, ui::LatencyInfo());
  ASSERT_EQ(touch_target(), child.view.get());
  ASSERT_EQ(child_touch_count, 1);

  child.frame_connector.reset();
  ASSERT_EQ(child.view->GetParentViewInput(), nullptr);
  ASSERT_EQ(child.view->GetRootView(), nullptr);

  rwhier()->OnRenderWidgetHostViewInputDestroyed(view_root_.get());
  EXPECT_EQ(touch_target(), nullptr);

  // A subsequent non-sequence-start touch event routed through a replacement
  // root view must not reach the stale child target.
  RootViewState replacement_root = MakeRootView();
  blink::WebTouchEvent touch_move = touch_start;
  touch_move.SetType(blink::WebInputEvent::Type::kTouchMove);
  touch_move.touches[0].state = blink::WebTouchPoint::State::kStateMoved;
  touch_move.unique_touch_event_id = 2;
  rwhier()->RouteTouchEvent(replacement_root.view.get(), &touch_move,
                            ui::LatencyInfo());
  EXPECT_EQ(child_touch_count, 1);

  rwhier()->OnRenderWidgetHostViewInputDestroyed(child.view.get());
  rwhier()->OnRenderWidgetHostViewInputDestroyed(replacement_root.view.get());
}

TEST_F(RenderWidgetHostInputEventRouterTest,
       TouchTargetClearedWhenIntermediateAncestorDestroyed) {
  ChildViewState outer = MakeChildView(view_root_.get());
  ChildViewState inner = MakeChildView(outer.view.get());
  int inner_touch_count = 0;
  inner.view->set_on_process_touch_event_callback(base::BindLambdaForTesting(
      [&](const blink::WebTouchEvent&) { ++inner_touch_count; }));

  view_root_->SetHittestResult(inner.view.get(), /*query_renderer=*/false);

  blink::WebTouchEvent touch_start(
      blink::WebInputEvent::Type::kTouchStart,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  touch_start.touches_length = 1;
  touch_start.touches[0].state = blink::WebTouchPoint::State::kStatePressed;
  touch_start.touches[0].SetPositionInWidget(10, 10);
  touch_start.unique_touch_event_id = 1;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_start, ui::LatencyInfo());
  ASSERT_EQ(touch_target(), inner.view.get());
  ASSERT_EQ(inner_touch_count, 1);

  rwhier()->OnRenderWidgetHostViewInputDestroyed(outer.view.get());
  EXPECT_EQ(touch_target(), nullptr);

  blink::WebTouchEvent touch_move = touch_start;
  touch_move.SetType(blink::WebInputEvent::Type::kTouchMove);
  touch_move.touches[0].state = blink::WebTouchPoint::State::kStateMoved;
  touch_move.unique_touch_event_id = 2;
  rwhier()->RouteTouchEvent(view_root_.get(), &touch_move, ui::LatencyInfo());
  EXPECT_EQ(inner_touch_count, 1);

  rwhier()->OnRenderWidgetHostViewInputDestroyed(inner.view.get());
}

}  // namespace content
