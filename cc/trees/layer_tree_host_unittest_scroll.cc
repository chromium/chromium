// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <array>
#include <optional>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "cc/animation/animation_host.h"
#include "cc/base/completion_event.h"
#include "cc/base/features.h"
#include "cc/input/browser_controls_offset_manager_interface.h"
#include "cc/input/browser_controls_state.h"
#include "cc/input/main_thread_scrolling_reason.h"
#include "cc/input/scroll_elasticity_helper.h"
#include "cc/layers/layer.h"
#include "cc/layers/layer_impl.h"
#include "cc/layers/picture_layer.h"
#include "cc/test/fake_content_layer_client.h"
#include "cc/test/fake_layer_tree_host_delegate.h"
#include "cc/test/fake_picture_layer.h"
#include "cc/test/fake_picture_layer_impl.h"
#include "cc/test/layer_tree_test.h"
#include "cc/test/test_task_graph_runner.h"
#include "cc/trees/clip_node.h"
#include "cc/trees/compositor_commit_data.h"
#include "cc/trees/effect_node.h"
#include "cc/trees/layer_tree_host.h"
#include "cc/trees/layer_tree_host_delegate.h"
#include "cc/trees/layer_tree_impl.h"
#include "cc/trees/proxy_impl.h"
#include "cc/trees/scroll_node.h"
#include "cc/trees/single_thread_proxy.h"
#include "cc/trees/transform_node.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/begin_frame_source.h"
#include "components/viz/common/quads/compositor_frame.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/events/types/scroll_input_type.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/size_conversions.h"
#include "ui/gfx/geometry/test/geometry_util.h"
#include "ui/gfx/geometry/vector2d_conversions.h"
#include "ui/gfx/geometry/vector2d_f.h"

using ::testing::Mock;

using ScrollThread = cc::InputHandler::ScrollThread;

namespace cc {
namespace {

std::unique_ptr<ScrollState> BeginState(const gfx::Point& point,
                                        const gfx::Vector2dF& delta_hint) {
  ScrollStateData scroll_state_data;
  scroll_state_data.is_beginning = true;
  scroll_state_data.position_x = point.x();
  scroll_state_data.position_y = point.y();
  scroll_state_data.delta_x_hint = delta_hint.x();
  scroll_state_data.delta_y_hint = delta_hint.y();
  std::unique_ptr<ScrollState> scroll_state(new ScrollState(scroll_state_data));
  return scroll_state;
}

ScrollState UpdateState(const gfx::Point& point, const gfx::Vector2dF& delta) {
  ScrollStateData scroll_state_data;
  scroll_state_data.delta_x = delta.x();
  scroll_state_data.delta_y = delta.y();
  scroll_state_data.position_x = point.x();
  scroll_state_data.position_y = point.y();
  return ScrollState(scroll_state_data);
}

class LayerTreeHostScrollTest : public LayerTreeTest, public ScrollCallbacks {
 protected:
  LayerTreeHostScrollTest() {
    // This test has precise frame-by-frame assertions that are not playing well
    // with throttling, as the simulated framerate is 200Hz (see
    // LayertTreeTest::RequestNewLayerTreeFrameSink()), thus throttled.
    feature_list_.InitAndDisableFeature(features::kThrottleMainFrameTo60Hz);
    SetUseLayerLists();
  }

  void SetupTree() override {
    LayerTreeTest::SetupTree();
    Layer* root_layer = layer_tree_host()->root_layer();

    // Create an effective max_scroll_offset of (100, 100).
    gfx::Size scroll_layer_bounds(root_layer->bounds().width() + 100,
                                  root_layer->bounds().height() + 100);

    SetupViewport(root_layer, root_layer->bounds(), scroll_layer_bounds);
    layer_tree_host()
        ->property_trees()
        ->scroll_tree_mutable()
        .SetScrollCallbacks(weak_ptr_factory_.GetWeakPtr());
  }

  // ScrollCallbacks
  void DidCompositorScroll(
      ElementId element_id,
      const gfx::PointF& scroll_offset,
      ScrollSourceType type,
      const std::optional<TargetSnapAreaElementIds>& snap_target_ids) override {
    // Simulates cc client (e.g Blink) behavior when handling impl-side scrolls.
    SetScrollOffsetFromImplSide(layer_tree_host()->LayerByElementId(element_id),
                                scroll_offset);

    if (element_id ==
        layer_tree_host()->OuterViewportScrollLayerForTesting()->element_id()) {
      DidScrollOuterViewport(scroll_offset);
    }
    if (snap_target_ids.has_value()) {
      ScrollNode* scroller_node = layer_tree_host()
                                      ->property_trees()
                                      ->scroll_tree_mutable()
                                      .MutableFindNodeFromElementId(element_id);
      scroller_node->snap_container_data.value().SetTargetSnapAreaElementIds(
          snap_target_ids.value());
    }
  }
  void DidChangeScrollbarsHidden(ElementId, bool) override {}

  virtual void DidScrollOuterViewport(const gfx::PointF& scroll_offset) {
    num_outer_viewport_scrolls_++;
  }

  int num_outer_viewport_scrolls_ = 0;

 private:
  base::test::ScopedFeatureList feature_list_;
  base::WeakPtrFactory<LayerTreeHostScrollTest> weak_ptr_factory_{this};
};

class LayerTreeHostScrollTestScrollSimple : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestScrollSimple()
      : initial_scroll_(10, 20), second_scroll_(40, 5), scroll_amount_(2, -1) {}

  void BeginTest() override {
    SetScrollOffset(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                    initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  void UpdateLayerTreeHost() override {
    Layer* scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();
    if (!layer_tree_host()->SourceFrameNumber()) {
      EXPECT_POINTF_EQ(initial_scroll_,
                       GetTransformNode(scroll_layer)->scroll_offset());
    } else {
      EXPECT_POINTF_EQ(initial_scroll_ + scroll_amount_,
                       GetTransformNode(scroll_layer)->scroll_offset());

      // Pretend like Javascript updated the scroll position itself.
      SetScrollOffset(scroll_layer, second_scroll_);
    }
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* root = impl->active_tree()->root_layer();
    LayerImpl* scroll_layer =
        impl->active_tree()->OuterViewportScrollLayerForTesting();
    EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(scroll_layer));

    scroll_layer->SetBounds(
        gfx::Size(root->bounds().width() + 100, root->bounds().height() + 100));
    scroll_layer->ScrollBy(scroll_amount_);

    switch (impl->active_tree()->source_frame_number()) {
      case 0:
        EXPECT_POINTF_EQ(initial_scroll_, ScrollOffsetBase(scroll_layer));
        EXPECT_VECTOR2DF_EQ(scroll_amount_, ScrollDelta(scroll_layer));
        PostSetNeedsCommitToMainThread();
        break;
      case 1:
        EXPECT_POINTF_EQ(second_scroll_, ScrollOffsetBase(scroll_layer));
        EXPECT_VECTOR2DF_EQ(scroll_amount_, ScrollDelta(scroll_layer));
        EndTest();
        break;
    }
  }

  DrawResult PrepareToDrawOnThread(LayerTreeHostImpl* host_impl,
                                   FrameData* frame_data,
                                   DrawResult draw_result) override {
    EXPECT_TRUE(
        frame_data->damage_reasons.Has(DamageReason::kCompositorScroll));
    return LayerTreeHostScrollTest::PrepareToDrawOnThread(host_impl, frame_data,
                                                          draw_result);
  }

  void AfterTest() override { EXPECT_EQ(1, num_outer_viewport_scrolls_); }

 private:
  gfx::PointF initial_scroll_;
  gfx::PointF second_scroll_;
  gfx::Vector2dF scroll_amount_;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestScrollSimple);

class LayerTreeHostScrollTestScrollMultipleRedraw
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestScrollMultipleRedraw()
      : initial_scroll_(40, 10), scroll_amount_(-3, 17) {}

  void BeginTest() override {
    Layer* scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();
    scroll_layer_id_ = scroll_layer->id();
    SetScrollOffset(scroll_layer, initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  void CommitCompleteOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* layer_impl = impl->sync_tree()->LayerById(scroll_layer_id_);
    switch (impl->sync_tree()->source_frame_number()) {
      case 0:
        EXPECT_POINTF_EQ(initial_scroll_, CurrentScrollOffset(layer_impl));
        break;
      case 1:
      case 2:
        EXPECT_POINTF_EQ(initial_scroll_ + scroll_amount_ + scroll_amount_,
                         CurrentScrollOffset(layer_impl));
        break;
    }
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* scroll_layer = impl->active_tree()->LayerById(scroll_layer_id_);
    if (impl->active_tree()->source_frame_number() == 0 &&
        impl->SourceAnimationFrameNumberForTesting() == 1) {
      // First draw after first commit.
      EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(scroll_layer));
      scroll_layer->ScrollBy(scroll_amount_);
      EXPECT_VECTOR2DF_EQ(scroll_amount_, ScrollDelta(scroll_layer));

      EXPECT_POINTF_EQ(initial_scroll_, ScrollOffsetBase(scroll_layer));
      PostSetNeedsRedrawToMainThread();
    } else if (impl->active_tree()->source_frame_number() == 0 &&
               impl->SourceAnimationFrameNumberForTesting() == 2) {
      // Second draw after first commit.
      EXPECT_VECTOR2DF_EQ(ScrollDelta(scroll_layer), scroll_amount_);
      scroll_layer->ScrollBy(scroll_amount_);
      EXPECT_VECTOR2DF_EQ(scroll_amount_ + scroll_amount_,
                          ScrollDelta(scroll_layer));
      PostSetNeedsCommitToMainThread();
    } else if (impl->active_tree()->source_frame_number() == 1) {
      // Third or later draw after second commit.
      EXPECT_GE(impl->SourceAnimationFrameNumberForTesting(), 3u);
      EXPECT_POINTF_EQ(initial_scroll_ + scroll_amount_ + scroll_amount_,
                       CurrentScrollOffset(scroll_layer));
      EndTest();
    }
  }

  void AfterTest() override { EXPECT_EQ(1, num_outer_viewport_scrolls_); }

 private:
  gfx::PointF initial_scroll_;
  gfx::Vector2dF scroll_amount_;
  int scroll_layer_id_ = 0;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestScrollMultipleRedraw);

class LayerTreeHostScrollTestScrollAbortedCommit
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestScrollAbortedCommit()
      : initial_scroll_(50, 60),
        impl_scroll_(-3, 2),
        second_main_scroll_(14, -3),
        impl_scale_(2.f),
        num_will_begin_main_frames_(0),
        num_did_begin_main_frames_(0),
        num_will_commits_(0),
        num_did_commits_(0),
        num_impl_commits_(0) {}

  void BeginTest() override {
    SetScrollOffset(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                    initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();

    gfx::Size scroll_layer_bounds(200, 200);
    layer_tree_host()->OuterViewportScrollLayerForTesting()->SetBounds(
        scroll_layer_bounds);
    layer_tree_host()->SetPageScaleFactorAndLimits(1.f, 0.01f, 100.f);
  }

  void WillBeginMainFrame() override {
    num_will_begin_main_frames_++;
    Layer* root_scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();
    switch (num_will_begin_main_frames_) {
      case 1:
        // This will not be aborted because of the initial prop changes.
        EXPECT_EQ(0, num_outer_viewport_scrolls_);
        EXPECT_EQ(0, layer_tree_host()->SourceFrameNumber());
        EXPECT_POINTF_EQ(initial_scroll_,
                         CurrentScrollOffset(root_scroll_layer));
        EXPECT_EQ(1.f, layer_tree_host()->page_scale_factor());
        break;
      case 2:
        // This commit will be aborted, and another commit will be
        // initiated from the redraw.
        EXPECT_EQ(1, num_outer_viewport_scrolls_);
        EXPECT_EQ(1, layer_tree_host()->SourceFrameNumber());
        EXPECT_POINTF_EQ(initial_scroll_ + impl_scroll_,
                         CurrentScrollOffset(root_scroll_layer));
        EXPECT_EQ(impl_scale_, layer_tree_host()->page_scale_factor());
        PostSetNeedsRedrawToMainThread();
        break;
      case 3:
        // This commit will not be aborted because of the scroll change.
        EXPECT_EQ(2, num_outer_viewport_scrolls_);
        // The source frame number still increases even with the abort.
        EXPECT_EQ(2, layer_tree_host()->SourceFrameNumber());
        EXPECT_POINTF_EQ(initial_scroll_ + impl_scroll_ + impl_scroll_,
                         CurrentScrollOffset(root_scroll_layer));
        EXPECT_EQ(impl_scale_ * impl_scale_,
                  layer_tree_host()->page_scale_factor());
        SetScrollOffset(
            root_scroll_layer,
            CurrentScrollOffset(root_scroll_layer) + second_main_scroll_);
        break;
      case 4:
        // This commit will also be aborted.
        EXPECT_EQ(3, num_outer_viewport_scrolls_);
        EXPECT_EQ(3, layer_tree_host()->SourceFrameNumber());
        gfx::Vector2dF delta =
            impl_scroll_ + impl_scroll_ + impl_scroll_ + second_main_scroll_;
        EXPECT_POINTF_EQ(initial_scroll_ + delta,
                         CurrentScrollOffset(root_scroll_layer));

        // End the test by drawing to verify this commit is also aborted.
        PostSetNeedsRedrawToMainThread();
        break;
    }
  }

  void DidBeginMainFrame() override { num_did_begin_main_frames_++; }

  void WillCommit(const CommitState&) override { num_will_commits_++; }

  void DidCommit() override { num_did_commits_++; }

  void BeginCommitOnThread(LayerTreeHostImpl* impl) override {
    num_impl_commits_++;
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* root_scroll_layer =
        impl->active_tree()->OuterViewportScrollLayerForTesting();

    if (impl->active_tree()->source_frame_number() == 0 &&
        impl->SourceAnimationFrameNumberForTesting() == 1) {
      // First draw
      EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(root_scroll_layer));
      root_scroll_layer->ScrollBy(impl_scroll_);
      EXPECT_VECTOR2DF_EQ(impl_scroll_, ScrollDelta(root_scroll_layer));
      EXPECT_POINTF_EQ(initial_scroll_, ScrollOffsetBase(root_scroll_layer));

      EXPECT_EQ(1.f, impl->active_tree()->page_scale_delta());
      EXPECT_EQ(1.f, impl->active_tree()->current_page_scale_factor());
      impl->active_tree()->SetPageScaleOnActiveTree(impl_scale_);
      EXPECT_EQ(impl_scale_, impl->active_tree()->page_scale_delta());
      EXPECT_EQ(impl_scale_, impl->active_tree()->current_page_scale_factor());

      // To simplify the testing flow, don't redraw here, just commit.
      impl->SetNeedsCommit();
    } else if (impl->active_tree()->source_frame_number() == 0 &&
               impl->SourceAnimationFrameNumberForTesting() == 2) {
      // Test a second draw after an aborted commit.
      // The scroll/scale values should be baked into the offset/scale factor
      // since the main thread consumed but aborted the begin frame.
      EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(root_scroll_layer));
      root_scroll_layer->ScrollBy(impl_scroll_);
      EXPECT_VECTOR2DF_EQ(impl_scroll_, ScrollDelta(root_scroll_layer));
      EXPECT_POINTF_EQ(initial_scroll_ + impl_scroll_,
                       ScrollOffsetBase(root_scroll_layer));

      EXPECT_EQ(1.f, impl->active_tree()->page_scale_delta());
      EXPECT_EQ(impl_scale_, impl->active_tree()->current_page_scale_factor());
      impl->active_tree()->SetPageScaleOnActiveTree(impl_scale_ * impl_scale_);
      EXPECT_EQ(impl_scale_, impl->active_tree()->page_scale_delta());
      EXPECT_EQ(impl_scale_ * impl_scale_,
                impl->active_tree()->current_page_scale_factor());

      impl->SetNeedsCommit();
    } else if (impl->active_tree()->source_frame_number() == 1) {
      // Commit for source frame 1 is aborted.
      NOTREACHED();
    } else if (impl->active_tree()->source_frame_number() == 2 &&
               impl->SourceAnimationFrameNumberForTesting() == 3) {
      // Third draw after the second full commit.
      EXPECT_EQ(ScrollDelta(root_scroll_layer), gfx::Vector2dF());
      root_scroll_layer->ScrollBy(impl_scroll_);
      impl->SetNeedsCommit();
      EXPECT_VECTOR2DF_EQ(impl_scroll_, ScrollDelta(root_scroll_layer));
      gfx::Vector2dF delta = impl_scroll_ + impl_scroll_ + second_main_scroll_;
      EXPECT_POINTF_EQ(initial_scroll_ + delta,
                       ScrollOffsetBase(root_scroll_layer));
    } else if (impl->active_tree()->source_frame_number() == 2 &&
               impl->SourceAnimationFrameNumberForTesting() == 4) {
      // Final draw after the second aborted commit.
      EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(root_scroll_layer));
      gfx::Vector2dF delta =
          impl_scroll_ + impl_scroll_ + impl_scroll_ + second_main_scroll_;
      EXPECT_POINTF_EQ(initial_scroll_ + delta,
                       ScrollOffsetBase(root_scroll_layer));
      EndTest();
    } else {
      // Commit for source frame 3 is aborted.
      NOTREACHED();
    }
  }

  void AfterTest() override {
    EXPECT_EQ(3, num_outer_viewport_scrolls_);
    // Verify that the embedder sees aborted commits as real commits.
    EXPECT_EQ(4, num_will_begin_main_frames_);
    EXPECT_EQ(4, num_did_begin_main_frames_);
    EXPECT_EQ(4, num_will_commits_);
    EXPECT_EQ(4, num_did_commits_);
    // ...but the compositor thread only sees two real ones.
    EXPECT_EQ(2, num_impl_commits_);
  }

 private:
  gfx::PointF initial_scroll_;
  gfx::Vector2dF impl_scroll_;
  gfx::Vector2dF second_main_scroll_;
  float impl_scale_;
  int num_will_begin_main_frames_;
  int num_did_begin_main_frames_;
  int num_will_commits_;
  int num_did_commits_;
  int num_impl_commits_;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestScrollAbortedCommit);

class LayerTreeHostScrollTestFractionalScroll : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestFractionalScroll() : scroll_amount_(1.75, 0) {}

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();
    layer_tree_host()->SetPageScaleFactorAndLimits(1.f, 0.01f, 100.f);
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* scroll_layer =
        impl->active_tree()->OuterViewportScrollLayerForTesting();

    // Check that a fractional scroll delta is correctly accumulated over
    // multiple commits.
    switch (impl->active_tree()->source_frame_number()) {
      case 0:
        EXPECT_POINTF_EQ(gfx::PointF(), ScrollOffsetBase(scroll_layer));
        EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(scroll_layer));
        PostSetNeedsCommitToMainThread();
        break;
      case 1:
        EXPECT_VECTOR2DF_EQ(gfx::ToRoundedVector2d(scroll_amount_),
                            ScrollOffsetBase(scroll_layer).OffsetFromOrigin());
        EXPECT_VECTOR2DF_EQ(
            scroll_amount_ - gfx::ToRoundedVector2d(scroll_amount_),
            ScrollDelta(scroll_layer));
        PostSetNeedsCommitToMainThread();
        break;
      case 2:
        EXPECT_VECTOR2DF_EQ(
            gfx::ToRoundedVector2d(scroll_amount_ + scroll_amount_),
            ScrollOffsetBase(scroll_layer).OffsetFromOrigin());
        EXPECT_VECTOR2DF_EQ(
            scroll_amount_ + scroll_amount_ -
                gfx::ToRoundedVector2d(scroll_amount_ + scroll_amount_),
            ScrollDelta(scroll_layer));
        EndTest();
        break;
    }
    scroll_layer->ScrollBy(scroll_amount_);
  }

 private:
  gfx::Vector2dF scroll_amount_;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestFractionalScroll);

