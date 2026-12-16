// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/compositor/layer.h"

#include <stddef.h>

#include <memory>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "cc/animation/animation.h"
#include "cc/animation/animation_events.h"
#include "cc/animation/animation_host.h"
#include "cc/animation/keyframe_effect.h"
#include "cc/layers/layer.h"
#include "cc/layers/mirror_layer.h"
#include "cc/layers/surface_layer.h"
#include "cc/paint/filter_operation.h"
#include "cc/test/pixel_comparator.h"
#include "cc/test/pixel_test_utils.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "components/viz/common/surfaces/parent_local_surface_id_allocator.h"
#include "components/viz/common/surfaces/subtree_capture_id.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/angle/include/GLES2/gl2.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/compositor_observer.h"
#include "ui/compositor/layer_animation_element.h"
#include "ui/compositor/layer_animation_observer.h"
#include "ui/compositor/layer_animation_sequence.h"
#include "ui/compositor/layer_animator.h"
#include "ui/compositor/layer_delegate.h"
#include "ui/compositor/layer_nine_patch.h"
#include "ui/compositor/layer_not_drawn.h"
#include "ui/compositor/layer_observer.h"
#include "ui/compositor/layer_solid_color.h"
#include "ui/compositor/layer_surface.h"
#include "ui/compositor/layer_test_api.h"
#include "ui/compositor/layer_textured.h"
#include "ui/compositor/layer_type.h"
#include "ui/compositor/layer_with_external_texture.h"
#include "ui/compositor/paint_context.h"
#include "ui/compositor/paint_recorder.h"
#include "ui/compositor/scoped_layer_animation_settings.h"
#include "ui/compositor/scoped_layer_request.h"
#include "ui/compositor/test/draw_waiter_for_test.h"
#include "ui/compositor/test/layer_animator_test_controller.h"
#include "ui/compositor/test/test_compositor_host.h"
#include "ui/compositor/test/test_context_factories.h"
#include "ui/compositor/test/test_layers.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/interpolated_transform.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/gfx/test/scoped_default_font_description.h"

using cc::MatchesPNGFile;
using cc::WritePNGFile;

namespace ui {

namespace {

enum class UiCompositorUsesLayerLists { DISABLED, ENABLED };

// There are three test classes in here that configure the Compositor and
// Layer's slightly differently:
// - LayerWithNullDelegateTest uses NullLayerDelegate as the LayerDelegate. This
//   is typically the base class you want to use.
// - LayerWithDelegateTest uses LayerDelegate on the delegates.
// - LayerWithRealCompositorTest when a real compositor is required for testing.
//    - Slow because they bring up a window and run the real compositor. This
//      is typically not what you want.

class ColoredLayer : public LayerTextured, public LayerDelegate {
 public:
  explicit ColoredLayer(SkColor color) : color_(color) { set_delegate(this); }

  ~ColoredLayer() override {}

  // Overridden from LayerDelegate:
  void OnPaintLayer(const ui::PaintContext& context) override {
    ui::PaintRecorder recorder(context, size());
    recorder.canvas()->DrawColor(color_);
  }

  void OnDeviceScaleFactorChanged(float old_device_scale_factor,
                                  float new_device_scale_factor) override {}

 private:
  SkColor color_;
};

class LayerWithRealCompositorTest
    : public ::testing::TestWithParam<UiCompositorUsesLayerLists> {
 public:
  LayerWithRealCompositorTest()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::UI),
        default_font_desc_setter_("Segoe UI, 15px") {}

  LayerWithRealCompositorTest(const LayerWithRealCompositorTest&) = delete;
  LayerWithRealCompositorTest& operator=(const LayerWithRealCompositorTest&) =
      delete;

  ~LayerWithRealCompositorTest() override = default;

  static std::string ParamInfoToString(
      ::testing::TestParamInfo<UiCompositorUsesLayerLists> param_info) {
    switch (param_info.param) {
      case UiCompositorUsesLayerLists::ENABLED:
        return "layer_lists_enabled";
      case UiCompositorUsesLayerLists::DISABLED:
        return "layer_lists_disabled";
    }
    NOTREACHED();
  }

  // Overridden from testing::Test:
  void SetUp() override {
    if (GetParam() == UiCompositorUsesLayerLists::ENABLED) {
      feature_list_.InitAndEnableFeature(features::kUiCompositorUsesLayerLists);
    } else {
      feature_list_.InitAndDisableFeature(
          features::kUiCompositorUsesLayerLists);
    }
    ASSERT_TRUE(
        base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir_));
    test_data_dir_ = test_data_dir_.Append(FILE_PATH_LITERAL("ui"))
                         .Append(FILE_PATH_LITERAL("gfx"))
                         .Append(FILE_PATH_LITERAL("test"))
                         .Append(FILE_PATH_LITERAL("data"))
                         .Append(FILE_PATH_LITERAL("compositor"));
    ASSERT_TRUE(base::PathExists(test_data_dir_));

    const bool enable_pixel_output = true;
    context_factories_ =
        std::make_unique<TestContextFactories>(enable_pixel_output);

    const gfx::Rect host_bounds(10, 10, 500, 500);
    compositor_host_.reset(TestCompositorHost::Create(
        host_bounds, context_factories_->GetContextFactory()));
    compositor_host_->Show();
  }

  void TearDown() override {
    ResetCompositor();
    context_factories_.reset();
  }

  Compositor* GetCompositor() { return compositor_host_->GetCompositor(); }
  cc::LayerTreeHost* GetLayerTreeHost() {
    return compositor_host_->GetLayerTreeHost();
  }

  void ResetCompositor() {
    compositor_host_.reset();
  }

  template <typename T>
  std::unique_ptr<T> CreateLayer() {
    return std::make_unique<T>();
  }

  std::unique_ptr<Layer> CreateColorLayer(SkColor color,
                                          const gfx::Rect& bounds) {
    auto layer = std::make_unique<ColoredLayer>(color);
    layer->SetBounds(bounds);
    return layer;
  }

  std::unique_ptr<Layer> CreateLayerNotDrawn(const gfx::Rect& bounds) {
    auto layer = CreateLayer<LayerNotDrawn>();
    layer->SetBounds(bounds);
    return layer;
  }

  void DrawTree(Layer* root) {
    GetCompositor()->SetRootLayer(root);
    GetCompositor()->ScheduleDraw();
    WaitForSwap();
  }

  void ReadPixels(SkBitmap* bitmap) {
    ReadPixels(bitmap, gfx::Rect(GetCompositor()->size()));
  }

  void ReadPixels(SkBitmap* bitmap, gfx::Rect source_rect) {
    scoped_refptr<ReadbackHolder> holder(new ReadbackHolder);
    std::unique_ptr<viz::CopyOutputRequest> request =
        std::make_unique<viz::CopyOutputRequest>(
            viz::CopyOutputRequest::ResultFormat::RGBA,
            viz::CopyOutputRequest::ResultDestination::kSystemMemory,
            base::BindOnce(&ReadbackHolder::OutputRequestCallback, holder));
    request->set_area(source_rect);

    GetCompositor()->root_layer()->RequestCopyOfOutput(std::move(request));

    // Wait for copy response.  This needs to wait as the compositor could
    // be in the middle of a draw right now, and the commit with the
    // copy output request may not be done on the first draw.
    for (int i = 0; i < 2; i++) {
      GetCompositor()->ScheduleFullRedraw();
      WaitForDraw();
    }

    // Waits for the callback to finish run and return result.
    holder->WaitForReadback();

    *bitmap = holder->result();
  }

  void WaitForDraw() {
    ui::DrawWaiterForTest::WaitForCompositingStarted(GetCompositor());
  }

  void WaitForSwap() {
    ui::DrawWaiterForTest::WaitForCompositingEnded(GetCompositor());
  }

  void WaitForCommit() {
    ui::DrawWaiterForTest::WaitForCommit(GetCompositor());
  }

  // Invalidates the entire contents of the layer.
  void SchedulePaintForLayer(Layer* layer) {
    layer->SchedulePaint(
        gfx::Rect(0, 0, layer->bounds().width(), layer->bounds().height()));
  }

  const base::FilePath& test_data_dir() const { return test_data_dir_; }

 private:
  class ReadbackHolder : public base::RefCountedThreadSafe<ReadbackHolder> {
   public:
    ReadbackHolder() : run_loop_(std::make_unique<base::RunLoop>()) {}

    void OutputRequestCallback(std::unique_ptr<viz::CopyOutputResult> result) {
      if (result->IsEmpty()) {
        result_.reset();
      } else {
        auto scoped_bitmap = result->ScopedAccessSkBitmap();
        result_ =
            std::make_unique<SkBitmap>(scoped_bitmap.GetOutScopedBitmap());
      }
      run_loop_->Quit();
    }

    void WaitForReadback() { run_loop_->Run(); }

    const SkBitmap& result() const { return *result_; }

   private:
    friend class base::RefCountedThreadSafe<ReadbackHolder>;

    virtual ~ReadbackHolder() {}

    std::unique_ptr<SkBitmap> result_;
    std::unique_ptr<base::RunLoop> run_loop_;
  };

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestContextFactories> context_factories_;
  std::unique_ptr<TestCompositorHost> compositor_host_;

  // The root directory for test files.
  base::FilePath test_data_dir_;

  gfx::ScopedDefaultFontDescription default_font_desc_setter_;

  base::test::ScopedFeatureList feature_list_;
};

// LayerDelegate that paints colors to the layer.
class TestLayerDelegate : public LayerDelegate {
 public:
  TestLayerDelegate() { reset(); }

  TestLayerDelegate(const TestLayerDelegate&) = delete;
  TestLayerDelegate& operator=(const TestLayerDelegate&) = delete;

  ~TestLayerDelegate() override {}

  void AddColor(SkColor color) {
    colors_.push_back(color);
  }

  int color_index() const { return color_index_; }

  float device_scale_factor() const {
    return device_scale_factor_;
  }

  void set_layer_bounds(const gfx::Rect& layer_bounds) {
    layer_bounds_ = layer_bounds;
  }

  // Overridden from LayerDelegate:
  void OnPaintLayer(const ui::PaintContext& context) override {
    ui::PaintRecorder recorder(context, layer_bounds_.size());
    recorder.canvas()->DrawColor(colors_[color_index_]);
    color_index_ = (color_index_ + 1) % static_cast<int>(colors_.size());
  }

  void OnDeviceScaleFactorChanged(float old_device_scale_factor,
                                  float new_device_scale_factor) override {
    device_scale_factor_ = new_device_scale_factor;
  }

  MOCK_METHOD2(OnLayerBoundsChanged,
               void(const gfx::Rect&, PropertyChangeReason));
  MOCK_METHOD2(OnLayerTransformed,
               void(const gfx::Transform&, PropertyChangeReason));
  MOCK_METHOD1(OnLayerOpacityChanged, void(PropertyChangeReason));
  MOCK_METHOD0(OnLayerAlphaShapeChanged, void());

  void reset() {
    color_index_ = 0;
    device_scale_factor_ = 0.0f;
  }

 private:
  std::vector<SkColor> colors_;
  int color_index_;
  float device_scale_factor_;
  gfx::Rect layer_bounds_;
};

// LayerDelegate that verifies that a layer was asked to update its canvas.
class DrawTreeLayerDelegate : public LayerDelegate {
 public:
  explicit DrawTreeLayerDelegate(const gfx::Rect& layer_bounds)
      : painted_(false), layer_bounds_(layer_bounds) {}

  DrawTreeLayerDelegate(const DrawTreeLayerDelegate&) = delete;
  DrawTreeLayerDelegate& operator=(const DrawTreeLayerDelegate&) = delete;

  ~DrawTreeLayerDelegate() override = default;

  void Reset() {
    painted_ = false;
  }

  bool painted() const { return painted_; }

 private:
  // Overridden from LayerDelegate:
  void OnPaintLayer(const ui::PaintContext& context) override {
    painted_ = true;
    ui::PaintRecorder recorder(context, layer_bounds_.size());
    recorder.canvas()->DrawColor(SK_ColorWHITE);
  }
  void OnDeviceScaleFactorChanged(float old_device_scale_factor,
                                  float new_device_scale_factor) override {}

  bool painted_;
  const gfx::Rect layer_bounds_;
};

// The simplest possible layer delegate. Does nothing.
class NullLayerDelegate : public LayerDelegate {
 public:
  NullLayerDelegate() {}

  NullLayerDelegate(const NullLayerDelegate&) = delete;
  NullLayerDelegate& operator=(const NullLayerDelegate&) = delete;

  ~NullLayerDelegate() override {}

  gfx::Rect invalidation() const { return invalidation_; }

 private:
  gfx::Rect invalidation_;

  // Overridden from LayerDelegate:
  void OnPaintLayer(const ui::PaintContext& context) override {
    invalidation_ = context.InvalidationForTesting();
  }
  void OnDeviceScaleFactorChanged(float old_device_scale_factor,
                                  float new_device_scale_factor) override {}
};

// Remembers if it has been notified.
class TestCompositorObserver : public CompositorObserver {
 public:
  TestCompositorObserver() = default;

  TestCompositorObserver(const TestCompositorObserver&) = delete;
  TestCompositorObserver& operator=(const TestCompositorObserver&) = delete;

  bool committed() const { return committed_; }
  bool notified() const { return started_ && ended_; }

  void Reset() {
    committed_ = false;
    started_ = false;
    ended_ = false;
  }

 private:
  void OnCompositingDidCommit(Compositor* compositor) override {
    committed_ = true;
  }

  void OnCompositingStarted(Compositor* compositor,
                            base::TimeTicks start_time) override {
    started_ = true;
  }

  void OnDidPresentCompositorFrame(
      ui::Compositor* compositor,
      uint32_t frame_token,
      const gfx::PresentationFeedback& feedback) override {
    ended_ = true;
  }

  bool committed_ = false;
  bool started_ = false;
  bool ended_ = false;
};

class TestCompositorAnimationObserver : public CompositorAnimationObserver {
 public:
  explicit TestCompositorAnimationObserver(ui::Compositor* compositor)
      : compositor_(compositor),
        animation_step_count_(0),
        shutdown_(false) {
    DCHECK(compositor_);
    compositor_->AddAnimationObserver(this);
  }

  TestCompositorAnimationObserver(const TestCompositorAnimationObserver&) =
      delete;
  TestCompositorAnimationObserver& operator=(
      const TestCompositorAnimationObserver&) = delete;

  ~TestCompositorAnimationObserver() override {
    if (compositor_)
      compositor_->RemoveAnimationObserver(this);
  }

  size_t animation_step_count() const { return animation_step_count_; }
  bool shutdown() const { return shutdown_; }

 private:
  void OnAnimationStep(base::TimeTicks timestamp) override {
    ++animation_step_count_;
  }

  void OnCompositingShuttingDown(Compositor* compositor) override {
    DCHECK_EQ(compositor_, compositor);
    compositor_->RemoveAnimationObserver(this);
    compositor_ = nullptr;
    shutdown_ = true;
  }

  raw_ptr<ui::Compositor> compositor_;
  size_t animation_step_count_;
  bool shutdown_;
};

// An animation observer that invokes a callback when the animation ends.
class TestCallbackAnimationObserver : public ImplicitAnimationObserver {
 public:
  TestCallbackAnimationObserver() = default;

  void SetCallback(base::OnceClosure callback) {
    callback_ = std::move(callback);
  }

  // ui::ImplicitAnimationObserver overrides:
  void OnImplicitAnimationsCompleted() override {}
  void OnLayerAnimationEnded(LayerAnimationSequence* sequence) override {
    if (callback_)
      std::move(callback_).Run();
  }

 private:
  base::OnceClosure callback_;
};

}  // namespace

TEST_P(LayerWithRealCompositorTest, Draw) {
  std::unique_ptr<Layer> layer =
      CreateColorLayer(SK_ColorRED, gfx::Rect(20, 20, 50, 50));
  DrawTree(layer.get());
}

// Create this hierarchy:
// L1 - red
// +-- L2 - blue
// |   +-- L3 - yellow
// +-- L4 - magenta
//
TEST_P(LayerWithRealCompositorTest, Hierarchy) {
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(20, 20, 400, 400));
  std::unique_ptr<Layer> l2 =
      CreateColorLayer(SK_ColorBLUE, gfx::Rect(10, 10, 350, 350));
  std::unique_ptr<Layer> l3 =
      CreateColorLayer(SK_ColorYELLOW, gfx::Rect(5, 5, 25, 25));
  std::unique_ptr<Layer> l4 =
      CreateColorLayer(SK_ColorMAGENTA, gfx::Rect(300, 300, 100, 100));

  l1->Add(l2.get());
  l1->Add(l4.get());
  l2->Add(l3.get());

  DrawTree(l1.get());
}

class LayerWithDelegateTest
    : public testing::TestWithParam<UiCompositorUsesLayerLists> {
 public:
  LayerWithDelegateTest()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::UI) {}

  LayerWithDelegateTest(const LayerWithDelegateTest&) = delete;
  LayerWithDelegateTest& operator=(const LayerWithDelegateTest&) = delete;

  ~LayerWithDelegateTest() override {}

  static std::string ParamInfoToString(
      ::testing::TestParamInfo<UiCompositorUsesLayerLists> param_info) {
    switch (param_info.param) {
      case UiCompositorUsesLayerLists::ENABLED:
        return "layer_lists_enabled";
      case UiCompositorUsesLayerLists::DISABLED:
        return "layer_lists_disabled";
    }
    NOTREACHED();
  }

  // Overridden from testing::Test:
  void SetUp() override {
    if (GetParam() == UiCompositorUsesLayerLists::ENABLED) {
      feature_list_.InitAndEnableFeature(features::kUiCompositorUsesLayerLists);
    } else {
      feature_list_.InitAndDisableFeature(
          features::kUiCompositorUsesLayerLists);
    }

    const bool enable_pixel_output = false;
    context_factories_ =
        std::make_unique<TestContextFactories>(enable_pixel_output);

    const gfx::Rect host_bounds(1000, 1000);
    compositor_host_.reset(TestCompositorHost::Create(
        host_bounds, context_factories_->GetContextFactory()));
    compositor_host_->Show();
  }

  void TearDown() override {
    compositor_host_.reset();
    context_factories_.reset();
  }

  Compositor* compositor() { return compositor_host_->GetCompositor(); }

  template <typename T>
  std::unique_ptr<T> CreateLayer() {
    return std::make_unique<T>();
  }

  std::unique_ptr<Layer> CreateColorLayer(SkColor color,
                                          const gfx::Rect& bounds) {
    auto layer = std::make_unique<ColoredLayer>(color);
    layer->SetBounds(bounds);
    return layer;
  }

  virtual std::unique_ptr<Layer> CreateLayerNotDrawn(const gfx::Rect& bounds) {
    auto layer = CreateLayer<LayerNotDrawn>();
    layer->SetBounds(bounds);
    return layer;
  }

  void DrawTree(Layer* root) {
    compositor()->SetRootLayer(root);
    Draw();
  }

  // Invalidates the entire contents of the layer.
  void SchedulePaintForLayer(Layer* layer) {
    layer->SchedulePaint(
        gfx::Rect(0, 0, layer->bounds().width(), layer->bounds().height()));
  }

  // Invokes DrawTree on the compositor.
  void Draw() {
    compositor()->ScheduleDraw();
    WaitForDraw();
  }

  void WaitForDraw() {
    DrawWaiterForTest::WaitForCompositingStarted(compositor());
  }

  void WaitForCommit() {
    DrawWaiterForTest::WaitForCommit(compositor());
  }

 private:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestContextFactories> context_factories_;
  std::unique_ptr<TestCompositorHost> compositor_host_;
  base::test::ScopedFeatureList feature_list_;
};

void ReturnMailbox(bool* run, const gpu::SyncToken& sync_token, bool is_lost) {
  *run = true;
}

TEST(LayerStandaloneTest, ReleaseMailboxOnDestruction) {
  auto layer = std::make_unique<LayerWithExternalTexture>();
  bool callback_run = false;

  auto resource = viz::TransferableResource::Make(
      gpu::ClientSharedImage::CreateForTesting(),
      viz::TransferableResource::ResourceSource::kUI, gpu::SyncToken());
  layer->SetTransferableResource(resource,
                                 base::BindOnce(ReturnMailbox, &callback_run),
                                 gfx::Size(10, 10));
  EXPECT_FALSE(callback_run);
  layer.reset();
  EXPECT_TRUE(callback_run);
}

INSTANTIATE_TEST_SUITE_P(All,
                         LayerWithDelegateTest,
                         ::testing::Values(UiCompositorUsesLayerLists::DISABLED,
                                           UiCompositorUsesLayerLists::ENABLED),
                         LayerWithDelegateTest::ParamInfoToString);

