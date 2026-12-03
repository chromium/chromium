// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/compositing/paint_artifact_compositor.h"

#include <array>
#include <memory>
#include <ranges>

#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_simple_task_runner.h"
#include "build/build_config.h"
#include "cc/input/hit_test_opaqueness.h"
#include "cc/input/main_thread_scrolling_reason.h"
#include "cc/layers/layer.h"
#include "cc/layers/layer_impl.h"
#include "cc/layers/painted_scrollbar_layer.h"
#include "cc/paint/paint_color.h"
#include "cc/test/fake_impl_task_runner_provider.h"
#include "cc/test/fake_layer_tree_frame_sink.h"
#include "cc/test/fake_layer_tree_host_delegate.h"
#include "cc/test/fake_layer_tree_host_impl.h"
#include "cc/test/fake_scrollbar.h"
#include "cc/test/test_task_graph_runner.h"
#include "cc/trees/clip_node.h"
#include "cc/trees/effect_node.h"
#include "cc/trees/layer_tree_host.h"
#include "cc/trees/layer_tree_impl.h"
#include "cc/trees/layer_tree_settings.h"
#include "cc/trees/property_tree.h"
#include "cc/trees/scroll_node.h"
#include "cc/trees/transform_node.h"
#include "cc/view_transition/view_transition_request.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/graphics/paint/clip_paint_property_node.h"
#include "third_party/blink/renderer/platform/graphics/paint/effect_paint_property_node.h"
#include "third_party/blink/renderer/platform/graphics/paint/geometry_mapper.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_artifact.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_frame_security_origin.h"
#include "third_party/blink/renderer/platform/graphics/paint/property_tree_state.h"
#include "third_party/blink/renderer/platform/graphics/paint/scroll_paint_property_node.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/json/json_values.h"
#include "third_party/blink/renderer/platform/testing/fake_display_item_client.h"
#include "third_party/blink/renderer/platform/testing/layer_tree_host_embedder.h"
#include "third_party/blink/renderer/platform/testing/paint_property_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/paint_test_configurations.h"
#include "third_party/blink/renderer/platform/testing/picture_matchers.h"
#include "third_party/blink/renderer/platform/testing/test_paint_artifact.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/skia/include/core/SkBlendMode.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/geometry/test/geometry_util.h"

namespace blink {
namespace {

using testing::ElementsAre;
using testing::Pointee;

gfx::Transform Translation(SkScalar x, SkScalar y) {
  gfx::Transform transform;
  transform.Translate(x, y);
  return transform;
}

class MockScrollCallbacks : public CompositorScrollCallbacks {
 public:
  MOCK_METHOD4(DidCompositorScroll,
               void(CompositorElementId,
                    const gfx::PointF&,
                    cc::ScrollSourceType type,
                    const std::optional<cc::TargetSnapAreaElementIds>&));
  MOCK_METHOD2(DidChangeScrollbarsHidden, void(CompositorElementId, bool));

  base::WeakPtr<MockScrollCallbacks> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockScrollCallbacks> weak_ptr_factory_{this};
};

class PaintArtifactCompositorTest : public testing::Test,
                                    public PaintTestConfigurations {
 protected:
  PaintArtifactCompositorTest()
      : task_runner_(base::MakeRefCounted<base::TestSimpleTaskRunner>()),
        task_runner_current_default_handle_(task_runner_) {}

  void SetUp() override {
    // Delay constructing the compositor until after the feature is set.
    paint_artifact_compositor_ = MakeGarbageCollected<PaintArtifactCompositor>(
        scroll_callbacks_.GetWeakPtr());
    // Prefer lcd-text by default for tests.
    paint_artifact_compositor_->SetLCDTextPreference(
        LCDTextPreference::kStronglyPreferred);

    // Uses a LayerTreeHostDelegate that will make a LayerTreeFrameSink to allow
    // the compositor to run and submit frames.
    layer_tree_ = std::make_unique<LayerTreeHostEmbedder>(
        &layer_tree_host_delegate_,
        /*single_thread_delegate=*/nullptr);
    layer_tree_host_delegate_.SetLayerTreeHost(layer_tree_->layer_tree_host());
    layer_tree_->layer_tree_host()->SetRootLayer(
        paint_artifact_compositor_->RootLayer());
  }

  void TearDown() override {
    // Make sure we remove all child layers to satisfy destructor
    // child layer element id DCHECK.
    WillBeRemovedFromFrame();
    layer_tree_host_delegate_.SetLayerTreeHost(nullptr);
  }

  cc::PropertyTrees& GetPropertyTrees() {
    return *layer_tree_->layer_tree_host()->property_trees();
  }

  // Evaluates `cc::LayerImpl::OpaqueToHitTest()` against a copy of
  // `GetPropertyTrees()` with `effect_tree_index` and `hit_test_opaqueness`
  // synced from `layer`.
  bool OpaqueToHitTest(const cc::Layer* layer) {
    cc::FakeImplTaskRunnerProvider task_runner_provider;
    cc::TestTaskGraphRunner task_graph_runner;
    cc::FakeLayerTreeHostImpl host_impl(&task_runner_provider,
                                        &task_graph_runner);
    cc::LayerTreeImpl* impl_tree = host_impl.active_tree();
    *impl_tree->property_trees() = GetPropertyTrees();
    std::unique_ptr<cc::LayerImpl> impl_layer =
        layer->CreateLayerImpl(impl_tree);
    impl_layer->SetEffectTreeIndex(layer->effect_tree_index());
    impl_layer->SetHitTestOpaqueness(layer->hit_test_opaqueness());
    return impl_layer->OpaqueToHitTest();
  }

  const cc::TransformNode& GetTransformNode(const cc::Layer* layer) {
    return GetPropertyTrees().transform_tree().Node(
        layer->transform_tree_index());
  }

  const cc::EffectNode& GetEffectNode(const cc::Layer* layer) {
    return GetPropertyTrees().effect_tree().Node(layer->effect_tree_index());
  }

  cc::LayerTreeHost& GetLayerTreeHost() {
    return *layer_tree_->layer_tree_host();
  }

  int ElementIdToEffectNodeIndex(CompositorElementId element_id) {
    auto* property_trees = layer_tree_->layer_tree_host()->property_trees();
    const auto* node =
        property_trees->effect_tree().FindNodeFromElementId(element_id);
    return node ? node->id : -1;
  }

  int ElementIdToTransformNodeIndex(CompositorElementId element_id) {
    auto* property_trees = layer_tree_->layer_tree_host()->property_trees();
    const auto* node =
        property_trees->transform_tree().FindNodeFromElementId(element_id);
    return node ? node->id : -1;
  }

  int ElementIdToScrollNodeIndex(CompositorElementId element_id) {
    auto* property_trees = layer_tree_->layer_tree_host()->property_trees();
    const auto* node =
        property_trees->scroll_tree().FindNodeFromElementId(element_id);
    return node ? node->id : -1;
  }

  using ViewportProperties = PaintArtifactCompositor::ViewportProperties;

  void Update(
      const PaintArtifact& artifact,
      const ViewportProperties& viewport_properties = ViewportProperties(),
      const StackTransformPaintPropertyNodeVector& scroll_translation_nodes =
          {}) {
    paint_artifact_compositor_->SetNeedsUpdate();
    paint_artifact_compositor_->Update(artifact, viewport_properties,
                                       scroll_translation_nodes, {});
    layer_tree_->layer_tree_host()->RequestMainFrameUpdate(false);
    layer_tree_->layer_tree_host()->UpdateLayers();
  }

  void WillBeRemovedFromFrame() {
    paint_artifact_compositor_->WillBeRemovedFromFrame();
  }

  cc::Layer* RootLayer() { return paint_artifact_compositor_->RootLayer(); }

  // Returns the |num|th scroll hit test layer.
  cc::Layer* ScrollHitTestLayerAt(size_t num) {
    const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
    for (auto& layer : RootLayer()->children()) {
      if (scroll_tree.FindNodeFromElementId(layer->element_id())) {
        if (num == 0)
          return layer.get();
        num--;
      }
    }
    return nullptr;
  }

  // Returns the |num|th non-scrollable content layer.
  cc::Layer* NonScrollHitTestLayerAt(size_t num) {
    const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
    for (auto& layer : RootLayer()->children()) {
      if (!scroll_tree.FindNodeFromElementId(layer->element_id())) {
        if (num == 0)
          return layer.get();
        num--;
      }
    }
    return nullptr;
  }

  size_t LayerCount() { return RootLayer()->children().size(); }

  cc::Layer* LayerAt(unsigned index) {
    return RootLayer()->children()[index].get();
  }

  size_t SynthesizedClipLayerCount() {
    return paint_artifact_compositor_->SynthesizedClipLayersForTesting().size();
  }

  cc::Layer* SynthesizedClipLayerAt(unsigned index) {
    return paint_artifact_compositor_->SynthesizedClipLayersForTesting()[index];
  }

  // Return the index of |layer| in the root layer list, or -1 if not found.
  int LayerIndex(const cc::Layer* layer) {
    int i = 0;
    for (auto& child : RootLayer()->children()) {
      if (child.get() == layer)
        return i;
      i++;
    }
    return -1;
  }

  void UpdateWithEffectivelyInvisibleChunk(bool include_preceding_chunk,
                                           bool include_subsequent_chunk) {
    TestPaintArtifact artifact;
    if (include_preceding_chunk)
      artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 10, 10), Color::kBlack);
    artifact.Chunk().EffectivelyInvisible().RectDrawing(
        gfx::Rect(10, 0, 10, 10), Color(255, 0, 0));
    if (include_subsequent_chunk)
      artifact.Chunk().RectDrawing(gfx::Rect(0, 10, 10, 10), Color::kWhite);
    Update(artifact.Build());
  }

  MockScrollCallbacks& ScrollCallbacks() { return scroll_callbacks_; }

  PaintArtifactCompositor& GetPaintArtifactCompositor() {
    return *paint_artifact_compositor_;
  }

  int CcNodeId(const PaintPropertyNode& node) {
    return node.CcNodeId(GetPropertyTrees().sequence_number());
  }

 private:
  MockScrollCallbacks scroll_callbacks_;
  Persistent<PaintArtifactCompositor> paint_artifact_compositor_;
  scoped_refptr<base::TestSimpleTaskRunner> task_runner_;
  base::SingleThreadTaskRunner::CurrentDefaultHandle
      task_runner_current_default_handle_;
  cc::FakeLayerTreeHostDelegate layer_tree_host_delegate_;
  std::unique_ptr<LayerTreeHostEmbedder> layer_tree_;
};

INSTANTIATE_PAINT_TEST_SUITE_P(PaintArtifactCompositorTest);


TEST_P(PaintArtifactCompositorTest, EmptyPaintArtifact) {
  Update(*MakeGarbageCollected<PaintArtifact>());
  EXPECT_TRUE(RootLayer()->children().empty());
}

TEST_P(PaintArtifactCompositorTest, OneChunkWithAnOffset) {
  TestPaintArtifact artifact;
  artifact.Chunk().RectDrawing(gfx::Rect(50, -50, 100, 100), Color::kWhite);
  Update(artifact.Build());

  ASSERT_EQ(1u, LayerCount());
  const cc::Layer* child = LayerAt(0);
  EXPECT_THAT(
      child->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kWhite)));
  EXPECT_EQ(Translation(50, -50), child->ScreenSpaceTransform());
  EXPECT_EQ(gfx::Size(100, 100), child->bounds());
  EXPECT_FALSE(GetTransformNode(child).transform_changed());
}

TEST_P(PaintArtifactCompositorTest, MergeDistanceLimit0) {
  gfx::Rect bounds(100, 100);
  TestPaintArtifact ta;
  ta.Chunk().Bounds(bounds).Chunk().Bounds(bounds).Chunk().Bounds(bounds);
  const auto& artifact = ta.Build();
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());

  // No merge with merge distance limit 0.
  base::test::ScopedFeatureList feature;
  feature.InitAndEnableFeatureWithParameters(features::kLimitLayerMergeDistance,
                                             {{"limit", "0"}});
  Update(artifact);
  EXPECT_EQ(3u, LayerCount());
}

TEST_P(PaintArtifactCompositorTest, MergeDistanceLimit1) {
  gfx::Rect bounds(100, 100);
  // The foreign layer doesn't overlap with other chunks.
  gfx::Point foreign_layer_origin(200, 200);
  TestPaintArtifact ta;
  ta.Chunk().Bounds(bounds).Chunk().Bounds(bounds).Chunk().Bounds(bounds);
  ta.ForeignLayerChunk(cc::Layer::Create(), foreign_layer_origin);
  ta.Chunk().Bounds(bounds).Chunk().Bounds(bounds).Chunk().Bounds(bounds);
  const auto& artifact = ta.Build();
  Update(artifact);
  ASSERT_EQ(2u, LayerCount());

  // Only merge mergeable adjacent layers.
  base::test::ScopedFeatureList feature;
  feature.InitAndEnableFeatureWithParameters(features::kLimitLayerMergeDistance,
                                             {{"limit", "1"}});
  Update(artifact);
  EXPECT_EQ(3u, LayerCount());
}

TEST_P(PaintArtifactCompositorTest, MergeDistanceLimit2) {
  gfx::Rect bounds(100, 100);
  // The foreign layers don't overlap with the non-foreign-layer chunks.
  gfx::Point foreign_layer_origin(200, 200);

  // One foreign layer between other mergeable layers.
  TestPaintArtifact ta1;
  ta1.Chunk().Bounds(bounds).Chunk().Bounds(bounds).Chunk().Bounds(bounds);
  ta1.ForeignLayerChunk(cc::Layer::Create(), foreign_layer_origin);
  ta1.Chunk().Bounds(bounds).Chunk().Bounds(bounds).Chunk().Bounds(bounds);

  // Three foreign layers between other mergeable layers.
  TestPaintArtifact ta2;
  ta2.Chunk().Bounds(bounds).Chunk().Bounds(bounds).Chunk().Bounds(bounds);
  ta2.ForeignLayerChunk(cc::Layer::Create(), foreign_layer_origin);
  ta2.ForeignLayerChunk(cc::Layer::Create(), foreign_layer_origin);
  ta2.Chunk().Bounds(bounds).Chunk().Bounds(bounds).Chunk().Bounds(bounds);

  const auto& artifact1 = ta1.Build();
  const auto& artifact2 = ta2.Build();
  Update(artifact1);
  ASSERT_EQ(2u, LayerCount());
  Update(artifact2);
  ASSERT_EQ(3u, LayerCount());

  base::test::ScopedFeatureList feature;
  feature.InitAndEnableFeatureWithParameters(features::kLimitLayerMergeDistance,
                                             {{"limit", "2"}});
  Update(artifact1);
  EXPECT_EQ(2u, LayerCount());
  Update(artifact2);
  EXPECT_EQ(4u, LayerCount());
}

TEST_P(PaintArtifactCompositorTest, OneTransform) {
  // A 90 degree clockwise rotation about (100, 100).
  auto* transform =
      CreateTransform(t0(), MakeRotationMatrix(90), gfx::Point3F(100, 100, 0),
                      {CompositingReason::k3DTransform});

  TestPaintArtifact artifact;
  artifact.Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kGray);
  artifact.Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(100, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  ASSERT_EQ(2u, LayerCount());
  {
    const cc::Layer* layer = LayerAt(0);
    EXPECT_TRUE(GetTransformNode(layer).transform_changed());

    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(100, 0, 100, 100), Color::kBlack));

    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
    EXPECT_EQ(
        gfx::RectF(100, 0, 100, 100),
        layer->ScreenSpaceTransform().MapRect(gfx::RectF(0, 0, 100, 100)));
  }
  {
    const cc::Layer* layer = LayerAt(1);
    EXPECT_FALSE(GetTransformNode(layer).transform_changed());
    EXPECT_THAT(
        layer->GetPicture(),
        Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kGray)));
    EXPECT_EQ(gfx::Transform(), layer->ScreenSpaceTransform());
  }
}

TEST_P(PaintArtifactCompositorTest, OneTransformWithAlias) {
  // A 90 degree clockwise rotation about (100, 100).
  auto* real_transform =
      CreateTransform(t0(), MakeRotationMatrix(90), gfx::Point3F(100, 100, 0),
                      {CompositingReason::k3DTransform});
  auto* transform = TransformPaintPropertyNodeAlias::Create(*real_transform);

  TestPaintArtifact artifact;
  artifact.Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kGray);
  artifact.Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(100, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  ASSERT_EQ(2u, LayerCount());
  {
    const cc::Layer* layer = LayerAt(0);
    EXPECT_TRUE(GetTransformNode(layer).transform_changed());

    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(100, 0, 100, 100), Color::kBlack));

    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
    EXPECT_EQ(
        gfx::RectF(100, 0, 100, 100),
        layer->ScreenSpaceTransform().MapRect(gfx::RectF(0, 0, 100, 100)));
  }
  {
    const cc::Layer* layer = LayerAt(1);
    EXPECT_FALSE(GetTransformNode(layer).transform_changed());
    EXPECT_THAT(
        layer->GetPicture(),
        Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kGray)));
    EXPECT_EQ(gfx::Transform(), layer->ScreenSpaceTransform());
  }
}

TEST_P(PaintArtifactCompositorTest, TransformCombining) {
  // A translation by (5, 5) within a 2x scale about (10, 10).
  auto* transform1 =
      CreateTransform(t0(), MakeScaleMatrix(2), gfx::Point3F(10, 10, 0),
                      {CompositingReason::k3DTransform});
  auto* transform2 =
      CreateTransform(*transform1, MakeTranslationMatrix(5, 5), gfx::Point3F(),
                      {CompositingReason::kWillChangeTransform});

  TestPaintArtifact artifact;
  artifact.Chunk(*transform1, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 200), Color::kWhite);
  artifact.Chunk(*transform2, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 200), Color::kBlack);
  Update(artifact.Build());

  ASSERT_EQ(2u, LayerCount());
  {
    const cc::Layer* layer = LayerAt(0);
    EXPECT_TRUE(GetTransformNode(layer).transform_changed());
    EXPECT_THAT(
        layer->GetPicture(),
        Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 200), Color::kWhite)));
    EXPECT_EQ(
        gfx::RectF(-10, -10, 600, 400),
        layer->ScreenSpaceTransform().MapRect(gfx::RectF(0, 0, 300, 200)));
  }
  {
    const cc::Layer* layer = LayerAt(1);
    EXPECT_TRUE(GetTransformNode(layer).transform_changed());
    EXPECT_THAT(
        layer->GetPicture(),
        Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 200), Color::kBlack)));
    EXPECT_EQ(gfx::RectF(0, 0, 600, 400), layer->ScreenSpaceTransform().MapRect(
                                              gfx::RectF(0, 0, 300, 200)));
  }
  EXPECT_NE(LayerAt(0)->transform_tree_index(),
            LayerAt(1)->transform_tree_index());
}

TEST_P(PaintArtifactCompositorTest, BackfaceVisibility) {
  TransformPaintPropertyNode::State backface_hidden_state;
  backface_hidden_state.backface_visibility =
      TransformPaintPropertyNode::BackfaceVisibility::kHidden;
  auto* backface_hidden_transform = TransformPaintPropertyNode::Create(
      t0(), std::move(backface_hidden_state));

  auto* backface_inherited_transform = TransformPaintPropertyNode::Create(
      *backface_hidden_transform, TransformPaintPropertyNode::State{});

  TransformPaintPropertyNode::State backface_visible_state;
  backface_visible_state.backface_visibility =
      TransformPaintPropertyNode::BackfaceVisibility::kVisible;
  auto* backface_visible_transform = TransformPaintPropertyNode::Create(
      *backface_hidden_transform, std::move(backface_visible_state));

  TestPaintArtifact artifact;
  artifact.Chunk(*backface_hidden_transform, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 200), Color::kWhite);
  artifact.Chunk(*backface_inherited_transform, c0(), e0())
      .RectDrawing(gfx::Rect(100, 100, 100, 100), Color::kBlack);
  artifact.Chunk(*backface_visible_transform, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 200), Color::kDarkGray);
  Update(artifact.Build());

  ASSERT_EQ(2u, LayerCount());
  EXPECT_THAT(
      LayerAt(0)->GetPicture(),
      Pointee(DrawsRectangles(Vector<RectWithColor>{
          RectWithColor(gfx::RectF(0, 0, 300, 200), Color::kWhite),
          RectWithColor(gfx::RectF(100, 100, 100, 100), Color::kBlack)})));
  EXPECT_THAT(
      LayerAt(1)->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 200), Color::kDarkGray)));
}

TEST_P(PaintArtifactCompositorTest, FlattensInheritedTransform) {
  for (bool transform_is_flattened : {true, false}) {
    SCOPED_TRACE(transform_is_flattened);

    // The flattens_inherited_transform bit corresponds to whether the _parent_
    // transform node flattens the transform. This is because Blink's notion of
    // flattening determines whether content within the node's local transform
    // is flattened, while cc's notion applies in the parent's coordinate space.
    auto* transform1 = CreateTransform(t0(), gfx::Transform());
    auto* transform2 =
        CreateTransform(*transform1, MakeRotationMatrix(0, 45, 0));
    TransformPaintPropertyNode::State transform3_state{
        {MakeRotationMatrix(0, 45, 0)}};
    transform3_state.flattens_inherited_transform = transform_is_flattened;
    auto* transform3 = TransformPaintPropertyNode::Create(
        *transform2, std::move(transform3_state));

    TestPaintArtifact artifact;
    artifact.Chunk(*transform3, c0(), e0())
        .RectDrawing(gfx::Rect(0, 0, 300, 200), Color::kWhite);
    Update(artifact.Build());

    ASSERT_EQ(1u, LayerCount());
    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(
        layer->GetPicture(),
        Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 200), Color::kWhite)));

    // The leaf transform node should flatten its inherited transform node
    // if and only if the intermediate rotation transform in the Blink tree
    // flattens.
    const cc::TransformNode* transform_node3 =
        &GetPropertyTrees().transform_tree().Node(
            layer->transform_tree_index());
    EXPECT_EQ(transform_is_flattened,
              transform_node3->flattens_inherited_transform);

    // Given this, we should expect the correct screen space transform for
    // each case. If the transform was flattened, we should see it getting
    // an effective horizontal scale of 1/sqrt(2) each time, thus it gets
    // half as wide. If the transform was not flattened, we should see an
    // empty rectangle (as the total 90 degree rotation makes it
    // perpendicular to the viewport).
    gfx::RectF rect =
        layer->ScreenSpaceTransform().MapRect(gfx::RectF(0, 0, 100, 100));
    if (transform_is_flattened)
      EXPECT_RECTF_EQ(gfx::RectF(0, 0, 50, 100), rect);
    else
      EXPECT_TRUE(rect.IsEmpty());
  }
}

TEST_P(PaintArtifactCompositorTest, FlattensInheritedTransformWithAlias) {
  for (bool transform_is_flattened : {true, false}) {
    SCOPED_TRACE(transform_is_flattened);

    // The flattens_inherited_transform bit corresponds to whether the _parent_
    // transform node flattens the transform. This is because Blink's notion of
    // flattening determines whether content within the node's local transform
    // is flattened, while cc's notion applies in the parent's coordinate space.
    auto* real_transform1 = CreateTransform(t0(), gfx::Transform());
    auto* transform1 =
        TransformPaintPropertyNodeAlias::Create(*real_transform1);
    auto* real_transform2 =
        CreateTransform(*transform1, MakeRotationMatrix(0, 45, 0));
    auto* transform2 =
        TransformPaintPropertyNodeAlias::Create(*real_transform2);
    TransformPaintPropertyNode::State transform3_state{
        {MakeRotationMatrix(0, 45, 0)}};
    transform3_state.flattens_inherited_transform = transform_is_flattened;
    auto* real_transform3 = TransformPaintPropertyNode::Create(
        *transform2, std::move(transform3_state));
    auto* transform3 =
        TransformPaintPropertyNodeAlias::Create(*real_transform3);

    TestPaintArtifact artifact;
    artifact.Chunk(*transform3, c0(), e0())
        .RectDrawing(gfx::Rect(0, 0, 300, 200), Color::kWhite);
    Update(artifact.Build());

    ASSERT_EQ(1u, LayerCount());
    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(
        layer->GetPicture(),
        Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 200), Color::kWhite)));

    // The leaf transform node should flatten its inherited transform node
    // if and only if the intermediate rotation transform in the Blink tree
    // flattens.
    const cc::TransformNode* transform_node3 =
        &GetPropertyTrees().transform_tree().Node(
            layer->transform_tree_index());
    EXPECT_EQ(transform_is_flattened,
              transform_node3->flattens_inherited_transform);

    // Given this, we should expect the correct screen space transform for
    // each case. If the transform was flattened, we should see it getting
    // an effective horizontal scale of 1/sqrt(2) each time, thus it gets
    // half as wide. If the transform was not flattened, we should see an
    // empty rectangle (as the total 90 degree rotation makes it
    // perpendicular to the viewport).
    gfx::RectF rect =
        layer->ScreenSpaceTransform().MapRect(gfx::RectF(0, 0, 100, 100));
    if (transform_is_flattened)
      EXPECT_RECTF_EQ(gfx::RectF(0, 0, 50, 100), rect);
    else
      EXPECT_TRUE(rect.IsEmpty());
  }
}
TEST_P(PaintArtifactCompositorTest, SortingContextID) {
  // Has no 3D rendering context.
  auto* transform1 = CreateTransform(t0(), gfx::Transform());
  // Establishes a 3D rendering context.
  TransformPaintPropertyNode::State transform2_state;
  transform2_state.rendering_context_id = 1;
  transform2_state.direct_compositing_reasons = {
      CompositingReason::kWillChangeTransform};
  auto* transform2 = TransformPaintPropertyNode::Create(
      *transform1, std::move(transform2_state));
  // Extends the 3D rendering context of transform2.
  TransformPaintPropertyNode::State transform3_state;
  transform3_state.rendering_context_id = 1;
  transform3_state.direct_compositing_reasons = {
      CompositingReason::kWillChangeTransform};
  auto* transform3 = TransformPaintPropertyNode::Create(
      *transform2, std::move(transform3_state));
  // Establishes a 3D rendering context distinct from transform2.
  TransformPaintPropertyNode::State transform4_state;
  transform4_state.rendering_context_id = 2;
  transform4_state.direct_compositing_reasons = {
      CompositingReason::kWillChangeTransform};
  auto* transform4 = TransformPaintPropertyNode::Create(
      *transform2, std::move(transform4_state));

  TestPaintArtifact artifact;
  artifact.Chunk(*transform1, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 200), Color::kWhite);
  artifact.Chunk(*transform2, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 200), Color::kLightGray);
  artifact.Chunk(*transform3, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 200), Color::kDarkGray);
  artifact.Chunk(*transform4, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 200), Color::kBlack);
  Update(artifact.Build());

  ASSERT_EQ(4u, LayerCount());

  // The white layer is not 3D sorted.
  const cc::Layer* white_layer = LayerAt(0);
  EXPECT_THAT(
      white_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 200), Color::kWhite)));
  int white_sorting_context_id =
      GetTransformNode(white_layer).sorting_context_id;
  EXPECT_EQ(0, white_sorting_context_id);

  // The light gray layer is 3D sorted.
  const cc::Layer* light_gray_layer = LayerAt(1);
  EXPECT_THAT(
      light_gray_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 200), Color::kLightGray)));
  int light_gray_sorting_context_id =
      GetTransformNode(light_gray_layer).sorting_context_id;
  EXPECT_NE(0, light_gray_sorting_context_id);

  // The dark gray layer is 3D sorted with the light gray layer, but has a
  // separate transform node.
  const cc::Layer* dark_gray_layer = LayerAt(2);
  EXPECT_THAT(
      dark_gray_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 200), Color::kDarkGray)));
  int dark_gray_sorting_context_id =
      GetTransformNode(dark_gray_layer).sorting_context_id;
  EXPECT_EQ(light_gray_sorting_context_id, dark_gray_sorting_context_id);
  EXPECT_NE(light_gray_layer->transform_tree_index(),
            dark_gray_layer->transform_tree_index());

  // The black layer is 3D sorted, but in a separate context from the previous
  // layers.
  const cc::Layer* black_layer = LayerAt(3);
  EXPECT_THAT(
      black_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 200), Color::kBlack)));
  int black_sorting_context_id =
      GetTransformNode(black_layer).sorting_context_id;
  EXPECT_NE(0, black_sorting_context_id);
  EXPECT_NE(light_gray_sorting_context_id, black_sorting_context_id);
}

TEST_P(PaintArtifactCompositorTest, OneClip) {
  auto* clip = CreateClip(c0(), t0(), FloatRoundedRect(100, 100, 300, 200));

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *clip, e0())
      .RectDrawing(gfx::Rect(220, 80, 300, 200), Color::kBlack);
  Update(artifact.Build());

  ASSERT_EQ(1u, LayerCount());
  const cc::Layer* layer = LayerAt(0);
  // The layer is clipped.
  EXPECT_EQ(gfx::Size(180, 180), layer->bounds());
  EXPECT_EQ(gfx::Vector2dF(220, 100), layer->offset_to_transform_parent());
  EXPECT_THAT(
      layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 180), Color::kBlack)));
  EXPECT_EQ(Translation(220, 100), layer->ScreenSpaceTransform());

  const cc::ClipNode* clip_node =
      &GetPropertyTrees().clip_tree().Node(layer->clip_tree_index());
  EXPECT_TRUE(clip_node->AppliesLocalClip());
  EXPECT_EQ(gfx::RectF(100, 100, 300, 200), clip_node->clip);
}

TEST_P(PaintArtifactCompositorTest, OneClipWithAlias) {
  auto* real_clip =
      CreateClip(c0(), t0(), FloatRoundedRect(100, 100, 300, 200));
  auto* clip = ClipPaintPropertyNodeAlias::Create(*real_clip);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *clip, e0())
      .RectDrawing(gfx::Rect(220, 80, 300, 200), Color::kBlack);
  Update(artifact.Build());

  ASSERT_EQ(1u, LayerCount());
  const cc::Layer* layer = LayerAt(0);
  // The layer is clipped.
  EXPECT_EQ(gfx::Size(180, 180), layer->bounds());
  EXPECT_EQ(gfx::Vector2dF(220, 100), layer->offset_to_transform_parent());
  EXPECT_THAT(
      layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 300, 180), Color::kBlack)));
  EXPECT_EQ(Translation(220, 100), layer->ScreenSpaceTransform());

  const cc::ClipNode* clip_node =
      &GetPropertyTrees().clip_tree().Node(layer->clip_tree_index());
  EXPECT_TRUE(clip_node->AppliesLocalClip());
  EXPECT_EQ(gfx::RectF(100, 100, 300, 200), clip_node->clip);
}

TEST_P(PaintArtifactCompositorTest, NestedClips) {
  auto* transform1 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                                     {CompositingReason::kWillChangeTransform});
  auto* clip1 =
      CreateClip(c0(), *transform1, FloatRoundedRect(100, 100, 700, 700));

  auto* transform2 =
      CreateTransform(*transform1, gfx::Transform(), gfx::Point3F(),
                      {CompositingReason::kWillChangeTransform});
  auto* clip2 =
      CreateClip(*clip1, *transform2, FloatRoundedRect(200, 200, 700, 700));

  TestPaintArtifact artifact;
  artifact.Chunk(*transform1, *clip1, e0())
      .RectDrawing(gfx::Rect(300, 350, 100, 100), Color::kWhite);
  artifact.Chunk(*transform2, *clip2, e0())
      .RectDrawing(gfx::Rect(300, 350, 100, 100), Color::kLightGray);
  artifact.Chunk(*transform1, *clip1, e0())
      .RectDrawing(gfx::Rect(300, 350, 100, 100), Color::kDarkGray);
  artifact.Chunk(*transform2, *clip2, e0())
      .RectDrawing(gfx::Rect(300, 350, 100, 100), Color::kBlack);
  Update(artifact.Build());

  ASSERT_EQ(4u, LayerCount());

  const cc::Layer* white_layer = LayerAt(0);
  EXPECT_THAT(
      white_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kWhite)));
  EXPECT_EQ(Translation(300, 350), white_layer->ScreenSpaceTransform());

  const cc::Layer* light_gray_layer = LayerAt(1);
  EXPECT_THAT(
      light_gray_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kLightGray)));
  EXPECT_EQ(Translation(300, 350), light_gray_layer->ScreenSpaceTransform());

  const cc::Layer* dark_gray_layer = LayerAt(2);
  EXPECT_THAT(
      dark_gray_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kDarkGray)));
  EXPECT_EQ(Translation(300, 350), dark_gray_layer->ScreenSpaceTransform());

  const cc::Layer* black_layer = LayerAt(3);
  EXPECT_THAT(
      black_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kBlack)));
  EXPECT_EQ(Translation(300, 350), black_layer->ScreenSpaceTransform());

  EXPECT_EQ(white_layer->clip_tree_index(), dark_gray_layer->clip_tree_index());
  const cc::ClipNode* outer_clip =
      &GetPropertyTrees().clip_tree().Node(white_layer->clip_tree_index());
  EXPECT_TRUE(outer_clip->AppliesLocalClip());
  EXPECT_EQ(gfx::RectF(100, 100, 700, 700), outer_clip->clip);

  EXPECT_EQ(light_gray_layer->clip_tree_index(),
            black_layer->clip_tree_index());
  const cc::ClipNode* inner_clip =
      &GetPropertyTrees().clip_tree().Node(black_layer->clip_tree_index());
  EXPECT_TRUE(inner_clip->AppliesLocalClip());
  EXPECT_EQ(gfx::RectF(200, 200, 700, 700), inner_clip->clip);
  EXPECT_EQ(outer_clip->id, inner_clip->parent_id);
}