class LayerTreeHostScrollTestScrollSnapping : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestScrollSnapping() : scroll_amount_(1.75, 0) {}

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();

    scoped_refptr<Layer> container = Layer::Create();
    container->SetBounds(gfx::Size(100, 100));
    CopyProperties(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                   container.get());
    CreateTransformNode(container.get()).post_translation =
        gfx::Vector2dF(0.25, 0);
    CreateEffectNode(container.get()).render_surface_reason =
        RenderSurfaceReason::kTest;
    layer_tree_host()->root_layer()->AddChild(container);

    scroll_layer_ = Layer::Create();
    scroll_layer_->SetBounds(gfx::Size(200, 200));
    scroll_layer_->SetIsDrawable(true);
    scroll_layer_->SetElementId(
        LayerIdToElementIdForTesting(scroll_layer_->id()));
    CopyProperties(container.get(), scroll_layer_.get());
    CreateTransformNode(scroll_layer_.get());
    CreateScrollNode(scroll_layer_.get(), gfx::Size(100, 100));
    layer_tree_host()->root_layer()->AddChild(scroll_layer_);

    layer_tree_host()->SetPageScaleFactorAndLimits(1.f, 0.1f, 100.f);
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* scroll_layer =
        impl->active_tree()->LayerById(scroll_layer_->id());

    gfx::Transform translate;

    // Check that screen space transform of the scrollable layer is correctly
    // snapped to integers.
    switch (impl->active_tree()->source_frame_number()) {
      case 0:
        EXPECT_EQ(gfx::Transform(),
                  scroll_layer->draw_properties().screen_space_transform);
        PostSetNeedsCommitToMainThread();
        break;
      case 1:
        translate.Translate(-2, 0);
        EXPECT_EQ(translate,
                  scroll_layer->draw_properties().screen_space_transform);
        PostSetNeedsCommitToMainThread();
        break;
      case 2:
        translate.Translate(-4, 0);
        EXPECT_EQ(translate,
                  scroll_layer->draw_properties().screen_space_transform);
        EndTest();
        break;
    }
    scroll_layer->ScrollBy(scroll_amount_);
  }

 private:
  scoped_refptr<Layer> scroll_layer_;
  gfx::Vector2dF scroll_amount_;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestScrollSnapping);

class LayerTreeHostScrollTestCaseWithChild : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestCaseWithChild()
      : initial_offset_(10, 20),
        javascript_scroll_(40, 5),
        scroll_amount_(2, -1) {}

  void SetupTree() override {
    SetInitialDeviceScaleFactor(device_scale_factor_);
    SetInitialRootBounds(gfx::Size(10, 10));
    LayerTreeHostScrollTest::SetupTree();
    Layer* root_layer = layer_tree_host()->root_layer();
    Layer* root_scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();

    child_layer_ = Layer::Create();
    child_layer_->SetElementId(
        LayerIdToElementIdForTesting(child_layer_->id()));
    child_layer_->SetBounds(gfx::Size(110, 110));

    gfx::Vector2dF child_layer_offset;
    // Adjust the child layer horizontally so that scrolls will never hit it.
    if (scroll_child_layer_) {
      // Scrolls on the child layer will happen at 5, 5. If they are treated
      // like device pixels, and device scale factor is 2, then they will
      // be considered at 2.5, 2.5 in logical pixels, and will miss this layer.
      child_layer_offset = gfx::Vector2dF(5.f, 5.f);
    } else {
      child_layer_offset = gfx::Vector2dF(60.f, 5.f);
    }

    child_layer_->SetIsDrawable(true);
    child_layer_->SetHitTestable(true);
    child_layer_->SetElementId(
        LayerIdToElementIdForTesting(child_layer_->id()));
    child_layer_->SetBounds(root_scroll_layer->bounds());
    root_layer->AddChild(child_layer_);

    CopyProperties(root_scroll_layer, child_layer_.get());
    CreateTransformNode(child_layer_.get()).post_translation =
        child_layer_offset;
    CreateScrollNode(child_layer_.get(), root_layer->bounds());

    if (scroll_child_layer_) {
      expected_scroll_layer_ = child_layer_.get();
      expected_no_scroll_layer_ = root_scroll_layer;
    } else {
      expected_scroll_layer_ = root_scroll_layer;
      expected_no_scroll_layer_ = child_layer_.get();
    }

    SetScrollOffset(expected_scroll_layer_, initial_offset_);
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void DidCompositorScroll(
      ElementId element_id,
      const gfx::PointF& offset,
      ScrollSourceType type,
      const std::optional<TargetSnapAreaElementIds>& snap_target_ids) override {
    LayerTreeHostScrollTest::DidCompositorScroll(element_id, offset, type,
                                                 snap_target_ids);
    if (element_id == expected_scroll_layer_->element_id()) {
      final_scroll_offset_ = CurrentScrollOffset(expected_scroll_layer_);
      EXPECT_EQ(offset, final_scroll_offset_);
      EXPECT_EQ(element_id, expected_scroll_layer_->element_id());
    } else {
      EXPECT_TRUE(offset.IsOrigin());
    }
  }

  void UpdateLayerTreeHost() override {
    EXPECT_POINTF_EQ(gfx::PointF(),
                     CurrentScrollOffset(expected_no_scroll_layer_));

    switch (layer_tree_host()->SourceFrameNumber()) {
      case 0:
        EXPECT_POINTF_EQ(initial_offset_,
                         CurrentScrollOffset(expected_scroll_layer_));
        break;
      case 1:
        EXPECT_POINTF_EQ(initial_offset_ + scroll_amount_,
                         CurrentScrollOffset(expected_scroll_layer_));

        // Pretend like Javascript updated the scroll position itself.
        SetScrollOffset(expected_scroll_layer_, javascript_scroll_);
        break;
      case 2:
        EXPECT_POINTF_EQ(javascript_scroll_ + scroll_amount_,
                         CurrentScrollOffset(expected_scroll_layer_));
        break;
    }
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* inner_scroll =
        impl->active_tree()->InnerViewportScrollLayerForTesting();
    LayerImpl* root_scroll_layer_impl =
        impl->active_tree()->OuterViewportScrollLayerForTesting();
    LayerImpl* child_layer_impl =
        root_scroll_layer_impl->layer_tree_impl()->LayerById(
            child_layer_->id());

    LayerImpl* expected_scroll_layer_impl = nullptr;
    LayerImpl* expected_no_scroll_layer_impl = nullptr;
    if (scroll_child_layer_) {
      expected_scroll_layer_impl = child_layer_impl;
      expected_no_scroll_layer_impl = root_scroll_layer_impl;
    } else {
      expected_scroll_layer_impl = root_scroll_layer_impl;
      expected_no_scroll_layer_impl = child_layer_impl;
    }

    EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(inner_scroll));
    EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(),
                        ScrollDelta(expected_no_scroll_layer_impl));

    // Ensure device scale factor matches the active tree.
    EXPECT_EQ(device_scale_factor_, impl->active_tree()->device_scale_factor());
    switch (impl->active_tree()->source_frame_number()) {
      case 0: {
        // GESTURE scroll on impl thread.
        gfx::Point scroll_point = gfx::ToCeiledPoint(
            gfx::PointF(-0.5f, -0.5f) +
            GetTransformNode(expected_scroll_layer_impl)->post_translation);
        InputHandler::ScrollStatus status = impl->GetInputHandler().ScrollBegin(
            BeginState(scroll_point, scroll_amount_).get(),
            ui::ScrollInputType::kTouchscreen);
        EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
        impl->GetInputHandler().ScrollUpdate(
            UpdateState(gfx::Point(), scroll_amount_));
        auto* scrolling_node = impl->CurrentlyScrollingNode();
        CHECK(scrolling_node);
        impl->GetInputHandler().ScrollEnd(/*should_snap=*/false, std::nullopt);
        CHECK(!impl->CurrentlyScrollingNode());

        // Check the scroll is applied as a delta.
        EXPECT_POINTF_EQ(initial_offset_,
                         ScrollOffsetBase(expected_scroll_layer_impl));
        EXPECT_VECTOR2DF_EQ(scroll_amount_,
                            ScrollDelta(expected_scroll_layer_impl));
        break;
      }
      case 1: {
        // WHEEL scroll on impl thread.
        gfx::Point scroll_point = gfx::ToCeiledPoint(
            gfx::PointF(0.5f, 0.5f) +
            GetTransformNode(expected_scroll_layer_impl)->post_translation);
        InputHandler::ScrollStatus status = impl->GetInputHandler().ScrollBegin(
            BeginState(scroll_point, scroll_amount_).get(),
            ui::ScrollInputType::kWheel);
        EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
        impl->GetInputHandler().ScrollUpdate(
            UpdateState(gfx::Point(), scroll_amount_));
        impl->GetInputHandler().ScrollEnd(/*should_snap=*/false, std::nullopt);

        // Check the scroll is applied as a delta.
        EXPECT_POINTF_EQ(javascript_scroll_,
                         ScrollOffsetBase(expected_scroll_layer_impl));
        EXPECT_VECTOR2DF_EQ(scroll_amount_,
                            ScrollDelta(expected_scroll_layer_impl));
        PostSetNeedsCommitToMainThread();
        break;
      }
      case 2:
        EXPECT_POINTF_EQ(javascript_scroll_ + scroll_amount_,
                         ScrollOffsetBase(expected_scroll_layer_impl));
        EXPECT_VECTOR2DF_EQ(gfx::Vector2d(),
                            ScrollDelta(expected_scroll_layer_impl));

        EndTest();
        break;
    }
  }

  void AfterTest() override {
    EXPECT_EQ(scroll_child_layer_ ? 0 : 2, num_outer_viewport_scrolls_);
    EXPECT_POINTF_EQ(javascript_scroll_ + scroll_amount_, final_scroll_offset_);

    expected_scroll_layer_ = nullptr;
    expected_no_scroll_layer_ = nullptr;
    LayerTreeHostScrollTest::AfterTest();
  }

 protected:
  float device_scale_factor_;
  bool scroll_child_layer_;

  gfx::PointF initial_offset_;
  gfx::PointF javascript_scroll_;
  gfx::Vector2d scroll_amount_;
  gfx::PointF final_scroll_offset_;

  scoped_refptr<Layer> child_layer_;
  raw_ptr<Layer> expected_scroll_layer_;
  raw_ptr<Layer> expected_no_scroll_layer_;
};

TEST_F(LayerTreeHostScrollTestCaseWithChild, DeviceScaleFactor1_ScrollChild) {
  device_scale_factor_ = 1.f;
  scroll_child_layer_ = true;
  RunTest(CompositorMode::THREADED);
}

TEST_F(LayerTreeHostScrollTestCaseWithChild, DeviceScaleFactor15_ScrollChild) {
  device_scale_factor_ = 1.5f;
  scroll_child_layer_ = true;
  RunTest(CompositorMode::THREADED);
}

TEST_F(LayerTreeHostScrollTestCaseWithChild, DeviceScaleFactor2_ScrollChild) {
  device_scale_factor_ = 2.f;
  scroll_child_layer_ = true;
  RunTest(CompositorMode::THREADED);
}

TEST_F(LayerTreeHostScrollTestCaseWithChild,
       DeviceScaleFactor1_ScrollRootScrollLayer) {
  device_scale_factor_ = 1.f;
  scroll_child_layer_ = false;
  RunTest(CompositorMode::THREADED);
}

TEST_F(LayerTreeHostScrollTestCaseWithChild,
       DeviceScaleFactor15_ScrollRootScrollLayer) {
  device_scale_factor_ = 1.5f;
  scroll_child_layer_ = false;
  RunTest(CompositorMode::THREADED);
}

TEST_F(LayerTreeHostScrollTestCaseWithChild,
       DeviceScaleFactor2_ScrollRootScrollLayer) {
  device_scale_factor_ = 2.f;
  scroll_child_layer_ = false;
  RunTest(CompositorMode::THREADED);
}

class LayerTreeHostScrollTestSimple : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestSimple()
      : initial_scroll_(10, 20),
        main_thread_scroll_(40, 5),
        impl_thread_scroll1_(2, -1),
        impl_thread_scroll2_(-3, 10) {}

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();
    layer_tree_host()->SetPageScaleFactorAndLimits(1.f, 0.01f, 100.f);
  }

  void BeginTest() override {
    SetScrollOffset(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                    initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  void UpdateLayerTreeHost() override {
    Layer* scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();
    if (!layer_tree_host()->SourceFrameNumber()) {
      EXPECT_POINTF_EQ(initial_scroll_, CurrentScrollOffset(scroll_layer));
    } else {
      EXPECT_POINTF_EQ(CurrentScrollOffset(scroll_layer),
                       initial_scroll_ + impl_thread_scroll1_);

      // Pretend like Javascript updated the scroll position itself with a
      // change of main_thread_scroll.
      SetScrollOffset(scroll_layer, initial_scroll_ + main_thread_scroll_ +
                                        impl_thread_scroll1_);
    }
  }

  void CommitCompleteOnThread(LayerTreeHostImpl* impl) override {
    // We force a second draw here of the first commit before activating
    // the second commit.
    if (impl->active_tree()->source_frame_number() == 0) {
      impl->SetNeedsRedraw(/*animation_only=*/false,
                           /*skip_if_inside_draw=*/false);
    }
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    if (impl->pending_tree()) {
      impl->SetNeedsRedraw(/*animation_only=*/false,
                           /*skip_if_inside_draw=*/false);
    }

    LayerImpl* root = impl->active_tree()->root_layer();
    LayerImpl* scroll_layer =
        impl->active_tree()->OuterViewportScrollLayerForTesting();
    LayerImpl* pending_root =
        impl->active_tree()->FindPendingTreeLayerById(root->id());

    switch (impl->active_tree()->source_frame_number()) {
      case 0:
        if (!impl->pending_tree()) {
          impl->BlockNotifyReadyToActivateForTesting(true);
          EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(scroll_layer));
          scroll_layer->ScrollBy(impl_thread_scroll1_);

          EXPECT_POINTF_EQ(initial_scroll_, ScrollOffsetBase(scroll_layer));
          EXPECT_VECTOR2DF_EQ(impl_thread_scroll1_, ScrollDelta(scroll_layer));
          PostSetNeedsCommitToMainThread();

          // CommitCompleteOnThread will trigger this function again
          // and cause us to take the else clause.
        } else {
          impl->BlockNotifyReadyToActivateForTesting(false);
          ASSERT_TRUE(pending_root);
          EXPECT_EQ(impl->pending_tree()->source_frame_number(), 1);

          scroll_layer->ScrollBy(impl_thread_scroll2_);
          EXPECT_POINTF_EQ(initial_scroll_, ScrollOffsetBase(scroll_layer));
          EXPECT_VECTOR2DF_EQ(impl_thread_scroll1_ + impl_thread_scroll2_,
                              ScrollDelta(scroll_layer));

          LayerImpl* pending_scroll_layer =
              impl->pending_tree()->OuterViewportScrollLayerForTesting();
          EXPECT_POINTF_EQ(
              initial_scroll_ + main_thread_scroll_ + impl_thread_scroll1_,
              ScrollOffsetBase(pending_scroll_layer));
          EXPECT_VECTOR2DF_EQ(impl_thread_scroll2_,
                              ScrollDelta(pending_scroll_layer));
        }
        break;
      case 1:
        EXPECT_FALSE(impl->pending_tree());
        EXPECT_POINTF_EQ(
            initial_scroll_ + main_thread_scroll_ + impl_thread_scroll1_,
            ScrollOffsetBase(scroll_layer));
        EXPECT_VECTOR2DF_EQ(impl_thread_scroll2_, ScrollDelta(scroll_layer));
        EndTest();
        break;
    }
  }

  void AfterTest() override { EXPECT_EQ(1, num_outer_viewport_scrolls_); }

 private:
  gfx::PointF initial_scroll_;
  gfx::Vector2dF main_thread_scroll_;
  gfx::Vector2dF impl_thread_scroll1_;
  gfx::Vector2dF impl_thread_scroll2_;
};

// This tests scrolling on the impl side which is only possible with a thread.
MULTI_THREAD_TEST_F(LayerTreeHostScrollTestSimple);

// This test makes sure that layers pick up scrolls that occur between
// beginning a commit and finishing a commit (aka scroll deltas not
// included in sent scroll delta) still apply to layers that don't
// push properties.
class LayerTreeHostScrollTestImplOnlyScroll : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestImplOnlyScroll()
      : initial_scroll_(20, 10), impl_thread_scroll_(-2, 3), impl_scale_(2.f) {}

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();
    layer_tree_host()->SetPageScaleFactorAndLimits(1.f, 0.01f, 100.f);
  }

  void BeginTest() override {
    SetScrollOffset(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                    initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  void WillCommit(const CommitState& commit_state) override {
    Layer* scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();
    switch (commit_state.source_frame_number) {
      case 0:
        EXPECT_TRUE(commit_state.layer_ids_that_should_push_properties.contains(
            scroll_layer->id()));
        break;
      case 1:
        // Even if this layer doesn't need push properties, it should
        // still pick up scrolls that happen on the active layer during
        // commit.
        EXPECT_FALSE(
            commit_state.layer_ids_that_should_push_properties.contains(
                scroll_layer->id()));
        break;
    }
  }

  void BeginCommitOnThread(LayerTreeHostImpl* impl) override {
    // Scroll after the 2nd commit has started.
    if (impl->active_tree()->source_frame_number() == 0) {
      LayerImpl* active_root = impl->active_tree()->root_layer();
      LayerImpl* active_scroll_layer =
          impl->active_tree()->OuterViewportScrollLayerForTesting();
      ASSERT_TRUE(active_root);
      ASSERT_TRUE(active_scroll_layer);
      active_scroll_layer->ScrollBy(impl_thread_scroll_);
      impl->active_tree()->SetPageScaleOnActiveTree(impl_scale_);
    }
  }

  void CommitCompleteOnThread(LayerTreeHostImpl* impl) override {
    // We force a second draw here of the first commit before activating
    // the second commit.
    LayerImpl* active_root = impl->active_tree()->root_layer();
    LayerImpl* active_scroll_layer =
        active_root ? impl->active_tree()->OuterViewportScrollLayerForTesting()
                    : nullptr;
    LayerImpl* pending_root = impl->pending_tree()->root_layer();
    LayerImpl* pending_scroll_layer =
        impl->pending_tree()->OuterViewportScrollLayerForTesting();

    ASSERT_TRUE(pending_root);
    ASSERT_TRUE(pending_scroll_layer);
    switch (impl->pending_tree()->source_frame_number()) {
      case 0:
        EXPECT_POINTF_EQ(initial_scroll_,
                         ScrollOffsetBase(pending_scroll_layer));
        EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(),
                            ScrollDelta(pending_scroll_layer));
        EXPECT_FALSE(active_root);
        break;
      case 1:
        // Even though the scroll happened during the commit, both layers
        // should have the appropriate scroll delta.
        EXPECT_POINTF_EQ(initial_scroll_,
                         ScrollOffsetBase(pending_scroll_layer));
        EXPECT_VECTOR2DF_EQ(impl_thread_scroll_,
                            ScrollDelta(pending_scroll_layer));
        ASSERT_TRUE(active_root);
        EXPECT_POINTF_EQ(initial_scroll_,
                         ScrollOffsetBase(active_scroll_layer));
        EXPECT_VECTOR2DF_EQ(impl_thread_scroll_,
                            ScrollDelta(active_scroll_layer));
        break;
      case 2:
        // On the next commit, this delta should have been sent and applied.
        EXPECT_POINTF_EQ(initial_scroll_ + impl_thread_scroll_,
                         ScrollOffsetBase(pending_scroll_layer));
        EXPECT_VECTOR2DF_EQ(gfx::Vector2d(), ScrollDelta(pending_scroll_layer));
        break;
    }

    // Ensure that the scroll-offsets on the TransformTree are consistent with
    // the synced scroll offsets, for the pending tree.
    if (!impl->pending_tree())
      return;

    LayerImpl* scroll_layer =
        impl->pending_tree()->OuterViewportScrollLayerForTesting();
    gfx::PointF scroll_offset = CurrentScrollOffset(scroll_layer);
    int transform_index = scroll_layer->transform_tree_index();
    gfx::PointF transform_tree_scroll_offset = impl->pending_tree()
                                                   ->property_trees()
                                                   ->transform_tree()
                                                   .Node(transform_index)
                                                   .scroll_offset();
    EXPECT_EQ(scroll_offset, transform_tree_scroll_offset);
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    if (impl->pending_tree()) {
      impl->SetNeedsRedraw(/*animation_only=*/false,
                           /*skip_if_inside_draw=*/false);
    }

    LayerImpl* scroll_layer =
        impl->active_tree()->OuterViewportScrollLayerForTesting();

    switch (impl->active_tree()->source_frame_number()) {
      case 0:
        EXPECT_POINTF_EQ(initial_scroll_, ScrollOffsetBase(scroll_layer));
        EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(scroll_layer));
        EXPECT_EQ(1.f, impl->active_tree()->page_scale_delta());
        EXPECT_EQ(1.f, impl->active_tree()->current_page_scale_factor());
        PostSetNeedsCommitToMainThread();
        break;
      case 1:
        EXPECT_POINTF_EQ(initial_scroll_, ScrollOffsetBase(scroll_layer));
        EXPECT_VECTOR2DF_EQ(impl_thread_scroll_, ScrollDelta(scroll_layer));
        EXPECT_EQ(impl_scale_, impl->active_tree()->page_scale_delta());
        EXPECT_EQ(impl_scale_,
                  impl->active_tree()->current_page_scale_factor());
        PostSetNeedsCommitToMainThread();
        break;
      case 2:
        EXPECT_EQ(1.f, impl->active_tree()->page_scale_delta());
        EXPECT_EQ(impl_scale_,
                  impl->active_tree()->current_page_scale_factor());
        EndTest();
        break;
    }
  }

 private:
  gfx::PointF initial_scroll_;
  gfx::Vector2dF impl_thread_scroll_;
  float impl_scale_;
};