// L1
//  +-- L2
TEST_P(LayerWithDelegateTest, ConvertPointToLayer_Simple) {
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(20, 20, 400, 400));
  std::unique_ptr<Layer> l2 =
      CreateColorLayer(SK_ColorBLUE, gfx::Rect(10, 10, 350, 350));
  l1->Add(l2.get());
  DrawTree(l1.get());

  gfx::PointF point1_in_l2_coords(5, 5);
  Layer::ConvertPointToLayer(l2.get(), l1.get(), /*use_target_transform=*/true,
                             &point1_in_l2_coords);
  gfx::PointF point1_in_l1_coords(15, 15);
  EXPECT_EQ(point1_in_l1_coords, point1_in_l2_coords);

  gfx::PointF point2_in_l1_coords(5, 5);
  Layer::ConvertPointToLayer(l1.get(), l2.get(), /*use_target_transform=*/true,
                             &point2_in_l1_coords);
  gfx::PointF point2_in_l2_coords(-5, -5);
  EXPECT_EQ(point2_in_l2_coords, point2_in_l1_coords);
}

// L1
//  +-- L2
//       +-- L3
TEST_P(LayerWithDelegateTest, ConvertPointToLayer_Medium) {
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(20, 20, 400, 400));
  std::unique_ptr<Layer> l2 =
      CreateColorLayer(SK_ColorBLUE, gfx::Rect(10, 10, 350, 350));
  std::unique_ptr<Layer> l3 =
      CreateColorLayer(SK_ColorYELLOW, gfx::Rect(10, 10, 100, 100));
  l1->Add(l2.get());
  l2->Add(l3.get());
  DrawTree(l1.get());

  gfx::PointF point1_in_l3_coords(5, 5);
  Layer::ConvertPointToLayer(l3.get(), l1.get(), /*use_target_transform=*/true,
                             &point1_in_l3_coords);
  gfx::PointF point1_in_l1_coords(25, 25);
  EXPECT_EQ(point1_in_l1_coords, point1_in_l3_coords);

  gfx::PointF point2_in_l1_coords(5, 5);
  Layer::ConvertPointToLayer(l1.get(), l3.get(), /*use_target_transform=*/true,
                             &point2_in_l1_coords);
  gfx::PointF point2_in_l3_coords(-15, -15);
  EXPECT_EQ(point2_in_l3_coords, point2_in_l1_coords);
}

INSTANTIATE_TEST_SUITE_P(All,
                         LayerWithRealCompositorTest,
                         ::testing::Values(UiCompositorUsesLayerLists::DISABLED,
                                           UiCompositorUsesLayerLists::ENABLED),
                         LayerWithRealCompositorTest::ParamInfoToString);

TEST_P(LayerWithRealCompositorTest, Delegate) {
  // This test makes sure that whenever paint happens at a layer, its layer
  // delegate gets the paint, which in this test update its color and
  // |color_index|.
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorBLACK, gfx::Rect(20, 20, 400, 400));
  GetCompositor()->SetRootLayer(l1.get());
  WaitForDraw();

  TestLayerDelegate delegate;
  l1->set_delegate(&delegate);
  delegate.set_layer_bounds(l1->bounds());
  delegate.AddColor(SK_ColorWHITE);
  delegate.AddColor(SK_ColorYELLOW);
  delegate.AddColor(SK_ColorGREEN);

  l1->SchedulePaint(gfx::Rect(0, 0, 400, 400));
  WaitForDraw();
  // Test that paint happened at layer delegate.
  EXPECT_EQ(1, delegate.color_index());

  l1->SchedulePaint(gfx::Rect(10, 10, 200, 200));
  WaitForDraw();
  // Test that paint happened at layer delegate.
  EXPECT_EQ(2, delegate.color_index());

  l1->SchedulePaint(gfx::Rect(5, 5, 50, 50));
  WaitForDraw();
  // Test that paint happened at layer delegate.
  EXPECT_EQ(0, delegate.color_index());
}

TEST_P(LayerWithRealCompositorTest, DrawTree) {
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(20, 20, 400, 400));
  std::unique_ptr<Layer> l2 =
      CreateColorLayer(SK_ColorBLUE, gfx::Rect(10, 10, 350, 350));
  std::unique_ptr<Layer> l3 =
      CreateColorLayer(SK_ColorYELLOW, gfx::Rect(10, 10, 100, 100));
  l1->Add(l2.get());
  l2->Add(l3.get());

  GetCompositor()->SetRootLayer(l1.get());
  WaitForDraw();

  DrawTreeLayerDelegate d1(l1->bounds());
  l1->set_delegate(&d1);
  DrawTreeLayerDelegate d2(l2->bounds());
  l2->set_delegate(&d2);
  DrawTreeLayerDelegate d3(l3->bounds());
  l3->set_delegate(&d3);

  l2->SchedulePaint(gfx::Rect(5, 5, 5, 5));
  WaitForDraw();
  EXPECT_FALSE(d1.painted());
  EXPECT_TRUE(d2.painted());
  EXPECT_FALSE(d3.painted());
}

// Tests that scheduling paint on a layer with a mask does not update the mask.
TEST_P(LayerWithRealCompositorTest, SchedulePaintDoesNotUpdateMask) {
  std::unique_ptr<Layer> layer =
      CreateColorLayer(SK_ColorRED, gfx::Rect(20, 20, 400, 400));
  auto mask_layer = CreateLayer<LayerTextured>();
  mask_layer->SetBounds(gfx::Rect(layer->GetTargetBounds().size()));
  layer->SetMaskLayer(mask_layer.get());

  GetCompositor()->SetRootLayer(layer.get());
  WaitForDraw();

  DrawTreeLayerDelegate d1(layer->bounds());
  layer->set_delegate(&d1);
  DrawTreeLayerDelegate d2(mask_layer->bounds());
  mask_layer->set_delegate(&d2);

  layer->SchedulePaint(gfx::Rect(5, 5, 5, 5));
  WaitForDraw();
  EXPECT_TRUE(d1.painted());
  EXPECT_FALSE(d2.painted());

  // Scheduling paint directly on the mask should update it.
  d1.Reset();
  d2.Reset();
  mask_layer->SchedulePaint(gfx::Rect(5, 5, 5, 5));
  WaitForDraw();
  EXPECT_FALSE(d1.painted());
  EXPECT_TRUE(d2.painted());
}

// Tests no-texture Layers.
// Create this hierarchy:
// L1 - red
// +-- L2 - NO TEXTURE
// |   +-- L3 - yellow
// +-- L4 - magenta
//
TEST_P(LayerWithRealCompositorTest, HierarchyNoTexture) {
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(20, 20, 400, 400));
  std::unique_ptr<Layer> l2 = CreateLayerNotDrawn(gfx::Rect(10, 10, 350, 350));
  std::unique_ptr<Layer> l3 =
      CreateColorLayer(SK_ColorYELLOW, gfx::Rect(5, 5, 25, 25));
  std::unique_ptr<Layer> l4 =
      CreateColorLayer(SK_ColorMAGENTA, gfx::Rect(300, 300, 100, 100));

  l1->Add(l2.get());
  l1->Add(l4.get());
  l2->Add(l3.get());

  GetCompositor()->SetRootLayer(l1.get());
  WaitForDraw();

  DrawTreeLayerDelegate d2(l2->bounds());
  l2->set_delegate(&d2);
  DrawTreeLayerDelegate d3(l3->bounds());
  l3->set_delegate(&d3);

  l2->SchedulePaint(gfx::Rect(5, 5, 5, 5));
  l3->SchedulePaint(gfx::Rect(5, 5, 5, 5));
  WaitForDraw();

  // |d2| should not have received a paint notification since it has no texture.
  EXPECT_FALSE(d2.painted());
  // |d3| should have received a paint notification.
  EXPECT_TRUE(d3.painted());
}

TEST_P(LayerWithDelegateTest, Cloning) {
  auto layer = CreateLayer<LayerSolidColor>();

  gfx::Transform transform;
  transform.Scale(2, 1);
  transform.Translate(10, 5);

  gfx::Rect clip_rect(1, 1, 2, 2);

  gfx::LinearGradient gradient_mask(45);
  gradient_mask.AddStep(.5, 50);

  cc::FilterOperation::Matrix color_matrix({
      0, 0, 1, 2, 2, 0, 1, 9, 7, 3, 0, 7, 0, 2, 0, 0, 0, 0, 1, 4,
  });

  constexpr float initial_sepia_amount = 0.1973f;
  constexpr float initial_hue_amount = 180.0f;

  layer->SetTransform(transform);
  layer->SetColor(SkColors::kRed);
  layer->SetLayerInverted(true);
  layer->SetBackgroundInverted(true);
  layer->SetLayerSepia(initial_sepia_amount);
  layer->SetLayerHueRotation(initial_hue_amount);
  layer->SetLayerCustomColorMatrix(color_matrix);
  layer->SetClipRect(clip_rect);
  layer->SetRoundedCornerRadius({1, 2, 4, 5});
  layer->SetGradientMask(gradient_mask);
  layer->SetIsFastRoundedCorner(true);
  layer->SetSubtreeCaptureId(viz::SubtreeCaptureId(base::Token(0u, 1u)));

  auto clone = layer->Clone();

  // Cloning preserves layer state.
  EXPECT_EQ(transform, clone->GetTargetTransform());
  EXPECT_EQ(SkColors::kRed, clone->AsSolidColor()->background_color());
  EXPECT_EQ(SkColors::kRed, clone->AsSolidColor()->GetTargetColor());
  EXPECT_TRUE(clone->layer_inverted());
  EXPECT_TRUE(clone->background_inverted());
  EXPECT_FLOAT_EQ(initial_sepia_amount, clone->layer_sepia());
  EXPECT_FLOAT_EQ(initial_hue_amount, clone->layer_hue_rotation());
  EXPECT_TRUE(clone->LayerHasCustomColorMatrix());
  EXPECT_EQ(*(clone->GetLayerCustomColorMatrix()), color_matrix);
  EXPECT_EQ(clip_rect, clone->clip_rect());
  EXPECT_EQ(layer->rounded_corner_radii(), clone->rounded_corner_radii());
  EXPECT_EQ(layer->gradient_mask(), clone->gradient_mask());
  EXPECT_EQ(layer->is_fast_rounded_corner(), clone->is_fast_rounded_corner());

  // However, the SubtreeCaptureId is not cloned.
  EXPECT_TRUE(layer->GetSubtreeCaptureId().is_valid());
  EXPECT_FALSE(clone->GetSubtreeCaptureId().is_valid());

  constexpr float new_layer_sepia = 0.1965f;
  constexpr float new_layer_hue_rotation = 42.0f;

  layer->SetTransform(gfx::Transform());
  layer->SetColor(SkColors::kGreen);
  layer->SetLayerInverted(false);
  layer->SetBackgroundInverted(false);
  layer->SetLayerSepia(new_layer_sepia);
  layer->SetLayerHueRotation(new_layer_hue_rotation);
  layer->ClearLayerCustomColorMatrix();
  layer->SetClipRect(gfx::Rect(10, 10, 10, 10));
  layer->SetIsFastRoundedCorner(false);
  layer->SetRoundedCornerRadius({3, 6, 9, 12});

  gradient_mask.set_angle(90);
  gradient_mask.AddStep(.9, 30);
  layer->SetGradientMask(gradient_mask);

  // The clone is an independent copy, so state changes do not propagate.
  EXPECT_EQ(transform, clone->GetTargetTransform());
  EXPECT_EQ(SkColors::kRed, clone->AsSolidColor()->background_color());
  EXPECT_EQ(SkColors::kRed, clone->AsSolidColor()->GetTargetColor());
  EXPECT_TRUE(clone->layer_inverted());
  EXPECT_TRUE(clone->background_inverted());
  EXPECT_FLOAT_EQ(initial_sepia_amount, clone->layer_sepia());
  EXPECT_FLOAT_EQ(initial_hue_amount, clone->layer_hue_rotation());
  EXPECT_TRUE(clone->LayerHasCustomColorMatrix());
  EXPECT_EQ(*(clone->GetLayerCustomColorMatrix()), color_matrix);
  EXPECT_EQ(clip_rect, clone->clip_rect());
  EXPECT_FALSE(layer->is_fast_rounded_corner());
  EXPECT_TRUE(clone->is_fast_rounded_corner());
  EXPECT_NE(layer->rounded_corner_radii(), clone->rounded_corner_radii());
  EXPECT_NE(layer->gradient_mask(), clone->gradient_mask());

  layer->SetColor(SkColors::kTransparent);

  // Color and opaqueness targets should be preserved during cloning, even after
  // switching away from solid color content.
  ui::LayerTestApi layer_test_api(layer.get());
  ASSERT_TRUE(layer_test_api.SwitchToSolidColorLayer());

  clone = layer->Clone();

  // The clone is a copy of the latest state.
  EXPECT_TRUE(clone->GetTargetTransform().IsIdentity());
  EXPECT_EQ(SkColors::kTransparent, clone->AsSolidColor()->background_color());
  EXPECT_EQ(SkColors::kTransparent, clone->AsSolidColor()->GetTargetColor());
  EXPECT_FALSE(clone->layer_inverted());
  EXPECT_FLOAT_EQ(new_layer_sepia, clone->layer_sepia());
  EXPECT_FLOAT_EQ(new_layer_hue_rotation, clone->layer_hue_rotation());
  EXPECT_FALSE(clone->LayerHasCustomColorMatrix());
  EXPECT_FALSE(clone->fills_bounds_opaquely());
}

TEST_P(LayerWithDelegateTest, Cloning_AnimationTargets) {
  auto layer = CreateLayer<LayerSolidColor>();
  layer->SetVisible(true);
  layer->SetOpacity(1.0f);
  layer->SetColor(SkColors::kRed);

  ScopedLayerAnimationSettings settings(layer->GetAnimator());
  layer->SetVisible(false);
  layer->SetOpacity(0.0f);
  layer->SetColor(SkColors::kGreen);

  EXPECT_TRUE(layer->visible());
  EXPECT_EQ(1.0f, layer->opacity());
  EXPECT_EQ(SkColors::kRed, layer->background_color());

  auto clone = layer->Clone();

  // Cloning copies animation targets.
  EXPECT_FALSE(clone->visible());
  EXPECT_EQ(0.0f, clone->opacity());
  EXPECT_EQ(SkColors::kGreen, clone->AsSolidColor()->background_color());
}

TEST_P(LayerWithDelegateTest, CloneWithCacheRenderSurface) {
  auto layer = CreateLayer<LayerSolidColor>();
  ui::LayerTestApi layer_test_api(layer.get());
  EXPECT_FALSE(layer_test_api.cc_layer()->cache_render_surface());

  {
    ScopedCacheRenderSurfaceLock lock(layer.get());
    EXPECT_TRUE(layer_test_api.cc_layer()->cache_render_surface());

    auto clone = layer->Clone();
    // Cloning should not preserve cache_render_surface flag.
    ui::LayerTestApi clone_test_api(clone.get());
    EXPECT_FALSE(clone_test_api.cc_layer()->cache_render_surface());
  }

  EXPECT_FALSE(layer_test_api.cc_layer()->cache_render_surface());
}

TEST_P(LayerWithDelegateTest, CloneDamagedRegion) {
  auto layer = CreateLayer<LayerTextured>();
  ui::LayerTestApi layer_test_api(layer.get());

  // Set a delegate so that the damage region is accumulated.
  DrawTreeLayerDelegate delegate(gfx::Rect(0, 0, 10, 10));
  layer->set_delegate(&delegate);

  cc::Region damaged_region;
  damaged_region.Union(gfx::Rect(10, 10, 5, 5));
  damaged_region.Union(gfx::Rect(20, 20, 7, 7));

  for (auto rect : damaged_region)
    layer->SchedulePaint(rect);

  ASSERT_EQ(damaged_region, layer_test_api.damaged_region());

  auto clone = layer->Clone();
  ui::LayerTestApi clone_test_api(clone.get());
  EXPECT_EQ(damaged_region, clone_test_api.damaged_region());
}

TEST_P(LayerWithDelegateTest, Mirroring) {
  auto root = CreateLayerNotDrawn(gfx::Rect(0, 0, 100, 100));
  auto child = CreateLayer<LayerTextured>();

  const gfx::Rect bounds(0, 0, 50, 50);
  child->SetBounds(bounds);
  child->SetVisible(true);

  DrawTreeLayerDelegate delegate(child->bounds());
  child->set_delegate(&delegate);

  const auto mirror1 = child->Mirror();

  // Bounds and visibility are preserved.
  EXPECT_EQ(bounds, mirror1->bounds());
  EXPECT_TRUE(mirror1->visible());

  root->Add(child.get());
  root->Add(mirror1.get());

  DrawTree(root.get());
  EXPECT_TRUE(delegate.painted());
  delegate.Reset();

  // Both layers should be clean.
  ui::LayerTestApi child_test_api(child.get());
  EXPECT_TRUE(child_test_api.damaged_region().IsEmpty());
  ui::LayerTestApi mirror1_test_api(mirror1.get());
  EXPECT_TRUE(mirror1_test_api.damaged_region().IsEmpty());

  const gfx::Rect damaged_rect(10, 10, 20, 20);
  EXPECT_TRUE(child->SchedulePaint(damaged_rect));
  EXPECT_EQ(damaged_rect, child_test_api.damaged_region().bounds());

  DrawTree(root.get());
  EXPECT_TRUE(delegate.painted());
  delegate.Reset();

  // Damage should be propagated to the mirror.
  EXPECT_EQ(damaged_rect, mirror1_test_api.damaged_region().bounds());
  EXPECT_TRUE(child_test_api.damaged_region().IsEmpty());

  DrawTree(root.get());
  EXPECT_TRUE(delegate.painted());

  // Mirror should be clean.
  EXPECT_TRUE(mirror1_test_api.damaged_region().IsEmpty());

  const auto mirror2 = child->Mirror();
  root->Add(mirror2.get());

  // Bounds are not synchronized by default.
  const gfx::Rect new_bounds(10, 10, 10, 10);
  child->SetBounds(new_bounds);
  EXPECT_EQ(bounds, mirror1->bounds());
  EXPECT_EQ(bounds, mirror2->bounds());
  child->SetBounds(bounds);

  // Bounds should be synchronized only for the mirror layer that requested it.
  auto mirror3 = child->Mirror({.sync_bounds = true});
  root->Add(mirror3.get());
  child->SetBounds(new_bounds);
  EXPECT_EQ(bounds, mirror1->bounds());
  EXPECT_EQ(bounds, mirror2->bounds());
  EXPECT_EQ(new_bounds, mirror3->bounds());

  // Check for rounded corner mirror behavior
  EXPECT_TRUE(mirror1->rounded_corner_radii().IsEmpty());
  EXPECT_FALSE(mirror1->is_fast_rounded_corner());
  constexpr gfx::RoundedCornersF kCornerRadii(2, 3, 4, 5);
  child->SetRoundedCornerRadius(kCornerRadii);
  child->SetIsFastRoundedCorner(true);
  EXPECT_EQ(kCornerRadii, mirror1->rounded_corner_radii());
  EXPECT_TRUE(mirror1->is_fast_rounded_corner());

  EXPECT_TRUE(child_test_api.ContainsMirror(mirror1.get()));
  EXPECT_TRUE(child_test_api.ContainsMirror(mirror2.get()));
  EXPECT_TRUE(child_test_api.ContainsMirror(mirror3.get()));
  EXPECT_FALSE(child_test_api.ContainsMirror(root.get()));
}

// Tests for SurfaceLayer cloning and mirroring. This tests certain properties
// are preserved.
TEST_P(LayerWithDelegateTest, SurfaceLayerCloneAndMirror) {
  const viz::FrameSinkId arbitrary_frame_sink(1, 1);
  viz::ParentLocalSurfaceIdAllocator allocator;
  auto layer = CreateLayer<LayerSurface>();
  ui::LayerTestApi layer_test_api(layer.get());
  layer->SetFallbackBackgroundColor(SkColors::kRed);

  allocator.GenerateId();
  viz::LocalSurfaceId local_surface_id = allocator.GetCurrentLocalSurfaceId();
  viz::SurfaceId surface_id_one(arbitrary_frame_sink, local_surface_id);
  layer->SetShowSurface(surface_id_one, gfx::Size(10, 10),
                        cc::DeadlinePolicy::UseDefaultDeadline(), false);
  EXPECT_FALSE(layer->StretchContentToFillBounds());

  {
    auto clone = layer->Clone();
    ui::LayerTestApi clone_test_api(clone.get());
    EXPECT_FALSE(clone->AsSurface()->StretchContentToFillBounds());
    EXPECT_EQ(SkColors::kRed, clone->AsSurface()->GetFallbackBackgroundColor());
    EXPECT_EQ(SkColors::kRed, clone_test_api.cc_layer()->background_color());

    auto mirror = layer->Mirror();
    ui::LayerTestApi mirror_test_api(mirror.get());
    EXPECT_FALSE(mirror->AsSurface()->StretchContentToFillBounds());
    EXPECT_EQ(SkColors::kRed,
              mirror->AsSurface()->GetFallbackBackgroundColor());
    EXPECT_EQ(SkColors::kRed, mirror_test_api.cc_layer()->background_color());

    // Background color updates propagate to the mirror, but not to the clone.
    layer->SetFallbackBackgroundColor(SkColors::kGreen);
    EXPECT_EQ(SkColors::kGreen, layer->GetFallbackBackgroundColor());
    EXPECT_EQ(SkColors::kGreen,
              mirror->AsSurface()->GetFallbackBackgroundColor());
    EXPECT_EQ(SkColors::kGreen, mirror_test_api.cc_layer()->background_color());
    EXPECT_EQ(SkColors::kRed, clone->AsSurface()->GetFallbackBackgroundColor());
  }

  allocator.GenerateId();
  local_surface_id = allocator.GetCurrentLocalSurfaceId();
  viz::SurfaceId surface_id_two(arbitrary_frame_sink, local_surface_id);
  layer->SetShowSurface(surface_id_two, gfx::Size(10, 10),
                        cc::DeadlinePolicy::UseDefaultDeadline(), true);
  EXPECT_TRUE(layer->StretchContentToFillBounds());

  {
    auto clone = layer->Clone();
    ui::LayerTestApi clone_test_api(clone.get());
    EXPECT_TRUE(clone->AsSurface()->StretchContentToFillBounds());
    EXPECT_EQ(SkColors::kGreen,
              clone->AsSurface()->GetFallbackBackgroundColor());
    EXPECT_EQ(SkColors::kGreen, clone_test_api.cc_layer()->background_color());

    auto mirror = layer->Mirror();
    ui::LayerTestApi mirror_test_api(mirror.get());
    EXPECT_TRUE(mirror->AsSurface()->StretchContentToFillBounds());
    EXPECT_EQ(SkColors::kGreen,
              mirror->AsSurface()->GetFallbackBackgroundColor());
    EXPECT_EQ(SkColors::kGreen, mirror_test_api.cc_layer()->background_color());
  }
}