TEST_P(PaintArtifactCompositorTest, NestedClipsWithAlias) {
  auto* transform1 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                                     {CompositingReason::kWillChangeTransform});
  auto* real_clip1 =
      CreateClip(c0(), *transform1, FloatRoundedRect(100, 100, 700, 700));
  auto* clip1 = ClipPaintPropertyNodeAlias::Create(*real_clip1);
  auto* transform2 =
      CreateTransform(*transform1, gfx::Transform(), gfx::Point3F(),
                      {CompositingReason::kWillChangeTransform});
  auto* real_clip2 =
      CreateClip(*clip1, *transform2, FloatRoundedRect(200, 200, 700, 700));
  auto* clip2 = ClipPaintPropertyNodeAlias::Create(*real_clip2);

  TestPaintArtifact artifact;
  artifact.Chunk(*transform1, *clip1, e0())
      .RectDrawing(gfx::Rect(300, 350, 100, 100), Color::kWhite);
  artifact.Chunk(*transform2, *clip2, e0())
      .RectDrawing(gfx::Rect(300, 350, 100, 100), Color::kLightGray);
  artifact.Chunk(*transform1, *clip1, e0())
      .RectDrawing(gfx::Rect(300, 350, 100, 100), Color::kDarkGray);
  artifact.Chunk(*transform2, *clip2, e0())
      .RectDrawing(gfx::Rect(300, 350, 100, 100), Color::kBlack);
  Update(artifact.Build());

  ASSERT_EQ(4u, LayerCount());

  const cc::Layer* white_layer = LayerAt(0);
  EXPECT_THAT(
      white_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kWhite)));
  EXPECT_EQ(Translation(300, 350), white_layer->ScreenSpaceTransform());

  const cc::Layer* light_gray_layer = LayerAt(1);
  EXPECT_THAT(
      light_gray_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kLightGray)));
  EXPECT_EQ(Translation(300, 350), light_gray_layer->ScreenSpaceTransform());

  const cc::Layer* dark_gray_layer = LayerAt(2);
  EXPECT_THAT(
      dark_gray_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kDarkGray)));
  EXPECT_EQ(Translation(300, 350), dark_gray_layer->ScreenSpaceTransform());

  const cc::Layer* black_layer = LayerAt(3);
  EXPECT_THAT(
      black_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 100, 100), Color::kBlack)));
  EXPECT_EQ(Translation(300, 350), black_layer->ScreenSpaceTransform());

  EXPECT_EQ(white_layer->clip_tree_index(), dark_gray_layer->clip_tree_index());
  const cc::ClipNode* outer_clip =
      &GetPropertyTrees().clip_tree().Node(white_layer->clip_tree_index());
  EXPECT_TRUE(outer_clip->AppliesLocalClip());
  EXPECT_EQ(gfx::RectF(100, 100, 700, 700), outer_clip->clip);

  EXPECT_EQ(light_gray_layer->clip_tree_index(),
            black_layer->clip_tree_index());
  const cc::ClipNode* inner_clip =
      &GetPropertyTrees().clip_tree().Node(black_layer->clip_tree_index());
  EXPECT_TRUE(inner_clip->AppliesLocalClip());
  EXPECT_EQ(gfx::RectF(200, 200, 700, 700), inner_clip->clip);
  EXPECT_EQ(outer_clip->id, inner_clip->parent_id);
}

TEST_P(PaintArtifactCompositorTest, DeeplyNestedClips) {
  HeapVector<Member<ClipPaintPropertyNode>> clips;
  for (unsigned i = 1; i <= 10; i++) {
    clips.push_back(CreateClip(clips.empty() ? c0() : *clips.back(), t0(),
                               FloatRoundedRect(5 * i, 0, 100, 200 - 10 * i)));
  }

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *clips.back(), e0())
      .RectDrawing(gfx::Rect(0, 0, 200, 200), Color::kWhite);
  Update(artifact.Build());

  // Check the drawing layer. It's clipped.
  ASSERT_EQ(1u, LayerCount());
  const cc::Layer* drawing_layer = LayerAt(0);
  EXPECT_EQ(gfx::Size(100, 100), drawing_layer->bounds());
  EXPECT_EQ(gfx::Vector2dF(50, 0), drawing_layer->offset_to_transform_parent());
  EXPECT_THAT(
      drawing_layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 150, 200), Color::kWhite)));
  EXPECT_EQ(Translation(50, 0), drawing_layer->ScreenSpaceTransform());

  // Check the clip nodes.
  const cc::ClipNode* clip_node =
      &GetPropertyTrees().clip_tree().Node(drawing_layer->clip_tree_index());
  for (const auto& paint_clip_node : std::views::reverse(clips)) {
    EXPECT_TRUE(clip_node->AppliesLocalClip());
    EXPECT_EQ(paint_clip_node->PaintClipRect().Rect(), clip_node->clip);
    clip_node = &GetPropertyTrees().clip_tree().Node(clip_node->parent_id);
  }
}

TEST_P(PaintArtifactCompositorTest, SiblingClipsWithAlias) {
  auto* real_common_clip =
      CreateClip(c0(), t0(), FloatRoundedRect(0, 0, 80, 60));
  auto* common_clip = ClipPaintPropertyNodeAlias::Create(*real_common_clip);
  auto* real_clip1 =
      CreateClip(*common_clip, t0(), FloatRoundedRect(0, 0, 30, 20));
  auto* clip1 = ClipPaintPropertyNodeAlias::Create(*real_clip1);
  auto* real_clip2 =
      CreateClip(*common_clip, t0(), FloatRoundedRect(40, 0, 40, 60));
  auto* clip2 = ClipPaintPropertyNodeAlias::Create(*real_clip2);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *clip1, e0())
      .RectDrawing(gfx::Rect(0, 0, 11, 22), Color::kWhite);
  artifact.Chunk(t0(), *clip2, e0())
      .RectDrawing(gfx::Rect(33, 44, 55, 66), Color::kBlack);
  Update(artifact.Build());

  // The two chunks are merged together.
  ASSERT_EQ(1u, LayerCount());
  const cc::Layer* layer = LayerAt(0);
  EXPECT_THAT(layer->GetPicture(),
              Pointee(DrawsRectangles(Vector<RectWithColor>{
                  // This is the first RectDrawing with real_clip1 applied.
                  RectWithColor(gfx::RectF(0, 0, 11, 20), Color::kWhite),
                  // This is the second RectDrawing with real_clip2 applied.
                  RectWithColor(gfx::RectF(40, 44, 40, 16), Color::kBlack)})));
  EXPECT_EQ(gfx::Transform(), layer->ScreenSpaceTransform());
  const cc::ClipNode* clip_node =
      &GetPropertyTrees().clip_tree().Node(layer->clip_tree_index());
  EXPECT_TRUE(clip_node->AppliesLocalClip());
  ASSERT_EQ(gfx::RectF(0, 0, 80, 60), clip_node->clip);
}

TEST_P(PaintArtifactCompositorTest, SiblingClipsWithCompositedTransform) {
  auto* t1 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                             {CompositingReason::kWillChangeTransform});
  auto* t2 = CreateTransform(*t1, MakeTranslationMatrix(1, 2));
  auto* c1 = CreateClip(c0(), t0(), FloatRoundedRect(0, 0, 400, 600));
  auto* c2 = CreateClip(c0(), *t2, FloatRoundedRect(400, 0, 400, 600));

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 640, 480), Color::kWhite);
  artifact.Chunk(t0(), *c2, e0())
      .RectDrawing(gfx::Rect(0, 0, 640, 480), Color::kBlack);
  Update(artifact.Build());

  // We can't merge the two chunks because their clips have unmergeable
  // transforms.
  ASSERT_EQ(2u, LayerCount());
}

TEST_P(PaintArtifactCompositorTest, SiblingTransformsWithAlias) {
  auto* real_common_transform =
      CreateTransform(t0(), MakeTranslationMatrix(5, 6));
  auto* common_transform =
      TransformPaintPropertyNodeAlias::Create(*real_common_transform);
  auto* real_transform1 =
      CreateTransform(*common_transform, MakeScaleMatrix(2));
  auto* transform1 = TransformPaintPropertyNodeAlias::Create(*real_transform1);
  auto* real_transform2 =
      CreateTransform(*common_transform, MakeScaleMatrix(0.5));
  auto* transform2 = TransformPaintPropertyNodeAlias::Create(*real_transform2);

  TestPaintArtifact artifact;
  artifact.Chunk(*transform1, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 111, 222), Color::kWhite);
  artifact.Chunk(*transform2, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 333, 444), Color::kBlack);
  Update(artifact.Build());

  // The two chunks are merged together.
  ASSERT_EQ(1u, LayerCount());
  const cc::Layer* layer = LayerAt(0);
  EXPECT_THAT(
      layer->GetPicture(),
      Pointee(DrawsRectangles(Vector<RectWithColor>{
          RectWithColor(gfx::RectF(0, 0, 222, 444), Color::kWhite),
          RectWithColor(gfx::RectF(0, 0, 166.5, 222), Color::kBlack)})));
  gfx::Transform expected_transform;
  expected_transform.Translate(5, 6);
  EXPECT_EQ(expected_transform, layer->ScreenSpaceTransform());
}

TEST_P(PaintArtifactCompositorTest, SiblingTransformsWithComposited) {
  auto* t1 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                             {CompositingReason::kWillChangeTransform});
  auto* t2 = CreateTransform(*t1, MakeTranslationMatrix(1, 2));
  auto* t3 = CreateTransform(t0(), MakeTranslationMatrix(3, 4));

  TestPaintArtifact artifact;
  artifact.Chunk(*t2, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 640, 480), Color::kWhite);
  artifact.Chunk(*t3, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 640, 480), Color::kBlack);
  Update(artifact.Build());

  // We can't merge the two chunks because their transforms are not mergeable.
  ASSERT_EQ(2u, LayerCount());
}

TEST_P(PaintArtifactCompositorTest, ForeignLayerPassesThrough) {
  scoped_refptr<cc::Layer> layer = cc::Layer::Create();
  layer->SetIsDrawable(true);
  layer->SetBounds(gfx::Size(400, 300));

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.ForeignLayerChunk(layer, gfx::Point(50, 60));
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);

  ASSERT_EQ(3u, LayerCount());
  EXPECT_EQ(layer, LayerAt(1));
  EXPECT_EQ(gfx::Size(400, 300), layer->bounds());
  EXPECT_EQ(Translation(50, 60), layer->ScreenSpaceTransform());
}

TEST_P(PaintArtifactCompositorTest, EffectTreeConversionWithAlias) {
  Update(TestPaintArtifact()
             .Chunk()
             .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite)
             .Build());
  auto root_element_id = GetPropertyTrees().effect_tree().Node(1).element_id;

  auto* real_effect1 =
      CreateOpacityEffect(e0(), t0(), &c0(), 0.5, CompositingReasons::All());
  auto* effect1 = EffectPaintPropertyNodeAlias::Create(*real_effect1);
  auto* real_effect2 =
      CreateOpacityEffect(*effect1, 0.3, CompositingReasons::All());
  auto* effect2 = EffectPaintPropertyNodeAlias::Create(*real_effect2);
  auto* real_effect3 =
      CreateOpacityEffect(e0(), 0.2, CompositingReasons::All());
  auto* effect3 = EffectPaintPropertyNodeAlias::Create(*real_effect3);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *effect2)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  artifact.Chunk(t0(), c0(), *effect1)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  artifact.Chunk(t0(), c0(), *effect3)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  Update(artifact.Build());

  ASSERT_EQ(3u, LayerCount());

  const cc::EffectTree& effect_tree = GetPropertyTrees().effect_tree();
  // Node #0 reserved for null; #1 for root render surface; #2 for e0(),
  // plus 3 nodes for those created by this test.
  ASSERT_EQ(5u, effect_tree.size());

  const cc::EffectNode& converted_root_effect = effect_tree.Node(1);
  EXPECT_EQ(-1, converted_root_effect.parent_id);
  EXPECT_EQ(root_element_id, converted_root_effect.element_id);

  const cc::EffectNode& converted_effect1 = effect_tree.Node(2);
  EXPECT_EQ(converted_root_effect.id, converted_effect1.parent_id);
  EXPECT_FLOAT_EQ(0.5, converted_effect1.opacity);
  EXPECT_EQ(real_effect1->GetCompositorElementId(),
            converted_effect1.element_id);

  const cc::EffectNode& converted_effect2 = effect_tree.Node(3);
  EXPECT_EQ(converted_effect1.id, converted_effect2.parent_id);
  EXPECT_FLOAT_EQ(0.3, converted_effect2.opacity);

  const cc::EffectNode& converted_effect3 = effect_tree.Node(4);
  EXPECT_EQ(converted_root_effect.id, converted_effect3.parent_id);
  EXPECT_FLOAT_EQ(0.2, converted_effect3.opacity);

  EXPECT_EQ(converted_effect2.id, LayerAt(0)->effect_tree_index());
  EXPECT_EQ(converted_effect1.id, LayerAt(1)->effect_tree_index());
  EXPECT_EQ(converted_effect3.id, LayerAt(2)->effect_tree_index());
}

// Returns a RefCountedPropertyTreeState for composited scrolling paint
// properties with some arbitrary values.
static PropertyTreeState ScrollState1(
    const PropertyTreeState& parent_state = PropertyTreeState::Root(),
    CompositingReasons compositing_reasons =
        {CompositingReason::kOverflowScrolling},
    cc::MainThreadRepaintReasons main_thread_reasons = {}) {
  return CreateScrollTranslationState(
      parent_state, 7, 9, gfx::Rect(3, 5, 11, 13), gfx::Size(27, 31),
      compositing_reasons, main_thread_reasons);
}

// Returns a RefCountedPropertyTreeState for composited scrolling paint
// properties with another set of arbitrary values.
static PropertyTreeState ScrollState2(
    const PropertyTreeState& parent_state = PropertyTreeState::Root(),
    CompositingReasons compositing_reasons =
        {CompositingReason::kOverflowScrolling},
    cc::MainThreadRepaintReasons main_thread_reasons = {}) {
  return CreateScrollTranslationState(
      parent_state, 39, 31, gfx::Rect(0, 0, 19, 23), gfx::Size(27, 31),
      compositing_reasons, main_thread_reasons);
}

static void CheckCcScrollNode(const ScrollPaintPropertyNode& blink_scroll,
                              const cc::ScrollNode& cc_scroll) {
  EXPECT_EQ(blink_scroll.ContainerRect().size(), cc_scroll.container_bounds);
  EXPECT_EQ(blink_scroll.ContentsRect().size(), cc_scroll.bounds);
  EXPECT_EQ(blink_scroll.UserScrollableHorizontal(),
            cc_scroll.user_scrollable_horizontal);
  EXPECT_EQ(blink_scroll.UserScrollableVertical(),
            cc_scroll.user_scrollable_vertical);
  EXPECT_EQ(blink_scroll.GetCompositorElementId(), cc_scroll.element_id);
  EXPECT_EQ(blink_scroll.GetMainThreadRepaintReasons(),
            cc_scroll.main_thread_repaint_reasons);
}

TEST_P(PaintArtifactCompositorTest, OneScrollNodeComposited) {
  auto scroll_state = ScrollState1();
  auto& scroll = *scroll_state.Transform().ScrollNode();

  // Scroll node ElementIds are referenced by scroll animations.
  Update(TestPaintArtifact()
             .ScrollHitTestChunk(scroll_state)
             .Chunk(scroll_state)
             .RectDrawing(gfx::Rect(-110, 12, 170, 19), Color::kWhite)
             .Build());

  const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
  // Node #0 reserved for null; #1 for root render surface.
  ASSERT_EQ(3u, scroll_tree.size());
  const cc::ScrollNode& scroll_node = scroll_tree.Node(2);
  CheckCcScrollNode(scroll, scroll_node);
  EXPECT_EQ(1, scroll_node.parent_id);
  EXPECT_EQ(scroll_node.element_id, ScrollHitTestLayerAt(0)->element_id());
  EXPECT_EQ(scroll_node.id, ElementIdToScrollNodeIndex(scroll_node.element_id));

  const cc::TransformTree& transform_tree = GetPropertyTrees().transform_tree();
  const cc::TransformNode& transform_node =
      transform_tree.Node(scroll_node.transform_id);
  EXPECT_TRUE(transform_node.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-7, -9), transform_node.scroll_offset());
  EXPECT_TRUE(scroll_node.main_thread_repaint_reasons.empty());

  auto* layer = NonScrollHitTestLayerAt(0);
  auto transform_node_index = layer->transform_tree_index();
  EXPECT_EQ(transform_node_index, transform_node.id);
  auto scroll_node_index = layer->scroll_tree_index();
  EXPECT_EQ(scroll_node_index, scroll_node.id);

  // The scrolling contents layer is clipped to the scrolling range.
  EXPECT_EQ(gfx::Size(27, 19), layer->bounds());
  EXPECT_EQ(gfx::Vector2dF(3, 12), layer->offset_to_transform_parent());
  EXPECT_THAT(layer->GetPicture(),
              Pointee(DrawsRectangle(gfx::RectF(0, 0, 57, 19), Color::kWhite)));

  auto* scroll_layer = ScrollHitTestLayerAt(0);
  // The scroll layer should be sized to the container bounds.
  // TODO(pdr): The container bounds will not include scrollbars but the scroll
  // layer should extend below scrollbars.
  EXPECT_EQ(gfx::Size(11, 13), scroll_layer->bounds());
  EXPECT_EQ(gfx::Vector2dF(3, 5), scroll_layer->offset_to_transform_parent());
  EXPECT_EQ(scroll_layer->scroll_tree_index(), scroll_node.id);

  std::optional<cc::TargetSnapAreaElementIds> targets;
  EXPECT_CALL(ScrollCallbacks(),
              DidCompositorScroll(scroll_node.element_id, gfx::PointF(1, 2),
                                  cc::ScrollSourceType::kNone, targets));
  GetPropertyTrees().scroll_tree_mutable().NotifyDidCompositorScroll(
      scroll_node.element_id, gfx::PointF(1, 2), cc::ScrollSourceType::kNone,
      targets);

  EXPECT_CALL(ScrollCallbacks(),
              DidChangeScrollbarsHidden(scroll_node.element_id, true));
  GetPropertyTrees().scroll_tree_mutable().NotifyDidChangeScrollbarsHidden(
      scroll_node.element_id, true);
}

TEST_P(PaintArtifactCompositorTest, OneScrollNodeNonComposited) {
  auto scroll_state =
      ScrollState1(PropertyTreeState::Root(), CompositingReasons{});
  Update(TestPaintArtifact().ScrollChunks(scroll_state).Build());
  // Non-composited scrollers still create cc transform and scroll nodes.
  EXPECT_EQ(3u, GetPropertyTrees().scroll_tree().size());
  EXPECT_EQ(3u, GetPropertyTrees().transform_tree().size());
  EXPECT_EQ(1u, LayerCount());
}

TEST_P(PaintArtifactCompositorTest, TransformUnderScrollNode) {
  auto scroll_state = ScrollState1();
  auto* transform = CreateTransform(scroll_state.Transform(), gfx::Transform(),
                                    gfx::Point3F(),
                                    {CompositingReason::kWillChangeTransform});

  TestPaintArtifact artifact;
  artifact.Chunk(scroll_state)
      .RectDrawing(gfx::Rect(-20, 4, 60, 8), Color::kBlack)
      .Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(1, -30, 5, 70), Color::kWhite);
  Update(artifact.Build());

  const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
  // Node #0 reserved for null; #1 for root render surface.
  ASSERT_EQ(3u, scroll_tree.size());
  const cc::ScrollNode& scroll_node = scroll_tree.Node(2);

  // Both layers should refer to the same scroll tree node.
  const auto* layer0 = LayerAt(0);
  const auto* layer1 = LayerAt(1);
  EXPECT_EQ(scroll_node.id, layer0->scroll_tree_index());
  EXPECT_EQ(scroll_node.id, layer1->scroll_tree_index());

  // The scrolling layer is clipped to the scrollable range.
  EXPECT_EQ(gfx::Vector2dF(3, 5), layer0->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(27, 7), layer0->bounds());
  EXPECT_THAT(layer0->GetPicture(),
              Pointee(DrawsRectangle(gfx::RectF(0, 0, 37, 7), Color::kBlack)));

  // The layer under the transform without a scroll node is not clipped.
  EXPECT_EQ(gfx::Vector2dF(1, -30), layer1->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(5, 70), layer1->bounds());
  EXPECT_THAT(layer1->GetPicture(),
              Pointee(DrawsRectangle(gfx::RectF(0, 0, 5, 70), Color::kWhite)));

  const cc::TransformTree& transform_tree = GetPropertyTrees().transform_tree();
  const cc::TransformNode& scroll_transform_node =
      transform_tree.Node(scroll_node.transform_id);
  // The layers have different transform nodes.
  EXPECT_EQ(scroll_transform_node.id, layer0->transform_tree_index());
  EXPECT_NE(scroll_transform_node.id, layer1->transform_tree_index());
}

TEST_P(PaintArtifactCompositorTest, NestedScrollNodes) {
  auto* effect = CreateOpacityEffect(e0(), 0.5);

  auto scroll_state_a = ScrollState1(PropertyTreeState(t0(), c0(), *effect));
  auto& scroll_a = *scroll_state_a.Transform().ScrollNode();
  auto scroll_state_b = ScrollState2(scroll_state_a);
  auto& scroll_b = *scroll_state_b.Transform().ScrollNode();

  Update(TestPaintArtifact()
             .ScrollChunks(scroll_state_a)
             .ScrollChunks(scroll_state_b)
             .Build());

  const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
  // Node #0 reserved for null; #1 for root render surface.
  ASSERT_EQ(4u, scroll_tree.size());
  const cc::ScrollNode& scroll_node_a = scroll_tree.Node(2);
  CheckCcScrollNode(scroll_a, scroll_node_a);
  EXPECT_EQ(1, scroll_node_a.parent_id);
  EXPECT_EQ(scroll_node_a.element_id, ScrollHitTestLayerAt(0)->element_id());
  EXPECT_EQ(scroll_node_a.id,
            ElementIdToScrollNodeIndex(scroll_node_a.element_id));

  const cc::TransformTree& transform_tree = GetPropertyTrees().transform_tree();
  const cc::TransformNode& transform_node_a =
      transform_tree.Node(scroll_node_a.transform_id);
  EXPECT_TRUE(transform_node_a.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-7, -9), transform_node_a.scroll_offset());

  const cc::ScrollNode& scroll_node_b = scroll_tree.Node(3);
  CheckCcScrollNode(scroll_b, scroll_node_b);
  EXPECT_EQ(scroll_node_a.id, scroll_node_b.parent_id);
  EXPECT_EQ(scroll_node_b.element_id, ScrollHitTestLayerAt(1)->element_id());
  EXPECT_EQ(scroll_node_b.id,
            ElementIdToScrollNodeIndex(scroll_node_b.element_id));

  const cc::TransformNode& transform_node_b =
      transform_tree.Node(scroll_node_b.transform_id);
  EXPECT_TRUE(transform_node_b.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-39, -31), transform_node_b.scroll_offset());
}

TEST_P(PaintArtifactCompositorTest, ScrollHitTestLayerOrder) {
  auto scroll_state = ScrollState1();
  auto& scroll = *scroll_state.Transform().ScrollNode();

  auto* transform =
      CreateTransform(scroll_state.Transform(), MakeTranslationMatrix(5, 5),
                      gfx::Point3F(), {CompositingReason::k3DTransform});

  Update(TestPaintArtifact()
             .Chunk(scroll_state)
             .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite)
             .ScrollHitTestChunk(scroll_state)
             .Chunk(*transform, scroll_state.Clip(), scroll_state.Effect())
             .RectDrawing(gfx::Rect(0, 0, 50, 50), Color::kBlack)
             .Build());

  // The first content layer (background) should not have the scrolling element
  // id set.
  EXPECT_EQ(CompositorElementId(), NonScrollHitTestLayerAt(0)->element_id());

  // The scroll layer should be after the first content layer (background).
  EXPECT_LT(LayerIndex(NonScrollHitTestLayerAt(0)),
            LayerIndex(ScrollHitTestLayerAt(0)));
  const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
  const auto& scroll_node =
      scroll_tree.Node(ScrollHitTestLayerAt(0)->scroll_tree_index());
  ASSERT_EQ(scroll.GetCompositorElementId(), scroll_node.element_id);
  EXPECT_EQ(scroll.GetCompositorElementId(),
            ScrollHitTestLayerAt(0)->element_id());
  EXPECT_EQ(cc::HitTestOpaqueness::kOpaque,
            ScrollHitTestLayerAt(0)->hit_test_opaqueness());

  // The second content layer should appear after the first.
  EXPECT_LT(LayerIndex(ScrollHitTestLayerAt(0)),
            LayerIndex(NonScrollHitTestLayerAt(1)));
  EXPECT_EQ(CompositorElementId(), NonScrollHitTestLayerAt(1)->element_id());
}

TEST_P(PaintArtifactCompositorTest, NestedScrollableLayerOrder) {
  auto scroll_state_1 = ScrollState1();
  auto& scroll_1 = *scroll_state_1.Transform().ScrollNode();
  auto scroll_state_2 = ScrollState2(scroll_state_1);
  auto& scroll_2 = *scroll_state_2.Transform().ScrollNode();

  Update(TestPaintArtifact()
             .ScrollHitTestChunk(scroll_state_1)
             .ScrollHitTestChunk(scroll_state_2)
             .Chunk(scroll_state_2)
             .RectDrawing(gfx::Rect(0, 0, 50, 50), Color::kWhite)
             .Build());

  // Two scroll layers should be created for each scroll translation node.
  const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
  const cc::ClipTree& clip_tree = GetPropertyTrees().clip_tree();
  const auto& scroll_1_node =
      scroll_tree.Node(ScrollHitTestLayerAt(0)->scroll_tree_index());
  ASSERT_EQ(scroll_1.GetCompositorElementId(), scroll_1_node.element_id);
  const auto& scroll_1_clip_node =
      clip_tree.Node(ScrollHitTestLayerAt(0)->clip_tree_index());
  // The scroll is not under clip_1.
  EXPECT_EQ(gfx::RectF(0, 0, 0, 0), scroll_1_clip_node.clip);

  const auto& scroll_2_node =
      scroll_tree.Node(ScrollHitTestLayerAt(1)->scroll_tree_index());
  ASSERT_EQ(scroll_2.GetCompositorElementId(), scroll_2_node.element_id);
  const auto& scroll_2_clip_node =
      clip_tree.Node(ScrollHitTestLayerAt(1)->clip_tree_index());
  // The scroll is not under clip_2 but is under the parent clip, clip_1.
  EXPECT_EQ(gfx::RectF(3, 5, 11, 13), scroll_2_clip_node.clip);

  // The first layer should be before the second scroll layer.
  EXPECT_LT(LayerIndex(ScrollHitTestLayerAt(0)),
            LayerIndex(ScrollHitTestLayerAt(1)));

  // The non-scrollable content layer should be after the second scroll layer.
  EXPECT_LT(LayerIndex(ScrollHitTestLayerAt(1)),
            LayerIndex(NonScrollHitTestLayerAt(0)));

  EXPECT_EQ(cc::HitTestOpaqueness::kOpaque,
            ScrollHitTestLayerAt(0)->hit_test_opaqueness());
  EXPECT_EQ(cc::HitTestOpaqueness::kOpaque,
            ScrollHitTestLayerAt(1)->hit_test_opaqueness());
}

TEST_P(PaintArtifactCompositorTest, AncestorScrollNodes) {
  auto scroll_state_a = ScrollState1();
  auto& scroll_a = *scroll_state_a.Transform().ScrollNode();
  auto scroll_state_b =
      ScrollState2(scroll_state_a, CompositingReasons{},
                   {cc::MainThreadRepaintReason::kNotOpaqueForTextAndLCDText});
  auto& scroll_b = *scroll_state_b.Transform().ScrollNode();

  Update(TestPaintArtifact()
             .ScrollChunks(scroll_state_a)
             .ScrollChunks(scroll_state_b)
             .Build());

  const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
  const cc::TransformTree& transform_tree = GetPropertyTrees().transform_tree();
  // Node #0 reserved for null; #1 for root render surface. #2 is for scroll_a.

  // Non-composited scrollers still create transform and scroll nodes.
  ASSERT_EQ(4u, scroll_tree.size());
  ASSERT_EQ(4u, transform_tree.size());

  const cc::ScrollNode& scroll_node_a = scroll_tree.Node(2);
  EXPECT_EQ(1, scroll_node_a.parent_id);
  EXPECT_EQ(scroll_a.GetCompositorElementId(), scroll_node_a.element_id);
  EXPECT_EQ(scroll_node_a.id,
            ElementIdToScrollNodeIndex(scroll_node_a.element_id));
  // The first scrollable layer should be associated with scroll_a.
  EXPECT_EQ(scroll_node_a.element_id, ScrollHitTestLayerAt(0)->element_id());
  EXPECT_TRUE(scroll_node_a.is_composited);

  const cc::TransformNode& transform_node_a =
      transform_tree.Node(scroll_node_a.transform_id);
  EXPECT_TRUE(transform_node_a.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-7, -9), transform_node_a.scroll_offset());
  EXPECT_EQ(gfx::PointF(-7, -9),
            scroll_tree.current_scroll_offset(scroll_node_a.element_id));

  const cc::ScrollNode& scroll_node_b = scroll_tree.Node(3);
  EXPECT_EQ(scroll_node_a.id, scroll_node_b.parent_id);
  EXPECT_EQ(scroll_b.GetCompositorElementId(), scroll_node_b.element_id);
  EXPECT_EQ(scroll_node_b.id,
            ElementIdToScrollNodeIndex(scroll_node_b.element_id));
  EXPECT_FALSE(scroll_node_b.is_composited);

  const cc::TransformNode& transform_node_b =
      transform_tree.Node(scroll_node_b.transform_id);
  EXPECT_TRUE(transform_node_b.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-39, -31), transform_node_b.scroll_offset());
  EXPECT_EQ(gfx::PointF(-39, -31),
            scroll_tree.current_scroll_offset(scroll_node_b.element_id));
}