// This tests scrolling on the impl side which is only possible with a thread.
MULTI_THREAD_TEST_F(LayerTreeHostScrollTestImplOnlyScroll);

// This test simulates scrolling on the impl thread such that it starts a scroll
// animation. It ensures that RequestScrollAnimationEndNotification() correctly
// notifies the callback after the animation ends.
class SmoothScrollAnimationEndNotification : public LayerTreeHostScrollTest {
 public:
  SmoothScrollAnimationEndNotification() = default;

  void InitializeSettings(LayerTreeSettings* settings) override {
    LayerTreeHostScrollTest::InitializeSettings(settings);
    settings->enable_smooth_scroll = true;
  }

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();

    Layer* root_layer = layer_tree_host()->root_layer();
    Layer* root_scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();

    child_layer_ = Layer::Create();
    child_layer_->SetElementId(
        LayerIdToElementIdForTesting(child_layer_->id()));

    child_layer_->SetIsDrawable(true);
    child_layer_->SetHitTestable(true);
    child_layer_->SetElementId(
        LayerIdToElementIdForTesting(child_layer_->id()));
    child_layer_->SetBounds(root_scroll_layer->bounds());
    root_layer->AddChild(child_layer_);

    CopyProperties(root_scroll_layer, child_layer_.get());
    CreateTransformNode(child_layer_.get());
    CreateScrollNode(child_layer_.get(), root_layer->bounds());
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void WillCommit(const CommitState&) override {
    if (TestEnded())
      return;
    // Keep the test committing (otherwise the early out for no update
    // will stall the test).
    layer_tree_host()->SetNeedsCommit();
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* host_impl) override {
    if (host_impl->active_tree()->source_frame_number() < 0)
      return;

    if (host_impl->active_tree()->source_frame_number() == 0) {
      const gfx::Point scroll_point(10, 10);
      const gfx::Vector2dF scroll_amount(350, -350);
      {
        auto scroll_state = BeginState(scroll_point, scroll_amount);
        scroll_state->data()->delta_granularity =
            ui::ScrollGranularity::kScrollByPixel;
        InputHandler::ScrollStatus status =
            host_impl->GetInputHandler().ScrollBegin(
                scroll_state.get(), ui::ScrollInputType::kWheel);
        EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
      }
      {
        auto scroll_state = UpdateState(scroll_point, scroll_amount);
        scroll_state.data()->delta_granularity =
            ui::ScrollGranularity::kScrollByPixel;
        host_impl->GetInputHandler().ScrollUpdate(scroll_state);

        EXPECT_TRUE(
            host_impl->mutator_host()->HasImplOnlyScrollAnimatingElement());
      }
    } else if (!scroll_end_requested_) {
      host_impl->GetInputHandler().ScrollEnd(/*should_snap=*/false,
                                             std::nullopt);
      scroll_end_requested_ = true;
    }
    PostSetNeedsCommitToMainThread();
  }

  void UpdateLayerTreeHost() override {
    if (scroll_animation_started_)
      return;

    if (layer_tree_host()->HasCompositorDrivenScrollAnimationForTesting()) {
      scroll_animation_started_ = true;
      layer_tree_host()->RequestScrollAnimationEndNotification(
          base::BindOnce(&SmoothScrollAnimationEndNotification::OnScrollEnd,
                         base::Unretained(this)));
    }
  }

  void AfterTest() override {
    EXPECT_TRUE(scroll_end_requested_);
    EXPECT_TRUE(scroll_animation_started_);
    EXPECT_TRUE(scroll_animation_ended_);
  }

 private:
  void OnScrollEnd() {
    scroll_animation_ended_ = true;
    EndTest();
  }

  scoped_refptr<Layer> child_layer_;

  bool scroll_end_requested_ = false;
  bool scroll_animation_started_ = false;
  bool scroll_animation_ended_ = false;
};

MULTI_THREAD_TEST_F(SmoothScrollAnimationEndNotification);

void DoGestureScroll(LayerTreeHostImpl* host_impl,
                     gfx::Vector2dF offset,
                     ElementId scroller_element_id,
                     bool require_found_target = true) {
  ScrollStateData begin_scroll_state_data;
  begin_scroll_state_data.set_current_native_scrolling_element(
      scroller_element_id);
  begin_scroll_state_data.delta_x_hint = offset.x();
  begin_scroll_state_data.delta_y_hint = offset.y();
  std::unique_ptr<ScrollState> begin_scroll_state =
      std::make_unique<ScrollState>(begin_scroll_state_data);
  auto scroll_status = host_impl->GetInputHandler().ScrollBegin(
      begin_scroll_state.get(), ui::ScrollInputType::kTouchscreen);
  EXPECT_EQ(ScrollThread::kScrollOnImplThread, scroll_status.thread);
  auto* scrolling_node = host_impl->CurrentlyScrollingNode();
  EXPECT_TRUE(scrolling_node);
  if (require_found_target) {
    EXPECT_EQ(scrolling_node->element_id, scroller_element_id);
  }

  ScrollStateData update_scroll_state_data;
  update_scroll_state_data.delta_x = offset.x();
  update_scroll_state_data.delta_y = offset.y();
  host_impl->GetInputHandler().ScrollUpdate(
      ScrollState(update_scroll_state_data));

  host_impl->GetInputHandler().ScrollEnd(/*should_snap=*/true, std::nullopt);
}

// This test simulates scrolling on the impl thread such that snapping occurs
// and ensures that the target snap area element ids are sent back to the main
// thread.
class LayerTreeHostScrollTestImplOnlyScrollSnap
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestImplOnlyScrollSnap()
      : initial_scroll_(100, 100),
        impl_thread_scroll_(350, 350),
        snap_area_id_(ElementId(10)) {}

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();

    Layer* root = layer_tree_host()->root_layer();
    container_ = Layer::Create();
    scroller_ = Layer::Create();
    scroller_element_id_ = LayerIdToElementIdForTesting(scroller_->id());
    scroller_->SetElementId(scroller_element_id_);

    container_->SetBounds(gfx::Size(100, 100));
    CopyProperties(root, container_.get());
    root->AddChild(container_);

    scroller_->SetBounds(gfx::Size(1000, 1000));
    CopyProperties(container_.get(), scroller_.get());
    CreateTransformNode(scroller_.get());

    // Set up a snap area.
    snap_area_ = Layer::Create();
    snap_area_->SetBounds(gfx::Size(50, 50));
    snap_area_->SetPosition(gfx::PointF(500, 500));
    CopyProperties(scroller_.get(), snap_area_.get());
    scroller_->AddChild(snap_area_);
    SnapAreaData snap_area_data(ScrollSnapAlign(SnapAlignment::kStart),
                                gfx::RectF(500, 500, 100, 100),
                                SnapStop::kNormal, false, snap_area_id_);

    // Set up snap container data.
    SnapContainerData snap_container_data(
        ScrollSnapType(false, SnapAxis::kBoth, SnapStrictness::kMandatory),
        gfx::RectF(0, 0, 100, 100), gfx::PointF(900, 900));
    snap_container_data.AddSnapAreaData(snap_area_data);
    CreateScrollNode(scroller_.get(), container_->bounds())
        .snap_container_data = snap_container_data;

    root->AddChild(scroller_);
  }

  void BeginTest() override {
    SetScrollOffset(scroller_.get(), initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  // The animations states are updated before this call.
  void WillSendBeginMainFrameOnThread(LayerTreeHostImpl* host_impl) override {
    if (host_impl->active_tree()->source_frame_number() < 0)
      return;

    // Perform a scroll such that a snap target is found. This will get pushed
    // to the main thread on the next BeginMainFrame.
    if (!scrolled_) {
      scrolled_ = true;
      LayerImpl* scroller_impl =
          host_impl->active_tree()->LayerById(scroller_->id());

      DoGestureScroll(host_impl, impl_thread_scroll_, scroller_element_id_);

      EXPECT_TRUE(host_impl->GetInputHandler().animating_for_snap_for_testing(
          scroller_element_id_));
      EXPECT_VECTOR2DF_EQ(impl_thread_scroll_, ScrollDelta(scroller_impl));
    } else {
      snap_animation_finished_ =
          !host_impl->GetInputHandler().animating_for_snap_for_testing(
              scroller_element_id_);
    }
  }

  void UpdateLayerTreeHost() override {
    const ScrollNode& scroller_node =
        layer_tree_host()->property_trees()->scroll_tree().Node(
            scroller_->scroll_tree_index());
    auto snap_target_ids =
        scroller_node.snap_container_data.value().GetTargetSnapAreaElementIds();
    if (layer_tree_host()->SourceFrameNumber() == 0) {
      // On the first BeginMainFrame scrolling has not happened yet.
      // Check that the scroll offset and scroll snap targets are at the initial
      // values on the main thread.
      EXPECT_POINTF_EQ(initial_scroll_, CurrentScrollOffset(scroller_.get()));
    }
    if (snap_animation_finished_) {
      // After a snap target is set on the impl thread, the snap targets should
      // be pushed to the main thread.
      EXPECT_EQ(snap_target_ids,
                TargetSnapAreaElementIds(snap_area_id_, snap_area_id_));
      ready_to_end_ = true;
    } else {
      EXPECT_EQ(snap_target_ids, TargetSnapAreaElementIds());
    }
  }

  void DidCommitAndDrawFrame() override {
    if (ready_to_end_) {
      EndTest();
    }
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* host_impl) override {
    if (!snap_animation_finished_) {
      PostSetNeedsCommitToMainThread();
    }
  }

 private:
  scoped_refptr<Layer> container_;
  scoped_refptr<Layer> scroller_;
  scoped_refptr<Layer> snap_area_;

  gfx::PointF initial_scroll_;
  gfx::Vector2dF impl_thread_scroll_;

  ElementId scroller_element_id_;
  ElementId snap_area_id_;

  bool scrolled_ = false;
  bool snap_animation_finished_ = false;
  bool ready_to_end_ = false;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestImplOnlyScrollSnap);

// This test simulates scrolling on the impl thread such that 2 impl-only
// scrolls occur between main frames. It ensures that the snap target ids will
// be synced from impl to main for both snapped scrolling nodes.
class LayerTreeHostScrollTestImplOnlyMultipleScrollSnap
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestImplOnlyMultipleScrollSnap()
      : initial_scroll_(100, 100),
        // Scroll to the boundary so that an animation is not created when
        // snapping to allow 2 scrolls between main frames.
        impl_thread_scroll_a_(400, 400),
        impl_thread_scroll_b_(400, 400),
        snap_area_a_id_(ElementId(10)),
        snap_area_b_id_(ElementId(20)) {}

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();

    Layer* root = layer_tree_host()->root_layer();
    container_ = Layer::Create();
    scroller_a_ = Layer::Create();
    scroller_b_ = Layer::Create();
    scroller_a_element_id_ = LayerIdToElementIdForTesting(scroller_a_->id());
    scroller_a_->SetElementId(scroller_a_element_id_);
    scroller_b_element_id_ = LayerIdToElementIdForTesting(scroller_b_->id());
    scroller_b_->SetElementId(scroller_b_element_id_);

    container_->SetBounds(gfx::Size(100, 100));
    CopyProperties(root, container_.get());
    root->AddChild(container_);

    scroller_a_->SetBounds(gfx::Size(1000, 1000));
    CopyProperties(container_.get(), scroller_a_.get());
    CreateTransformNode(scroller_a_.get());
    scroller_b_->SetBounds(gfx::Size(1000, 1000));
    CopyProperties(container_.get(), scroller_b_.get());
    CreateTransformNode(scroller_b_.get());

    // Set up snap areas.
    snap_area_a_ = Layer::Create();
    snap_area_a_->SetBounds(gfx::Size(50, 50));
    snap_area_a_->SetPosition(gfx::PointF(500, 500));
    CopyProperties(scroller_a_.get(), snap_area_a_.get());
    scroller_a_->AddChild(snap_area_a_);
    SnapAreaData snap_area_data_a(ScrollSnapAlign(SnapAlignment::kStart),
                                  gfx::RectF(500, 500, 100, 100),
                                  SnapStop::kNormal, false, snap_area_a_id_);

    snap_area_b_ = Layer::Create();
    snap_area_b_->SetBounds(gfx::Size(50, 50));
    snap_area_b_->SetPosition(gfx::PointF(500, 500));
    CopyProperties(scroller_b_.get(), snap_area_b_.get());
    scroller_b_->AddChild(snap_area_b_);
    SnapAreaData snap_area_data_b(ScrollSnapAlign(SnapAlignment::kStart),
                                  gfx::RectF(500, 500, 100, 100),
                                  SnapStop::kNormal, false, snap_area_b_id_);

    // Set up snap container data.
    SnapContainerData snap_container_data_a(
        ScrollSnapType(false, SnapAxis::kBoth, SnapStrictness::kMandatory),
        gfx::RectF(0, 0, 100, 100), gfx::PointF(900, 900));
    snap_container_data_a.AddSnapAreaData(snap_area_data_a);
    CreateScrollNode(scroller_a_.get(), container_->bounds())
        .snap_container_data = snap_container_data_a;

    // Set up snap container data.
    SnapContainerData snap_container_data_b(
        ScrollSnapType(false, SnapAxis::kBoth, SnapStrictness::kMandatory),
        gfx::RectF(0, 0, 100, 100), gfx::PointF(900, 900));
    snap_container_data_b.AddSnapAreaData(snap_area_data_b);
    CreateScrollNode(scroller_b_.get(), container_->bounds())
        .snap_container_data = snap_container_data_b;

    root->AddChild(scroller_a_);
    root->AddChild(scroller_b_);
  }

  void BeginTest() override {
    SetScrollOffset(scroller_a_.get(), initial_scroll_);
    SetScrollOffset(scroller_b_.get(), initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  void UpdateLayerTreeHost() override {
    const ScrollNode* scroller_node_a =
        &layer_tree_host()->property_trees()->scroll_tree().Node(
            scroller_a_->scroll_tree_index());
    const ScrollNode* scroller_node_b =
        &layer_tree_host()->property_trees()->scroll_tree().Node(
            scroller_b_->scroll_tree_index());
    auto snap_target_ids_a = scroller_node_a->snap_container_data.value()
                                 .GetTargetSnapAreaElementIds();
    auto snap_target_ids_b = scroller_node_b->snap_container_data.value()
                                 .GetTargetSnapAreaElementIds();
    if (layer_tree_host()->SourceFrameNumber() == 0) {
      // On the first BeginMainFrame scrolling has not happened yet.
      // Check that the scroll offset and scroll snap targets are at the initial
      // values on the main thread.
      EXPECT_EQ(snap_target_ids_a, TargetSnapAreaElementIds());
      EXPECT_EQ(snap_target_ids_b, TargetSnapAreaElementIds());
      EXPECT_POINTF_EQ(initial_scroll_, CurrentScrollOffset(scroller_a_.get()));
      EXPECT_POINTF_EQ(initial_scroll_, CurrentScrollOffset(scroller_b_.get()));
    } else {
      // When scrolling happens on the impl thread, the snap targets of the
      // scrolled layers should be pushed to the main thread.
      EXPECT_EQ(snap_target_ids_a,
                TargetSnapAreaElementIds(snap_area_a_id_, snap_area_a_id_));
      EXPECT_EQ(snap_target_ids_b,
                TargetSnapAreaElementIds(snap_area_b_id_, snap_area_b_id_));
      EndTest();
    }
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* host_impl) override {
    // Perform scrolls such that a snap target is found. These will get pushed
    // to the main thread on the next BeginMainFrame.
    if (host_impl->active_tree()->source_frame_number() == 0) {
      LayerImpl* scroller_impl_a =
          host_impl->active_tree()->LayerById(scroller_a_->id());
      LayerImpl* scroller_impl_b =
          host_impl->active_tree()->LayerById(scroller_b_->id());

      DoGestureScroll(host_impl, impl_thread_scroll_a_, scroller_a_element_id_);
      DoGestureScroll(host_impl, impl_thread_scroll_b_, scroller_b_element_id_);

      EXPECT_VECTOR2DF_EQ(impl_thread_scroll_a_, ScrollDelta(scroller_impl_a));
      EXPECT_VECTOR2DF_EQ(impl_thread_scroll_b_, ScrollDelta(scroller_impl_b));
    }
    PostSetNeedsCommitToMainThread();
  }

 private:
  scoped_refptr<Layer> container_;
  scoped_refptr<Layer> scroller_a_;
  scoped_refptr<Layer> scroller_b_;
  scoped_refptr<Layer> snap_area_a_;
  scoped_refptr<Layer> snap_area_b_;

  gfx::PointF initial_scroll_;
  gfx::Vector2dF impl_thread_scroll_a_;
  gfx::Vector2dF impl_thread_scroll_b_;

  ElementId scroller_a_element_id_;
  ElementId scroller_b_element_id_;
  ElementId snap_area_a_id_;
  ElementId snap_area_b_id_;
};

// TODO(crbug.com/40787490): Test is flaky on Chrome OS (both Ash and Lacros).
#if !BUILDFLAG(IS_CHROMEOS)
MULTI_THREAD_TEST_F(LayerTreeHostScrollTestImplOnlyMultipleScrollSnap);
#endif

class LayerTreeHostScrollTestScrollZeroMaxScrollOffset
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestScrollZeroMaxScrollOffset() = default;

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();

    // Add a sub-scroller to test ScrollBegin against. The outer viewport scroll
    // will be latched to for scrolling even if it doesn't have any scroll
    // extent in the given direction to support overscroll actions.
    scroller_ = Layer::Create();
    scroller_->SetIsDrawable(true);
    scroller_->SetHitTestable(true);
    scroller_->SetBounds(gfx::Size(200, 200));
    scroller_->SetElementId(LayerIdToElementIdForTesting(scroller_->id()));
    CopyProperties(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                   scroller_.get());
    CreateTransformNode(scroller_.get());
    CreateScrollNode(scroller_.get(),
                     layer_tree_host()->root_layer()->bounds());
    scroll_tree_index_ = scroller_->scroll_tree_index();
    layer_tree_host()->root_layer()->AddChild(scroller_.get());
  }

  void BeginTest() override { NextStep(); }

  void NextStep() {
    if (TestEnded())
      return;

    ++cur_step_;

    ScrollTree& scroll_tree =
        layer_tree_host()->property_trees()->scroll_tree_mutable();
    ScrollNode& scroll_node = scroll_tree.MutableNode(scroll_tree_index_);
    switch (cur_step_) {
      case 1:
        // Set max_scroll_offset = (100, 100).
        scroll_node.bounds = scroll_node.container_bounds;
        scroll_node.bounds.Enlarge(100, 100);
        break;
      case 2:
        // Set max_scroll_offset = (0, 0).
        scroll_node.bounds = scroll_node.container_bounds;
        break;
      case 3:
        // Set max_scroll_offset = (-1, -1).
        scroll_node.bounds = gfx::Size();
        break;
    }

    layer_tree_host()->SetNeedsCommit();
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    if (TestEnded())
      return;

    const ScrollTree& scroll_tree =
        impl->active_tree()->property_trees()->scroll_tree();
    const ScrollNode& scroll_node = scroll_tree.Node(scroll_tree_index_);

    ScrollStateData scroll_state_data;
    scroll_state_data.is_beginning = true;
    // The position has to be at (0, 0) since the viewport in this test has
    // bounds (1, 1).
    scroll_state_data.position_x = 0;
    scroll_state_data.position_y = 0;
    scroll_state_data.delta_x_hint = 10;
    scroll_state_data.delta_y_hint = 10;
    scroll_state_data.is_direct_manipulation = true;

    ScrollState scroll_state(scroll_state_data);
    InputHandler::ScrollStatus status = impl->GetInputHandler().ScrollBegin(
        &scroll_state, ui::ScrollInputType::kTouchscreen);
    EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread)
        << "In Frame " << impl->active_tree()->source_frame_number();

    switch (cur_step_) {
      case 1:
        // Since the scroller has scroll extend and is scrollable, we should
        // have targeted it.
        EXPECT_EQ(scroll_node.id, impl->CurrentlyScrollingNode()->id)
            << "In Frame 0";
        break;
      case 2:
        // Since the max_scroll_offset is (0, 0) - we shouldn't target it and
        // we should instead bubble up to the viewport.
        EXPECT_EQ(impl->OuterViewportScrollNode(),
                  impl->CurrentlyScrollingNode())
            << "In Frame 1";
        break;
      case 3:
        // Since the max_scroll_offset is (-1, -1) - we shouldn't target it and
        // we should instead bubble up to the viewport.
        EXPECT_EQ(impl->OuterViewportScrollNode(),
                  impl->CurrentlyScrollingNode())
            << "In Frame 2";
        EndTest();
        break;
    }
    impl->GetInputHandler().ScrollEnd(/*should_snap=*/false, std::nullopt);
    MainThreadTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &LayerTreeHostScrollTestScrollZeroMaxScrollOffset::NextStep,
            base::Unretained(this)));
  }

 private:
  int cur_step_ = 0;
  int scroll_tree_index_ = kInvalidPropertyNodeId;
  scoped_refptr<Layer> scroller_;
};