class LayerWithNullDelegateTest : public LayerWithDelegateTest {
 public:
  LayerWithNullDelegateTest() = default;

  LayerWithNullDelegateTest(const LayerWithNullDelegateTest&) = delete;
  LayerWithNullDelegateTest& operator=(const LayerWithNullDelegateTest&) =
      delete;

  ~LayerWithNullDelegateTest() override {}

  void SetUp() override {
    LayerWithDelegateTest::SetUp();
    default_layer_delegate_ = std::make_unique<NullLayerDelegate>();
  }

  template <typename T>
  std::unique_ptr<T> CreateLayer() {
    auto layer = std::make_unique<T>();
    layer->set_delegate(default_layer_delegate_.get());
    return layer;
  }

  std::unique_ptr<LayerTextured> CreateTextureRootLayer(
      const gfx::Rect& bounds) {
    auto layer = CreateTextureLayer(bounds);
    compositor()->SetRootLayer(layer.get());
    return layer;
  }

  std::unique_ptr<LayerTextured> CreateTextureLayer(const gfx::Rect& bounds) {
    auto layer = CreateLayer<LayerTextured>();
    layer->SetBounds(bounds);
    return layer;
  }

  std::unique_ptr<Layer> CreateLayerNotDrawn(const gfx::Rect& bounds) override {
    auto layer = CreateLayer<LayerNotDrawn>();
    layer->SetBounds(bounds);
    return layer;
  }

  gfx::Rect LastInvalidation() const {
    return default_layer_delegate_->invalidation();
  }

 private:
  std::unique_ptr<NullLayerDelegate> default_layer_delegate_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         LayerWithNullDelegateTest,
                         testing::Values(UiCompositorUsesLayerLists::ENABLED,
                                         UiCompositorUsesLayerLists::DISABLED),
                         LayerWithDelegateTest::ParamInfoToString);

TEST_P(LayerWithNullDelegateTest, LayerContentOpaqueness) {
  auto layer = CreateLayer<LayerTextured>();

  ui::LayerTestApi layer_test_api(layer.get());
  EXPECT_EQ(layer_test_api.cc_layer()->background_color(),
            SkColors::kTransparent);
  EXPECT_EQ(layer_test_api.cc_layer()->SafeOpaqueBackgroundColor(),
            SkColors::kWhite);
  EXPECT_TRUE(layer->fills_bounds_opaquely());
  EXPECT_TRUE(layer_test_api.cc_layer()->contents_opaque());

  layer->SetFillsBoundsOpaquely(false);
  EXPECT_EQ(layer_test_api.cc_layer()->background_color(),
            SkColors::kTransparent);
  EXPECT_EQ(layer_test_api.cc_layer()->SafeOpaqueBackgroundColor(),
            SkColors::kTransparent);
  EXPECT_FALSE(layer->fills_bounds_opaquely());
  EXPECT_FALSE(layer_test_api.cc_layer()->contents_opaque());
}

TEST_P(LayerWithNullDelegateTest, LayerContentOpaqueness_SolidColor) {
  // For LAYER_SOLID_COLOR, the background color dictates content opaqueness.
  auto layer = CreateLayer<LayerSolidColor>();
  ui::LayerTestApi layer_test_api(layer.get());

  // The default background color is transparent.
  EXPECT_EQ(layer_test_api.cc_layer()->background_color(),
            SkColors::kTransparent);
  EXPECT_EQ(layer_test_api.cc_layer()->SafeOpaqueBackgroundColor(),
            SkColors::kTransparent);
  EXPECT_FALSE(layer->fills_bounds_opaquely());
  EXPECT_FALSE(layer_test_api.cc_layer()->contents_opaque());

  // SetFillsBoundsOpaquely is a no-op for LayerSolidColor.
  layer->SetFillsBoundsOpaquely(true);
  EXPECT_FALSE(layer->fills_bounds_opaquely());
  EXPECT_FALSE(layer_test_api.cc_layer()->contents_opaque());

  // Set an opaque color.
  layer->SetColor(SkColors::kRed);
  EXPECT_EQ(layer_test_api.cc_layer()->background_color(), SkColors::kRed);
  EXPECT_EQ(layer_test_api.cc_layer()->SafeOpaqueBackgroundColor(),
            SkColors::kRed);
  EXPECT_TRUE(layer->fills_bounds_opaquely());
  EXPECT_TRUE(layer_test_api.cc_layer()->contents_opaque());

  layer->SetFillsBoundsOpaquely(false);
  EXPECT_TRUE(layer->fills_bounds_opaquely());
  EXPECT_TRUE(layer_test_api.cc_layer()->contents_opaque());

  // Set color with alpha.
  const SkColor4f color_with_alpha =
      SkColor4f::FromColor(SkColorSetARGB(100, 255, 0, 0));
  layer->SetColor(color_with_alpha);
  EXPECT_EQ(layer_test_api.cc_layer()->background_color(), color_with_alpha);
  EXPECT_EQ(layer_test_api.cc_layer()->SafeOpaqueBackgroundColor(),
            color_with_alpha);
  EXPECT_FALSE(layer->fills_bounds_opaquely());
  EXPECT_FALSE(layer_test_api.cc_layer()->contents_opaque());
}

TEST_P(LayerWithNullDelegateTest, SwitchLayerPreservesCCLayerState) {
  auto l1 = CreateLayer<LayerSolidColor>();
  l1->SetVisible(false);
  l1->SetBounds(gfx::Rect(4, 5));

  constexpr gfx::RoundedCornersF kCornerRadii(1, 2, 3, 4);
  l1->SetRoundedCornerRadius(kCornerRadii);
  l1->SetIsFastRoundedCorner(true);
  l1->SetColor(SkColors::kBlack);
  constexpr viz::SubtreeCaptureId kSubtreeCaptureId(base::Token(0u, 22u));
  l1->SetSubtreeCaptureId(kSubtreeCaptureId);
  gfx::LinearGradient gradient_mask(45);
  gradient_mask.AddStep(.5, 50);
  l1->SetGradientMask(gradient_mask);

  ui::LayerTestApi l1_test_api(l1.get());
  EXPECT_EQ(gfx::Point3F(), l1_test_api.cc_layer()->transform_origin());
  EXPECT_TRUE(l1_test_api.cc_layer()->draws_content());
  EXPECT_TRUE(l1_test_api.cc_layer()->contents_opaque());
  EXPECT_EQ(l1_test_api.cc_layer()->background_color(), SkColors::kBlack);
  EXPECT_TRUE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_EQ(gfx::Size(4, 5), l1_test_api.cc_layer()->bounds());
  EXPECT_TRUE(l1_test_api.cc_layer()->HasRoundedCorner());
  EXPECT_EQ(l1_test_api.cc_layer()->corner_radii(), kCornerRadii);
  EXPECT_TRUE(l1_test_api.cc_layer()->is_fast_rounded_corner());
  EXPECT_EQ(kSubtreeCaptureId, l1_test_api.cc_layer()->subtree_capture_id());
  EXPECT_EQ(kSubtreeCaptureId, l1->GetSubtreeCaptureId());
  EXPECT_TRUE(l1_test_api.cc_layer()->HasGradientMask());
  EXPECT_EQ(l1_test_api.cc_layer()->gradient_mask(), gradient_mask);

  cc::Layer* before_layer = l1_test_api.cc_layer();

  EXPECT_TRUE(l1_test_api.SwitchToSolidColorLayer());

  EXPECT_NE(before_layer, l1_test_api.cc_layer());

  EXPECT_EQ(gfx::Point3F(), l1_test_api.cc_layer()->transform_origin());
  EXPECT_TRUE(l1_test_api.cc_layer()->draws_content());
  EXPECT_TRUE(l1_test_api.cc_layer()->contents_opaque());
  EXPECT_EQ(l1_test_api.cc_layer()->background_color(), SkColors::kBlack);
  EXPECT_TRUE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_EQ(gfx::Size(4, 5), l1_test_api.cc_layer()->bounds());
  EXPECT_TRUE(l1_test_api.cc_layer()->HasRoundedCorner());
  EXPECT_EQ(l1_test_api.cc_layer()->corner_radii(), kCornerRadii);
  EXPECT_TRUE(l1_test_api.cc_layer()->is_fast_rounded_corner());
  EXPECT_EQ(kSubtreeCaptureId, l1_test_api.cc_layer()->subtree_capture_id());
  EXPECT_EQ(kSubtreeCaptureId, l1->GetSubtreeCaptureId());
  EXPECT_TRUE(l1_test_api.cc_layer()->HasGradientMask());
  EXPECT_EQ(gradient_mask, l1_test_api.cc_layer()->gradient_mask());
}

// Various visible/drawn assertions.
TEST_P(LayerWithNullDelegateTest, Visibility) {
  auto l1 = std::make_unique<LayerTextured>();
  auto l2 = std::make_unique<LayerTextured>();
  auto l3 = std::make_unique<LayerTextured>();
  l1->Add(l2.get());
  l2->Add(l3.get());

  NullLayerDelegate delegate;
  l1->set_delegate(&delegate);
  l2->set_delegate(&delegate);
  l3->set_delegate(&delegate);

  // Layers should initially be drawn.
  EXPECT_TRUE(l1->IsVisible());
  EXPECT_TRUE(l2->IsVisible());
  EXPECT_TRUE(l3->IsVisible());
  ui::LayerTestApi l1_test_api(l1.get());
  EXPECT_FALSE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  ui::LayerTestApi l2_test_api(l2.get());
  EXPECT_FALSE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  ui::LayerTestApi l3_test_api(l3.get());
  EXPECT_FALSE(l3_test_api.cc_layer()->hide_layer_and_subtree());

  compositor()->SetRootLayer(l1.get());

  Draw();

  l1->SetVisible(false);
  EXPECT_FALSE(l1->IsVisible());
  EXPECT_FALSE(l2->IsVisible());
  EXPECT_FALSE(l3->IsVisible());
  EXPECT_TRUE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l3_test_api.cc_layer()->hide_layer_and_subtree());

  l3->SetVisible(false);
  EXPECT_FALSE(l1->IsVisible());
  EXPECT_FALSE(l2->IsVisible());
  EXPECT_FALSE(l3->IsVisible());
  EXPECT_TRUE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_TRUE(l3_test_api.cc_layer()->hide_layer_and_subtree());

  l1->SetVisible(true);
  EXPECT_TRUE(l1->IsVisible());
  EXPECT_TRUE(l2->IsVisible());
  EXPECT_FALSE(l3->IsVisible());
  EXPECT_FALSE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_TRUE(l3_test_api.cc_layer()->hide_layer_and_subtree());
}

// Various visible/drawn assertions.
TEST_P(LayerWithNullDelegateTest, MirroringVisibility) {
  auto l1 = std::make_unique<LayerTextured>();
  auto l2 = std::make_unique<LayerTextured>();
  std::unique_ptr<Layer> l2_mirror = l2->Mirror();
  l1->Add(l2.get());
  l1->Add(l2_mirror.get());

  NullLayerDelegate delegate;
  l1->set_delegate(&delegate);
  l2->set_delegate(&delegate);
  l2_mirror->set_delegate(&delegate);

  // Layers should initially be drawn.
  EXPECT_TRUE(l1->IsVisible());
  EXPECT_TRUE(l2->IsVisible());
  EXPECT_TRUE(l2_mirror->IsVisible());
  ui::LayerTestApi l1_test_api(l1.get());
  EXPECT_FALSE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  ui::LayerTestApi l2_test_api(l2.get());
  EXPECT_FALSE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  ui::LayerTestApi l2_mirror_test_api(l2_mirror.get());
  EXPECT_FALSE(l2_mirror_test_api.cc_layer()->hide_layer_and_subtree());

  compositor()->SetRootLayer(l1.get());

  Draw();

  // Hiding the root layer should hide that specific layer and its subtree.
  l1->SetVisible(false);

  // Since the entire subtree is hidden, no layer should be drawn.
  EXPECT_FALSE(l1->IsVisible());
  EXPECT_FALSE(l2->IsVisible());
  EXPECT_FALSE(l2_mirror->IsVisible());

  // The visibitily property for the subtree is rooted at |l1|.
  EXPECT_TRUE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_mirror_test_api.cc_layer()->hide_layer_and_subtree());

  // Hiding |l2| should also set the visibility on its mirror layer. In this
  // case the visibility of |l2| will be mirrored by |l2_mirror|.
  l2->SetVisible(false);

  // None of the layers are drawn since the visibility is false at every node.
  EXPECT_FALSE(l1->IsVisible());
  EXPECT_FALSE(l2->IsVisible());
  EXPECT_FALSE(l2_mirror->IsVisible());

  // Visibility property is set on every node and hence their subtree is also
  // hidden.
  EXPECT_TRUE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_TRUE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_TRUE(l2_mirror_test_api.cc_layer()->hide_layer_and_subtree());

  // Setting visibility on the root layer should make that layer visible and its
  // subtree ready for visibility.
  l1->SetVisible(true);
  EXPECT_TRUE(l1->IsVisible());
  EXPECT_FALSE(l2->IsVisible());
  EXPECT_FALSE(l2_mirror->IsVisible());
  EXPECT_FALSE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_TRUE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_TRUE(l2_mirror_test_api.cc_layer()->hide_layer_and_subtree());

  // Setting visibility on the mirrored layer should not effect its source
  // layer.
  l2_mirror->SetVisible(true);
  EXPECT_TRUE(l1->IsVisible());
  EXPECT_FALSE(l2->IsVisible());
  EXPECT_TRUE(l2_mirror->IsVisible());
  EXPECT_FALSE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_TRUE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_mirror_test_api.cc_layer()->hide_layer_and_subtree());

  // Setting visibility on the source layer should keep the mirror layer in
  // sync and not cause any invalid state.
  l2->SetVisible(true);
  EXPECT_TRUE(l1->IsVisible());
  EXPECT_TRUE(l2->IsVisible());
  EXPECT_TRUE(l2_mirror->IsVisible());
  EXPECT_FALSE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_mirror_test_api.cc_layer()->hide_layer_and_subtree());

  // Setting visibility on the mirrored layer should not effect its source
  // layer.
  l2_mirror->SetVisible(false);
  EXPECT_TRUE(l1->IsVisible());
  EXPECT_TRUE(l2->IsVisible());
  EXPECT_FALSE(l2_mirror->IsVisible());
  EXPECT_FALSE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_TRUE(l2_mirror_test_api.cc_layer()->hide_layer_and_subtree());

  // Setting source layer's visibility to true should update the mirror layer
  // even if the source layer did not change in the process.
  l2->SetVisible(true);
  EXPECT_TRUE(l1->IsVisible());
  EXPECT_TRUE(l2->IsVisible());
  EXPECT_TRUE(l2_mirror->IsVisible());
  EXPECT_FALSE(l1_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_FALSE(l2_mirror_test_api.cc_layer()->hide_layer_and_subtree());

  // Disable visibility sync on the mirrored layer. Changes in |l2|'s visibility
  // shouldn't affect the visibility of |l2_mirror_no_sync|.
  auto l2_mirror_no_sync =
      l2->Mirror({.sync_visibility = false, .sync_rounded_corners = false});
  l1->Add(l2_mirror_no_sync.get());
  l2_mirror_no_sync->SetVisible(true);
  l2->SetVisible(false);
  EXPECT_FALSE(l2->IsVisible());
  EXPECT_TRUE(l2_test_api.cc_layer()->hide_layer_and_subtree());
  EXPECT_TRUE(l2_mirror_no_sync->IsVisible());
  ui::LayerTestApi l2_mirror_no_sync_test_api(l2_mirror_no_sync.get());
  EXPECT_FALSE(l2_mirror_no_sync_test_api.cc_layer()->hide_layer_and_subtree());
}

TEST_P(LayerWithDelegateTest, RoundedCorner) {
  gfx::Rect layer_bounds(10, 20, 100, 100);
  constexpr gfx::RoundedCornersF kRadii(5, 10, 15, 20);
  auto layer = std::make_unique<LayerTextured>();

  NullLayerDelegate delegate;
  layer->set_delegate(&delegate);
  layer->SetVisible(true);
  layer->SetBounds(layer_bounds);
  layer->SetMasksToBounds(true);

  compositor()->SetRootLayer(layer.get());
  Draw();

  EXPECT_TRUE(layer->rounded_corner_radii().IsEmpty());

  // Setting a rounded corner radius should set an rrect with bounds same as the
  // layer.
  layer->SetRoundedCornerRadius(kRadii);
  EXPECT_EQ(kRadii, layer->rounded_corner_radii());
}

TEST_P(LayerWithDelegateTest, GradientMask) {
  gfx::Rect layer_bounds(10, 20, 100, 100);
  gfx::LinearGradient gradient_mask;
  gradient_mask.AddStep(.5, 50);

  auto layer = std::make_unique<LayerTextured>();

  NullLayerDelegate delegate;
  layer->set_delegate(&delegate);
  layer->SetVisible(true);
  layer->SetBounds(layer_bounds);

  compositor()->SetRootLayer(layer.get());
  Draw();

  EXPECT_TRUE(layer->rounded_corner_radii().IsEmpty());

  // Setting a rounded corner radius should set an rrect with bounds same as the
  // layer.
  layer->SetGradientMask(gradient_mask);
  EXPECT_EQ(gradient_mask, layer->gradient_mask());
}

// Checks that stacking-related methods behave as advertised.
TEST_P(LayerWithNullDelegateTest, Stacking) {
  auto root = std::make_unique<LayerNotDrawn>();
  auto l1 = std::make_unique<LayerTextured>();
  auto l2 = std::make_unique<LayerTextured>();
  auto l3 = std::make_unique<LayerTextured>();
  l1->SetName("1");
  l2->SetName("2");
  l3->SetName("3");
  root->Add(l3.get());
  root->Add(l2.get());
  root->Add(l1.get());

  // Layers' children are stored in bottom-to-top order.
  EXPECT_EQ("3 2 1", test::ChildLayerNamesAsString(*root.get()));

  root->StackAtTop(l3.get());
  EXPECT_EQ("2 1 3", test::ChildLayerNamesAsString(*root.get()));

  root->StackAtTop(l1.get());
  EXPECT_EQ("2 3 1", test::ChildLayerNamesAsString(*root.get()));

  root->StackAtTop(l1.get());
  EXPECT_EQ("2 3 1", test::ChildLayerNamesAsString(*root.get()));

  root->StackAbove(l2.get(), l3.get());
  EXPECT_EQ("3 2 1", test::ChildLayerNamesAsString(*root.get()));

  root->StackAbove(l1.get(), l3.get());
  EXPECT_EQ("3 1 2", test::ChildLayerNamesAsString(*root.get()));

  root->StackAbove(l2.get(), l1.get());
  EXPECT_EQ("3 1 2", test::ChildLayerNamesAsString(*root.get()));

  root->StackAtBottom(l2.get());
  EXPECT_EQ("2 3 1", test::ChildLayerNamesAsString(*root.get()));

  root->StackAtBottom(l3.get());
  EXPECT_EQ("3 2 1", test::ChildLayerNamesAsString(*root.get()));

  root->StackAtBottom(l3.get());
  EXPECT_EQ("3 2 1", test::ChildLayerNamesAsString(*root.get()));

  root->StackBelow(l2.get(), l3.get());
  EXPECT_EQ("2 3 1", test::ChildLayerNamesAsString(*root.get()));

  root->StackBelow(l1.get(), l3.get());
  EXPECT_EQ("2 1 3", test::ChildLayerNamesAsString(*root.get()));

  root->StackBelow(l3.get(), l2.get());
  EXPECT_EQ("3 2 1", test::ChildLayerNamesAsString(*root.get()));

  root->StackBelow(l3.get(), l2.get());
  EXPECT_EQ("3 2 1", test::ChildLayerNamesAsString(*root.get()));

  root->StackBelow(l3.get(), l1.get());
  EXPECT_EQ("2 3 1", test::ChildLayerNamesAsString(*root.get()));

  std::vector<Layer*> child_bottom_stack;
  child_bottom_stack.emplace_back(l1.get());
  root->StackChildrenAtBottom(child_bottom_stack);
  EXPECT_EQ("1 2 3", test::ChildLayerNamesAsString(*root.get()));

  child_bottom_stack.clear();
  child_bottom_stack.emplace_back(l3.get());
  child_bottom_stack.emplace_back(l2.get());
  root->StackChildrenAtBottom(child_bottom_stack);
  EXPECT_EQ("3 2 1", test::ChildLayerNamesAsString(*root.get()));

  child_bottom_stack.clear();
  child_bottom_stack.emplace_back(l2.get());
  child_bottom_stack.emplace_back(l1.get());
  root->StackChildrenAtBottom(child_bottom_stack);
  EXPECT_EQ("2 1 3", test::ChildLayerNamesAsString(*root.get()));

  child_bottom_stack.clear();
  child_bottom_stack.emplace_back(l3.get());
  child_bottom_stack.emplace_back(l1.get());
  child_bottom_stack.emplace_back(l2.get());
  root->StackChildrenAtBottom(child_bottom_stack);
  EXPECT_EQ("3 1 2", test::ChildLayerNamesAsString(*root.get()));

  child_bottom_stack.clear();
  root->StackChildrenAtBottom(child_bottom_stack);
  EXPECT_EQ("3 1 2", test::ChildLayerNamesAsString(*root.get()));
}