TEST_P(PaintArtifactCompositorTest, AncestorNonCompositedScrollNode) {
  auto scroll_state_a =
      ScrollState1(PropertyTreeState::Root(), {},
                   {cc::MainThreadRepaintReason::kNotOpaqueForTextAndLCDText});
  auto& scroll_a = *scroll_state_a.Transform().ScrollNode();
  auto scroll_state_b = ScrollState2(scroll_state_a);
  auto& scroll_b = *scroll_state_b.Transform().ScrollNode();

  Update(TestPaintArtifact()
             .ScrollChunks(scroll_state_a)
             .ScrollChunks(scroll_state_b)
             .Build());

  const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
  const cc::TransformTree& transform_tree = GetPropertyTrees().transform_tree();
  // Node #0 reserved for null; #1 for root render surface. #2 is for scroll_a
  // #3 for scroll_b.
  ASSERT_EQ(4u, scroll_tree.size());
  ASSERT_EQ(4u, transform_tree.size());

  const cc::ScrollNode& scroll_node_a = scroll_tree.Node(2);
  EXPECT_EQ(1, scroll_node_a.parent_id);
  EXPECT_EQ(scroll_a.GetCompositorElementId(), scroll_node_a.element_id);
  EXPECT_EQ(scroll_node_a.id,
            ElementIdToScrollNodeIndex(scroll_node_a.element_id));
  EXPECT_FALSE(scroll_node_a.is_composited);

  const cc::TransformNode& transform_node_a =
      transform_tree.Node(scroll_node_a.transform_id);
  EXPECT_TRUE(transform_node_a.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-7, -9), transform_node_a.scroll_offset());
  EXPECT_EQ(gfx::PointF(-7, -9),
            scroll_tree.current_scroll_offset(scroll_node_a.element_id));

  const cc::ScrollNode& scroll_node_b = scroll_tree.Node(3);
  EXPECT_EQ(scroll_node_a.id, scroll_node_b.parent_id);
  EXPECT_EQ(scroll_b.GetCompositorElementId(), scroll_node_b.element_id);
  EXPECT_EQ(scroll_node_b.id,
            ElementIdToScrollNodeIndex(scroll_node_b.element_id));
  // The first scrollable layer should be associated with scroll_b.
  EXPECT_EQ(scroll_node_b.element_id, ScrollHitTestLayerAt(0)->element_id());
  EXPECT_TRUE(scroll_node_b.is_composited);

  const cc::TransformNode& transform_node_b =
      transform_tree.Node(scroll_node_b.transform_id);
  EXPECT_TRUE(transform_node_b.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-39, -31), transform_node_b.scroll_offset());
  EXPECT_EQ(gfx::PointF(-39, -31),
            scroll_tree.current_scroll_offset(scroll_node_b.element_id));
}

// If a scroll node is encountered before its parent, ensure the parent scroll
// node is correctly created.
TEST_P(PaintArtifactCompositorTest, AncestorScrollNodesInversedOrder) {
  auto scroll_state_a = ScrollState1();
  auto& scroll_a = *scroll_state_a.Transform().ScrollNode();
  auto scroll_state_b = ScrollState2(scroll_state_a);
  auto& scroll_b = *scroll_state_b.Transform().ScrollNode();

  Update(TestPaintArtifact()
             .ScrollChunks(scroll_state_b)
             .ScrollChunks(scroll_state_a)
             .Build());

  const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
  const cc::TransformTree& transform_tree = GetPropertyTrees().transform_tree();
  // Node #0 reserved for null; #1 for root render surface. #2 is for scroll_a.
  // #3 is for scroll_b.
  ASSERT_EQ(4u, scroll_tree.size());
  ASSERT_EQ(4u, transform_tree.size());

  const cc::ScrollNode& scroll_node_a = scroll_tree.Node(2);
  EXPECT_EQ(1, scroll_node_a.parent_id);
  EXPECT_EQ(scroll_a.GetCompositorElementId(), scroll_node_a.element_id);
  EXPECT_EQ(scroll_node_a.id,
            ElementIdToScrollNodeIndex(scroll_node_a.element_id));
  // The second scrollable layer should be associated with scroll_a.
  EXPECT_EQ(scroll_node_a.element_id, ScrollHitTestLayerAt(1)->element_id());
  EXPECT_TRUE(scroll_node_a.is_composited);

  const cc::TransformNode& transform_node_a =
      transform_tree.Node(scroll_node_a.transform_id);
  EXPECT_TRUE(transform_node_a.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-7, -9), transform_node_a.scroll_offset());
  EXPECT_EQ(gfx::PointF(-7, -9),
            scroll_tree.current_scroll_offset(scroll_node_a.element_id));

  const cc::ScrollNode& scroll_node_b = scroll_tree.Node(3);
  EXPECT_EQ(scroll_node_a.id, scroll_node_b.parent_id);
  EXPECT_EQ(scroll_b.GetCompositorElementId(), scroll_node_b.element_id);
  EXPECT_EQ(scroll_node_b.id,
            ElementIdToScrollNodeIndex(scroll_node_b.element_id));
  // The first scrollable layer should be associated with scroll_b.
  EXPECT_EQ(scroll_node_b.element_id, ScrollHitTestLayerAt(0)->element_id());
  EXPECT_TRUE(scroll_node_b.is_composited);

  const cc::TransformNode& transform_node_b =
      transform_tree.Node(scroll_node_b.transform_id);
  EXPECT_TRUE(transform_node_b.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-39, -31), transform_node_b.scroll_offset());
  EXPECT_EQ(gfx::PointF(-39, -31),
            scroll_tree.current_scroll_offset(scroll_node_b.element_id));
}

TEST_P(PaintArtifactCompositorTest,
       DifferentTransformTreeAndScrollTreeHierarchy) {
  auto scroll_state_a = ScrollState1();
  auto& scroll_a = *scroll_state_a.Transform().ScrollNode();
  auto scroll_state_b = ScrollState2(scroll_state_a);
  auto& scroll_b = *scroll_state_b.Transform().ScrollNode();
  // scroll_state_c's has root transform space, while the scroll parent is
  // scroll_b.
  auto scroll_state_c = CreateCompositedScrollTranslationState(
      PropertyTreeState::Root(), scroll_b, 11, 22, gfx::Rect(0, 0, 10, 20),
      gfx::Size(50, 60));
  auto& scroll_c = *scroll_state_c.Transform().ScrollNode();

  Update(TestPaintArtifact()
             .ScrollChunks(scroll_state_a)
             .ScrollChunks(scroll_state_b)
             .ScrollChunks(scroll_state_c)
             .Build());

  const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
  const cc::TransformTree& transform_tree = GetPropertyTrees().transform_tree();
  // Node #0 reserved for null; #1 for root render surface. #2 is for scroll_a.
  // #3 is for scroll_b. #4 is for scroll_c.
  ASSERT_EQ(5u, scroll_tree.size());
  ASSERT_EQ(5u, transform_tree.size());

  const cc::ScrollNode& scroll_node_a = scroll_tree.Node(2);
  EXPECT_EQ(1, scroll_node_a.parent_id);
  EXPECT_EQ(scroll_a.GetCompositorElementId(), scroll_node_a.element_id);
  EXPECT_EQ(scroll_node_a.id,
            ElementIdToScrollNodeIndex(scroll_node_a.element_id));
  EXPECT_EQ(scroll_node_a.element_id, ScrollHitTestLayerAt(0)->element_id());

  const cc::TransformNode& transform_node_a =
      transform_tree.Node(scroll_node_a.transform_id);
  EXPECT_TRUE(transform_node_a.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-7, -9), transform_node_a.scroll_offset());
  EXPECT_EQ(gfx::PointF(-7, -9),
            scroll_tree.current_scroll_offset(scroll_node_a.element_id));

  const cc::ScrollNode& scroll_node_b = scroll_tree.Node(3);
  EXPECT_EQ(scroll_node_a.id, scroll_node_b.parent_id);
  EXPECT_EQ(scroll_b.GetCompositorElementId(), scroll_node_b.element_id);
  EXPECT_EQ(scroll_node_b.id,
            ElementIdToScrollNodeIndex(scroll_node_b.element_id));
  EXPECT_EQ(scroll_node_b.element_id, ScrollHitTestLayerAt(1)->element_id());

  const cc::TransformNode& transform_node_b =
      transform_tree.Node(scroll_node_b.transform_id);
  EXPECT_TRUE(transform_node_b.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-39, -31), transform_node_b.scroll_offset());
  EXPECT_EQ(gfx::PointF(-39, -31),
            scroll_tree.current_scroll_offset(scroll_node_b.element_id));

  const cc::ScrollNode& scroll_node_c = scroll_tree.Node(4);
  EXPECT_EQ(scroll_node_b.id, scroll_node_c.parent_id);
  EXPECT_EQ(scroll_c.GetCompositorElementId(), scroll_node_c.element_id);
  EXPECT_EQ(scroll_node_c.id,
            ElementIdToScrollNodeIndex(scroll_node_c.element_id));
  EXPECT_EQ(scroll_node_c.element_id, ScrollHitTestLayerAt(2)->element_id());

  const cc::TransformNode& transform_node_c =
      transform_tree.Node(scroll_node_c.transform_id);
  EXPECT_EQ(1, transform_node_c.parent_id);
  EXPECT_TRUE(transform_node_c.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-11, -22), transform_node_c.scroll_offset());
  EXPECT_EQ(gfx::PointF(-11, -22),
            scroll_tree.current_scroll_offset(scroll_node_c.element_id));
}

TEST_P(PaintArtifactCompositorTest,
       DifferentTransformTreeAndScrollTreeHierarchyInversedOrder) {
  auto scroll_state_a = ScrollState1();
  auto& scroll_a = *scroll_state_a.Transform().ScrollNode();
  auto scroll_state_b = ScrollState2(scroll_state_a);
  auto& scroll_b = *scroll_state_b.Transform().ScrollNode();
  // scroll_state_c's has root transform space, while the scroll parent is
  // scroll_b.
  auto scroll_state_c = CreateCompositedScrollTranslationState(
      PropertyTreeState::Root(), scroll_b, 11, 22, gfx::Rect(0, 0, 10, 20),
      gfx::Size(50, 60));
  auto& scroll_c = *scroll_state_c.Transform().ScrollNode();

  Update(TestPaintArtifact()
             .ScrollChunks(scroll_state_c)
             .ScrollChunks(scroll_state_b)
             .ScrollChunks(scroll_state_a)
             .Build());

  const cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree();
  const cc::TransformTree& transform_tree = GetPropertyTrees().transform_tree();
  // Node #0 reserved for null; #1 for root render surface. #2 is for scroll_a.
  // #3 is for scroll_b. #4 is for scroll_c.
  ASSERT_EQ(5u, scroll_tree.size());
  ASSERT_EQ(5u, transform_tree.size());

  const cc::ScrollNode& scroll_node_a = scroll_tree.Node(2);
  EXPECT_EQ(1, scroll_node_a.parent_id);
  EXPECT_EQ(scroll_a.GetCompositorElementId(), scroll_node_a.element_id);
  EXPECT_EQ(scroll_node_a.id,
            ElementIdToScrollNodeIndex(scroll_node_a.element_id));
  EXPECT_EQ(scroll_node_a.element_id, ScrollHitTestLayerAt(2)->element_id());

  const cc::TransformNode& transform_node_a =
      transform_tree.Node(scroll_node_a.transform_id);
  EXPECT_TRUE(transform_node_a.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-7, -9), transform_node_a.scroll_offset());
  EXPECT_EQ(gfx::PointF(-7, -9),
            scroll_tree.current_scroll_offset(scroll_node_a.element_id));

  const cc::ScrollNode& scroll_node_b = scroll_tree.Node(3);
  EXPECT_EQ(scroll_node_a.id, scroll_node_b.parent_id);
  EXPECT_EQ(scroll_b.GetCompositorElementId(), scroll_node_b.element_id);
  EXPECT_EQ(scroll_node_b.id,
            ElementIdToScrollNodeIndex(scroll_node_b.element_id));
  EXPECT_EQ(scroll_node_b.element_id, ScrollHitTestLayerAt(1)->element_id());

  const cc::TransformNode& transform_node_b =
      transform_tree.Node(scroll_node_b.transform_id);
  EXPECT_TRUE(transform_node_b.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-39, -31), transform_node_b.scroll_offset());
  EXPECT_EQ(gfx::PointF(-39, -31),
            scroll_tree.current_scroll_offset(scroll_node_b.element_id));

  const cc::ScrollNode& scroll_node_c = scroll_tree.Node(4);
  EXPECT_EQ(scroll_node_b.id, scroll_node_c.parent_id);
  EXPECT_EQ(scroll_c.GetCompositorElementId(), scroll_node_c.element_id);
  EXPECT_EQ(scroll_node_c.id,
            ElementIdToScrollNodeIndex(scroll_node_c.element_id));
  EXPECT_EQ(scroll_node_c.element_id, ScrollHitTestLayerAt(0)->element_id());

  const cc::TransformNode& transform_node_c =
      transform_tree.Node(scroll_node_c.transform_id);
  EXPECT_EQ(1, transform_node_c.parent_id);
  EXPECT_TRUE(transform_node_c.local.IsIdentity());
  EXPECT_EQ(gfx::PointF(-11, -22), transform_node_c.scroll_offset());
  EXPECT_EQ(gfx::PointF(-11, -22),
            scroll_tree.current_scroll_offset(scroll_node_c.element_id));
}

TEST_P(PaintArtifactCompositorTest, FixedPositionScrollState) {
  auto scroll_state_a = ScrollState1();
  auto& scroll_a = *scroll_state_a.Transform().ScrollNode();
  auto* fixed_transform = CreateFixedPositionTranslation(
      t0(), 100, 200, scroll_state_a.Transform());
  PropertyTreeState fixed_state(*fixed_transform, scroll_state_a.Clip(),
                                scroll_state_a.Effect());
  // scroll_state_b's has fixed transform space, while the scroll parent is
  // scroll_a.
  auto scroll_state_b = CreateCompositedScrollTranslationState(
      fixed_state, scroll_a, 11, 22, gfx::Rect(10, 20), gfx::Size(50, 60));
  auto& scroll_b = *scroll_state_b.Transform().ScrollNode();

  Update(TestPaintArtifact()
             .ScrollHitTestChunk(scroll_state_a)
             .Chunk(fixed_state)
             .RectDrawing(gfx::Rect(50, 100), Color::kBlack)
             .ScrollHitTestChunk(scroll_state_b)
             .Build());

  auto& scroll_tree = GetPropertyTrees().scroll_tree();
  auto& transform_tree = GetPropertyTrees().transform_tree();
  // Scroll node #0 reserved for null, #1 for root render surface, #2 is for
  // scroll_a, and #3 for scroll_b. Transform ids depend on the order in the
  // painted_scroll_translations_ HashMap so are not deterministic.
  ASSERT_EQ(4u, scroll_tree.size());
  ASSERT_EQ(5u, transform_tree.size());
  ASSERT_EQ(3u, LayerCount());

  auto& scroll_node_a = scroll_tree.Node(2);
  auto* layer_a = LayerAt(0);
  EXPECT_EQ(scroll_a.GetCompositorElementId(), scroll_node_a.element_id);
  EXPECT_EQ(1, scroll_node_a.parent_id);
  EXPECT_EQ(CcNodeId(scroll_state_a.Transform()), scroll_node_a.transform_id);
  EXPECT_EQ(2, layer_a->scroll_tree_index());
  EXPECT_EQ(1, layer_a->transform_tree_index());

  auto* fixed_layer = LayerAt(1);
  EXPECT_EQ(2, fixed_layer->scroll_tree_index());
  EXPECT_EQ(CcNodeId(*fixed_transform), fixed_layer->transform_tree_index());
  auto& fixed_transform_node = transform_tree.Node(3);
  EXPECT_EQ(1, fixed_transform_node.parent_id);

  auto& scroll_node_b = scroll_tree.Node(3);
  auto* layer_b = LayerAt(2);
  EXPECT_EQ(2, scroll_node_b.parent_id);
  EXPECT_EQ(scroll_b.GetCompositorElementId(), scroll_node_b.element_id);
  EXPECT_EQ(CcNodeId(scroll_state_b.Transform()), scroll_node_b.transform_id);
  EXPECT_EQ(3, layer_b->scroll_tree_index());
  EXPECT_EQ(CcNodeId(*fixed_transform), layer_b->transform_tree_index());
}

TEST_P(PaintArtifactCompositorTest, NonScrollingChildUnderFixedPosition) {
  auto scroll_state_a = ScrollState1();
  auto& scroll_a = *scroll_state_a.Transform().ScrollNode();

  auto scroll_state_b = ScrollState2(scroll_state_a);
  auto& scroll_b = *scroll_state_b.Transform().ScrollNode();

  auto* fixed_transform = CreateFixedPositionTranslation(
      scroll_state_b.Transform(), 100, 200, scroll_state_a.Transform());
  PropertyTreeState fixed_state(*fixed_transform, scroll_state_a.Clip(),
                                scroll_state_a.Effect());
  // Use kActiveOpacityAnimation to avoid being decomposited with parent
  // transform.
  auto* child_transform = CreateTransform(
      *fixed_transform, MakeTranslationMatrix(50, 50),
      gfx::Point3F(100, 100, 0), {CompositingReason::kActiveOpacityAnimation});
  // Use a different effect to get a different layer.
  auto* child_effect = CreateOpacityEffect(fixed_state.Effect(), 0.5f);
  PropertyTreeState child_state(*child_transform, fixed_state.Clip(),
                                *child_effect);

  Update(TestPaintArtifact()
             .ScrollHitTestChunk(scroll_state_a)
             .ScrollHitTestChunk(scroll_state_b)
             .Chunk(fixed_state)
             .RectDrawing(gfx::Rect(50, 100), Color::kBlack)
             .Chunk(child_state)
             .RectDrawing(gfx::Rect(100, 150), Color::kBlack)
             .Build());

  auto& scroll_tree = GetPropertyTrees().scroll_tree();
  auto& transform_tree = GetPropertyTrees().transform_tree();
  // Scroll node #0 reserved for null, #1 for root render surface, #2 is for
  // scroll_a, and #3 for scroll_b. Transform ids depend on the order in the
  // painted_scroll_translations_ HashMap so are not deterministic.
  ASSERT_EQ(4u, LayerCount());
  ASSERT_EQ(4u, scroll_tree.size());
  ASSERT_EQ(6u, transform_tree.size());

  auto& scroll_node_a = scroll_tree.Node(2);
  auto* layer_a = LayerAt(0);
  EXPECT_EQ(scroll_a.GetCompositorElementId(), scroll_node_a.element_id);
  EXPECT_EQ(1, scroll_node_a.parent_id);
  EXPECT_EQ(CcNodeId(scroll_state_a.Transform()), scroll_node_a.transform_id);
  EXPECT_EQ(2, layer_a->scroll_tree_index());
  EXPECT_EQ(1, layer_a->transform_tree_index());

  auto& scroll_node_b = scroll_tree.Node(3);
  auto* layer_b = LayerAt(1);
  EXPECT_EQ(scroll_b.GetCompositorElementId(), scroll_node_b.element_id);
  EXPECT_EQ(2, scroll_node_b.parent_id);
  EXPECT_EQ(CcNodeId(scroll_state_b.Transform()), scroll_node_b.transform_id);
  EXPECT_EQ(3, layer_b->scroll_tree_index());
  EXPECT_EQ(2, layer_b->transform_tree_index());

  auto* fixed_layer = LayerAt(2);
  EXPECT_EQ(2, fixed_layer->scroll_tree_index());
  EXPECT_EQ(CcNodeId(*fixed_transform), fixed_layer->transform_tree_index());
  auto& fixed_transform_node = transform_tree.Node(4);
  EXPECT_EQ(3, fixed_transform_node.parent_id);

  auto* child_layer = LayerAt(3);
  EXPECT_EQ(child_layer->scroll_tree_index(), fixed_layer->scroll_tree_index());
  EXPECT_EQ(CcNodeId(*child_transform), child_layer->transform_tree_index());
  auto& child_transform_node = transform_tree.Node(5);
  EXPECT_EQ(4, child_transform_node.parent_id);
}

TEST_P(PaintArtifactCompositorTest, MergeSimpleChunks) {
  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(2u, artifact.GetPaintChunks().size());
  Update(artifact);

  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, MergeClip) {
  auto* clip = CreateClip(c0(), t0(), FloatRoundedRect(10, 20, 50, 60));

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(t0(), *clip, e0())
      .RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 300, 400), Color::kGray);

  auto& artifact = test_artifact.Build();

  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    // Clip is applied to this PaintChunk.
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(10, 20, 50, 60), Color::kBlack));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 300, 400), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, Merge2DTransform) {
  auto* transform = CreateTransform(t0(), MakeTranslationMatrix(50, 50),
                                    gfx::Point3F(100, 100, 0));

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);

  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    // Transform is applied to this PaintChunk.
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(50, 50, 100, 100), Color::kBlack));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, Merge2DTransformDirectAncestor) {
  auto* transform = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                                    {CompositingReason::k3DTransform});
  auto* transform2 = CreateTransform(*transform, MakeTranslationMatrix(50, 50),
                                     gfx::Point3F(100, 100, 0));

  TestPaintArtifact test_artifact;
  test_artifact.Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  // The second chunk can merge into the first because it has a descendant
  // state of the first's transform and no direct compositing reason.
  test_artifact.Chunk(*transform2, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(2u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    // Transform is applied to this PaintChunk.
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(50, 50, 100, 100), Color::kBlack));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, MergeTransformOrigin) {
  auto* transform =
      CreateTransform(t0(), MakeRotationMatrix(45), gfx::Point3F(100, 100, 0));

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 42, 100, 100), Color::kWhite));
    // Transform is applied to this PaintChunk.
    rects_with_color.push_back(RectWithColor(
        gfx::RectF(29.2893, 0.578644, 141.421, 141.421), Color::kBlack));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 42, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, MergeOpacity) {
  float opacity = 2.0 / 255.0;
  auto* effect = CreateOpacityEffect(e0(), opacity);

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    // Transform is applied to this PaintChunk.
    Color semi_transparent_black = Color::FromSkColor4f({0, 0, 0, opacity});
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), semi_transparent_black));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, MergeOpacityWithAlias) {
  float opacity = 2.0 / 255.0;
  auto* real_effect = CreateOpacityEffect(e0(), opacity);
  auto* effect = EffectPaintPropertyNodeAlias::Create(*real_effect);

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    // Transform is applied to this PaintChunk.
    Color semi_transparent_black = Color::FromSkColor4f({0, 0, 0, opacity});
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), semi_transparent_black));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, MergeNestedWithAlias) {
  // Tests merging of an opacity effect, inside of a clip, inside of a
  // transform.
  auto* real_transform = CreateTransform(t0(), MakeTranslationMatrix(50, 50),
                                         gfx::Point3F(100, 100, 0));
  auto* transform = TransformPaintPropertyNodeAlias::Create(*real_transform);
  auto* real_clip =
      CreateClip(c0(), *transform, FloatRoundedRect(10, 20, 50, 60));
  auto* clip = ClipPaintPropertyNodeAlias::Create(*real_clip);
  float opacity = 2.0 / 255.0;
  auto* real_effect = CreateOpacityEffect(e0(), *transform, clip, opacity);
  auto* effect = EffectPaintPropertyNodeAlias::Create(*real_effect);

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(*transform, *clip, *effect)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    // Transform is applied to this PaintChunk.
    Color semi_transparent_black = Color::FromSkColor4f({0, 0, 0, opacity});
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(60, 70, 50, 60), semi_transparent_black));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, ClipPushedUp) {
  // Tests merging of an element which has a clipapplied to it,
  // but has an ancestor transform of them. This can happen for fixed-
  // or absolute-position elements which escape scroll transforms.
  auto* transform = CreateTransform(t0(), MakeTranslationMatrix(20, 25),
                                    gfx::Point3F(100, 100, 0));
  auto* transform2 = CreateTransform(*transform, MakeTranslationMatrix(20, 25),
                                     gfx::Point3F(100, 100, 0));
  auto* clip = CreateClip(c0(), *transform2, FloatRoundedRect(10, 20, 50, 60));

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(t0(), *clip, e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 400), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    // The two transforms (combined translation of (40, 50)) are applied here,
    // before clipping.
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(50, 70, 50, 60), Color(Color::kBlack)));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, EffectPushedUp) {
  // Tests merging of an element which has an effect applied to it,
  // but has an ancestor transform of them. This can happen for fixed-
  // or absolute-position elements which escape scroll transforms.

  auto* transform = CreateTransform(t0(), MakeTranslationMatrix(20, 25),
                                    gfx::Point3F(100, 100, 0));

  auto* transform2 = CreateTransform(*transform, MakeTranslationMatrix(20, 25),
                                     gfx::Point3F(100, 100, 0));

  float opacity = 2.0 / 255.0;
  auto* effect = CreateOpacityEffect(e0(), *transform2, &c0(), opacity);

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(0, 0, 300, 400), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    Color semi_transparent_black = Color::FromSkColor4f({0, 0, 0, opacity});
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 300, 400), semi_transparent_black));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, EffectAndClipPushedUp) {
  // Tests merging of an element which has an effect applied to it,
  // but has an ancestor transform of them. This can happen for fixed-
  // or absolute-position elements which escape scroll transforms.
  auto* transform = CreateTransform(t0(), MakeTranslationMatrix(20, 25),
                                    gfx::Point3F(100, 100, 0));
  auto* transform2 = CreateTransform(*transform, MakeTranslationMatrix(20, 25),
                                     gfx::Point3F(100, 100, 0));
  auto* clip = CreateClip(c0(), *transform, FloatRoundedRect(10, 20, 50, 60));

  float opacity = 2.0 / 255.0;
  auto* effect = CreateOpacityEffect(e0(), *transform2, clip, opacity);

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(t0(), *clip, *effect)
      .RectDrawing(gfx::Rect(0, 0, 300, 400), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    // The clip is under |transform| but not |transform2|, so only an adjustment
    // of (20, 25) occurs.
    Color semi_transparent_black = Color::FromSkColor4f({0, 0, 0, opacity});
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(30, 45, 50, 60), semi_transparent_black));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, ClipAndEffectNoTransform) {
  // Tests merging of an element which has a clip and effect in the root
  // transform space.
  auto* clip = CreateClip(c0(), t0(), FloatRoundedRect(10, 20, 50, 60));
  float opacity = 2.0 / 255.0;
  auto* effect = CreateOpacityEffect(e0(), t0(), clip, opacity);

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(t0(), *clip, *effect)
      .RectDrawing(gfx::Rect(0, 0, 300, 400), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    Color semi_transparent_black = Color::FromSkColor4f({0, 0, 0, opacity});
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(10, 20, 50, 60), semi_transparent_black));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, TwoClips) {
  // Tests merging of an element which has two clips in the root
  // transform space.
  auto* clip = CreateClip(c0(), t0(), FloatRoundedRect(20, 30, 10, 20));
  auto* clip2 = CreateClip(*clip, t0(), FloatRoundedRect(10, 20, 50, 60));

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(t0(), *clip2, e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 400), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    // The interesction of the two clips is (20, 30, 10, 20).
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(20, 30, 10, 20), Color(Color::kBlack)));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));

    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, TwoTransformsClipBetween) {
  auto* transform = CreateTransform(t0(), MakeTranslationMatrix(20, 25),
                                    gfx::Point3F(100, 100, 0));
  auto* clip = CreateClip(c0(), t0(), FloatRoundedRect(0, 0, 50, 60));
  auto* transform2 = CreateTransform(*transform, MakeTranslationMatrix(20, 25),
                                     gfx::Point3F(100, 100, 0));
  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(*transform2, *clip, e0())
      .RectDrawing(gfx::Rect(0, 0, 300, 400), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  ASSERT_EQ(1u, LayerCount());
  {
    Vector<RectWithColor> rects_with_color;
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 100, 100), Color::kWhite));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(40, 50, 10, 10), Color(Color::kBlack)));
    rects_with_color.push_back(
        RectWithColor(gfx::RectF(0, 0, 200, 300), Color::kGray));
    const cc::Layer* layer = LayerAt(0);
    EXPECT_THAT(layer->GetPicture(),
                Pointee(DrawsRectangles(rects_with_color)));
  }
}

TEST_P(PaintArtifactCompositorTest, OverlapTransform) {
  auto* transform = CreateTransform(t0(), MakeTranslationMatrix(50, 50),
                                    gfx::Point3F(100, 100, 0),
                                    {CompositingReason::k3DTransform});

  TestPaintArtifact test_artifact;
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 200, 300), Color::kGray);

  auto& artifact = test_artifact.Build();
  ASSERT_EQ(3u, artifact.GetPaintChunks().size());
  Update(artifact);
  // The third paint chunk overlaps the second but can't merge due to
  // incompatible transform. The second paint chunk can't merge into the first
  // due to a direct compositing reason.
  ASSERT_EQ(3u, LayerCount());
}

EffectPaintPropertyNode* CreateSampleEffectNodeWithElementId() {
  EffectPaintPropertyNode::State state;
  state.local_transform_space = &t0();
  state.output_clip = &c0();
  state.opacity = 2.0 / 255.0;
  state.direct_compositing_reasons = {
      CompositingReason::kActiveOpacityAnimation};
  state.compositor_element_id = CompositorElementIdFromUniqueObjectId(
      2, CompositorElementIdNamespace::kPrimaryEffect);
  return EffectPaintPropertyNode::Create(e0(), std::move(state));
}

TransformPaintPropertyNode* CreateSampleTransformNodeWithElementId() {
  TransformPaintPropertyNode::State state{{MakeRotationMatrix(90)}};
  state.direct_compositing_reasons = {CompositingReason::k3DTransform};
  state.compositor_element_id = CompositorElementIdFromUniqueObjectId(
      3, CompositorElementIdNamespace::kPrimaryTransform);
  return TransformPaintPropertyNode::Create(t0(), std::move(state));
}

TEST_P(PaintArtifactCompositorTest, TransformWithElementId) {
  auto* transform = CreateSampleTransformNodeWithElementId();
  TestPaintArtifact artifact;
  artifact.Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(100, 100, 200, 100), Color::kBlack);
  Update(artifact.Build());

  EXPECT_EQ(2,
            ElementIdToTransformNodeIndex(transform->GetCompositorElementId()));
}

TEST_P(PaintArtifactCompositorTest, EffectWithElementId) {
  auto* effect = CreateSampleEffectNodeWithElementId();
  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(100, 100, 200, 100), Color::kBlack);
  Update(artifact.Build());

  EXPECT_EQ(2, ElementIdToEffectNodeIndex(effect->GetCompositorElementId()));
}

TEST_P(PaintArtifactCompositorTest, NonContiguousEffectWithElementId) {
  auto* effect = CreateSampleEffectNodeWithElementId();
  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(100, 100, 200, 100), Color::kBlack)
      .Chunk(t0(), c0(), e0())
      .RectDrawing(gfx::Rect(100, 100, 300, 100), Color::kBlack)
      .Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(100, 100, 400, 100), Color::kBlack);
  Update(artifact.Build());

  ASSERT_EQ(3u, LayerCount());
  EXPECT_EQ(2, LayerAt(0)->effect_tree_index());
  cc::ElementId element_id = effect->GetCompositorElementId();
  EXPECT_EQ(element_id, GetPropertyTrees()
                            .effect_tree()
                            .Node(LayerAt(0)->effect_tree_index())
                            .element_id);
  EXPECT_EQ(1, LayerAt(1)->effect_tree_index());
  EXPECT_EQ(3, LayerAt(2)->effect_tree_index());
  EXPECT_NE(element_id, GetPropertyTrees()
                            .effect_tree()
                            .Node(LayerAt(2)->effect_tree_index())
                            .element_id);
}

TEST_P(PaintArtifactCompositorTest, EffectWithElementIdWithAlias) {
  auto* real_effect = CreateSampleEffectNodeWithElementId();
  auto* effect = EffectPaintPropertyNodeAlias::Create(*real_effect);
  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(100, 100, 200, 100), Color::kBlack);
  Update(artifact.Build());

  EXPECT_EQ(2,
            ElementIdToEffectNodeIndex(real_effect->GetCompositorElementId()));
}

TEST_P(PaintArtifactCompositorTest, NonCompositedSimpleMask) {
  auto* masked =
      CreateOpacityEffect(e0(), 1.0, {CompositingReason::kWillChangeOpacity});
  EffectPaintPropertyNode::State masking_state;
  masking_state.local_transform_space = &t0();
  masking_state.output_clip = &c0();
  masking_state.blend_mode = SkBlendMode::kDstIn;
  auto* masking =
      EffectPaintPropertyNode::Create(*masked, std::move(masking_state));

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *masked)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray);
  artifact.Chunk(t0(), c0(), *masking)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());

  const cc::Layer* layer = LayerAt(0);
  EXPECT_THAT(*layer->GetPicture(),
              DrawsRectangles(Vector<RectWithColor>{
                  RectWithColor(gfx::RectF(0, 0, 200, 200), Color::kGray),
                  RectWithColor(gfx::RectF(50, 50, 100, 100), Color::kWhite)}));
  EXPECT_EQ(Translation(100, 100), layer->ScreenSpaceTransform());
  EXPECT_EQ(gfx::Size(200, 200), layer->bounds());
  const cc::EffectNode* masked_group =
      &GetPropertyTrees().effect_tree().Node(layer->effect_tree_index());
  EXPECT_FALSE(masked_group->HasRenderSurface());
  EXPECT_EQ(SkBlendMode::kSrcOver, masked_group->blend_mode);
  EXPECT_TRUE(masked_group->filters.IsEmpty());
  // It's the last effect node. |masking| has been decomposited.
  EXPECT_EQ(masked_group, GetPropertyTrees().effect_tree().back());
}

