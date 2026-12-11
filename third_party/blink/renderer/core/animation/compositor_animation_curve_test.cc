// Copyright 2026 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/animation/compositor_animation_curve.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/animation/compositor_animation_color_curve.h"
#include "third_party/blink/renderer/core/animation/deferred_compositing_data.h"
#include "third_party/blink/renderer/core/animation/document_timeline.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"

namespace blink {

class CompositorAnimationCurveTest : public RenderingTest {
 public:
  CompositorAnimationCurveTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}

  using ColorKeyframe = CompositorAnimationColorCurve::TypedKeyframe;

  // Each test is expected to create a single animation, though the animation
  // may affect multiple properties.
  Animation* GetAnimation(const char* id = "target") {
    UpdateAllLifecyclePhasesForTest();
    Element* target = GetElementById(id);
    ElementAnimations* element_animations = target->GetElementAnimations();
    EXPECT_TRUE(element_animations);
    EXPECT_EQ(element_animations->Animations().size(), 1u);
    return element_animations->Animations().begin()->key;
  }

  scoped_refptr<CompositorAnimationColorCurve> ExtractColorCurve(
      CSSPropertyID id,
      const char* target_id = "target") {
    Animation* animation = GetAnimation(target_id);
    return CompositorAnimationColorCurve::Create(animation,
                                                 CSSPropertyName(id));
  }
};

TEST_F(CompositorAnimationCurveTest, KeywordColors) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        from { background-color: black; }
        to { background-color: white; }
      }
      #target {
        height: 100px;
        width: 100x;
        animation: colorize 1s linear;
      }
    </style>
    <div id='target'></div>
  )HTML");

  scoped_refptr<CompositorAnimationColorCurve> curve =
      ExtractColorCurve(CSSPropertyID::kBackgroundColor);
  EXPECT_EQ(curve->Size(), 2u);
  EXPECT_FALSE(curve->HasStyleDependency());

  const ColorKeyframe& first = curve->GetTypedKeyframe(0);
  const ColorKeyframe& last = curve->GetTypedKeyframe(1);

  EXPECT_EQ(first.offset, 0);
  EXPECT_EQ(first.value, Color::kBlack);
  EXPECT_EQ(last.offset, 1);
  EXPECT_EQ(last.value, Color::kWhite);

  // If we force and update anyways, we get a new smart pointer to the same
  // underlying object.
  scoped_refptr<CompositorAnimationCurve> updated_curve =
      curve->UpdateKeyframeSnapshot(GetAnimation());
  EXPECT_EQ(curve.get(), updated_curve.get());
}

TEST_F(CompositorAnimationCurveTest, VariableSubstitedColors) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        from { background-color: var(--color1); }
        to { background-color: var(--color2); }
      }
      #target {
        --color1: red;
        --color2: green;
        height: 100px;
        width: 100x;
        animation: colorize 1s linear;
      }
      #target.updated {
        --color1: black;
        --color2: white;
      }
    }
    </style>
    <div id='target'></div>
  )HTML");

  scoped_refptr<CompositorAnimationColorCurve> curve =
      ExtractColorCurve(CSSPropertyID::kBackgroundColor);
  EXPECT_EQ(curve->Size(), 2u);
  EXPECT_TRUE(curve->HasStyleDependency());

  const ColorKeyframe& first = curve->GetTypedKeyframe(0);
  const ColorKeyframe& last = curve->GetTypedKeyframe(1);

  // Variable references are resolved.
  EXPECT_EQ(first.offset, 0);
  EXPECT_EQ(first.value, Color(255, 0, 0));
  EXPECT_EQ(last.offset, 1);
  EXPECT_EQ(last.value, Color(0, 128, 0));

  // None of the keyframe values were affected by the snapshot update.
  // both smart pointers refer to the same underlying  object.
  scoped_refptr<CompositorAnimationCurve> updated_curve =
      curve->UpdateKeyframeSnapshot(GetAnimation());
  EXPECT_EQ(curve.get(), updated_curve.get());

  GetElementById("target")->classList().add({"updated"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // This time the snapshot update generates a new curve.
  updated_curve = curve->UpdateKeyframeSnapshot(GetAnimation());
  EXPECT_NE(curve.get(), updated_curve.get());
  EXPECT_EQ(curve->GetTypedKeyframe(0).value, Color(255, 0, 0));
  EXPECT_EQ(curve->GetTypedKeyframe(1).value, Color(0, 128, 0));
  CompositorAnimationColorCurve* color_curve =
      static_cast<CompositorAnimationColorCurve*>(updated_curve.get());
  EXPECT_EQ(color_curve->GetTypedKeyframe(0).value, Color::kBlack);
  EXPECT_EQ(color_curve->GetTypedKeyframe(1).value, Color::kWhite);
}

TEST_F(CompositorAnimationCurveTest, ColorCurveWithNeutralKeyframe) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        to { background-color: green; }
      }
      #target {
        height: 100px;
        width: 100x;
        background-color: red;
        animation: colorize 1s linear;
      }
    }
    </style>
    <div id='target'></div>
  )HTML");

  scoped_refptr<CompositorAnimationColorCurve> curve =
      ExtractColorCurve(CSSPropertyID::kBackgroundColor);
  EXPECT_TRUE(!curve);
}