TEST_P(LayerWithNullDelegateTest, StackChildrenAtBottomWithMaskLayer) {
  auto root = std::make_unique<LayerNotDrawn>();
  auto l1 = std::make_unique<LayerTextured>();
  auto l2 = std::make_unique<LayerTextured>();
  auto mask = std::make_unique<LayerTextured>();
  l1->SetName("1");
  l2->SetName("2");
  root->Add(l1.get());
  root->Add(l2.get());
  root->SetMaskLayer(mask.get());

  EXPECT_EQ("1 2", test::ChildLayerNamesAsString(*root.get()));
  EXPECT_EQ(mask.get(), root->layer_mask_layer());
  LayerTestApi root_test_api(root.get());
  EXPECT_EQ(mask->content_layer(), root_test_api.cc_layer()->mask_layer());
  EXPECT_EQ(3u, root_test_api.cc_layer()->children().size());

  std::vector<Layer*> child_bottom_stack = {l2.get()};
  root->StackChildrenAtBottom(child_bottom_stack);
  EXPECT_EQ("2 1", test::ChildLayerNamesAsString(*root.get()));
  EXPECT_EQ(mask.get(), root->layer_mask_layer());
  EXPECT_EQ(mask->content_layer(), root_test_api.cc_layer()->mask_layer());

  const auto& cc_children = root_test_api.cc_layer()->children();
  ASSERT_EQ(3u, cc_children.size());
  EXPECT_EQ(LayerTestApi(l2.get()).cc_layer(), cc_children[0].get());
  EXPECT_EQ(LayerTestApi(l1.get()).cc_layer(), cc_children[1].get());
  EXPECT_EQ(LayerTestApi(mask.get()).cc_layer(), cc_children[2].get());

  child_bottom_stack = {l1.get()};
  root->StackChildrenAtBottom(child_bottom_stack);
  EXPECT_EQ("1 2", test::ChildLayerNamesAsString(*root.get()));
  EXPECT_EQ(mask.get(), root->layer_mask_layer());
  EXPECT_EQ(mask->content_layer(), root_test_api.cc_layer()->mask_layer());
  const auto& cc_children2 = root_test_api.cc_layer()->children();
  ASSERT_EQ(3u, cc_children2.size());
  EXPECT_EQ(LayerTestApi(l1.get()).cc_layer(), cc_children2[0].get());
  EXPECT_EQ(LayerTestApi(l2.get()).cc_layer(), cc_children2[1].get());
  EXPECT_EQ(LayerTestApi(mask.get()).cc_layer(), cc_children2[2].get());
}

// Verifies SetBounds triggers the appropriate painting/drawing.
TEST_P(LayerWithNullDelegateTest, SetBoundsSchedulesPaint) {
  std::unique_ptr<Layer> l1 = CreateTextureLayer(gfx::Rect(0, 0, 200, 200));
  compositor()->SetRootLayer(l1.get());

  Draw();

  l1->SetBounds(gfx::Rect(5, 5, 200, 200));

  // The CompositorDelegate (us) should have been told to draw for a move.
  WaitForDraw();

  l1->SetBounds(gfx::Rect(5, 5, 100, 100));

  // The CompositorDelegate (us) should have been told to draw for a resize.
  WaitForDraw();
}

// Checks that the damage rect for a LayerWithExternalTexture is empty after a
// commit.
TEST_P(LayerWithNullDelegateTest, EmptyDamagedRect) {
  base::RunLoop run_loop;
  viz::ReleaseCallback callback = base::BindOnce(
      [](base::RunLoop* run_loop, const gpu::SyncToken& sync_token,
         bool is_lost) { run_loop->Quit(); },
      base::Unretained(&run_loop));

  auto root = CreateLayer<LayerWithExternalTexture>();
  auto resource = viz::TransferableResource::Make(
      gpu::ClientSharedImage::CreateForTesting(),
      viz::TransferableResource::ResourceSource::kUI, gpu::SyncToken());
  root->SetTransferableResource(resource, std::move(callback),
                                gfx::Size(10, 10));
  compositor()->SetRootLayer(root.get());

  root->SetBounds(gfx::Rect(0, 0, 10, 10));
  root->SetVisible(true);
  WaitForCommit();

  gfx::Rect damaged_rect(0, 0, 5, 5);
  root->SchedulePaint(damaged_rect);
  ui::LayerTestApi root_test_api(root.get());
  EXPECT_EQ(damaged_rect, root_test_api.damaged_region().bounds());
  WaitForCommit();
  EXPECT_TRUE(root_test_api.damaged_region().IsEmpty());

  // The texture mailbox has a reference from an in-flight texture layer.
  // We clear the texture mailbox from the root layer and draw a new frame
  // to ensure that the texture mailbox is released.
  root->ClearTexture();
  // Set a blank solid color root layer to draw a new frame without the texture
  // layer so the display compositor releases the in-flight texture resource.
  auto blank = CreateLayer<LayerSolidColor>();
  compositor()->SetRootLayer(blank.get());
  Draw();

  // Wait for texture mailbox release to avoid DCHECKs.
  run_loop.Run();
}

// Tests that in deferred paint request, the layer damage will be accumulated.
TEST_P(LayerWithNullDelegateTest, UpdateDamageInDeferredPaint) {
  gfx::Rect bound(gfx::Rect(500, 500));
  auto root = CreateTextureRootLayer(bound);
  ui::LayerTestApi root_test_api(root.get());
  EXPECT_EQ(bound, root_test_api.damaged_region());
  WaitForCommit();
  EXPECT_EQ(gfx::Rect(), root_test_api.damaged_region());
  EXPECT_EQ(bound, LastInvalidation());

  gfx::Rect expected_invalidation;

  // Deferring paint.
  {
    ScopedPaintLock paint_lock(root.get());

    // During deferring paint request, invalid_rect will not be set to
    // cc_layer_->inputs_->update_rect, and the paint_region is empty.
    gfx::Rect bound1(gfx::Rect(100, 100));
    root->SchedulePaint(bound1);
    expected_invalidation.Union(bound1);
    EXPECT_EQ(expected_invalidation, root_test_api.damaged_region());
    root->SendDamagedRects();
    EXPECT_EQ(gfx::Rect(), root_test_api.cc_layer()->update_rect());
    root->PaintContentsToDisplayList();
    EXPECT_EQ(gfx::Rect(), LastInvalidation());

    // During deferring paint request, a new invalid_rect will be accumulated.
    gfx::Rect bound2(gfx::Rect(100, 200, 100, 100));
    expected_invalidation.Union(bound2);
    root->SchedulePaint(bound2);
    EXPECT_EQ(expected_invalidation, root_test_api.damaged_region().bounds());
    root->SendDamagedRects();
    EXPECT_EQ(gfx::Rect(), root_test_api.cc_layer()->update_rect());
    root->PaintContentsToDisplayList();
    EXPECT_EQ(gfx::Rect(), LastInvalidation());
  }

  // The invalidation region should be accumulated invalid_rect during deferred
  // paint, i.e. union of bound1 and bound2.
  root->SendDamagedRects();
  EXPECT_EQ(expected_invalidation, root_test_api.cc_layer()->update_rect());
  root->PaintContentsToDisplayList();
  EXPECT_EQ(expected_invalidation, LastInvalidation());
}

// Tests that Layer::SendDamagedRects() always recurses into its mask layer, if
// present, even if it shouldn't send its damaged regions itself.
TEST_P(LayerWithNullDelegateTest, AlwaysSendsMaskDamagedRects) {
  gfx::Rect bound(gfx::Rect(2, 2));
  auto mask = CreateTextureLayer(bound);
  std::unique_ptr<Layer> root = CreateTextureRootLayer(bound);
  root->SetMaskLayer(mask.get());

  WaitForCommit();
  ui::LayerTestApi root_test_api(root.get());
  EXPECT_EQ(root_test_api.damaged_region().bounds(), gfx::Rect());
  ui::LayerTestApi mask_test_api(mask.get());
  EXPECT_EQ(mask_test_api.damaged_region().bounds(), gfx::Rect());

  const gfx::Rect invalid_rect(gfx::Size(1, 1));
  mask->SchedulePaint(invalid_rect);
  EXPECT_EQ(mask_test_api.damaged_region().bounds(), invalid_rect);
  root->SendDamagedRects();
  EXPECT_EQ(mask_test_api.damaged_region().bounds(), gfx::Rect());
}

// Tests that mask layer could be set to different layers and released
// without leaving dangling references.
TEST_P(LayerWithNullDelegateTest, ReusedMaskLayer) {
  gfx::Rect bound(gfx::Rect(2, 2));
  std::unique_ptr<Layer> root = CreateTextureRootLayer(bound);

  std::unique_ptr<Layer> l1 = CreateTextureLayer(bound);
  root->Add(l1.get());
  std::unique_ptr<Layer> l2 = CreateTextureLayer(bound);
  root->Add(l2.get());

  {
    auto mask = CreateTextureLayer(bound);
    // Set `mask` to `l1`, then `l2`.
    l1->SetMaskLayer(mask.get());
    EXPECT_EQ(mask.get(), l1->layer_mask_layer());
    EXPECT_EQ(l1.get(), mask->layer_mask_back_link());

    l2->SetMaskLayer(mask.get());
    EXPECT_EQ(mask.get(), l2->layer_mask_layer());
    EXPECT_EQ(l2.get(), mask->layer_mask_back_link());

    // After setting `mask` to `l2`, `l1` should no longer reference it.
    ASSERT_EQ(nullptr, l1->layer_mask_layer());

    // Release `mask`.
    mask.reset();
  }

  // `l2' should no longer references `mask` either.
  ASSERT_EQ(nullptr, l2->layer_mask_layer());

  // There should be no use-after-free crashes.
  root->SendDamagedRects();
  l1->SendDamagedRects();
  l2->SendDamagedRects();
}

// Verifies that when a layer is reflecting other layers, mirror counts of
// reflected layers are updated properly.
TEST_P(LayerWithNullDelegateTest, SetShowReflectedLayerSubtree) {
  auto reflected_layer_1 = CreateLayer<LayerSolidColor>();
  auto* reflected_layer_1_cc =
      ui::LayerTestApi(reflected_layer_1.get()).cc_layer();

  auto reflected_layer_2 = CreateLayer<LayerSolidColor>();
  auto* reflected_layer_2_cc =
      ui::LayerTestApi(reflected_layer_2.get()).cc_layer();

  auto reflecting_layer = CreateLayer<LayerSolidColor>();

  // Originally, mirror counts should be zero.
  ui::LayerTestApi reflecting_layer_test_api(reflecting_layer.get());
  auto* reflecting_layer_cc = reflecting_layer_test_api.mirror_layer();
  EXPECT_EQ(nullptr, reflecting_layer_cc);
  EXPECT_EQ(0, reflected_layer_1_cc->mirror_count());
  EXPECT_EQ(0, reflected_layer_2_cc->mirror_count());

  // Mirror the first layer. Its mirror count should be increased.
  reflecting_layer->SetShowReflectedLayerSubtree(reflected_layer_1.get());
  reflecting_layer_cc = reflecting_layer_test_api.mirror_layer();
  ASSERT_NE(nullptr, reflecting_layer_cc);
  EXPECT_EQ(reflecting_layer_test_api.cc_layer(), reflecting_layer_cc);
  EXPECT_EQ(reflected_layer_1_cc, reflecting_layer_cc->mirrored_layer());
  EXPECT_EQ(1, reflected_layer_1_cc->mirror_count());
  EXPECT_EQ(0, reflected_layer_2_cc->mirror_count());

  // Mirror the second layer. Its mirror count should be increased, but mirror
  // count for the first mirrored layer should be set back to zero.
  reflecting_layer->SetShowReflectedLayerSubtree(reflected_layer_2.get());
  reflecting_layer_cc = reflecting_layer_test_api.mirror_layer();
  ASSERT_NE(nullptr, reflecting_layer_cc);
  EXPECT_EQ(reflecting_layer_test_api.cc_layer(), reflecting_layer_cc);
  EXPECT_EQ(reflected_layer_2_cc, reflecting_layer_cc->mirrored_layer());
  EXPECT_EQ(0, reflected_layer_1_cc->mirror_count());
  EXPECT_EQ(1, reflected_layer_2_cc->mirror_count());

  // Un-mirror the layer. All mirror counts should be set to zero.
  reflecting_layer->SetShowSolidColorContent();
  reflecting_layer_cc = reflecting_layer_test_api.mirror_layer();
  EXPECT_EQ(nullptr, reflecting_layer_cc);
  EXPECT_EQ(0, reflected_layer_1_cc->mirror_count());
  EXPECT_EQ(0, reflected_layer_2_cc->mirror_count());
}

// Verifies that when a layer is reflecting another layer, its size matches the
// size of the reflected layer.
TEST_P(LayerWithNullDelegateTest, SetShowReflectedLayerSubtreeBounds) {
  const gfx::Rect reflected_bounds(0, 0, 50, 50);
  const gfx::Rect reflecting_bounds(0, 50, 10, 10);

  auto reflected_layer = CreateLayer<LayerSolidColor>();
  reflected_layer->SetBounds(reflected_bounds);

  auto reflecting_layer = CreateLayer<LayerSolidColor>();
  reflecting_layer->SetBounds(reflecting_bounds);

  EXPECT_EQ(reflecting_bounds, reflecting_layer->bounds());

  reflecting_layer->SetShowReflectedLayerSubtree(reflected_layer.get());
  EXPECT_EQ(reflecting_bounds.origin(), reflecting_layer->bounds().origin());
  EXPECT_EQ(reflected_bounds.size(), reflecting_layer->bounds().size());

  const gfx::Rect new_reflected_bounds(10, 10, 30, 30);
  reflected_layer->SetBounds(new_reflected_bounds);
  EXPECT_EQ(reflecting_bounds.origin(), reflecting_layer->bounds().origin());
  EXPECT_EQ(new_reflected_bounds.size(), reflecting_layer->bounds().size());

  // No crashes on reflected layer bounds change after the reflecting layer is
  // released.
  reflecting_layer = nullptr;
  reflected_layer->SetBounds(reflected_bounds);
  EXPECT_EQ(reflected_bounds, reflected_layer->bounds());
}

TEST_P(LayerWithNullDelegateTest, NOTDRAWNShouldHaveNoDamage) {
  auto layer = CreateLayerNotDrawn({100, 100});
  layer->SchedulePaint({100, 100});
  ui::LayerTestApi layer_test_api(layer.get());
  EXPECT_TRUE(layer_test_api.damaged_region().IsEmpty());
}

void ExpectRgba(int x, int y, SkColor expected_color, SkColor actual_color) {
  EXPECT_EQ(expected_color, actual_color)
      << "Pixel error at x=" << x << " y=" << y << "; "
      << "actual RGBA=("
      << SkColorGetR(actual_color) << ","
      << SkColorGetG(actual_color) << ","
      << SkColorGetB(actual_color) << ","
      << SkColorGetA(actual_color) << "); "
      << "expected RGBA=("
      << SkColorGetR(expected_color) << ","
      << SkColorGetG(expected_color) << ","
      << SkColorGetB(expected_color) << ","
      << SkColorGetA(expected_color) << ")";
}

// Checks that pixels are actually drawn to the screen with a read back.
TEST_P(LayerWithRealCompositorTest, DrawPixels) {
  gfx::Size viewport_size = GetCompositor()->size();

  // The window should be some non-trivial size but may not be exactly
  // 500x500 on all platforms/bots.
  EXPECT_GE(viewport_size.width(), 200);
  EXPECT_GE(viewport_size.height(), 200);

  int blue_height = 10;

  std::unique_ptr<Layer> layer =
      CreateColorLayer(SK_ColorRED, gfx::Rect(viewport_size));
  std::unique_ptr<Layer> layer2 = CreateColorLayer(
      SK_ColorBLUE, gfx::Rect(0, 0, viewport_size.width(), blue_height));

  layer->Add(layer2.get());

  DrawTree(layer.get());

  SkBitmap bitmap;
  ReadPixels(&bitmap, gfx::Rect(viewport_size));
  ASSERT_FALSE(bitmap.empty());

  for (int x = 0; x < viewport_size.width(); x++) {
    for (int y = 0; y < viewport_size.height(); y++) {
      SkColor actual_color = bitmap.getColor(x, y);
      SkColor expected_color = y < blue_height ? SK_ColorBLUE : SK_ColorRED;
      ExpectRgba(x, y, expected_color, actual_color);
    }
  }
}

// Checks that drawing a layer with transparent pixels is blended correctly
// with the lower layer.
TEST_P(LayerWithRealCompositorTest, DrawAlphaBlendedPixels) {
  gfx::Size viewport_size = GetCompositor()->size();

  int test_size = 200;
  EXPECT_GE(viewport_size.width(), test_size);
  EXPECT_GE(viewport_size.height(), test_size);

  // Blue with a wee bit of transparency.
  SkColor blue_with_alpha = SkColorSetARGB(40, 10, 20, 200);
  SkColor blend_color = SkColorSetARGB(255, 216, 3, 32);

  std::unique_ptr<Layer> background_layer =
      CreateColorLayer(SK_ColorRED, gfx::Rect(viewport_size));
  std::unique_ptr<Layer> foreground_layer =
      CreateColorLayer(blue_with_alpha, gfx::Rect(viewport_size));

  // This must be set to false for layers with alpha to be blended correctly.
  foreground_layer->SetFillsBoundsOpaquely(false);

  background_layer->Add(foreground_layer.get());
  DrawTree(background_layer.get());

  SkBitmap bitmap;
  ReadPixels(&bitmap, gfx::Rect(viewport_size));
  ASSERT_FALSE(bitmap.empty());

  SkBitmap original_bitmap;
  original_bitmap.allocPixels(bitmap.info());
  original_bitmap.eraseColor(blend_color);

  cc::FuzzyPixelOffByOneComparator comparator;
  EXPECT_TRUE(comparator.Compare(bitmap, original_bitmap));
}

// Checks that using the AlphaShape filter applied to a layer with
// transparency, alpha-blends properly with the layer below.
TEST_P(LayerWithRealCompositorTest, DrawAlphaThresholdFilterPixels) {
  gfx::Size viewport_size = GetCompositor()->size();

  int test_size = 200;
  EXPECT_GE(viewport_size.width(), test_size);
  EXPECT_GE(viewport_size.height(), test_size);

  int blue_height = 10;
  SkColor blue_with_alpha = SkColorSetARGB(40, 0, 0, 255);
  SkColor blend_color = SkColorSetARGB(255, 215, 0, 40);

  std::unique_ptr<Layer> background_layer =
      CreateColorLayer(SK_ColorRED, gfx::Rect(viewport_size));
  std::unique_ptr<Layer> foreground_layer =
      CreateColorLayer(blue_with_alpha, gfx::Rect(viewport_size));

  // Add a shape to restrict the visible part of the layer.
  auto shape = std::make_unique<Layer::ShapeRects>();
  shape->emplace_back(0, 0, viewport_size.width(), blue_height);
  foreground_layer->SetAlphaShape(std::move(shape));

  foreground_layer->SetFillsBoundsOpaquely(false);

  background_layer->Add(foreground_layer.get());
  DrawTree(background_layer.get());

  SkBitmap bitmap;
  ReadPixels(&bitmap, gfx::Rect(viewport_size));
  ASSERT_FALSE(bitmap.empty());

  for (int x = 0; x < test_size; x++) {
    for (int y = 0; y < test_size; y++) {
      SkColor actual_color = bitmap.getColor(x, y);
      ExpectRgba(x, y, actual_color,
                 y < blue_height ? blend_color : SK_ColorRED);
    }
  }
}