TEST_P(PaintArtifactCompositorTest, CompositedMaskOneChild) {
  auto* masked =
      CreateOpacityEffect(e0(), 1.0, {CompositingReason::kWillChangeOpacity});
  EffectPaintPropertyNode::State masking_state;
  masking_state.local_transform_space = &t0();
  masking_state.output_clip = &c0();
  masking_state.blend_mode = SkBlendMode::kDstIn;
  masking_state.direct_compositing_reasons = {
      CompositingReason::kWillChangeOpacity};
  auto* masking =
      EffectPaintPropertyNode::Create(*masked, std::move(masking_state));

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *masked)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray)
      .RectKnownToBeOpaque(gfx::Rect(100, 100, 200, 200))
      .HasText()
      .TextKnownToBeOnOpaqueBackground();
  artifact.Chunk(t0(), c0(), *masking)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());

  // Composited mask doesn't affect opaqueness of the masked layer.
  const cc::Layer* masked_layer = LayerAt(0);
  EXPECT_TRUE(masked_layer->contents_opaque());
  EXPECT_TRUE(masked_layer->contents_opaque_for_text());

  const cc::Layer* masking_layer = LayerAt(1);
  const cc::EffectNode& masking_group =
      GetPropertyTrees().effect_tree().Node(masking_layer->effect_tree_index());

  // Render surface is not needed for one child.
  EXPECT_FALSE(masking_group.HasRenderSurface());
  EXPECT_EQ(SkBlendMode::kDstIn, masking_group.blend_mode);

  // The parent also has a render surface to define the scope of the backdrop
  // of the kDstIn blend mode.
  EXPECT_TRUE(GetPropertyTrees()
                  .effect_tree()
                  .parent(masking_group)
                  .HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, NonCompositedMaskClearsOpaqueness) {
  auto* masked =
      CreateOpacityEffect(e0(), 1.0, {CompositingReason::kWillChangeOpacity});
  EffectPaintPropertyNode::State masking_state;
  masking_state.local_transform_space = &t0();
  masking_state.output_clip = &c0();
  masking_state.blend_mode = SkBlendMode::kDstIn;
  auto* masking =
      EffectPaintPropertyNode::Create(*masked, std::move(masking_state));

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *masked)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray)
      .RectKnownToBeOpaque(gfx::Rect(100, 100, 200, 200))
      .HasText()
      .TextKnownToBeOnOpaqueBackground();
  artifact.Chunk(t0(), c0(), *masking)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());

  // Non-composited mask clears opaqueness status of the masked layer.
  const cc::Layer* layer = LayerAt(0);
  EXPECT_EQ(gfx::Size(200, 200), layer->bounds());
  EXPECT_FALSE(layer->contents_opaque());
  EXPECT_FALSE(layer->contents_opaque_for_text());
}

TEST_P(PaintArtifactCompositorTest, CompositedMaskTwoChildren) {
  auto* masked =
      CreateOpacityEffect(e0(), 1.0, {CompositingReason::kWillChangeOpacity});
  EffectPaintPropertyNode::State masking_state;
  masking_state.local_transform_space = &t0();
  masking_state.output_clip = &c0();
  masking_state.blend_mode = SkBlendMode::kDstIn;
  auto* masking =
      EffectPaintPropertyNode::Create(*masked, std::move(masking_state));

  auto* child_of_masked = CreateOpacityEffect(
      *masking, 1.0, {CompositingReason::kWillChangeOpacity});

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *masked)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray);
  artifact.Chunk(t0(), c0(), *child_of_masked)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray);
  artifact.Chunk(t0(), c0(), *masking)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(3u, LayerCount());

  const cc::Layer* masking_layer = LayerAt(2);
  const cc::EffectNode& masking_group =
      GetPropertyTrees().effect_tree().Node(masking_layer->effect_tree_index());

  // There is a render surface because there are two children.
  EXPECT_TRUE(masking_group.HasRenderSurface());
  EXPECT_EQ(SkBlendMode::kDstIn, masking_group.blend_mode);

  // The parent also has a render surface to define the scope of the backdrop
  // of the kDstIn blend mode.
  EXPECT_TRUE(GetPropertyTrees()
                  .effect_tree()
                  .parent(masking_group)
                  .HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, NonCompositedSimpleExoticBlendMode) {
  auto* masked =
      CreateOpacityEffect(e0(), 1.0, {CompositingReason::kWillChangeOpacity});
  EffectPaintPropertyNode::State masking_state;
  masking_state.local_transform_space = &t0();
  masking_state.output_clip = &c0();
  masking_state.blend_mode = SkBlendMode::kXor;
  auto* masking =
      EffectPaintPropertyNode::Create(*masked, std::move(masking_state));

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *masked)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray);
  artifact.Chunk(t0(), c0(), *masking)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());

  const cc::Layer* layer = LayerAt(0);
  const cc::EffectNode& group =
      GetPropertyTrees().effect_tree().Node(layer->effect_tree_index());
  EXPECT_FALSE(group.HasRenderSurface());
  EXPECT_EQ(SkBlendMode::kSrcOver, group.blend_mode);
  // It's the last effect node. |masking| has been decomposited.
  EXPECT_EQ(&group, GetPropertyTrees().effect_tree().back());
}

TEST_P(PaintArtifactCompositorTest, ForcedCompositedExoticBlendMode) {
  auto* masked =
      CreateOpacityEffect(e0(), 1.0, {CompositingReason::kWillChangeOpacity});
  EffectPaintPropertyNode::State masking_state;
  masking_state.local_transform_space = &t0();
  masking_state.output_clip = &c0();
  masking_state.blend_mode = SkBlendMode::kXor;
  masking_state.direct_compositing_reasons = {CompositingReason::kOverlap};
  auto* masking =
      EffectPaintPropertyNode::Create(*masked, std::move(masking_state));

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *masked)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray);
  artifact.Chunk(t0(), c0(), *masking)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());

  const cc::Layer* masking_layer = LayerAt(1);
  const cc::EffectNode& masking_group =
      GetPropertyTrees().effect_tree().Node(masking_layer->effect_tree_index());
  EXPECT_EQ(SkBlendMode::kXor, masking_group.blend_mode);

  // This requires a render surface.
  EXPECT_TRUE(masking_group.HasRenderSurface());
  // The parent also requires a render surface to define the backdrop scope of
  // the blend mode.
  EXPECT_TRUE(GetPropertyTrees()
                  .effect_tree()
                  .parent(masking_group)
                  .HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest,
       CompositedExoticBlendModeOnTwoOpacityAnimationLayers) {
  auto* masked =
      CreateOpacityEffect(e0(), 1.0, {CompositingReason::kWillChangeOpacity});
  auto* masked_child1 = CreateOpacityEffect(
      *masked, 1.0, {CompositingReason::kActiveOpacityAnimation});
  auto* masked_child2 = CreateOpacityEffect(
      *masked, 1.0, {CompositingReason::kActiveOpacityAnimation});
  EffectPaintPropertyNode::State masking_state;
  masking_state.local_transform_space = &t0();
  masking_state.output_clip = &c0();
  masking_state.blend_mode = SkBlendMode::kXor;
  auto* masking =
      EffectPaintPropertyNode::Create(*masked, std::move(masking_state));

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *masked_child1)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray);
  artifact.Chunk(t0(), c0(), *masked_child2)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kBlack);
  artifact.Chunk(t0(), c0(), *masking)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(3u, LayerCount());

  const cc::Layer* masking_layer = LayerAt(2);
  const cc::EffectNode& masking_group =
      GetPropertyTrees().effect_tree().Node(masking_layer->effect_tree_index());
  EXPECT_EQ(SkBlendMode::kXor, masking_group.blend_mode);

  // This requires a render surface.
  EXPECT_TRUE(masking_group.HasRenderSurface());
  // The parent also requires a render surface to define the backdrop scope of
  // the blend mode.
  EXPECT_TRUE(GetPropertyTrees()
                  .effect_tree()
                  .parent(masking_group)
                  .HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest,
       CompositedExoticBlendModeOnTwo3DTransformLayers) {
  auto* masked =
      CreateOpacityEffect(e0(), 1.0, {CompositingReason::kWillChangeOpacity});
  auto* transform1 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                                     {CompositingReason::k3DTransform});
  auto* transform2 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                                     {CompositingReason::k3DTransform});
  EffectPaintPropertyNode::State masking_state;
  masking_state.local_transform_space = &t0();
  masking_state.output_clip = &c0();
  masking_state.blend_mode = SkBlendMode::kXor;
  auto* masking =
      EffectPaintPropertyNode::Create(*masked, std::move(masking_state));

  TestPaintArtifact artifact;
  artifact.Chunk(*transform1, c0(), *masked)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray);
  artifact.Chunk(*transform2, c0(), *masked)
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kBlack);
  artifact.Chunk(t0(), c0(), *masking)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(3u, LayerCount());

  const cc::Layer* masking_layer = LayerAt(2);
  const cc::EffectNode& masking_group =
      GetPropertyTrees().effect_tree().Node(masking_layer->effect_tree_index());
  EXPECT_EQ(SkBlendMode::kXor, masking_group.blend_mode);

  // This requires a render surface.
  EXPECT_TRUE(masking_group.HasRenderSurface());
  // The parent also requires a render surface to define the backdrop scope of
  // the blend mode.
  EXPECT_TRUE(GetPropertyTrees()
                  .effect_tree()
                  .parent(masking_group)
                  .HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, DecompositeExoticBlendModeWithoutBackdrop) {
  auto* parent_effect =
      CreateOpacityEffect(e0(), 1.0, {CompositingReason::kWillChangeOpacity});
  EffectPaintPropertyNode::State blend_state1;
  blend_state1.local_transform_space = &t0();
  blend_state1.blend_mode = SkBlendMode::kScreen;
  auto* blend_effect1 =
      EffectPaintPropertyNode::Create(*parent_effect, std::move(blend_state1));
  EffectPaintPropertyNode::State blend_state2;
  blend_state2.local_transform_space = &t0();
  blend_state2.blend_mode = SkBlendMode::kScreen;
  auto* blend_effect2 =
      EffectPaintPropertyNode::Create(*parent_effect, std::move(blend_state2));

  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), *blend_effect1)
             .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray)
             .Chunk(t0(), c0(), *blend_effect2)
             .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kBlack)
             .Build());

  ASSERT_EQ(1u, LayerCount());
  const auto& effect =
      GetPropertyTrees().effect_tree().Node(LayerAt(0)->effect_tree_index());
  EXPECT_EQ(1.0f, effect.opacity);
  EXPECT_EQ(SkBlendMode::kSrcOver, effect.blend_mode);
  // Don't need a render surface because all blend effects are decomposited.
  EXPECT_FALSE(effect.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest,
       DecompositeExoticBlendModeWithNonDrawingLayer) {
  auto* parent_effect =
      CreateOpacityEffect(e0(), 1.0, {CompositingReason::kWillChangeOpacity});
  EffectPaintPropertyNode::State blend_state1;
  blend_state1.local_transform_space = &t0();
  blend_state1.blend_mode = SkBlendMode::kScreen;
  auto* blend_effect1 =
      EffectPaintPropertyNode::Create(*parent_effect, std::move(blend_state1));
  EffectPaintPropertyNode::State blend_state2;
  blend_state2.local_transform_space = &t0();
  blend_state2.blend_mode = SkBlendMode::kScreen;
  auto* blend_effect2 =
      EffectPaintPropertyNode::Create(*parent_effect, std::move(blend_state2));
  auto* transform = CreateAnimatingTransform(t0());

  Update(TestPaintArtifact()
             .Chunk(*transform, c0(), *parent_effect)
             .Bounds(gfx::Rect(0, 0, 33, 44))
             .Chunk(t0(), c0(), *blend_effect1)
             .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kGray)
             .Chunk(t0(), c0(), *blend_effect2)
             .RectDrawing(gfx::Rect(200, 200, 200, 200), Color::kBlack)
             .Build());

  ASSERT_EQ(2u, LayerCount());
  // This is the empty layer forced by |transform|.
  EXPECT_EQ(gfx::Size(33, 44), LayerAt(0)->bounds());
  EXPECT_FALSE(LayerAt(0)->draws_content());
  // This is the layer containing the paint chunks with |blend_effect1| and
  // |blend_effect2| decomposited.
  EXPECT_EQ(gfx::Size(300, 300), LayerAt(1)->bounds());
  const auto& effect =
      GetPropertyTrees().effect_tree().Node(LayerAt(1)->effect_tree_index());
  EXPECT_EQ(1.0f, effect.opacity);
  EXPECT_EQ(SkBlendMode::kSrcOver, effect.blend_mode);
  // Don't need a render surface because all blend effects are decomposited.
  EXPECT_FALSE(effect.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, UpdateProducesNewSequenceNumber) {
  // A 90 degree clockwise rotation about (100, 100).
  auto* transform =
      CreateTransform(t0(), MakeRotationMatrix(90), gfx::Point3F(100, 100, 0),
                      {CompositingReason::k3DTransform});
  auto* clip = CreateClip(c0(), t0(), FloatRoundedRect(100, 100, 300, 200));
  auto* effect = CreateOpacityEffect(e0(), 0.5);

  TestPaintArtifact test_artifact;
  test_artifact.Chunk(*transform, *clip, *effect)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kWhite);
  test_artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kGray);
  auto& artifact = test_artifact.Build();

  Update(artifact);

  // Two content layers for the differentiated rect drawings and three dummy
  // layers for each of the transform, clip and effect nodes.
  EXPECT_EQ(2u, RootLayer()->children().size());
  int sequence_number = GetPropertyTrees().sequence_number();
  EXPECT_GT(sequence_number, 0);
  for (auto layer : RootLayer()->children()) {
    EXPECT_EQ(sequence_number, layer->property_tree_sequence_number());
  }

  Update(artifact);

  EXPECT_EQ(2u, RootLayer()->children().size());
  sequence_number++;
  EXPECT_EQ(sequence_number, GetPropertyTrees().sequence_number());
  for (auto layer : RootLayer()->children()) {
    EXPECT_EQ(sequence_number, layer->property_tree_sequence_number());
  }

  Update(artifact);

  EXPECT_EQ(2u, RootLayer()->children().size());
  sequence_number++;
  EXPECT_EQ(sequence_number, GetPropertyTrees().sequence_number());
  for (auto layer : RootLayer()->children()) {
    EXPECT_EQ(sequence_number, layer->property_tree_sequence_number());
  }
}

TEST_P(PaintArtifactCompositorTest, DecompositeClip) {
  // A clipped paint chunk that gets merged into a previous layer should
  // only contribute clipped bounds to the layer bound.
  auto* clip = CreateClip(c0(), t0(), FloatRoundedRect(75, 75, 100, 100));

  TestPaintArtifact artifact;
  artifact.Chunk().RectDrawing(gfx::Rect(50, 50, 100, 100), Color::kGray);
  artifact.Chunk(t0(), *clip, e0())
      .RectDrawing(gfx::Rect(100, 100, 100, 100), Color::kGray);
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());

  const cc::Layer* layer = LayerAt(0);
  EXPECT_EQ(gfx::Vector2dF(50.f, 50.f), layer->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(125, 125), layer->bounds());
}

TEST_P(PaintArtifactCompositorTest, DecompositeEffect) {
  // An effect node without direct compositing reason and does not need to
  // group compositing descendants should not be composited and can merge
  // with other chunks.

  auto* effect = CreateOpacityEffect(e0(), 0.5);

  TestPaintArtifact artifact;
  artifact.Chunk().RectDrawing(gfx::Rect(50, 25, 100, 100), Color::kGray);
  artifact.Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(25, 75, 100, 100), Color::kGray);
  artifact.Chunk().RectDrawing(gfx::Rect(75, 75, 100, 100), Color::kGray);
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());

  const cc::Layer* layer = LayerAt(0);
  EXPECT_EQ(gfx::Vector2dF(25.f, 25.f), layer->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(150, 150), layer->bounds());
  EXPECT_EQ(1, layer->effect_tree_index());
}

TEST_P(PaintArtifactCompositorTest, DirectlyCompositedEffect) {
  // An effect node with direct compositing shall be composited.
  auto* effect = CreateOpacityEffect(e0(), 0.5f, CompositingReasons::All());

  TestPaintArtifact artifact;
  artifact.Chunk().RectDrawing(gfx::Rect(50, 25, 100, 100), Color::kGray);
  artifact.Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(25, 75, 100, 100), Color::kGray);
  artifact.Chunk().RectDrawing(gfx::Rect(75, 75, 100, 100), Color::kGray);
  Update(artifact.Build());
  ASSERT_EQ(3u, LayerCount());

  const cc::Layer* layer1 = LayerAt(0);
  EXPECT_EQ(gfx::Vector2dF(50.f, 25.f), layer1->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(100, 100), layer1->bounds());
  EXPECT_EQ(1, layer1->effect_tree_index());

  const cc::Layer* layer2 = LayerAt(1);
  EXPECT_EQ(gfx::Vector2dF(25.f, 75.f), layer2->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(100, 100), layer2->bounds());
  const cc::EffectNode* effect_node =
      &GetPropertyTrees().effect_tree().Node(layer2->effect_tree_index());
  EXPECT_EQ(1, effect_node->parent_id);
  EXPECT_EQ(0.5f, effect_node->opacity);

  const cc::Layer* layer3 = LayerAt(2);
  EXPECT_EQ(gfx::Vector2dF(75.f, 75.f), layer3->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(100, 100), layer3->bounds());
  EXPECT_EQ(1, layer3->effect_tree_index());
}

TEST_P(PaintArtifactCompositorTest, DecompositeDeepEffect) {
  // A paint chunk may enter multiple level effects with or without compositing
  // reasons. This test verifies we still decomposite effects without a direct
  // reason, but stop at a directly composited effect.
  auto* effect1 = CreateOpacityEffect(e0(), 0.1f);
  auto* effect2 =
      CreateOpacityEffect(*effect1, 0.2f, CompositingReasons::All());
  auto* effect3 = CreateOpacityEffect(*effect2, 0.3f);

  TestPaintArtifact artifact;
  artifact.Chunk().RectDrawing(gfx::Rect(50, 25, 100, 100), Color::kGray);
  artifact.Chunk(t0(), c0(), *effect3)
      .RectDrawing(gfx::Rect(25, 75, 100, 100), Color::kGray);
  artifact.Chunk().RectDrawing(gfx::Rect(75, 75, 100, 100), Color::kGray);
  Update(artifact.Build());
  ASSERT_EQ(3u, LayerCount());

  const cc::Layer* layer1 = LayerAt(0);
  EXPECT_EQ(gfx::Vector2dF(50.f, 25.f), layer1->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(100, 100), layer1->bounds());
  EXPECT_EQ(1, layer1->effect_tree_index());

  const cc::Layer* layer2 = LayerAt(1);
  EXPECT_EQ(gfx::Vector2dF(25.f, 75.f), layer2->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(100, 100), layer2->bounds());
  const cc::EffectNode* effect_node2 =
      &GetPropertyTrees().effect_tree().Node(layer2->effect_tree_index());
  EXPECT_EQ(0.2f, effect_node2->opacity);
  const cc::EffectNode* effect_node1 =
      &GetPropertyTrees().effect_tree().Node(effect_node2->parent_id);
  EXPECT_EQ(1, effect_node1->parent_id);
  EXPECT_EQ(0.1f, effect_node1->opacity);

  const cc::Layer* layer3 = LayerAt(2);
  EXPECT_EQ(gfx::Vector2dF(75.f, 75.f), layer3->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(100, 100), layer3->bounds());
  EXPECT_EQ(1, layer3->effect_tree_index());
}

TEST_P(PaintArtifactCompositorTest, IndirectlyCompositedEffect) {
  // An effect node without direct compositing still needs to be composited
  // for grouping, if some chunks need to be composited.
  auto* effect = CreateOpacityEffect(e0(), 0.5f);
  auto* transform = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                                    {CompositingReason::k3DTransform});

  TestPaintArtifact artifact;
  artifact.Chunk().RectDrawing(gfx::Rect(50, 25, 100, 100), Color::kGray);
  artifact.Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(25, 75, 100, 100), Color::kGray);
  artifact.Chunk(*transform, c0(), *effect)
      .RectDrawing(gfx::Rect(75, 75, 100, 100), Color::kGray);
  Update(artifact.Build());
  ASSERT_EQ(3u, LayerCount());

  const cc::Layer* layer1 = LayerAt(0);
  EXPECT_EQ(gfx::Vector2dF(50.f, 25.f), layer1->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(100, 100), layer1->bounds());
  EXPECT_EQ(1, layer1->effect_tree_index());

  const cc::Layer* layer2 = LayerAt(1);
  EXPECT_EQ(gfx::Vector2dF(25.f, 75.f), layer2->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(100, 100), layer2->bounds());
  const cc::EffectNode* effect_node =
      &GetPropertyTrees().effect_tree().Node(layer2->effect_tree_index());
  EXPECT_EQ(1, effect_node->parent_id);
  EXPECT_EQ(0.5f, effect_node->opacity);

  const cc::Layer* layer3 = LayerAt(2);
  EXPECT_EQ(gfx::Vector2dF(75.f, 75.f), layer3->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(100, 100), layer3->bounds());
  EXPECT_EQ(effect_node->id, layer3->effect_tree_index());
}

TEST_P(PaintArtifactCompositorTest, DecompositedEffectNotMergingDueToOverlap) {
  // This tests an effect that doesn't need to be composited, but needs
  // separate backing due to overlap with a previous composited effect.
  auto* effect1 = CreateOpacityEffect(e0(), 0.1f);
  auto* effect2 = CreateOpacityEffect(e0(), 0.2f);
  auto* transform = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                                    {CompositingReason::k3DTransform});
  TestPaintArtifact artifact;
  artifact.Chunk().RectDrawing(gfx::Rect(0, 0, 40, 40), Color::kGray);
  artifact.Chunk(t0(), c0(), *effect1)
      .RectDrawing(gfx::Rect(50, 0, 40, 40), Color::kGray);
  // This chunk has a transform that must be composited, thus causing effect1
  // to be composited too.
  artifact.Chunk(*transform, c0(), *effect1)
      .RectDrawing(gfx::Rect(100, 0, 40, 40), Color::kGray);
  artifact.Chunk(t0(), c0(), *effect2)
      .RectDrawing(gfx::Rect(100, 50, 40, 40), Color::kGray);
  // This chunk overlaps with the 2nd chunk, but is seemingly safe to merge.
  // However because effect1 gets composited due to a composited transform,
  // we can't merge with effect1 nor skip it to merge with the first chunk.
  artifact.Chunk(t0(), c0(), *effect2)
      .RectDrawing(gfx::Rect(50, 0, 40, 40), Color::kGray);

  Update(artifact.Build());
  ASSERT_EQ(4u, LayerCount());

  const cc::Layer* layer1 = LayerAt(0);
  EXPECT_EQ(gfx::Vector2dF(0.f, 0.f), layer1->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(40, 40), layer1->bounds());
  EXPECT_EQ(1, layer1->effect_tree_index());

  const cc::Layer* layer2 = LayerAt(1);
  EXPECT_EQ(gfx::Vector2dF(50.f, 0.f), layer2->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(40, 40), layer2->bounds());
  const cc::EffectNode* effect_node =
      &GetPropertyTrees().effect_tree().Node(layer2->effect_tree_index());
  EXPECT_EQ(1, effect_node->parent_id);
  EXPECT_EQ(0.1f, effect_node->opacity);

  const cc::Layer* layer3 = LayerAt(2);
  EXPECT_EQ(gfx::Vector2dF(100.f, 0.f), layer3->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(40, 40), layer3->bounds());
  EXPECT_EQ(effect_node->id, layer3->effect_tree_index());

  const cc::Layer* layer4 = LayerAt(3);
  EXPECT_EQ(gfx::Vector2dF(50.f, 0.f), layer4->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(90, 90), layer4->bounds());
  EXPECT_EQ(1, layer4->effect_tree_index());
}

TEST_P(PaintArtifactCompositorTest, EffectivelyInvisibleChunk) {
  UpdateWithEffectivelyInvisibleChunk(false, false);
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Size(10, 10), LayerAt(0)->bounds());
  EXPECT_FALSE(LayerAt(0)->draws_content());
  EXPECT_FALSE(LayerAt(0)->GetPicture());
}

TEST_P(PaintArtifactCompositorTest, EffectivelyInvisibleSolidColorChunk) {
  TestPaintArtifact artifact;
  artifact.Chunk()
      .EffectivelyInvisible()
      .RectDrawing(gfx::Rect(10, 0, 10, 10), Color(255, 0, 0))
      .IsSolidColor();
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Size(10, 10), LayerAt(0)->bounds());
  EXPECT_TRUE(LayerAt(0)->IsSolidColorLayerForTesting());
  EXPECT_FALSE(LayerAt(0)->draws_content());
  EXPECT_FALSE(LayerAt(0)->GetPicture());
}

TEST_P(PaintArtifactCompositorTest,
       EffectivelyInvisibleChunkWithPrecedingChunk) {
  UpdateWithEffectivelyInvisibleChunk(true, false);
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Size(20, 10), LayerAt(0)->bounds());
  EXPECT_TRUE(LayerAt(0)->draws_content());
  EXPECT_THAT(LayerAt(0)->GetPicture(),
              Pointee(DrawsRectangles(
                  {RectWithColor(gfx::RectF(0, 0, 10, 10), Color::kBlack)})));
}

TEST_P(PaintArtifactCompositorTest,
       EffectivelyInvisibleChunkWithSubsequentChunk) {
  UpdateWithEffectivelyInvisibleChunk(false, true);
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Size(20, 20), LayerAt(0)->bounds());
  EXPECT_TRUE(LayerAt(0)->draws_content());
  EXPECT_THAT(LayerAt(0)->GetPicture(),
              Pointee(DrawsRectangles(
                  {RectWithColor(gfx::RectF(0, 10, 10, 10), Color::kWhite)})));
}

TEST_P(PaintArtifactCompositorTest,
       EffectivelyInvisibleChunkWithPrecedingAndSubsequentChunks) {
  UpdateWithEffectivelyInvisibleChunk(true, true);
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Size(20, 20), LayerAt(0)->bounds());
  EXPECT_TRUE(LayerAt(0)->draws_content());
  EXPECT_THAT(LayerAt(0)->GetPicture(),
              Pointee(DrawsRectangles(
                  {RectWithColor(gfx::RectF(0, 0, 10, 10), Color::kBlack),
                   RectWithColor(gfx::RectF(0, 10, 10, 10), Color::kWhite)})));
}

TEST_P(PaintArtifactCompositorTest, UpdateManagesLayerElementIds) {
  auto* transform = CreateAnimatingTransform(t0());
  CompositorElementId element_id = transform->GetCompositorElementId();

  {
    TestPaintArtifact artifact;
    artifact.Chunk(*transform, c0(), e0())
        .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);

    Update(artifact.Build());
    ASSERT_EQ(1u, LayerCount());
    ASSERT_TRUE(GetLayerTreeHost().IsElementInPropertyTrees(
        element_id, cc::ElementListType::ACTIVE));
  }

  {
    TestPaintArtifact artifact;
    ASSERT_TRUE(GetLayerTreeHost().IsElementInPropertyTrees(
        element_id, cc::ElementListType::ACTIVE));
    Update(artifact.Build());
    ASSERT_EQ(0u, LayerCount());
    ASSERT_FALSE(GetLayerTreeHost().IsElementInPropertyTrees(
        element_id, cc::ElementListType::ACTIVE));
  }
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipSimple) {
  // This tests the simplest case that a single layer needs to be clipped
  // by a single composited rounded clip.
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //       content0
  // [ mask_isolation_0 ]
  // [        e0        ]
  // One content layer.
  ASSERT_EQ(1u, LayerCount());
  // There is still a "synthesized layer" but it's null.
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));

  const cc::Layer* content0 = LayerAt(0);

  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_TRUE(mask_isolation_0.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_0.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_0.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipRotatedNotSupported) {
  // Synthesized clips are not currently supported when rotated (or any
  // transform that is not 2D axis-aligned).
  auto* transform =
      CreateTransform(t0(), MakeRotationMatrix(45), gfx::Point3F(100, 100, 0),
                      {CompositingReason::k3DTransform});

  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), *transform, rrect);

  TestPaintArtifact artifact;
  artifact.Chunk(*transform, *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //             clip_mask0
  // content0 [ mask_effect_0 ]
  // [    mask_isolation_0    ]
  // [           e0           ]
  // One content layer.
  ASSERT_EQ(2u, LayerCount());
  ASSERT_EQ(1u, SynthesizedClipLayerCount());

  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* clip_mask0 = LayerAt(1);

  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_TRUE(mask_isolation_0.HasRenderSurface());

  EXPECT_EQ(SynthesizedClipLayerAt(0), clip_mask0);
  EXPECT_TRUE(clip_mask0->draws_content());
  EXPECT_EQ(cc::HitTestOpaqueness::kMixed, clip_mask0->hit_test_opaqueness());
  EXPECT_EQ(gfx::Size(306, 206), clip_mask0->bounds());
  EXPECT_EQ(gfx::Vector2dF(47, 47), clip_mask0->offset_to_transform_parent());
  // c1 should be applied in the clip mask layer.
  EXPECT_EQ(c0_id, clip_mask0->clip_tree_index());
  int mask_effect_0_id = clip_mask0->effect_tree_index();
  const cc::EffectNode& mask_effect_0 =
      GetPropertyTrees().effect_tree().Node(mask_effect_0_id);
  ASSERT_EQ(mask_isolation_0_id, mask_effect_0.parent_id);
  EXPECT_EQ(SkBlendMode::kDstIn, mask_effect_0.blend_mode);
  // Render surface is not needed for DstIn controlling only one layer.
  EXPECT_FALSE(mask_effect_0.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClip90DegRotationSupported) {
  // 90-degree rotations are axis-aligned, and so the synthetic clip is
  // supported.
  auto* transform =
      CreateTransform(t0(), MakeRotationMatrix(90), gfx::Point3F(100, 100, 0),
                      {CompositingReason::k3DTransform});

  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), *transform, rrect);

  TestPaintArtifact artifact;
  artifact.Chunk(*transform, *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //       content0
  // [ mask_isolation_0 ]
  // [        e0        ]
  // One content layer.
  ASSERT_EQ(1u, LayerCount());
  // There is still a "synthesized layer" but it's null.
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));

  const cc::Layer* content0 = LayerAt(0);

  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_TRUE(mask_isolation_0.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_0.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_0.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest,
       SynthesizedClipShaderBasedBorderRadiusNotSupported2) {
  // This tests the simplest case that a single layer needs to be clipped
  // by a single composited rounded clip. Because the radius is unsymmetric,
  // it falls back to a mask layer.
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 30, 40);
  auto* c1 = CreateClip(c0(), t0(), rrect);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //             clip_mask0
  // content0 [ mask_effect_0 ]
  // [    mask_isolation_0    ]
  // [           e0           ]
  // One content layer.
  ASSERT_EQ(2u, LayerCount());
  ASSERT_EQ(1u, SynthesizedClipLayerCount());

  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* clip_mask0 = LayerAt(1);

  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_TRUE(mask_isolation_0.HasRenderSurface());

  EXPECT_EQ(SynthesizedClipLayerAt(0), clip_mask0);
  EXPECT_TRUE(clip_mask0->draws_content());
  EXPECT_EQ(cc::HitTestOpaqueness::kMixed, clip_mask0->hit_test_opaqueness());
  EXPECT_EQ(gfx::Size(304, 204), clip_mask0->bounds());
  EXPECT_EQ(gfx::Vector2dF(48, 48), clip_mask0->offset_to_transform_parent());
  EXPECT_EQ(c0_id, clip_mask0->clip_tree_index());
  int mask_effect_0_id = clip_mask0->effect_tree_index();
  const cc::EffectNode& mask_effect_0 =
      GetPropertyTrees().effect_tree().Node(mask_effect_0_id);
  ASSERT_EQ(mask_isolation_0_id, mask_effect_0.parent_id);
  EXPECT_EQ(SkBlendMode::kDstIn, mask_effect_0.blend_mode);

  // The masks DrawsContent because it has content that it masks which also
  // DrawsContent.
  EXPECT_TRUE(clip_mask0->draws_content());
}