SINGLE_AND_MULTI_THREAD_TEST_F(
    LayerTreeHostScrollTestScrollZeroMaxScrollOffset);

class LayerTreeHostScrollTestScrollNonDrawnLayer
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestScrollNonDrawnLayer() = default;

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();
    layer_tree_host()->OuterViewportScrollLayerForTesting()->SetIsDrawable(
        false);
    SetScrollOffset(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                    gfx::PointF(20.f, 20.f));
    layer_tree_host()
        ->OuterViewportScrollLayerForTesting()
        ->SetMainThreadScrollHitTestRegion(gfx::Rect(20, 20, 20, 20));
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    // Verify that the scroll layer's scroll offset is taken into account when
    // checking whether the screen space point is inside the non-fast
    // scrollable region.
    InputHandler::ScrollStatus status = impl->GetInputHandler().ScrollBegin(
        BeginState(gfx::Point(0, 0), gfx::Vector2dF(0, 1)).get(),
        ui::ScrollInputType::kTouchscreen);
    EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
    EXPECT_EQ(
        MainThreadHitTestReasons{
            MainThreadHitTestReason::kMainThreadScrollHitTestRegion},
        status.main_thread_hit_test_reasons);
    impl->GetInputHandler().ScrollEnd(/*should_snap=*/false, std::nullopt);

    status = impl->GetInputHandler().ScrollBegin(
        BeginState(gfx::Point(21, 21), gfx::Vector2dF(0, 1)).get(),
        ui::ScrollInputType::kTouchscreen);
    EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
    EXPECT_TRUE(status.main_thread_hit_test_reasons.empty());

    EndTest();
  }
};

SINGLE_AND_MULTI_THREAD_TEST_F(LayerTreeHostScrollTestScrollNonDrawnLayer);

class LayerTreeHostScrollTestImplScrollUnderMainThreadScrollingParent
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestImplScrollUnderMainThreadScrollingParent() {
    SetUseLayerLists();
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();
    GetScrollNode(layer_tree_host()->OuterViewportScrollLayerForTesting())
        ->main_thread_repaint_reasons = {
        MainThreadRepaintReason::kPreferNonCompositedScrolling};

    scroller_ = Layer::Create();
    scroller_->SetIsDrawable(true);
    scroller_->SetHitTestable(true);
    scroller_->SetBounds(gfx::Size(200, 200));
    scroller_->SetElementId(LayerIdToElementIdForTesting(scroller_->id()));
    CopyProperties(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                   scroller_.get());
    CreateTransformNode(scroller_.get());
    CreateScrollNode(scroller_.get(),
                     layer_tree_host()->root_layer()->bounds());
    scroll_tree_index_ = scroller_->scroll_tree_index();
    layer_tree_host()->root_layer()->AddChild(scroller_.get());
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    const ScrollTree& scroll_tree =
        impl->active_tree()->property_trees()->scroll_tree();
    const ScrollNode* scroller_scroll_node =
        &scroll_tree.Node(scroll_tree_index_);

    ScrollStateData scroll_state_data;
    scroll_state_data.is_beginning = true;
    // To hit the scroller, the position has to be at (0, 0) since the viewport
    // in this test has bounds (1, 1) and would otherwise clip the hit test.
    scroll_state_data.position_x = 0;
    scroll_state_data.position_y = 0;
    scroll_state_data.delta_x_hint = 10;
    scroll_state_data.delta_y_hint = 10;
    scroll_state_data.is_direct_manipulation = true;
    ScrollState scroll_state(scroll_state_data);

    // Scroll hitting the scroller layer.
    {
      InputHandler::ScrollStatus status = impl->GetInputHandler().ScrollBegin(
          &scroll_state, ui::ScrollInputType::kTouchscreen);
      EXPECT_EQ(impl->CurrentlyScrollingNode(), scroller_scroll_node);
      EXPECT_TRUE(status.main_thread_hit_test_reasons.empty());
      impl->GetInputHandler().ScrollEnd(/*should_snap=*/false, std::nullopt);
    }

    // Scroll hitting the viewport layer.
    {
      // A hit test outside the viewport should fallback to scrolling the
      // viewport.
      scroll_state.data()->position_y = 1000;

      InputHandler::ScrollStatus status = impl->GetInputHandler().ScrollBegin(
          &scroll_state, ui::ScrollInputType::kTouchscreen);
      EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
      EXPECT_TRUE(status.main_thread_hit_test_reasons.empty());
      EXPECT_EQ(impl->CurrentlyScrollingNode(),
                impl->OuterViewportScrollNode());
      impl->GetInputHandler().ScrollEnd(/*should_snap=*/false, std::nullopt);
    }

    EndTest();
  }

 private:
  scoped_refptr<Layer> scroller_;
  int scroll_tree_index_ = kInvalidPropertyNodeId;
};

// This test is flaky in the single threaded configuration, only on the
// chromeos-amd64-generic-rel bot. https://crbug.com/1093078.
#if BUILDFLAG(IS_CHROMEOS)
// SINGLE_THREAD_TEST_F(
//    LayerTreeHostScrollTestImplScrollUnderMainThreadScrollingParent);
MULTI_THREAD_TEST_F(
    LayerTreeHostScrollTestImplScrollUnderMainThreadScrollingParent);
#else
SINGLE_AND_MULTI_THREAD_TEST_F(
    LayerTreeHostScrollTestImplScrollUnderMainThreadScrollingParent);
#endif

class ThreadCheckingInputHandlerClient : public InputHandlerClient {
 public:
  ThreadCheckingInputHandlerClient(base::SingleThreadTaskRunner* runner,
                                   bool* received_stop_flinging)
      : task_runner_(runner), received_stop_flinging_(received_stop_flinging) {}

  void WillShutdown() override {
    if (!received_stop_flinging_)
      ADD_FAILURE() << "WillShutdown() called before fling stopped";
  }

  void Animate(base::TimeTicks time) override {
    if (!task_runner_->BelongsToCurrentThread())
      ADD_FAILURE() << "Animate called on wrong thread";
  }

  void ReconcileElasticOverscrollAndRootScroll() override {
    if (!task_runner_->BelongsToCurrentThread()) {
      ADD_FAILURE() << "ReconcileElasticOverscrollAndRootScroll called on "
                    << "wrong thread";
    }
  }

  void SetPrefersReducedMotion(bool prefers_reduced_motion) override {}

  void UpdateRootLayerStateForSynchronousInputHandler(
      const gfx::PointF& total_scroll_offset,
      const gfx::PointF& max_scroll_offset,
      const gfx::SizeF& scrollable_size,
      float page_scale_factor,
      float min_page_scale_factor,
      float max_page_scale_factor) override {
    if (!task_runner_->BelongsToCurrentThread()) {
      ADD_FAILURE() << "UpdateRootLayerStateForSynchronousInputHandler called "
                    << " on wrong thread";
    }
  }

  void DeliverInputForBeginFrame(const viz::BeginFrameArgs& args) override {
    if (!task_runner_->BelongsToCurrentThread()) {
      ADD_FAILURE() << "DeliverInputForBeginFrame called on wrong thread";
    }
  }

  void DeliverInputForHighLatencyMode() override {
    if (!task_runner_->BelongsToCurrentThread()) {
      ADD_FAILURE() << "DeliverInputForHighLatencyMode called on wrong thread";
    }
  }

 private:
  raw_ptr<base::SingleThreadTaskRunner> task_runner_;
  raw_ptr<bool> received_stop_flinging_;
};

class LayerTreeHostScrollTestLayerStructureChange
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestLayerStructureChange()
      : scroll_destroy_whole_tree_(false) {}

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();
    Layer* root_layer = layer_tree_host()->root_layer();
    Layer* outer_scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();

    Layer* root_scroll_layer = CreateScrollLayer(outer_scroll_layer);
    Layer* sibling_scroll_layer = CreateScrollLayer(outer_scroll_layer);
    Layer* child_scroll_layer = CreateScrollLayer(root_scroll_layer);
    root_scroll_layer_id_ = root_scroll_layer->id();
    sibling_scroll_layer_id_ = sibling_scroll_layer->id();
    child_scroll_layer_id_ = child_scroll_layer->id();
    fake_content_layer_client_.set_bounds(root_layer->bounds());
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    switch (impl->active_tree()->source_frame_number()) {
      case 0:
        SetScrollOffsetDelta(
            impl->active_tree()->LayerById(root_scroll_layer_id_),
            gfx::Vector2dF(5, 5));
        SetScrollOffsetDelta(
            impl->active_tree()->LayerById(child_scroll_layer_id_),
            gfx::Vector2dF(5, 5));
        SetScrollOffsetDelta(
            impl->active_tree()->LayerById(sibling_scroll_layer_id_),
            gfx::Vector2dF(5, 5));
        PostSetNeedsCommitToMainThread();
        break;
      case 1:
        EndTest();
        break;
    }
  }

  void DidCompositorScroll(
      ElementId element_id,
      const gfx::PointF&,
      ScrollSourceType type,
      const std::optional<TargetSnapAreaElementIds>&) override {
    if (scroll_destroy_whole_tree_) {
      layer_tree_host()->SetRootLayer(nullptr);
      layer_tree_host()->property_trees()->clear();
      layer_tree_host()->RegisterViewportPropertyIds(ViewportPropertyIds());
      EndTest();
      return;
    }
    layer_tree_host()->LayerByElementId(element_id)->RemoveFromParent();
  }

 protected:
  Layer* CreateScrollLayer(Layer* parent) {
    scoped_refptr<PictureLayer> scroll_layer =
        PictureLayer::Create(&fake_content_layer_client_);
    scroll_layer->SetIsDrawable(true);
    scroll_layer->SetHitTestable(true);
    scroll_layer->SetElementId(
        LayerIdToElementIdForTesting(scroll_layer->id()));
    scroll_layer->SetBounds(gfx::Size(parent->bounds().width() + 100,
                                      parent->bounds().height() + 100));

    CopyProperties(parent, scroll_layer.get());
    CreateTransformNode(scroll_layer.get());
    CreateScrollNode(scroll_layer.get(), parent->bounds());
    layer_tree_host()->root_layer()->AddChild(scroll_layer);

    return scroll_layer.get();
  }

  static void SetScrollOffsetDelta(LayerImpl* layer_impl,
                                   const gfx::Vector2dF& delta) {
    if (layer_impl->layer_tree_impl()
            ->property_trees()
            ->scroll_tree_mutable()
            .SetScrollOffsetDeltaForTesting(layer_impl->element_id(), delta))
      layer_impl->layer_tree_impl()->DidUpdateScrollOffset(
          layer_impl->element_id(), /*pushed_from_main_or_pending_tree=*/false);
  }

  int root_scroll_layer_id_;
  int sibling_scroll_layer_id_;
  int child_scroll_layer_id_;

  FakeContentLayerClient fake_content_layer_client_;

  bool scroll_destroy_whole_tree_;
};

TEST_F(LayerTreeHostScrollTestLayerStructureChange, ScrollDestroyLayer) {
  RunTest(CompositorMode::THREADED);
}

TEST_F(LayerTreeHostScrollTestLayerStructureChange, ScrollDestroyWholeTree) {
  scroll_destroy_whole_tree_ = true;
  RunTest(CompositorMode::THREADED);
}

class LayerTreeHostScrollTestScrollMFBA : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestScrollMFBA()
      : initial_scroll_(10, 20),
        second_scroll_(40, 5),
        third_scroll_(20, 10),
        scroll_amount_(2, -1),
        num_commits_(0) {}

  void InitializeSettings(LayerTreeSettings* settings) override {
    LayerTreeHostScrollTest::InitializeSettings(settings);
    settings->main_frame_before_activation_enabled = true;
  }

  void BeginTest() override {
    SetScrollOffset(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                    initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  void ReadyToCommitOnThread(LayerTreeHostImpl* impl) override {
    switch (num_commits_) {
      case 1:
        // Ask for commit here because activation (and draw) will be blocked.
        impl->SetNeedsCommit();
        // Block activation after second commit until third commit is ready.
        impl->BlockNotifyReadyToActivateForTesting(true);
        break;
      case 2:
        // Unblock activation after third commit is ready.
        impl->BlockNotifyReadyToActivateForTesting(false);
        break;
    }
    num_commits_++;
  }

  void UpdateLayerTreeHost() override {
    Layer* scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();
    switch (layer_tree_host()->SourceFrameNumber()) {
      case 0:
        EXPECT_POINTF_EQ(initial_scroll_, CurrentScrollOffset(scroll_layer));
        break;
      case 1:
        EXPECT_POINTF_EQ(initial_scroll_ + scroll_amount_,
                         CurrentScrollOffset(scroll_layer));
        // Pretend like Javascript updated the scroll position itself.
        SetScrollOffset(scroll_layer, second_scroll_);
        break;
      case 2:
        // Third frame does not see a scroll delta because we only did one
        // scroll for the second and third frames.
        EXPECT_POINTF_EQ(second_scroll_, CurrentScrollOffset(scroll_layer));
        // Pretend like Javascript updated the scroll position itself.
        SetScrollOffset(scroll_layer, third_scroll_);
        break;
    }
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* scroll_layer =
        impl->active_tree()->OuterViewportScrollLayerForTesting();
    switch (impl->active_tree()->source_frame_number()) {
      case 0:
        EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(scroll_layer));
        EXPECT_POINTF_EQ(initial_scroll_, ScrollOffsetBase(scroll_layer));
        Scroll(impl);
        EXPECT_VECTOR2DF_EQ(scroll_amount_, ScrollDelta(scroll_layer));
        // Ask for commit after we've scrolled.
        impl->SetNeedsCommit();
        break;
      case 1:
        EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(), ScrollDelta(scroll_layer));
        EXPECT_POINTF_EQ(second_scroll_, ScrollOffsetBase(scroll_layer));
        Scroll(impl);
        EXPECT_VECTOR2DF_EQ(scroll_amount_, ScrollDelta(scroll_layer));
        break;
      case 2:
        // The scroll hasn't been consumed by the main thread.
        EXPECT_VECTOR2DF_EQ(scroll_amount_, ScrollDelta(scroll_layer));
        EXPECT_POINTF_EQ(third_scroll_, ScrollOffsetBase(scroll_layer));
        EndTest();
        break;
    }
  }

  void AfterTest() override {
    EXPECT_EQ(3, num_commits_);
    EXPECT_EQ(1, num_outer_viewport_scrolls_);
  }

 private:
  void Scroll(LayerTreeHostImpl* impl) {
    LayerImpl* root = impl->active_tree()->root_layer();
    LayerImpl* scroll_layer =
        impl->active_tree()->OuterViewportScrollLayerForTesting();

    scroll_layer->SetBounds(
        gfx::Size(root->bounds().width() + 100, root->bounds().height() + 100));
    scroll_layer->ScrollBy(scroll_amount_);
  }

  gfx::PointF initial_scroll_;
  gfx::PointF second_scroll_;
  gfx::PointF third_scroll_;
  gfx::Vector2dF scroll_amount_;
  int num_commits_;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestScrollMFBA);

class LayerTreeHostScrollTestScrollAbortedCommitMFBA
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestScrollAbortedCommitMFBA()
      : initial_scroll_(50, 60),
        impl_scroll_(-3, 2),
        second_main_scroll_(14, -3),
        num_will_begin_main_frames_(0),
        num_did_begin_main_frames_(0),
        num_will_commits_(0),
        num_did_commits_(0),
        num_impl_commits_(0),
        num_aborted_commits_(0),
        num_draws_(0) {}

  void InitializeSettings(LayerTreeSettings* settings) override {
    LayerTreeHostScrollTest::InitializeSettings(settings);
    settings->main_frame_before_activation_enabled = true;
  }

  void BeginTest() override {
    SetScrollOffset(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                    initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();

    gfx::Size scroll_layer_bounds(200, 200);
    layer_tree_host()->OuterViewportScrollLayerForTesting()->SetBounds(
        scroll_layer_bounds);
    layer_tree_host()->SetPageScaleFactorAndLimits(1.f, 0.01f, 100.f);
  }

  void WillBeginMainFrame() override {
    num_will_begin_main_frames_++;
    Layer* root_scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();
    switch (num_will_begin_main_frames_) {
      case 1:
        // This will not be aborted because of the initial prop changes.
        EXPECT_EQ(0, num_outer_viewport_scrolls_);
        EXPECT_EQ(0, layer_tree_host()->SourceFrameNumber());
        EXPECT_POINTF_EQ(initial_scroll_,
                         CurrentScrollOffset(root_scroll_layer));
        break;
      case 2:
        // This commit will not be aborted because of the scroll change.
        EXPECT_EQ(1, num_outer_viewport_scrolls_);
        EXPECT_EQ(1, layer_tree_host()->SourceFrameNumber());
        EXPECT_POINTF_EQ(initial_scroll_ + impl_scroll_,
                         CurrentScrollOffset(root_scroll_layer));
        SetScrollOffset(
            root_scroll_layer,
            CurrentScrollOffset(root_scroll_layer) + second_main_scroll_);
        break;
      case 3: {
        // This commit will be aborted.
        EXPECT_EQ(2, num_outer_viewport_scrolls_);
        // The source frame number still increases even with the abort.
        EXPECT_EQ(2, layer_tree_host()->SourceFrameNumber());
        gfx::Vector2dF delta =
            impl_scroll_ + impl_scroll_ + second_main_scroll_;
        EXPECT_POINTF_EQ(initial_scroll_ + delta,
                         CurrentScrollOffset(root_scroll_layer));
        break;
      }
      case 4: {
        // This commit will also be aborted.
        EXPECT_EQ(3, num_outer_viewport_scrolls_);
        EXPECT_EQ(3, layer_tree_host()->SourceFrameNumber());
        gfx::Vector2dF delta =
            impl_scroll_ + impl_scroll_ + impl_scroll_ + second_main_scroll_;
        EXPECT_POINTF_EQ(initial_scroll_ + delta,
                         CurrentScrollOffset(root_scroll_layer));
        break;
      }
    }
  }

  void DidBeginMainFrame() override { num_did_begin_main_frames_++; }

  void WillCommit(const CommitState&) override { num_will_commits_++; }

  void DidCommit() override { num_did_commits_++; }

  void BeginCommitOnThread(LayerTreeHostImpl* impl) override {
    switch (num_impl_commits_) {
      case 1:
        // Redraw so that we keep scrolling.
        impl->SetNeedsRedraw(/*animation_only=*/false,
                             /*skip_if_inside_draw=*/false);
        // Block activation until third commit is aborted.
        impl->BlockNotifyReadyToActivateForTesting(true);
        break;
    }
    num_impl_commits_++;
  }

  void BeginMainFrameAbortedOnThread(
      LayerTreeHostImpl* impl,
      CommitEarlyOutReason reason,
      bool /* did_sync_scroll_and_viewport */) override {
    switch (num_aborted_commits_) {
      case 0:
        EXPECT_EQ(2, num_impl_commits_);
        // Unblock activation when third commit is aborted.
        impl->BlockNotifyReadyToActivateForTesting(false);
        break;
      case 1:
        EXPECT_EQ(2, num_impl_commits_);
        // Redraw to end the test.
        impl->SetNeedsRedraw(/*animation_only=*/false,
                             /*skip_if_inside_draw=*/false);
        break;
    }
    num_aborted_commits_++;
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* root_scroll_layer =
        impl->active_tree()->OuterViewportScrollLayerForTesting();
    switch (impl->active_tree()->source_frame_number()) {
      case 0: {
        switch (num_impl_commits_) {
          case 1: {
            // First draw
            EXPECT_VECTOR2DF_EQ(gfx::Vector2dF(),
                                ScrollDelta(root_scroll_layer));
            root_scroll_layer->ScrollBy(impl_scroll_);
            EXPECT_VECTOR2DF_EQ(impl_scroll_, ScrollDelta(root_scroll_layer));
            EXPECT_POINTF_EQ(initial_scroll_,
                             ScrollOffsetBase(root_scroll_layer));
            impl->SetNeedsCommit();
            break;
          }
          case 2: {
            // Second draw but no new active tree because activation is blocked.
            EXPECT_VECTOR2DF_EQ(impl_scroll_, ScrollDelta(root_scroll_layer));
            root_scroll_layer->ScrollBy(impl_scroll_);
            EXPECT_VECTOR2DF_EQ(impl_scroll_ + impl_scroll_,
                                ScrollDelta(root_scroll_layer));
            EXPECT_POINTF_EQ(initial_scroll_,
                             ScrollOffsetBase(root_scroll_layer));
            // Ask for another commit (which will abort).
            impl->SetNeedsCommit();
            break;
          }
          default:
            NOTREACHED();
        }
        break;
      }
      case 1: {
        EXPECT_EQ(2, num_impl_commits_);
        // All scroll deltas so far should be consumed.
        EXPECT_EQ(gfx::Vector2dF(), ScrollDelta(root_scroll_layer));
        switch (num_aborted_commits_) {
          case 1: {
            root_scroll_layer->ScrollBy(impl_scroll_);
            EXPECT_VECTOR2DF_EQ(impl_scroll_, ScrollDelta(root_scroll_layer));
            gfx::Vector2dF prev_delta =
                impl_scroll_ + impl_scroll_ + second_main_scroll_;
            EXPECT_POINTF_EQ(initial_scroll_ + prev_delta,
                             ScrollOffsetBase(root_scroll_layer));
            // Ask for another commit (which will abort).
            impl->SetNeedsCommit();
            break;
          }
          case 2: {
            gfx::Vector2dF delta = impl_scroll_ + impl_scroll_ + impl_scroll_ +
                                   second_main_scroll_;
            EXPECT_POINTF_EQ(initial_scroll_ + delta,
                             ScrollOffsetBase(root_scroll_layer));
            // End test after second aborted commit (fourth commit request).
            EndTest();
            break;
          }
        }
        break;
      }
    }
    num_draws_++;
  }

  void AfterTest() override {
    EXPECT_EQ(3, num_outer_viewport_scrolls_);
    // Verify that the embedder sees aborted commits as real commits.
    EXPECT_EQ(4, num_will_begin_main_frames_);
    EXPECT_EQ(4, num_did_begin_main_frames_);
    EXPECT_EQ(4, num_will_commits_);
    EXPECT_EQ(4, num_did_commits_);
    // ...but the compositor thread only sees two real ones.
    EXPECT_EQ(2, num_impl_commits_);
    // ...and two aborted ones.
    EXPECT_EQ(2, num_aborted_commits_);
    // ...and four draws.
    EXPECT_EQ(4, num_draws_);
  }

 private:
  gfx::PointF initial_scroll_;
  gfx::Vector2dF impl_scroll_;
  gfx::Vector2dF second_main_scroll_;
  int num_will_begin_main_frames_;
  int num_did_begin_main_frames_;
  int num_will_commits_;
  int num_did_commits_;
  int num_impl_commits_;
  int num_aborted_commits_;
  int num_draws_;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestScrollAbortedCommitMFBA);

class MockInputHandlerClient : public InputHandlerClient {
 public:
  MockInputHandlerClient() = default;

  MOCK_METHOD0(ReconcileElasticOverscrollAndRootScroll, void());

  void WillShutdown() override {}
  void Animate(base::TimeTicks) override {}
  void SetPrefersReducedMotion(bool prefers_reduced_motion) override {}
  void UpdateRootLayerStateForSynchronousInputHandler(
      const gfx::PointF& total_scroll_offset,
      const gfx::PointF& max_scroll_offset,
      const gfx::SizeF& scrollable_size,
      float page_scale_factor,
      float min_page_scale_factor,
      float max_page_scale_factor) override {}
  void DeliverInputForBeginFrame(const viz::BeginFrameArgs& args) override {}
  void DeliverInputForHighLatencyMode() override {}
  void DeliverInputForDeadline() override {}
  void DidFinishImplFrame() override {}
  bool HasQueuedInput() const override { return false; }
  void SetScrollEventDispatchMode(
      InputHandlerClient::ScrollEventDispatchMode mode,
      double scroll_deadline_ratio) override {}
};

// This is a regression test, see crbug.com/639046.
class LayerTreeHostScrollTestElasticOverscroll
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestElasticOverscroll()
      : num_begin_main_frames_impl_thread_(0),
        scroll_elasticity_helper_(nullptr),
        num_begin_main_frames_main_thread_(0) {}

  void InitializeSettings(LayerTreeSettings* settings) override {
    LayerTreeHostScrollTest::InitializeSettings(settings);
    settings->enable_elastic_overscroll_on_root = true;
  }

  void BeginTest() override {
    DCHECK(HasImplThread());
    ImplThreadTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &LayerTreeHostScrollTestElasticOverscroll::BindInputHandler,
            base::Unretained(this), layer_tree_host()->GetDelegateForInput()));
    PostSetNeedsCommitToMainThread();
  }

  void BindInputHandler(base::WeakPtr<CompositorDelegateForInput> delegate) {
    DCHECK(task_runner_provider()->IsImplThread());
    base::WeakPtr<InputHandler> input_handler = InputHandler::Create(*delegate);
    input_handler->BindToClient(&input_handler_client_);
    scroll_elasticity_helper_ = input_handler->CreateScrollElasticityHelper();
    DCHECK(scroll_elasticity_helper_);
  }

  void ApplyViewportChanges(const ApplyViewportChangesArgs& args) override {
    DCHECK_NE(0, num_begin_main_frames_main_thread_)
        << "The first BeginMainFrame has no deltas to report";
    DCHECK_LT(num_begin_main_frames_main_thread_, 5);

    gfx::Vector2dF expected_elastic_overscroll =
        elastic_overscroll_test_cases_[num_begin_main_frames_main_thread_];
    current_elastic_overscroll_ += args.elastic_overscroll_delta;
    EXPECT_EQ(expected_elastic_overscroll, current_elastic_overscroll_);
    EXPECT_EQ(expected_elastic_overscroll,
              layer_tree_host()->elastic_overscroll());
  }

  void WillBeginMainFrame() override { num_begin_main_frames_main_thread_++; }

  void BeginMainFrameAbortedOnThread(
      LayerTreeHostImpl* host_impl,
      CommitEarlyOutReason reason,
      bool /* did_sync_scroll_and_viewport */) override {
    VerifyBeginMainFrameResultOnImplThread(host_impl, true);
  }

  void WillCommitCompleteOnThread(LayerTreeHostImpl* host_impl) override {
    VerifyBeginMainFrameResultOnImplThread(host_impl, false);
  }

  void VerifyBeginMainFrameResultOnImplThread(LayerTreeHostImpl* host_impl,
                                              bool begin_main_frame_aborted) {
    const ElementId inner_viewport_element_id =
        host_impl->InnerViewportScrollNode()
            ? host_impl->InnerViewportScrollNode()->element_id
            : ElementId{};
    gfx::Vector2dF expected_elastic_overscroll =
        elastic_overscroll_test_cases_[num_begin_main_frames_impl_thread_];
    EXPECT_EQ(
        expected_elastic_overscroll,
        scroll_elasticity_helper_->StretchAmount(inner_viewport_element_id));

    ++num_begin_main_frames_impl_thread_;
    gfx::Vector2dF next_test_case;
    if (num_begin_main_frames_impl_thread_ < 6) {
      next_test_case =
          elastic_overscroll_test_cases_[num_begin_main_frames_impl_thread_];
      PostSetNeedsCommitToMainThread();
    }

    switch (num_begin_main_frames_impl_thread_) {
      case 1:
        // The first BeginMainFrame hasn't been committed yet so we don't
        // have a viewport node to scroll.
        break;
      case 2:
        // The first BeginMainFrame is never aborted.
        EXPECT_FALSE(begin_main_frame_aborted);
        scroll_elasticity_helper_->SetStretchAmount(inner_viewport_element_id,
                                                    next_test_case);
        break;
      case 3:
        EXPECT_FALSE(begin_main_frame_aborted);
        scroll_elasticity_helper_->SetStretchAmount(inner_viewport_element_id,
                                                    next_test_case);
        break;
      case 4:
        EXPECT_FALSE(begin_main_frame_aborted);
        scroll_elasticity_helper_->SetStretchAmount(inner_viewport_element_id,
                                                    next_test_case);
        break;
      case 5:
        EXPECT_FALSE(begin_main_frame_aborted);
        scroll_elasticity_helper_->SetStretchAmount(inner_viewport_element_id,
                                                    next_test_case);
        break;
      case 6:
        EXPECT_FALSE(begin_main_frame_aborted);
        EndTest();
        break;
      default:
        NOTREACHED();
    }
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* host_impl) override {
    if (num_begin_main_frames_impl_thread_ == 6) {
      return;
    }
    const ElementId inner_viewport_element_id =
        host_impl->InnerViewportScrollNode()
            ? host_impl->InnerViewportScrollNode()->element_id
            : ElementId{};

    // Ensure that the elastic overscroll value on the active tree remains
    // unmodified after activation.
    gfx::Vector2dF expected_elastic_overscroll =
        elastic_overscroll_test_cases_[num_begin_main_frames_impl_thread_];
    EXPECT_EQ(
        expected_elastic_overscroll,
        scroll_elasticity_helper_->StretchAmount(inner_viewport_element_id));
  }

  void WillPrepareToDrawOnThread(LayerTreeHostImpl* host_impl) override {
    // The InputHandlerClient must receive a call to reconcile the overscroll
    // before each draw.
    EXPECT_CALL(input_handler_client_,
                ReconcileElasticOverscrollAndRootScroll())
        .Times(1);
  }

  DrawResult PrepareToDrawOnThread(LayerTreeHostImpl* host_impl,
                                   FrameData* frame_data,
                                   DrawResult draw_result) override {
    Mock::VerifyAndClearExpectations(&input_handler_client_);
    return draw_result;
  }

  void AfterTest() override {
    EXPECT_EQ(num_begin_main_frames_impl_thread_, 6);
    EXPECT_EQ(num_begin_main_frames_main_thread_, 6);
    gfx::Vector2dF expected_elastic_overscroll =
        elastic_overscroll_test_cases_[5];
    EXPECT_EQ(expected_elastic_overscroll, current_elastic_overscroll_);

    // Reset before LayerTreeHost destruction to avoid dangling pointer, since
    // InputHandler (which owns the helper) is destroyed first.
    scroll_elasticity_helper_ = nullptr;
    LayerTreeHostScrollTest::AfterTest();
  }

 private:
  // These values should be used on the impl thread only.
  int num_begin_main_frames_impl_thread_;
  MockInputHandlerClient input_handler_client_;
  raw_ptr<ScrollElasticityHelper> scroll_elasticity_helper_;

  // These values should be used on the main thread only.
  int num_begin_main_frames_main_thread_;
  gfx::Vector2dF current_elastic_overscroll_;

  const std::array<gfx::Vector2dF, 6> elastic_overscroll_test_cases_ = {
      gfx::Vector2dF(0, 0), gfx::Vector2dF(0, 0),   gfx::Vector2dF(5, 10),
      gfx::Vector2dF(5, 5), gfx::Vector2dF(-4, -5), gfx::Vector2dF(0, 0)};
};

// TODO(crbug.com/433308634): Crashes on fuchsia-x64-cast-receiver-rel
#if !BUILDFLAG(IS_FUCHSIA)
MULTI_THREAD_TEST_F(LayerTreeHostScrollTestElasticOverscroll);
#endif

// This test makes sure that the snap animation runs after the overscroll
// animation has finished.
class LayerTreeHostScrollTestSnapAfterElasticOverscroll
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestSnapAfterElasticOverscroll()
      : scroll_elasticity_helper_(nullptr),
        initial_scroll_(0, 100),
        impl_thread_scroll_(0, -200),
        snap_area_id_(ElementId(10)),
        num_begin_impl_frames_(0),
        snap_animation_finished_(false) {}

  void InitializeSettings(LayerTreeSettings* settings) override {
    LayerTreeHostScrollTest::InitializeSettings(settings);
    settings->enable_elastic_overscroll_on_root = true;
  }

  void SetupTree() override {
    SetInitialRootBounds(gfx::Size(1000, 1000));
    LayerTreeHostScrollTest::SetupTree();
    scroller_ = layer_tree_host()->OuterViewportScrollLayerForTesting();
    scroller_->SetBounds(gfx::Size(1000, 1000));
    scroller_element_id_ = scroller_->element_id();

    SnapAreaData snap_area_data(ScrollSnapAlign(SnapAlignment::kStart),
                                gfx::RectF(0, 100, 1000, 1000),
                                SnapStop::kNormal, false, snap_area_id_);
    SnapContainerData snap_container_data(
        ScrollSnapType(false, SnapAxis::kBoth, SnapStrictness::kMandatory),
        gfx::RectF(0, 0, 1000, 1000), gfx::PointF(0, 100));
    snap_container_data.AddSnapAreaData(snap_area_data);
    ScrollNode& scroller_node =
        layer_tree_host()->property_trees()->scroll_tree_mutable().MutableNode(
            scroller_->scroll_tree_index());
    scroller_node.snap_container_data = snap_container_data;
  }

  void BeginTest() override {
    DCHECK(HasImplThread());
    ImplThreadTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(&LayerTreeHostScrollTestSnapAfterElasticOverscroll::
                           BindInputHandler,
                       base::Unretained(this),
                       layer_tree_host()->GetDelegateForInput()));
    SetScrollOffset(scroller_.get(), initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  void BindInputHandler(base::WeakPtr<CompositorDelegateForInput> delegate) {
    DCHECK(task_runner_provider()->IsImplThread());
    base::WeakPtr<InputHandler> input_handler = InputHandler::Create(*delegate);
    input_handler->BindToClient(&input_handler_client_);
    scroll_elasticity_helper_ = input_handler->CreateScrollElasticityHelper();
    DCHECK(scroll_elasticity_helper_);
  }

  void WillPrepareToDrawOnThread(LayerTreeHostImpl* host_impl) override {
    // The InputHandlerClient must receive a call to reconcile the overscroll
    // before each draw.
    EXPECT_CALL(input_handler_client_,
                ReconcileElasticOverscrollAndRootScroll())
        .Times(1);
  }

  void WillBeginImplFrameOnThread(LayerTreeHostImpl* host_impl,
                                  const viz::BeginFrameArgs& args,
                                  bool has_damage) override {
    LayerImpl* scroll_layer =
        host_impl->active_tree()->OuterViewportScrollLayerForTesting();
    if (!scroll_layer) {
      return;
    }

    const ElementId inner_viewport_element_id =
        host_impl->InnerViewportScrollNode()
            ? host_impl->InnerViewportScrollNode()->element_id
            : ElementId{};

    ++num_begin_impl_frames_;
    switch (num_begin_impl_frames_) {
      case 1:
        EXPECT_POINTF_EQ(initial_scroll_, CurrentScrollOffset(scroll_layer));
        scroll_elasticity_helper_->SetStretchAmount(inner_viewport_element_id,
                                                    gfx::Vector2dF(0, -30));

        DoGestureScroll(host_impl, impl_thread_scroll_, scroller_element_id_);
        EXPECT_POINTF_EQ(gfx::PointF(0, 0), CurrentScrollOffset(scroll_layer));
        break;
      case 2:
        scroll_elasticity_helper_->SetStretchAmount(inner_viewport_element_id,
                                                    gfx::Vector2dF(0, -20));
        EXPECT_POINTF_EQ(gfx::PointF(0, 0), CurrentScrollOffset(scroll_layer));
        break;
      case 3:
        scroll_elasticity_helper_->SetStretchAmount(inner_viewport_element_id,
                                                    gfx::Vector2dF(0, -10));
        EXPECT_POINTF_EQ(gfx::PointF(0, 0), CurrentScrollOffset(scroll_layer));
        break;
      case 4:
        scroll_elasticity_helper_->SetStretchAmount(inner_viewport_element_id,
                                                    gfx::Vector2dF(0, 0));
        EXPECT_POINTF_EQ(gfx::PointF(0, 0), CurrentScrollOffset(scroll_layer));
        scroll_elasticity_helper_->AnimationFinished(inner_viewport_element_id);
        break;

      default:
        break;
    }

    if (num_begin_impl_frames_ >= 4) {
      snap_animation_finished_ =
          !host_impl->GetInputHandler().animating_for_snap_for_testing(
              scroller_element_id_);
    }

    if (snap_animation_finished_) {
      EXPECT_POINTF_EQ(gfx::PointF(0, 100), CurrentScrollOffset(scroll_layer));
      EndTest();
    } else {
      host_impl->SetNeedsRedraw(/*animation_only=*/false,
                                /*skip_if_inside_draw=*/false);
    }
  }

  void AfterTest() override {
    scroll_elasticity_helper_ = nullptr;
    LayerTreeHostScrollTest::AfterTest();
  }

 private:
  MockInputHandlerClient input_handler_client_;
  raw_ptr<ScrollElasticityHelper> scroll_elasticity_helper_;

  scoped_refptr<Layer> scroller_;
  gfx::PointF initial_scroll_;
  gfx::Vector2dF impl_thread_scroll_;
  ElementId scroller_element_id_;
  ElementId snap_area_id_;

  int num_begin_impl_frames_;
  bool snap_animation_finished_;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestSnapAfterElasticOverscroll);

class LayerTreeHostScrollTestSnapWhileOtherScrollerOverscrolls
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestSnapWhileOtherScrollerOverscrolls() {
    scoped_feature_list_.InitAndEnableFeature(
        ::features::kOverscrollEffectOnNonRootScrollers);
  }

  void InitializeSettings(LayerTreeSettings* settings) override {
    LayerTreeHostScrollTest::InitializeSettings(settings);
    settings->enable_elastic_overscroll_on_root = true;
    settings->enable_elastic_overscroll_for_subscroll = true;
  }

  void SetupTree() override {
    SetInitialRootBounds(gfx::Size(100, 100));
    LayerTreeHostScrollTest::SetupTree();

    child_scroller_ = Layer::Create();
    child_scroller_->SetBounds(gfx::Size(60, 60));
    child_scroller_->SetScrollable(gfx::Size(50, 50));
    child_scroller_->SetIsDrawable(true);
    child_scroller_->SetHitTestable(true);
    child_scroller_element_id_ = ElementId(100);
    child_scroller_->SetElementId(child_scroller_element_id_);

    // Add to root before creating scroll node to ensure it's in the tree
    layer_tree_host()->root_layer()->AddChild(child_scroller_);

    // Setup Snap Data for child: Mandatory snap to y=100.
    SnapContainerData snap_data(
        ScrollSnapType(false, SnapAxis::kY, SnapStrictness::kMandatory),
        gfx::RectF(0, 0, 200, 200), gfx::PointF(0, 400));
    snap_data.AddSnapAreaData(SnapAreaData(
        ScrollSnapAlign(SnapAlignment::kStart), gfx::RectF(0, 100, 200, 100),
        SnapStop::kNormal, false, ElementId(101)));

    CopyProperties(layer_tree_host()->root_layer(), child_scroller_.get());
    CreateTransformNode(child_scroller_.get());
    CreateScrollNode(child_scroller_.get(), gfx::Size(50, 50))
        .snap_container_data = std::move(snap_data);
  }

  void BeginTest() override {
    DCHECK(HasImplThread());
    ImplThreadTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &LayerTreeHostScrollTestSnapWhileOtherScrollerOverscrolls::
                BindInputHandler,
            base::Unretained(this), layer_tree_host()->GetDelegateForInput()));
    PostSetNeedsCommitToMainThread();
  }

  void BindInputHandler(base::WeakPtr<CompositorDelegateForInput> delegate) {
    DCHECK(task_runner_provider()->IsImplThread());
    base::WeakPtr<InputHandler> input_handler = InputHandler::Create(*delegate);
    input_handler->BindToClient(&input_handler_client_);
    scroll_elasticity_helper_ = input_handler->CreateScrollElasticityHelper();
    DCHECK(scroll_elasticity_helper_);
  }

  void WillPrepareToDrawOnThread(LayerTreeHostImpl* host_impl) override {
    EXPECT_CALL(input_handler_client_,
                ReconcileElasticOverscrollAndRootScroll())
        .Times(1);
  }

  void WillBeginImplFrameOnThread(LayerTreeHostImpl* host_impl,
                                  const viz::BeginFrameArgs& args,
                                  bool has_damage) override {
    if (!host_impl->active_tree()->LayerById(child_scroller_->id())) {
      return;
    }

    ++num_begin_impl_frames_;

    const ElementId root_id = host_impl->OuterViewportScrollNode()->element_id;

    switch (num_begin_impl_frames_) {
      case 1:
        ForceScrollerToStretch(root_id, gfx::Vector2dF(0, 50));
        ScrollToNearSnapPoint(host_impl, child_scroller_, gfx::Vector2dF(0, 90),
                              child_scroller_element_id_);
        break;
      case 2:
        VerifySnapped(host_impl, child_scroller_->id(),
                      child_scroller_element_id_, 100);
        VerifyStretchAmount(root_id, gfx::Vector2dF(0, 50));
        EndTest();
        break;
    }
  }

  void ForceScrollerToStretch(ElementId element_id,
                              const gfx::Vector2dF& stretch) {
    scroll_elasticity_helper_->SetStretchAmount(element_id, stretch);
    EXPECT_NE(gfx::Vector2dF(),
              scroll_elasticity_helper_->StretchAmount(element_id));
  }

  void ScrollToNearSnapPoint(LayerTreeHostImpl* host_impl,
                             const scoped_refptr<Layer>& scroller,
                             const gfx::Vector2dF& delta,
                             ElementId element_id) {
    DoGestureScroll(host_impl, delta, element_id);
  }

  void VerifySnapped(LayerTreeHostImpl* host_impl,
                     int layer_id,
                     ElementId element_id,
                     float expected_y) {
    float current_y =
        CurrentScrollOffset(host_impl->active_tree()->LayerById(layer_id)).y();

    if (current_y == expected_y ||
        host_impl->GetInputHandler().animating_for_snap_for_testing(
            element_id)) {
      did_snap_ = true;
    }

    EXPECT_TRUE(did_snap_) << "Scroller did not snap (remained at " << current_y
                           << ").";
  }

  void VerifyStretchAmount(ElementId element_id,
                           const gfx::Vector2dF& expected_stretch) {
    EXPECT_EQ(expected_stretch,
              scroll_elasticity_helper_->StretchAmount(element_id));
  }

  void AfterTest() override {
    scroll_elasticity_helper_ = nullptr;
    LayerTreeHostScrollTest::AfterTest();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  MockInputHandlerClient input_handler_client_;
  raw_ptr<ScrollElasticityHelper> scroll_elasticity_helper_ = nullptr;
  scoped_refptr<Layer> child_scroller_;
  ElementId child_scroller_element_id_;
  int num_begin_impl_frames_ = 0;
  bool did_snap_ = false;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestSnapWhileOtherScrollerOverscrolls);

class LayerTreeHostScrollTestSnapAfterInterruptedOverscroll
    : public LayerTreeHostScrollTestSnapWhileOtherScrollerOverscrolls {
 public:
  void WillBeginImplFrameOnThread(LayerTreeHostImpl* host_impl,
                                  const viz::BeginFrameArgs& args,
                                  bool has_damage) override {
    if (!host_impl->active_tree()->LayerById(child_scroller_->id())) {
      return;
    }

    ++num_begin_impl_frames_;

    const ElementId outer_viewport_element_id =
        host_impl->OuterViewportScrollNode()->element_id;
    switch (num_begin_impl_frames_) {
      case 1: {
        SetElasticOverscroll(host_impl, child_scroller_element_id_,
                             gfx::Vector2dF(0, 5));
        DoGestureScroll(host_impl, gfx::Vector2dF(0, 90),
                        child_scroller_element_id_);
        DoGestureScroll(host_impl, gfx::Vector2dF(150, 150),
                        outer_viewport_element_id, false);
        FinishElasticOverscroll(host_impl, child_scroller_element_id_);
        FinishElasticOverscroll(host_impl, outer_viewport_element_id);
        VerifySnapped(host_impl, child_scroller_->id(),
                      child_scroller_element_id_, 100);
        EndTest();
        break;
      }
    }
  }

  void SetElasticOverscroll(LayerTreeHostImpl* host_impl,
                            ElementId element_id,
                            gfx::Vector2dF stretch_amount) {
    scroll_elasticity_helper_->SetStretchAmount(element_id, stretch_amount);
    host_impl->GetInputHandler().ElasticOverscrollAnimationFinished(element_id);
  }

  void FinishElasticOverscroll(LayerTreeHostImpl* host_impl,
                               ElementId element_id) {
    scroll_elasticity_helper_->SetStretchAmount(element_id,
                                                gfx::Vector2dF(0, 0));
    host_impl->GetInputHandler().ElasticOverscrollAnimationFinished(element_id);
  }
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestSnapAfterInterruptedOverscroll);

class LayerTreeHostScrollTestElasticOverscrollDeferredCleanup
    : public LayerTreeHostScrollTestSnapWhileOtherScrollerOverscrolls {
 private:
  void DoGestureScrollBegin(InputHandler& handler, ElementId element_id) {
    ScrollStateData begin_scroll_state_data;
    begin_scroll_state_data.set_current_native_scrolling_element(element_id);
    std::unique_ptr<ScrollState> begin_scroll_state =
        std::make_unique<ScrollState>(begin_scroll_state_data);

    handler.ScrollBegin(begin_scroll_state.get(),
                        ui::ScrollInputType::kTouchscreen);

    // Send an empty update immediately to force the "Latch" logic to run,
    // which sets CurrentlyScrollingNode().
    handler.ScrollUpdate(ScrollState(ScrollStateData()));
  }

  void DoGestureScrollUpdate(InputHandler& handler,
                             ElementId element_id,
                             float stretch_y) {
    // Send a dummy update so the system sees movement.
    ScrollStateData update_data;
    update_data.delta_y = stretch_y;
    handler.ScrollUpdate(ScrollState(update_data));

    // Manually force the stretch amount. This guarantees the ScrollEnd will
    // enter the "deferred" state required for this test.
    scroll_elasticity_helper_->SetStretchAmount(element_id,
                                                gfx::Vector2dF(0, stretch_y));
  }

  void DoGestureScrollEnd(InputHandler& handler) {
    handler.ScrollEnd(/*should_snap=*/true, std::nullopt);
  }

 public:
  void SetupTree() override {
    LayerTreeHostScrollTestSnapWhileOtherScrollerOverscrolls::SetupTree();

    // The root scroll layer must be scrollable for the interruption step
    // in scenario 3 to successfully latch to the root.
    if (Layer* root_scroll =
            layer_tree_host()->OuterViewportScrollLayerForTesting()) {
      root_scroll->SetBounds(gfx::Size(200, 200));
    }
  }

  void WillBeginImplFrameOnThread(LayerTreeHostImpl* host_impl,
                                  const viz::BeginFrameArgs& args,
                                  bool has_damage) override {
    if (!host_impl->active_tree()->LayerById(child_scroller_->id())) {
      return;
    }

    InputHandler& handler = host_impl->GetInputHandler();
    const ElementId root_id = host_impl->OuterViewportScrollNode()->element_id;
    const ElementId child_id = child_scroller_element_id_;

    switch (num_begin_impl_frames_++) {
      case 0:
        // Case 1: Validate cleanup when the root scroller is active.
        DoGestureScrollBegin(handler, root_id);
        handler.ElasticOverscrollAnimationFinished(root_id);
        DoGestureScrollEnd(handler);
        break;

      case 1:
        // Case 2: Validate cleanup when a child scroller is active.
        DoGestureScrollBegin(handler, child_id);
        handler.ElasticOverscrollAnimationFinished(child_id);
        DoGestureScrollEnd(handler);
        break;

      case 2:
        // Case 3: Validate cleanup when a scroll end was deferred and the
        // active scroller changed.

        // Begin scrolling the child.
        DoGestureScrollBegin(handler, child_id);

        // Drag past the boundary. Force a stretch to ensure ScrollEnd defers.
        DoGestureScrollUpdate(handler, child_id, 10.f);

        // Lift finger. Because of the stretch and snap data, this call does not
        // end the scroll; it adds `child_id` to `deferred_scroll_ends_`.
        DoGestureScrollEnd(handler);

        // Interrupt the child scroll by starting a new scroll on the root.
        // This changes `CurrentlyScrollingNode` from child to root.
        DoGestureScrollBegin(handler, root_id);

        // Finish the child animation. Since the root is now active, this
        // triggers the deferred cleanup path in
        // ElasticOverscrollAnimationFinished.
        handler.ElasticOverscrollAnimationFinished(child_id);

        // Cleanup the root scroll.
        DoGestureScrollEnd(handler);
        EndTest();
        break;
    }
  }
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestElasticOverscrollDeferredCleanup);

class LayerTreeHostScrollTestPropertyTreeUpdate
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestPropertyTreeUpdate()
      : initial_scroll_(10, 20), second_scroll_(0, 0) {}

  void BeginTest() override {
    SetScrollOffset(layer_tree_host()->OuterViewportScrollLayerForTesting(),
                    initial_scroll_);
    PostSetNeedsCommitToMainThread();
  }

  void UpdateLayerTreeHost() override {
    Layer* scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();
    if (layer_tree_host()->SourceFrameNumber() == 0) {
      EXPECT_POINTF_EQ(initial_scroll_, CurrentScrollOffset(scroll_layer));
    } else {
      EXPECT_POINTF_EQ(initial_scroll_ + scroll_amount_,
                       CurrentScrollOffset(scroll_layer));
      SetScrollOffset(scroll_layer, second_scroll_);
      SetOpacity(scroll_layer, 0.5f);
    }
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* scroll_layer =
        impl->active_tree()->OuterViewportScrollLayerForTesting();

    switch (impl->active_tree()->source_frame_number()) {
      case 0:
        EXPECT_POINTF_EQ(initial_scroll_, ScrollOffsetBase(scroll_layer));
        EXPECT_POINTF_EQ(initial_scroll_,
                         GetTransformNode(scroll_layer)->scroll_offset());
        PostSetNeedsCommitToMainThread();
        break;
      case 1:
        EXPECT_POINTF_EQ(second_scroll_, ScrollOffsetBase(scroll_layer));
        EXPECT_POINTF_EQ(second_scroll_,
                         GetTransformNode(scroll_layer)->scroll_offset());
        EndTest();
        break;
    }
  }

 private:
  gfx::PointF initial_scroll_;
  gfx::PointF second_scroll_;
  gfx::Vector2dF scroll_amount_;
};

SINGLE_AND_MULTI_THREAD_TEST_F(LayerTreeHostScrollTestPropertyTreeUpdate);

class LayerTreeHostScrollTestImplSideInvalidation
    : public LayerTreeHostScrollTest {
  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void DidScrollOuterViewport(const gfx::PointF& offset) override {
    LayerTreeHostScrollTest::DidScrollOuterViewport(offset);

    // Defer responding to the main frame until an impl-side pending tree is
    // created for the invalidation request.
    {
      CompletionEvent completion;
      task_runner_provider()->ImplThreadTaskRunner()->PostTask(
          FROM_HERE,
          base::BindOnce(&LayerTreeHostScrollTestImplSideInvalidation::
                             WaitForInvalidationOnImplThread,
                         base::Unretained(this), &completion));
      completion.Wait();
    }

    switch (++num_of_deltas_) {
      case 1: {
        // First set of deltas is here. The impl thread will scroll to the
        // second case on activation, so add a delta from the main thread that
        // takes us to the final value.
        Layer* outer_viewport_layer =
            layer_tree_host()->OuterViewportScrollLayerForTesting();
        gfx::Vector2dF delta_to_send =
            outer_viewport_offsets_[2] - outer_viewport_offsets_[1];
        SetScrollOffset(
            outer_viewport_layer,
            CurrentScrollOffset(outer_viewport_layer) + delta_to_send);
      } break;
      case 2:
        // Let the commit abort for the second set of deltas.
        break;
      default:
        NOTREACHED();
    }
  }

  void WaitForInvalidationOnImplThread(CompletionEvent* completion) {
    impl_side_invalidation_event_ = completion;
    SignalCompletionIfPossible();
  }

  void DidInvalidateContentOnImplSide(LayerTreeHostImpl* host_impl) override {
    invalidated_on_impl_thread_ = true;
    SignalCompletionIfPossible();
  }

  void WillNotifyReadyToActivateOnThread(
      LayerTreeHostImpl* host_impl) override {
    // Ensure that the scroll-offsets on the TransformTree are consistent with
    // the synced scroll offsets, for the pending tree.
    if (!host_impl->pending_tree())
      return;

    LayerImpl* scroll_layer =
        host_impl->pending_tree()->OuterViewportScrollLayerForTesting();
    gfx::PointF scroll_offset = CurrentScrollOffset(scroll_layer);
    int transform_index = scroll_layer->transform_tree_index();
    gfx::PointF transform_tree_scroll_offset = host_impl->pending_tree()
                                                   ->property_trees()
                                                   ->transform_tree()
                                                   .Node(transform_index)
                                                   .scroll_offset();
    EXPECT_EQ(scroll_offset, transform_tree_scroll_offset);
  }

  void SignalCompletionIfPossible() {
    if (!invalidated_on_impl_thread_ || !impl_side_invalidation_event_)
      return;

    impl_side_invalidation_event_->Signal();
    impl_side_invalidation_event_ = nullptr;
    invalidated_on_impl_thread_ = false;
  }

  void WillSendBeginMainFrameOnThread(LayerTreeHostImpl* host_impl) override {
    switch (++num_of_main_frames_) {
      case 1:
        // Do nothing for the first BeginMainFrame.
        break;
      case 2:
        // Add some more delta to the active tree state of the scroll offset and
        // a commit to send this additional delta to the main thread.
        host_impl->active_tree()
            ->OuterViewportScrollLayerForTesting()
            ->SetCurrentScrollOffset(outer_viewport_offsets_[1]);
        host_impl->SetNeedsCommit();

        // Request an impl-side invalidation to create an impl-side pending
        // tree.
        host_impl->RequestImplSideInvalidationForCheckerImagedTiles();
        break;
      case 3:
        // Request another impl-side invalidation so the aborted commit comes
        // after this tree is activated.
        host_impl->RequestImplSideInvalidationForCheckerImagedTiles();
        break;
      default:
        NOTREACHED();
    }
  }

  void CommitCompleteOnThread(LayerTreeHostImpl* host_impl) override {
    // If the third main frame was sent before the second main frame finished
    // commit, then the impl side invalidation flag set in
    // DidSendBeginMainFrameOnThread got clobbered, so set it again here.
    if (++num_of_commits_ == 2 && num_of_main_frames_ == 3)
      host_impl->RequestImplSideInvalidationForCheckerImagedTiles();
  }

  void BeginMainFrameAbortedOnThread(
      LayerTreeHostImpl* host_impl,
      CommitEarlyOutReason reason,
      bool /* did_sync_scroll_and_viewport */) override {
    EXPECT_EQ(CommitEarlyOutReason::kFinishedNoUpdates, reason);
    EXPECT_EQ(3, num_of_main_frames_);
    EXPECT_EQ(
        outer_viewport_offsets_[2],
        CurrentScrollOffset(
            host_impl->active_tree()->OuterViewportScrollLayerForTesting()));
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* host_impl) override {
    switch (++num_of_activations_) {
      case 1:
        // Now that we have the active tree, scroll a layer and ask for a commit
        // to send a BeginMainFrame with the scroll delta to the main thread.
        host_impl->active_tree()
            ->OuterViewportScrollLayerForTesting()
            ->SetCurrentScrollOffset(outer_viewport_offsets_[0]);
        host_impl->SetNeedsCommit();
        break;
      case 2:
        // The second activation is from an impl-side pending tree so the source
        // frame number on the active tree remains unchanged, and the scroll
        // offset on the active tree should also remain unchanged.
        EXPECT_EQ(0, host_impl->active_tree()->source_frame_number());
        EXPECT_EQ(
            outer_viewport_offsets_[1],
            CurrentScrollOffset(host_impl->active_tree()
                                    ->OuterViewportScrollLayerForTesting()));
        break;
      case 3:
        // The third activation is from a commit. The scroll offset on the
        // active tree should include deltas sent from the main thread.
        EXPECT_EQ(1, host_impl->active_tree()->source_frame_number());
        EXPECT_EQ(
            outer_viewport_offsets_[2],
            CurrentScrollOffset(host_impl->active_tree()
                                    ->OuterViewportScrollLayerForTesting()));
        break;
      case 4:
        // The fourth activation is from an impl-side pending tree, which should
        // leave the scroll offset unchanged.
        EXPECT_EQ(1, host_impl->active_tree()->source_frame_number());
        EXPECT_EQ(
            outer_viewport_offsets_[2],
            CurrentScrollOffset(host_impl->active_tree()
                                    ->OuterViewportScrollLayerForTesting()));
        EndTest();
        break;
      default:
        NOTREACHED();
    }
  }

  void AfterTest() override {
    EXPECT_EQ(4, num_of_activations_);
    EXPECT_EQ(2, num_of_deltas_);
    EXPECT_EQ(3, num_of_main_frames_);
  }

  const gfx::PointF outer_viewport_offsets_[3] = {
      gfx::PointF(20, 20), gfx::PointF(50, 50), gfx::PointF(70, 70)};

  // Impl thread.
  int num_of_activations_ = 0;
  int num_of_main_frames_ = 0;
  int num_of_commits_ = 0;
  bool invalidated_on_impl_thread_ = false;
  raw_ptr<CompletionEvent> impl_side_invalidation_event_ = nullptr;

  // Main thread.
  int num_of_deltas_ = 0;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestImplSideInvalidation);

class LayerTreeHostRasterPriorityTest : public LayerTreeHostScrollTest {
 public:
  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();
    GetViewportScrollNode()->main_thread_repaint_reasons = {
        MainThreadRepaintReason::kHasBackgroundAttachmentFixedObjects};
  }

  void UpdateLayerTreeHost() override {
    if (layer_tree_host()->SourceFrameNumber() == 1)
      GetViewportScrollNode()->main_thread_repaint_reasons = {};
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void DidActivateTreeOnThread(LayerTreeHostImpl* host_impl) override {
    int frame_number = host_impl->active_tree()->source_frame_number();
    InputHandler& input_handler = host_impl->GetInputHandler();
    auto* proxy_impl =
        static_cast<const ProxyImpl*>(host_impl->delegate_for_testing());

    if (frame_number == 0) {
      EXPECT_EQ(SAME_PRIORITY_FOR_BOTH_TREES, host_impl->GetTreePriority());
      DoScrollBeginAndUpdate(input_handler);

      // In frame 0, scroll node has main_thread_scrolling_reasons. Prioritize
      // new content and not smoothness, since we need to repaint on the main
      // thread for the user to see the scroll.
      EXPECT_EQ(NEW_CONTENT_TAKES_PRIORITY, host_impl->GetTreePriority());
      input_handler.ScrollEnd(/*should_snap=*/false, std::nullopt);
      PostSetNeedsCommitToMainThread();
    }

    if (frame_number == 1) {
      EXPECT_EQ(SAME_PRIORITY_FOR_BOTH_TREES, host_impl->GetTreePriority());
      DoScrollBeginAndUpdate(input_handler);

      // In frame 1, we have cleared the main_thread_scrolling_reasons.
      // Prioritize smoothness.
      EXPECT_EQ(SMOOTHNESS_TAKES_PRIORITY, host_impl->GetTreePriority());
      input_handler.ScrollEnd(/*should_snap=*/false, std::nullopt);
      PostSetNeedsCommitToMainThread();
    }

    if (frame_number == 2) {
      // We should stay in smoothness mode for another 250ms.
      EXPECT_EQ(SMOOTHNESS_TAKES_PRIORITY, host_impl->GetTreePriority());
      PostSetNeedsCommitToMainThread();
    }

    if (frame_number > 2) {
      if (proxy_impl->SmoothnessPriorityExpirationNotifierForTesting()
              .HasPendingNotification()) {
        EXPECT_EQ(SMOOTHNESS_TAKES_PRIORITY, host_impl->GetTreePriority());
        MainThreadTaskRunner()->PostDelayedTask(
            FROM_HERE,
            base::BindOnce(&LayerTreeTest::PostSetNeedsCommitToMainThread,
                           base::Unretained(this)),
            base::Milliseconds(50));
      } else {
        // Once the notifier fires, we should return to the default.
        EXPECT_EQ(SAME_PRIORITY_FOR_BOTH_TREES, host_impl->GetTreePriority());
        EndTest();
      }
    }
  }

 private:
  ScrollNode* GetViewportScrollNode() {
    LayerTreeHost* host = layer_tree_host();
    ElementId viewport_element_id = host->OuterViewportScrollElementId();
    ScrollTree& scroll_tree = host->property_trees()->scroll_tree_mutable();
    return scroll_tree.MutableFindNodeFromElementId(viewport_element_id);
  }

  void DoScrollBeginAndUpdate(InputHandler& input_handler) {
    input_handler.ScrollBegin(
        BeginState(gfx::Point(), gfx::Vector2dF(0, 10)).get(),
        ui::ScrollInputType::kTouchscreen);
    input_handler.ScrollUpdate(
        UpdateState(gfx::Point(), gfx::Vector2dF(0, 10)));
  }
};

