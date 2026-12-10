// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/widget/input/synchronous_compositor_proxy.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/unguessable_token.h"
#include "cc/test/fake_layer_tree_frame_sink_client.h"
#include "cc/test/mock_input_handler.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/common/hit_test/hit_test_region_list.h"
#include "components/viz/common/performance_hint_utils.h"
#include "components/viz/common/quads/compositor_frame.h"
#include "components/viz/common/quads/compositor_render_pass.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "components/viz/test/test_context_provider.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/viz/public/mojom/compositing/compositor_frame_sink.mojom-blink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/input/synchronous_compositor.mojom-blink.h"
#include "third_party/blink/renderer/platform/widget/compositing/android_webview/synchronous_compositor_registry.h"
#include "third_party/blink/renderer/platform/widget/compositing/android_webview/synchronous_layer_tree_frame_sink.h"
#include "third_party/blink/renderer/platform/widget/input/input_handler_proxy.h"
#include "third_party/blink/renderer/platform/widget/input/mock_input_handler_proxy_client.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/size_f.h"
#include "ui/gfx/geometry/transform.h"

namespace blink {
namespace {

class FakeSynchronousCompositorControlHost final
    : public mojom::blink::SynchronousCompositorControlHost {
 public:
  // mojom::blink::SynchronousCompositorControlHost:
  void ReturnFrame(
      uint32_t layer_tree_frame_sink_id,
      uint32_t metadata_version,
      const std::optional<viz::LocalSurfaceId>& local_surface_id,
      std::optional<viz::CompositorFrame> frame,
      std::optional<viz::HitTestRegionList> hit_test_region_list) override {
    ++return_frame_count_;
  }

  void BeginFrameResponse(
      mojom::blink::SyncCompositorCommonRendererParamsPtr params) override {}

  int ReturnFrameCount() const { return return_frame_count_; }

 private:
  int return_frame_count_ = 0;
};

class FakeSynchronousCompositorHost final
    : public mojom::blink::SynchronousCompositorHost {
 public:
  // mojom::blink::SynchronousCompositorHost:
  void LayerTreeFrameSinkCreated() override {}

  void UpdateState(
      mojom::blink::SyncCompositorCommonRendererParamsPtr params) override {
    update_state_calls_.push_back(std::move(params));
  }

  void SetNeedsBeginFrames(bool needs_begin_frames) override {}

  void SetThreads(const Vector<viz::Thread>& threads) override {}

  const Vector<mojom::blink::SyncCompositorCommonRendererParamsPtr>&
  UpdateStateCalls() const {
    return update_state_calls_;
  }

 private:
  Vector<mojom::blink::SyncCompositorCommonRendererParamsPtr>
      update_state_calls_;
};

class FakeSynchronousCompositorRegistry final
    : public SynchronousCompositorRegistry {
 public:
  // SynchronousCompositorRegistry:
  void RegisterLayerTreeFrameSink(
      SynchronousLayerTreeFrameSink* layer_tree_frame_sink) override {}
  void UnregisterLayerTreeFrameSink(
      SynchronousLayerTreeFrameSink* layer_tree_frame_sink) override {}
};

class TestLayerTreeFrameSinkClient final
    : public cc::FakeLayerTreeFrameSinkClient {
 public:
  // Runs in each draw, with the top controls height that was set for it.
  using OnDrawCallback = base::RepeatingCallback<void(std::optional<int>)>;

  void SetOnDrawCallback(OnDrawCallback callback) {
    on_draw_callback_ = std::move(callback);
  }

  // cc::LayerTreeFrameSinkClient:
  void SetTopControlsVisibleHeight(int height) override {
    top_controls_visible_height_ = height;
  }

  void OnDraw(const gfx::Transform& transform,
              const gfx::Rect& viewport,
              bool resourceless_software_draw,
              bool skip_draw) override {
    if (on_draw_callback_) {
      on_draw_callback_.Run(
          std::exchange(top_controls_visible_height_, std::nullopt));
    }
  }

 private:
  OnDrawCallback on_draw_callback_;
  std::optional<int> top_controls_visible_height_;
};

mojom::blink::SyncCompositorDemandDrawHwParamsPtr MakeDrawHwParams(
    std::optional<int> top_controls_visible_height) {
  return mojom::blink::SyncCompositorDemandDrawHwParams::New(
      gfx::Size(100, 100), gfx::Rect(100, 100), gfx::Transform(),
      /*need_new_local_surface_id=*/false, top_controls_visible_height);
}

viz::CompositorFrame MakeCompositorFrame() {
  viz::CompositorFrame frame;
  frame.metadata.begin_frame_ack =
      viz::BeginFrameAck::CreateManualAckWithDamage();
  frame.metadata.frame_token = 1u;
  frame.metadata.device_scale_factor = 1.0f;
  auto pass = viz::CompositorRenderPass::Create();
  pass->SetNew(viz::CompositorRenderPassId{1}, gfx::Rect(100, 100),
               gfx::Rect(100, 100), gfx::Transform());
  frame.render_pass_list.push_back(std::move(pass));
  return frame;
}

class SynchronousCompositorProxyTest : public testing::Test {
 public:
  // testing::Test:
  void SetUp() override {
    proxy_ =
        std::make_unique<SynchronousCompositorProxy>(&input_handler_proxy_);
    proxy_->Init();
    proxy_->BindChannel(
        control_host_receiver_.BindNewPipeAndPassRemote(),
        host_receiver_.BindNewEndpointAndPassDedicatedRemote(),
        compositor_remote_.BindNewEndpointAndPassDedicatedReceiver());

    mojo::PendingRemote<viz::mojom::blink::CompositorFrameSink>
        viz_frame_sink_remote;
    viz_frame_sink_receiver_ =
        viz_frame_sink_remote.InitWithNewPipeAndPassReceiver();
    frame_sink_ = std::make_unique<SynchronousLayerTreeFrameSink>(
        viz::TestContextProvider::CreateRaster(),
        /*worker_context_provider=*/nullptr,
        task_environment_.GetMainThreadTaskRunner(),
        /*layer_tree_frame_sink_id=*/1u,
        /*begin_frame_source=*/nullptr, &registry_,
        std::move(viz_frame_sink_remote),
        viz_client_remote_.BindNewPipeAndPassReceiver());
    ASSERT_TRUE(frame_sink_->BindToClient(&frame_sink_client_));
    frame_sink_->SetLocalSurfaceId(
        viz::LocalSurfaceId(1, 1, base::UnguessableToken::Create()));
    proxy_->SetLayerTreeFrameSink(frame_sink_.get());
    FlushReceivers();
  }