TEST_P(
    PaintArtifactCompositorTest,
    SynthesizedClipSimpleShaderBasedBorderRadiusNotSupportedMacNonEqualCorners) {
  // Tests that on Mac, we fall back to a mask layer if the corners are not all
  // the same radii.
  gfx::SizeF corner(30, 30);
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), corner, corner, corner,
                         gfx::SizeF());
  auto* c1 = CreateClip(c0(), t0(), rrect);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

#if BUILDFLAG(IS_MAC)
  ASSERT_EQ(2u, LayerCount());
#else
  ASSERT_EQ(1u, LayerCount());
#endif
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipNested) {
  // This tests the simplest case that a single layer needs to be clipped
  // by a single composited rounded clip.
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);
  auto* c2 = CreateClip(*c1, t0(), rrect);
  auto* c3 = CreateClip(*c2, t0(), rrect);
  auto* t1 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                             {CompositingReason::kWillChangeTransform});
  CompositorFilterOperations filter_operations;
  filter_operations.AppendBlurFilter(5);
  auto* filter = CreateFilterEffect(e0(), t0(), c1, filter_operations);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, *filter)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(*t1, *c3, *filter)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //               content1
  //          [ mask_isolation_2 ]
  // content0 [ mask_isolation_1 ]
  // [          filter           ]
  // [     mask_isolation_0      ]
  // [            e0             ]
  // Two content layers.
  ///
  // mask_isolation_1 will have a render surface. mask_isolation_2 will not
  // because non-leaf synthetic rounded clips must have a render surface.
  // mask_isolation_0 will not because it is a leaf synthetic rounded clip
  // in the render surface created by the filter.

  ASSERT_EQ(2u, LayerCount());
  // There is still a "synthesized layer" but it's null.
  ASSERT_EQ(3u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));
  EXPECT_FALSE(SynthesizedClipLayerAt(1));
  EXPECT_FALSE(SynthesizedClipLayerAt(2));

  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* content1 = LayerAt(1);

  constexpr int c1_id = 2;
  constexpr int e1_id = 2;

  int c3_id = content1->clip_tree_index();
  const cc::ClipNode& cc_c3 = GetPropertyTrees().clip_tree().Node(c3_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c3.clip);
  const cc::ClipNode& cc_c2 =
      GetPropertyTrees().clip_tree().Node(cc_c3.parent_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c2.clip);
  ASSERT_EQ(c1_id, cc_c2.parent_id);
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(c1_id, content0->clip_tree_index());
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);

  int mask_isolation_2_id = content1->effect_tree_index();
  const cc::EffectNode& mask_isolation_2 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_2_id);
  const cc::EffectNode& mask_isolation_1 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_2.parent_id);
  const cc::EffectNode& cc_filter =
      GetPropertyTrees().effect_tree().Node(mask_isolation_1.parent_id);
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(cc_filter.parent_id);

  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_TRUE(mask_isolation_0.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_0.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_0.HasRenderSurface());

  ASSERT_EQ(e1_id, cc_filter.parent_id);
  EXPECT_EQ(cc_filter.id, content0->effect_tree_index());
  EXPECT_EQ(SkBlendMode::kSrcOver, cc_filter.blend_mode);
  EXPECT_FALSE(cc_filter.is_fast_rounded_corner);
  EXPECT_TRUE(cc_filter.HasRenderSurface());

  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_1.blend_mode);
  EXPECT_TRUE(mask_isolation_1.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_1.mask_filter_info.rounded_corner_bounds());
  EXPECT_TRUE(mask_isolation_1.HasRenderSurface());

  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_2.blend_mode);
  EXPECT_TRUE(mask_isolation_2.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_2.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_2.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipIsNotDrawable) {
  // This tests the simplist case that a single layer needs to be clipped
  // by a single composited rounded clip.
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 0, 0), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //       content0
  // [ mask_isolation_0 ]
  // [        e0        ]
  // One content layer, no clip mask (because layer doesn't draw content).
  ASSERT_EQ(1u, LayerCount());
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  // There is a synthesized clip", but it has no layer backing.
  ASSERT_EQ(nullptr, SynthesizedClipLayerAt(0));

  const cc::Layer* content0 = LayerAt(0);

  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_TRUE(mask_isolation_0.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_0.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_0.has_masking_child);
  EXPECT_TRUE(GetPropertyTrees().effect_tree().HitTestMayBeAffectedByMask(
      mask_isolation_0_id));
}

TEST_P(PaintArtifactCompositorTest, GetLayersAsJSONSynthesizedClipMaskLayer) {
  // A synthesized clip mask layer is emitted in the clip's local transform
  // space. When the only masked content is composited into a descendant
  // space, no pending layer shares that space, and GetLayersAsJSON must
  // resolve the mask layer's transform from the synthesized clip cache.
  auto* t1 = CreateTransform(t0(), MakeTranslationMatrix(50, 0));
  auto* t2 = CreateTransform(*t1, gfx::Transform(), gfx::Point3F(),
                             {CompositingReason::kWillChangeTransform});
  auto* c1 = CreateClipPathClip(c0(), *t1, FloatRoundedRect(50, 50, 300, 200));

  TestPaintArtifact artifact;
  artifact.Chunk(*t2, *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());
  ASSERT_EQ(SynthesizedClipLayerAt(0), LayerAt(1));

  std::unique_ptr<JSONObject> json =
      GetPaintArtifactCompositor().GetLayersAsJSON(0);
  ASSERT_TRUE(json);
  JSONArray* layers = json->GetArray("layers");
  ASSERT_TRUE(layers);
  EXPECT_EQ(2u, layers->size());
}

TEST_P(PaintArtifactCompositorTest, ReuseSyntheticClip) {
  // This tests the simplist case that a single layer needs to be clipped
  // by a single composited rounded clip.
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);
  auto* c2 = CreateClip(c0(), t0(), rrect);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 0, 0), Color::kBlack);
  Update(artifact.Build());

  const cc::Layer* content0 = LayerAt(0);

  cc::ElementId old_element_id = GetPropertyTrees()
                                     .effect_tree()
                                     .Node(content0->effect_tree_index())
                                     .element_id;

  TestPaintArtifact repeated_artifact;
  repeated_artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 0, 0), Color::kBlack);
  Update(repeated_artifact.Build());
  const cc::Layer* content1 = LayerAt(0);

  // Check that stable ids are reused across updates.
  EXPECT_EQ(GetPropertyTrees()
                .effect_tree()
                .Node(content1->effect_tree_index())
                .element_id,
            old_element_id);

  TestPaintArtifact changed_artifact;
  changed_artifact.Chunk(t0(), *c2, e0())
      .RectDrawing(gfx::Rect(0, 0, 0, 0), Color::kBlack);
  Update(changed_artifact.Build());
  const cc::Layer* content2 = LayerAt(0);

  // The new artifact changed the clip node to c2, so the synthetic clip should
  // not be reused.
  EXPECT_NE(GetPropertyTrees()
                .effect_tree()
                .Node(content2->effect_tree_index())
                .element_id,
            old_element_id);
}

TEST_P(PaintArtifactCompositorTest,
       SynthesizedClipIndirectlyCompositedClipPath) {
  // This tests the case that a clip node needs to be synthesized due to
  // applying clip path to a composited effect.
  auto* c1 = CreateClipPathClip(c0(), t0(), FloatRoundedRect(50, 50, 300, 200));
  auto* e1 = CreateOpacityEffect(e0(), t0(), c1, 1,
                                 {CompositingReason::kWillChangeOpacity});

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, *e1)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  // content0   clip_mask0
  // [  e1  ][ mask_effect_0 ]
  // [   mask_isolation_0    ]
  // [          e0           ]
  // One content layer, one clip mask.
  ASSERT_EQ(2u, LayerCount());
  ASSERT_EQ(1u, SynthesizedClipLayerCount());

  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* clip_mask0 = LayerAt(1);

  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int e1_id = content0->effect_tree_index();
  const cc::EffectNode& cc_e1 = GetPropertyTrees().effect_tree().Node(e1_id);
  EXPECT_EQ(c1_id, cc_e1.clip_id);
  int mask_isolation_0_id = cc_e1.parent_id;
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(c0_id, mask_isolation_0.clip_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);

  EXPECT_EQ(SynthesizedClipLayerAt(0), clip_mask0);
  EXPECT_EQ(gfx::Size(304, 204), clip_mask0->bounds());
  EXPECT_EQ(gfx::Vector2dF(48, 48), clip_mask0->offset_to_transform_parent());
  EXPECT_EQ(c0_id, clip_mask0->clip_tree_index());
  int mask_effect_0_id = clip_mask0->effect_tree_index();
  const cc::EffectNode& mask_effect_0 =
      GetPropertyTrees().effect_tree().Node(mask_effect_0_id);
  ASSERT_EQ(mask_isolation_0_id, mask_effect_0.parent_id);
  EXPECT_EQ(c0_id, mask_effect_0.clip_id);
  EXPECT_EQ(SkBlendMode::kDstIn, mask_effect_0.blend_mode);
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipContiguous) {
  // This tests the case that a two back-to-back composited layers having
  // the same composited rounded clip can share the synthesized mask.
  auto* t1 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                             {CompositingReason::kWillChangeTransform});

  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(*t1, *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //   content0  content1
  // [  mask_isolation_0  ]
  // [         e0         ]
  // Two content layers, one clip mask.
  ASSERT_EQ(2u, LayerCount());
  // There is still a "synthesized layer" but it's null.
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));

  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* content1 = LayerAt(1);

  EXPECT_EQ(t0_id, content0->transform_tree_index());
  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);

  int t1_id = content1->transform_tree_index();
  const cc::TransformNode& cc_t1 =
      GetPropertyTrees().transform_tree().Node(t1_id);
  ASSERT_EQ(t0_id, cc_t1.parent_id);
  EXPECT_EQ(c1_id, content1->clip_tree_index());
  EXPECT_EQ(mask_isolation_0_id, content1->effect_tree_index());

  EXPECT_TRUE(mask_isolation_0.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_0.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_0.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipDiscontiguous) {
  // This tests the case that a two composited layers having the same
  // composited rounded clip cannot share the synthesized mask if there is
  // another layer in the middle.
  auto* t1 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                             {CompositingReason::kWillChangeTransform});

  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(*t1, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //       content0                     content2
  // [ mask_isolation_0 ] content1 [ mask_isolation_1 ]
  // [                       e0                       ]
  // Three content layers.
  ASSERT_EQ(3u, LayerCount());
  // There are still "synthesized layers" but they're null because they use
  // fast rounded corners.
  ASSERT_EQ(2u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));
  EXPECT_FALSE(SynthesizedClipLayerAt(1));

  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* content1 = LayerAt(1);
  const cc::Layer* content2 = LayerAt(2);

  EXPECT_EQ(t0_id, content0->transform_tree_index());
  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_TRUE(mask_isolation_0.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_0.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_0.HasRenderSurface());

  int t1_id = content1->transform_tree_index();
  const cc::TransformNode& cc_t1 =
      GetPropertyTrees().transform_tree().Node(t1_id);
  ASSERT_EQ(t0_id, cc_t1.parent_id);
  EXPECT_EQ(c0_id, content1->clip_tree_index());
  EXPECT_EQ(e0_id, content1->effect_tree_index());

  EXPECT_EQ(t0_id, content2->transform_tree_index());
  EXPECT_EQ(c1_id, content2->clip_tree_index());
  int mask_isolation_1_id = content2->effect_tree_index();
  const cc::EffectNode& mask_isolation_1 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_1_id);
  EXPECT_NE(mask_isolation_0_id, mask_isolation_1_id);
  ASSERT_EQ(e0_id, mask_isolation_1.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_1.blend_mode);
  EXPECT_TRUE(mask_isolation_1.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_1.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_1.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipAcrossChildEffect) {
  // This tests the case that an effect having the same output clip as the
  // layers before and after it can share the synthesized mask.
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);
  auto* e1 = CreateOpacityEffect(e0(), t0(), c1, 1,
                                 {CompositingReason::kWillChangeOpacity});

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(t0(), *c1, *e1)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //          content1
  // content0 [  e1  ] content2
  // [    mask_isolation_0    ]
  // [           e0           ]
  // Three content layers.
  ASSERT_EQ(3u, LayerCount());
  // There is still a "synthesized layer" but it's null.
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));

  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* content1 = LayerAt(1);
  const cc::Layer* content2 = LayerAt(2);

  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_FALSE(mask_isolation_0.HasRenderSurface());

  EXPECT_EQ(c1_id, content1->clip_tree_index());
  int e1_id = content1->effect_tree_index();
  const cc::EffectNode& cc_e1 = GetPropertyTrees().effect_tree().Node(e1_id);
  ASSERT_EQ(mask_isolation_0_id, cc_e1.parent_id);

  EXPECT_EQ(c1_id, content2->clip_tree_index());
  EXPECT_EQ(mask_isolation_0_id, content2->effect_tree_index());

  int e2_id = content2->effect_tree_index();
  const cc::EffectNode& cc_e2 = GetPropertyTrees().effect_tree().Node(e2_id);
  EXPECT_TRUE(cc_e2.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_0.mask_filter_info.rounded_corner_bounds());
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipRespectOutputClip) {
  // This tests the case that a layer cannot share the synthesized mask despite
  // having the same composited rounded clip if it's enclosed by an effect not
  // clipped by the common clip.
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);

  CompositorFilterOperations non_trivial_filter;
  non_trivial_filter.AppendBlurFilter(5);
  auto* e1 = CreateFilterEffect(e0(), non_trivial_filter,
                                {CompositingReason::kActiveFilterAnimation});

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(t0(), *c1, *e1)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //                           content1
  //       content0      [ mask_isolation_1 ]      content2
  // [ mask_isolation_0 ][        e1        ][ mask_isolation_2  ]
  // [                            e0                             ]
  // Three content layers.
  ASSERT_EQ(3u, LayerCount());
  // There are still "synthesized layers" but they're null because they use
  // fast rounded corners.
  ASSERT_EQ(3u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));
  EXPECT_FALSE(SynthesizedClipLayerAt(1));
  EXPECT_FALSE(SynthesizedClipLayerAt(2));

  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* content1 = LayerAt(1);
  const cc::Layer* content2 = LayerAt(2);

  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_TRUE(mask_isolation_0.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_0.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_0.HasRenderSurface());

  EXPECT_EQ(c1_id, content1->clip_tree_index());
  int mask_isolation_1_id = content1->effect_tree_index();
  const cc::EffectNode& mask_isolation_1 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_1_id);
  EXPECT_NE(mask_isolation_0_id, mask_isolation_1_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_1.blend_mode);
  int e1_id = mask_isolation_1.parent_id;
  const cc::EffectNode& cc_e1 = GetPropertyTrees().effect_tree().Node(e1_id);
  ASSERT_EQ(e0_id, cc_e1.parent_id);
  EXPECT_TRUE(mask_isolation_1.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_1.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_1.HasRenderSurface());

  EXPECT_EQ(c1_id, content2->clip_tree_index());
  int mask_isolation_2_id = content2->effect_tree_index();
  const cc::EffectNode& mask_isolation_2 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_2_id);
  EXPECT_NE(mask_isolation_0_id, mask_isolation_2_id);
  EXPECT_NE(mask_isolation_1_id, mask_isolation_2_id);
  ASSERT_EQ(e0_id, mask_isolation_2.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_2.blend_mode);
  EXPECT_TRUE(mask_isolation_2.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_2.mask_filter_info.rounded_corner_bounds());
  EXPECT_FALSE(mask_isolation_2.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipDelegateBlending) {
  // This tests the case that an effect with exotic blending cannot share
  // the synthesized mask with its siblings because its blending has to be
  // applied by the outermost mask.
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);

  EffectPaintPropertyNode::State e1_state;
  e1_state.local_transform_space = &t0();
  e1_state.output_clip = c1;
  e1_state.blend_mode = SkBlendMode::kMultiply;
  e1_state.direct_compositing_reasons = {CompositingReason::kWillChangeOpacity};
  auto* e1 = EffectPaintPropertyNode::Create(e0(), std::move(e1_state));

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(t0(), *c1, *e1)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //                     content1
  //       content0      [  e1  ]                     content2
  // [ mask_isolation_0 ][  mask_isolation_1   ][ mask_isolation_2  ]
  // [                              e0                              ]
  // Three content layers.
  ASSERT_EQ(3u, LayerCount());
  // There are still "synthesized layers" but they're null because they use
  // fast rounded corners.
  ASSERT_EQ(3u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));
  EXPECT_FALSE(SynthesizedClipLayerAt(1));
  EXPECT_FALSE(SynthesizedClipLayerAt(2));

  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* content1 = LayerAt(1);
  const cc::Layer* content2 = LayerAt(2);

  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_TRUE(mask_isolation_0.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_0.mask_filter_info.rounded_corner_bounds());

  EXPECT_EQ(c1_id, content1->clip_tree_index());
  int e1_id = content1->effect_tree_index();
  const cc::EffectNode& cc_e1 = GetPropertyTrees().effect_tree().Node(e1_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, cc_e1.blend_mode);
  int mask_isolation_1_id = cc_e1.parent_id;
  const cc::EffectNode& mask_isolation_1 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_1_id);
  EXPECT_NE(mask_isolation_0_id, mask_isolation_1_id);
  ASSERT_EQ(e0_id, mask_isolation_1.parent_id);
  EXPECT_EQ(SkBlendMode::kMultiply, mask_isolation_1.blend_mode);
  EXPECT_TRUE(mask_isolation_1.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_1.mask_filter_info.rounded_corner_bounds());

  EXPECT_EQ(c1_id, content2->clip_tree_index());
  int mask_isolation_2_id = content2->effect_tree_index();
  const cc::EffectNode& mask_isolation_2 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_2_id);
  EXPECT_NE(mask_isolation_0_id, mask_isolation_2_id);
  EXPECT_NE(mask_isolation_1_id, mask_isolation_2_id);
  ASSERT_EQ(e0_id, mask_isolation_2.parent_id);
  EXPECT_EQ(SkBlendMode::kSrcOver, mask_isolation_0.blend_mode);
  EXPECT_TRUE(mask_isolation_2.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_2.mask_filter_info.rounded_corner_bounds());
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipDelegateBackdropFilter) {
  // This tests the case that an effect with backdrop filter cannot share
  // the synthesized mask with its siblings because its backdrop filter has to
  // be applied by the outermost mask in the correct transform space.
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);
  auto* c2 = CreateClip(*c1, t0(), FloatRoundedRect(60, 60, 200, 100));

  auto* t1 = Create2DTranslation(t0(), 10, 20);
  CompositorFilterOperations blur_filter;
  blur_filter.AppendBlurFilter(5);
  auto* e1 = CreateBackdropFilterEffect(e0(), *t1, c2, blur_filter, 0.5f);

  TestPaintArtifact artifact;
  artifact.Chunk(*t1, *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(*t1, *c2, *e1)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(*t1, *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //                           content1
  //       content0      [        e1        ]      content2
  // [ mask_isolation_0 ][ mask_isolation_1 ][ mask_isolation_2  ]
  // [                            e0                             ]
  // Three content layers.
  ASSERT_EQ(3u, LayerCount());
  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* content1 = LayerAt(1);
  const cc::Layer* content2 = LayerAt(2);

  // Three synthesized layers, all are null because they use fast rounded
  // corners.
  ASSERT_EQ(3u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));
  EXPECT_FALSE(SynthesizedClipLayerAt(1));
  EXPECT_FALSE(SynthesizedClipLayerAt(2));

  int t1_id = content0->transform_tree_index();
  EXPECT_EQ(t0_id, GetPropertyTrees().transform_tree().Node(t1_id).parent_id);
  int c1_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);
  EXPECT_EQ(t0_id, cc_c1.transform_id);
  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  ASSERT_EQ(e0_id, mask_isolation_0.parent_id);
  EXPECT_EQ(t0_id, mask_isolation_0.transform_id);
  EXPECT_EQ(c0_id, mask_isolation_0.clip_id);
  EXPECT_TRUE(mask_isolation_0.backdrop_filters.IsEmpty());
  EXPECT_TRUE(mask_isolation_0.is_fast_rounded_corner);
  EXPECT_EQ(1.0f, mask_isolation_0.opacity);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_0.mask_filter_info.rounded_corner_bounds());

  EXPECT_EQ(t1_id, content1->transform_tree_index());
  int c2_id = content1->clip_tree_index();
  const cc::ClipNode& cc_c2 = GetPropertyTrees().clip_tree().Node(c2_id);
  EXPECT_EQ(gfx::RectF(60, 60, 200, 100), cc_c2.clip);
  EXPECT_EQ(c1_id, cc_c2.parent_id);
  EXPECT_EQ(t0_id, cc_c2.transform_id);
  int e1_id = content1->effect_tree_index();
  const cc::EffectNode& cc_e1 = GetPropertyTrees().effect_tree().Node(e1_id);
  EXPECT_TRUE(cc_e1.backdrop_filters.IsEmpty());
  EXPECT_EQ(1.0f, cc_e1.opacity);
  EXPECT_EQ(t1_id, cc_e1.transform_id);
  EXPECT_EQ(c2_id, cc_e1.clip_id);
  EXPECT_FALSE(cc_e1.backdrop_mask_element_id);

  int mask_isolation_1_id = cc_e1.parent_id;
  const cc::EffectNode& mask_isolation_1 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_1_id);
  EXPECT_NE(mask_isolation_0_id, mask_isolation_1_id);
  ASSERT_EQ(e0_id, mask_isolation_1.parent_id);
  EXPECT_EQ(t1_id, mask_isolation_1.transform_id);
  EXPECT_EQ(c2_id, mask_isolation_1.clip_id);
  EXPECT_FALSE(mask_isolation_1.backdrop_filters.IsEmpty());
  EXPECT_TRUE(mask_isolation_1.is_fast_rounded_corner);
  // Opacity should also be moved to mask_isolation_1.
  EXPECT_EQ(0.5f, mask_isolation_1.opacity);
  // Retain the original clip's transform space.
  std::optional<int> filter_info_clip_id =
      mask_isolation_1.mask_filter_info.clip_id();
  ASSERT_TRUE(filter_info_clip_id.has_value());
  EXPECT_EQ(c1_id, filter_info_clip_id.value());
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_1.mask_filter_info.rounded_corner_bounds());

  EXPECT_EQ(t1_id, content2->transform_tree_index());
  EXPECT_EQ(c1_id, content2->clip_tree_index());
  int mask_isolation_2_id = content2->effect_tree_index();
  const cc::EffectNode& mask_isolation_2 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_2_id);
  EXPECT_NE(mask_isolation_0_id, mask_isolation_2_id);
  EXPECT_NE(mask_isolation_1_id, mask_isolation_2_id);
  ASSERT_EQ(e0_id, mask_isolation_2.parent_id);
  EXPECT_EQ(t0_id, mask_isolation_2.transform_id);
  EXPECT_EQ(c0_id, mask_isolation_2.clip_id);
  EXPECT_TRUE(mask_isolation_2.backdrop_filters.IsEmpty());
  EXPECT_TRUE(mask_isolation_2.is_fast_rounded_corner);
  EXPECT_EQ(1.0f, mask_isolation_2.opacity);
  filter_info_clip_id = mask_isolation_2.mask_filter_info.clip_id();
  ASSERT_TRUE(filter_info_clip_id.has_value());
  EXPECT_EQ(c1_id, filter_info_clip_id.value());
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation_2.mask_filter_info.rounded_corner_bounds());
}

TEST_P(PaintArtifactCompositorTest,
       SynthesizedClipPathReEmittedForBackdropFilterSibling) {
  // Regression test for crbug.com/505751225. The same clip-path clip can be
  // emitted in different transform spaces across frames. Those emissions must
  // not reuse the same SynthesizedClip cache entry. Run Update() twice because
  // `in_use` already prevents reuse within a frame.
  auto* c1 = CreateClipPathClip(c0(), t0(), FloatRoundedRect(50, 50, 300, 200));

  auto* t1 = Create2DTranslation(t0(), 10, 20);
  CompositorFilterOperations blur_filter;
  blur_filter.AppendBlurFilter(5);
  auto* e_backdrop = CreateBackdropFilterEffect(e0(), *t1, c1, blur_filter);

  // Frame 1: emit only the backdrop-filter chunk.
  TestPaintArtifact frame1;
  frame1.Chunk(*t1, *c1, *e_backdrop)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(frame1.Build());

  ASSERT_EQ(2u, LayerCount());  // content + mask
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  const cc::Layer* frame1_content = LayerAt(0);
  const cc::Layer* frame1_mask = LayerAt(1);
  EXPECT_EQ(SynthesizedClipLayerAt(0), frame1_mask);
  int frame1_e_backdrop_id = frame1_content->effect_tree_index();
  int frame1_mask_isolation_id =
      GetPropertyTrees().effect_tree().Node(frame1_e_backdrop_id).parent_id;
  CompositorElementId frame1_mask_isolation_element_id =
      GetPropertyTrees()
          .effect_tree()
          .Node(frame1_mask_isolation_id)
          .element_id;
  EXPECT_TRUE(static_cast<bool>(frame1_mask_isolation_element_id));

  // Frame 2: emit a non-backdrop sibling under `c1` before the
  // backdrop-filter chunk.
  TestPaintArtifact frame2;
  frame2.Chunk(t0(), *c1, e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  frame2.Chunk(*t1, *c1, *e_backdrop)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(frame2.Build());

  ASSERT_EQ(4u, LayerCount());  // 2 content + 2 mask
  ASSERT_EQ(2u, SynthesizedClipLayerCount());

  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* mask0 = LayerAt(1);
  const cc::Layer* content1 = LayerAt(2);
  const cc::Layer* mask1 = LayerAt(3);

  // Clip-path masks do not use mask_filter_info, so both mask layers must
  // exist. The cache keeps insertion order rather than layer_list order.
  EXPECT_NE(nullptr, SynthesizedClipLayerAt(0));
  EXPECT_NE(nullptr, SynthesizedClipLayerAt(1));
  EXPECT_TRUE((SynthesizedClipLayerAt(0) == mask0 &&
               SynthesizedClipLayerAt(1) == mask1) ||
              (SynthesizedClipLayerAt(0) == mask1 &&
               SynthesizedClipLayerAt(1) == mask0));
  EXPECT_NE(mask0, mask1);

  int mask_isolation_0_id = content0->effect_tree_index();
  const cc::EffectNode& mask_isolation_0 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_0_id);
  EXPECT_EQ(cc::RenderSurfaceReason::kClipPath,
            mask_isolation_0.render_surface_reason);

  int e_backdrop_id = content1->effect_tree_index();
  const cc::EffectNode& cc_e_backdrop =
      GetPropertyTrees().effect_tree().Node(e_backdrop_id);
  int mask_isolation_1_id = cc_e_backdrop.parent_id;
  const cc::EffectNode& mask_isolation_1 =
      GetPropertyTrees().effect_tree().Node(mask_isolation_1_id);
  EXPECT_FALSE(mask_isolation_1.backdrop_filters.IsEmpty());

  EXPECT_NE(mask_isolation_0_id, mask_isolation_1_id);
  EXPECT_NE(mask_isolation_0.element_id, mask_isolation_1.element_id);

  // Frame 2's non-backdrop mask must not reuse frame 1's mask element id.
  EXPECT_NE(frame1_mask_isolation_element_id, mask_isolation_0.element_id);
}

TEST_P(PaintArtifactCompositorTest, SynthesizedClipMultipleNonBackdropEffects) {
  // This tests the case that multiple non-backdrop effects can share the
  // synthesized mask.
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 5);
  auto* c1 = CreateClip(c0(), t0(), rrect);
  auto* c2 = CreateClip(*c1, t0(), FloatRoundedRect(60, 60, 200, 100));

  auto* e1 = CreateOpacityEffect(e0(), t0(), c2, 0.5,
                                 {CompositingReason::kWillChangeOpacity});
  auto* e2 = CreateOpacityEffect(e0(), t0(), c1, 0.75,
                                 {CompositingReason::kWillChangeOpacity});

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *c2, *e1)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(t0(), *c1, *e2)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(t0(), c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  Update(artifact.Build());

  // Expectation in effect stack diagram:
  //  content0  content1  content2
  // [   e1   ][   e2   ]
  // [  mask_isolation  ]
  // [             e0             ]
  // Three content layers.
  ASSERT_EQ(3u, LayerCount());
  const cc::Layer* content0 = LayerAt(0);
  const cc::Layer* content1 = LayerAt(1);
  const cc::Layer* content2 = LayerAt(2);

  // One synthesized layer, which is null because it uses fast rounded corners.
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));

  int c2_id = content0->clip_tree_index();
  const cc::ClipNode& cc_c2 = GetPropertyTrees().clip_tree().Node(c2_id);
  int e1_id = content0->effect_tree_index();
  const cc::EffectNode& cc_e1 = GetPropertyTrees().effect_tree().Node(e1_id);
  int c1_id = content1->clip_tree_index();
  const cc::ClipNode& cc_c1 = GetPropertyTrees().clip_tree().Node(c1_id);
  int e2_id = content1->effect_tree_index();
  const cc::EffectNode& cc_e2 = GetPropertyTrees().effect_tree().Node(e2_id);
  int mask_isolation_id = cc_e1.parent_id;
  const cc::EffectNode& mask_isolation =
      GetPropertyTrees().effect_tree().Node(mask_isolation_id);

  EXPECT_EQ(c2_id, cc_e1.clip_id);
  EXPECT_EQ(0.5f, cc_e1.opacity);
  EXPECT_EQ(gfx::RectF(60, 60, 200, 100), cc_c2.clip);
  ASSERT_EQ(c1_id, cc_c2.parent_id);

  EXPECT_EQ(c1_id, cc_e2.clip_id);
  EXPECT_EQ(mask_isolation_id, cc_e2.parent_id);
  EXPECT_EQ(0.75f, cc_e2.opacity);
  EXPECT_EQ(gfx::RectF(50, 50, 300, 200), cc_c1.clip);
  ASSERT_EQ(c0_id, cc_c1.parent_id);

  ASSERT_EQ(e0_id, mask_isolation.parent_id);
  EXPECT_EQ(c0_id, mask_isolation.clip_id);
  EXPECT_TRUE(mask_isolation.is_fast_rounded_corner);
  EXPECT_EQ(gfx::RRectF(50, 50, 300, 200, 5),
            mask_isolation.mask_filter_info.rounded_corner_bounds());

  EXPECT_EQ(c0_id, content2->clip_tree_index());
  EXPECT_EQ(e0_id, content2->effect_tree_index());
}

TEST_P(PaintArtifactCompositorTest, WillBeRemovedFromFrame) {
  auto* effect = CreateSampleEffectNodeWithElementId();
  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *effect)
      .RectDrawing(gfx::Rect(100, 100, 200, 100), Color::kBlack);
  Update(artifact.Build());

  ASSERT_EQ(1u, LayerCount());
  WillBeRemovedFromFrame();
  // We would need a fake or mock LayerTreeHost to validate that we
  // unregister all element ids, so just check layer count for now.
  EXPECT_EQ(0u, LayerCount());
}

TEST_P(PaintArtifactCompositorTest, SolidColor) {
  TestPaintArtifact artifact;
  artifact.Chunk()
      .RectDrawing(gfx::Rect(100, 200, 300, 400), Color::kBlack)
      .IsSolidColor();
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());
  auto* layer = LayerAt(0);
  EXPECT_EQ(gfx::Vector2dF(100, 200), layer->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(300, 400), layer->bounds());
  EXPECT_TRUE(layer->draws_content());
  EXPECT_TRUE(LayerAt(0)->IsSolidColorLayerForTesting());
  EXPECT_EQ(SkColors::kBlack, layer->background_color());
}

TEST_P(PaintArtifactCompositorTest, ContentsNonOpaque) {
  TestPaintArtifact artifact;
  artifact.Chunk().RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kBlack);
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_FALSE(LayerAt(0)->contents_opaque());
}

TEST_P(PaintArtifactCompositorTest, ContentsOpaque) {
  TestPaintArtifact artifact;
  artifact.Chunk()
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(100, 100, 200, 200));
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_TRUE(LayerAt(0)->contents_opaque());
}

TEST_P(PaintArtifactCompositorTest, ContentsOpaqueNonIntegralOffset) {
  TestPaintArtifact artifact;
  auto* transform = Create2DTranslation(t0(), 1.25, 2.75);
  artifact.Chunk(*transform, c0(), e0())
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(100, 100, 200, 200));
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Vector2dF(101.25, 102.75),
            LayerAt(0)->offset_to_transform_parent());
  EXPECT_TRUE(LayerAt(0)->contents_opaque());
}