MULTI_THREAD_TEST_F(LayerTreeHostRasterPriorityTest);

class NonScrollingMainThreadScrollHitTestRegion
    : public LayerTreeHostScrollTest {
 public:
  NonScrollingMainThreadScrollHitTestRegion() { SetUseLayerLists(); }

  // Setup 3 Layers:
  // 1) bottom_ which has a non-fast region in the bottom-right.
  // 2) middle_scrollable_ which is scrollable.
  // 3) top_ which has a non-fast region in the top-left and is offset by
  //    |middle_scrollable_|'s scroll offset.
  void SetupTree() override {
    SetInitialRootBounds(gfx::Size(800, 600));
    LayerTreeHostScrollTest::SetupTree();
    Layer* outer_scroll =
        layer_tree_host()->OuterViewportScrollLayerForTesting();
    fake_content_layer_client_.set_bounds(outer_scroll->bounds());

    bottom_ = FakePictureLayer::Create(&fake_content_layer_client_);
    bottom_->SetElementId(LayerIdToElementIdForTesting(bottom_->id()));
    bottom_->SetBounds(gfx::Size(100, 100));
    bottom_->SetMainThreadScrollHitTestRegion(
        Region(gfx::Rect(50, 50, 50, 50)));
    bottom_->SetHitTestable(true);
    CopyProperties(outer_scroll, bottom_.get());
    outer_scroll->AddChild(bottom_);

    middle_scrollable_ = FakePictureLayer::Create(&fake_content_layer_client_);
    middle_scrollable_->SetElementId(
        LayerIdToElementIdForTesting(middle_scrollable_->id()));
    middle_scrollable_->SetBounds(gfx::Size(100, 200));
    middle_scrollable_->SetIsDrawable(true);
    middle_scrollable_->SetHitTestable(true);
    CopyProperties(bottom_.get(), middle_scrollable_.get());
    CreateTransformNode(middle_scrollable_.get());
    CreateScrollNode(middle_scrollable_.get(), gfx::Size(100, 100));
    outer_scroll->AddChild(middle_scrollable_);

    top_ = FakePictureLayer::Create(&fake_content_layer_client_);
    top_->SetElementId(LayerIdToElementIdForTesting(top_->id()));
    top_->SetBounds(gfx::Size(100, 100));
    top_->SetMainThreadScrollHitTestRegion(Region(gfx::Rect(0, 0, 50, 50)));
    top_->SetHitTestable(true);
    CopyProperties(middle_scrollable_.get(), top_.get());
    outer_scroll->AddChild(top_);
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void WillCommit(const CommitState&) override {
    middle_scrollable_scroll_tree_index_ =
        middle_scrollable_->scroll_tree_index();
  }

  void CommitCompleteOnThread(LayerTreeHostImpl* impl) override {
    if (TestEnded())
      return;

    const ScrollNode& scroll_node =
        impl->active_tree()->property_trees()->scroll_tree().Node(
            middle_scrollable_scroll_tree_index_);

    // The top-left hit should immediately hit the top layer's non-fast region.
    {
      auto status = impl->GetInputHandler().ScrollBegin(
          BeginState(gfx::Point(20, 20), gfx::Vector2dF(0, 1)).get(),
          ui::ScrollInputType::kTouchscreen);
      // Hitting a non fast region should request a hit test from the main
      // thread.
      EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
      EXPECT_EQ(
          MainThreadHitTestReasons{
              MainThreadHitTestReason::kMainThreadScrollHitTestRegion},
          status.main_thread_hit_test_reasons);
      impl->GetInputHandler().ScrollEnd(/*should_snap=*/false, std::nullopt);
    }

    // The top-right hit should hit the top layer but not the non-fast region
    // so the scroll can be handled without involving the main thread.
    {
      InputHandler::ScrollStatus status = impl->GetInputHandler().ScrollBegin(
          BeginState(gfx::Point(80, 20), gfx::Vector2dF(0, 1)).get(),
          ui::ScrollInputType::kTouchscreen);
      EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
      EXPECT_TRUE(status.main_thread_hit_test_reasons.empty());
      EXPECT_EQ(scroll_node.id, impl->CurrentlyScrollingNode()->id);
      impl->GetInputHandler().ScrollEnd(/*should_snap=*/false, std::nullopt);
    }

    // The bottom-right should hit the bottom layer's non-fast region.
    {
      InputHandler::ScrollStatus status = impl->GetInputHandler().ScrollBegin(
          BeginState(gfx::Point(80, 80), gfx::Vector2dF(0, 1)).get(),
          ui::ScrollInputType::kTouchscreen);
      // Even though the point intersects a non-fast region, the first hit
      // layer is scrollable from the compositor thread so no need to involve
      // the main thread.
      EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
      EXPECT_TRUE(status.main_thread_hit_test_reasons.empty());
      EXPECT_EQ(scroll_node.id, impl->CurrentlyScrollingNode()->id);
      impl->GetInputHandler().ScrollEnd(/*should_snap=*/false, std::nullopt);
    }

    EndTest();
  }

 private:
  FakeContentLayerClient fake_content_layer_client_;
  scoped_refptr<Layer> bottom_;
  scoped_refptr<Layer> middle_scrollable_;
  scoped_refptr<Layer> top_;
  int middle_scrollable_scroll_tree_index_ = kInvalidPropertyNodeId;
};

SINGLE_THREAD_TEST_F(NonScrollingMainThreadScrollHitTestRegion);

// This test verifies that scrolling in non layer list mode (used by UI
// compositor) is always "compositor scrolled", i.e. property trees are mutated
// and the updated layers redrawn.  This test intentionally doesn't inherit
// from LayerTreeHostScrollTest since that enables LayerLists.
class UnifiedScrollingRepaintOnScroll : public LayerTreeTest {
 public:
  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void SetupTree() override {
    LayerTreeTest::SetupTree();

    layer_ = FakePictureLayer::Create(&client_);
    layer_->SetScrollable(gfx::Size(10, 10));
    layer_->SetBounds(gfx::Size(100, 100));
    layer_->SetIsDrawable(true);
    layer_->SetHitTestable(true);
    layer_->SetElementId(LayerIdToElementIdForTesting(layer_->id()));
    client_.set_bounds(layer_->bounds());
    layer_tree_host()->root_layer()->AddChild(layer_);
  }

  void WillCommit(const CommitState&) override {
    scroll_tree_index_ = layer_->scroll_tree_index();
  }

  void DrawLayersOnThread(LayerTreeHostImpl* impl) override {
    if (is_done_)
      return;
    is_done_ = true;
    EndTest();

    const TransformTree& transform_tree =
        impl->active_tree()->property_trees()->transform_tree();
    ASSERT_FALSE(transform_tree.needs_update());

    // Perform a scroll over our FakePictureLayer.
    {
      InputHandler::ScrollStatus status = impl->GetInputHandler().ScrollBegin(
          BeginState(gfx::Point(0, 0), gfx::Vector2dF(0, 10)).get(),
          ui::ScrollInputType::kTouchscreen);

      ASSERT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
      ASSERT_EQ(scroll_tree_index_, impl->CurrentlyScrollingNode()->id);

      impl->GetInputHandler().ScrollUpdate(
          UpdateState(gfx::Point(), gfx::Vector2dF(0, 10)));
      impl->GetInputHandler().ScrollEnd(/*should_snap=*/false, std::nullopt);
    }

    // All scrolling in non-layer-list mode (i.e. UI compositor) should be
    // "compositor" scrolling so it should mutate the property tree and redraw,
    // rather than relying on an update from the main thread.
    ASSERT_TRUE(transform_tree.needs_update());
  }

 private:
  bool is_done_ = false;
  scoped_refptr<Layer> layer_;
  int scroll_tree_index_ = kInvalidPropertyNodeId;
  FakeContentLayerClient client_;
  base::test::ScopedFeatureList scoped_feature_list;
};

MULTI_THREAD_TEST_F(UnifiedScrollingRepaintOnScroll);

// Regression test for crbug.com/1248211 where the viewport was not updated
// when the browser controls were changed on an aborted commit.
//
class LayerTreeHostScrollTestViewportAbortedCommit
    : public LayerTreeHostScrollTest {
 public:
  LayerTreeHostScrollTestViewportAbortedCommit() = default;

  void BeginTest() override {
    PostDeferringCommitsStatusToMainThread(true);
    PostSetNeedsCommitToMainThread();
  }

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();
    layer_tree_host()->SetPageScaleFactorAndLimits(1.f, 0.01f, 100.f);
  }

  void WillSendBeginMainFrameOnThread(LayerTreeHostImpl* host_impl) override {
    if (is_first_frame_) {
      host_impl->browser_controls_manager()->UpdateBrowserControlsState(
          BrowserControlsState::kHidden, BrowserControlsState::kHidden, true,
          std::nullopt);
      bool changed_since_last_sync = false;
      BrowserControlsState permitted_constraint =
          host_impl->browser_controls_manager()->PullConstraintForMainThread(
              &changed_since_last_sync);
      EXPECT_EQ(BrowserControlsState::kHidden, permitted_constraint);
      EXPECT_TRUE(changed_since_last_sync);
    }
  }

  void BeginMainFrameAbortedOnThread(
      LayerTreeHostImpl* host_impl,
      CommitEarlyOutReason reason,
      bool scroll_and_viewport_changes_synced) override {
    EXPECT_EQ(CommitEarlyOutReason::kAbortedDeferredCommit, reason);
    EXPECT_FALSE(scroll_and_viewport_changes_synced);
    bool changed_since_last_sync = false;
    BrowserControlsState permitted_constraint =
        host_impl->browser_controls_manager()->PullConstraintForMainThread(
            &changed_since_last_sync);
    EXPECT_EQ(BrowserControlsState::kHidden, permitted_constraint);
    EXPECT_TRUE(changed_since_last_sync);

    // We do another frame because we deferred, but turn off deferral now
    PostDeferringCommitsStatusToMainThread(false);

    is_first_frame_ = false;
    num_aborted_frames_++;
  }

  void ReadyToCommitOnThread(LayerTreeHostImpl* host_impl) override {
    EXPECT_FALSE(is_first_frame_);
    bool changed_since_last_sync = false;
    BrowserControlsState permitted_constraint =
        host_impl->browser_controls_manager()->PullConstraintForMainThread(
            &changed_since_last_sync);
    EXPECT_EQ(BrowserControlsState::kHidden, permitted_constraint);
    EXPECT_FALSE(changed_since_last_sync);
    num_committed_frames_++;
    EndTest();
  }

  void AfterTest() override {
    EXPECT_EQ(1, num_aborted_frames_);
    EXPECT_EQ(1, num_committed_frames_);
  }

 private:
  bool is_first_frame_ = true;
  int num_aborted_frames_ = 0;
  int num_committed_frames_ = 0;
};

SINGLE_AND_MULTI_THREAD_TEST_F(LayerTreeHostScrollTestViewportAbortedCommit);

class PreventRecreatingTilingDuringScroll : public LayerTreeHostScrollTest {
 public:
  PreventRecreatingTilingDuringScroll()
      : initial_scale_(2.0f, 1.0f), new_scale_(2.0f, 2.0f) {
    // TODO(crbug.com/358957649) `cc_unittests` have had historical issues with
    // flakiness due to their threading setup, and in-process usage of Viz. This
    // test demonstrates flakiness with two Viz features, as the processing of
    // the frame submission Ack can actually occur before the `Scheduler` has
    // finished its own processing of having submitted the frame.
    //
    // This race does not exist in production. We will disable these feature
    // here and update the test as a part of the referenced audit.
    //
    // The check being hit around `pending_submit_frames` has already had
    // variances relaxed in `SchedulerStateMachine` for when we disable frame
    // rates. The checks themselves are not useful anymore.
    std::vector<base::test::FeatureRef> disabled_features;
    disabled_features.push_back(
        features::kAckOnSurfaceActivationWhenInteractive);
    scoped_feature_list_.InitWithFeatures(std::vector<base::test::FeatureRef>(),
                                          disabled_features);
  }