// Checks the logic around Compositor::SetRootLayer and Layer::SetCompositor.
TEST_P(LayerWithRealCompositorTest, SetRootLayer) {
  Compositor* compositor = GetCompositor();
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(20, 20, 400, 400));
  std::unique_ptr<Layer> l2 =
      CreateColorLayer(SK_ColorBLUE, gfx::Rect(10, 10, 350, 350));

  EXPECT_EQ(NULL, l1->GetCompositor());
  EXPECT_EQ(NULL, l2->GetCompositor());

  compositor->SetRootLayer(l1.get());
  EXPECT_EQ(compositor, l1->GetCompositor());

  l1->Add(l2.get());
  EXPECT_EQ(compositor, l2->GetCompositor());

  l1->Remove(l2.get());
  EXPECT_EQ(NULL, l2->GetCompositor());

  l1->Add(l2.get());
  EXPECT_EQ(compositor, l2->GetCompositor());

  compositor->SetRootLayer(NULL);
  EXPECT_EQ(NULL, l1->GetCompositor());
  EXPECT_EQ(NULL, l2->GetCompositor());
}

// Checks that compositor observers are notified when:
// - DrawTree is called,
// - After ScheduleDraw is called, or
// - Whenever SetBounds, SetOpacity or SetTransform are called.
// TODO(vollick): could be reorganized into compositor_unittest.cc
// Flaky on Windows. See https://crbug.com/784563.
// Flaky on Linux tsan. See https://crbug.com/834026.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_CompositorObservers DISABLED_CompositorObservers
#else
#define MAYBE_CompositorObservers CompositorObservers
#endif
TEST_P(LayerWithRealCompositorTest, MAYBE_CompositorObservers) {
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(20, 20, 400, 400));
  std::unique_ptr<Layer> l2 =
      CreateColorLayer(SK_ColorBLUE, gfx::Rect(10, 10, 350, 350));
  l1->Add(l2.get());
  TestCompositorObserver observer;
  GetCompositor()->AddObserver(&observer);

  // Explicitly called DrawTree should cause the observers to be notified.
  // NOTE: this call to DrawTree sets l1 to be the compositor's root layer.
  DrawTree(l1.get());
  EXPECT_TRUE(observer.notified());

  // ScheduleDraw without any visible change should cause a commit.
  observer.Reset();
  l1->ScheduleDraw();
  WaitForCommit();
  EXPECT_TRUE(observer.committed());

  // Moving, but not resizing, a layer should alert the observers.
  observer.Reset();
  l2->SetBounds(gfx::Rect(0, 0, 350, 350));
  WaitForDraw();
  WaitForSwap();
  EXPECT_TRUE(observer.notified());

  // So should resizing a layer.
  observer.Reset();
  l2->SetBounds(gfx::Rect(0, 0, 400, 400));
  WaitForSwap();
  EXPECT_TRUE(observer.notified());

  // Opacity changes should alert the observers.
  observer.Reset();
  l2->SetOpacity(0.5f);
  WaitForSwap();
  EXPECT_TRUE(observer.notified());

  // So should setting the opacity back.
  observer.Reset();
  l2->SetOpacity(1.0f);
  WaitForSwap();
  EXPECT_TRUE(observer.notified());

  // Setting the transform of a layer should alert the observers.
  observer.Reset();
  gfx::Transform transform;
  transform.Translate(200.0, 200.0);
  transform.Rotate(90.0);
  transform.Translate(-200.0, -200.0);
  l2->SetTransform(transform);
  WaitForSwap();
  EXPECT_TRUE(observer.notified());

  GetCompositor()->RemoveObserver(&observer);

  // Opacity changes should no longer alert the removed observer.
  observer.Reset();
  l2->SetOpacity(0.5f);
  WaitForSwap();

  EXPECT_FALSE(observer.notified());
}

// Checks that modifying the hierarchy correctly affects final composite.
TEST_P(LayerWithRealCompositorTest, ModifyHierarchy) {
  viz::ParentLocalSurfaceIdAllocator allocator;
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(1.0f, gfx::Size(50, 50),
                                   allocator.GetCurrentLocalSurfaceId());

  // l0
  //  +-l11
  //  | +-l21
  //  +-l12
  std::unique_ptr<Layer> l0 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(0, 0, 50, 50));
  std::unique_ptr<Layer> l11 =
      CreateColorLayer(SK_ColorGREEN, gfx::Rect(0, 0, 25, 25));
  std::unique_ptr<Layer> l21 =
      CreateColorLayer(SK_ColorMAGENTA, gfx::Rect(0, 0, 15, 15));
  std::unique_ptr<Layer> l12 =
      CreateColorLayer(SK_ColorBLUE, gfx::Rect(10, 10, 25, 25));

  base::FilePath ref_img1 = test_data_dir().AppendASCII("ModifyHierarchy1.png");
  base::FilePath ref_img2 = test_data_dir().AppendASCII("ModifyHierarchy2.png");
  SkBitmap bitmap;

  l0->Add(l11.get());
  l11->Add(l21.get());
  l0->Add(l12.get());
  DrawTree(l0.get());
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  // WritePNGFile(bitmap, ref_img1);
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img1,
                             cc::AlphaDiscardingExactPixelComparator()));

  l0->StackAtTop(l11.get());
  DrawTree(l0.get());
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  // WritePNGFile(bitmap, ref_img2);
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img2,
                             cc::AlphaDiscardingExactPixelComparator()));

  // should restore to original configuration
  l0->StackAbove(l12.get(), l11.get());
  DrawTree(l0.get());
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img1,
                             cc::AlphaDiscardingExactPixelComparator()));

  // l11 back to front
  l0->StackAtTop(l11.get());
  DrawTree(l0.get());
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img2,
                             cc::AlphaDiscardingExactPixelComparator()));

  // should restore to original configuration
  l0->StackAbove(l12.get(), l11.get());
  DrawTree(l0.get());
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img1,
                             cc::AlphaDiscardingExactPixelComparator()));

  // l11 back to front
  l0->StackAbove(l11.get(), l12.get());
  DrawTree(l0.get());
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img2,
                             cc::AlphaDiscardingExactPixelComparator()));
}

#if BUILDFLAG(IS_FUCHSIA) && defined(ARCH_CPU_ARM64) && !defined(NDEBUG)
// This test triggers LLVM 10.0 crashes in swiftshader on arm64 debug builds.
#define MAYBE_BackgroundInvert DISABLED_BackgroundInvert
#else
#define MAYBE_BackgroundInvert BackgroundInvert
#endif
TEST_P(LayerWithRealCompositorTest, MAYBE_BackgroundInvert) {
  viz::ParentLocalSurfaceIdAllocator allocator;
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(1.0f, gfx::Size(100, 100),
                                   allocator.GetCurrentLocalSurfaceId());

  const SkColor kBackgroundColor = SK_ColorWHITE;
  const SkColor kInvertedBackgroundColor = SK_ColorBLACK;

  std::unique_ptr<Layer> l0 =
      CreateColorLayer(kBackgroundColor, gfx::Rect(0, 0, 100, 100));
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorTRANSPARENT, gfx::Rect(25, 25, 50, 50));
  l1->SetFillsBoundsOpaquely(false);
  l1->SetBackgroundInverted(true);
  EXPECT_TRUE(l1->background_inverted());

  l0->Add(l1.get());
  DrawTree(l0.get());

  SkBitmap bitmap;
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());

  const gfx::PointF kPixelLocationInL1(50, 50);
  const gfx::PointF kPixelLocationNotInL1(10, 10);

  EXPECT_EQ(kInvertedBackgroundColor,
            bitmap.getColor(kPixelLocationInL1.x(), kPixelLocationInL1.y()));
  EXPECT_EQ(kBackgroundColor, bitmap.getColor(kPixelLocationNotInL1.x(),
                                              kPixelLocationNotInL1.y()));
}

// TODO(crbug.com/40280155): Flaky on fuchsia-arm64 debug builds. Re-enable this
// test.
#if BUILDFLAG(IS_FUCHSIA) && defined(ARCH_CPU_ARM64) && !defined(NDEBUG)
#define MAYBE_BackgroundBlur DISABLED_BackgroundBlur
#else
#define MAYBE_BackgroundBlur BackgroundBlur
#endif
// Checks that basic background blur is working.
TEST_P(LayerWithRealCompositorTest, MAYBE_BackgroundBlur) {
#if defined(THREAD_SANITIZER)
  const base::test::ScopedRunLoopTimeout increased_run_timeout(
      FROM_HERE, TestTimeouts::action_max_timeout());
#endif

  viz::ParentLocalSurfaceIdAllocator allocator;
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(1.0f, gfx::Size(200, 200),
                                   allocator.GetCurrentLocalSurfaceId());
  // l0
  //  +-l1
  //  +-l2
  std::unique_ptr<Layer> l0 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(0, 0, 200, 200));
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorGREEN, gfx::Rect(100, 100, 100, 100));
  SkColor blue_with_alpha = SkColorSetARGB(40, 10, 20, 200);
  std::unique_ptr<Layer> l2 =
      CreateColorLayer(blue_with_alpha, gfx::Rect(50, 50, 100, 100));
  l2->SetFillsBoundsOpaquely(false);
  l2->SetBackgroundBlur(15);

  base::FilePath ref_img1 = test_data_dir().AppendASCII("BackgroundBlur1.png");
  base::FilePath ref_img2 = test_data_dir().AppendASCII("BackgroundBlur2.png");
  SkBitmap bitmap;

  // 25% of image can have up to a difference of 3.
  auto fuzzy_comparator = cc::FuzzyPixelComparator()
                              .DiscardAlpha()
                              .SetErrorPixelsPercentageLimit(25.f)
                              .SetAbsErrorLimit(3);

  l0->Add(l1.get());
  l0->Add(l2.get());
  DrawTree(l0.get());
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  // WritePNGFile(bitmap, ref_img1, false);
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img1, fuzzy_comparator));

  l0->StackAtTop(l1.get());
  DrawTree(l0.get());
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  // WritePNGFile(bitmap, ref_img2, false);
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img2, fuzzy_comparator));
}

// TODO(crbug.com/40280155): Flaky on fuchsia-arm64 debug builds. Re-enable this
// test.
#if BUILDFLAG(IS_FUCHSIA) && defined(ARCH_CPU_ARM64) && !defined(NDEBUG)
#define MAYBE_BackgroundBlurChangeDeviceScale \
  DISABLED_BackgroundBlurChangeDeviceScale
#else
#define MAYBE_BackgroundBlurChangeDeviceScale BackgroundBlurChangeDeviceScale
#endif
// Checks that background blur bounds rect gets properly updated when device
// scale changes.
TEST_P(LayerWithRealCompositorTest, MAYBE_BackgroundBlurChangeDeviceScale) {
  viz::ParentLocalSurfaceIdAllocator allocator;
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(1.0f, gfx::Size(200, 200),
                                   allocator.GetCurrentLocalSurfaceId());
  // l0
  //  +-l1
  //  +-l2
  std::unique_ptr<Layer> l0 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(0, 0, 200, 200));
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorGREEN, gfx::Rect(100, 100, 100, 100));
  SkColor blue_with_alpha = SkColorSetARGB(40, 10, 20, 200);
  std::unique_ptr<Layer> l2 =
      CreateColorLayer(blue_with_alpha, gfx::Rect(50, 50, 100, 100));
  l2->SetFillsBoundsOpaquely(false);
  l2->SetBackgroundBlur(15);

  base::FilePath ref_img1 = test_data_dir().AppendASCII("BackgroundBlur1.png");
  base::FilePath ref_img2 =
      test_data_dir().AppendASCII("BackgroundBlur1_zoom.png");
  SkBitmap bitmap;

  // 25% of image can have up to a difference of 3.
  auto fuzzy_comparator = cc::FuzzyPixelComparator()
                              .DiscardAlpha()
                              .SetErrorPixelsPercentageLimit(25.f)
                              .SetAbsErrorLimit(3);

  l0->Add(l1.get());
  l0->Add(l2.get());
  DrawTree(l0.get());
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  // See LayerWithRealCompositorTest.BackgroundBlur test to rewrite this
  // baseline.
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img1, fuzzy_comparator));

  allocator.GenerateId();
  // Now change the scale, and make sure the bounds are still correct.
  GetCompositor()->SetScaleAndSize(2.0f, gfx::Size(200, 200),
                                   allocator.GetCurrentLocalSurfaceId());
  DrawTree(l0.get());
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  // WritePNGFile(bitmap, ref_img2, false);
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img2, fuzzy_comparator));
}

// Tests that backdrop filter bounds are automatically set when background blur
// is applied to a layer.
TEST_P(LayerWithNullDelegateTest, BackdropFilterBoundsSetOnBlur) {
  auto layer = CreateLayer<LayerTextured>();
  layer->SetBounds(gfx::Rect(0, 0, 100, 50));

  // Initially, no backdrop filter bounds should be set.
  ui::LayerTestApi layer_test_api(layer.get());
  EXPECT_FALSE(layer_test_api.cc_layer()->backdrop_filter_bounds());

  // Setting background blur should auto-set backdrop filter bounds.
  layer->SetBackgroundBlur(10.0f);
  auto bounds = layer_test_api.cc_layer()->backdrop_filter_bounds();
  ASSERT_TRUE(bounds.has_value());

  SkRect rect;
  ASSERT_TRUE(bounds->isRect(&rect));
  EXPECT_EQ(SkRect::MakeWH(100, 50), rect);
}

// Tests that backdrop filter bounds are automatically set when background zoom
// is applied to a layer.
TEST_P(LayerWithNullDelegateTest, BackdropFilterBoundsSetOnZoom) {
  auto layer = CreateLayer<LayerTextured>();
  layer->SetBounds(gfx::Rect(0, 0, 80, 60));

  // Setting background zoom should auto-set backdrop filter bounds.
  layer->SetBackgroundZoom(2.0f, 0);
  ui::LayerTestApi layer_test_api(layer.get());
  auto bounds = layer_test_api.cc_layer()->backdrop_filter_bounds();
  ASSERT_TRUE(bounds.has_value());

  SkRect rect;
  ASSERT_TRUE(bounds->isRect(&rect));
  EXPECT_EQ(SkRect::MakeWH(80, 60), rect);
}

// Tests that backdrop filter bounds are updated when the layer's bounds change.
TEST_P(LayerWithNullDelegateTest, BackdropFilterBoundsUpdateOnResize) {
  auto layer = CreateLayer<LayerTextured>();
  layer->SetBounds(gfx::Rect(0, 0, 100, 50));
  layer->SetBackgroundBlur(10.0f);

  // Resize the layer.
  layer->SetBounds(gfx::Rect(0, 0, 200, 150));
  ui::LayerTestApi layer_test_api(layer.get());
  auto bounds = layer_test_api.cc_layer()->backdrop_filter_bounds();
  ASSERT_TRUE(bounds.has_value());

  SkRect rect;
  ASSERT_TRUE(bounds->isRect(&rect));
  EXPECT_EQ(SkRect::MakeWH(200, 150), rect);
}

// Tests that backdrop filter bounds are rectangular even with rounded corners.
// Rounded corners are handled separately by SetRoundedCornerRadius() which
// clips the final output. The backdrop_filter_bounds should remain a simple
// rect so that the blur's input sampling is not affected.
TEST_P(LayerWithNullDelegateTest, BackdropFilterBoundsWithRoundedCorners) {
  auto layer = CreateLayer<LayerTextured>();
  layer->SetBounds(gfx::Rect(0, 0, 100, 50));
  layer->SetBackgroundBlur(10.0f);

  // Set rounded corners.
  layer->SetRoundedCornerRadius(gfx::RoundedCornersF(10.0f));
  ui::LayerTestApi layer_test_api(layer.get());
  auto bounds = layer_test_api.cc_layer()->backdrop_filter_bounds();
  ASSERT_TRUE(bounds.has_value());

  // The backdrop filter bounds should still be a simple rect (not rrect).
  // Rounded corners clip the output, not the backdrop sampling area.
  SkRect rect;
  ASSERT_TRUE(bounds->isRect(&rect));
  EXPECT_EQ(SkRect::MakeWH(100, 50), rect);
}

// Tests that explicit SetBackdropFilterBounds is not overridden by auto
// computation.
TEST_P(LayerWithNullDelegateTest, ExplicitBackdropFilterBoundsNotOverridden) {
  auto layer = CreateLayer<LayerTextured>();
  layer->SetBounds(gfx::Rect(0, 0, 100, 50));
  layer->SetBackgroundBlur(10.0f);

  // Explicitly set different bounds.
  gfx::RRectF explicit_bounds(gfx::RectF(20, 20, 60, 30), 5);
  layer->SetBackdropFilterBounds(explicit_bounds);

  ui::LayerTestApi layer_test_api(layer.get());
  auto bounds = layer_test_api.cc_layer()->backdrop_filter_bounds();
  ASSERT_TRUE(bounds.has_value());

  // The explicit bounds should be preserved, not the auto-computed ones.
  SkRRect rrect;
  ASSERT_TRUE(bounds->isRRect(&rrect));
  EXPECT_EQ(SkRect::MakeXYWH(20, 20, 60, 30), rrect.rect());
  EXPECT_EQ(5.0f, rrect.radii(SkRRect::kUpperLeft_Corner).fX);

  // Resizing the layer should not override explicit bounds.
  layer->SetBounds(gfx::Rect(0, 0, 200, 150));
  bounds = layer_test_api.cc_layer()->backdrop_filter_bounds();
  ASSERT_TRUE(bounds.has_value());
  ASSERT_TRUE(bounds->isRRect(&rrect));
  EXPECT_EQ(SkRect::MakeXYWH(20, 20, 60, 30), rrect.rect());
}

// Tests that ClearBackdropFilterBounds resets to auto-computed bounds.
TEST_P(LayerWithNullDelegateTest, ClearBackdropFilterBoundsResetsToAuto) {
  auto layer = CreateLayer<LayerTextured>();
  layer->SetBounds(gfx::Rect(0, 0, 100, 50));
  layer->SetBackgroundBlur(10.0f);

  // Set explicit bounds.
  layer->SetBackdropFilterBounds(gfx::RRectF(gfx::RectF(20, 20, 60, 30), 5));

  // Clear explicit bounds -- should revert to auto-computed bounds.
  layer->ClearBackdropFilterBounds();
  ui::LayerTestApi layer_test_api(layer.get());
  auto bounds = layer_test_api.cc_layer()->backdrop_filter_bounds();
  ASSERT_TRUE(bounds.has_value());

  // Should be auto-computed from layer size.
  SkRect rect;
  ASSERT_TRUE(bounds->isRect(&rect));
  EXPECT_EQ(SkRect::MakeWH(100, 50), rect);
}

// Tests that backdrop filter bounds are cleared when blur is removed.
TEST_P(LayerWithNullDelegateTest, BackdropFilterBoundsClearedOnBlurRemoval) {
  auto layer = CreateLayer<LayerTextured>();
  layer->SetBounds(gfx::Rect(0, 0, 100, 50));
  layer->SetBackgroundBlur(10.0f);
  ui::LayerTestApi layer_test_api(layer.get());
  ASSERT_TRUE(layer_test_api.cc_layer()->backdrop_filter_bounds());

  // Remove the blur.
  layer->SetBackgroundBlur(0.0f);
  EXPECT_FALSE(layer_test_api.cc_layer()->backdrop_filter_bounds());
}

// Opacity is rendered correctly.
// Checks that modifying the hierarchy correctly affects final composite.
TEST_P(LayerWithRealCompositorTest, Opacity) {
  viz::ParentLocalSurfaceIdAllocator allocator;
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(1.0f, gfx::Size(50, 50),
                                   allocator.GetCurrentLocalSurfaceId());

  // l0
  //  +-l11
  std::unique_ptr<Layer> l0 =
      CreateColorLayer(SK_ColorRED, gfx::Rect(0, 0, 50, 50));
  std::unique_ptr<Layer> l11 =
      CreateColorLayer(SK_ColorGREEN, gfx::Rect(0, 0, 25, 25));

  base::FilePath ref_img = test_data_dir().AppendASCII("Opacity.png");

  l11->SetOpacity(0.75);
  l0->Add(l11.get());
  DrawTree(l0.get());
  SkBitmap bitmap;
  ReadPixels(&bitmap);
  ASSERT_FALSE(bitmap.empty());
  // WritePNGFile(bitmap, ref_img);
  EXPECT_TRUE(MatchesPNGFile(bitmap, ref_img,
                             cc::AlphaDiscardingExactPixelComparator()));
}

namespace {

class SchedulePaintLayerDelegate : public LayerDelegate {
 public:
  SchedulePaintLayerDelegate() : paint_count_(0), layer_(nullptr) {}

  SchedulePaintLayerDelegate(const SchedulePaintLayerDelegate&) = delete;
  SchedulePaintLayerDelegate& operator=(const SchedulePaintLayerDelegate&) =
      delete;

  ~SchedulePaintLayerDelegate() override {}

  void set_layer(Layer* layer) {
    layer_ = layer;
    layer_->set_delegate(this);
  }

  void SetSchedulePaintRect(const gfx::Rect& rect) {
    schedule_paint_rect_ = rect;
  }

