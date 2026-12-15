// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/input/input_manager.h"

#include <android/input.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/scoped_input_event.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "components/input/features.h"
#include "components/input/render_input_router.mojom.h"
#include "components/input/render_widget_host_input_event_router.h"
#include "components/input/utils.h"
#include "components/viz/common/hit_test/aggregated_hit_test_region.h"
#include "components/viz/common/hit_test/hit_test_query.h"
#include "components/viz/common/hit_test/hit_test_region_list.h"
#include "components/viz/common/surfaces/frame_sink_id.h"
#include "components/viz/service/frame_sinks/frame_sink_manager_impl.h"
#include "components/viz/service/gl/mock_gpu_service_impl.h"
#include "components/viz/service/input/mock_input_manager.h"
#include "components/viz/service/input/render_input_router_support_base.h"
#include "components/viz/test/mock_compositor_frame_sink_client.h"
#include "components/viz/test/mock_display_client.h"
#include "components/viz/test/test_output_surface_provider.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_coalesced_input_event.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_touch_event.h"
#include "third_party/blink/public/mojom/input/input_handler.mojom-test-utils.h"
#include "third_party/blink/public/mojom/input/input_handler.mojom.h"
#include "third_party/blink/public/mojom/widget/platform_widget.mojom-test-utils.h"
#include "third_party/blink/public/mojom/widget/platform_widget.mojom.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/latency/latency_info.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/events/motionevent_jni_headers/MotionEvent_jni.h"

namespace viz {
namespace {

constexpr FrameSinkId kFrameSinkIdRoot(1, 1);
constexpr FrameSinkId kFrameSinkIdRoot2(1, 2);
constexpr FrameSinkId kFrameSinkIdMain(2, 1);
constexpr FrameSinkId kFrameSinkIdChild(3, 1);
constexpr FrameSinkId kFrameSinkIdGrandchild(4, 1);

struct RootCompositorFrameSinkData {
  mojom::RootCompositorFrameSinkParamsPtr BuildParams(
      const FrameSinkId& frame_sink_id) {
    auto params = mojom::RootCompositorFrameSinkParams::New();
    params->frame_sink_id = frame_sink_id;
    params->widget = gpu::kNullSurfaceHandle;
    params->compositor_frame_sink =
        compositor_frame_sink.BindNewEndpointAndPassReceiver();
    params->compositor_frame_sink_client =
        compositor_frame_sink_client.BindInterfaceRemote();
    params->display_private = display_private.BindNewEndpointAndPassReceiver();
    params->display_client = display_client.BindRemote();
    return params;
  }

  mojo::AssociatedRemote<mojom::CompositorFrameSink> compositor_frame_sink;
  MockCompositorFrameSinkClient compositor_frame_sink_client;
  mojo::AssociatedRemote<mojom::DisplayPrivate> display_private;
  MockDisplayClient display_client;
};

struct LayerTreeFrameSinkData {
  MockCompositorFrameSinkClient client;
  mojo::Remote<mojom::CompositorFrameSink> sink;
};

base::android::ScopedInputEvent CreateAndroidInputEvent(int64_t down_time_ms,
                                                        int64_t event_time_ms,
                                                        int action,
                                                        float x,
                                                        float y) {
  JNIEnv* env = base::android::AttachCurrentThread();
  base::android::ScopedJavaLocalRef<jobject> java_motion_event =
      JNI_MotionEvent::Java_MotionEvent_obtain(env, down_time_ms, event_time_ms,
                                               action, x, y,
                                               /*metaState=*/0);
  const AInputEvent* native_event = nullptr;
  if (__builtin_available(android 31, *)) {
    native_event = AMotionEvent_fromJava(env, java_motion_event.obj());
  }
  CHECK(native_event);
  return base::android::ScopedInputEvent(native_event);
}

class RecordingWidgetInputHandler
    : public blink::mojom::WidgetInputHandlerInterceptorForTesting {
 public:
  RecordingWidgetInputHandler() = default;
  ~RecordingWidgetInputHandler() override = default;

  void Bind(mojo::PendingReceiver<blink::mojom::WidgetInputHandler> receiver) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }

  int CountEventsOfType(blink::WebInputEvent::Type type) const {
    int count = 0;
    for (const auto& event : received_touch_events_) {
      if (event.GetType() == type) {
        ++count;
      }
    }
    return count;
  }

  const blink::WebTouchEvent* LastEventOfType(
      blink::WebInputEvent::Type type) const {
    for (auto it = received_touch_events_.rbegin();
         it != received_touch_events_.rend(); ++it) {
      if (it->GetType() == type) {
        return &(*it);
      }
    }
    return nullptr;
  }

  // blink::mojom::WidgetInputHandlerInterceptorForTesting:
  blink::mojom::WidgetInputHandler* GetForwardingInterface() override {
    NOTREACHED();
  }
  void DispatchEvent(
      std::unique_ptr<blink::WebCoalescedInputEvent> event,
      std::optional<std::unique_ptr<blink::WebCoalescedInputEvent>>
          original_event_for_gesture,
      DispatchEventCallback callback) override {
    if (blink::WebInputEvent::IsTouchEventType(event->Event().GetType())) {
      received_touch_events_.push_back(
          static_cast<const blink::WebTouchEvent&>(event->Event()));
    }
    std::move(callback).Run(
        blink::mojom::InputEventResultSource::kCompositorThread,
        event->latency_info(),
        blink::mojom::InputEventResultState::kNotConsumed, nullptr, nullptr);
  }
  void DispatchNonBlockingEvent(
      std::unique_ptr<blink::WebCoalescedInputEvent> event) override {
    if (blink::WebInputEvent::IsTouchEventType(event->Event().GetType())) {
      received_touch_events_.push_back(
          static_cast<const blink::WebTouchEvent&>(event->Event()));
    }
  }

 private:
  std::vector<blink::WebTouchEvent> received_touch_events_;
  mojo::Receiver<blink::mojom::WidgetInputHandler> receiver_{this};
};

class FakeRenderInputRouterClient
    : public blink::mojom::RenderInputRouterClientInterceptorForTesting {
 public:
  FakeRenderInputRouterClient() = default;
  ~FakeRenderInputRouterClient() override = default;

  mojo::PendingRemote<blink::mojom::RenderInputRouterClient> BindRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  RecordingWidgetInputHandler& input_handler() { return input_handler_; }

  // blink::mojom::RenderInputRouterClientInterceptorForTesting:
  blink::mojom::RenderInputRouterClient* GetForwardingInterface() override {
    NOTREACHED();
  }
  void GetWidgetInputHandler(
      mojo::PendingReceiver<blink::mojom::WidgetInputHandler> request,
      mojo::PendingRemote<blink::mojom::WidgetInputHandlerHost> host,
      bool from_viz) override {
    input_handler_.Bind(std::move(request));
    host_.Bind(std::move(host));
  }
  void BindInputTargetClient(
      mojo::PendingReceiver<mojom::InputTargetClient> host) override {}

 private:
  RecordingWidgetInputHandler input_handler_;
  mojo::Remote<blink::mojom::WidgetInputHandlerHost> host_;
  mojo::Receiver<blink::mojom::RenderInputRouterClient> receiver_{this};
};

class TestGpuServiceImpl : public MockGpuServiceImpl {
 public:
  void GetPeakMemoryUsage(uint32_t sequence_num,
                          GetPeakMemoryUsageCallback callback) override {}
};

class TestFrameSinkManagerImpl : public FrameSinkManagerImpl {
 public:
  explicit TestFrameSinkManagerImpl(InitParams init_params)
      : FrameSinkManagerImpl(std::move(init_params)) {}
  ~TestFrameSinkManagerImpl() override = default;

