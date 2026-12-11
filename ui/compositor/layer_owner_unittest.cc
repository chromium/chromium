// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/compositor/layer_owner.h"

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/null_task_runner.h"
#include "base/time/time.h"
#include "cc/animation/animation.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animation_element.h"
#include "ui/compositor/layer_animation_observer.h"
#include "ui/compositor/layer_animation_sequence.h"
#include "ui/compositor/layer_animator.h"
#include "ui/compositor/layer_delegate.h"
#include "ui/compositor/layer_textured.h"
#include "ui/compositor/scoped_layer_animation_settings.h"
#include "ui/compositor/test/test_context_factories.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"

namespace ui {
namespace {

// An animation observer that confirms upon animation completion, that the
// compositor is not null.
class TestLayerAnimationObserver : public ImplicitAnimationObserver {
 public:
  explicit TestLayerAnimationObserver(Layer* layer) : layer_(layer) {}

  TestLayerAnimationObserver(const TestLayerAnimationObserver&) = delete;
  TestLayerAnimationObserver& operator=(const TestLayerAnimationObserver&) =
      delete;

  ~TestLayerAnimationObserver() override = default;

  // ImplicitAnimationObserver:
  void OnImplicitAnimationsCompleted() override {
    EXPECT_NE(nullptr, layer_->GetCompositor());
  }

 private:
  raw_ptr<Layer> layer_;
};

class LayerOwnerForTesting : public LayerOwner {
 public:
  explicit LayerOwnerForTesting(std::unique_ptr<Layer> layer) {
    SetLayer(std::move(layer));
  }
  void DestroyLayerForTesting() { DestroyLayer(); }
};

// Test fixture for LayerOwner tests that require a ui::Compositor.
class LayerOwnerTestWithCompositor : public testing::Test {
 public:
  LayerOwnerTestWithCompositor();

  LayerOwnerTestWithCompositor(const LayerOwnerTestWithCompositor&) = delete;
  LayerOwnerTestWithCompositor& operator=(const LayerOwnerTestWithCompositor&) =
      delete;

  ~LayerOwnerTestWithCompositor() override;

  void SetUp() override;
  void TearDown() override;

 protected:
  ui::Compositor* compositor() { return compositor_.get(); }

 private:
  std::unique_ptr<ui::TestContextFactories> context_factories_;
  std::unique_ptr<ui::Compositor> compositor_;
};

LayerOwnerTestWithCompositor::LayerOwnerTestWithCompositor() {
}

LayerOwnerTestWithCompositor::~LayerOwnerTestWithCompositor() {
}

void LayerOwnerTestWithCompositor::SetUp() {
  scoped_refptr<base::SingleThreadTaskRunner> task_runner =
      new base::NullTaskRunner();

  const bool enable_pixel_output = false;
  context_factories_ =
      std::make_unique<ui::TestContextFactories>(enable_pixel_output);

  compositor_ = std::make_unique<ui::Compositor>(
      context_factories_->GetContextFactory()->AllocateFrameSinkId(),
      context_factories_->GetContextFactory(), task_runner,
      false /* enable_pixel_canvas */);
  compositor_->SetAcceleratedWidget(gfx::kNullAcceleratedWidget);
}

void LayerOwnerTestWithCompositor::TearDown() {
  compositor_.reset();
  context_factories_.reset();
}

using LayerOwnerDeathTest = testing::Test;

}  // namespace

TEST_F(LayerOwnerTestWithCompositor, RecreateRootLayerWithCompositor) {
  LayerOwnerForTesting owner(std::make_unique<LayerTextured>());
  Layer* layer = owner.layer();
  compositor()->SetRootLayer(layer);

  std::unique_ptr<Layer> layer_copy = owner.RecreateLayer();

  EXPECT_EQ(compositor(), owner.layer()->GetCompositor());
  EXPECT_EQ(owner.layer(), compositor()->root_layer());
  EXPECT_EQ(nullptr, layer_copy->GetCompositor());
}

// Tests that recreating the root layer, while one of its children is animating,
// properly updates the compositor. So that compositor is not null for observers
// of animations being cancelled.
TEST_F(LayerOwnerTestWithCompositor, RecreateRootLayerDuringAnimation) {
  LayerOwnerForTesting owner(std::make_unique<LayerTextured>());
  Layer* layer = owner.layer();
  compositor()->SetRootLayer(layer);

  std::unique_ptr<Layer> child(std::make_unique<LayerTextured>());
  child->SetBounds(gfx::Rect(0, 0, 100, 100));
  layer->Add(child.get());

  // This observer checks that the compositor of |child| is not null upon
  // animation completion.
  std::unique_ptr<TestLayerAnimationObserver> observer(
      new TestLayerAnimationObserver(child.get()));
  auto long_duration_animation =
      std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
          gfx::ScopedAnimationDurationScaleMode::SLOW_DURATION);
  {
    ui::ScopedLayerAnimationSettings animation(child->GetAnimator());
    animation.SetTransitionDuration(base::Milliseconds(1000));
    animation.AddObserver(observer.get());
    gfx::Transform transform;
    transform.Scale(0.5f, 0.5f);
    child->SetTransform(transform);
  }