  int GetPaintCountAndClear() {
    int value = paint_count_;
    paint_count_ = 0;
    return value;
  }

  const gfx::Rect& last_clip_rect() const { return last_clip_rect_; }

 private:
  // Overridden from LayerDelegate:
  void OnPaintLayer(const ui::PaintContext& context) override {
    paint_count_++;
    if (!schedule_paint_rect_.IsEmpty()) {
      layer_->SchedulePaint(schedule_paint_rect_);
      schedule_paint_rect_ = gfx::Rect();
    }
    last_clip_rect_ = context.InvalidationForTesting();
  }

  void OnDeviceScaleFactorChanged(float old_device_scale_factor,
                                  float new_device_scale_factor) override {}

  int paint_count_;
  raw_ptr<Layer, DanglingUntriaged> layer_;
  gfx::Rect schedule_paint_rect_;
  gfx::Rect last_clip_rect_;
};

}  // namespace

// Verifies that if SchedulePaint is invoked during painting the layer is still
// marked dirty.
TEST_P(LayerWithDelegateTest, SchedulePaintFromOnPaintLayer) {
  std::unique_ptr<Layer> root =
      CreateColorLayer(SK_ColorRED, gfx::Rect(0, 0, 500, 500));
  SchedulePaintLayerDelegate child_delegate;
  std::unique_ptr<Layer> child =
      CreateColorLayer(SK_ColorBLUE, gfx::Rect(0, 0, 200, 200));
  child_delegate.set_layer(child.get());

  root->Add(child.get());

  SchedulePaintForLayer(root.get());
  DrawTree(root.get());
  child->SchedulePaint(gfx::Rect(0, 0, 20, 20));
  EXPECT_EQ(1, child_delegate.GetPaintCountAndClear());

  // Set a rect so that when OnPaintLayer() is invoked SchedulePaint is invoked
  // again.
  child_delegate.SetSchedulePaintRect(gfx::Rect(10, 10, 30, 30));
  WaitForCommit();
  EXPECT_EQ(1, child_delegate.GetPaintCountAndClear());

  // Because SchedulePaint() was invoked from OnPaintLayer() |child| should
  // still need to be painted.
  WaitForCommit();
  EXPECT_EQ(1, child_delegate.GetPaintCountAndClear());
  EXPECT_TRUE(child_delegate.last_clip_rect().Contains(
                  gfx::Rect(10, 10, 30, 30)));
}

TEST_P(LayerWithRealCompositorTest, ScaleUpDown) {
  std::unique_ptr<Layer> root =
      CreateColorLayer(SK_ColorWHITE, gfx::Rect(10, 20, 200, 220));
  TestLayerDelegate root_delegate;
  root_delegate.AddColor(SK_ColorWHITE);
  root->set_delegate(&root_delegate);
  root_delegate.set_layer_bounds(root->bounds());

  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorWHITE, gfx::Rect(10, 20, 140, 180));
  TestLayerDelegate l1_delegate;
  l1_delegate.AddColor(SK_ColorWHITE);
  l1->set_delegate(&l1_delegate);
  l1_delegate.set_layer_bounds(l1->bounds());

  viz::ParentLocalSurfaceIdAllocator allocator;
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(1.0f, gfx::Size(500, 500),
                                   allocator.GetCurrentLocalSurfaceId());
  GetCompositor()->SetRootLayer(root.get());
  root->Add(l1.get());
  WaitForDraw();

  EXPECT_EQ("10,20 200x220", root->bounds().ToString());
  EXPECT_EQ("10,20 140x180", l1->bounds().ToString());
  ui::LayerTestApi root_test_api(root.get());
  gfx::Size cc_bounds_size = root_test_api.cc_layer()->bounds();
  EXPECT_EQ("200x220", cc_bounds_size.ToString());
  ui::LayerTestApi l1_test_api(l1.get());
  cc_bounds_size = l1_test_api.cc_layer()->bounds();
  EXPECT_EQ("140x180", cc_bounds_size.ToString());
  // No scale change, so no scale notification.
  EXPECT_EQ(0.0f, root_delegate.device_scale_factor());
  EXPECT_EQ(0.0f, l1_delegate.device_scale_factor());

  // Scale up to 2.0. Changing scale doesn't change the bounds in DIP.
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(2.0f, gfx::Size(500, 500),
                                   allocator.GetCurrentLocalSurfaceId());
  EXPECT_EQ("10,20 200x220", root->bounds().ToString());
  EXPECT_EQ("10,20 140x180", l1->bounds().ToString());
  // CC layer should still match the UI layer bounds.
  cc_bounds_size = root_test_api.cc_layer()->bounds();
  EXPECT_EQ("200x220", cc_bounds_size.ToString());
  cc_bounds_size = l1_test_api.cc_layer()->bounds();
  EXPECT_EQ("140x180", cc_bounds_size.ToString());
  // New scale factor must have been notified. Make sure painting happens at
  // right scale.
  EXPECT_EQ(2.0f, root_delegate.device_scale_factor());
  EXPECT_EQ(2.0f, l1_delegate.device_scale_factor());

  // Scale down back to 1.0f.
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(1.0f, gfx::Size(500, 500),
                                   allocator.GetCurrentLocalSurfaceId());
  EXPECT_EQ("10,20 200x220", root->bounds().ToString());
  EXPECT_EQ("10,20 140x180", l1->bounds().ToString());
  // CC layer should still match the UI layer bounds.
  cc_bounds_size = root_test_api.cc_layer()->bounds();
  EXPECT_EQ("200x220", cc_bounds_size.ToString());
  cc_bounds_size = l1_test_api.cc_layer()->bounds();
  EXPECT_EQ("140x180", cc_bounds_size.ToString());
  // New scale factor must have been notified. Make sure painting happens at
  // right scale.
  EXPECT_EQ(1.0f, root_delegate.device_scale_factor());
  EXPECT_EQ(1.0f, l1_delegate.device_scale_factor());

  root_delegate.reset();
  l1_delegate.reset();
  // Just changing the size shouldn't notify the scale change nor
  // trigger repaint.
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(1.0f, gfx::Size(1000, 1000),
                                   allocator.GetCurrentLocalSurfaceId());
  // No scale change, so no scale notification.
  EXPECT_EQ(0.0f, root_delegate.device_scale_factor());
  EXPECT_EQ(0.0f, l1_delegate.device_scale_factor());
}

TEST_P(LayerWithRealCompositorTest, ScaleReparent) {
  viz::ParentLocalSurfaceIdAllocator allocator;
  allocator.GenerateId();
  std::unique_ptr<Layer> root =
      CreateColorLayer(SK_ColorWHITE, gfx::Rect(10, 20, 200, 220));
  std::unique_ptr<Layer> l1 =
      CreateColorLayer(SK_ColorWHITE, gfx::Rect(10, 20, 140, 180));
  TestLayerDelegate l1_delegate;
  l1_delegate.AddColor(SK_ColorWHITE);
  l1->set_delegate(&l1_delegate);
  l1_delegate.set_layer_bounds(l1->bounds());

  GetCompositor()->SetScaleAndSize(1.0f, gfx::Size(500, 500),
                                   allocator.GetCurrentLocalSurfaceId());
  GetCompositor()->SetRootLayer(root.get());

  root->Add(l1.get());
  EXPECT_EQ("10,20 140x180", l1->bounds().ToString());
  ui::LayerTestApi l1_test_api(l1.get());
  gfx::Size cc_bounds_size = l1_test_api.cc_layer()->bounds();
  EXPECT_EQ("140x180", cc_bounds_size.ToString());
  EXPECT_EQ(0.0f, l1_delegate.device_scale_factor());

  // Remove l1 from root and change the scale.
  root->Remove(l1.get());
  EXPECT_EQ(NULL, l1->parent());
  EXPECT_EQ(NULL, l1->GetCompositor());
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(2.0f, gfx::Size(500, 500),
                                   allocator.GetCurrentLocalSurfaceId());
  // Sanity check on root and l1.
  EXPECT_EQ("10,20 200x220", root->bounds().ToString());
  cc_bounds_size = l1_test_api.cc_layer()->bounds();
  EXPECT_EQ("140x180", cc_bounds_size.ToString());

  root->Add(l1.get());
  EXPECT_EQ("10,20 140x180", l1->bounds().ToString());
  cc_bounds_size = l1_test_api.cc_layer()->bounds();
  EXPECT_EQ("140x180", cc_bounds_size.ToString());
  EXPECT_EQ(2.0f, l1_delegate.device_scale_factor());
}

// Verifies that when changing bounds on a layer that is invisible, and then
// made visible, the right thing happens:
// - if just a move, then no painting should happen.
// - if a resize, the layer should be repainted.
TEST_P(LayerWithDelegateTest, SetBoundsWhenInvisible) {
  std::unique_ptr<Layer> root =
      CreateLayerNotDrawn(gfx::Rect(0, 0, 1000, 1000));

  auto child = CreateLayer<LayerTextured>();
  child->SetBounds(gfx::Rect(0, 0, 500, 500));
  DrawTreeLayerDelegate delegate(child->bounds());
  child->set_delegate(&delegate);
  root->Add(child.get());

  // Paint once for initial damage.
  child->SetVisible(true);
  DrawTree(root.get());

  // Reset into invisible state.
  child->SetVisible(false);
  DrawTree(root.get());
  delegate.Reset();

  // Move layer.
  child->SetBounds(gfx::Rect(200, 200, 500, 500));
  child->SetVisible(true);
  DrawTree(root.get());
  EXPECT_FALSE(delegate.painted());

  // Reset into invisible state.
  child->SetVisible(false);
  DrawTree(root.get());
  delegate.Reset();

  // Resize layer.
  child->SetBounds(gfx::Rect(200, 200, 400, 400));
  child->SetVisible(true);
  DrawTree(root.get());
  EXPECT_TRUE(delegate.painted());
}

TEST_P(LayerWithDelegateTest, ExternalContent) {
  auto root = CreateLayerNotDrawn(gfx::Rect(0, 0, 1000, 1000));
  auto child = CreateLayer<LayerSurface>();

  child->SetBounds(gfx::Rect(0, 0, 10, 10));
  child->SetVisible(true);
  root->Add(child.get());

  viz::FrameSinkId frame_sink_id(1u, 1u);
  viz::ParentLocalSurfaceIdAllocator allocator;
  allocator.GenerateId();
  child->SetFallbackBackgroundColor(SkColors::kWhite);
  child->SetShowSurface(
      viz::SurfaceId(frame_sink_id, allocator.GetCurrentLocalSurfaceId()),
      gfx::Size(10, 10), cc::DeadlinePolicy::UseDefaultDeadline(), false);
  scoped_refptr<cc::Layer> after = ui::LayerTestApi(child.get()).cc_layer();
  const auto* surface = static_cast<cc::SurfaceLayer*>(after.get());
  EXPECT_TRUE(after.get());
  EXPECT_EQ(std::nullopt, surface->deadline_in_frames());

  allocator.GenerateId();
  child->SetFallbackBackgroundColor(SkColors::kWhite);
  child->SetShowSurface(
      viz::SurfaceId(frame_sink_id, allocator.GetCurrentLocalSurfaceId()),
      gfx::Size(10, 10), cc::DeadlinePolicy::UseSpecifiedDeadline(4u), false);
  EXPECT_EQ(4u, surface->deadline_in_frames());
}

TEST_P(LayerWithDelegateTest, ExternalContentMirroring) {
  auto layer = CreateLayer<LayerSurface>();
  layer->SetFallbackBackgroundColor(SkColors::kWhite);

  viz::SurfaceId surface_id(
      viz::FrameSinkId(0, 1),
      viz::LocalSurfaceId(2, base::UnguessableToken::Create()));
  layer->SetShowSurface(surface_id, gfx::Size(10, 10),
                        cc::DeadlinePolicy::UseDefaultDeadline(), false);

  const auto mirror = layer->Mirror();
  ui::LayerTestApi mirror_test_api(mirror.get());
  auto* const cc_layer = mirror_test_api.cc_layer();
  const auto* surface = static_cast<cc::SurfaceLayer*>(cc_layer);

  // Mirroring preserves surface state.
  EXPECT_EQ(surface_id, surface->surface_id());

  surface_id =
      viz::SurfaceId(viz::FrameSinkId(1, 2),
                     viz::LocalSurfaceId(3, base::UnguessableToken::Create()));
  layer->SetShowSurface(surface_id, gfx::Size(20, 20),
                        cc::DeadlinePolicy::UseDefaultDeadline(), false);

  // The mirror should continue to use the same cc_layer.
  EXPECT_EQ(cc_layer, ui::LayerTestApi(mirror.get()).cc_layer());
  layer->SetShowSurface(surface_id, gfx::Size(20, 20),
                        cc::DeadlinePolicy::UseDefaultDeadline(), false);

  // Surface updates propagate to the mirror.
  EXPECT_EQ(surface_id, surface->surface_id());
}

TEST_P(LayerWithDelegateTest, SurfaceLayerBackgroundColor) {
  auto layer = CreateLayer<LayerSurface>();
  ui::LayerTestApi test_api(layer.get());

  layer->SetFallbackBackgroundColor(SkColors::kRed);
  EXPECT_EQ(SkColors::kRed, layer->GetFallbackBackgroundColor());

  auto* surface = static_cast<cc::SurfaceLayer*>(test_api.cc_layer());
  EXPECT_EQ(SkColors::kRed, surface->background_color());

  layer->SetFallbackBackgroundColor(SkColors::kGreen);
  EXPECT_EQ(SkColors::kGreen, surface->background_color());
}

TEST_P(LayerWithDelegateTest, TransferableResourceMirroring) {
  auto layer = CreateLayer<LayerWithExternalTexture>();

  auto resource = viz::TransferableResource::Make(
      gpu::ClientSharedImage::CreateForTesting(),
      viz::TransferableResource::ResourceSource::kUI, gpu::SyncToken());
  bool release_callback_run = false;

  layer->SetTransferableResource(
      resource, base::BindOnce(ReturnMailbox, &release_callback_run),
      gfx::Size(10, 10));
  EXPECT_FALSE(release_callback_run);
  EXPECT_TRUE(layer->HasTransferableResource());

  auto mirror = layer->Mirror();
  ASSERT_TRUE(mirror->AsWithExternalTexture());
  EXPECT_TRUE(mirror->AsWithExternalTexture()->HasTransferableResource());

  // Clearing the resource on a mirror layer should not release the source layer
  // resource.
  mirror.reset();
  EXPECT_FALSE(release_callback_run);

  mirror = layer->Mirror();
  ASSERT_TRUE(mirror->AsWithExternalTexture());

  // Clearing the transferable resource on the source layer should clear it from
  // the mirror layer as well.
  layer->ClearTexture();
  EXPECT_TRUE(release_callback_run);
  EXPECT_FALSE(layer->HasTransferableResource());
  EXPECT_FALSE(mirror->AsWithExternalTexture()->HasTransferableResource());

  resource = viz::TransferableResource::Make(
      gpu::ClientSharedImage::CreateForTesting(),
      viz::TransferableResource::ResourceSource::kUI, gpu::SyncToken());
  release_callback_run = false;

  // Setting a transferable resource on the source layer should set it on the
  // mirror layers as well.
  layer->SetTransferableResource(
      resource, base::BindOnce(ReturnMailbox, &release_callback_run),
      gfx::Size(10, 10));
  EXPECT_FALSE(release_callback_run);
  EXPECT_TRUE(layer->HasTransferableResource());
  ASSERT_TRUE(mirror->AsWithExternalTexture());
  EXPECT_TRUE(mirror->AsWithExternalTexture()->HasTransferableResource());

  layer.reset();
}

// Verifies that layer filters still attached after changing implementation
// layer.
TEST_P(LayerWithDelegateTest, LayerFiltersSurvival) {
  auto layer = CreateLayer<LayerTextured>();
  layer->SetBounds(gfx::Rect(0, 0, 10, 10));
  ui::LayerTestApi layer_test_api(layer.get());
  EXPECT_TRUE(layer_test_api.cc_layer());
  EXPECT_EQ(0u, layer_test_api.cc_layer()->filters().size());

  layer->SetLayerGrayscale(0.5f);
  EXPECT_EQ(layer->layer_grayscale(), 0.5f);
  EXPECT_EQ(1u, layer_test_api.cc_layer()->filters().size());

  // Switching the underlying cc layer should preserve the filters.
  scoped_refptr<cc::Layer> before = layer_test_api.cc_layer();
  EXPECT_TRUE(layer_test_api.SwitchToTexturedLayer());
  EXPECT_EQ(layer->layer_grayscale(), 0.5f);
  EXPECT_TRUE(layer_test_api.cc_layer());
  EXPECT_NE(before.get(), layer_test_api.cc_layer());
  EXPECT_EQ(1u, layer_test_api.cc_layer()->filters().size());
}

// Tests Layer::AddThreadedAnimation and Layer::RemoveThreadedAnimation.
TEST_P(LayerWithRealCompositorTest, AddRemoveThreadedAnimations) {
  auto root = CreateLayer<LayerTextured>();
  auto l1 = CreateLayer<LayerTextured>();
  auto l2 = CreateLayer<LayerTextured>();

  l1->SetAnimator(LayerAnimator::CreateImplicitAnimator());
  l2->SetAnimator(LayerAnimator::CreateImplicitAnimator());

  auto* animation1 = l1->GetAnimator()->GetAnimationForTesting();
  auto* animation2 = l2->GetAnimator()->GetAnimationForTesting();

  EXPECT_FALSE(animation1->keyframe_effect()->has_any_keyframe_model());

  // Trigger a threaded animation.
  l1->SetOpacity(0.5f);

  EXPECT_TRUE(animation1->keyframe_effect()->has_any_keyframe_model());

  // Ensure we can remove a pending threaded animation.
  l1->GetAnimator()->StopAnimating();

  EXPECT_FALSE(animation1->keyframe_effect()->has_any_keyframe_model());

  // Trigger another threaded animation.
  l1->SetOpacity(0.2f);

  EXPECT_TRUE(animation1->keyframe_effect()->has_any_keyframe_model());

  root->Add(l1.get());
  GetCompositor()->SetRootLayer(root.get());

  // Now l1 is part of a tree.
  EXPECT_TRUE(animation1->keyframe_effect()->has_any_keyframe_model());

  l1->SetOpacity(0.1f);
  // IMMEDIATELY_SET_NEW_TARGET is a default preemption strategy for conflicting
  // animations.
  EXPECT_FALSE(animation1->keyframe_effect()->has_any_keyframe_model());

  // Adding a layer to an existing tree.
  l2->SetOpacity(0.5f);
  EXPECT_TRUE(animation2->keyframe_effect()->has_any_keyframe_model());

  l1->Add(l2.get());
  EXPECT_TRUE(animation2->keyframe_effect()->has_any_keyframe_model());
}

// Tests that in-progress threaded animations complete when a Layer's
// cc::Layer changes.
TEST_P(LayerWithRealCompositorTest, SwitchCCLayerAnimations) {
  auto root = CreateLayer<LayerTextured>();
  auto l1 = CreateLayer<LayerTextured>();
  GetCompositor()->SetRootLayer(root.get());
  root->Add(l1.get());

  l1->SetAnimator(LayerAnimator::CreateImplicitAnimator());

  EXPECT_FLOAT_EQ(l1->opacity(), 1.0f);

  // Trigger a threaded animation.
  l1->SetOpacity(0.5f);

  // Change l1's cc::Layer.
  ui::LayerTestApi l1_test_api(l1.get());
  ASSERT_TRUE(l1_test_api.SwitchToTexturedLayer());

  // Ensure that the opacity animation completed.
  EXPECT_FLOAT_EQ(l1->opacity(), 0.5f);
}

// Tests that when a LAYER_SOLID_COLOR has its CC layer switched, that
// opaqueness and color set while not animating, are maintained.
TEST_P(LayerWithRealCompositorTest, SwitchCCLayerSolidColorNotAnimating) {
  auto root = CreateLayer<LayerSolidColor>();
  GetCompositor()->SetRootLayer(root.get());
  root->SetColor(SkColors::kTransparent);

  EXPECT_FALSE(root->fills_bounds_opaquely());
  EXPECT_FALSE(
      root->GetAnimator()->IsAnimatingProperty(LayerAnimationElement::COLOR));
  EXPECT_EQ(SkColors::kTransparent, root->background_color());
  EXPECT_EQ(SkColors::kTransparent, root->GetTargetColor());

  // Changing the underlying layer should not affect targets.
  ui::LayerTestApi root_test_api(root.get());
  ASSERT_TRUE(root_test_api.SwitchToSolidColorLayer());

  EXPECT_FALSE(root->fills_bounds_opaquely());
  EXPECT_FALSE(
      root->GetAnimator()->IsAnimatingProperty(LayerAnimationElement::COLOR));
  EXPECT_EQ(SkColors::kTransparent, root->background_color());
  EXPECT_EQ(SkColors::kTransparent, root->GetTargetColor());
}