  void SetDisplayHitTestRegions(
      const FrameSinkId& root_frame_sink_id,
      const std::vector<AggregatedHitTestRegion>& regions) {
    auto query = std::make_unique<HitTestQuery>(/*provider=*/std::nullopt);
    query->OnAggregatedHitTestRegionListUpdated(regions);
    test_hit_test_query_[root_frame_sink_id] = std::move(query);
  }

  const DisplayHitTestQueryMap& GetDisplayHitTestQuery() const override {
    return test_hit_test_query_;
  }

 private:
  DisplayHitTestQueryMap test_hit_test_query_;
};

}  // namespace

class InputManagerTest : public testing::Test {
 public:
  InputManagerTest() {
    scoped_feature_list_.InitAndEnableFeature(input::features::kInputOnViz);
  }
  ~InputManagerTest() override = default;

  void SetUp() override {
    if (!input::InputUtils::IsTransferInputToVizSupported()) {
      GTEST_SKIP() << "InputOnViz requires Android V+";
    }

    FrameSinkManagerImpl::InitParams init_params(&output_surface_provider_);
    init_params.gpu_service = &gpu_service_;
    manager_ =
        std::make_unique<TestFrameSinkManagerImpl>(std::move(init_params));

    auto mock_input_manager =
        std::make_unique<MockInputManager>(manager_.get());
    input_manager_ = mock_input_manager.get();
    manager_->SetInputManagerForTesting(std::move(mock_input_manager));
  }

  void TearDown() override {
    if (manager_) {
      for (const FrameSinkId& id :
           {kFrameSinkIdGrandchild, kFrameSinkIdChild, kFrameSinkIdMain,
            kFrameSinkIdRoot, kFrameSinkIdRoot2}) {
        manager_->InvalidateFrameSinkId(id, {});
      }
    }
    input_manager_ = nullptr;
    manager_.reset();
  }

 protected:
  void CreateLayerTreeFrameSink(const FrameSinkId& frame_sink_id,
                                const base::UnguessableToken& grouping_id,
                                FakeRenderInputRouterClient* rir_client,
                                LayerTreeFrameSinkData* sink_data) {
    manager_->RegisterFrameSinkId(frame_sink_id, /*report_activation=*/true);
    auto config = input::mojom::RenderInputRouterConfig::New();
    config->rir_client = rir_client->BindRemote();
    config->grouping_id = grouping_id;

    manager_->CreateCompositorFrameSink(
        frame_sink_id, /*bundle_id=*/std::nullopt,
        sink_data->sink.BindNewPipeAndPassReceiver(),
        sink_data->client.BindInterfaceRemote(), std::move(config));
  }

  void SetupMainAndOOPIFHierarchy(const base::UnguessableToken& grouping_id,
                                  RootCompositorFrameSinkData* root_data,
                                  LayerTreeFrameSinkData* main_sink_data,
                                  LayerTreeFrameSinkData* child_sink_data,
                                  FakeRenderInputRouterClient* main_client,
                                  FakeRenderInputRouterClient* child_client) {
    manager_->CreateRootCompositorFrameSink(
        root_data->BuildParams(kFrameSinkIdRoot));
    CreateLayerTreeFrameSink(kFrameSinkIdMain, grouping_id, main_client,
                             main_sink_data);
    CreateLayerTreeFrameSink(kFrameSinkIdChild, grouping_id, child_client,
                             child_sink_data);

    manager_->RegisterFrameSinkHierarchy(kFrameSinkIdRoot, kFrameSinkIdMain);
    manager_->RegisterFrameSinkHierarchy(kFrameSinkIdMain, kFrameSinkIdChild);

    // Flush Mojo calls so GetWidgetInputHandler pipes are bound.
    base::RunLoop().RunUntilIdle();

    // Populate DisplayHitTestQuery for kFrameSinkIdRoot:
    //   Root CFS:    (0, 0, 400, 800) with 2 descendants
    //   Main frame:  (0, 0, 400, 800) with 1 child
    //   Child OOPIF: (20, 40, 380, 260) translated by (-20, -40)
    // Points inside (20..400, 40..300) hit kFrameSinkIdChild; root (100, 100)
    // maps to OOPIF-local (80, 60).
    std::vector<AggregatedHitTestRegion> regions;
    regions.emplace_back(
        kFrameSinkIdRoot,
        HitTestRegionFlags::kHitTestMine | HitTestRegionFlags::kHitTestTouch,
        gfx::RRectF(0, 0, 400, 800, 0), gfx::Transform(), /*child_count=*/2);
    regions.emplace_back(
        kFrameSinkIdMain,
        HitTestRegionFlags::kHitTestMine | HitTestRegionFlags::kHitTestTouch,
        gfx::RRectF(0, 0, 400, 800, 0), gfx::Transform(), /*child_count=*/1);
    regions.emplace_back(
        kFrameSinkIdChild,
        HitTestRegionFlags::kHitTestMine | HitTestRegionFlags::kHitTestTouch,
        gfx::RRectF(20, 40, 380, 260, 0),
        gfx::Transform::MakeTranslation(-20.f, -40.f), /*child_count=*/0);
    manager_->SetDisplayHitTestRegions(kFrameSinkIdRoot, regions);
  }