  std::unique_ptr<Layer> layer_copy = owner.RecreateLayer();
}

// Tests that recreating a non-root layer, while one of its children is
// animating, properly updates the compositor. So that compositor is not null
// for observers of animations being cancelled.
TEST_F(LayerOwnerTestWithCompositor, RecreateNonRootLayerDuringAnimation) {
  std::unique_ptr<Layer> root_layer(std::make_unique<LayerTextured>());
  compositor()->SetRootLayer(root_layer.get());

  LayerOwnerForTesting owner(std::make_unique<LayerTextured>());
  Layer* layer = owner.layer();
  root_layer->Add(layer);

  std::unique_ptr<Layer> child(std::make_unique<LayerTextured>());
  child->SetBounds(gfx::Rect(0, 0, 100, 100));
  layer->Add(child.get());

  // This observer checks that the compositor of |child| is not null upon
  // animation completion.
  std::unique_ptr<TestLayerAnimationObserver> observer(
      new TestLayerAnimationObserver(child.get()));
  auto long_duration_animation =
      std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
          gfx::ScopedAnimationDurationScaleMode::SLOW_DURATION);
  {
    ui::ScopedLayerAnimationSettings animation(child->GetAnimator());
    animation.SetTransitionDuration(base::Milliseconds(1000));
    animation.AddObserver(observer.get());
    gfx::Transform transform;
    transform.Scale(0.5f, 0.5f);
    child->SetTransform(transform);
  }

  std::unique_ptr<Layer> layer_copy = owner.RecreateLayer();
}

// Tests that if LayerOwner-derived class destroys layer, then
// LayerAnimator's animation becomes detached from compositor timeline.
TEST_F(LayerOwnerTestWithCompositor, DetachTimelineOnAnimatorDeletion) {
  std::unique_ptr<Layer> root_layer(std::make_unique<LayerTextured>());
  compositor()->SetRootLayer(root_layer.get());

  LayerOwnerForTesting owner(std::make_unique<LayerTextured>());
  Layer* layer = owner.layer();
  layer->SetOpacity(0.5f);
  root_layer->Add(layer);

  scoped_refptr<cc::Animation> animation =
      layer->GetAnimator()->GetAnimationForTesting();
  EXPECT_TRUE(animation);
  EXPECT_TRUE(animation->animation_timeline());

  // Destroying layer/animator must detach animator's animation from timeline.
  owner.DestroyLayerForTesting();
  EXPECT_FALSE(animation->animation_timeline());
}

// Tests that if we run threaded opacity animation on already added layer
// then LayerAnimator's animation becomes attached to timeline.
TEST_F(LayerOwnerTestWithCompositor,
       AttachTimelineIfAnimatorCreatedAfterSetCompositor) {
  std::unique_ptr<Layer> root_layer(std::make_unique<LayerTextured>());
  compositor()->SetRootLayer(root_layer.get());

  LayerOwnerForTesting owner(std::make_unique<LayerTextured>());
  Layer* layer = owner.layer();
  root_layer->Add(layer);

  layer->SetOpacity(0.5f);

  scoped_refptr<cc::Animation> animation =
      layer->GetAnimator()->GetAnimationForTesting();
  EXPECT_TRUE(animation);
  EXPECT_TRUE(animation->animation_timeline());
}

namespace {

class TestLayerDelegate : public LayerDelegate {
 public:
  explicit TestLayerDelegate(ui::LayerOwner* owner) : owner_(owner) {}
  TestLayerDelegate(TestLayerDelegate&) = delete;
  TestLayerDelegate& operator=(TestLayerDelegate&) = delete;
  ~TestLayerDelegate() override = default;

  // LayerDelegate:
  void OnPaintLayer(const PaintContext& context) override {}
  void OnDeviceScaleFactorChanged(float old_device_scale_factor,
                                  float new_device_scale_factor) override {}
  void OnLayerBoundsChanged(const gfx::Rect& old_bounds,
                            PropertyChangeReason reason) override {
    owner_->RecreateLayer();
  }