TEST_P(PaintArtifactCompositorTest, ContentsOpaqueUnitedNonOpaque) {
  TestPaintArtifact artifact;
  artifact.Chunk()
      .RectDrawing(gfx::Rect(100, 100, 210, 210), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(100, 100, 210, 210))
      .Chunk()
      .RectDrawing(gfx::Rect(200, 200, 200, 200), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(200, 200, 200, 200));
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Size(300, 300), LayerAt(0)->bounds());
  EXPECT_FALSE(LayerAt(0)->contents_opaque());
}

TEST_P(PaintArtifactCompositorTest, ContentsOpaqueUnitedClippedToOpaque) {
  // Almost the same as ContentsOpaqueUnitedNonOpaque, but with a clip which
  // removes the non-opaque part of the layer, making the layer opaque.
  auto* clip1 = CreateClip(c0(), t0(), FloatRoundedRect(175, 175, 100, 100));
  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *clip1, e0())
      .RectDrawing(gfx::Rect(100, 100, 250, 250), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(100, 100, 210, 210))
      .Chunk(t0(), *clip1, e0())
      .RectDrawing(gfx::Rect(200, 200, 300, 300), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(200, 200, 200, 200));
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Size(100, 100), LayerAt(0)->bounds());
  EXPECT_TRUE(LayerAt(0)->contents_opaque());
}

TEST_P(PaintArtifactCompositorTest, ContentsOpaqueUnitedOpaque1) {
  TestPaintArtifact artifact;
  artifact.Chunk()
      .RectDrawing(gfx::Rect(100, 100, 300, 300), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(100, 100, 300, 300))
      .Chunk()
      .RectDrawing(gfx::Rect(200, 200, 200, 200), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(200, 200, 200, 200));
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Size(300, 300), LayerAt(0)->bounds());
  EXPECT_TRUE(LayerAt(0)->contents_opaque());
}

TEST_P(PaintArtifactCompositorTest, ContentsOpaqueUnitedWithRoundedClip) {
  // Almost the same as ContentsOpaqueUnitedOpaque1, but the first layer has a
  // rounded clip.
  auto* clip1 = CreateClip(c0(), t0(),
                           FloatRoundedRect(gfx::RectF(175, 175, 100, 100), 5));
  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *clip1, e0())
      .RectDrawing(gfx::Rect(100, 100, 210, 210), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(100, 100, 210, 210))
      .Chunk(t0(), c0(), e0())
      .RectDrawing(gfx::Rect(200, 200, 100, 100), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(200, 200, 100, 100));
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Size(125, 125), LayerAt(0)->bounds());
  EXPECT_FALSE(LayerAt(0)->contents_opaque());
}

TEST_P(PaintArtifactCompositorTest, ContentsOpaqueUnitedOpaque2) {
  TestPaintArtifact artifact;
  artifact.Chunk()
      .RectDrawing(gfx::Rect(100, 100, 200, 200), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(100, 100, 200, 200))
      .Chunk()
      .RectDrawing(gfx::Rect(100, 100, 300, 300), Color::kBlack)
      .RectKnownToBeOpaque(gfx::Rect(100, 100, 300, 300));
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(gfx::Size(300, 300), LayerAt(0)->bounds());
  EXPECT_TRUE(LayerAt(0)->contents_opaque());
}

TEST_P(PaintArtifactCompositorTest, DecompositeEffectWithNoOutputClip) {
  // This test verifies effect nodes with no output clip correctly decomposites
  // if there is no compositing reasons.
  auto* clip1 = CreateClip(c0(), t0(), FloatRoundedRect(75, 75, 100, 100));
  auto* effect1 = CreateOpacityEffect(e0(), t0(), nullptr, 0.5);

  TestPaintArtifact artifact;
  artifact.Chunk().RectDrawing(gfx::Rect(50, 50, 100, 100), Color::kGray);
  artifact.Chunk(t0(), *clip1, *effect1)
      .RectDrawing(gfx::Rect(100, 100, 100, 100), Color::kGray);
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());

  const cc::Layer* layer = LayerAt(0);
  EXPECT_EQ(gfx::Vector2dF(50.f, 50.f), layer->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(125, 125), layer->bounds());
  EXPECT_EQ(1, layer->effect_tree_index());
}

TEST_P(PaintArtifactCompositorTest, CompositedEffectWithNoOutputClip) {
  // This test verifies effect nodes with no output clip but has compositing
  // reason correctly squash children chunks and assign clip node.
  auto* clip1 = CreateClip(c0(), t0(), FloatRoundedRect(75, 75, 100, 100));

  auto* effect1 =
      CreateOpacityEffect(e0(), t0(), nullptr, 0.5, CompositingReasons::All());

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *effect1)
      .RectDrawing(gfx::Rect(50, 50, 100, 100), Color::kGray);
  artifact.Chunk(t0(), *clip1, *effect1)
      .RectDrawing(gfx::Rect(100, 100, 100, 100), Color::kGray);
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());

  const cc::Layer* layer = LayerAt(0);
  EXPECT_EQ(gfx::Vector2dF(50.f, 50.f), layer->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(125, 125), layer->bounds());
  EXPECT_EQ(1, layer->clip_tree_index());
  EXPECT_EQ(2, layer->effect_tree_index());
}

TEST_P(PaintArtifactCompositorTest, LayerRasterInvalidationWithClip) {
  cc::FakeImplTaskRunnerProvider task_runner_provider_;
  cc::TestTaskGraphRunner task_graph_runner_;
  cc::FakeLayerTreeHostImpl host_impl(&task_runner_provider_,
                                      &task_graph_runner_);
  host_impl.EnsureSyncTree();

  // The layer's painting is initially not clipped.
  auto* clip = CreateClip(c0(), t0(), FloatRoundedRect(10, 20, 300, 400));
  TestPaintArtifact artifact1;
  artifact1.Chunk(t0(), *clip, e0())
      .RectDrawing(gfx::Rect(50, 50, 200, 200), Color::kBlack);
  artifact1.Client(0).Validate();
  artifact1.Client(1).Validate();
  Update(artifact1.Build());
  ASSERT_EQ(1u, LayerCount());

  auto* layer = LayerAt(0);
  EXPECT_EQ(gfx::Vector2dF(50, 50), layer->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(200, 200), layer->bounds());
  EXPECT_THAT(
      layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 200, 200), Color::kBlack)));

  // The layer's painting overflows the left, top, right edges of the clip.
  auto& artifact2 = TestPaintArtifact()
                        .Chunk(artifact1.Client(0))
                        .Properties(t0(), *clip, e0())
                        .RectDrawing(artifact1.Client(1),
                                     gfx::Rect(0, 0, 400, 200), Color::kBlack)
                        .Build();
  // Simluate commit to the compositor thread.
  // When doing a full commit, we would call
  // layer_tree_host_->ActivateCommitState() and the second argument would come
  // from layer_tree_host_->active_commit_state(); we use pending_commit_state()
  // just to keep the test code simple.
  auto layer_impl = layer->CreateLayerImpl(host_impl.sync_tree());
  {
    cc::LayerTreeImpl::DiscardableImageMapUpdater updater(
        host_impl.sync_tree());
    GetLayerTreeHost().pending_commit_state()->layer_update_rects.insert(
        std::make_pair(layer->id(), layer->update_rect()));
    layer->ResetUpdateRect();
    layer->PushPropertiesTo(layer_impl.get(),
                            *GetLayerTreeHost().pending_commit_state());
  }
  Update(artifact2);
  ASSERT_EQ(1u, LayerCount());
  ASSERT_EQ(layer, LayerAt(0));

  // Invalidate the first chunk because its transform in layer changed.
  EXPECT_EQ(gfx::Rect(0, 0, 300, 180), layer->update_rect());
  EXPECT_EQ(gfx::Vector2dF(10, 20), layer->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(300, 180), layer->bounds());
  EXPECT_THAT(
      layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 390, 180), Color::kBlack)));

  // The layer's painting overflows all edges of the clip.
  auto& artifact3 =
      TestPaintArtifact()
          .Chunk(artifact1.Client(0))
          .Properties(t0(), *clip, e0())
          .RectDrawing(artifact1.Client(1), gfx::Rect(-100, -200, 500, 800),
                       Color::kBlack)
          .Build();
  // Simluate commit to the compositor thread.
  {
    cc::LayerTreeImpl::DiscardableImageMapUpdater updater(
        host_impl.sync_tree());
    GetLayerTreeHost().pending_commit_state()->layer_update_rects.insert(
        std::make_pair(layer->id(), layer->update_rect()));
    layer->ResetUpdateRect();
    layer->PushPropertiesTo(layer_impl.get(),
                            *GetLayerTreeHost().pending_commit_state());
  }
  Update(artifact3);
  ASSERT_EQ(1u, LayerCount());
  ASSERT_EQ(layer, LayerAt(0));

  // We should not invalidate the layer because the origin didn't change
  // because of the clip.
  EXPECT_EQ(gfx::Rect(), layer->update_rect());
  EXPECT_EQ(gfx::Vector2dF(10, 20), layer->offset_to_transform_parent());
  EXPECT_EQ(gfx::Size(300, 400), layer->bounds());
  EXPECT_THAT(
      layer->GetPicture(),
      Pointee(DrawsRectangle(gfx::RectF(0, 0, 390, 580), Color::kBlack)));
}

// Test that PaintArtifactCompositor creates the correct nodes for the visual
// viewport's page scale and scroll layers to support pinch-zooming.
TEST_P(PaintArtifactCompositorTest, CreatesViewportNodes) {
  auto matrix = MakeScaleMatrix(2);
  TransformPaintPropertyNode::State transform_state{{matrix}};
  transform_state.in_subtree_of_page_scale = false;
  const CompositorElementId compositor_element_id =
      CompositorElementIdFromUniqueObjectId(1);
  transform_state.compositor_element_id = compositor_element_id;

  auto* scale_transform_node = TransformPaintPropertyNode::Create(
      TransformPaintPropertyNode::Root(), std::move(transform_state));

  TestPaintArtifact artifact;
  ViewportProperties viewport_properties;
  viewport_properties.page_scale = scale_transform_node;
  Update(artifact.Build(), viewport_properties);

  const cc::TransformTree& transform_tree = GetPropertyTrees().transform_tree();
  const cc::TransformNode* cc_transform_node =
      transform_tree.FindNodeFromElementId(compositor_element_id);
  EXPECT_TRUE(cc_transform_node);
  EXPECT_EQ(matrix, cc_transform_node->local);
  EXPECT_EQ(gfx::Point3F(), cc_transform_node->origin);
}

// Test that |cc::TransformNode::in_subtree_of_page_scale_layer| is not set on
// the page scale transform node or ancestors, and is set on descendants.
TEST_P(PaintArtifactCompositorTest, InSubtreeOfPageScale) {
  TransformPaintPropertyNode::State ancestor_transform_state;
  ancestor_transform_state.in_subtree_of_page_scale = false;
  auto* ancestor_transform = TransformPaintPropertyNode::Create(
      TransformPaintPropertyNode::Root(), std::move(ancestor_transform_state));

  TransformPaintPropertyNode::State page_scale_transform_state;
  page_scale_transform_state.in_subtree_of_page_scale = false;
  const CompositorElementId page_scale_compositor_element_id =
      CompositorElementIdFromUniqueObjectId(1);
  page_scale_transform_state.compositor_element_id =
      page_scale_compositor_element_id;
  auto* page_scale_transform = TransformPaintPropertyNode::Create(
      *ancestor_transform, std::move(page_scale_transform_state));

  TransformPaintPropertyNode::State descendant_transform_state;
  const CompositorElementId descendant_compositor_element_id =
      CompositorElementIdFromUniqueObjectId(2);
  descendant_transform_state.compositor_element_id =
      descendant_compositor_element_id;
  descendant_transform_state.in_subtree_of_page_scale = true;
  descendant_transform_state.direct_compositing_reasons = {
      CompositingReason::kWillChangeTransform};
  auto* descendant_transform = TransformPaintPropertyNode::Create(
      *page_scale_transform, std::move(descendant_transform_state));

  TestPaintArtifact artifact;
  artifact.Chunk(*descendant_transform, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 10, 10), Color::kBlack);
  ViewportProperties viewport_properties;
  viewport_properties.page_scale = page_scale_transform;
  Update(artifact.Build(), viewport_properties);

  const cc::TransformTree& transform_tree = GetPropertyTrees().transform_tree();
  const auto* cc_page_scale_transform =
      transform_tree.FindNodeFromElementId(page_scale_compositor_element_id);
  // The page scale node is not in a subtree of the page scale layer.
  EXPECT_FALSE(cc_page_scale_transform->in_subtree_of_page_scale_layer);

  // Ancestors of the page scale node are not in a page scale subtree.
  auto cc_ancestor_id = cc_page_scale_transform->parent_id;
  while (cc_ancestor_id != cc::kInvalidPropertyNodeId) {
    const auto& ancestor = transform_tree.Node(cc_ancestor_id);
    EXPECT_FALSE(ancestor.in_subtree_of_page_scale_layer);
    cc_ancestor_id = ancestor.parent_id;
  }

  // Descendants of the page scale node should be in the page scale subtree.
  const auto* cc_descendant_transform =
      transform_tree.FindNodeFromElementId(descendant_compositor_element_id);
  EXPECT_TRUE(cc_descendant_transform->in_subtree_of_page_scale_layer);
}

// Test that PaintArtifactCompositor pushes page scale to the transform tree.
TEST_P(PaintArtifactCompositorTest, ViewportPageScale) {
  // Create a page scale transform node with a page scale factor of 2.0.
  TransformPaintPropertyNode::State transform_state{{MakeScaleMatrix(2)}};
  transform_state.in_subtree_of_page_scale = false;
  transform_state.compositor_element_id =
      CompositorElementIdFromUniqueObjectId(1);
  auto* scale_transform_node = TransformPaintPropertyNode::Create(
      TransformPaintPropertyNode::Root(), std::move(transform_state));

  // Create a viewport scroll node with container size 20x10 and contents size
  // 27x32.
  ScrollPaintPropertyNode::State scroll_state;
  scroll_state.container_rect = gfx::Rect(5, 5, 20, 10);
  scroll_state.contents_rect = gfx::Rect(gfx::Size(27, 32));
  scroll_state.user_scrollable_vertical = true;
  scroll_state.max_scroll_offset_affected_by_page_scale = true;
  auto scroll_element_id = CompositorElementIdFromUniqueObjectId(
      NewUniqueObjectId(), CompositorElementIdNamespace::kScroll);
  scroll_state.compositor_element_id = scroll_element_id;

  auto* scroll = ScrollPaintPropertyNode::Create(
      ScrollPaintPropertyNode::Root(), std::move(scroll_state));
  auto* scroll_translation =
      CreateScrollTranslation(*scale_transform_node, 0, 0, *scroll);

  TestPaintArtifact artifact;
  artifact.Chunk(*scroll_translation, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 10, 10), Color::kBlack);
  ViewportProperties viewport_properties;
  viewport_properties.page_scale = scale_transform_node;
  Update(artifact.Build(), viewport_properties);

  cc::ScrollTree& scroll_tree = GetPropertyTrees().scroll_tree_mutable();
  cc::ScrollNode* cc_scroll_node =
      scroll_tree.MutableFindNodeFromElementId(scroll_element_id);
  auto max_scroll_offset = scroll_tree.MaxScrollOffset(cc_scroll_node->id);
  // The max scroll offset should be scaled by the page scale factor (see:
  // |ScrollTree::MaxScrollOffset|). This adjustment scales the contents from
  // 27x32 to 54x64 so the max scroll offset becomes (54-20)/2 x (64-10)/2.
  EXPECT_EQ(gfx::PointF(17, 27), max_scroll_offset);
}

enum {
  kNoRenderSurface = 0,
  kHasRenderSurface = 1 << 0,
};

#define EXPECT_OPACITY(effect_id, expected_opacity, expected_flags)        \
  do {                                                                     \
    const auto& effect = GetPropertyTrees().effect_tree().Node(effect_id); \
    EXPECT_EQ(expected_opacity, effect.opacity);                           \
    EXPECT_EQ(!!((expected_flags) & kHasRenderSurface),                    \
              effect.HasRenderSurface());                                  \
  } while (false)

TEST_P(PaintArtifactCompositorTest, OpacityRenderSurfaces) {
  //            e
  //         /  |  \
  //       a    b    c -- L4
  //     / \   / \    \
  //    aa ab L2 L3   ca          (L = layer)
  //    |   |          |
  //   L0  L1         L5
  auto* e = CreateOpacityEffect(e0(), 0.1f);
  auto* a = CreateOpacityEffect(*e, 0.2f);
  auto* b =
      CreateOpacityEffect(*e, 0.3f, {CompositingReason::kWillChangeOpacity});
  auto* c =
      CreateOpacityEffect(*e, 0.4f, {CompositingReason::kWillChangeOpacity});
  auto* aa =
      CreateOpacityEffect(*a, 0.5f, {CompositingReason::kWillChangeOpacity});
  auto* ab =
      CreateOpacityEffect(*a, 0.6f, {CompositingReason::kWillChangeOpacity});
  auto* ca =
      CreateOpacityEffect(*c, 0.7f, {CompositingReason::kWillChangeOpacity});
  auto* t = CreateTransform(t0(), MakeRotationMatrix(90), gfx::Point3F(),
                            {CompositingReason::k3DTransform});

  TestPaintArtifact artifact;
  gfx::Rect r(150, 150, 100, 100);
  artifact.Chunk(t0(), c0(), *aa).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), c0(), *ab).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), c0(), *b).RectDrawing(r, Color::kWhite);
  artifact.Chunk(*t, c0(), *b).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), c0(), *c).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), c0(), *ca).RectDrawing(r, Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(6u, LayerCount());

  std::array<int, 6> effect_ids;
  for (wtf_size_t i = 0; i < LayerCount(); ++i) {
    effect_ids[i] = LayerAt(i)->effect_tree_index();
  }

  // Effects of layer 0, 1, 5 each has one compositing layer, so don't have
  // render surface.
  EXPECT_OPACITY(effect_ids[0], 0.5f, kNoRenderSurface);
  EXPECT_OPACITY(effect_ids[1], 0.6f, kNoRenderSurface);
  EXPECT_OPACITY(effect_ids[5], 0.7f, kNoRenderSurface);

  // Layer 2 and 3 have the same effect state. The effect has render surface
  // because it has two compositing layers.
  EXPECT_EQ(effect_ids[2], effect_ids[3]);
  EXPECT_OPACITY(effect_ids[2], 0.3f, kHasRenderSurface);

  // Effect |a| has two indirect compositing layers, so has render surface.
  const auto& effect_tree = GetPropertyTrees().effect_tree();
  int id_a = effect_tree.Node(effect_ids[0]).parent_id;
  EXPECT_EQ(id_a, effect_tree.Node(effect_ids[1]).parent_id);
  EXPECT_OPACITY(id_a, 0.2f, kHasRenderSurface);

  // Effect |c| has one direct and one indirect compositing layers, so has
  // render surface.
  EXPECT_OPACITY(effect_ids[4], 0.4f, kHasRenderSurface);

  // |e| has render surface because it has 3 child render surfaces.
  EXPECT_OPACITY(effect_tree.Node(effect_ids[4]).parent_id, 0.1f,
                 kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest, OpacityRenderSurfacesWithFilterChildren) {
  auto* opacity = CreateOpacityEffect(e0(), 0.1f);
  CompositorFilterOperations filter;
  filter.AppendBlurFilter(5);
  auto* filter1 = CreateFilterEffect(
      *opacity, filter, {CompositingReason::kActiveFilterAnimation});
  auto* filter2 = CreateFilterEffect(
      *opacity, filter, {CompositingReason::kActiveFilterAnimation});

  gfx::Rect r(150, 150, 100, 100);
  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), *filter1)
             .RectDrawing(r, Color::kWhite)
             .Chunk(t0(), c0(), *filter2)
             .RectDrawing(r, Color::kWhite)
             .Build());
  ASSERT_EQ(2u, LayerCount());
  auto filter_id1 = LayerAt(0)->effect_tree_index();
  auto filter_id2 = LayerAt(1)->effect_tree_index();
  EXPECT_OPACITY(filter_id1, 1.f, kHasRenderSurface);
  EXPECT_OPACITY(filter_id2, 1.f, kHasRenderSurface);
  EXPECT_OPACITY(GetPropertyTrees().effect_tree().Node(filter_id1).parent_id,
                 0.1f, kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest, OpacityAnimationRenderSurfaces) {
  // The topologies of the effect tree and layer tree are the same as
  // OpacityRencerSurfaces, except that the layers all have 1.f opacity and
  // active opacity animations.
  //            e
  //         /  |  \
  //       a    b    c -- L4
  //     / \   / \    \
  //    aa ab L2 L3   ca          (L = layer)
  //    |   |          |
  //   L0  L1         L5
  auto* e = CreateAnimatingOpacityEffect(e0());
  auto* a = CreateAnimatingOpacityEffect(*e);
  auto* b = CreateAnimatingOpacityEffect(*e);
  auto* c = CreateAnimatingOpacityEffect(*e);
  auto* aa = CreateAnimatingOpacityEffect(*a);
  auto* ab = CreateAnimatingOpacityEffect(*a);
  auto* ca = CreateAnimatingOpacityEffect(*c);
  auto* t = CreateTransform(t0(), MakeRotationMatrix(90), gfx::Point3F(),
                            {CompositingReason::k3DTransform});

  TestPaintArtifact artifact;
  gfx::Rect r(150, 150, 100, 100);
  artifact.Chunk(t0(), c0(), *aa).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), c0(), *ab).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), c0(), *b).RectDrawing(r, Color::kWhite);
  artifact.Chunk(*t, c0(), *b).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), c0(), *c).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), c0(), *ca).RectDrawing(r, Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(6u, LayerCount());

  std::array<int, 6> effect_ids;
  for (wtf_size_t i = 0; i < LayerCount(); ++i) {
    effect_ids[i] = LayerAt(i)->effect_tree_index();
  }

  // Effects of layer 0, 1, 5 each has one compositing layer, so don't have
  // render surface.
  EXPECT_OPACITY(effect_ids[0], 1.f, kNoRenderSurface);
  EXPECT_OPACITY(effect_ids[1], 1.f, kNoRenderSurface);
  EXPECT_OPACITY(effect_ids[5], 1.f, kNoRenderSurface);

  // Layer 2 and 3 have the same effect state. The effect has render surface
  // because it has two compositing layers.
  EXPECT_EQ(effect_ids[2], effect_ids[3]);
  EXPECT_OPACITY(effect_ids[2], 1.f, kHasRenderSurface);

  const auto& effect_tree = GetPropertyTrees().effect_tree();
  int id_a = effect_tree.Node(effect_ids[0]).parent_id;
  EXPECT_EQ(id_a, effect_tree.Node(effect_ids[1]).parent_id);
  EXPECT_OPACITY(id_a, 1.f, kHasRenderSurface);

  // Effect |c| has one direct and one indirect compositing layers, so has
  // render surface.
  EXPECT_OPACITY(effect_ids[4], 1.f, kHasRenderSurface);
  EXPECT_OPACITY(effect_tree.Node(effect_ids[4]).parent_id, 1.f,
                 kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest, OpacityRenderSurfacesWithBackdropChildren) {
  // Opacity effect with a single compositing backdrop-filter child. Normally
  // the opacity effect would not get a render surface. However, because
  // backdrop-filter needs to only filter up to the backdrop root, it always
  // gets a render surface.
  auto* e = CreateOpacityEffect(e0(), 0.4f);
  auto* a = CreateOpacityEffect(*e, 0.5f);
  CompositorFilterOperations blur_filter;
  blur_filter.AppendBlurFilter(5);
  auto* bd = CreateBackdropFilterEffect(*a, blur_filter);

  TestPaintArtifact artifact;
  gfx::Rect r(150, 150, 100, 100);
  artifact.Chunk(t0(), c0(), *a).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), c0(), *bd).RectDrawing(r, Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());

  EXPECT_OPACITY(LayerAt(0)->effect_tree_index(), 0.5, kHasRenderSurface);
  EXPECT_OPACITY(LayerAt(1)->effect_tree_index(), 1.0, kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest,
       DirectTransformAnimationCausesRenderSurfaceFor2dAxisMisalignedClip) {
  // When a clip is affected by an animated transform, we should get a render
  // surface for the effect node.
  auto* t1 = CreateAnimatingTransform(t0());
  auto* e1 = CreateOpacityEffect(e0(), *t1, nullptr, 1.f);
  auto* c1 = CreateClip(c0(), t0(), FloatRoundedRect(50, 50, 50, 50));
  TestPaintArtifact artifact;
  gfx::Rect r(150, 150, 100, 100);
  artifact.Chunk(t0(), c0(), e0()).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), *c1, *e1).RectDrawing(r, Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());

  const auto& effect =
      GetPropertyTrees().effect_tree().Node(LayerAt(1)->effect_tree_index());
  EXPECT_TRUE(effect.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest,
       IndirectTransformAnimationCausesRenderSurfaceFor2dAxisMisalignedClip) {
  // When a clip is affected by an animated transform, we should get a render
  // surface for the effect node.
  auto* t1 = CreateAnimatingTransform(t0());
  auto* t2 = Create2DTranslation(*t1, 10, 20);
  auto* e1 = CreateOpacityEffect(e0(), *t2, nullptr, 1.f);
  auto* c1 = CreateClip(c0(), t0(), FloatRoundedRect(50, 50, 50, 50));
  TestPaintArtifact artifact;
  gfx::Rect r(150, 150, 100, 100);
  artifact.Chunk(t0(), c0(), e0()).RectDrawing(r, Color::kWhite);
  artifact.Chunk(t0(), *c1, *e1).RectDrawing(r, Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());

  const auto& effect =
      GetPropertyTrees().effect_tree().Node(LayerAt(1)->effect_tree_index());
  EXPECT_TRUE(effect.HasRenderSurface());
}

TEST_P(PaintArtifactCompositorTest, OpacityIndirectlyAffectingTwoLayers) {
  auto* opacity = CreateOpacityEffect(e0(), 0.5f);
  auto* child_composited_transform =
      CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                      {CompositingReason::k3DTransform});
  auto* grandchild_composited_transform =
      CreateTransform(*child_composited_transform, gfx::Transform(),
                      gfx::Point3F(), {CompositingReason::k3DTransform});
  auto* child_effect = CreateOpacityEffect(*opacity, 1.f);
  auto* grandchild_effect = CreateOpacityEffect(*child_effect, 1.f);

  TestPaintArtifact artifact;
  artifact.Chunk(*child_composited_transform, c0(), *child_effect)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  artifact.Chunk(*grandchild_composited_transform, c0(), *grandchild_effect)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kGray);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());

  const auto& effect_tree = GetPropertyTrees().effect_tree();
  int layer0_effect_id = LayerAt(0)->effect_tree_index();
  EXPECT_OPACITY(layer0_effect_id, 1.f, kNoRenderSurface);
  int layer1_effect_id = LayerAt(1)->effect_tree_index();
  EXPECT_OPACITY(layer1_effect_id, 1.f, kNoRenderSurface);
  // |opacity| affects both layer0 and layer1 which don't have render surfaces,
  // so it should have a render surface.
  int opacity_id = effect_tree.Node(layer0_effect_id).parent_id;
  EXPECT_OPACITY(opacity_id, 0.5f, kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest, WillChangeOpacityRenderSurfaceWithLayer) {
  auto* opacity =
      CreateOpacityEffect(e0(), 1.f, {CompositingReason::kWillChangeOpacity});
  auto* child_composited_transform =
      CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                      {CompositingReason::k3DTransform});
  auto* child_effect = CreateOpacityEffect(*opacity, 1.f);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *opacity)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(*child_composited_transform, c0(), *child_effect)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());

  int layer0_effect_id = LayerAt(0)->effect_tree_index();
  EXPECT_OPACITY(layer0_effect_id, 1.f, kNoRenderSurface);
  int layer1_effect_id = LayerAt(1)->effect_tree_index();
  // TODO(crbug.com/1285498): Optimize for will-change: opacity.
  // EXPECT_OPACITY(layer1_effect_id, 1.f, kHasRenderSurface);
  EXPECT_OPACITY(layer1_effect_id, 1.f, kNoRenderSurface);
}

TEST_P(PaintArtifactCompositorTest,
       WillChangeOpacityRenderSurfaceWithoutLayer) {
  auto* opacity =
      CreateOpacityEffect(e0(), 1.f, {CompositingReason::kWillChangeOpacity});
  auto* child_composited_transform =
      CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                      {CompositingReason::k3DTransform});
  auto* grandchild_composited_transform =
      CreateTransform(*child_composited_transform, gfx::Transform(),
                      gfx::Point3F(), {CompositingReason::k3DTransform});
  auto* child_effect = CreateOpacityEffect(*opacity, 1.f);
  auto* grandchild_effect = CreateOpacityEffect(*child_effect, 1.f);

  TestPaintArtifact artifact;
  artifact.Chunk(*child_composited_transform, c0(), *child_effect)
      .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack);
  artifact.Chunk(*grandchild_composited_transform, c0(), *grandchild_effect)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());

  const auto& effect_tree = GetPropertyTrees().effect_tree();
  int layer0_effect_id = LayerAt(0)->effect_tree_index();
  EXPECT_OPACITY(layer0_effect_id, 1.f, kNoRenderSurface);
  int layer1_effect_id = LayerAt(1)->effect_tree_index();
  EXPECT_OPACITY(layer1_effect_id, 1.f, kNoRenderSurface);
  int opacity_id = effect_tree.Node(layer0_effect_id).parent_id;
  // TODO(crbug.com/1285498): Optimize for will-change: opacity.
  // |opacity| affects both layer0 and layer1 which don't have render surfaces,
  // so it should have a render surface if we have the optimization for
  // will-change:opacity.
  // EXPECT_OPACITY(opacity_id, 1.f, kHasRenderSurface);
  EXPECT_OPACITY(opacity_id, 1.f, kNoRenderSurface);
}

TEST_P(PaintArtifactCompositorTest,
       OpacityIndirectlyAffectingTwoLayersWithOpacityAnimations) {
  auto* opacity = CreateAnimatingOpacityEffect(e0());
  auto* child_composited_effect = CreateAnimatingOpacityEffect(*opacity);
  auto* grandchild_composited_effect =
      CreateAnimatingOpacityEffect(*child_composited_effect);

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *child_composited_effect)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite);
  artifact.Chunk(t0(), c0(), *grandchild_composited_effect)
      .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kGray);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());

  const auto& effect_tree = GetPropertyTrees().effect_tree();
  // layer0's opacity animation needs a render surface because it affects
  // both layer0 and layer1.
  int layer0_effect_id = LayerAt(0)->effect_tree_index();
  EXPECT_OPACITY(layer0_effect_id, 1.f, kHasRenderSurface);
  // layer1's opacity animation doesn't need a render surface because it
  // affects layer1 only.
  int layer1_effect_id = LayerAt(1)->effect_tree_index();
  EXPECT_OPACITY(layer1_effect_id, 1.f, kNoRenderSurface);
  // Though |opacity| affects both layer0 and layer1, layer0's effect has
  // render surface, so |opacity| doesn't need a render surface.
  int opacity_id = effect_tree.Node(layer0_effect_id).parent_id;
  EXPECT_OPACITY(opacity_id, 1.f, kNoRenderSurface);
}

TEST_P(PaintArtifactCompositorTest, FilterCreatesRenderSurface) {
  CompositorFilterOperations filter;
  filter.AppendBlurFilter(5);
  auto* e1 = CreateFilterEffect(e0(), filter,
                                {CompositingReason::kActiveFilterAnimation});
  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), *e1)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite)
             .Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_OPACITY(LayerAt(0)->effect_tree_index(), 1.f, kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest, WillChangeFilterCreatesRenderSurface) {
  auto* e1 = CreateFilterEffect(e0(), CompositorFilterOperations(),
                                {CompositingReason::kWillChangeFilter});
  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), *e1)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite)
             .Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_OPACITY(LayerAt(0)->effect_tree_index(), 1.f, kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest, FilterAnimationCreatesRenderSurface) {
  auto* e1 = CreateAnimatingFilterEffect(e0());
  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), *e1)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite)
             .Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_OPACITY(LayerAt(0)->effect_tree_index(), 1.f, kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest, BackdropFilterCreatesRenderSurface) {
  CompositorFilterOperations filter;
  filter.AppendBlurFilter(5);
  auto* e1 = CreateBackdropFilterEffect(e0(), filter);
  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), *e1)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite)
             .Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_OPACITY(LayerAt(0)->effect_tree_index(), 1.f, kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest,
       WillChangeBackdropFilterCreatesRenderSurface) {
  auto* e1 = CreateBackdropFilterEffect(
      e0(), CompositorFilterOperations(),
      {CompositingReason::kWillChangeBackdropFilter});
  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), *e1)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite)
             .Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_OPACITY(LayerAt(0)->effect_tree_index(), 1.f, kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest,
       BackdropFilterAnimationCreatesRenderSurface) {
  auto* e1 = CreateAnimatingBackdropFilterEffect(e0());
  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), *e1)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite)
             .Build());
  ASSERT_EQ(1u, LayerCount());
  EXPECT_OPACITY(LayerAt(0)->effect_tree_index(), 1.f, kHasRenderSurface);
}