  // Starts an active touch sequence targeting kFrameSinkIdChild at (100, 100)
  // via InputManager::StateOnTouchTransfer + AndroidStateTransferHandler.
  int64_t StartActiveTouchOnOOPIF() {
    static int64_t next_down_time_ms = 10000;
    next_down_time_ms += 1000;
    const int64_t down_time_ms = next_down_time_ms;

    auto state = input::mojom::TouchTransferState::New();
    state->down_time_ms = base::TimeTicks::FromUptimeMillis(down_time_ms);
    state->root_widget_frame_sink_id = kFrameSinkIdMain;
    state->dip_scale = 1.0f;
    state->browser_would_have_handled = false;
    input_manager_->StateOnTouchTransfer(std::move(state));

    input_manager_->GetAndroidStateTransferHandler().OnMotionEvent(
        CreateAndroidInputEvent(down_time_ms, down_time_ms,
                                AMOTION_EVENT_ACTION_DOWN, 100.f, 100.f),
        kFrameSinkIdRoot);
    base::RunLoop().RunUntilIdle();
    return down_time_ms;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  TestOutputSurfaceProvider output_surface_provider_;
  testing::NiceMock<TestGpuServiceImpl> gpu_service_;
  std::unique_ptr<TestFrameSinkManagerImpl> manager_;
  raw_ptr<MockInputManager> input_manager_ = nullptr;
};

TEST_F(InputManagerTest, CancelsActiveOOPIFTouchOnHierarchyDetachAndReattach) {
  const base::UnguessableToken grouping_id = base::UnguessableToken::Create();
  RootCompositorFrameSinkData root_data;
  LayerTreeFrameSinkData main_sink_data;
  LayerTreeFrameSinkData child_sink_data;
  FakeRenderInputRouterClient main_client;
  FakeRenderInputRouterClient child_client;
  SetupMainAndOOPIFHierarchy(grouping_id, &root_data, &main_sink_data,
                             &child_sink_data, &main_client, &child_client);

  const int64_t down_time_ms = StartActiveTouchOnOOPIF();
  ASSERT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchStart),
            1);

  // Tab hidden: main frame detaches from root (parent count 1 -> 0).
  manager_->UnregisterFrameSinkHierarchy(kFrameSinkIdRoot, kFrameSinkIdMain);
  base::RunLoop().RunUntilIdle();

  // The active touch sequence must be cancelled immediately on detachment so
  // the hidden OOPIF receives TouchCancel with OOPIF-local coordinates and
  // does not receive moves while obscured.
  EXPECT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchCancel),
            1);
  const blink::WebTouchEvent* cancel_event =
      child_client.input_handler().LastEventOfType(
          blink::WebInputEvent::Type::kTouchCancel);
  ASSERT_NE(cancel_event, nullptr);
  ASSERT_EQ(cancel_event->touches_length, 1u);
  EXPECT_EQ(cancel_event->touches[0].PositionInWidget(),
            gfx::PointF(80.f, 60.f));

  // Trailing ACTION_MOVE while detached must not be delivered to the OOPIF.
  input_manager_->GetAndroidStateTransferHandler().OnMotionEvent(
      CreateAndroidInputEvent(down_time_ms, down_time_ms + 16,
                              AMOTION_EVENT_ACTION_MOVE, 110.f, 110.f),
      kFrameSinkIdRoot);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchMove),
            0);

  // Tab re-shown: main frame re-attaches (0 -> 1), recreating root support.
  manager_->RegisterFrameSinkHierarchy(kFrameSinkIdRoot, kFrameSinkIdMain);
  base::RunLoop().RunUntilIdle();

  // Trailing ACTION_UP for the old sequence must not reach the OOPIF.
  input_manager_->GetAndroidStateTransferHandler().OnMotionEvent(
      CreateAndroidInputEvent(down_time_ms, down_time_ms + 32,
                              AMOTION_EVENT_ACTION_UP, 110.f, 110.f),
      kFrameSinkIdRoot);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchEnd),
            0);

  // Verify the router no longer holds a stale touch_target_ for child_oopif:
  // routing a non-sequence-start TouchMove through the recreated root must not
  // dispatch to the child OOPIF.
  auto* router = input_manager_->GetInputEventRouter(grouping_id);
  ASSERT_TRUE(router);
  auto* main_support = input_manager_->GetSupportForFrameSink(kFrameSinkIdMain);
  ASSERT_TRUE(main_support);
  blink::WebTouchEvent stray_move(
      blink::WebInputEvent::Type::kTouchMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  stray_move.touches_length = 1;
  stray_move.touches[0].state = blink::WebTouchPoint::State::kStateMoved;
  stray_move.touches[0].SetPositionInWidget(100.f, 500.f);
  stray_move.unique_touch_event_id = 999;
  router->RouteTouchEvent(main_support, &stray_move, ui::LatencyInfo());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchMove),
            0);

  manager_->UnregisterFrameSinkHierarchy(kFrameSinkIdMain, kFrameSinkIdChild);
  manager_->UnregisterFrameSinkHierarchy(kFrameSinkIdRoot, kFrameSinkIdMain);
  manager_->InvalidateFrameSinkId(kFrameSinkIdChild, {});
  manager_->InvalidateFrameSinkId(kFrameSinkIdMain, {});
  manager_->InvalidateFrameSinkId(kFrameSinkIdRoot, {});
}