  void TearDown() override {
    frame_sink_->DetachFromClient();
    frame_sink_.reset();
    proxy_.reset();
  }

  void FlushReceivers() {
    control_host_receiver_.FlushForTesting();
    host_receiver_.FlushForTesting();
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  testing::NiceMock<cc::MockInputHandler> input_handler_;
  testing::NiceMock<test::MockInputHandlerProxyClient>
      input_handler_proxy_client_;
  InputHandlerProxy input_handler_proxy_{input_handler_,
                                         &input_handler_proxy_client_};

  FakeSynchronousCompositorControlHost control_host_;
  mojo::Receiver<mojom::blink::SynchronousCompositorControlHost>
      control_host_receiver_{&control_host_};
  FakeSynchronousCompositorHost host_;
  mojo::AssociatedReceiver<mojom::blink::SynchronousCompositorHost>
      host_receiver_{&host_};
  mojo::AssociatedRemote<mojom::blink::SynchronousCompositor>
      compositor_remote_;

  FakeSynchronousCompositorRegistry registry_;
  TestLayerTreeFrameSinkClient frame_sink_client_;
  mojo::PendingReceiver<viz::mojom::blink::CompositorFrameSink>
      viz_frame_sink_receiver_;
  mojo::Remote<viz::mojom::blink::CompositorFrameSinkClient> viz_client_remote_;

  std::unique_ptr<SynchronousLayerTreeFrameSink> frame_sink_;
  std::unique_ptr<SynchronousCompositorProxy> proxy_;
};

TEST_F(SynchronousCompositorProxyTest,
       DemandDrawHwAsyncSendsUpdateStateWhenRootLayerStateChanges) {
  std::optional<int> observed_height;
  frame_sink_client_.SetOnDrawCallback(
      base::BindLambdaForTesting([&](std::optional<int> height) {
        observed_height = height;
        proxy_->UpdateRootLayerState(
            gfx::PointF(0.0f, 42.0f), gfx::PointF(0.0f, 500.0f),
            gfx::SizeF(100.0f, 600.0f), 1.0f, 1.0f, 1.0f);
        frame_sink_->SubmitCompositorFrame(MakeCompositorFrame(),
                                           /*hit_test_data_changed=*/false);
      }));

  proxy_->DemandDrawHwAsync(MakeDrawHwParams(42));
  FlushReceivers();

  EXPECT_EQ(observed_height, 42);
  EXPECT_EQ(control_host_.ReturnFrameCount(), 1);
  ASSERT_EQ(host_.UpdateStateCalls().size(), 1u);
  EXPECT_EQ(host_.UpdateStateCalls()[0]->total_scroll_offset,
            gfx::PointF(0.0f, 42.0f));

  // A subsequent draw that does not change renderer state should not send
  // another `UpdateState()`.
  frame_sink_client_.SetOnDrawCallback(
      base::BindLambdaForTesting([&](std::optional<int> height) {
        observed_height = height;
        frame_sink_->SubmitCompositorFrame(MakeCompositorFrame(),
                                           /*hit_test_data_changed=*/false);
      }));

  proxy_->DemandDrawHwAsync(MakeDrawHwParams(std::nullopt));
  FlushReceivers();

  EXPECT_EQ(observed_height, std::nullopt);
  EXPECT_EQ(control_host_.ReturnFrameCount(), 2);
  EXPECT_EQ(host_.UpdateStateCalls().size(), 1u);
}

TEST_F(SynchronousCompositorProxyTest,
       DemandDrawHwAsyncSendsUpdateStateOnInvalidate) {
  std::optional<int> observed_height;
  frame_sink_client_.SetOnDrawCallback(
      base::BindLambdaForTesting([&](std::optional<int> height) {
        observed_height = height;
        proxy_->Invalidate(/*needs_draw=*/true);
        frame_sink_->SubmitCompositorFrame(MakeCompositorFrame(),
                                           /*hit_test_data_changed=*/false);
      }));

  proxy_->DemandDrawHwAsync(MakeDrawHwParams(std::nullopt));
  FlushReceivers();

  EXPECT_EQ(observed_height, std::nullopt);
  EXPECT_EQ(control_host_.ReturnFrameCount(), 1);
  ASSERT_EQ(host_.UpdateStateCalls().size(), 1u);
  EXPECT_TRUE(host_.UpdateStateCalls()[0]->invalidate_needs_draw);
}

TEST_F(SynchronousCompositorProxyTest,
       DemandDrawHwAsyncSendsUpdateStateWhenDrawDoesNotSubmitFrame) {
  frame_sink_client_.SetOnDrawCallback(
      base::BindLambdaForTesting([&](std::optional<int> height) {
        proxy_->UpdateRootLayerState(
            gfx::PointF(0.0f, 24.0f), gfx::PointF(0.0f, 500.0f),
            gfx::SizeF(100.0f, 600.0f), 1.0f, 1.0f, 1.0f);
      }));

  proxy_->DemandDrawHwAsync(MakeDrawHwParams(24));
  FlushReceivers();

  EXPECT_EQ(control_host_.ReturnFrameCount(), 1);
  ASSERT_EQ(host_.UpdateStateCalls().size(), 1u);
  EXPECT_EQ(host_.UpdateStateCalls()[0]->total_scroll_offset,
            gfx::PointF(0.0f, 24.0f));
}

}  // namespace
}  // namespace blink