TEST_P(PaintArtifactCompositorTest, Non2dAxisAlignedClip) {
  auto* rotate = CreateTransform(t0(), MakeRotationMatrix(45));
  auto* clip = CreateClip(c0(), *rotate, FloatRoundedRect(50, 50, 50, 50));
  auto* opacity = CreateOpacityEffect(
      e0(), 0.5f, {CompositingReason::kActiveOpacityAnimation});

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *clip, *opacity)
      .RectDrawing(gfx::Rect(50, 50, 50, 50), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(1u, LayerCount());

  // We should create a synthetic effect node for the non-2d-axis-aligned clip.
  int clip_id = LayerAt(0)->clip_tree_index();
  const auto& cc_clip = GetPropertyTrees().clip_tree().Node(clip_id);
  int effect_id = LayerAt(0)->effect_tree_index();
  const auto& cc_effect = GetPropertyTrees().effect_tree().Node(effect_id);
  EXPECT_OPACITY(effect_id, 1.f, kHasRenderSurface);
  EXPECT_OPACITY(cc_effect.parent_id, 0.5f, kNoRenderSurface);
  EXPECT_EQ(cc_effect.clip_id, cc_clip.parent_id);
}

TEST_P(PaintArtifactCompositorTest, Non2dAxisAlignedRoundedRectClip) {
  auto* rotate = CreateTransform(t0(), MakeRotationMatrix(45));
  FloatRoundedRect rounded_clip(gfx::RectF(50, 50, 50, 50), 5);
  auto* clip = CreateClip(c0(), *rotate, rounded_clip);
  auto* opacity = CreateOpacityEffect(
      e0(), 0.5f, {CompositingReason::kActiveOpacityAnimation});

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), *clip, *opacity)
      .RectDrawing(gfx::Rect(50, 50, 50, 50), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(2u, LayerCount());

  // We should create a synthetic effect node for the non-2d-axis-aligned clip.
  auto* masked_layer = LayerAt(0);
  EXPECT_TRUE(masked_layer->draws_content());
  int clip_id = masked_layer->clip_tree_index();
  const auto& cc_clip = GetPropertyTrees().clip_tree().Node(clip_id);
  int effect_id = masked_layer->effect_tree_index();
  const auto& cc_effect = GetPropertyTrees().effect_tree().Node(effect_id);
  EXPECT_OPACITY(effect_id, 1.f, kHasRenderSurface);
  EXPECT_OPACITY(cc_effect.parent_id, 0.5f, kNoRenderSurface);
  // cc_clip should be applied in the clip mask layer.
  EXPECT_EQ(cc_effect.clip_id, cc_clip.parent_id);

  // The mask layer is needed because the masked layer draws content.
  auto* mask_layer = LayerAt(1);
  const auto& cc_mask =
      GetPropertyTrees().effect_tree().Node(mask_layer->effect_tree_index());
  EXPECT_EQ(SkBlendMode::kDstIn, cc_mask.blend_mode);
}

TEST_P(PaintArtifactCompositorTest,
       Non2dAxisAlignedClipUnderLaterRenderSurface) {
  auto* rotate1 = CreateTransform(t0(), MakeRotationMatrix(45), gfx::Point3F(),
                                  {CompositingReason::k3DTransform});
  auto* rotate2 =
      CreateTransform(*rotate1, MakeRotationMatrix(-45), gfx::Point3F(),
                      {CompositingReason::k3DTransform});
  auto* clip = CreateClip(c0(), *rotate2, FloatRoundedRect(50, 50, 50, 50));
  auto* opacity =
      CreateOpacityEffect(e0(), *rotate1, &c0(), 0.5f,
                          {CompositingReason::kActiveOpacityAnimation});

  // This assert ensures the test actually tests the situation. If it fails
  // due to floating-point errors, we should choose other transformation values
  // to make it succeed.
  ASSERT_TRUE(GeometryMapper::SourceToDestinationProjection(t0(), *rotate2)
                  .Preserves2dAxisAlignment());

  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), *opacity)
      .RectDrawing(gfx::Rect(50, 50, 50, 50), Color::kWhite);
  artifact.Chunk(*rotate1, c0(), *opacity)
      .RectDrawing(gfx::Rect(50, 50, 50, 50), Color::kWhite);
  artifact.Chunk(*rotate2, *clip, *opacity)
      .RectDrawing(gfx::Rect(50, 50, 50, 50), Color::kWhite);
  Update(artifact.Build());
  ASSERT_EQ(3u, LayerCount());

  // We should create a synthetic effect node for the non-2d-axis-aligned clip,
  // though the accumulated transform to the known render surface was identity
  // when the cc clip node was created.
  int clip_id = LayerAt(2)->clip_tree_index();
  const auto& cc_clip = GetPropertyTrees().clip_tree().Node(clip_id);
  int effect_id = LayerAt(2)->effect_tree_index();
  const auto& cc_effect = GetPropertyTrees().effect_tree().Node(effect_id);
  EXPECT_OPACITY(effect_id, 1.f, kHasRenderSurface);
  EXPECT_OPACITY(cc_effect.parent_id, 0.5f, kHasRenderSurface);
  EXPECT_EQ(cc_effect.clip_id, cc_clip.parent_id);
}

static TransformPaintPropertyNode::State Transform3dState(
    const gfx::Transform& transform) {
  TransformPaintPropertyNode::State state{{transform}};
  state.direct_compositing_reasons = {CompositingReason::k3DTransform};
  return state;
}

TEST_P(PaintArtifactCompositorTest, TransformChange) {
  auto* t1 = Create2DTranslation(t0(), 10, 20);
  auto* t2 = TransformPaintPropertyNode::Create(
      *t1, Transform3dState(MakeRotationMatrix(45)));
  FakeDisplayItemClient& client =
      *MakeGarbageCollected<FakeDisplayItemClient>();
  client.Validate();
  Update(TestPaintArtifact()
             .Chunk(1)
             .Properties(*t2, c0(), e0())
             .RectDrawing(client, gfx::Rect(100, 100, 200, 100), Color::kBlack)
             .Build());
  ASSERT_EQ(1u, LayerCount());
  auto* layer = static_cast<cc::PictureLayer*>(LayerAt(0));
  auto display_item_list = layer->client()->PaintContentsToDisplayList();

  // Change t1 but not t2.
  layer->ClearSubtreePropertyChangedForTesting();
  t1->Update(
      t0(), TransformPaintPropertyNode::State{{MakeTranslationMatrix(20, 30)}});
  EXPECT_EQ(PaintPropertyChangeType::kChangedOnlySimpleValues,
            t1->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, t2->NodeChanged());
  Update(TestPaintArtifact()
             .Chunk(1)
             .Properties(*t2, c0(), e0())
             .RectDrawing(client, gfx::Rect(100, 100, 200, 100), Color::kBlack)
             .Build());

  ASSERT_EQ(1u, LayerCount());
  ASSERT_EQ(layer, LayerAt(0));
  EXPECT_EQ(display_item_list.get(),
            layer->client()->PaintContentsToDisplayList().get());
  EXPECT_TRUE(layer->subtree_property_changed());
  // This is set by cc when propagating ancestor change flag to descendants.
  EXPECT_TRUE(GetTransformNode(layer).transform_changed());
  // This is set by PropertyTreeManager.
  EXPECT_TRUE(GetPropertyTrees()
                  .transform_tree()
                  .Node(GetTransformNode(layer).parent_id)
                  .transform_changed());

  // Change t2 but not t1.
  layer->ClearSubtreePropertyChangedForTesting();
  t2->Update(*t1, Transform3dState(MakeRotationMatrix(135)));
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, t1->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kChangedOnlySimpleValues,
            t2->NodeChanged());
  Update(TestPaintArtifact()
             .Chunk(1)
             .Properties(*t2, c0(), e0())
             .RectDrawing(client, gfx::Rect(100, 100, 200, 100), Color::kBlack)
             .Build());

  ASSERT_EQ(1u, LayerCount());
  ASSERT_EQ(layer, LayerAt(0));
  EXPECT_EQ(display_item_list.get(),
            layer->client()->PaintContentsToDisplayList().get());
  EXPECT_TRUE(layer->subtree_property_changed());
  EXPECT_TRUE(GetTransformNode(layer).transform_changed());
  EXPECT_FALSE(GetPropertyTrees()
                   .transform_tree()
                   .Node(GetTransformNode(layer).parent_id)
                   .transform_changed());

  // Change t2 to be 2d translation which will be decomposited.
  layer->ClearSubtreePropertyChangedForTesting();
  t2->Update(*t1, Transform3dState(MakeTranslationMatrix(20, 30)));
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, t1->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kChangedOnlyValues, t2->NodeChanged());
  Update(TestPaintArtifact()
             .Chunk(1)
             .Properties(*t2, c0(), e0())
             .RectDrawing(client, gfx::Rect(100, 100, 200, 100), Color::kBlack)
             .Build());

  ASSERT_EQ(1u, LayerCount());
  ASSERT_EQ(layer, LayerAt(0));
  EXPECT_EQ(display_item_list.get(),
            layer->client()->PaintContentsToDisplayList().get());
  // The new transform is decomposited, so there is no transform_changed, but
  // we set subtree_property_changed because offset_from_transform_parent
  // (calculated from the decomposited transforms) changed.
  EXPECT_TRUE(layer->subtree_property_changed());
  EXPECT_FALSE(GetTransformNode(layer).transform_changed());

  // Change no transform nodes, but invalidate client.
  layer->ClearSubtreePropertyChangedForTesting();
  client.Invalidate(PaintInvalidationReason::kBackground);
  Update(TestPaintArtifact()
             .Chunk(1)
             .Properties(*t2, c0(), e0())
             .RectDrawing(client, gfx::Rect(100, 100, 200, 100), Color::kWhite)
             .Build());

  ASSERT_EQ(1u, LayerCount());
  ASSERT_EQ(layer, LayerAt(0));
  EXPECT_NE(display_item_list.get(),
            layer->client()->PaintContentsToDisplayList().get());
}

TEST_P(PaintArtifactCompositorTest, EffectChange) {
  auto* e1 = CreateOpacityEffect(e0(), t0(), nullptr, 0.5f);
  auto* e2 = CreateOpacityEffect(*e1, t0(), nullptr, 0.6f,
                                 {CompositingReason::kWillChangeOpacity});

  Update(TestPaintArtifact()
             .Chunk(1)
             .Properties(t0(), c0(), *e2)
             .RectDrawing(gfx::Rect(100, 100, 200, 100), Color::kBlack)
             .Build());
  ASSERT_EQ(1u, LayerCount());
  cc::Layer* layer = LayerAt(0);

  // Change e1 but not e2.
  layer->ClearSubtreePropertyChangedForTesting();
  EffectPaintPropertyNode::State e1_state{&t0()};
  e1_state.opacity = 0.8f;
  e1_state.compositor_element_id = e1->GetCompositorElementId();
  e1->Update(e0(), std::move(e1_state));
  EXPECT_EQ(PaintPropertyChangeType::kChangedOnlySimpleValues,
            e1->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, e2->NodeChanged());
  Update(TestPaintArtifact()
             .Chunk(1)
             .Properties(t0(), c0(), *e2)
             .RectDrawing(gfx::Rect(100, 100, 200, 100), Color::kBlack)
             .Build());

  ASSERT_EQ(1u, LayerCount());
  ASSERT_EQ(layer, LayerAt(0));
  // TODO(wangxianzhu): Probably avoid setting this flag on Effect change.
  EXPECT_TRUE(layer->subtree_property_changed());
  // This is set by cc when propagating ancestor change flag to descendants.
  EXPECT_TRUE(GetEffectNode(layer).effect_changed());
  // This is set by PropertyTreeManager.
  EXPECT_TRUE(GetPropertyTrees()
                  .effect_tree()
                  .Node(GetEffectNode(layer).parent_id)
                  .effect_changed());

  // Change e2 but not e1.
  layer->ClearSubtreePropertyChangedForTesting();
  EffectPaintPropertyNode::State e2_state{&t0()};
  e2_state.opacity = 0.9f;
  e2_state.direct_compositing_reasons = {CompositingReason::kWillChangeOpacity};
  e2_state.compositor_element_id = e2->GetCompositorElementId();
  e2->Update(*e1, std::move(e2_state));
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, e1->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kChangedOnlySimpleValues,
            e2->NodeChanged());
  Update(TestPaintArtifact()
             .Chunk(1)
             .Properties(t0(), c0(), *e2)
             .RectDrawing(gfx::Rect(100, 100, 200, 100), Color::kBlack)
             .Build());

  ASSERT_EQ(1u, LayerCount());
  ASSERT_EQ(layer, LayerAt(0));
  // TODO(wangxianzhu): Probably avoid setting this flag on Effect change.
  EXPECT_TRUE(layer->subtree_property_changed());
  EXPECT_TRUE(GetEffectNode(layer).effect_changed());
  EXPECT_FALSE(GetPropertyTrees()
                   .effect_tree()
                   .Node(GetEffectNode(layer).parent_id)
                   .effect_changed());
}

TEST_P(PaintArtifactCompositorTest, DirectlySetScrollOffset) {
  auto scroll_state = ScrollState1();
  auto& scroll = *scroll_state.Transform().ScrollNode();
  auto scroll_element_id = scroll.GetCompositorElementId();

  Update(TestPaintArtifact().ScrollChunks(scroll_state).Build());

  const auto& scroll_tree = GetPropertyTrees().scroll_tree();
  const auto* scroll_layer = ScrollHitTestLayerAt(0);
  const auto* scroll_node =
      scroll_tree.FindNodeFromElementId(scroll_element_id);
  const auto& transform_tree = GetPropertyTrees().transform_tree();
  const auto& transform_node = transform_tree.Node(scroll_node->transform_id);
  EXPECT_EQ(scroll_element_id, scroll_node->element_id);
  EXPECT_EQ(scroll_element_id, scroll_layer->element_id());
  EXPECT_EQ(scroll_node->id, scroll_layer->scroll_tree_index());
  EXPECT_EQ(gfx::PointF(-7, -9),
            scroll_tree.current_scroll_offset(scroll_element_id));
  EXPECT_EQ(gfx::PointF(-7, -9), transform_node.scroll_offset());

  auto& host = GetLayerTreeHost();
  host.CompositeForTest(base::TimeTicks::Now(), true, base::OnceClosure());
  ASSERT_FALSE(
      const_cast<const cc::LayerTreeHost&>(host)
          .pending_commit_state()
          ->layer_ids_that_should_push_properties.contains(scroll_layer->id()));
  ASSERT_FALSE(host.CommitRequested());
  ASSERT_FALSE(transform_tree.needs_update());

  ASSERT_TRUE(GetPaintArtifactCompositor().DirectlySetScrollOffset(
      scroll_element_id, gfx::PointF(-10, -20)));
  EXPECT_TRUE(
      const_cast<const cc::LayerTreeHost&>(host)
          .pending_commit_state()
          ->layer_ids_that_should_push_properties.contains(scroll_layer->id()));
  EXPECT_TRUE(host.CommitRequested());
  EXPECT_EQ(gfx::PointF(-10, -20),
            scroll_tree.current_scroll_offset(scroll_element_id));
  // DirectlySetScrollOffset doesn't update transform node.
  EXPECT_EQ(gfx::PointF(-7, -9), transform_node.scroll_offset());
  EXPECT_FALSE(transform_tree.needs_update());
}

TEST_P(PaintArtifactCompositorTest, NoCommitRequestForUnchangedScroll) {
  auto& host = GetLayerTreeHost();
  auto scroll_state = ScrollState1();
  auto& scroll_node = *scroll_state.Transform().ScrollNode();
  EXPECT_EQ(PaintPropertyChangeType::kNodeAddedOrRemoved,
            scroll_node.NodeChanged());

  auto* client = MakeGarbageCollected<FakeDisplayItemClient>("client");
  Update(TestPaintArtifact().ScrollHitTestChunk(*client, scroll_state).Build());
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, scroll_node.NodeChanged());
  EXPECT_TRUE(host.CommitRequested());

  host.CompositeForTest(base::TimeTicks::Now(), true, base::OnceClosure());
  EXPECT_FALSE(host.CommitRequested());

  // Update with a paint artifact with the same content.
  Update(TestPaintArtifact().ScrollHitTestChunk(*client, scroll_state).Build());
  // This update should not SetNeedsCommit().
  EXPECT_FALSE(host.CommitRequested());
}

TEST_P(PaintArtifactCompositorTest,
       CommitRequestForChangedNonCompositedScroll) {
  auto& host = GetLayerTreeHost();
  auto scroll_state = ScrollState1(PropertyTreeState::Root(), {}, {});
  auto& scroll_node = const_cast<ScrollPaintPropertyNode&>(
      *scroll_state.Transform().ScrollNode());
  StackTransformPaintPropertyNodeVector scroll_translation_nodes = {
      &scroll_state.Transform()};
  EXPECT_EQ(PaintPropertyChangeType::kNodeAddedOrRemoved,
            scroll_node.NodeChanged());

  auto* hit_test_client =
      MakeGarbageCollected<FakeDisplayItemClient>("hit_test");
  auto* contents_client =
      MakeGarbageCollected<FakeDisplayItemClient>("contents");
  auto build_artifact = [&]() -> const PaintArtifact& {
    return TestPaintArtifact()
        .ScrollHitTestChunk(*hit_test_client, scroll_state)
        .ScrollingContentsChunk(*contents_client, scroll_state)
        .Build();
  };

  Update(build_artifact(), ViewportProperties(), scroll_translation_nodes);
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, scroll_node.NodeChanged());
  EXPECT_TRUE(host.CommitRequested());

  host.CompositeForTest(base::TimeTicks::Now(), true, base::OnceClosure());
  EXPECT_FALSE(host.CommitRequested());

  // Updating with an unchanged non-composited scroll node should not request a
  // commit.
  Update(build_artifact(), ViewportProperties(), scroll_translation_nodes);
  EXPECT_FALSE(host.CommitRequested());

  // Updating snap_container_data on a non-composited scroll node should clear
  // its changed flag and request a commit.
  ScrollPaintPropertyNode::State new_state;
  new_state.container_rect = scroll_node.ContainerRect();
  new_state.contents_rect = scroll_node.ContentsRect();
  new_state.overflow_clip_node = scroll_node.OverflowClipNode();
  new_state.compositor_element_id = scroll_node.GetCompositorElementId();
  new_state.user_scrollable_horizontal = scroll_node.UserScrollableHorizontal();
  new_state.user_scrollable_vertical = scroll_node.UserScrollableVertical();
  cc::SnapContainerData snap_data;
  snap_data.SetTargetSnapAreaElementIds(cc::TargetSnapAreaElementIds(
      CompositorElementId(10), CompositorElementId(20)));
  new_state.snap_container_data = snap_data;
  scroll_node.Update(*scroll_node.Parent(), std::move(new_state));
  EXPECT_EQ(PaintPropertyChangeType::kChangedOnlyValues,
            scroll_node.NodeChanged());

  Update(build_artifact(), ViewportProperties(), scroll_translation_nodes);
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, scroll_node.NodeChanged());
  EXPECT_TRUE(host.CommitRequested());
}

TEST_P(PaintArtifactCompositorTest, AddIndirectlyCompositedScrollNodes) {
  auto scroll_state = ScrollState1(PropertyTreeState::Root(), {}, {});
  StackTransformPaintPropertyNodeVector scroll_translation_nodes = {
      &scroll_state.Transform()};

  Update(TestPaintArtifact()
             // Opaque contents make the scroll composited.
             .ScrollChunks(scroll_state, /*contents_opaque=*/true)
             .Build(),
         ViewportProperties(), scroll_translation_nodes);

  const auto& scroll_tree = GetPropertyTrees().scroll_tree();
  auto* scroll_node = scroll_tree.FindNodeFromElementId(
      scroll_state.Transform().ScrollNode()->GetCompositorElementId());
  ASSERT_TRUE(scroll_node);
  EXPECT_TRUE(scroll_node->is_composited);
  EXPECT_TRUE(scroll_node->main_thread_repaint_reasons.empty());
  EXPECT_TRUE(scroll_tree.CanRealizeScrollsOnActiveTree(*scroll_node));
  EXPECT_FALSE(scroll_tree.CanRealizeScrollsOnPendingTree(*scroll_node));
  EXPECT_FALSE(scroll_tree.ShouldRealizeScrollsOnMain(*scroll_node));
}

TEST_P(PaintArtifactCompositorTest, AddNonCompositedScrollNodes) {
  auto scroll_state = ScrollState1(PropertyTreeState::Root(), {}, {});
  StackTransformPaintPropertyNodeVector scroll_translation_nodes = {
      &scroll_state.Transform()};

  Update(TestPaintArtifact().ScrollChunks(scroll_state).Build(),
         ViewportProperties(), scroll_translation_nodes);

  const auto& scroll_tree = GetPropertyTrees().scroll_tree();
  auto* scroll_node = scroll_tree.FindNodeFromElementId(
      scroll_state.Transform().ScrollNode()->GetCompositorElementId());
  ASSERT_TRUE(scroll_node);
  EXPECT_FALSE(scroll_node->is_composited);
  EXPECT_FALSE(scroll_tree.CanRealizeScrollsOnActiveTree(*scroll_node));
  if (RuntimeEnabledFeatures::RasterInducingScrollEnabled()) {
    EXPECT_TRUE(scroll_node->main_thread_repaint_reasons.empty());
    EXPECT_TRUE(scroll_tree.CanRealizeScrollsOnPendingTree(*scroll_node));
    EXPECT_FALSE(scroll_tree.ShouldRealizeScrollsOnMain(*scroll_node));
  } else {
    EXPECT_EQ(
        cc::MainThreadRepaintReasons{
            cc::MainThreadRepaintReason::kNotOpaqueForTextAndLCDText},
        scroll_node->main_thread_repaint_reasons);
    EXPECT_FALSE(scroll_tree.CanRealizeScrollsOnPendingTree(*scroll_node));
    EXPECT_TRUE(scroll_tree.ShouldRealizeScrollsOnMain(*scroll_node));
  }
}

TEST_P(PaintArtifactCompositorTest, AddNonCompositedMainThreadScrollNodes) {
  auto scroll_state = ScrollState1(
      PropertyTreeState::Root(), {},
      {cc::MainThreadRepaintReason::kHasBackgroundAttachmentFixedObjects});
  StackTransformPaintPropertyNodeVector scroll_translation_nodes = {
      &scroll_state.Transform()};

  Update(TestPaintArtifact().ScrollChunks(scroll_state).Build(),
         ViewportProperties(), scroll_translation_nodes);

  const auto& scroll_tree = GetPropertyTrees().scroll_tree();
  auto* scroll_node = scroll_tree.FindNodeFromElementId(
      scroll_state.Transform().ScrollNode()->GetCompositorElementId());
  ASSERT_TRUE(scroll_node);
  EXPECT_FALSE(scroll_node->is_composited);
  if (RuntimeEnabledFeatures::RasterInducingScrollEnabled()) {
    EXPECT_EQ(
        cc::MainThreadRepaintReasons{
            cc::MainThreadRepaintReason::kHasBackgroundAttachmentFixedObjects},
        scroll_node->main_thread_repaint_reasons);
  } else {
    EXPECT_EQ(
        (cc::MainThreadRepaintReasons{
            cc::MainThreadRepaintReason::kNotOpaqueForTextAndLCDText,
            cc::MainThreadRepaintReason::kHasBackgroundAttachmentFixedObjects}),
        scroll_node->main_thread_repaint_reasons);
  }
  EXPECT_FALSE(scroll_tree.CanRealizeScrollsOnActiveTree(*scroll_node));
  EXPECT_FALSE(scroll_tree.CanRealizeScrollsOnPendingTree(*scroll_node));
  EXPECT_TRUE(scroll_tree.ShouldRealizeScrollsOnMain(*scroll_node));
}

TEST_P(PaintArtifactCompositorTest,
       AddIndirectlyCompositedMainThreadScrollNodes) {
  auto scroll_state = ScrollState1(
      PropertyTreeState::Root(), {},
      {cc::MainThreadRepaintReason::kHasBackgroundAttachmentFixedObjects});
  StackTransformPaintPropertyNodeVector scroll_translation_nodes = {
      &scroll_state.Transform()};

  Update(TestPaintArtifact()
             // Opaque contents make the scroll composited.
             .ScrollChunks(scroll_state, /*contents_opaque=*/true)
             .Build(),
         ViewportProperties(), scroll_translation_nodes);

  const auto& scroll_tree = GetPropertyTrees().scroll_tree();
  auto* scroll_node = scroll_tree.FindNodeFromElementId(
      scroll_state.Transform().ScrollNode()->GetCompositorElementId());
  ASSERT_TRUE(scroll_node);
  // THe scroll node should realize on main thread despite is_composited.
  EXPECT_TRUE(scroll_node->is_composited);
  EXPECT_EQ(
      cc::MainThreadRepaintReasons{
          cc::MainThreadRepaintReason::kHasBackgroundAttachmentFixedObjects},
      scroll_node->main_thread_repaint_reasons);
  EXPECT_FALSE(scroll_tree.CanRealizeScrollsOnActiveTree(*scroll_node));
  EXPECT_FALSE(scroll_tree.CanRealizeScrollsOnPendingTree(*scroll_node));
  EXPECT_TRUE(scroll_tree.ShouldRealizeScrollsOnMain(*scroll_node));
}

TEST_P(PaintArtifactCompositorTest, AddUnpaintedNonCompositedScrollNodes) {
  const cc::MainThreadRepaintReasons main_thread_repaint_reasons = {
      cc::MainThreadRepaintReason::kNotOpaqueForTextAndLCDText};
  auto scroll_state =
      ScrollState1(PropertyTreeState::Root(), {}, main_thread_repaint_reasons);
  StackTransformPaintPropertyNodeVector scroll_translation_nodes = {
      &scroll_state.Transform()};

  Update(TestPaintArtifact().Build(), ViewportProperties(),
         scroll_translation_nodes);

  const auto& scroll_tree = GetPropertyTrees().scroll_tree();
  auto* scroll_node = scroll_tree.FindNodeFromElementId(
      scroll_state.Transform().ScrollNode()->GetCompositorElementId());
  ASSERT_TRUE(scroll_node);
  EXPECT_FALSE(scroll_node->is_composited);
  EXPECT_EQ(scroll_node->transform_id, cc::kInvalidPropertyNodeId);
  EXPECT_EQ(gfx::PointF(-7, -9),
            scroll_tree.current_scroll_offset(scroll_node->element_id));
  EXPECT_FALSE(scroll_tree.CanRealizeScrollsOnActiveTree(*scroll_node));
  EXPECT_FALSE(scroll_tree.CanRealizeScrollsOnPendingTree(*scroll_node));
  EXPECT_FALSE(scroll_tree.ShouldRealizeScrollsOnMain(*scroll_node));
}

TEST_P(PaintArtifactCompositorTest, ClipMaskHitTestNonDrawingAndRemoval) {
  ClipPaintPropertyNode* clip =
      CreateClipPathClip(c0(), t0(), FloatRoundedRect(0, 0, 100, 100));
  ClipPaintPropertyNode* inner_clip =
      CreateClip(*clip, t0(), FloatRoundedRect(0, 0, 80, 80));
  PropertyTreeState state =
      ScrollState1(PropertyTreeState(t0(), *inner_clip, e0()));
  auto* client = MakeGarbageCollected<FakeDisplayItemClient>();
  Update(TestPaintArtifact().ScrollHitTestChunk(*client, state).Build());

  ASSERT_EQ(1u, LayerCount());
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));
  cc::Layer* scroll_layer = ScrollHitTestLayerAt(0);
  ASSERT_TRUE(scroll_layer);
  EXPECT_FALSE(scroll_layer->draws_content());
  EXPECT_EQ(cc::HitTestOpaqueness::kOpaque,
            scroll_layer->hit_test_opaqueness());
  EXPECT_FALSE(OpaqueToHitTest(scroll_layer));
  EXPECT_TRUE(GetEffectNode(scroll_layer).has_masking_child);
  EXPECT_TRUE(GetPropertyTrees().effect_tree().HitTestMayBeAffectedByMask(
      scroll_layer->effect_tree_index()));

  Update(TestPaintArtifact()
             .ScrollHitTestChunk(*client, state)
             .Properties(t0(), c0(), e0())
             .Build());

  EXPECT_EQ(scroll_layer, ScrollHitTestLayerAt(0));
  EXPECT_TRUE(OpaqueToHitTest(scroll_layer));
  EXPECT_FALSE(GetPropertyTrees().effect_tree().HitTestMayBeAffectedByMask(
      scroll_layer->effect_tree_index()));
  EXPECT_THAT(GetPropertyTrees().effect_tree().nodes(),
              testing::Each(testing::Field(&cc::EffectNode::blend_mode,
                                           testing::Ne(SkBlendMode::kDstIn))));
}

TEST_P(PaintArtifactCompositorTest, ClipMaskHitTestOmittedThenEmitted) {
  ClipPaintPropertyNode* clip =
      CreateClipPathClip(c0(), t0(), FloatRoundedRect(0, 0, 100, 100));
  ClipPaintPropertyNode* inner_clip =
      CreateClip(*clip, t0(), FloatRoundedRect(0, 0, 80, 80));
  PropertyTreeState state =
      ScrollState1(PropertyTreeState(t0(), *inner_clip, e0()));
  auto* client = MakeGarbageCollected<FakeDisplayItemClient>();
  Update(TestPaintArtifact().ScrollHitTestChunk(*client, state).Build());

  cc::Layer* scroll_layer = ScrollHitTestLayerAt(0);
  ASSERT_TRUE(scroll_layer);
  EXPECT_FALSE(OpaqueToHitTest(scroll_layer));
  EXPECT_TRUE(GetEffectNode(scroll_layer).has_masking_child);
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  EXPECT_FALSE(SynthesizedClipLayerAt(0));

  Update(TestPaintArtifact()
             .ScrollHitTestChunk(*client, state)
             .Chunk(t0(), *clip, e0())
             .HitTestOpaqueness(cc::HitTestOpaqueness::kOpaque)
             .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack)
             .Build());

  scroll_layer = ScrollHitTestLayerAt(0);
  ASSERT_TRUE(scroll_layer);
  EXPECT_FALSE(OpaqueToHitTest(scroll_layer));
  EXPECT_FALSE(OpaqueToHitTest(LayerAt(1)));
  EXPECT_TRUE(GetEffectNode(scroll_layer).has_masking_child);
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  const cc::Layer* mask_layer = SynthesizedClipLayerAt(0);
  ASSERT_TRUE(mask_layer);
  EXPECT_EQ(cc::HitTestOpaqueness::kMixed, mask_layer->hit_test_opaqueness());
  ASSERT_NE(-1, LayerIndex(mask_layer));
  ASSERT_NE(-1, LayerIndex(scroll_layer));
  EXPECT_GT(LayerIndex(mask_layer), LayerIndex(scroll_layer));
  EXPECT_NE(scroll_layer->scroll_tree_index(), mask_layer->scroll_tree_index());
}