TEST_F(InputManagerTest,
       CancelsActiveOOPIFTouchOnMainCompositorFrameSinkDestroyed) {
  const base::UnguessableToken grouping_id = base::UnguessableToken::Create();
  RootCompositorFrameSinkData root_data;
  LayerTreeFrameSinkData main_sink_data;
  LayerTreeFrameSinkData child_sink_data;
  FakeRenderInputRouterClient main_client;
  FakeRenderInputRouterClient child_client;
  SetupMainAndOOPIFHierarchy(grouping_id, &root_data, &main_sink_data,
                             &child_sink_data, &main_client, &child_client);

  const int64_t down_time_ms = StartActiveTouchOnOOPIF();
  ASSERT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchStart),
            1);

  // Destroy the main frame's CompositorFrameSink while the OOPIF remains alive.
  manager_->InvalidateFrameSinkId(kFrameSinkIdMain, {});
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchCancel),
            1);

  // Trailing ACTION_MOVE / ACTION_UP must be cleanly dropped.
  input_manager_->GetAndroidStateTransferHandler().OnMotionEvent(
      CreateAndroidInputEvent(down_time_ms, down_time_ms + 16,
                              AMOTION_EVENT_ACTION_MOVE, 110.f, 110.f),
      kFrameSinkIdRoot);
  input_manager_->GetAndroidStateTransferHandler().OnMotionEvent(
      CreateAndroidInputEvent(down_time_ms, down_time_ms + 32,
                              AMOTION_EVENT_ACTION_UP, 110.f, 110.f),
      kFrameSinkIdRoot);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchMove),
            0);
  EXPECT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchEnd),
            0);

  manager_->InvalidateFrameSinkId(kFrameSinkIdChild, {});
  manager_->InvalidateFrameSinkId(kFrameSinkIdRoot, {});
}