TEST_F(CompositorAnimationCurveTest, StyleDependentColorMix) {
  SetBodyInnerHTML(R"HTML(
    <style>
      :root {
        --theme: red;
      }
      :root.updated {
        --theme: blue;
      }
      @keyframes colorize {
        from { background-color: color-mix(in srgb, var(--theme) 70%, white); }
        to   { background-color: color-mix(in srgb, var(--theme) 80%, black); }
      }
      #target {
        height: 100px;
        width: 100x;
        animation: colorize 1s linear;
      }
    }
    </style>
    <div id='target'></div>
  )HTML");

  scoped_refptr<CompositorAnimationColorCurve> curve =
      ExtractColorCurve(CSSPropertyID::kBackgroundColor);
  EXPECT_TRUE(curve->HasStyleDependency());
  EXPECT_EQ(curve->GetTypedKeyframe(0).value.Rgb(), 0xFFFF4D4D);

  GetDocument().documentElement()->classList().add({"updated"},
                                                   ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  curve = ExtractColorCurve(CSSPropertyID::kBackgroundColor);
  EXPECT_TRUE(curve->HasStyleDependency());
  EXPECT_EQ(curve->GetTypedKeyframe(0).value.Rgb(), 0xFF4D4DFF);
}

TEST_F(CompositorAnimationCurveTest, SampleAndIntervalCacheForwardAndBackward) {
  const auto curve = CompositorAnimationColorCurve::CreateForTesting(
      {Color(255, 0, 0), Color(0, 255, 0), Color(0, 0, 255),
       Color(255, 255, 255)},
      {0.0, 0.25, 0.75, 1.0}, CSSPropertyName(CSSPropertyID::kBackgroundColor));
  EXPECT_EQ(curve->ComputeKeyframeIndex(0.1), 0u);
  EXPECT_EQ(curve->ComputeKeyframeIndex(0.5), 1u);
  EXPECT_EQ(curve->ComputeKeyframeIndex(0.9), 2u);
  EXPECT_EQ(curve->ComputeKeyframeIndex(0.5), 1u);
  EXPECT_EQ(curve->ComputeKeyframeIndex(0.1), 0u);

  SkColor4f sampled = SkColors::kTransparent;
  curve->Sample(0.25f, &sampled);
  EXPECT_EQ(sampled, SkColors::kGreen);
}