  void SetupTree() override {
    LayerTreeHostScrollTest::SetupTree();

    Layer* root_layer = layer_tree_host()->root_layer();
    Layer* root_scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();

    child_layer_ = FakePictureLayer::Create(&client_);
    child_layer_->SetElementId(
        LayerIdToElementIdForTesting(child_layer_->id()));

    child_layer_->SetIsDrawable(true);
    child_layer_->SetHitTestable(true);
    child_layer_->SetElementId(
        LayerIdToElementIdForTesting(child_layer_->id()));
    child_layer_->SetBounds(root_scroll_layer->bounds());
    root_layer->AddChild(child_layer_);

    CopyProperties(root_scroll_layer, child_layer_.get());
    CreateTransformNode(child_layer_.get());
    CreateScrollNode(child_layer_.get(), root_layer->bounds());
    client_.set_bounds(root_scroll_layer->bounds());
    client_.set_fill_with_nonsolid_color(true);
    client_.set_has_draw_text_op();
    child_layer_id_ = child_layer_->id();
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void DidUpdateLayers() override {
    TransformTree& transform_tree =
        layer_tree_host()->property_trees()->transform_tree_mutable();

    gfx::Transform transform;
    switch (layer_tree_host()->SourceFrameNumber()) {
      case 0:
        transform.Scale(initial_scale_.x(), initial_scale_.y());
        transform_tree.OnTransformAnimated(child_layer_->element_id(),
                                           transform);
        break;
      case 1:
        transform.Scale(new_scale_.x(), new_scale_.y());
        transform_tree.OnTransformAnimated(child_layer_->element_id(),
                                           transform);
        break;
    }
  }

  void DrawLayersOnThread(LayerTreeHostImpl* host_impl) override {
    if (host_impl->active_tree()->source_frame_number() == 1) {
      FakePictureLayerImpl* target_layer = static_cast<FakePictureLayerImpl*>(
          host_impl->active_tree()->LayerById(child_layer_id_));
      gfx::AxisTransform2d tiling_transform =
          target_layer->HighResTiling()->raster_transform();

      if (host_impl->GetActivelyScrollingType() !=
          ActivelyScrollingType::kNone) {
        // In active tree, recreating the delayed tiling should not happen
        ASSERT_EQ(tiling_transform.scale(), initial_scale_);

        // stop scroll to check if recreating tiling happen in active tree
        scroll_check_pending_ = false;
        host_impl->GetInputHandler().ScrollEnd(/*should_snap=*/false,
                                               std::nullopt);
        // make sure redraw happen
        host_impl->active_tree()->set_needs_update_draw_properties();
        host_impl->SetNeedsRedraw(/*animation_only=*/false,
                                  /*skip_if_inside_draw=*/false);
      }
    }
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* host_impl) override {
    FakePictureLayerImpl* target_layer = static_cast<FakePictureLayerImpl*>(
        host_impl->active_tree()->LayerById(child_layer_id_));
    gfx::AxisTransform2d tiling_transform =
        target_layer->HighResTiling()->raster_transform();

    switch (host_impl->active_tree()->source_frame_number()) {
      case 0:
        // start scroll
        host_impl->GetInputHandler().ScrollBegin(
            BeginState(gfx::Point(0, 0), gfx::Vector2dF(0, 10)).get(),
            ui::ScrollInputType::kTouchscreen);
        host_impl->GetInputHandler().ScrollUpdate(
            UpdateState(gfx::Point(), gfx::Vector2dF(0, 10)));
        scroll_check_pending_ = true;
        PostSetNeedsCommitToMainThread();
        break;

      case 1:
        if (host_impl->GetActivelyScrollingType() !=
            ActivelyScrollingType::kNone) {
          // In pending tree, recreating tiling should delayed during scroll
          ASSERT_TRUE(scroll_check_pending_);
          ASSERT_EQ(tiling_transform.scale(), initial_scale_);
          host_impl->SetNeedsRedraw(/*animation_only=*/false,
                                    /*skip_if_inside_draw=*/false);
        } else {
          // recreating tiling should happen after scroll finish
          ASSERT_FALSE(scroll_check_pending_);
          ASSERT_EQ(tiling_transform.scale(), new_scale_);
          EndTest();
        }
        break;
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_refptr<FakePictureLayer> child_layer_;
  int child_layer_id_;
  FakeContentLayerClient client_;
  bool scroll_check_pending_ = true;
  const gfx::Vector2dF initial_scale_;
  const gfx::Vector2dF new_scale_;
};

MULTI_THREAD_TEST_F(PreventRecreatingTilingDuringScroll);

class CommitWithoutSynchronizingScrollOffsets : public LayerTreeHostScrollTest {
 public:
  CommitWithoutSynchronizingScrollOffsets() {}

  void BeginTest() override {}

  void WillBeginMainFrame() override {
    Layer* scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();

    switch (layer_tree_host()->SourceFrameNumber()) {
      case 0:
        break;
      case 1:
        ASSERT_TRUE(layer_tree_host()->IsDeferringCommits());
        EXPECT_POINTF_EQ(gfx::PointF(0, 0), CurrentScrollOffset(scroll_layer));
        layer_tree_host()->SetNeedsCommit();
        layer_tree_host()->StopDeferringCommits();
        break;
      case 2:
        EXPECT_POINTF_EQ(gfx::PointF(10, 10),
                         CurrentScrollOffset(scroll_layer));
        EndTest();
        break;
      default:
        break;
    }
  }

  void WillActivateTreeOnThread(LayerTreeHostImpl* impl) override {
    LayerImpl* scroll_layer =
        impl->pending_tree()->OuterViewportScrollLayerForTesting();
    if (impl->sync_tree()->source_frame_number() == 0) {
      ASSERT_EQ(gfx::PointF(0, 0), CurrentScrollOffset(scroll_layer));
    } else {
      ASSERT_EQ(gfx::PointF(10, 10), CurrentScrollOffset(scroll_layer));
    }
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* impl) override {
    if (impl->active_tree()->source_frame_number() != 0)
      return;

    // Ask the main thread to defer commits so the state is deferred before the
    // next BeginMainFrame.
    PostDeferringCommitsStatusToMainThread(true);

    // Initiate a scroll on the compositor thread.
    LayerImpl* scroll_layer =
        impl->active_tree()->OuterViewportScrollLayerForTesting();
    scroll_layer->ScrollBy(gfx::Vector2dF(10, 10));
    ASSERT_EQ(gfx::PointF(10, 10), CurrentScrollOffset(scroll_layer));
    PostSetNeedsCommitToMainThread();
  }
};

MULTI_THREAD_TEST_F(CommitWithoutSynchronizingScrollOffsets);

class LayerTreeHostScrollTestScrollFrameIntervalInputs
    : public LayerTreeHostScrollTest {
 public:
  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void WillBeginImplFrameOnThread(LayerTreeHostImpl* host_impl,
                                  const viz::BeginFrameArgs& args,
                                  bool has_damage) override {
    frame_time_delta_ = args.frame_time - last_frame_time_;
    last_frame_time_ = args.frame_time;
    if (has_activated_ && !has_scrolled_) {
      // Scroll second frame.
      ScrollStateData scroll_state_data;
      scroll_state_data.is_beginning = true;
      scroll_state_data.delta_y_hint = kScrollDelta;
      ScrollState scroll_state(scroll_state_data);
      host_impl->GetInputHandler().ScrollBegin(
          &scroll_state, ui::ScrollInputType::kAutoscroll);
      host_impl->GetInputHandler().ScrollUpdate(
          UpdateState(gfx::Point(), gfx::Vector2d(0, kScrollDelta)));
      has_scrolled_ = true;
    }
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* host_impl) override {
    has_activated_ = true;
  }

  void WillSubmitCompositorFrame(LayerTreeHostImpl* host_impl,
                                 const viz::CompositorFrame& frame) override {
    if (!has_scrolled_) {
      host_impl->SetNeedsRedraw(/*animation_only=*/false,
                                /*skip_if_inside_draw=*/false);
      host_impl->SetFullViewportDamage();
    } else {
      int scroll_delta = kScrollDelta;
      float pixels_per_second = scroll_delta / frame_time_delta_.InSecondsF();

      EXPECT_EQ(pixels_per_second,
                frame.metadata.frame_interval_inputs
                    .major_scroll_speed_in_pixels_per_second);
      EndTest();
    }
  }

 private:
  constexpr static int kScrollDelta = 10;
  bool has_activated_ = false;
  bool has_scrolled_ = false;
  base::TimeTicks last_frame_time_;
  base::TimeDelta frame_time_delta_;
};

MULTI_THREAD_TEST_F(LayerTreeHostScrollTestScrollFrameIntervalInputs);

struct OverscrollTestState {
  bool enable_overscroll_effect_on_non_root = false;
  gfx::Point input_point;
  gfx::Vector2dF expected_unused_scroll_delta;
  bool expected_did_overscroll_root = false;
};
class LayerTreeHostScrollTestOverscroll : public LayerTreeHostScrollTest {
 public:
  explicit LayerTreeHostScrollTestOverscroll(OverscrollTestState state)
      : state_(state) {
    scoped_feature_list_.InitWithFeatureState(
        ::features::kOverscrollEffectOnNonRootScrollers,
        state_.enable_overscroll_effect_on_non_root);
  }
  void SetupTree() override {
    // Set up viewport.
    SetInitialRootBounds(gfx::Size(100, 100));
    LayerTreeHostScrollTest::SetupTree();

    Layer* root = layer_tree_host()->root_layer();
    ASSERT_TRUE(root);
    Layer* root_scroll_layer =
        layer_tree_host()->OuterViewportScrollLayerForTesting();

    // Non-root scrollable child inside the viewport.
    child_ = Layer::Create();
    child_->SetElementId(LayerIdToElementIdForTesting(child_->id()));
    child_->SetIsDrawable(true);
    child_->SetHitTestable(true);
    child_->SetBounds(gfx::Size(200, 200));
    CopyProperties(root_scroll_layer, child_.get());
    CreateTransformNode(child_.get()).post_translation =
        gfx::Vector2dF(5.f, 5.f);
    CreateScrollNode(child_.get(), root->bounds());
    root->AddChild(child_);
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void DidActivateTreeOnThread(LayerTreeHostImpl* impl) override {
    if (impl->active_tree()->source_frame_number() != 0) {
      return;
    }
    const gfx::Vector2dF latch_delta(1.f, 1.f);
    const gfx::Vector2dF overscroll_delta(-10.f, -10.f);

    auto& input_handler = impl->GetInputHandler();

    {
      auto state = BeginState(state_.input_point, latch_delta);
      InputHandler::ScrollStatus status = input_handler.ScrollBegin(
          state.get(), ui::ScrollInputType::kTouchscreen);
      EXPECT_EQ(ScrollThread::kScrollOnImplThread, status.thread);
    }

    const gfx::Vector2dF scroll_delta = -latch_delta + overscroll_delta;
    // We are expecting overscroll only.
    EXPECT_FALSE(
        input_handler
            .ScrollUpdate(UpdateState(state_.input_point, scroll_delta))
            .did_scroll);

    const InputHandlerScrollResult result = input_handler.ScrollUpdate(
        UpdateState(state_.input_point, overscroll_delta));
    EXPECT_FALSE(result.did_scroll);
    EXPECT_EQ(result.unused_scroll_delta, state_.expected_unused_scroll_delta);
    EXPECT_EQ(result.did_overscroll_root, state_.expected_did_overscroll_root);

    input_handler.ScrollEnd(/*should_snap=*/false, std::nullopt);
    EndTest();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_refptr<Layer> child_;
  const OverscrollTestState state_;
};

class LayerTreeHostScrollTestOverscroll_Root
    : public LayerTreeHostScrollTestOverscroll {
 public:
  LayerTreeHostScrollTestOverscroll_Root()
      : LayerTreeHostScrollTestOverscroll{
            OverscrollTestState{.input_point = {0, 0},
                                .expected_unused_scroll_delta = {-10, -10},
                                .expected_did_overscroll_root = true}} {}
};
MULTI_THREAD_TEST_F(LayerTreeHostScrollTestOverscroll_Root);

class LayerTreeHostScrollTestOverscroll_EnableNonRootOverscroll_Root
    : public LayerTreeHostScrollTestOverscroll {
 public:
  LayerTreeHostScrollTestOverscroll_EnableNonRootOverscroll_Root()
      : LayerTreeHostScrollTestOverscroll{
            OverscrollTestState{.enable_overscroll_effect_on_non_root = true,
                                .input_point = {0, 0},
                                .expected_unused_scroll_delta = {-10, -10},
                                .expected_did_overscroll_root = true}} {}
};
MULTI_THREAD_TEST_F(
    LayerTreeHostScrollTestOverscroll_EnableNonRootOverscroll_Root);

class LayerTreeHostScrollTestOverscroll_Child
    : public LayerTreeHostScrollTestOverscroll {
 public:
  LayerTreeHostScrollTestOverscroll_Child()
      : LayerTreeHostScrollTestOverscroll{
            OverscrollTestState{.input_point = {10, 10},
                                .expected_unused_scroll_delta = {0, 0},
                                .expected_did_overscroll_root = false}} {}
};
MULTI_THREAD_TEST_F(LayerTreeHostScrollTestOverscroll_Child);

class LayerTreeHostScrollTestOverscroll_EnableNonRootOverscroll_Child
    : public LayerTreeHostScrollTestOverscroll {
 public:
  LayerTreeHostScrollTestOverscroll_EnableNonRootOverscroll_Child()
      : LayerTreeHostScrollTestOverscroll{
            OverscrollTestState{.enable_overscroll_effect_on_non_root = true,
                                .input_point = {10, 10},
                                .expected_unused_scroll_delta = {-10, -10},
                                .expected_did_overscroll_root = false}} {}
};
MULTI_THREAD_TEST_F(
    LayerTreeHostScrollTestOverscroll_EnableNonRootOverscroll_Child);

// Checks the order in which the client gets the viewport changes, which have
// the browser controls in them, and the scroll offset that the compositor
// sends with one update.
class LayerTreeHostScrollTestViewportChangesAndScrollOrder
    : public LayerTreeHostScrollTest {
 protected:
  enum class Update { kViewportChanges, kScroll, kScrollAnimationEnd };

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void BeginMainFrame(const viz::BeginFrameArgs& args) override {
    if (did_check_order_) {
      return;
    }
    did_check_order_ = true;

    // Controls that grow without either edge shrinking expand the scroll range,
    // so viewport changes arrive before scroll deltas.
    EXPECT_THAT(
        ApplyUpdate(/*top_controls_delta=*/0.5f, /*bottom_controls_delta=*/0),
        ::testing::ElementsAre(Update::kViewportChanges, Update::kScroll));

    EXPECT_THAT(
        ApplyUpdate(/*top_controls_delta=*/0, /*bottom_controls_delta=*/0.5f),
        ::testing::ElementsAre(Update::kViewportChanges, Update::kScroll));

    EXPECT_THAT(
        ApplyUpdate(/*top_controls_delta=*/0.5f,
                    /*bottom_controls_delta=*/0.5f),
        ::testing::ElementsAre(Update::kViewportChanges, Update::kScroll));

    // Shrinking either edge keeps scroll deltas first.
    EXPECT_THAT(
        ApplyUpdate(/*top_controls_delta=*/-0.5f, /*bottom_controls_delta=*/0),
        ::testing::ElementsAre(Update::kScroll, Update::kViewportChanges));

    EXPECT_THAT(
        ApplyUpdate(/*top_controls_delta=*/0, /*bottom_controls_delta=*/-0.5f),
        ::testing::ElementsAre(Update::kScroll, Update::kViewportChanges));

    EXPECT_THAT(
        ApplyUpdate(/*top_controls_delta=*/0.5f,
                    /*bottom_controls_delta=*/-0.5f),
        ::testing::ElementsAre(Update::kScroll, Update::kViewportChanges));

    EXPECT_THAT(
        ApplyUpdate(/*top_controls_delta=*/-0.5f,
                    /*bottom_controls_delta=*/0.5f),
        ::testing::ElementsAre(Update::kScroll, Update::kViewportChanges));

    // Scroll animation end notifications run after scrolls and viewport
    // changes even when growing controls apply viewport changes first.
    {
      CompositorCommitData start_animation;
      start_animation.ongoing_scroll_animation = true;
      start_animation.manipulation_info = kManipulationInfoWheel;
      layer_tree_host()->ApplyCompositorChanges(&start_animation);

      layer_tree_host()->RequestScrollAnimationEndNotification(
          base::BindOnce(&LayerTreeHostScrollTestViewportChangesAndScrollOrder::
                             OnScrollAnimationEnd,
                         base::Unretained(this)));
      EXPECT_THAT(
          ApplyUpdate(/*top_controls_delta=*/0.5f, /*bottom_controls_delta=*/0),
          ::testing::ElementsAre(Update::kViewportChanges, Update::kScroll,
                                 Update::kScrollAnimationEnd));
    }

    EndTest();
  }

  // Applies an update that moves the browser controls by the given deltas and
  // scrolls the outer viewport. Returns what the client got, in order.
  std::vector<Update> ApplyUpdate(float top_controls_delta,
                                  float bottom_controls_delta) {
    CompositorCommitData commit_data;
    commit_data.top_controls_delta = top_controls_delta;
    commit_data.bottom_controls_delta = bottom_controls_delta;
    commit_data.scrolls.emplace_back(
        layer_tree_host()->OuterViewportScrollLayerForTesting()->element_id(),
        gfx::Vector2dF(0, 10), std::nullopt);
    updates_.clear();
    layer_tree_host()->ApplyCompositorChanges(&commit_data);
    return updates_;
  }

  void ApplyViewportChanges(const ApplyViewportChangesArgs& args) override {
    updates_.push_back(Update::kViewportChanges);
  }

  void DidScrollOuterViewport(const gfx::PointF& scroll_offset) override {
    updates_.push_back(Update::kScroll);
  }

  void OnScrollAnimationEnd() {
    updates_.push_back(Update::kScrollAnimationEnd);
  }

 private:
  bool did_check_order_ = false;
  std::vector<Update> updates_;
};

SINGLE_AND_MULTI_THREAD_TEST_F(
    LayerTreeHostScrollTestViewportChangesAndScrollOrder);

// When growing browser controls arrive with a negative vertical inner viewport
// delta or a page scale change, ApplyViewportChanges() splits the client update
// so the inner viewport and scale update before the controls grow, then the
// outer viewport scroll arrives untouched.
class LayerTreeHostScrollTestGrowingControlsSplitsViewportChanges
    : public LayerTreeHostScrollTest {
 protected:
  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void BeginMainFrame(const viz::BeginFrameArgs& args) override {
    if (did_check_) {
      return;
    }
    did_check_ = true;

    SetScrollOffset(OuterViewport(), gfx::PointF(0, 20));

    // Growing controls with negative inner Y delta splits into two viewport
    // calls before the outer viewport scroll. On the first commit of a host,
    // locking to kShown does not synthesize kBoth on the first call.
    {
      CompositorCommitData commit_data;
      commit_data.top_controls_delta = 0.5f;
      commit_data.inner_viewport_scroll = {
          InnerViewport()->element_id(), gfx::Vector2dF(3, -10), std::nullopt};
      commit_data.elastic_overscroll_delta = gfx::Vector2dF(0, 2);
      commit_data.browser_controls_constraint = BrowserControlsState::kShown;
      commit_data.browser_controls_constraint_changed = true;
      commit_data.scroll_end_data.done_containers.insert(
          OuterViewport()->element_id());
      commit_data.scrolls.emplace_back(OuterViewport()->element_id(),
                                       gfx::Vector2dF(0, 10), std::nullopt);
      ApplyUpdate(&commit_data);

      ASSERT_EQ(2u, viewport_calls_.size());
      EXPECT_EQ(gfx::Vector2dF(3, -10), viewport_calls_[0].inner_delta);
      EXPECT_EQ(gfx::Vector2dF(), viewport_calls_[0].elastic_overscroll_delta);
      EXPECT_EQ(1.0f, viewport_calls_[0].page_scale_delta);
      EXPECT_EQ(0.0f, viewport_calls_[0].top_controls_delta);
      EXPECT_EQ(0.0f, viewport_calls_[0].bottom_controls_delta);
      EXPECT_EQ(BrowserControlsState::kShown,
                viewport_calls_[0].browser_controls_constraint);
      EXPECT_FALSE(viewport_calls_[0].scroll_gesture_did_end);

      EXPECT_EQ(gfx::Vector2dF(), viewport_calls_[1].inner_delta);
      EXPECT_EQ(gfx::Vector2dF(0, 2),
                viewport_calls_[1].elastic_overscroll_delta);
      EXPECT_EQ(1.0f, viewport_calls_[1].page_scale_delta);
      EXPECT_EQ(0.5f, viewport_calls_[1].top_controls_delta);
      EXPECT_EQ(0.0f, viewport_calls_[1].bottom_controls_delta);
      EXPECT_EQ(BrowserControlsState::kShown,
                viewport_calls_[1].browser_controls_constraint);
      EXPECT_TRUE(viewport_calls_[1].scroll_gesture_did_end);

      EXPECT_THAT(outer_scrolls_, ::testing::ElementsAre(gfx::PointF(0, 30)));
      EXPECT_EQ(2u, viewport_calls_before_first_outer_scroll_);
    }

    // Growing controls with negative inner Y delta and no outer scroll does not
    // touch the outer viewport.
    {
      CompositorCommitData commit_data;
      commit_data.top_controls_delta = 0.25f;
      commit_data.inner_viewport_scroll = {InnerViewport()->element_id(),
                                           gfx::Vector2dF(0, -5), std::nullopt};
      ApplyUpdate(&commit_data);

      EXPECT_EQ(2u, viewport_calls_.size());
      EXPECT_TRUE(outer_scrolls_.empty());
      EXPECT_EQ(gfx::PointF(0, 30), CurrentScrollOffset(OuterViewport()));
    }

    // Zoom-in applies page scale and inner delta together before controls,
    // preserving pinch state on both calls.
    {
      CompositorCommitData commit_data;
      commit_data.top_controls_delta = 0.25f;
      commit_data.page_scale_delta = 2.0f;
      commit_data.is_pinch_gesture_active = true;
      commit_data.inner_viewport_scroll = {InnerViewport()->element_id(),
                                           gfx::Vector2dF(4, 6), std::nullopt};
      ApplyUpdate(&commit_data);

      ASSERT_EQ(2u, viewport_calls_.size());
      EXPECT_EQ(gfx::Vector2dF(4, 6), viewport_calls_[0].inner_delta);
      EXPECT_EQ(2.0f, viewport_calls_[0].page_scale_delta);
      EXPECT_TRUE(viewport_calls_[0].is_pinch_gesture_active);
      EXPECT_EQ(0.0f, viewport_calls_[0].top_controls_delta);

      EXPECT_EQ(gfx::Vector2dF(), viewport_calls_[1].inner_delta);
      EXPECT_EQ(1.0f, viewport_calls_[1].page_scale_delta);
      EXPECT_TRUE(viewport_calls_[1].is_pinch_gesture_active);
      EXPECT_EQ(0.25f, viewport_calls_[1].top_controls_delta);
    }

    // Zoom-out applies page scale and inner delta together before controls.
    {
      CompositorCommitData commit_data;
      commit_data.bottom_controls_delta = 0.25f;
      commit_data.page_scale_delta = 0.5f;
      commit_data.inner_viewport_scroll = {InnerViewport()->element_id(),
                                           gfx::Vector2dF(-4, 6), std::nullopt};
      ApplyUpdate(&commit_data);

      ASSERT_EQ(2u, viewport_calls_.size());
      EXPECT_EQ(gfx::Vector2dF(-4, 6), viewport_calls_[0].inner_delta);
      EXPECT_EQ(0.5f, viewport_calls_[0].page_scale_delta);
      EXPECT_EQ(0.0f, viewport_calls_[0].bottom_controls_delta);

      EXPECT_EQ(gfx::Vector2dF(), viewport_calls_[1].inner_delta);
      EXPECT_EQ(1.0f, viewport_calls_[1].page_scale_delta);
      EXPECT_EQ(0.25f, viewport_calls_[1].bottom_controls_delta);
    }

    // Subsequent split commits keep the last delivered constraint on the first
    // call even if browser_controls_constraint_changed was cleared by a
    // pipelined commit.
    {
      CompositorCommitData set_hidden;
      set_hidden.browser_controls_constraint = BrowserControlsState::kHidden;
      set_hidden.browser_controls_constraint_changed = true;
      ApplyUpdate(&set_hidden);
      ASSERT_EQ(1u, viewport_calls_.size());
      EXPECT_EQ(BrowserControlsState::kHidden,
                viewport_calls_[0].browser_controls_constraint);

      CompositorCommitData grow_and_unlock_pipelined;
      grow_and_unlock_pipelined.top_controls_delta = 0.5f;
      grow_and_unlock_pipelined.inner_viewport_scroll = {
          InnerViewport()->element_id(), gfx::Vector2dF(0, -8), std::nullopt};
      grow_and_unlock_pipelined.browser_controls_constraint =
          BrowserControlsState::kBoth;
      grow_and_unlock_pipelined.browser_controls_constraint_changed = false;
      ApplyUpdate(&grow_and_unlock_pipelined);

      ASSERT_EQ(2u, viewport_calls_.size());
      EXPECT_EQ(BrowserControlsState::kHidden,
                viewport_calls_[0].browser_controls_constraint);
      EXPECT_EQ(BrowserControlsState::kBoth,
                viewport_calls_[1].browser_controls_constraint);
    }

    // Growing controls with non-negative inner Y delta and unit page scale
    // stays a single viewport call before the outer scroll.
    {
      CompositorCommitData commit_data;
      commit_data.top_controls_delta = 0.25f;
      commit_data.inner_viewport_scroll = {InnerViewport()->element_id(),
                                           gfx::Vector2dF(0, 5), std::nullopt};
      commit_data.scrolls.emplace_back(OuterViewport()->element_id(),
                                       gfx::Vector2dF(0, 5), std::nullopt);
      ApplyUpdate(&commit_data);

      EXPECT_EQ(1u, viewport_calls_.size());
      EXPECT_EQ(1u, viewport_calls_before_first_outer_scroll_);
    }

    // Shrinking controls keeps the outer scroll first and one viewport call.
    {
      CompositorCommitData commit_data;
      commit_data.top_controls_delta = -0.5f;
      commit_data.inner_viewport_scroll = {InnerViewport()->element_id(),
                                           gfx::Vector2dF(0, -5), std::nullopt};
      commit_data.scrolls.emplace_back(OuterViewport()->element_id(),
                                       gfx::Vector2dF(0, -5), std::nullopt);
      ApplyUpdate(&commit_data);

      EXPECT_EQ(1u, viewport_calls_.size());
      EXPECT_EQ(0u, viewport_calls_before_first_outer_scroll_);
    }

    EndTest();
  }

  Layer* InnerViewport() {
    return layer_tree_host()->InnerViewportScrollLayerForTesting();
  }

  Layer* OuterViewport() {
    return layer_tree_host()->OuterViewportScrollLayerForTesting();
  }

  void ApplyUpdate(CompositorCommitData* commit_data) {
    viewport_calls_.clear();
    outer_scrolls_.clear();
    viewport_calls_before_first_outer_scroll_ = 0;
    layer_tree_host()->ApplyCompositorChanges(commit_data);
  }

  void ApplyViewportChanges(const ApplyViewportChangesArgs& args) override {
    viewport_calls_.push_back(args);
  }

  void DidScrollOuterViewport(const gfx::PointF& scroll_offset) override {
    if (outer_scrolls_.empty()) {
      viewport_calls_before_first_outer_scroll_ = viewport_calls_.size();
    }
    outer_scrolls_.push_back(scroll_offset);
  }

 private:
  bool did_check_ = false;
  std::vector<ApplyViewportChangesArgs> viewport_calls_;
  std::vector<gfx::PointF> outer_scrolls_;
  size_t viewport_calls_before_first_outer_scroll_ = 0;
};

SINGLE_AND_MULTI_THREAD_TEST_F(
    LayerTreeHostScrollTestGrowingControlsSplitsViewportChanges);

}  // namespace
}  // namespace cc