TEST_F(InputManagerTest, CancelsActiveOOPIFTouchOnMultiParentReparenting) {
  const base::UnguessableToken grouping_id = base::UnguessableToken::Create();
  RootCompositorFrameSinkData root_data1;
  RootCompositorFrameSinkData root_data2;
  LayerTreeFrameSinkData main_sink_data;
  LayerTreeFrameSinkData child_sink_data;
  FakeRenderInputRouterClient main_client;
  FakeRenderInputRouterClient child_client;
  SetupMainAndOOPIFHierarchy(grouping_id, &root_data1, &main_sink_data,
                             &child_sink_data, &main_client, &child_client);
  manager_->CreateRootCompositorFrameSink(
      root_data2.BuildParams(kFrameSinkIdRoot2));

  const int64_t down_time_ms = StartActiveTouchOnOOPIF();
  ASSERT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchStart),
            1);

  // Register a second root parent (parent count 1 -> 2, no recreation yet),
  // then unregister the first root parent (parent count 2 -> 1, triggers
  // RecreateRenderInputRouterSupport).
  manager_->RegisterFrameSinkHierarchy(kFrameSinkIdRoot2, kFrameSinkIdMain);
  manager_->UnregisterFrameSinkHierarchy(kFrameSinkIdRoot, kFrameSinkIdMain);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchCancel),
            1);
  const blink::WebTouchEvent* cancel_event =
      child_client.input_handler().LastEventOfType(
          blink::WebInputEvent::Type::kTouchCancel);
  ASSERT_NE(cancel_event, nullptr);
  ASSERT_EQ(cancel_event->touches_length, 1u);
  EXPECT_EQ(cancel_event->touches[0].PositionInWidget(),
            gfx::PointF(80.f, 60.f));

  // Trailing ACTION_MOVE / ACTION_UP for the old sequence must be dropped.
  input_manager_->GetAndroidStateTransferHandler().OnMotionEvent(
      CreateAndroidInputEvent(down_time_ms, down_time_ms + 16,
                              AMOTION_EVENT_ACTION_MOVE, 110.f, 110.f),
      kFrameSinkIdRoot);
  input_manager_->GetAndroidStateTransferHandler().OnMotionEvent(
      CreateAndroidInputEvent(down_time_ms, down_time_ms + 32,
                              AMOTION_EVENT_ACTION_UP, 110.f, 110.f),
      kFrameSinkIdRoot);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchMove),
            0);
  EXPECT_EQ(child_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchEnd),
            0);

  manager_->UnregisterFrameSinkHierarchy(kFrameSinkIdMain, kFrameSinkIdChild);
  manager_->UnregisterFrameSinkHierarchy(kFrameSinkIdRoot2, kFrameSinkIdMain);
  manager_->InvalidateFrameSinkId(kFrameSinkIdChild, {});
  manager_->InvalidateFrameSinkId(kFrameSinkIdMain, {});
  manager_->InvalidateFrameSinkId(kFrameSinkIdRoot, {});
  manager_->InvalidateFrameSinkId(kFrameSinkIdRoot2, {});
}