TEST_F(CompositorAnimationCurveTest, DuplicateKeyframeOffsets) {
  // Interior duplicate at 0.5: [0, 0.5) interpolates red -> green,
  // [0.5, 1] interpolates blue -> white.
  const auto interior_curve = CompositorAnimationColorCurve::CreateForTesting(
      {Color(255, 0, 0), Color(0, 255, 0), Color(0, 0, 255),
       Color(255, 255, 255)},
      {0.0, 0.5, 0.5, 1.0}, CSSPropertyName(CSSPropertyID::kBackgroundColor));
  SkColor4f sampled = SkColors::kTransparent;
  EXPECT_EQ(interior_curve->ComputeKeyframeIndex(0.0), 0u);
  interior_curve->Sample(0.0f, &sampled);
  EXPECT_EQ(sampled, SkColors::kRed);

  EXPECT_EQ(interior_curve->ComputeKeyframeIndex(0.5), 2u);
  interior_curve->Sample(0.5f, &sampled);
  EXPECT_EQ(sampled, SkColors::kBlue);

  EXPECT_EQ(interior_curve->ComputeKeyframeIndex(1.0), 2u);
  interior_curve->Sample(1.0f, &sampled);
  EXPECT_EQ(sampled, SkColors::kWhite);

  // Backward scan to the duplicate interior offset must also pick index 2.
  EXPECT_EQ(interior_curve->ComputeKeyframeIndex(0.5), 2u);
  interior_curve->Sample(0.5f, &sampled);
  EXPECT_EQ(sampled, SkColors::kBlue);

  // Endpoint duplicates at 0 and 1: (-inf, 0) holds red, [0, 1) interpolates
  // green -> blue, [1, +inf) holds white, with no division by zero.
  const auto endpoint_curve = CompositorAnimationColorCurve::CreateForTesting(
      {Color(255, 0, 0), Color(0, 255, 0), Color(0, 0, 255),
       Color(255, 255, 255)},
      {0.0, 0.0, 1.0, 1.0}, CSSPropertyName(CSSPropertyID::kBackgroundColor));
  EXPECT_EQ(endpoint_curve->ComputeKeyframeIndex(-0.1), 0u);
  EXPECT_EQ(endpoint_curve->ComputeKeyframeIntervalProgress(0, -0.1), 0.0);
  endpoint_curve->Sample(-0.1f, &sampled);
  EXPECT_EQ(sampled, SkColors::kRed);

  // Forward transition from 0 -> 1 at progress == 0.
  EXPECT_EQ(endpoint_curve->ComputeKeyframeIndex(0.0), 1u);
  EXPECT_EQ(endpoint_curve->ComputeKeyframeIntervalProgress(1, 0.0), 0.0);
  endpoint_curve->Sample(0.0f, &sampled);
  EXPECT_EQ(sampled, SkColors::kGreen);

  EXPECT_EQ(endpoint_curve->ComputeKeyframeIndex(1.0), 2u);
  EXPECT_EQ(endpoint_curve->ComputeKeyframeIntervalProgress(2, 1.0), 1.0);
  endpoint_curve->Sample(1.0f, &sampled);
  EXPECT_EQ(sampled, SkColors::kWhite);

  EXPECT_EQ(endpoint_curve->ComputeKeyframeIndex(1.2), 2u);
  EXPECT_EQ(endpoint_curve->ComputeKeyframeIntervalProgress(2, 1.2), 1.0);
  endpoint_curve->Sample(1.2f, &sampled);
  EXPECT_EQ(sampled, SkColors::kWhite);

  // Backward transition from 2 -> 1 at progress == 0.
  EXPECT_EQ(endpoint_curve->ComputeKeyframeIndex(0.0), 1u);
  endpoint_curve->Sample(0.0f, &sampled);
  EXPECT_EQ(sampled, SkColors::kGreen);

  EXPECT_EQ(endpoint_curve->ComputeKeyframeIndex(-0.1), 0u);
  endpoint_curve->Sample(-0.1f, &sampled);
  EXPECT_EQ(sampled, SkColors::kRed);
}

TEST_F(CompositorAnimationCurveTest, DuplicateEndpointOffsetsBypassEasing) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        0% {
          background-color: rgb(255, 0, 0);
          animation-timing-function: steps(1, jump-start);
        }
        0% {
          background-color: rgb(0, 255, 0);
          animation-timing-function: linear;
        }
        100% {
          background-color: rgb(0, 0, 255);
          animation-timing-function: linear(0, 0);
        }
        100% {
          background-color: rgb(255, 255, 255);
        }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: colorize 1s linear;
      }
    </style>
    <div id="target"></div>
  )HTML");
  scoped_refptr<CompositorAnimationColorCurve> curve =
      ExtractColorCurve(CSSPropertyID::kBackgroundColor);
  ASSERT_TRUE(curve);
  ASSERT_EQ(curve->Size(), 4u);

  SkColor4f sampled = SkColors::kTransparent;
  curve->Sample(-0.1f, &sampled);
  EXPECT_EQ(sampled, SkColors::kRed);
  curve->Sample(0.0f, &sampled);
  EXPECT_EQ(sampled, SkColors::kGreen);
  curve->Sample(1.0f, &sampled);
  EXPECT_EQ(sampled, SkColors::kWhite);
  curve->Sample(1.1f, &sampled);
  EXPECT_EQ(sampled, SkColors::kWhite);
}