 private:
  raw_ptr<ui::LayerOwner> owner_;
};

class DeleteOwnerOnRecreated : public LayerOwner::Observer {
 public:
  explicit DeleteOwnerOnRecreated(LayerOwner* owner) : owner_(owner) {
    owner_->AddObserver(this);
  }
  ~DeleteOwnerOnRecreated() override {
    if (owner_) {
      owner_->RemoveObserver(this);
    }
  }

  void OnLayerRecreated(ui::Layer* old_layer) override {
    LayerOwner* doomed = owner_;
    owner_ = nullptr;
    delete doomed;
  }

 private:
  raw_ptr<LayerOwner> owner_;
};

class RecreateNestedOwner : public LayerOwner::Observer {
 public:
  explicit RecreateNestedOwner(LayerOwner* owner) : owner_(owner) {
    owner_->AddObserver(this);
  }
  ~RecreateNestedOwner() override { owner_->RemoveObserver(this); }

  void OnLayerRecreated(ui::Layer* old_layer) override {
    owner_->RecreateLayer();
  }

 private:
  raw_ptr<LayerOwner> owner_;
};

class CallbackAnimationObserver : public LayerAnimationObserver {
 public:
  explicit CallbackAnimationObserver(base::OnceClosure callback)
      : callback_(std::move(callback)) {}
  CallbackAnimationObserver(const CallbackAnimationObserver&) = delete;
  CallbackAnimationObserver& operator=(const CallbackAnimationObserver&) =
      delete;

  void OnLayerAnimationEnded(LayerAnimationSequence* sequence) override {
    if (callback_) {
      std::move(callback_).Run();
    }
  }
  void OnLayerAnimationAborted(LayerAnimationSequence* sequence) override {
    if (callback_) {
      std::move(callback_).Run();
    }
  }
  void OnLayerAnimationScheduled(LayerAnimationSequence* sequence) override {}

 private:
  base::OnceClosure callback_;
};

}  // namespace

TEST_F(LayerOwnerDeathTest, DeleteInOnLayerRecreated) {
  LayerOwnerForTesting owner(std::make_unique<LayerTextured>());
  DeleteOwnerOnRecreated observer(&owner);
  EXPECT_DEATH_IF_SUPPORTED(owner.RecreateLayer(), "");
}

TEST_F(LayerOwnerDeathTest, RecreateNested) {
  LayerOwnerForTesting owner(std::make_unique<LayerTextured>());
  RecreateNestedOwner observer(&owner);
  EXPECT_DEATH_IF_SUPPORTED(owner.RecreateLayer(), "");
}

TEST_F(LayerOwnerDeathTest, DeleteLayerDuringRecreateLayer) {
  gfx::ScopedAnimationDurationScaleMode duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  enum class Action {
    kDeleteChild,
    kDeleteSibling,
    kDeleteNewLayer,
  };

  for (auto action : {Action::kDeleteChild, Action::kDeleteSibling,
                      Action::kDeleteNewLayer}) {
    SCOPED_TRACE(::testing::Message() << "action=" << static_cast<int>(action));

    LayerOwnerForTesting owner(std::make_unique<LayerTextured>());
    auto child1 = std::make_unique<LayerTextured>();
    auto child2 = std::make_unique<LayerTextured>();
    owner.layer()->Add(child1.get());
    owner.layer()->Add(child2.get());

    CallbackAnimationObserver observer(base::BindLambdaForTesting([&]() {
      switch (action) {
        case Action::kDeleteChild:
          child1.reset();
          break;
        case Action::kDeleteSibling:
          child2.reset();
          break;
        case Action::kDeleteNewLayer:
          owner.DestroyLayerForTesting();
          break;
      }
    }));

    LayerAnimator* animator = child1->GetAnimator();
    animator->set_disable_timer_for_test(true);
    auto sequence = std::make_unique<LayerAnimationSequence>(
        LayerAnimationElement::CreateBoundsElement({50, 50}, base::Seconds(1)));
    sequence->AddObserver(&observer);
    animator->StartAnimation(sequence.release());
    ASSERT_TRUE(animator->is_animating());

    EXPECT_CHECK_DEATH_WITH(owner.RecreateLayer(), "delete_block_count_");
    animator->RemoveObserver(&observer);
  }
}

// Test if recreating a layer in OnLayerBoundsChanged will not
// cause a use-after-free.
TEST_F(LayerOwnerTestWithCompositor, DeleteOnLayerBoundsChanged) {
  LayerOwnerForTesting owner(std::make_unique<LayerTextured>());
  TestLayerDelegate delegate(&owner);
  owner.layer()->set_delegate(&delegate);
  owner.layer()->SetBounds(gfx::Rect(100, 100));
}

}  // namespace ui