TEST_F(InputManagerTest, ClearsTouchTargetWhenIntermediateOOPIFDestroyed) {
  const base::UnguessableToken grouping_id = base::UnguessableToken::Create();
  RootCompositorFrameSinkData root_data;
  LayerTreeFrameSinkData main_sink_data;
  LayerTreeFrameSinkData outer_sink_data;
  LayerTreeFrameSinkData inner_sink_data;
  FakeRenderInputRouterClient main_client;
  FakeRenderInputRouterClient outer_client;
  FakeRenderInputRouterClient inner_client;

  manager_->CreateRootCompositorFrameSink(
      root_data.BuildParams(kFrameSinkIdRoot));
  CreateLayerTreeFrameSink(kFrameSinkIdMain, grouping_id, &main_client,
                           &main_sink_data);
  CreateLayerTreeFrameSink(kFrameSinkIdChild, grouping_id, &outer_client,
                           &outer_sink_data);
  CreateLayerTreeFrameSink(kFrameSinkIdGrandchild, grouping_id, &inner_client,
                           &inner_sink_data);

  manager_->RegisterFrameSinkHierarchy(kFrameSinkIdRoot, kFrameSinkIdMain);
  manager_->RegisterFrameSinkHierarchy(kFrameSinkIdMain, kFrameSinkIdChild);
  manager_->RegisterFrameSinkHierarchy(kFrameSinkIdChild,
                                       kFrameSinkIdGrandchild);
  base::RunLoop().RunUntilIdle();

  std::vector<AggregatedHitTestRegion> regions;
  regions.emplace_back(
      kFrameSinkIdRoot,
      HitTestRegionFlags::kHitTestMine | HitTestRegionFlags::kHitTestTouch,
      gfx::RRectF(0, 0, 400, 800, 0), gfx::Transform(), /*child_count=*/3);
  regions.emplace_back(
      kFrameSinkIdMain,
      HitTestRegionFlags::kHitTestMine | HitTestRegionFlags::kHitTestTouch,
      gfx::RRectF(0, 0, 400, 800, 0), gfx::Transform(), /*child_count=*/2);
  regions.emplace_back(
      kFrameSinkIdChild,
      HitTestRegionFlags::kHitTestMine | HitTestRegionFlags::kHitTestTouch,
      gfx::RRectF(0, 0, 400, 300, 0), gfx::Transform(), /*child_count=*/1);
  regions.emplace_back(
      kFrameSinkIdGrandchild,
      HitTestRegionFlags::kHitTestMine | HitTestRegionFlags::kHitTestTouch,
      gfx::RRectF(0, 0, 400, 300, 0), gfx::Transform(), /*child_count=*/0);
  manager_->SetDisplayHitTestRegions(kFrameSinkIdRoot, regions);

  StartActiveTouchOnOOPIF();
  ASSERT_EQ(inner_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchStart),
            1);

  // Destroy the intermediate OOPIF while the grandchild remains alive.
  manager_->InvalidateFrameSinkId(kFrameSinkIdChild, {});
  base::RunLoop().RunUntilIdle();

  // Verify the router cleared its stale touch_target_ for the grandchild: a
  // non-sequence-start TouchMove routed through main must not reach inner.
  auto* router = input_manager_->GetInputEventRouter(grouping_id);
  ASSERT_NE(router, nullptr);
  auto* main_support = input_manager_->GetSupportForFrameSink(kFrameSinkIdMain);
  ASSERT_NE(main_support, nullptr);
  blink::WebTouchEvent stray_move(
      blink::WebInputEvent::Type::kTouchMove,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  stray_move.touches_length = 1;
  stray_move.touches[0].state = blink::WebTouchPoint::State::kStateMoved;
  stray_move.touches[0].SetPositionInWidget(100.f, 500.f);
  stray_move.unique_touch_event_id = 999;
  router->RouteTouchEvent(main_support, &stray_move, ui::LatencyInfo());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(inner_client.input_handler().CountEventsOfType(
                blink::WebInputEvent::Type::kTouchMove),
            0);

  manager_->InvalidateFrameSinkId(kFrameSinkIdGrandchild, {});
  manager_->InvalidateFrameSinkId(kFrameSinkIdMain, {});
  manager_->InvalidateFrameSinkId(kFrameSinkIdRoot, {});
}

}  // namespace viz