TEST_F(CompositorAnimationCurveTest,
       UpdateKeyframeSnapshotDuringSlotReassignment) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        from { background-color: currentcolor; }
        to { background-color: var(--color2); }
      }
      #wrapper {
        color: rgb(10, 20, 30);
        --color2: rgb(0, 128, 0);
      }
      #wrapper.updated {
        color: rgb(40, 50, 60);
      }
      #target, #sibling {
        height: 100px;
        width: 100px;
        animation: colorize 1s linear;
      }
    </style>
    <div id="wrapper"></div>
  )HTML");

  Element* wrapper = GetElementById("wrapper");
  ASSERT_TRUE(wrapper);
  ShadowRoot& shadow_root =
      wrapper->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<slot name='a'></slot>");
  wrapper->SetInnerHTMLWithoutTrustedTypes(
      "<div id='target' slot='a'></div><div id='sibling' slot='a'></div>");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  Element* sibling = GetElementById("sibling");
  ASSERT_TRUE(target);
  ASSERT_TRUE(sibling);

  Animation* target_animation = GetAnimation("target");
  ASSERT_TRUE(target_animation);
  scoped_refptr<CompositorAnimationColorCurve> target_curve =
      CompositorAnimationColorCurve::Create(
          target_animation, CSSPropertyName(CSSPropertyID::kBackgroundColor));
  ASSERT_TRUE(target_curve);
  EXPECT_TRUE(target_curve->HasStyleDependency());
  EXPECT_EQ(target_curve->GetTypedKeyframe(0).value, Color(10, 20, 30));

  Animation* sibling_animation = GetAnimation("sibling");
  ASSERT_TRUE(sibling_animation);
  scoped_refptr<CompositorAnimationColorCurve> initial_sibling_curve =
      CompositorAnimationColorCurve::Create(
          sibling_animation, CSSPropertyName(CSSPropertyID::kBackgroundColor));
  ASSERT_TRUE(initial_sibling_curve);

  DeferredCompositingData* deferred_compositing_data =
      target->EnsureElementAnimations()
          .EnsureBackgroundColorDeferredCompositingData(target);
  deferred_compositing_data->SetStatus(
      DeferredCompositingData::CompositedPaintStatus::kComposited);
  deferred_compositing_data->SetAnimation(target_animation);
  deferred_compositing_data->SetAnimationCurve(std::move(target_curve));
  deferred_compositing_data->SetNeedsKeyframeSnapshot();

  DeferredCompositingData* sibling_deferred_compositing_data =
      sibling->EnsureElementAnimations()
          .EnsureBackgroundColorDeferredCompositingData(sibling);
  sibling_deferred_compositing_data->SetStatus(
      DeferredCompositingData::CompositedPaintStatus::kComposited);
  sibling_deferred_compositing_data->SetAnimation(sibling_animation);
  sibling_deferred_compositing_data->SetAnimationCurve(
      std::move(initial_sibling_curve));
  sibling_deferred_compositing_data->SetNeedsKeyframeSnapshot();

  // Reassigning `target`'s slot marks slot assignment (and layout tree update)
  // dirty without immediately detaching `target`. `GetAnimationCurve()` marks
  // both `target` and `sibling` `kNotComposited` for the current lifecycle and
  // schedules a microtask reset rather than calling `StyleResolver` on a dirty
  // tree.
  target->setAttribute(html_names::kSlotAttr, AtomicString("b"));

  EXPECT_FALSE(deferred_compositing_data->GetAnimationCurve());
  EXPECT_FALSE(sibling_deferred_compositing_data->GetAnimationCurve());
  EXPECT_TRUE(GetDocument().IsSlotAssignmentDirty());
  EXPECT_TRUE(target->GetComputedStyle());
  EXPECT_EQ(deferred_compositing_data->GetCompositedPaintStatus(),
            DeferredCompositingData::CompositedPaintStatus::kNotComposited);
  EXPECT_EQ(sibling_deferred_compositing_data->GetCompositedPaintStatus(),
            DeferredCompositingData::CompositedPaintStatus::kNotComposited);
  EXPECT_FALSE(deferred_compositing_data->NeedsKeyframeSnapshotUpdate());

  // Running the microtask checkpoint resets status to `kNeedsRepaint` and
  // invalidates paint. After style and layout clean slot assignments, `target`
  // detaches (`kNoAnimation`) while `sibling` remains slotted in
  // `kNeedsRepaint` awaiting a fresh paint decision.
  GetDocument().GetAgent().event_loop()->PerformMicrotaskCheckpoint();
  EXPECT_EQ(deferred_compositing_data->GetCompositedPaintStatus(),
            DeferredCompositingData::CompositedPaintStatus::kNeedsRepaint);
  EXPECT_EQ(sibling_deferred_compositing_data->GetCompositedPaintStatus(),
            DeferredCompositingData::CompositedPaintStatus::kNeedsRepaint);
  EXPECT_TRUE(sibling->GetLayoutObject()->ShouldDoFullPaintInvalidation());

  wrapper->classList().add({"updated"}, ASSERT_NO_EXCEPTION);
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
  EXPECT_FALSE(target->GetComputedStyle());
  EXPECT_EQ(deferred_compositing_data->GetCompositedPaintStatus(),
            DeferredCompositingData::CompositedPaintStatus::kNoAnimation);
  EXPECT_EQ(sibling_deferred_compositing_data->GetCompositedPaintStatus(),
            DeferredCompositingData::CompositedPaintStatus::kNeedsRepaint);

  UpdateAllLifecyclePhasesForTest();
  scoped_refptr<CompositorAnimationColorCurve> sibling_curve =
      CompositorAnimationColorCurve::Create(
          sibling_animation, CSSPropertyName(CSSPropertyID::kBackgroundColor));
  ASSERT_TRUE(sibling_curve);
  EXPECT_EQ(sibling_curve->GetTypedKeyframe(0).value, Color(40, 50, 60));

  wrapper->classList().remove({"updated"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  scoped_refptr<CompositorAnimationCurve> updated_sibling_curve =
      sibling_curve->UpdateKeyframeSnapshot(sibling_animation);
  ASSERT_TRUE(updated_sibling_curve);
  EXPECT_NE(sibling_curve.get(), updated_sibling_curve.get());
  auto* updated_color_curve =
      static_cast<CompositorAnimationColorCurve*>(updated_sibling_curve.get());
  EXPECT_EQ(updated_color_curve->GetTypedKeyframe(0).value, Color(10, 20, 30));

  // Direct `UpdateKeyframeSnapshot` and `Create` when slot assignment is dirty
  // must bail out without triggering lazy slot assignment recalculation, and
  // also return nullptr once the lifecycle update detaches the element.
  sibling->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  EXPECT_FALSE(
      updated_sibling_curve->UpdateKeyframeSnapshot(sibling_animation));
  EXPECT_FALSE(CompositorAnimationColorCurve::Create(
      sibling_animation, CSSPropertyName(CSSPropertyID::kBackgroundColor)));
  EXPECT_TRUE(GetDocument().IsSlotAssignmentDirty());
  EXPECT_TRUE(sibling->GetComputedStyle());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(sibling->GetComputedStyle());
  EXPECT_FALSE(CompositorAnimationColorCurve::Create(
      sibling_animation, CSSPropertyName(CSSPropertyID::kBackgroundColor)));
}

TEST_F(CompositorAnimationCurveTest,
       CrossDocumentSlotReassignmentAndTimelineLifecycle) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        from { background-color: currentcolor; }
        to { background-color: rgb(200, 0, 0); }
      }
      #target {
        width: 50px;
        height: 50px;
        color: rgb(10, 20, 30);
        animation: colorize 100s linear;
      }
    </style>
    <iframe></iframe>
    <div id="target"></div>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <style>
      @keyframes clippy {
        from { clip-path: inset(0px); }
        to { clip-path: inset(10px); }
      }
      #item2.animate {
        animation: clippy 100s linear;
      }
      div {
        width: 20px;
        height: 10px;
      }
    </style>
    <div id="wrapper">
      <div id="item1" slot="a"></div>
      <div id="item2" slot="a"></div>
    </div>
  )HTML");

  Element* wrapper = ChildDocument().getElementById(AtomicString("wrapper"));
  ASSERT_TRUE(wrapper);
  ShadowRoot& shadow_root =
      wrapper->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<slot name='a'></slot>");
  Element* item1 = ChildDocument().getElementById(AtomicString("item1"));
  Element* item2 = ChildDocument().getElementById(AtomicString("item2"));
  ASSERT_TRUE(item1);
  ASSERT_TRUE(item2);
  item2->classList().add({"animate"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  Animation* parent_anim = GetAnimation();
  ASSERT_TRUE(parent_anim);

  ElementAnimations* item2_animations = item2->GetElementAnimations();
  ASSERT_TRUE(item2_animations);
  ASSERT_EQ(item2_animations->Animations().size(), 1u);
  Animation* child_anim = item2_animations->Animations().begin()->key;
  ASSERT_TRUE(child_anim);

  // If a same-document animation is already marked outdated and then retargeted
  // to an element in another document, SetOutdated() must synchronously update
  // timing so it does not remain outdated into style/paint.
  child_anim->SetOutdated();
  EXPECT_TRUE(child_anim->Outdated());
  To<KeyframeEffect>(child_anim->effect())->setTarget(target);
  EXPECT_FALSE(child_anim->Outdated());

  // Attach the parent animation to the child document's timeline and retarget
  // it to the child document while reassigning `item2`'s slot.
  parent_anim->setTimeline(&ChildDocument().Timeline());
  To<KeyframeEffect>(parent_anim->effect())->setTarget(item1);
  item2->setAttribute(html_names::kSlotAttr, AtomicString("b"));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetDocument().Lifecycle().GetState(),
            DocumentLifecycle::kPaintClean);
}

}  // end namespace blink