TEST_P(PaintArtifactCompositorTest, ClipMaskHitTestEmittedThenOmitted) {
  ClipPaintPropertyNode* clip =
      CreateClipPathClip(c0(), t0(), FloatRoundedRect(0, 0, 100, 100));
  ClipPaintPropertyNode* inner_clip =
      CreateClip(*clip, t0(), FloatRoundedRect(0, 0, 80, 80));
  PropertyTreeState state =
      ScrollState1(PropertyTreeState(t0(), *inner_clip, e0()));
  auto* client = MakeGarbageCollected<FakeDisplayItemClient>();
  Update(TestPaintArtifact()
             .ScrollHitTestChunk(*client, state)
             .Chunk(t0(), *clip, e0())
             .HitTestOpaqueness(cc::HitTestOpaqueness::kOpaque)
             .RectDrawing(gfx::Rect(0, 0, 100, 100), Color::kBlack)
             .Build());

  cc::Layer* scroll_layer = ScrollHitTestLayerAt(0);
  ASSERT_TRUE(scroll_layer);
  EXPECT_FALSE(OpaqueToHitTest(scroll_layer));
  EXPECT_FALSE(OpaqueToHitTest(LayerAt(1)));
  EXPECT_TRUE(GetEffectNode(scroll_layer).has_masking_child);
  ASSERT_EQ(1u, SynthesizedClipLayerCount());
  scoped_refptr<const cc::Layer> mask_layer = SynthesizedClipLayerAt(0);
  ASSERT_TRUE(mask_layer);
  EXPECT_NE(-1, LayerIndex(mask_layer.get()));

  Update(TestPaintArtifact().ScrollHitTestChunk(*client, state).Build());

  scroll_layer = ScrollHitTestLayerAt(0);
  ASSERT_TRUE(scroll_layer);
  EXPECT_FALSE(OpaqueToHitTest(scroll_layer));
  EXPECT_TRUE(GetEffectNode(scroll_layer).has_masking_child);
  EXPECT_EQ(-1, LayerIndex(mask_layer.get()));
}

TEST_P(PaintArtifactCompositorTest, ClipMaskHitTestForeignLayer) {
  ClipPaintPropertyNode* clip =
      CreateClipPathClip(c0(), t0(), FloatRoundedRect(0, 0, 100, 100));
  scoped_refptr<cc::Layer> layer = cc::Layer::Create();
  layer->SetBounds(gfx::Size(100, 100));
  layer->SetHitTestOpaqueness(cc::HitTestOpaqueness::kOpaque);
  Update(TestPaintArtifact()
             .ForeignLayerChunk(layer, gfx::Point())
             .Properties(t0(), *clip, e0())
             .Build());

  ASSERT_EQ(1u, LayerCount());
  EXPECT_EQ(layer.get(), LayerAt(0));
  EXPECT_EQ(cc::HitTestOpaqueness::kOpaque, layer->hit_test_opaqueness());
  EXPECT_FALSE(OpaqueToHitTest(layer.get()));

  Update(TestPaintArtifact().ForeignLayerChunk(layer, gfx::Point()).Build());

  EXPECT_TRUE(OpaqueToHitTest(layer.get()));
}

TEST_P(PaintArtifactCompositorTest, RepaintIndirectScrollHitTest) {
  auto scroll_state = ScrollState1();
  auto& artifact = TestPaintArtifact().ScrollHitTestChunk(scroll_state).Build();
  auto& host = GetLayerTreeHost();

  Update(artifact);
  EXPECT_TRUE(host.CommitRequested());

  host.CompositeForTest(base::TimeTicks::Now(), true, base::OnceClosure());
  EXPECT_FALSE(host.CommitRequested());

  EXPECT_TRUE(GetPaintArtifactCompositor().TryFastPathUpdate(artifact));
  EXPECT_FALSE(host.CommitRequested());
}

TEST_P(PaintArtifactCompositorTest, ClearChangedStateWithIndirectTransform) {
  // t1 and t2 are siblings.
  auto* t1 = Create2DTranslation(t0(), 1, 1);
  auto* t2 = Create2DTranslation(t0(), 2, 2);
  // c1 and c2 are parent and child, referencing t1 and t2, respectively.
  auto* c1 = CreateClip(c0(), *t1, FloatRoundedRect(1, 1, 1, 1));
  auto* c2 = CreateClip(*c1, *t2, FloatRoundedRect(2, 2, 2, 2));
  EXPECT_EQ(PaintPropertyChangeType::kNodeAddedOrRemoved, t1->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kNodeAddedOrRemoved, t2->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kNodeAddedOrRemoved, c1->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kNodeAddedOrRemoved, c2->NodeChanged());

  auto& artifact = TestPaintArtifact()
                       .Chunk(1)
                       .Properties(*t2, *c2, e0())
                       .RectDrawing(gfx::Rect(2, 2, 2, 2), Color::kBlack)
                       .Build();
  Update(artifact);
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, t1->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, t2->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, c1->NodeChanged());
  EXPECT_EQ(PaintPropertyChangeType::kUnchanged, c2->NodeChanged());

  EXPECT_TRUE(GetPaintArtifactCompositor().TryFastPathUpdate(artifact));
  // This test passes if no DCHECK occurs.
}

TEST_P(PaintArtifactCompositorTest,
       CompositedPixelMovingFilterWithClipExpander) {
  CompositorFilterOperations filter_op;
  filter_op.AppendBlurFilter(5);
  auto* filter = CreateFilterEffect(e0(), filter_op,
                                    {CompositingReason::kWillChangeFilter});
  auto* clip_expander = CreatePixelMovingFilterClipExpander(c0(), *filter);

  Update(TestPaintArtifact()
             .Chunk(t0(), *clip_expander, *filter)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite)
             .Build());
  ASSERT_EQ(1u, LayerCount());
  const auto& cc_clip_expander =
      GetPropertyTrees().clip_tree().Node(LayerAt(0)->clip_tree_index());
  EXPECT_FALSE(cc_clip_expander.AppliesLocalClip());
  EXPECT_EQ(cc_clip_expander.pixel_moving_filter_id,
            LayerAt(0)->effect_tree_index());
}

TEST_P(PaintArtifactCompositorTest,
       NonCompositedPixelMovingFilterWithCompositedClipExpander) {
  CompositorFilterOperations filter_op;
  filter_op.AppendBlurFilter(5);
  auto* filter = CreateFilterEffect(e0(), filter_op);
  auto* clip_expander = CreatePixelMovingFilterClipExpander(c0(), *filter);

  EffectPaintPropertyNode::State mask_state;
  mask_state.local_transform_space = &t0();
  mask_state.output_clip = clip_expander;
  mask_state.blend_mode = SkBlendMode::kDstIn;
  mask_state.direct_compositing_reasons = {
      CompositingReason::kBackdropFilterMask};
  auto* mask = EffectPaintPropertyNode::Create(e0(), std::move(mask_state));

  Update(TestPaintArtifact()
             .Chunk(t0(), *clip_expander, *filter)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite)
             .Chunk(t0(), *clip_expander, *mask)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kBlack)
             .Build());
  ASSERT_EQ(2u, LayerCount());
  const auto& cc_clip_expander =
      GetPropertyTrees().clip_tree().Node(LayerAt(0)->clip_tree_index());
  EXPECT_TRUE(cc_clip_expander.AppliesLocalClip());
}

TEST_P(PaintArtifactCompositorTest,
       CreatePictureLayerForSolidColorBackdropFilterMask) {
  CompositorFilterOperations filter;
  filter.AppendBlurFilter(5);
  auto* backdrop_filter = CreateBackdropFilterEffect(e0(), filter);

  EffectPaintPropertyNode::State mask_state;
  mask_state.local_transform_space = &t0();
  mask_state.output_clip = &c0();
  mask_state.blend_mode = SkBlendMode::kDstIn;
  mask_state.direct_compositing_reasons = {
      CompositingReason::kBackdropFilterMask};
  auto* mask =
      EffectPaintPropertyNode::Create(*backdrop_filter, std::move(mask_state));

  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), *backdrop_filter)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kWhite)
             .Chunk(t0(), c0(), *mask)
             .RectDrawing(gfx::Rect(150, 150, 100, 100), Color::kBlack)
             .IsSolidColor()
             .Build());
  ASSERT_EQ(2u, LayerCount());
  EXPECT_FALSE(LayerAt(1)->IsSolidColorLayerForTesting());
}

TEST_P(PaintArtifactCompositorTest,
       VideoForeignLayerPrevent2DScaleTransformWithCompositedDescendants) {
  // Setup effect with `needs_effect_for_2d_scale_transform`.
  EffectPaintPropertyNode::State state;
  state.local_transform_space = e0().LocalTransformSpace();
  state.needs_effect_for_2d_scale_transform = true;
  state.compositor_element_id = CompositorElementIdFromUniqueObjectId(
      NewUniqueObjectId(), CompositorElementIdNamespace::kPrimary);
  auto* effect = EffectPaintPropertyNode::Create(e0(), std::move(state));

  auto* transform1 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                                     {CompositingReason::kWillChangeTransform});
  auto* transform2 = CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                                     {CompositingReason::kWillChangeTransform});

  auto create_paint_artifact = [&](bool with_video) {
    TestPaintArtifact artifact;
    artifact.Chunk(*transform1, c0(), *effect)
        .RectDrawing(gfx::Rect(0, 0, 1, 1), Color::kWhite);
    artifact.Chunk(*transform2, c0(), *effect)
        .RectDrawing(gfx::Rect(0, 0, 1, 1), Color::kWhite);

    if (with_video) {
      auto layer = cc::Layer::Create();
      layer->SetIsDrawable(true);
      artifact
          .ForeignLayerChunk(std::move(layer), gfx::Point(),
                             DisplayItem::kForeignLayerVideo)
          .Properties(*transform2, c0(), *effect);
    }
    return artifact;
  };

  Update(create_paint_artifact(/*with_video=*/false).Build());

  // Expect to have two layers that were embedded in the render surface for
  // `needs_effect_for_2d_scale_transform`.
  ASSERT_EQ(2u, LayerCount());
  for (auto& layer : RootLayer()->children()) {
    EXPECT_EQ(
        GetPropertyTrees()
            .effect_tree()
            .Node(layer->effect_tree_index())
            .render_surface_reason,
        cc::RenderSurfaceReason::k2DScaleTransformWithCompositedDescendants);
  }

  Update(create_paint_artifact(/*with_video=*/true).Build());

  // Expect to have two layers + video, and no RenderSurface because we want to
  // keep video inside root.
  ASSERT_EQ(3u, LayerCount());
  for (auto& layer : RootLayer()->children()) {
    EXPECT_EQ(GetPropertyTrees()
                  .effect_tree()
                  .Node(layer->effect_tree_index())
                  .render_surface_reason,
              cc::RenderSurfaceReason::kNone);
  }
}

TEST_P(PaintArtifactCompositorTest,
       ScrollbarApplyingMaskFilterUnderRoundedCornerClipGetsOwnRenderSurface) {
  FloatRoundedRect rrect(gfx::RectF(50, 50, 300, 200), 10);
  auto* c1 = CreateClip(c0(), t0(), rrect);

  auto create_scrollbar_layer = [](bool uses_solid_color_thumb, bool is_overlay,
                                   CompositorElementId element_id) {
    auto scrollbar = base::MakeRefCounted<cc::FakeScrollbar>();
    scrollbar->set_has_thumb(true);
    scrollbar->set_uses_solid_color_thumb(uses_solid_color_thumb);
    scrollbar->set_is_overlay(is_overlay);
    scrollbar->set_is_web_test(false);
    auto layer = cc::PaintedScrollbarLayer::Create(std::move(scrollbar));
    layer->SetIsDrawable(true);
    layer->SetBounds(gfx::Size(15, 200));
    layer->SetElementId(element_id);
    return layer;
  };

  const CompositorElementId scrollbar_element_id =
      CompositorElementIdFromUniqueObjectId(
          12345, CompositorElementIdNamespace::kVerticalScrollbar);

  // Case 1: Non-overlay scrollbar that applies its own mask filter
  // (uses_solid_color_thumb = true) under a rounded-corner clip with no
  // dedicated Blink scrollbar effect node. The sibling content layer stays
  // directly on the fast rounded-corner synthetic effect without a render
  // surface, while the scrollbar layer is isolated into its own leaf render
  // surface with an empty mask_filter_info.
  {
    auto scrollbar_layer = create_scrollbar_layer(
        /*uses_solid_color_thumb=*/true, /*is_overlay=*/false,
        scrollbar_element_id);
    EXPECT_TRUE(scrollbar_layer->AppliesMaskFilterInfo());

    TestPaintArtifact artifact;
    artifact.Chunk(t0(), *c1, e0())
        .RectDrawing(gfx::Rect(50, 50, 285, 200), Color::kWhite);
    artifact.ForeignLayerChunk(scrollbar_layer, gfx::Point(335, 50))
        .Properties(t0(), *c1, e0());
    Update(artifact.Build());

    ASSERT_EQ(2u, LayerCount());
    const cc::Layer* content_layer = LayerAt(0);
    const cc::Layer* composited_scrollbar = LayerAt(1);
    EXPECT_EQ(scrollbar_layer.get(), composited_scrollbar);

    const auto& effect_tree = GetPropertyTrees().effect_tree();
    const cc::EffectNode& rounded_clip_effect =
        effect_tree.Node(content_layer->effect_tree_index());
    EXPECT_FALSE(rounded_clip_effect.mask_filter_info.IsEmpty());
    EXPECT_FALSE(rounded_clip_effect.HasRenderSurface());

    EXPECT_NE(composited_scrollbar->effect_tree_index(),
              content_layer->effect_tree_index());
    const cc::EffectNode& scrollbar_effect =
        effect_tree.Node(composited_scrollbar->effect_tree_index());
    EXPECT_EQ(rounded_clip_effect.id, scrollbar_effect.parent_id);
    EXPECT_TRUE(scrollbar_effect.HasRenderSurface());
    EXPECT_EQ(cc::RenderSurfaceReason::kRoundedCorner,
              scrollbar_effect.render_surface_reason);
    EXPECT_TRUE(scrollbar_effect.mask_filter_info.IsEmpty());
    EXPECT_EQ(scrollbar_element_id, scrollbar_effect.element_id);
  }

  // Case 2: Overlay scrollbar with its own scrollbar effect node
  // (kActiveOpacityAnimation) under a rounded-corner clip. Its existing effect
  // node is upgraded to have an unconditional render surface so that overlay
  // opacity animations still target the layer's effect node.
  {
    EffectPaintPropertyNode::State overlay_effect_state;
    overlay_effect_state.local_transform_space = &t0();
    overlay_effect_state.output_clip = c1;
    overlay_effect_state.compositor_element_id = scrollbar_element_id;
    overlay_effect_state.direct_compositing_reasons = {
        CompositingReason::kActiveOpacityAnimation};
    auto* overlay_effect =
        EffectPaintPropertyNode::Create(e0(), std::move(overlay_effect_state));

    auto scrollbar_layer = create_scrollbar_layer(
        /*uses_solid_color_thumb=*/true, /*is_overlay=*/true,
        scrollbar_element_id);

    TestPaintArtifact artifact;
    artifact.Chunk(t0(), *c1, e0())
        .RectDrawing(gfx::Rect(50, 50, 300, 200), Color::kWhite);
    artifact.ForeignLayerChunk(scrollbar_layer, gfx::Point(335, 50))
        .Properties(t0(), *c1, *overlay_effect);
    Update(artifact.Build());

    ASSERT_EQ(2u, LayerCount());
    const cc::Layer* content_layer = LayerAt(0);
    const cc::Layer* composited_scrollbar = LayerAt(1);

    const auto& effect_tree = GetPropertyTrees().effect_tree();
    const cc::EffectNode& rounded_clip_effect =
        effect_tree.Node(content_layer->effect_tree_index());
    EXPECT_FALSE(rounded_clip_effect.mask_filter_info.IsEmpty());
    EXPECT_FALSE(rounded_clip_effect.HasRenderSurface());

    const cc::EffectNode& scrollbar_effect =
        effect_tree.Node(composited_scrollbar->effect_tree_index());
    EXPECT_EQ(rounded_clip_effect.id, scrollbar_effect.parent_id);
    EXPECT_EQ(scrollbar_element_id, scrollbar_effect.element_id);
    EXPECT_TRUE(scrollbar_effect.HasRenderSurface());
    EXPECT_EQ(cc::RenderSurfaceReason::kRoundedCorner,
              scrollbar_effect.render_surface_reason);
    EXPECT_TRUE(scrollbar_effect.mask_filter_info.IsEmpty());
  }

  // Case 3: A scrollbar that does not apply its own mask filter
  // (uses_solid_color_thumb = false) under a rounded-corner clip shares the
  // rounded-corner effect node without creating an extra render surface.
  {
    auto scrollbar_layer = create_scrollbar_layer(
        /*uses_solid_color_thumb=*/false, /*is_overlay=*/false,
        scrollbar_element_id);
    EXPECT_FALSE(scrollbar_layer->AppliesMaskFilterInfo());

    TestPaintArtifact artifact;
    artifact.Chunk(t0(), *c1, e0())
        .RectDrawing(gfx::Rect(50, 50, 285, 200), Color::kWhite);
    artifact.ForeignLayerChunk(scrollbar_layer, gfx::Point(335, 50))
        .Properties(t0(), *c1, e0());
    Update(artifact.Build());

    ASSERT_EQ(2u, LayerCount());
    const cc::Layer* content_layer = LayerAt(0);
    const cc::Layer* composited_scrollbar = LayerAt(1);
    EXPECT_EQ(content_layer->effect_tree_index(),
              composited_scrollbar->effect_tree_index());
    const cc::EffectNode& rounded_clip_effect =
        GetPropertyTrees().effect_tree().Node(
            composited_scrollbar->effect_tree_index());
    EXPECT_FALSE(rounded_clip_effect.HasRenderSurface());
  }

  // Case 4: Non-overlay scrollbar under a backdrop-filter effect that is also
  // clipped by a fast rounded-corner clip. PropertyTreeManager moves the
  // backdrop-filter onto the synthetic rounded-corner clip effect (which has
  // both a render surface and mask_filter_info) and emits a dummy child effect
  // node without a render surface. Because cc::draw_property_utils::
  // GetMaskFilterInfoPair() walks up to the enclosing render target and finds
  // its mask_filter_info, the scrollbar layer must still get its own render
  // surface.
  {
    CompositorFilterOperations backdrop_filter;
    backdrop_filter.AppendBlurFilter(5);
    auto* backdrop_effect =
        CreateBackdropFilterEffect(e0(), t0(), c1, backdrop_filter);

    auto scrollbar_layer = create_scrollbar_layer(
        /*uses_solid_color_thumb=*/true, /*is_overlay=*/false,
        scrollbar_element_id);

    TestPaintArtifact artifact;
    artifact.Chunk(t0(), *c1, *backdrop_effect)
        .RectDrawing(gfx::Rect(50, 50, 285, 200), Color::kWhite);
    artifact.ForeignLayerChunk(scrollbar_layer, gfx::Point(335, 50))
        .Properties(t0(), *c1, *backdrop_effect);
    Update(artifact.Build());

    ASSERT_EQ(2u, LayerCount());
    const cc::Layer* content_layer = LayerAt(0);
    const cc::Layer* composited_scrollbar = LayerAt(1);
    const auto& effect_tree = GetPropertyTrees().effect_tree();

    const cc::EffectNode& dummy_effect =
        effect_tree.Node(content_layer->effect_tree_index());
    EXPECT_FALSE(dummy_effect.HasRenderSurface());
    const cc::EffectNode& backdrop_clip_effect =
        effect_tree.Node(dummy_effect.parent_id);
    EXPECT_TRUE(backdrop_clip_effect.HasRenderSurface());
    EXPECT_FALSE(backdrop_clip_effect.mask_filter_info.IsEmpty());

    const cc::EffectNode& scrollbar_effect =
        effect_tree.Node(composited_scrollbar->effect_tree_index());
    EXPECT_EQ(dummy_effect.id, scrollbar_effect.parent_id);
    EXPECT_TRUE(scrollbar_effect.HasRenderSurface());
    EXPECT_EQ(cc::RenderSurfaceReason::kRoundedCorner,
              scrollbar_effect.render_surface_reason);
    EXPECT_TRUE(scrollbar_effect.mask_filter_info.IsEmpty());
  }

  // Case 5: Non-overlay scrollbar under an intermediate unconditional render
  // surface with an empty mask_filter_info (e.g. a filter effect) inside a
  // rounded-corner clip does not need an extra render surface.
  {
    CompositorFilterOperations filter;
    filter.AppendBlurFilter(5);
    auto* filter_effect = CreateFilterEffect(e0(), t0(), c1, filter);

    auto scrollbar_layer = create_scrollbar_layer(
        /*uses_solid_color_thumb=*/true, /*is_overlay=*/false,
        scrollbar_element_id);

    TestPaintArtifact artifact;
    artifact.Chunk(t0(), *c1, *filter_effect)
        .RectDrawing(gfx::Rect(50, 50, 285, 200), Color::kWhite);
    artifact.ForeignLayerChunk(scrollbar_layer, gfx::Point(335, 50))
        .Properties(t0(), *c1, *filter_effect);
    Update(artifact.Build());

    ASSERT_EQ(2u, LayerCount());
    const cc::Layer* content_layer = LayerAt(0);
    const cc::Layer* composited_scrollbar = LayerAt(1);
    EXPECT_EQ(content_layer->effect_tree_index(),
              composited_scrollbar->effect_tree_index());
    const cc::EffectNode& cc_filter_effect =
        GetPropertyTrees().effect_tree().Node(
            composited_scrollbar->effect_tree_index());
    EXPECT_EQ(cc::RenderSurfaceReason::kFilter,
              cc_filter_effect.render_surface_reason);
    EXPECT_TRUE(cc_filter_effect.mask_filter_info.IsEmpty());
  }
}

TEST_P(PaintArtifactCompositorTest, GetDeferredPropertyKeys) {
  // Plain colors have no deferred property keys.
  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), e0())
             .RectDrawing(gfx::Rect(0, 0, 50, 50), Color::kWhite)
             .Build());
  EXPECT_TRUE(GetPaintArtifactCompositor().GetDeferredPropertyKeys().empty());

  // A deferred color is recorded with needs_main_thread_repaint unset.
  constexpr cc::DeferredPropertyKey kKey{
      cc::ElementId(10), cc::DeferredPropertyType::kBackgroundColor};
  const PaintArtifact& deferred =
      TestPaintArtifact()
          .Chunk(t0(), c0(), e0())
          .RectDrawing(gfx::Rect(0, 0, 50, 50),
                       cc::PaintColor(SkColors::kRed, kKey))
          .Build();
  Update(deferred);
  const PaintedDeferredPropertyKeys& keys =
      GetPaintArtifactCompositor().GetDeferredPropertyKeys();
  ASSERT_EQ(1u, keys.size());
  EXPECT_FALSE(keys.at(kKey).needs_main_thread_repaint);

  // A no-op fast-path update keeps the stored keys, and frame removal clears
  // them.
  ASSERT_EQ(PaintArtifactCompositor::UpdateType::kNone,
            GetPaintArtifactCompositor().NeedsUpdate());
  EXPECT_TRUE(GetPaintArtifactCompositor().TryFastPathUpdate(deferred));
  EXPECT_EQ(1u, GetPaintArtifactCompositor().GetDeferredPropertyKeys().size());
  WillBeRemovedFromFrame();
  EXPECT_TRUE(GetPaintArtifactCompositor().GetDeferredPropertyKeys().empty());
}

TEST_P(PaintArtifactCompositorTest,
       GetDeferredPropertyKeysMergesMainThreadRepaint) {
  constexpr cc::DeferredPropertyKey kKey{
      cc::ElementId(20), cc::DeferredPropertyType::kBackgroundColor};
  auto* t1 =
      CreateTransform(t0(), MakeTranslationMatrix(10, 20), gfx::Point3F(),
                      {CompositingReason::kWillChangeTransform});

  // Paint `kKey` on two layers, with only the second needing repaint.
  TestPaintArtifact artifact;
  artifact.Chunk(t0(), c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 50, 50),
                   cc::PaintColor(SkColors::kGreen, kKey));
  artifact.Chunk(*t1, c0(), e0())
      .RectDrawing(gfx::Rect(0, 0, 50, 50),
                   cc::PaintColor(SkColors::kGreen, kKey,
                                  /*needs_main_thread_repaint=*/true));
  Update(artifact.Build());

  ASSERT_EQ(2u, LayerCount());
  // A key needs main-thread repaint if any layer that paints it does.
  const PaintedDeferredPropertyKeys& keys =
      GetPaintArtifactCompositor().GetDeferredPropertyKeys();
  ASSERT_EQ(1u, keys.size());
  EXPECT_TRUE(keys.at(kKey).needs_main_thread_repaint);
}

TEST_P(PaintArtifactCompositorTest, GetDeferredPropertyKeysUpdatedOnRepaint) {
  constexpr cc::DeferredPropertyKey kKey{
      cc::ElementId(10), cc::DeferredPropertyType::kBackgroundColor};

  // Start with a plain transparent color so subsequent updates take the
  // repaint-only path.
  const PaintArtifact& plain =
      TestPaintArtifact()
          .Chunk(0)
          .RectDrawing(gfx::Rect(0, 0, 50, 50), Color::kTransparent)
          .Build();
  Update(plain);
  EXPECT_TRUE(GetPaintArtifactCompositor().GetDeferredPropertyKeys().empty());

  // Repainting with a deferred color updates the stored keys.
  const PaintArtifact& deferred =
      TestPaintArtifact()
          .Chunk(0)
          .RectDrawing(gfx::Rect(0, 0, 50, 50),
                       cc::PaintColor(SkColors::kRed, kKey))
          .Build();
  GetPaintArtifactCompositor().SetNeedsUpdateAfterRepaint(plain, deferred);
  ASSERT_EQ(PaintArtifactCompositor::UpdateType::kRepaint,
            GetPaintArtifactCompositor().NeedsUpdate());
  EXPECT_TRUE(GetPaintArtifactCompositor().TryFastPathUpdate(deferred));
  const PaintedDeferredPropertyKeys& keys =
      GetPaintArtifactCompositor().GetDeferredPropertyKeys();
  ASSERT_EQ(1u, keys.size());
  EXPECT_FALSE(keys.at(kKey).needs_main_thread_repaint);

  // Repainting back to a plain color clears the deferred keys.
  const PaintArtifact& cleared =
      TestPaintArtifact()
          .Chunk(0)
          .RectDrawing(gfx::Rect(0, 0, 50, 50), Color::kTransparent)
          .Build();
  GetPaintArtifactCompositor().SetNeedsUpdateAfterRepaint(deferred, cleared);
  ASSERT_EQ(PaintArtifactCompositor::UpdateType::kRepaint,
            GetPaintArtifactCompositor().NeedsUpdate());
  EXPECT_TRUE(GetPaintArtifactCompositor().TryFastPathUpdate(cleared));
  EXPECT_TRUE(GetPaintArtifactCompositor().GetDeferredPropertyKeys().empty());
}

TEST_P(PaintArtifactCompositorTest, GetDeferredPropertyKeysCanvasDrawable) {
  const auto* frame_origin = MakeGarbageCollected<PaintFrameSecurityOrigin>(
      SecurityOrigin::CreateFromString("https://example.com"),
      LocalFrameToken());
  auto* drawable =
      MakeGarbageCollected<EffectPaintPropertyNode::CanvasDrawableState>();
  drawable->id = 1;
  drawable->frame_origin = frame_origin;
  drawable->content_effect = &e0();
  drawable->content_clip = &c0();
  drawable->content_transform = &t0();
  auto* effect = EffectPaintPropertyNode::Create(
      e0(), {.local_transform_space = &t0(),
             .direct_compositing_reasons =
                 {CompositingReason::kCanvasDrawableElement},
             .canvas_drawable_state = drawable});

  // Keys painted into a canvas drawable layer need main-thread repaint.
  constexpr cc::DeferredPropertyKey kKey{
      cc::ElementId(30), cc::DeferredPropertyType::kBackgroundColor};
  Update(TestPaintArtifact()
             .Chunk(t0(), c0(), *effect)
             .FrameOrigin(frame_origin)
             .RectDrawing(gfx::Rect(0, 0, 50, 50),
                          cc::PaintColor(SkColors::kBlue, kKey))
             .Build());
  EXPECT_TRUE(GetPaintArtifactCompositor()
                  .GetDeferredPropertyKeys()
                  .at(kKey)
                  .needs_main_thread_repaint);
}

TEST_P(PaintArtifactCompositorTest,
       CanvasOnlyPrevents2DScaleTransformWithCompositedDescendants) {
  // Setup effect with `needs_effect_for_2d_scale_transform`.
  EffectPaintPropertyNode::State state;
  state.local_transform_space = e0().LocalTransformSpace();
  state.needs_effect_for_2d_scale_transform = true;
  state.compositor_element_id = CompositorElementIdFromUniqueObjectId(
      NewUniqueObjectId(), CompositorElementIdNamespace::kPrimary);
  auto* effect = EffectPaintPropertyNode::Create(e0(), std::move(state));

  // Each chunk gets its own composited transform so that chunks are not
  // merged into one layer.
  auto new_transform = [&]() -> const TransformPaintPropertyNode& {
    return *CreateTransform(t0(), gfx::Transform(), gfx::Point3F(),
                            {CompositingReason::kWillChangeTransform});
  };
  auto add_canvas = [](TestPaintArtifact& artifact,
                       const TransformPaintPropertyNode& transform,
                       const EffectPaintPropertyNode& chunk_effect) {
    auto layer = cc::Layer::Create();
    layer->SetIsDrawable(true);
    layer->SetBounds(gfx::Size(10, 10));
    artifact
        .ForeignLayerChunk(std::move(layer), gfx::Point(),
                           DisplayItem::kForeignLayerCanvas)
        .Properties(transform, c0(), chunk_effect);
  };
  auto add_drawing = [](TestPaintArtifact& artifact,
                        const TransformPaintPropertyNode& transform,
                        const EffectPaintPropertyNode& chunk_effect) {
    artifact.Chunk(transform, c0(), chunk_effect)
        .RectDrawing(gfx::Rect(0, 0, 10, 10), Color::kWhite);
  };
  auto scale_effect_reason = [&]() {
    int id = ElementIdToEffectNodeIndex(effect->GetCompositorElementId());
    EXPECT_NE(-1, id);
    return id == -1 ? cc::RenderSurfaceReason::kNone
                    : GetPropertyTrees()
                          .effect_tree()
                          .Node(id)
                          .render_surface_reason;
  };
  CompositorFilterOperations blur;
  blur.AppendBlurFilter(5);

  // Only canvases: no render surface.
  {
    TestPaintArtifact artifact;
    add_canvas(artifact, new_transform(), *effect);
    add_canvas(artifact, new_transform(), *effect);
    Update(artifact.Build());
    ASSERT_EQ(2u, LayerCount());
    EXPECT_EQ(cc::RenderSurfaceReason::kNone, scale_effect_reason());
  }

  // Only canvases, under child effects without render surfaces: no render
  // surface.
  {
    TestPaintArtifact artifact;
    add_canvas(artifact, new_transform(),
               *CreateOpacityEffect(*effect, 0.5f,
                                    {CompositingReason::kWillChangeOpacity}));
    add_canvas(artifact, new_transform(),
               *CreateOpacityEffect(*effect, 0.5f,
                                    {CompositingReason::kWillChangeOpacity}));
    Update(artifact.Build());
    ASSERT_EQ(2u, LayerCount());
    EXPECT_EQ(cc::RenderSurfaceReason::kNone, scale_effect_reason());
  }

  // A canvas and a drawing: the render surface is kept.
  {
    TestPaintArtifact artifact;
    add_drawing(artifact, new_transform(), *effect);
    add_canvas(artifact, new_transform(), *effect);
    Update(artifact.Build());
    ASSERT_EQ(2u, LayerCount());
    EXPECT_EQ(
        cc::RenderSurfaceReason::k2DScaleTransformWithCompositedDescendants,
        scale_effect_reason());
  }

  // Drawings under child effects without render surfaces: the render surface
  // is kept.
  {
    TestPaintArtifact artifact;
    add_drawing(artifact, new_transform(),
                *CreateOpacityEffect(*effect, 0.5f,
                                     {CompositingReason::kWillChangeOpacity}));
    add_drawing(artifact, new_transform(),
                *CreateOpacityEffect(*effect, 0.5f,
                                     {CompositingReason::kWillChangeOpacity}));
    Update(artifact.Build());
    ASSERT_EQ(2u, LayerCount());
    EXPECT_EQ(
        cc::RenderSurfaceReason::k2DScaleTransformWithCompositedDescendants,
        scale_effect_reason());
  }

  // Canvases in child render surfaces: the render surface is kept.
  {
    TestPaintArtifact artifact;
    add_canvas(artifact, new_transform(), *CreateFilterEffect(*effect, blur));
    add_canvas(artifact, new_transform(), *CreateFilterEffect(*effect, blur));
    Update(artifact.Build());
    ASSERT_EQ(2u, LayerCount());
    EXPECT_EQ(
        cc::RenderSurfaceReason::k2DScaleTransformWithCompositedDescendants,
        scale_effect_reason());
  }
}

}  // namespace
}  // namespace blink