// Tests that when a LAYER_SOLID_COLOR has its CC layer switched during an
// animation of its opaquness and color, that both the current values, and the
// targets are maintained.
TEST_P(LayerWithRealCompositorTest, SwitchCCLayerSolidColorWhileAnimating) {
  auto root = CreateLayer<LayerSolidColor>();
  GetCompositor()->SetRootLayer(root.get());
  root->SetColor(SkColors::kBlack);

  EXPECT_TRUE(root->fills_bounds_opaquely());
  EXPECT_EQ(SkColors::kBlack, root->GetTargetColor());

  auto long_duration_animation =
      std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
          gfx::ScopedAnimationDurationScaleMode::SLOW_DURATION);
  {
    ui::ScopedLayerAnimationSettings animation(root->GetAnimator());
    animation.SetTransitionDuration(base::Milliseconds(1000));
    root->SetColor(SkColors::kTransparent);
  }

  EXPECT_TRUE(root->fills_bounds_opaquely());
  EXPECT_TRUE(
      root->GetAnimator()->IsAnimatingProperty(LayerAnimationElement::COLOR));
  EXPECT_EQ(SkColors::kBlack, root->background_color());
  EXPECT_EQ(SkColors::kTransparent, root->GetTargetColor());

  // Changing the underlying layer should not affect targets.
  ui::LayerTestApi root_test_api(root.get());
  ASSERT_TRUE(root_test_api.SwitchToSolidColorLayer());

  EXPECT_TRUE(root->fills_bounds_opaquely());
  EXPECT_TRUE(
      root->GetAnimator()->IsAnimatingProperty(LayerAnimationElement::COLOR));
  EXPECT_EQ(SkColors::kBlack, root->background_color());
  EXPECT_EQ(SkColors::kTransparent, root->GetTargetColor());

  // End all animations.
  root->GetAnimator()->StopAnimating();
  EXPECT_FALSE(root->fills_bounds_opaquely());
  EXPECT_FALSE(
      root->GetAnimator()->IsAnimatingProperty(LayerAnimationElement::COLOR));
  EXPECT_EQ(SkColors::kTransparent, root->background_color());
  EXPECT_EQ(SkColors::kTransparent, root->GetTargetColor());
}

// Tests that when a layer with cache_render_surface flag has its CC layer
// switched, that the cache_render_surface flag is maintained.
TEST_P(LayerWithRealCompositorTest, SwitchCCLayerCacheRenderSurface) {
  auto root = CreateLayer<LayerTextured>();
  auto l1 = CreateLayer<LayerTextured>();
  GetCompositor()->SetRootLayer(root.get());
  root->Add(l1.get());

  ScopedCacheRenderSurfaceLock cache_render_surface_lock(l1.get());

  // Change l1's cc::Layer.
  ui::LayerTestApi l1_test_api(l1.get());
  ASSERT_TRUE(l1_test_api.SwitchToTexturedLayer());

  // Ensure that the cache_render_surface flag is maintained.
  EXPECT_TRUE(l1_test_api.cc_layer()->cache_render_surface());
}

// Tests that when a layer with masks_to_bounds flag has its CC layer switched,
// that the masks_to_bounds flag is maintained.
TEST_P(LayerWithRealCompositorTest, SwitchCCLayerMasksToBounds) {
  auto root(CreateLayer<LayerTextured>());
  auto l1(CreateLayer<LayerTextured>());
  GetCompositor()->SetRootLayer(root.get());
  root->Add(l1.get());

  l1->SetMasksToBounds(true);
  ui::LayerTestApi l1_test_api(l1.get());
  EXPECT_TRUE(l1_test_api.cc_layer()->masks_to_bounds());

  // Change l1's cc::Layer.
  ASSERT_TRUE(l1_test_api.SwitchToTexturedLayer());

  // Ensure that the masks_to_bounds flag is maintained.
  EXPECT_TRUE(l1_test_api.cc_layer()->masks_to_bounds());
}

// Triggerring a OnDeviceScaleFactorChanged while a layer is undergoing
// transform animation, may cause a crash. This is because an animation observer
// may mutate the tree, e.g. deleting a layer, changing ancestor z-order etc,
// which breaks the tree traversal and might lead to a use-after-free seg fault.
TEST_P(LayerWithRealCompositorTest, TreeMutationDuringScaleFactorChange) {
  TestCallbackAnimationObserver animation_observer;

  auto root = CreateLayer<LayerSolidColor>();
  GetCompositor()->SetRootLayer(root.get());

  // Tests scenarios that |layer_to_delete| is deleted when animation ends.

  auto layer_to_delete = CreateLayer<LayerSolidColor>();
  animation_observer.SetCallback(
      base::BindLambdaForTesting([&]() { layer_to_delete.reset(); }));

  root->Add(layer_to_delete.get());

  EXPECT_EQ(gfx::Transform(), layer_to_delete->GetTargetTransform());

  gfx::Transform transform;
  transform.Scale(2, 1);
  transform.Translate(10, 5);

  auto long_duration_animation =
      std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
          gfx::ScopedAnimationDurationScaleMode::SLOW_DURATION);
  {
    ui::ScopedLayerAnimationSettings animation(layer_to_delete->GetAnimator());
    animation.AddObserver(&animation_observer);
    animation.SetTransitionDuration(base::Milliseconds(1000));
    layer_to_delete->SetTransform(transform);
  }

  // This call should not crash.
  root->OnDeviceScaleFactorChanged(2.f);
  // |layer_to_delete| should be gone.
  EXPECT_FALSE(layer_to_delete);

  layer_to_delete = CreateLayer<LayerSolidColor>();
  animation_observer.SetCallback(
      base::BindLambdaForTesting([&]() { layer_to_delete.reset(); }));

  auto child = CreateLayer<LayerSolidColor>();

  root->Add(layer_to_delete.get());
  layer_to_delete->Add(child.get());

  {
    ui::ScopedLayerAnimationSettings animation(layer_to_delete->GetAnimator());
    animation.AddObserver(&animation_observer);
    animation.SetTransitionDuration(base::Milliseconds(1000));
    layer_to_delete->SetTransform(transform);
  }

  // This call should not crash.
  root->OnDeviceScaleFactorChanged(1.5f);
  // |layer_to_delete| should be gone.
  EXPECT_FALSE(layer_to_delete);

  layer_to_delete = CreateLayer<LayerSolidColor>();
  animation_observer.SetCallback(
      base::BindLambdaForTesting([&]() { layer_to_delete.reset(); }));

  auto child2 = CreateLayer<LayerSolidColor>();

  root->Add(layer_to_delete.get());
  layer_to_delete->Add(child.get());
  layer_to_delete->Add(child2.get());

  {
    ui::ScopedLayerAnimationSettings animation(child->GetAnimator());
    animation.AddObserver(&animation_observer);
    animation.SetTransitionDuration(base::Milliseconds(1000));
    child->SetTransform(transform);
  }

  // This call should not crash.
  root->OnDeviceScaleFactorChanged(2.f);
  // |layer_to_delete| should be gone.
  EXPECT_FALSE(layer_to_delete);

  // Tests scenarios that the tree is changed when animation ends.

  root->Add(child.get());
  root->Add(child2.get());

  animation_observer.SetCallback(base::BindLambdaForTesting(
      [&]() { root->StackChildrenAtBottom({child2.get()}); }));

  long_duration_animation =
      std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
          gfx::ScopedAnimationDurationScaleMode::SLOW_DURATION);
  {
    ui::ScopedLayerAnimationSettings animation(child->GetAnimator());
    animation.AddObserver(&animation_observer);
    animation.SetTransitionDuration(base::Milliseconds(1000));
    child->SetTransform(transform);
  }

  // This call should not crash.
  root->OnDeviceScaleFactorChanged(1.5f);
}

// Tests that the animators in the layer tree is added to the
// animator-collection when the root-layer is set to the compositor.
TEST_P(LayerWithDelegateTest, RootLayerAnimatorsInCompositor) {
  auto root = CreateLayer<LayerSolidColor>();
  std::unique_ptr<Layer> child =
      CreateColorLayer(SK_ColorRED, gfx::Rect(10, 10));
  child->SetAnimator(LayerAnimator::CreateImplicitAnimator());
  child->SetOpacity(0.5f);
  root->Add(child.get());

  EXPECT_FALSE(compositor()->layer_animator_collection()->HasActiveAnimators());
  compositor()->SetRootLayer(root.get());
  EXPECT_TRUE(compositor()->layer_animator_collection()->HasActiveAnimators());
}

// Tests that adding/removing a layer adds/removes the animator from its entire
// subtree from the compositor's animator-collection.
TEST_P(LayerWithDelegateTest, AddRemoveLayerUpdatesAnimatorsFromSubtree) {
  auto root = CreateLayer<LayerTextured>();
  auto child = CreateLayer<LayerTextured>();
  std::unique_ptr<Layer> grandchild =
      CreateColorLayer(SK_ColorRED, gfx::Rect(10, 10));
  root->Add(child.get());
  child->Add(grandchild.get());
  compositor()->SetRootLayer(root.get());

  grandchild->SetAnimator(LayerAnimator::CreateImplicitAnimator());
  grandchild->SetOpacity(0.5f);
  EXPECT_TRUE(compositor()->layer_animator_collection()->HasActiveAnimators());

  root->Remove(child.get());
  EXPECT_FALSE(compositor()->layer_animator_collection()->HasActiveAnimators());

  root->Add(child.get());
  EXPECT_TRUE(compositor()->layer_animator_collection()->HasActiveAnimators());
}

TEST_P(LayerWithDelegateTest, DestroyingLayerRemovesTheAnimatorFromCollection) {
  auto root = CreateLayer<LayerTextured>();
  auto child = CreateLayer<LayerTextured>();
  root->Add(child.get());
  compositor()->SetRootLayer(root.get());

  child->SetAnimator(LayerAnimator::CreateImplicitAnimator());
  child->SetOpacity(0.5f);
  EXPECT_TRUE(compositor()->layer_animator_collection()->HasActiveAnimators());

  child.reset();
  EXPECT_FALSE(compositor()->layer_animator_collection()->HasActiveAnimators());
}

// A LayerAnimationObserver that removes a child layer from a parent when an
// animation completes.
class LayerRemovingLayerAnimationObserver : public LayerAnimationObserver {
 public:
  LayerRemovingLayerAnimationObserver(Layer* root, Layer* child)
      : root_(root), child_(child) {}

  LayerRemovingLayerAnimationObserver(
      const LayerRemovingLayerAnimationObserver&) = delete;
  LayerRemovingLayerAnimationObserver& operator=(
      const LayerRemovingLayerAnimationObserver&) = delete;

  // LayerAnimationObserver:
  void OnLayerAnimationEnded(LayerAnimationSequence* sequence) override {
    root_->Remove(child_);
  }

  void OnLayerAnimationAborted(LayerAnimationSequence* sequence) override {
    root_->Remove(child_);
  }

  void OnLayerAnimationScheduled(LayerAnimationSequence* sequence) override {}

 private:
  raw_ptr<Layer> root_;
  raw_ptr<Layer> child_;
};

// Verifies that empty LayerAnimators are not left behind when removing child
// Layers that own an empty LayerAnimator. See http://crbug.com/552037.
TEST_P(LayerWithDelegateTest, NonAnimatingAnimatorsAreRemovedFromCollection) {
  auto root = CreateLayer<LayerTextured>();
  auto parent = CreateLayer<LayerTextured>();
  auto child = CreateLayer<LayerTextured>();
  root->Add(parent.get());
  parent->Add(child.get());
  compositor()->SetRootLayer(root.get());

  child->SetAnimator(LayerAnimator::CreateDefaultAnimator());

  LayerRemovingLayerAnimationObserver observer(root.get(), parent.get());
  child->GetAnimator()->AddObserver(&observer);

  std::unique_ptr<LayerAnimationElement> element =
      ui::LayerAnimationElement::CreateOpacityElement(0.5f, base::Seconds(1));
  LayerAnimationSequence* sequence =
      new LayerAnimationSequence(std::move(element));

  child->GetAnimator()->StartAnimation(sequence);
  EXPECT_TRUE(compositor()->layer_animator_collection()->HasActiveAnimators());

  child->GetAnimator()->StopAnimating();
  EXPECT_FALSE(root->Contains(parent.get()));
  EXPECT_FALSE(compositor()->layer_animator_collection()->HasActiveAnimators());
}

namespace {

std::string Vector2dFTo100thPrecisionString(const gfx::Vector2dF& vector) {
  return base::StringPrintf("%.2f %0.2f", vector.x(), vector.y());
}

}  // namespace

TEST_P(LayerWithRealCompositorTest, SnapLayerToPixels) {
  auto root = CreateLayer<LayerTextured>();
  auto c1 = CreateLayer<LayerTextured>();
  auto c11 = CreateLayer<LayerTextured>();

  viz::ParentLocalSurfaceIdAllocator allocator;
  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(1.25f, gfx::Size(100, 100),
                                   allocator.GetCurrentLocalSurfaceId());
  GetCompositor()->SetRootLayer(root.get());
  root->Add(c1.get());
  c1->Add(c11.get());

  root->SetBounds(gfx::Rect(0, 0, 100, 100));
  c1->SetBounds(gfx::Rect(1, 1, 10, 10));
  c11->SetBounds(gfx::Rect(1, 1, 10, 10));
  // 1 at 1.25 scale = 1.25 : (-0.25) / 1.25 = -0.20
  EXPECT_EQ("-0.20 -0.20",
            Vector2dFTo100thPrecisionString(c11->GetSubpixelOffset()));

  allocator.GenerateId();
  GetCompositor()->SetScaleAndSize(1.5f, gfx::Size(100, 100),
                                   allocator.GetCurrentLocalSurfaceId());
  // 1 at 1.5 scale = 1.5 : (round(1.5) - 1.5) / 1.5 = 0.33
  EXPECT_EQ("0.33 0.33",
            Vector2dFTo100thPrecisionString(c11->GetSubpixelOffset()));

  c11->SetBounds(gfx::Rect(2, 2, 10, 10));
  // 2 at 1.5 scale = 3 : (round(3) - 3) / 1.5 = 0
  EXPECT_EQ("0.00 0.00",
            Vector2dFTo100thPrecisionString(c11->GetSubpixelOffset()));
}

// Verify that LayerDelegate::OnLayerBoundsChanged() is called when the bounds
// are set without an animation.
TEST(LayerDelegateTest, OnLayerBoundsChanged) {
  auto layer = std::make_unique<LayerTextured>();
  testing::StrictMock<TestLayerDelegate> delegate;
  layer->set_delegate(&delegate);
  const gfx::Rect initial_bounds = layer->bounds();
  constexpr gfx::Rect kTargetBounds(1, 2, 3, 4);
  EXPECT_CALL(delegate,
              OnLayerBoundsChanged(initial_bounds,
                                   PropertyChangeReason::NOT_FROM_ANIMATION))
      .WillOnce([&](const gfx::Rect&, PropertyChangeReason) {
        // Verify that |layer->bounds()| returns the correct value when the
        // delegate is notified.
        EXPECT_EQ(layer->bounds(), kTargetBounds);
      });
  layer->SetBounds(kTargetBounds);
}

// Verify that LayerDelegate::OnLayerBoundsChanged() is called at every step of
// a bounds animation.
TEST(LayerDelegateTest, OnLayerBoundsChangedAnimation) {
  gfx::ScopedAnimationDurationScaleMode scoped_animation_duration_scale_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  LayerAnimatorTestController test_controller(
      LayerAnimator::CreateImplicitAnimator());
  LayerAnimator* const animator = test_controller.animator();

  auto layer = std::make_unique<LayerTextured>();
  testing::StrictMock<TestLayerDelegate> delegate;
  layer->set_delegate(&delegate);
  layer->SetAnimator(animator);

  const gfx::Rect initial_bounds = layer->bounds();
  constexpr gfx::Rect kTargetBounds(10, 20, 30, 40);
  const gfx::Rect step_bounds =
      gfx::Tween::RectValueBetween(0.5, initial_bounds, kTargetBounds);

  // Start the animation.
  std::unique_ptr<LayerAnimationElement> element =
      LayerAnimationElement::CreateBoundsElement(kTargetBounds,
                                                 base::Seconds(1));
  ASSERT_FALSE(element->IsThreaded(layer.get()));
  LayerAnimationElement* element_raw = element.get();
  animator->StartAnimation(new LayerAnimationSequence(std::move(element)));
  testing::Mock::VerifyAndClear(&delegate);

  // Progress the animation.
  EXPECT_CALL(delegate,
              OnLayerBoundsChanged(initial_bounds,
                                   PropertyChangeReason::FROM_ANIMATION))
      .WillOnce([&](const gfx::Rect&, PropertyChangeReason) {
        // Verify that |layer->bounds()| returns the correct value when the
        // delegate is notified.
        EXPECT_EQ(layer->bounds(), step_bounds);
        EXPECT_TRUE(
            animator->IsAnimatingProperty(LayerAnimationElement::BOUNDS));
      });
  test_controller.Step(element_raw->duration() / 2);
  testing::Mock::VerifyAndClear(&delegate);

  // End the animation.
  EXPECT_CALL(delegate, OnLayerBoundsChanged(
                            step_bounds, PropertyChangeReason::FROM_ANIMATION))
      .WillOnce([&](const gfx::Rect&, PropertyChangeReason) {
        // Verify that |layer->bounds()| returns the correct value when the
        // delegate is notified.
        EXPECT_EQ(layer->bounds(), kTargetBounds);
        EXPECT_FALSE(
            animator->IsAnimatingProperty(LayerAnimationElement::BOUNDS));
      });
  test_controller.Step(element_raw->duration() / 2);
  testing::Mock::VerifyAndClear(&delegate);
}

// Verify that LayerDelegate::OnLayerTransformed() is called when the transform
// is set without an animation.
TEST(LayerDelegateTest, OnLayerTransformed) {
  auto layer = std::make_unique<LayerTextured>();
  testing::StrictMock<TestLayerDelegate> delegate;
  layer->set_delegate(&delegate);
  gfx::Transform target_transform1;
  target_transform1.Skew(10.0f, 5.0f);
  {
    EXPECT_CALL(delegate,
                OnLayerTransformed(gfx::Transform(),
                                   PropertyChangeReason::NOT_FROM_ANIMATION))
        .WillOnce(
            [&](const gfx::Transform& old_transform, PropertyChangeReason) {
              // Verify that |layer->transform()| returns the correct value when
              // the delegate is notified.
              EXPECT_EQ(target_transform1, layer->transform());
            });
    layer->SetTransform(target_transform1);
  }
  gfx::Transform target_transform2;
  target_transform2.Skew(15.0f, 5.0f);
  EXPECT_CALL(delegate,
              OnLayerTransformed(target_transform1,
                                 PropertyChangeReason::NOT_FROM_ANIMATION))
      .WillOnce([&](const gfx::Transform& old_transform, PropertyChangeReason) {
        // Verify that |layer->transform()| returns the correct value when
        // the delegate is notified.
        EXPECT_EQ(target_transform2, layer->transform());
      });
  layer->SetTransform(target_transform2);
}

// Verify that LayerDelegate::OnLayerTransformed() is not called when the
// transform isn't actually changed.
TEST(LayerDelegateTest, OnLayerTransformedNotCalledWhenUnchanged) {
  auto layer = std::make_unique<LayerTextured>();
  testing::StrictMock<TestLayerDelegate> delegate;
  layer->set_delegate(&delegate);

  gfx::Transform target_transform;
  EXPECT_CALL(delegate, OnLayerTransformed).Times(0);
  layer->SetTransform(target_transform);
}

// Verify that LayerDelegate::OnLayerTransformed() is called at every step of a
// non-threaded transform transition.
TEST(LayerDelegateTest, OnLayerTransformedNonThreadedAnimation) {
  gfx::ScopedAnimationDurationScaleMode scoped_animation_duration_scale_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  LayerAnimatorTestController test_controller(
      LayerAnimator::CreateImplicitAnimator());
  LayerAnimator* const animator = test_controller.animator();

  auto layer = std::make_unique<LayerTextured>();
  testing::StrictMock<TestLayerDelegate> delegate;
  layer->set_delegate(&delegate);
  layer->SetAnimator(animator);

  auto interpolated_transform = std::make_unique<InterpolatedRotation>(10, 45);
  const gfx::Transform initial_transform =
      interpolated_transform->Interpolate(0.0);
  const gfx::Transform step_transform =
      interpolated_transform->Interpolate(0.5);
  const gfx::Transform target_transform =
      interpolated_transform->Interpolate(1.0);

  // Start the animation.
  std::unique_ptr<LayerAnimationElement> element =
      LayerAnimationElement::CreateInterpolatedTransformElement(
          std::move(interpolated_transform), base::Seconds(1));
  // The LayerAnimationElement returned by CreateInterpolatedTransformElement()
  // is non-threaded.
  ASSERT_FALSE(element->IsThreaded(layer.get()));
  LayerAnimationElement* element_raw = element.get();
  EXPECT_CALL(delegate,
              OnLayerTransformed(gfx::Transform(),
                                 PropertyChangeReason::FROM_ANIMATION))
      .WillOnce([&](const gfx::Transform& old_transform, PropertyChangeReason) {
        // Verify that |layer->transform()| returns the correct value when the
        // delegate is notified.
        EXPECT_EQ(layer->transform(), initial_transform);
        EXPECT_TRUE(
            animator->IsAnimatingProperty(LayerAnimationElement::TRANSFORM));
      });
  animator->StartAnimation(new LayerAnimationSequence(std::move(element)));
  testing::Mock::VerifyAndClear(&delegate);

  // Progress the animation.
  EXPECT_CALL(delegate,
              OnLayerTransformed(initial_transform,
                                 PropertyChangeReason::FROM_ANIMATION))
      .WillOnce([&](const gfx::Transform& old_transform, PropertyChangeReason) {
        // Verify that |layer->transform()| returns the correct value when
        // the delegate is notified.
        EXPECT_EQ(layer->transform(), step_transform);
      });
  test_controller.Step(element_raw->duration() / 2);
  testing::Mock::VerifyAndClear(&delegate);

  // End the animation.
  EXPECT_CALL(
      delegate,
      OnLayerTransformed(step_transform, PropertyChangeReason::FROM_ANIMATION))
      .WillOnce([&](const gfx::Transform& old_transform, PropertyChangeReason) {
        // Verify that |layer->transform()| returns the correct value when the
        // delegate is notified.
        EXPECT_EQ(layer->transform(), target_transform);
        EXPECT_FALSE(
            animator->IsAnimatingProperty(LayerAnimationElement::TRANSFORM));
      });
  test_controller.Step(element_raw->duration() / 2);
  testing::Mock::VerifyAndClear(&delegate);
}

// Verify that LayerDelegate::OnLayerTransformed() is called at the end of a
// threaded transform transition.
TEST(LayerDelegateTest, OnLayerTransformedThreadedAnimation) {
  gfx::ScopedAnimationDurationScaleMode scoped_animation_duration_scale_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  LayerAnimatorTestController test_controller(
      LayerAnimator::CreateImplicitAnimator());
  LayerAnimator* const animator = test_controller.animator();

  auto layer = std::make_unique<LayerTextured>();
  testing::StrictMock<TestLayerDelegate> delegate;
  layer->set_delegate(&delegate);
  layer->SetAnimator(animator);

  // Start the animation.
  gfx::Transform initial_transform = layer->transform();
  gfx::Transform target_transform;
  target_transform.Skew(10.0f, 5.0f);
  std::unique_ptr<LayerAnimationElement> element =
      LayerAnimationElement::CreateTransformElement(target_transform,
                                                    base::Seconds(1));
  ASSERT_TRUE(element->IsThreaded(layer.get()));
  LayerAnimationElement* element_raw = element.get();
  // At the beginning, setting the transform actually does not change, so
  // OnLayerTransformed isn't called.
  EXPECT_CALL(delegate,
              OnLayerTransformed(gfx::Transform(),
                                 PropertyChangeReason::FROM_ANIMATION))
      .Times(0);
  animator->StartAnimation(new LayerAnimationSequence(std::move(element)));
  testing::Mock::VerifyAndClear(&delegate);
  test_controller.StartThreadedAnimationsIfNeeded();

  // End the animation.
  EXPECT_CALL(delegate,
              OnLayerTransformed(initial_transform,
                                 PropertyChangeReason::FROM_ANIMATION))
      .WillOnce([&](const gfx::Transform& old_transform, PropertyChangeReason) {
        // Verify that |layer->transform()| returns the correct value when the
        // delegate is notified.
        EXPECT_EQ(layer->transform(), target_transform);
        EXPECT_FALSE(
            animator->IsAnimatingProperty(LayerAnimationElement::TRANSFORM));
      });
  test_controller.Step(
      element_raw->duration() +
      (element_raw->effective_start_time() - animator->last_step_time()));
  testing::Mock::VerifyAndClear(&delegate);
}

// Verify that LayerDelegate::OnLayerOpacityChanged() is called when the opacity
// is set without an animation.
TEST(LayerDelegateTest, OnLayerOpacityChanged) {
  auto layer = std::make_unique<LayerTextured>();
  testing::StrictMock<TestLayerDelegate> delegate;
  layer->set_delegate(&delegate);
  constexpr float kTargetOpacity = 0.5f;
  EXPECT_CALL(delegate,
              OnLayerOpacityChanged(PropertyChangeReason::NOT_FROM_ANIMATION))
      .WillOnce([&](PropertyChangeReason) {
        // Verify that |layer->opacity()| returns the correct value when the
        // delegate is notified.
        EXPECT_EQ(layer->opacity(), kTargetOpacity);
      });
  layer->SetOpacity(kTargetOpacity);
}

// Verify that LayerDelegate::OnLayerOpacityChanged() is called at the beginning
// and at the end of a threaded opacity animation.
TEST(LayerDelegateTest, OnLayerOpacityChangedAnimation) {
  gfx::ScopedAnimationDurationScaleMode scoped_animation_duration_scale_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  LayerAnimatorTestController test_controller(
      LayerAnimator::CreateImplicitAnimator());
  LayerAnimator* const animator = test_controller.animator();

  auto layer = std::make_unique<LayerTextured>();
  testing::StrictMock<TestLayerDelegate> delegate;
  layer->set_delegate(&delegate);
  layer->SetAnimator(animator);

  // Start the animation.
  const float initial_opacity = layer->opacity();
  const float kTargetOpacity = 0.5f;
  std::unique_ptr<LayerAnimationElement> element =
      LayerAnimationElement::CreateOpacityElement(kTargetOpacity,
                                                  base::Seconds(1));
  ASSERT_TRUE(element->IsThreaded(layer.get()));
  LayerAnimationElement* element_raw = element.get();
  EXPECT_CALL(delegate,
              OnLayerOpacityChanged(PropertyChangeReason::FROM_ANIMATION))
      .WillOnce([&](PropertyChangeReason) {
        // Verify that |layer->opacity()| returns the correct value when the
        // delegate is notified.
        EXPECT_EQ(layer->opacity(), initial_opacity);
        EXPECT_TRUE(
            animator->IsAnimatingProperty(LayerAnimationElement::OPACITY));
      });
  animator->StartAnimation(new LayerAnimationSequence(std::move(element)));
  testing::Mock::VerifyAndClear(&delegate);
  test_controller.StartThreadedAnimationsIfNeeded();

  // End the animation.
  EXPECT_CALL(delegate,
              OnLayerOpacityChanged(PropertyChangeReason::FROM_ANIMATION))
      .WillOnce([&](PropertyChangeReason) {
        // Verify that |layer->opacity()| returns the correct value when the
        // delegate is notified.
        EXPECT_EQ(layer->opacity(), kTargetOpacity);
        EXPECT_FALSE(
            animator->IsAnimatingProperty(LayerAnimationElement::OPACITY));
      });
  test_controller.Step(
      element_raw->duration() +
      (element_raw->effective_start_time() - animator->last_step_time()));
  testing::Mock::VerifyAndClear(&delegate);
}

// Verify that LayerDelegate::OnLayerAlphaShapeChanged() is called when the
// alpha shape of a layer is set.
TEST(LayerDelegateTest, OnLayerAlphaShapeChanged) {
  auto layer = std::make_unique<LayerTextured>();
  testing::StrictMock<TestLayerDelegate> delegate;
  layer->set_delegate(&delegate);

  // Set an alpha shape for the layer. Expect the delegate to be notified.
  auto shape = std::make_unique<Layer::ShapeRects>();
  shape->emplace_back(0, 0, 10, 20);
  EXPECT_CALL(delegate, OnLayerAlphaShapeChanged());
  layer->SetAlphaShape(std::move(shape));
  testing::Mock::VerifyAndClear(&delegate);

  // Clear the alpha shape for the layer. Expect the delegate to be notified.
  EXPECT_CALL(delegate, OnLayerAlphaShapeChanged());
  layer->SetAlphaShape(nullptr);
  testing::Mock::VerifyAndClear(&delegate);
}

TEST_P(LayerWithRealCompositorTest, CompositorAnimationObserverTest) {
  auto root = CreateLayer<LayerTextured>();

  root->SetAnimator(LayerAnimator::CreateImplicitAnimator());

  TestCompositorAnimationObserver animation_observer(GetCompositor());
  EXPECT_EQ(0u, animation_observer.animation_step_count());

  root->SetOpacity(0.5f);
  WaitForDraw();
  EXPECT_EQ(1u, animation_observer.animation_step_count());

  EXPECT_FALSE(animation_observer.shutdown());
  ResetCompositor();
  EXPECT_TRUE(animation_observer.shutdown());
}

TEST_P(LayerWithRealCompositorTest, NoContentNoDraw) {
  std::unique_ptr<Layer> root =
      CreateLayerNotDrawn(gfx::Rect(0, 0, 1000, 1000));
  WaitForDraw();
  ASSERT_FALSE(GetLayerTreeHost()->CommitRequested());
  TestCompositorAnimationObserver animation_observer(GetCompositor());
  root->SetBounds({10, 10, 1000, 1000});
  EXPECT_FALSE(GetLayerTreeHost()->CommitRequested());
  root->SetBounds({100, 100});
  EXPECT_FALSE(GetLayerTreeHost()->CommitRequested());
}

namespace {

class ReentrantDestroyObserver : public LayerObserver {
 public:
  ReentrantDestroyObserver() = default;
  ReentrantDestroyObserver(const ReentrantDestroyObserver&) = delete;
  ReentrantDestroyObserver& operator=(const ReentrantDestroyObserver&) = delete;

  // LayerObserver:
  void LayerDestroyed(Layer* layer) override {
    if (!deleted_) {
      deleted_ = true;
      delete layer;
    }
  }

 private:
  bool deleted_ = false;
};

class CallbackOnScaleFactorDelegate : public LayerDelegate {
 public:
  explicit CallbackOnScaleFactorDelegate(base::OnceClosure callback)
      : callback_(std::move(callback)) {}
  CallbackOnScaleFactorDelegate(const CallbackOnScaleFactorDelegate&) = delete;
  CallbackOnScaleFactorDelegate& operator=(
      const CallbackOnScaleFactorDelegate&) = delete;

  // LayerDelegate:
  void OnPaintLayer(const PaintContext& context) override {}
  void OnDeviceScaleFactorChanged(float old_device_scale_factor,
                                  float new_device_scale_factor) override {
    if (callback_) {
      std::move(callback_).Run();
    }
  }

 private:
  base::OnceClosure callback_;
};

void StartBoundsAnimation(Layer* layer, LayerAnimationObserver* observer) {
  LayerAnimator* animator = layer->GetAnimator();
  animator->set_disable_timer_for_test(true);
  auto sequence = std::make_unique<LayerAnimationSequence>(
      LayerAnimationElement::CreateBoundsElement({10, 20, 100, 100},
                                                 base::Seconds(1)));
  sequence->AddObserver(observer);
  animator->StartAnimation(sequence.release());
  ASSERT_TRUE(animator->is_animating());
}

void StartOpacityAnimation(Layer* layer, LayerAnimationObserver* observer) {
  LayerAnimator* animator = layer->GetAnimator();
  animator->set_disable_timer_for_test(true);
  auto sequence = std::make_unique<LayerAnimationSequence>(
      LayerAnimationElement::CreateOpacityElement(0.0f, base::Seconds(1)));
  sequence->AddObserver(observer);
  animator->StartAnimation(sequence.release());
  ASSERT_TRUE(animator->is_animating());
}

}  // namespace

TEST(LayerDeathTest, ScopedDeleteBlockerNullLayer) {
  using Behavior = Layer::ScopedDeleteBlocker::Behavior;

  // Blocking an empty range is a no-op; blocking nullptr CHECK-fails.
  {
    std::vector<Layer*> empty_layers;
    Layer::ScopedDeleteBlocker empty_check(empty_layers);
    Layer::ScopedDeleteBlocker empty_dump(empty_layers,
                                          Behavior::kDumpWithoutCrashing);
  }
  EXPECT_CHECK_DEATH(Layer::ScopedDeleteBlocker blocker(nullptr));
  EXPECT_CHECK_DEATH(Layer::ScopedDeleteBlocker blocker(
      nullptr, Behavior::kDumpWithoutCrashing));

  auto l1 = std::make_unique<LayerTextured>();
  std::vector<Layer*> layers_with_null = {l1.get(), nullptr};
  EXPECT_CHECK_DEATH(Layer::ScopedDeleteBlocker blocker(layers_with_null));
  EXPECT_CHECK_DEATH(Layer::ScopedDeleteBlocker blocker(
      layers_with_null, Behavior::kDumpWithoutCrashing));
}

TEST(LayerDeathTest, ScopedDeleteBlockerSingleLayer) {
  auto l1 = std::make_unique<LayerTextured>();
  auto l2 = std::make_unique<LayerTextured>();

  // Single-layer blocker blocks only the specified layer and supports nesting.
  {
    Layer::ScopedDeleteBlocker blocker1(l1.get());
    {
      Layer::ScopedDeleteBlocker blocker2(l1.get());
      EXPECT_CHECK_DEATH_WITH(l1.reset(), "delete_block_count_");
    }
    EXPECT_CHECK_DEATH_WITH(l1.reset(), "delete_block_count_");
    // Unblocked layer can be deleted.
    l2.reset();
  }
  l1.reset();
}

TEST(LayerDeathTest, ScopedDeleteBlockerRange) {
  auto l1 = std::make_unique<LayerTextured>();
  auto l2 = std::make_unique<LayerTextured>();
  {
    std::vector<Layer*> layers = {l1.get(), l2.get()};
    Layer::ScopedDeleteBlocker blocker(layers);
    EXPECT_CHECK_DEATH_WITH(l1.reset(), "delete_block_count_");
    EXPECT_CHECK_DEATH_WITH(l2.reset(), "delete_block_count_");
  }
  l1.reset();
  l2.reset();
}

TEST(LayerDeathTest, ScopedDeleteBlockerMutatedChildren) {
  // Multi-layer children() blocker stays valid even if children() is mutated.
  auto parent = std::make_unique<LayerTextured>();
  auto l1 = std::make_unique<LayerTextured>();
  auto l2 = std::make_unique<LayerTextured>();
  parent->Add(l1.get());
  parent->Add(l2.get());
  {
    Layer::ScopedDeleteBlocker blocker(parent->children());
    parent->Remove(l1.get());
    EXPECT_CHECK_DEATH_WITH(l1.reset(), "delete_block_count_");
    EXPECT_CHECK_DEATH_WITH(l2.reset(), "delete_block_count_");
  }
  l1.reset();
  l2.reset();
}

TEST(LayerDeathTest, ScopedDeleteBlockerDumpWithoutCrashing) {
  using Behavior = Layer::ScopedDeleteBlocker::Behavior;

  auto l1 = std::make_unique<LayerTextured>();
  auto l2 = std::make_unique<LayerTextured>();
  {
    Layer::ScopedDeleteBlocker dump_blocker1(l1.get(),
                                             Behavior::kDumpWithoutCrashing);
    {
      Layer::ScopedDeleteBlocker dump_blocker2(l1.get(),
                                               Behavior::kDumpWithoutCrashing);
      EXPECT_DCHECK_DEATH_WITH(l1.reset(), "dump_on_delete_count_");
    }
    EXPECT_DCHECK_DEATH_WITH(l1.reset(), "dump_on_delete_count_");
    // kCheck takes precedence when both modes are active.
    {
      Layer::ScopedDeleteBlocker check_blocker(l1.get(), Behavior::kCheck);
      EXPECT_CHECK_DEATH_WITH(l1.reset(), "delete_block_count_");
    }
    l2.reset();
  }
  l1.reset();
}

TEST(LayerDeathTest, ScopedDeleteBlockerDumpWithoutCrashingRange) {
  using Behavior = Layer::ScopedDeleteBlocker::Behavior;

  auto l1 = std::make_unique<LayerTextured>();
  auto l2 = std::make_unique<LayerTextured>();
  {
    std::vector<Layer*> layers = {l1.get(), l2.get()};
    Layer::ScopedDeleteBlocker dump_blocker(layers,
                                            Behavior::kDumpWithoutCrashing);
    EXPECT_DCHECK_DEATH_WITH(l1.reset(), "dump_on_delete_count_");
    EXPECT_DCHECK_DEATH_WITH(l2.reset(), "dump_on_delete_count_");
  }
  l1.reset();
  l2.reset();
}

TEST(LayerDeathTest, SetShowReflectedLayerSubtreeDeleteReflectedLayer) {
  gfx::ScopedAnimationDurationScaleMode duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  auto mirror = std::make_unique<LayerSolidColor>();
  auto reflected = std::make_unique<LayerTextured>();
  TestCallbackAnimationObserver observer;
  observer.SetCallback(
      base::BindLambdaForTesting([&]() { reflected.reset(); }));
  LayerAnimator* animator = mirror->GetAnimator();
  animator->set_disable_timer_for_test(true);
  auto sequence = std::make_unique<LayerAnimationSequence>(
      LayerAnimationElement::CreateOpacityElement(0.0f, base::Seconds(1)));
  sequence->AddObserver(&observer);
  animator->StartAnimation(sequence.release());
  ASSERT_TRUE(animator->is_animating());

  EXPECT_CHECK_DEATH_WITH(mirror->SetShowReflectedLayerSubtree(reflected.get()),
                          "delete_block_count_");
  animator->RemoveObserver(&observer);
}

TEST(LayerDeathTest, DeleteParentOrChildDuringRemove) {
  gfx::ScopedAnimationDurationScaleMode duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  enum class Action {
    kDeleteParent,
    kDeleteChild,
  };

  for (auto action : {Action::kDeleteParent, Action::kDeleteChild}) {
    SCOPED_TRACE(::testing::Message() << "action=" << static_cast<int>(action));

    auto parent = std::make_unique<LayerSolidColor>();
    parent->SetBounds({100, 100});
    auto child = std::make_unique<LayerSolidColor>();
    child->SetBounds({100, 100});
    parent->Add(child.get());

    TestCallbackAnimationObserver observer;
    observer.SetCallback(base::BindLambdaForTesting([&]() {
      switch (action) {
        case Action::kDeleteParent:
          parent.reset();
          break;
        case Action::kDeleteChild:
          child.reset();
          break;
      }
    }));
    StartBoundsAnimation(child.get(), &observer);

    EXPECT_DCHECK_DEATH_WITH(parent->Remove(child.get()),
                             "dump_on_delete_count_");
    child->GetAnimator()->RemoveObserver(&observer);
  }
}

TEST(LayerDeathTest, DeleteDuringAdd) {
  gfx::ScopedAnimationDurationScaleMode duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  enum class Action {
    kDeleteNewParent,
    kDeleteOldParent,
    kDeleteChild,
  };

  for (auto action : {Action::kDeleteNewParent, Action::kDeleteOldParent,
                      Action::kDeleteChild}) {
    SCOPED_TRACE(::testing::Message() << "action=" << static_cast<int>(action));

    auto old_parent = std::make_unique<LayerSolidColor>();
    auto new_parent = std::make_unique<LayerSolidColor>();
    auto child = std::make_unique<LayerSolidColor>();
    old_parent->Add(child.get());

    TestCallbackAnimationObserver observer;
    observer.SetCallback(base::BindLambdaForTesting([&]() {
      switch (action) {
        case Action::kDeleteNewParent:
          new_parent.reset();
          break;
        case Action::kDeleteOldParent:
          old_parent.reset();
          break;
        case Action::kDeleteChild:
          child.reset();
          break;
      }
    }));
    StartBoundsAnimation(child.get(), &observer);

    if (action == Action::kDeleteOldParent) {
      EXPECT_DCHECK_DEATH_WITH(new_parent->Add(child.get()),
                               "dump_on_delete_count_");
    } else {
      EXPECT_CHECK_DEATH_WITH(new_parent->Add(child.get()),
                              "delete_block_count_");
    }
    child->GetAnimator()->RemoveObserver(&observer);
  }
}

TEST(LayerDeathTest, SwitchCCLayerDeleteLayer) {
  gfx::ScopedAnimationDurationScaleMode duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  auto layer = std::make_unique<LayerTextured>();
  TestCallbackAnimationObserver observer;
  observer.SetCallback(base::BindLambdaForTesting([&]() { layer.reset(); }));
  StartOpacityAnimation(layer.get(), &observer);

  EXPECT_DCHECK_DEATH_WITH(LayerTestApi(layer.get()).SwitchToTexturedLayer(),
                           "dump_on_delete_count_");
  layer->GetAnimator()->RemoveObserver(&observer);
}

TEST(LayerDeathTest, DeleteSelfDuringOnDeviceScaleFactorChanged) {
  auto layer = std::make_unique<LayerTextured>();
  CallbackOnScaleFactorDelegate delegate(
      base::BindLambdaForTesting([&]() { layer.reset(); }));
  layer->set_delegate(&delegate);

  EXPECT_DCHECK_DEATH_WITH(layer->OnDeviceScaleFactorChanged(2.0f),
                           "dump_on_delete_count_");
  layer->set_delegate(nullptr);
}

TEST(LayerDeathTest, ReentrantDestroy) {
  auto layer = std::make_unique<LayerTextured>();
  ReentrantDestroyObserver observer;
  layer->AddObserver(&observer);

  EXPECT_CHECK_DEATH_WITH(layer.reset(), "delete_block_count_");
  layer->RemoveObserver(&observer);
}

}  // namespace ui
