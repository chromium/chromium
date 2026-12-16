// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/view_transition/view_transition.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check_op.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "cc/view_transition/view_transition_request.h"
#include "third_party/blink/public/common/frame/view_transition_state.h"
#include "third_party/blink/public/platform/web_url.h"
#include "third_party/blink/public/web/web_autofill_state.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/public/web/web_settings.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_view_transition_callback.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_view_transition_options.h"
#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css/style_recalc_change.h"
#include "third_party/blink/renderer/core/css/style_recalc_context.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_context.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_document_state.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/layout_tree_builder_traversal.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_forbidden_scope.h"
#include "third_party/blink/renderer/core/frame/browser_controls.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_head_element.h"
#include "third_party/blink/renderer/core/inspector/inspector_style_resolver.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_shift_tracker.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/navigation_api/navigation_api.h"
#include "third_party/blink/renderer/core/navigation_api/navigation_history_entry.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/paint/fragment_data.h"
#include "third_party/blink/renderer/core/paint/object_paint_properties.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/mock_function_scope.h"
#include "third_party/blink/renderer/core/testing/scoped_mock_overlay_scrollbars.h"
#include "third_party/blink/renderer/core/timing/layout_shift.h"
#include "third_party/blink/renderer/core/view_transition/dom_view_transition.h"
#include "third_party/blink/renderer/core/view_transition/scoped_view_transition.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_pseudo_element_base.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_skip_reason.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_style_builder.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_supplement.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_test_utils.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_transition_element.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_utils.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/graphics/compositing/paint_artifact_compositor.h"
#include "third_party/blink/renderer/platform/graphics/paint/display_item.h"
#include "third_party/blink/renderer/platform/graphics/paint/effect_paint_property_node.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_artifact.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/find_cc_layer.h"
#include "third_party/blink/renderer/platform/testing/paint_test_configurations.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8-external.h"
#include "v8/include/v8-function-callback.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-value.h"

namespace blink {

class ViewTransitionTest : public testing::Test,
                           public PaintTestConfigurations {
 public:
  void SetUp() override { InitializeWithClient(nullptr); }

  void InitializeWithClient(frame_test_helpers::TestWebFrameClient* client) {
    ASSERT_FALSE(web_view_helper_);
    web_view_helper_ = std::make_unique<frame_test_helpers::WebViewHelper>();
    web_view_helper_->Initialize(client);
    web_view_helper_->Resize(gfx::Size(200, 200));
    GetDocument().GetSettings()->SetPreferCompositingToLCDTextForTesting(true);
  }

  void TearDown() override { web_view_helper_.reset(); }

  ScriptState* GetScriptState() {
    return ToScriptStateForMainWorld(
        web_view_helper_->GetWebView()->MainFrameImpl()->GetFrame());
  }

  Document& GetDocument() {
    return *web_view_helper_->GetWebView()
                ->MainFrameImpl()
                ->GetFrame()
                ->GetDocument();
  }

  bool ElementIsComposited(const char* id) {
    return !CcLayersByDOMElementId(RootCcLayer(), id).empty();
  }

  // Testing the compositor interaction is not in scope for these unittests. So,
  // instead of setting up a full commit flow, simulate it by calling the commit
  // callback directly.
  void UpdateAllLifecyclePhasesAndFinishDirectives() {
    UpdateAllLifecyclePhasesForTest();
    ViewTransitionTestUtils::ProcessPendingDirectives(GetDocument(),
                                                      LayerTreeHost());
  }

  cc::LayerTreeHost* LayerTreeHost() {
    return web_view_helper_->LocalMainFrame()
        ->FrameWidgetImpl()
        ->LayerTreeHostForTesting();
  }

  // Simulates the main frame widget's compositor snapshotting a commit.
  void WillSnapshotCommitState() {
    WidgetBaseClient* widget =
        web_view_helper_->LocalMainFrame()->FrameWidgetImpl();
    widget->WillSnapshotCommitState();
  }

  const cc::Layer* RootCcLayer() {
    return paint_artifact_compositor()->RootLayer();
  }

  LocalFrameView* GetLocalFrameView() {
    return web_view_helper_->LocalMainFrame()->GetFrameView();
  }

  LayoutShiftTracker& GetLayoutShiftTracker() {
    return GetLocalFrameView()->GetLayoutShiftTracker();
  }

  PaintArtifactCompositor* paint_artifact_compositor() {
    return GetLocalFrameView()->GetPaintArtifactCompositor();
  }

  void SetHtmlInnerHTML(const String& content) {
    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(content);
    UpdateAllLifecyclePhasesForTest();
  }

  void UpdateAllLifecyclePhasesForTest() {
    web_view_helper_->GetWebView()->MainFrameWidget()->UpdateAllLifecyclePhases(
        DocumentUpdateReason::kTest);
  }

  using State = ViewTransition::State;

  State GetState(DOMViewTransition* transition) const {
    return transition->GetViewTransitionForTest()->state_;
  }

  // Starts capturing the document for a cross-document navigation, as is done
  // for the outgoing document. `navigation_snapshot_state_` is set once the
  // capture finishes.
  void StartSnapshotDocumentForNavigation() {
    navigation_snapshot_state_.reset();
    auto page_swap_params = mojom::blink::PageSwapEventParams::New();
    page_swap_params->url = KURL("http://test.com");
    page_swap_params->navigation_type =
        mojom::blink::NavigationTypeForNavigationApi::kPush;
    // The fixture outlives the document, which runs the callback if the
    // transition is skipped during teardown.
    ViewTransitionSupplement::SnapshotDocumentForNavigation(
        GetDocument(), blink::ViewTransitionToken(),
        std::move(page_swap_params),
        base::BindLambdaForTesting([this](const ViewTransitionState& state) {
          navigation_snapshot_state_ = state;
        }));
  }

  // Captures the document for a cross-document navigation, as is done for the
  // outgoing document, and returns whether the capture finished.
  bool SnapshotDocumentForNavigation() {
    StartSnapshotDocumentForNavigation();
    UpdateAllLifecyclePhasesAndFinishDirectives();
    return navigation_snapshot_state_.has_value();
  }

  void FinishTransition() {
    auto* transition = ViewTransitionUtils::GetTransition(GetDocument());
    if (transition) {
      transition->SkipTransition(ViewTransition::PromiseResponse::kRejectAbort,
                                 ViewTransitionSkipReason::kUserSkipped);
    }
  }

  bool ShouldCompositeForViewTransition(Element* e) {
    auto* layout_object = e->GetLayoutObject();
    auto* transition = ViewTransitionUtils::GetTransition(GetDocument());
    return layout_object && transition &&
           transition->NeedsViewTransitionEffectNode(*layout_object);
  }

  void ValidatePseudoElementTree(
      Element* scope,
      const Vector<AtomicString>& view_transition_names,
      bool has_incoming_image) {
    // Scoped view transitions use nested groups. Limit tree builder traversal
    // check to document view transitions.
    bool document_transition = scope == GetDocument().documentElement();
    auto* transition_pseudo = DynamicTo<ViewTransitionTransitionElement>(
        scope->GetPseudoElement(kPseudoIdViewTransition));

    ASSERT_TRUE(transition_pseudo);
    EXPECT_TRUE(transition_pseudo->GetComputedStyle());
    EXPECT_TRUE(transition_pseudo->GetLayoutObject());

    PseudoElement* previous_container = nullptr;
    for (const auto& view_transition_name : view_transition_names) {
      SCOPED_TRACE(view_transition_name);
      auto* container_pseudo =
          transition_pseudo->FindViewTransitionGroupPseudoElement(
              view_transition_name);
      ASSERT_TRUE(container_pseudo);
      EXPECT_TRUE(container_pseudo->GetComputedStyle());
      EXPECT_TRUE(container_pseudo->GetLayoutObject());
      if (previous_container && document_transition) {
        EXPECT_EQ(LayoutTreeBuilderTraversal::NextSibling(*previous_container),
                  container_pseudo);
      }
      previous_container = container_pseudo;

      auto* image_wrapper_pseudo = container_pseudo->GetPseudoElement(
          kPseudoIdViewTransitionImagePair, view_transition_name);

      auto* outgoing_image = image_wrapper_pseudo->GetPseudoElement(
          kPseudoIdViewTransitionOld, view_transition_name);
      ASSERT_TRUE(outgoing_image);
      EXPECT_TRUE(outgoing_image->GetComputedStyle());
      EXPECT_TRUE(outgoing_image->GetLayoutObject());

      auto* incoming_image = image_wrapper_pseudo->GetPseudoElement(
          kPseudoIdViewTransitionNew, view_transition_name);

      if (!has_incoming_image) {
        ASSERT_FALSE(incoming_image);
        continue;
      }

      ASSERT_TRUE(incoming_image);
      EXPECT_TRUE(incoming_image->GetComputedStyle());
      EXPECT_TRUE(incoming_image->GetLayoutObject());
    }
  }

  // Returns whether the view transition content painted by `client` in the
  // last paint is under an effect with an SVG reference filter, or nullopt if
  // `client` didn't paint view transition content.
  std::optional<bool> ViewTransitionContentHasReferenceFilter(
      const DisplayItemClient& client) {
    const PaintArtifact& artifact = GetLocalFrameView()->GetPaintArtifact();
    for (const PaintChunk& chunk : artifact.GetPaintChunks()) {
      for (const DisplayItem& item : artifact.GetDisplayItemList().ItemsInRange(
               chunk.begin_index, chunk.end_index)) {
        if (item.GetType() != DisplayItem::kForeignLayerViewTransitionContent ||
            item.ClientId() != client.Id()) {
          continue;
        }
        for (const EffectPaintPropertyNode* effect =
                 &chunk.properties.Effect().Unalias();
             effect; effect = effect->UnaliasedParent()) {
          if (effect->HasReferenceFilter()) {
            return true;
          }
        }
        return false;
      }
    }
    return std::nullopt;
  }

  // Whether `element` painted its background in the last paint.
  bool PaintedBackground(const Element& element) {
    const LayoutObject* object = element.GetLayoutObject();
    if (!object) {
      ADD_FAILURE() << "No layout object";
      return false;
    }
    for (const DisplayItem& item :
         GetLocalFrameView()->GetPaintArtifact().GetDisplayItemList()) {
      if (item.ClientId() == object->Id() &&
          item.GetType() == DisplayItem::kBoxDecorationBackground) {
        return true;
      }
    }
    return false;
  }

  // Starts a view transition scoped to `scope_element`, whose update callback
  // removes #part, and advances it to the animation phase.
  DOMViewTransition* StartScopedTransitionRemovingPart(Element& scope_element) {
    ScriptState* script_state = GetScriptState();
    ScriptState::Scope scope(script_state);
    auto remove_part = [](const v8::FunctionCallbackInfo<v8::Value>& info) {
      static_cast<Document*>(info.Data().As<v8::External>()->Value(
                                 gin::kViewTransitionTestDocumentTag))
          ->getElementById(AtomicString("part"))
          ->remove();
    };
    auto* callback = V8ViewTransitionCallback::Create(
        v8::Function::New(
            script_state->GetContext(), remove_part,
            v8::External::New(script_state->GetIsolate(), &GetDocument(),
                              gin::kViewTransitionTestDocumentTag))
            .ToLocalChecked());
    auto* transition = ScopedViewTransition::startViewTransition(
        script_state, scope_element, callback, ASSERT_NO_EXCEPTION);
    UpdateAllLifecyclePhasesAndFinishDirectives();
    test::RunPendingTasks();
    UpdateAllLifecyclePhasesAndFinishDirectives();
    return transition;
  }

 protected:
  test::TaskEnvironment task_environment;

  std::optional<ViewTransitionState> navigation_snapshot_state_;
  std::unique_ptr<frame_test_helpers::WebViewHelper> web_view_helper_;
};

INSTANTIATE_PAINT_TEST_SUITE_P(ViewTransitionTest);

TEST_P(ViewTransitionTest, LayoutShift) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .shared {
        width: 100px;
        height: 100px;
        view-transition-name: shared;
        contain: layout;
        background: green;
      }
    </style>
    <div id=target class=shared></div>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* view_transition_callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), view_transition_callback,
      IGNORE_EXCEPTION_FOR_TESTING);

  ScriptPromiseTester finished_tester(script_state,
                                      transition->finished(script_state));
  EXPECT_EQ(GetState(transition), State::kCaptureTagDiscovery);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  EXPECT_EQ(GetState(transition), State::kDOMCallbackRunning);

  // We should have a start request from the async callback passed to start()
  // resolving.
  test::RunPendingTasks();
  auto start_requests =
      GetDocument().GetViewTransitions().TakePendingRequests();
  EXPECT_FALSE(start_requests.empty());
  EXPECT_EQ(GetState(transition), State::kAnimating);

  // We should have a transition pseudo
  auto* transition_pseudo = GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition);
  ASSERT_TRUE(transition_pseudo);
  auto* container_pseudo = transition_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionGroup, AtomicString("shared"));
  ASSERT_TRUE(container_pseudo);
  auto* container_box = To<LayoutBox>(container_pseudo->GetLayoutObject());
  EXPECT_EQ(PhysicalSize(100, 100), container_box->StitchedSize());

  // View transition elements should not cause a layout shift.
  auto* target = To<LayoutBox>(
      GetDocument().getElementById(AtomicString("target"))->GetLayoutObject());
  EXPECT_FLOAT_EQ(0, GetLayoutShiftTracker().Score());
  EXPECT_EQ(PhysicalSize(100, 100), target->StitchedSize());

  FinishTransition();
  finished_tester.WaitUntilSettled();
}

TEST_P(ViewTransitionTest, HistogramsRecorded) {
  base::HistogramTester histogram_tester;

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* view_transition_callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  ViewTransitionSupplement::startViewTransition(script_state, GetDocument(),
                                                view_transition_callback,
                                                IGNORE_EXCEPTION_FOR_TESTING);

  // This should trigger kCaptureTagDiscovery and kCaptureRequestPending
  UpdateAllLifecyclePhasesForTest();

  // CaptureTagDiscoveryDuration should be recorded.
  histogram_tester.ExpectTotalCount(
      "Blink.ViewTransitions.CaptureTagDiscoveryDuration", 1);

  // We need to finish capture to move to kCaptured and then kDOMCallbackRunning
  UpdateAllLifecyclePhasesAndFinishDirectives();

  // At this point, CaptureRequestToDOMCallbackRunningDelay should be recorded.
  histogram_tester.ExpectTotalCount(
      "Blink.ViewTransitions.CaptureRequestToDOMCallbackRunningDelay", 1);

  // Run pending tasks to let the DOM callback finish
  test::RunPendingTasks();

  // Now DOMCallbackRunDuration should be recorded.
  histogram_tester.ExpectTotalCount(
      "Blink.ViewTransitions.DOMCallbackRunDuration", 1);

  // Now we are in kAnimating. We need to finish it.
  UpdateAllLifecyclePhasesAndFinishDirectives();

  // DOMCallbackFinishedToAnimationRequestedDuration should be recorded.
  histogram_tester.ExpectTotalCount(
      "Blink.ViewTransitions.DOMCallbackFinishedToAnimationRequestedDuration",
      1);

  // AnimateRequestToAnimatingDelay should be recorded.
  histogram_tester.ExpectTotalCount(
      "Blink.ViewTransitions.AnimateRequestToAnimatingDelay", 1);

  FinishTransition();
}

TEST_P(ViewTransitionTest, TransitionCreatesNewObject) {
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* first_callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));
  auto* second_callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* first_transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), first_callback,
      IGNORE_EXCEPTION_FOR_TESTING);
  auto* second_transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), second_callback,
      IGNORE_EXCEPTION_FOR_TESTING);

  EXPECT_TRUE(first_transition);
  EXPECT_EQ(GetState(first_transition), State::kAborted);
  EXPECT_TRUE(second_transition);
  EXPECT_NE(first_transition, second_transition);

  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();
}

TEST_P(ViewTransitionTest, TransitionReadyPromiseResolves) {
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* view_transition_callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), view_transition_callback,
      IGNORE_EXCEPTION_FOR_TESTING);

  ScriptPromiseTester promise_tester(script_state,
                                     transition->ready(script_state));

  EXPECT_EQ(GetState(transition), State::kCaptureTagDiscovery);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  EXPECT_EQ(GetState(transition), State::kDOMCallbackRunning);

  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();
  EXPECT_EQ(GetState(transition), State::kAnimating);

  promise_tester.WaitUntilSettled();
  EXPECT_TRUE(promise_tester.IsFulfilled());

  FinishTransition();
}

TEST_P(ViewTransitionTest, PrepareTransitionElementsWantToBeComposited) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      /* TODO(crbug.com/1336462): html.css is parsed before runtime flags are enabled */
      html { view-transition-name: root; }
      div { width: 100px; height: 100px; contain: paint }
      #e1 { view-transition-name: e1; }
      #e3 { view-transition-name: e3; }
    </style>

    <div id=e1></div>
    <div id=e2></div>
    <div id=e3></div>
  )HTML");

  auto* e1 = GetDocument().getElementById(AtomicString("e1"));
  auto* e2 = GetDocument().getElementById(AtomicString("e2"));
  auto* e3 = GetDocument().getElementById(AtomicString("e3"));

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* view_transition_callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), view_transition_callback,
      IGNORE_EXCEPTION_FOR_TESTING);

  EXPECT_EQ(GetState(transition), State::kCaptureTagDiscovery);
  EXPECT_FALSE(ShouldCompositeForViewTransition(e1));
  EXPECT_FALSE(ShouldCompositeForViewTransition(e2));
  EXPECT_FALSE(ShouldCompositeForViewTransition(e3));

  // Update the lifecycle while keeping the transition active.
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(GetState(transition), State::kCapturing);
  EXPECT_TRUE(ShouldCompositeForViewTransition(e1));
  EXPECT_FALSE(ShouldCompositeForViewTransition(e2));
  EXPECT_TRUE(ShouldCompositeForViewTransition(e3));

  EXPECT_TRUE(ElementIsComposited("e1"));
  EXPECT_FALSE(ElementIsComposited("e2"));
  EXPECT_TRUE(ElementIsComposited("e3"));

  UpdateAllLifecyclePhasesAndFinishDirectives();

  EXPECT_FALSE(ShouldCompositeForViewTransition(e1));
  EXPECT_FALSE(ShouldCompositeForViewTransition(e2));
  EXPECT_FALSE(ShouldCompositeForViewTransition(e3));

  // We need to actually run the lifecycle in order to see the full effect of
  // finishing directives.
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(ElementIsComposited("e1"));
  EXPECT_FALSE(ElementIsComposited("e2"));
  EXPECT_FALSE(ElementIsComposited("e3"));

  FinishTransition();
  test::RunPendingTasks();
}

TEST_P(ViewTransitionTest, StartTransitionElementsWantToBeComposited) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      /* TODO(crbug.com/1336462): html.css is parsed before runtime flags are enabled */
      html { view-transition-name: root; }
      div { contain: paint; width: 100px; height: 100px; background: blue; }
    </style>
    <div id=e1></div>
    <div id=e2></div>
    <div id=e3></div>
  )HTML");

  auto* e1 = GetDocument().getElementById(AtomicString("e1"));
  auto* e2 = GetDocument().getElementById(AtomicString("e2"));
  auto* e3 = GetDocument().getElementById(AtomicString("e3"));

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  DummyExceptionStateForTesting exception_state;

  // Set two of the elements to be shared.
  e1->setAttribute(html_names::kStyleAttr,
                   AtomicString("view-transition-name: e1"));
  e3->setAttribute(html_names::kStyleAttr,
                   AtomicString("view-transition-name: e3"));

  struct Data {
    STACK_ALLOCATED();

   public:
    Data(Document& document,
         ScriptState* script_state,
         ExceptionState& exception_state,
         Element* e1,
         Element* e2)
        : document(document),
          script_state(script_state),
          exception_state(exception_state),
          e1(e1),
          e2(e2) {}

    Document& document;
    ScriptState* script_state;
    ExceptionState& exception_state;
    Element* e1;
    Element* e2;
  };
  Data data(GetDocument(), script_state, exception_state, e1, e2);

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {
        auto* data = static_cast<Data*>(info.Data().As<v8::External>()->Value(
            gin::kViewTransitionTestDataTag));
        data->document.getElementById(AtomicString("e1"))
            ->setAttribute(html_names::kStyleAttr, g_empty_atom);
        data->document.getElementById(AtomicString("e3"))
            ->setAttribute(html_names::kStyleAttr, g_empty_atom);
        data->e1->setAttribute(html_names::kStyleAttr,
                               AtomicString("view-transition-name: e1"));
        data->e2->setAttribute(html_names::kStyleAttr,
                               AtomicString("view-transition-name: e2"));
      };
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda,
                        v8::External::New(script_state->GetIsolate(), &data,
                                          gin::kViewTransitionTestDataTag))
          .ToLocalChecked();

  ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback), exception_state);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(ShouldCompositeForViewTransition(e1));
  EXPECT_FALSE(ShouldCompositeForViewTransition(e2));
  EXPECT_TRUE(ShouldCompositeForViewTransition(e3));

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();

  EXPECT_TRUE(ShouldCompositeForViewTransition(e1));
  EXPECT_TRUE(ShouldCompositeForViewTransition(e2));
  EXPECT_FALSE(ShouldCompositeForViewTransition(e3));

  FinishTransition();
  test::RunPendingTasks();
}

TEST_P(ViewTransitionTest, TransitionCleanedUpBeforePromiseResolution) {
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* view_transition_callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), view_transition_callback,
      IGNORE_EXCEPTION_FOR_TESTING);
  ScriptPromiseTester promise_tester(script_state,
                                     transition->finished(script_state));

  // ActiveScriptWrappable should keep the transition alive.
  ThreadState::Current()->CollectAllGarbageForTesting();

  EXPECT_EQ(GetState(transition), State::kCaptureTagDiscovery);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  EXPECT_EQ(GetState(transition), State::kDOMCallbackRunning);

  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  FinishTransition();
  promise_tester.WaitUntilSettled();
  // There is no current way to successfully finish a transition from a
  // unittest. Web tests focus on successful completion tests.
  EXPECT_TRUE(promise_tester.IsFulfilled());
}

TEST_P(ViewTransitionTest, RenderingPausedTest) {
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* view_transition_callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), view_transition_callback,
      IGNORE_EXCEPTION_FOR_TESTING);

  ScriptPromiseTester finished_tester(script_state,
                                      transition->finished(script_state));
  EXPECT_EQ(GetState(transition), State::kCaptureTagDiscovery);

  UpdateAllLifecyclePhasesForTest();
  WillSnapshotCommitState();

  // Visual updates paused during capture phase.
  EXPECT_TRUE(LayerTreeHost()->IsRenderingPaused());

  UpdateAllLifecyclePhasesAndFinishDirectives();
  EXPECT_EQ(GetState(transition), State::kDOMCallbackRunning);

  // Visual updates are stalled between captured and start.
  EXPECT_TRUE(LayerTreeHost()->IsRenderingPaused());

  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesAndFinishDirectives();

  // Visual updates are restored on start.
  EXPECT_FALSE(LayerTreeHost()->IsRenderingPaused());

  FinishTransition();
  finished_tester.WaitUntilSettled();
  EXPECT_TRUE(finished_tester.IsFulfilled());
}

TEST_P(ViewTransitionTest, Abandon) {
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* view_transition_callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), view_transition_callback,
      IGNORE_EXCEPTION_FOR_TESTING);
  ScriptPromiseTester finished_tester(script_state,
                                      transition->finished(script_state));
  EXPECT_EQ(GetState(transition), State::kCaptureTagDiscovery);

  transition->skipTransition();
  test::RunPendingTasks();

  finished_tester.WaitUntilSettled();
  EXPECT_TRUE(finished_tester.IsFulfilled());
}

TEST_P(ViewTransitionTest, SkipReasonUserSkipped) {
  base::HistogramTester histogram_tester;
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), callback, IGNORE_EXCEPTION_FOR_TESTING);
  ScriptPromiseTester ready_tester(script_state,
                                   transition->ready(script_state));
  ScriptPromiseTester finished_tester(script_state,
                                      transition->finished(script_state));

  transition->skipTransition();
  test::RunPendingTasks();

  ready_tester.WaitUntilSettled();
  EXPECT_TRUE(ready_tester.IsRejected());
  DOMException* exception = V8DOMException::ToWrappable(
      script_state->GetIsolate(), ready_tester.Value().V8Value());
  ASSERT_TRUE(exception);
  EXPECT_EQ(exception->message(),
            "Transition was skipped. skipTransition() called");

  finished_tester.WaitUntilSettled();
  EXPECT_TRUE(finished_tester.IsFulfilled());

  histogram_tester.ExpectUniqueSample("Blink.ViewTransitions.SkipReason",
                                      ViewTransitionSkipReason::kUserSkipped,
                                      1);
}

TEST_P(ViewTransitionTest, SkipReasonNewTransitionStarted) {
  base::HistogramTester histogram_tester;
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* callback1 = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));
  auto* callback2 = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* transition1 = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), callback1, IGNORE_EXCEPTION_FOR_TESTING);
  ScriptPromiseTester ready_tester1(script_state,
                                    transition1->ready(script_state));
  ScriptPromiseTester finished_tester1(script_state,
                                       transition1->finished(script_state));

  auto* transition2 = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), callback2, IGNORE_EXCEPTION_FOR_TESTING);
  ScriptPromiseTester finished_tester2(script_state,
                                       transition2->finished(script_state));

  transition2->skipTransition();
  test::RunPendingTasks();

  ready_tester1.WaitUntilSettled();
  EXPECT_TRUE(ready_tester1.IsRejected());
  DOMException* exception1 = V8DOMException::ToWrappable(
      script_state->GetIsolate(), ready_tester1.Value().V8Value());
  ASSERT_TRUE(exception1);
  EXPECT_EQ(exception1->message(),
            "Transition was skipped. New ViewTransition started");

  finished_tester1.WaitUntilSettled();
  EXPECT_TRUE(finished_tester1.IsFulfilled());

  finished_tester2.WaitUntilSettled();
  EXPECT_TRUE(finished_tester2.IsFulfilled());

  histogram_tester.ExpectBucketCount(
      "Blink.ViewTransitions.SkipReason",
      ViewTransitionSkipReason::kNewTransitionStarted, 1);
}

TEST_P(ViewTransitionTest, SkipReasonDocumentHidden) {
  base::HistogramTester histogram_tester;
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  GetDocument().GetPage()->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHidden, true);

  MockFunctionScope funcs(script_state);
  auto* callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), callback, IGNORE_EXCEPTION_FOR_TESTING);
  ScriptPromiseTester ready_tester(script_state,
                                   transition->ready(script_state));
  ScriptPromiseTester finished_tester(script_state,
                                      transition->finished(script_state));

  test::RunPendingTasks();

  ready_tester.WaitUntilSettled();
  EXPECT_TRUE(ready_tester.IsRejected());
  DOMException* exception = V8DOMException::ToWrappable(
      script_state->GetIsolate(), ready_tester.Value().V8Value());
  ASSERT_TRUE(exception);
  EXPECT_EQ(exception->message(),
            "Transition was aborted because of invalid state. Document hidden");

  finished_tester.WaitUntilSettled();
  EXPECT_TRUE(finished_tester.IsFulfilled());

  GetDocument().GetPage()->SetVisibilityState(
      mojom::blink::PageVisibilityState::kVisible, false);

  histogram_tester.ExpectUniqueSample("Blink.ViewTransitions.SkipReason",
                                      ViewTransitionSkipReason::kDocumentHidden,
                                      1);
}

TEST_P(ViewTransitionTest, ScopedElementRemoved) {
  // TODO: Implement me.
  SetHtmlInnerHTML(R"HTML(
    <style>
      ::view-transition-group(*) { animation-duration: 100s; }
      #scope { width: 200px; height: 300px; contain: strict;
        position: relative; z-index: 0; background: white; }
    </style>
    <div id=scope>
    </div>
  )HTML");

  auto* document = &GetDocument();
  Element* scope_element = document->getElementById(AtomicString("scope"));
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto lambda = [](const v8::FunctionCallbackInfo<v8::Value>& info) {};
  auto* callback = V8ViewTransitionCallback::Create(
      v8::Function::New(script_state->GetContext(), lambda,
                        v8::External::New(script_state->GetIsolate(), document,
                                          gin::kViewTransitionTestDocumentTag))
          .ToLocalChecked());

  auto* transition = ScopedViewTransition::startViewTransition(
      script_state, *scope_element, callback, IGNORE_EXCEPTION_FOR_TESTING);

  UpdateAllLifecyclePhasesForTest();

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kAnimating);
  // Removal of the element forcefully halts the view transition, as the
  // pseudo-elements are removed and the view transition was only being kept
  // alive by a weak reference to the associated element.
  scope_element->remove();
  // Forcing garbage collection, triggers a call to ~ViewTransitionStyleTracker
  // while the state is not idle or finished. This chain of events triggered
  // a CHECK failure (see: crbug.com/415376109). The check is no longer
  // relevant since the style engine no longer keeps a persistent list of
  // active view transition names. These names are now stored directly in
  // ViewTransitionStyleTracker. This test ensures that we don't regress this
  // edge case by reintroducing an assumption about the style tracker's state.
  ThreadState::Current()->CollectAllGarbageForTesting();
}

// Checks that the pseudo-element tree is correctly build for ::transition*
// pseudo-elements.
TEST_P(ViewTransitionTest, ViewTransitionPseudoTree) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      /* TODO(crbug.com/1336462): html.css is parsed before runtime flags are enabled */
      html { view-transition-name: root; }
      div { width: 100px; height: 100px; contain: paint; background: blue }
    </style>

    <div id=e1 style="view-transition-name: e1"></div>
    <div id=e2 style="view-transition-name: e2"></div>
    <div id=e3 style="view-transition-name: e3"></div>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  DummyExceptionStateForTesting exception_state;
  Element* root_element = GetDocument().documentElement();

  struct Data {
    STACK_ALLOCATED();

   public:
    Data(ScriptState* script_state,
         ExceptionState& exception_state,
         Document& document)
        : script_state(script_state),
          exception_state(exception_state),
          document(document) {}

    ScriptState* script_state;
    ExceptionState& exception_state;
    Document& document;
  };
  Data data(script_state, exception_state, GetDocument());

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda,
                        v8::External::New(script_state->GetIsolate(), &data,
                                          gin::kViewTransitionTestDataTag))
          .ToLocalChecked();

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  // The prepare phase should generate the pseudo tree.
  const Vector<AtomicString> view_transition_names = {
      AtomicString("root"), AtomicString("e1"), AtomicString("e2"),
      AtomicString("e3")};
  ValidatePseudoElementTree(root_element, view_transition_names, false);

  // Finish the prepare phase, mutate the DOM and start the animation.
  UpdateAllLifecyclePhasesAndFinishDirectives();
  SetHtmlInnerHTML(R"HTML(
    <style>
      /* TODO(crbug.com/1336462): html.css is parsed before runtime flags are enabled */
      html { view-transition-name: root; }
      div { width: 200px; height: 200px; contain: paint }
    </style>

    <div id=e1 style="view-transition-name: e1"></div>
    <div id=e2 style="view-transition-name: e2"></div>
    <div id=e3 style="view-transition-name: e3"></div>
  )HTML");
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kAnimating);

  // The start phase should generate pseudo-elements for rendering new live
  // content.
  UpdateAllLifecyclePhasesAndFinishDirectives();
  ValidatePseudoElementTree(root_element, view_transition_names, true);

  // Finish the animations which should remove the pseudo-element tree.
  FinishTransition();
  UpdateAllLifecyclePhasesAndFinishDirectives();
  EXPECT_FALSE(GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition));
}

TEST_P(ViewTransitionTest, ScopedPseudoTree) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      ::view-transition-group(*) { animation-duration: 0s; }
      #scope { width: 200px; height: 300px; contain: strict;
        position: relative; z-index: 0; background: white; }
      #scope div { width: 100px; height: 100px; contain: paint; background: blue }
    </style>
    <div id=scope>
      <div id=e1 style="view-transition-name: e1"></div>
      <div id=e2 style="view-transition-name: e2"></div>
      <div id=e3 style="view-transition-name: e3"></div>
    </div>
  )HTML");

  auto* document = &GetDocument();
  Element* scope_element = document->getElementById(AtomicString("scope"));
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto lambda = [](const v8::FunctionCallbackInfo<v8::Value>& info) {};
  auto* callback = V8ViewTransitionCallback::Create(
      v8::Function::New(script_state->GetContext(), lambda,
                        v8::External::New(script_state->GetIsolate(), document,
                                          gin::kViewTransitionTestDocumentTag))
          .ToLocalChecked());

  auto* transition = ScopedViewTransition::startViewTransition(
      script_state, *scope_element, callback, IGNORE_EXCEPTION_FOR_TESTING);

  UpdateAllLifecyclePhasesForTest();

  const Vector<AtomicString> view_transition_names = {
      AtomicString("e1"), AtomicString("e2"), AtomicString("e3")};
  ValidatePseudoElementTree(scope_element, view_transition_names, false);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kAnimating);

  ValidatePseudoElementTree(scope_element, view_transition_names, true);

  // Only the scope element should have view transition pseudos.
  EXPECT_FALSE(GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kPendingDone);
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kFinished);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(scope_element->GetPseudoElement(kPseudoIdViewTransition));
}

TEST_P(ViewTransitionTest, ViewTransitionElementInvalidation) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      /* TODO(crbug.com/1336462): html.css is parsed before runtime flags are enabled */
      html { view-transition-name: root; }
      div {
        width: 100px;
        height: 100px;
        contain: paint;
        view-transition-name: shared;
      }
    </style>

    <div id=element></div>
  )HTML");

  auto* element = GetDocument().getElementById(AtomicString("element"));

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  // Finish the prepare phase, mutate the DOM and start the animation.
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kAnimating);

  // The start phase should generate pseudo-elements for rendering new live
  // content.
  UpdateAllLifecyclePhasesAndFinishDirectives();

  EXPECT_FALSE(element->GetLayoutObject()->NeedsPaintPropertyUpdate());

  // Finish the animations which should remove the pseudo-element tree.
  FinishTransition();

  EXPECT_TRUE(element->GetLayoutObject()->NeedsPaintPropertyUpdate());

  UpdateAllLifecyclePhasesAndFinishDirectives();
}

TEST_P(ViewTransitionTest, InspectorStyleResolver) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      /* TODO(crbug.com/1336462): html.css is parsed before runtime flags are enabled */
      html { view-transition-name: root; }
      ::view-transition {
        background-color: red;
      }
      ::view-transition-group(foo) {
        background-color: blue;
      }
      ::view-transition-image-pair(foo) {
        background-color: lightblue;
      }
      ::view-transition-new(foo) {
        background-color: black;
      }
      ::view-transition-old(foo) {
        background-color: grey;
      }
      div {
        view-transition-name: foo;
        width: 100px;
        height: 100px;
        contain: paint;
      }
    </style>
    <div></div>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  // Finish the prepare phase, mutate the DOM and start the animation.
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kAnimating);

  struct TestCase {
    PseudoId pseudo_id;
    bool uses_tags;
    String user_rule;
  };
  TestCase test_cases[] = {
      {kPseudoIdViewTransition, false,
       "::view-transition { background-color: red; }"},
      {kPseudoIdViewTransitionGroup, true,
       "::view-transition-group(foo) { background-color: blue; }"},
      {kPseudoIdViewTransitionImagePair, true,
       "::view-transition-image-pair(foo) { background-color: lightblue; }"},
      {kPseudoIdViewTransitionNew, true,
       "::view-transition-new(foo) { background-color: black; }"},
      {kPseudoIdViewTransitionOld, true,
       "::view-transition-old(foo) { background-color: grey; }"}};

  for (const auto& test_case : test_cases) {
    InspectorStyleResolver resolver(
        GetDocument().documentElement(), test_case.pseudo_id,
        test_case.uses_tags ? AtomicString("foo") : g_null_atom);
    auto* pseudo_element_rules = resolver.MatchedRules();

    // The resolver collects developer and UA rules.
    EXPECT_GT(pseudo_element_rules->size(), 1u);
    EXPECT_EQ(pseudo_element_rules->back().rule->cssText(),
              test_case.user_rule);
  }

  InspectorStyleResolver parent_resolver(GetDocument().documentElement(),
                                         kPseudoIdNone, g_null_atom);
  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(PseudoElementTagName(test_case.pseudo_id));
    Member<InspectorCSSMatchedRules> matched_rules_for_pseudo;

    bool found_rule_for_root = false;
    for (const auto& matched_rules : parent_resolver.PseudoElementRules()) {
      if (matched_rules->pseudo_id != test_case.pseudo_id)
        continue;
      if (matched_rules->pseudo_argument == "root") {
        EXPECT_FALSE(found_rule_for_root);
        found_rule_for_root = true;
        continue;
      }

      EXPECT_FALSE(matched_rules_for_pseudo);
      matched_rules_for_pseudo = matched_rules;
    }

    ASSERT_TRUE(matched_rules_for_pseudo);
    // Pseudo-elements which are generated for each tag should include the root
    // by default.
    EXPECT_EQ(found_rule_for_root, test_case.uses_tags);
    EXPECT_EQ(matched_rules_for_pseudo->pseudo_argument,
              test_case.uses_tags ? AtomicString("foo") : g_null_atom);

    auto pseudo_element_rules = matched_rules_for_pseudo->matched_rules;
    // The resolver collects developer and UA rules.
    EXPECT_GT(pseudo_element_rules->size(), 1u);
    EXPECT_EQ(pseudo_element_rules->back().rule->cssText(),
              test_case.user_rule);
  }

  FinishTransition();
  UpdateAllLifecyclePhasesAndFinishDirectives();
}

// Per spec, the group animation animates backdrop-filter from the old
// element's value to the new element's value. If both are `none`, the value
// can't change, so the group shouldn't get a composited backdrop-filter effect,
// which would require render surfaces for the group and for its backdrop root.
// The animation is still a current backdrop-filter animation, which makes the
// group a stacking context.
TEST_P(ViewTransitionTest, NoneBackdropFilterGroupAnimation) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      div {
        view-transition-name: foo;
        width: 100px;
        height: 100px;
        contain: paint;
      }
    </style>
    <div id=target></div>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();
  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesForTest();

  auto* transition_pseudo = To<ViewTransitionTransitionElement>(
      GetDocument().documentElement()->GetPseudoElement(
          kPseudoIdViewTransition));
  ASSERT_TRUE(transition_pseudo);
  auto* group = transition_pseudo->FindViewTransitionGroupPseudoElement(
      AtomicString("foo"));
  ASSERT_TRUE(group);

  ElementAnimations* element_animations = group->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  bool animates_backdrop_filter = false;
  for (const auto& entry : element_animations->Animations()) {
    animates_backdrop_filter |= entry.key->effect()->Affects(
        PropertyHandle(GetCSSPropertyBackdropFilter()));
  }
  EXPECT_TRUE(animates_backdrop_filter);

  auto has_composited_backdrop_filter_animation = [&]() {
    const auto* properties =
        group->GetLayoutObject()->FirstFragment().PaintProperties();
    return properties && properties->Effect() &&
           properties->Effect()->HasActiveBackdropFilterAnimation();
  };

  const ComputedStyle* style = &group->ComputedStyleRef();
  EXPECT_TRUE(style->HasCurrentTransformAnimation());
  EXPECT_TRUE(style->HasCurrentBackdropFilterAnimation());
  EXPECT_FALSE(style->HasCurrentDynamicBackdropFilterAnimation());
  EXPECT_FALSE(has_composited_backdrop_filter_animation());

  // If the new element's backdrop-filter changes, the group animation animates
  // to the new value, so the group needs a composited backdrop-filter effect.
  // The new value is captured after pre-paint, and the view transition styles
  // are updated in the next lifecycle update.
  GetDocument()
      .getElementById(AtomicString("target"))
      ->setAttribute(html_names::kStyleAttr,
                     AtomicString("backdrop-filter: blur(5px)"));
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  style = &group->ComputedStyleRef();
  EXPECT_TRUE(style->HasCurrentBackdropFilterAnimation());
  EXPECT_TRUE(style->HasCurrentDynamicBackdropFilterAnimation());
  EXPECT_TRUE(has_composited_backdrop_filter_animation());

  FinishTransition();
  UpdateAllLifecyclePhasesAndFinishDirectives();
}

// The old and new pseudo-elements have a `mix-blend-mode: plus-lighter`
// animation whose value can't change. An author !important declaration, e.g. to
// opt out of the plus-lighter blending, prevents it from running on the
// compositor, but it still shouldn't tick on the main thread.
TEST_P(ViewTransitionTest, ImportantBlendModeDoesNotTickStaticAnimation) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      div {
        view-transition-name: foo;
        width: 100px;
        height: 100px;
        contain: paint;
      }
      ::view-transition-old(*), ::view-transition-new(*) {
        mix-blend-mode: normal !important;
      }
    </style>
    <div id=target></div>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();
  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesForTest();

  auto* transition_pseudo = To<ViewTransitionTransitionElement>(
      GetDocument().documentElement()->GetPseudoElement(
          kPseudoIdViewTransition));
  ASSERT_TRUE(transition_pseudo);
  const AtomicString name("foo");
  auto* group = transition_pseudo->FindViewTransitionGroupPseudoElement(name);
  ASSERT_TRUE(group);
  auto* image_pair =
      group->GetPseudoElement(kPseudoIdViewTransitionImagePair, name);
  ASSERT_TRUE(image_pair);

  int blend_mode_animation_count = 0;
  for (PseudoId pseudo_id :
       {kPseudoIdViewTransitionOld, kPseudoIdViewTransitionNew}) {
    auto* pseudo = image_pair->GetPseudoElement(pseudo_id, name);
    ASSERT_TRUE(pseudo);
    // The author's !important declaration wins over the animation.
    EXPECT_FALSE(pseudo->ComputedStyleRef().HasBlendMode());
    ElementAnimations* element_animations = pseudo->GetElementAnimations();
    ASSERT_TRUE(element_animations);
    for (const auto& entry : element_animations->Animations()) {
      Animation* animation = entry.key;
      if (!animation->effect()->Affects(
              PropertyHandle(GetCSSPropertyMixBlendMode()))) {
        continue;
      }
      ++blend_mode_animation_count;
      EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
      EXPECT_TRUE(animation->AnimationHasNoEffect());
    }
  }
  EXPECT_EQ(2, blend_mode_animation_count);

  FinishTransition();
  UpdateAllLifecyclePhasesAndFinishDirectives();
}

TEST_P(ViewTransitionTest, VirtualKeyboardDoesntAffectSnapshotSize) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .target {
        contain: layout;
        width: 100px;
        height: 100px;
        view-transition-name: target;
      }
    </style>
    <div class="target">
    </div>
  )HTML");

  // Simulate a content-resizing virtual keyboard appearing.
  const int kVirtualKeyboardHeight = 50;
  gfx::Size original_size = web_view_helper_->GetWebView()->Size();

  ASSERT_GT(original_size.height(), kVirtualKeyboardHeight);
  gfx::Size new_size = gfx::Size(
      original_size.width(), original_size.height() - kVirtualKeyboardHeight);

  web_view_helper_->Resize(new_size);
  web_view_helper_->LocalMainFrame()
      ->FrameWidgetImpl()
      ->SetVirtualKeyboardResizeHeightForTesting(kVirtualKeyboardHeight);

  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  // The snapshot rect should not have been shrunk by the virtual keyboard, even
  // though it shrinks the WebView.
  EXPECT_EQ(transition->GetViewTransitionForTest()->GetSnapshotRootSize(),
            original_size);

  // The height of the ::view-transition should come from the snapshot root
  // rect.
  {
    auto* transition_pseudo = GetDocument().documentElement()->GetPseudoElement(
        kPseudoIdViewTransition);
    int height = To<LayoutBox>(transition_pseudo->GetLayoutObject())
                     ->GetPhysicalFragment(0)
                     ->Size()
                     .height.ToInt();
    EXPECT_EQ(height, original_size.height());
  }

  // Finish the prepare phase, mutate the DOM and start the animation.
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kAnimating);

  // Simulate hiding the virtual keyboard.
  web_view_helper_->Resize(original_size);
  web_view_helper_->LocalMainFrame()
      ->FrameWidgetImpl()
      ->SetVirtualKeyboardResizeHeightForTesting(0);

  // The snapshot rect should remain the same size.
  EXPECT_EQ(transition->GetViewTransitionForTest()->GetSnapshotRootSize(),
            original_size);

  // The start phase should generate pseudo-elements for rendering new live
  // content.
  UpdateAllLifecyclePhasesAndFinishDirectives();

  // Finish the animations which should remove the pseudo-element tree.
  FinishTransition();

  UpdateAllLifecyclePhasesAndFinishDirectives();
}

TEST_P(ViewTransitionTest, DocumentWithNoDocumentElementHasNullTransition) {
  auto* document =
      Document::CreateForTest(*GetDocument().GetExecutionContext());
  ASSERT_FALSE(document->documentElement());

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  DOMViewTransition* transition = ViewTransitionSupplement::startViewTransition(
      script_state, *document,
      V8ViewTransitionCallback::Create(start_setup_callback),
      IGNORE_EXCEPTION_FOR_TESTING);
  ASSERT_FALSE(transition);
}

TEST_P(ViewTransitionTest, RootEffectLifetime) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      /* TODO(crbug.com/1336462): html.css is parsed before runtime flags are enabled */
      html { view-transition-name: root; }
    </style>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(GetDocument().GetLayoutView()->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(
      transition->GetViewTransitionForTest()->NeedsViewTransitionEffectNode(
          *GetDocument().GetLayoutView()));
}

TEST_P(ViewTransitionTest, PseudoAwareChildTraversal) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      :root {
        view-transition-name: none;
      }
      :root.transitioned {
        view-transition-name: root;
      }
      #foo {
        view-transition-name: foo;
      }
      #bar {
        view-transition-name: bar;
      }
      .transitioned #bar {
        view-transition-name: none;
      }
    </style>
    <div id="foo"></div>
    <div id="bar"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {
        auto* document =
            static_cast<Document*>(info.Data().As<v8::External>()->Value(
                gin::kViewTransitionTestDocumentTag));
        document->documentElement()->classList().Add(
            AtomicString("transitioned"));
      };

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(
          script_state->GetContext(), start_setup_lambda,
          v8::External::New(script_state->GetIsolate(), &GetDocument(),
                            gin::kViewTransitionTestDocumentTag))
          .ToLocalChecked();

  ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();

  auto* transition_pseudo = GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition);
  ASSERT_TRUE(transition_pseudo);

  EXPECT_EQ(GetDocument().documentElement()->PseudoAwareFirstChild(),
            static_cast<Node*>(GetDocument().head()));
  EXPECT_EQ(GetDocument().documentElement()->PseudoAwareLastChild(),
            transition_pseudo);

  // Root is last since it doesn't appear until encountered in the new view.
  auto* foo_group_pseudo = transition_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionGroup, AtomicString("foo"));
  auto* bar_group_pseudo = transition_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionGroup, AtomicString("bar"));
  auto* root_group_pseudo = transition_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionGroup, AtomicString("root"));

  EXPECT_EQ(transition_pseudo->PseudoAwareFirstChild(), foo_group_pseudo);
  EXPECT_EQ(transition_pseudo->PseudoAwareLastChild(), root_group_pseudo);

  auto* root_image_pair_pseudo = root_group_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("root"));
  auto* foo_image_pair_pseudo = foo_group_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("foo"));
  auto* bar_image_pair_pseudo = bar_group_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("bar"));

  EXPECT_EQ(foo_group_pseudo->PseudoAwareFirstChild(), foo_image_pair_pseudo);
  EXPECT_EQ(foo_group_pseudo->PseudoAwareLastChild(), foo_image_pair_pseudo);

  auto* foo_old_pseudo = foo_image_pair_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionOld, AtomicString("foo"));
  auto* foo_new_pseudo = foo_image_pair_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionNew, AtomicString("foo"));

  EXPECT_EQ(foo_image_pair_pseudo->PseudoAwareFirstChild(), foo_old_pseudo);
  EXPECT_EQ(foo_image_pair_pseudo->PseudoAwareLastChild(), foo_new_pseudo);

  auto* bar_old_pseudo = bar_image_pair_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionOld, AtomicString("bar"));
  EXPECT_EQ(bar_image_pair_pseudo->PseudoAwareFirstChild(), bar_old_pseudo);
  EXPECT_EQ(bar_image_pair_pseudo->PseudoAwareLastChild(), bar_old_pseudo);

  auto* root_new_pseudo = root_image_pair_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionNew, AtomicString("root"));
  EXPECT_EQ(root_image_pair_pseudo->PseudoAwareFirstChild(), root_new_pseudo);
  EXPECT_EQ(root_image_pair_pseudo->PseudoAwareLastChild(), root_new_pseudo);
}

// Note: This test includes view transition pseudos due to setup available in
// ViewTransitionTest. For full traversal of non-VT pseudos, see
// NodeTest.PseudoAwareSiblingTraversalAllPseudos in node_test.cc.
TEST_P(ViewTransitionTest, PseudoAwareSiblingTraversal) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #foo {
        view-transition-name: foo;
      }
      #bar {
        view-transition-name: bar;
      }
      html::after { content: ''; }
    </style>
    <div id="foo"></div>
    <div id="bar"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();

  auto* transition_pseudo = GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition);
  ASSERT_TRUE(transition_pseudo);
  PseudoElement* after =
      GetDocument().documentElement()->GetPseudoElement(kPseudoIdAfter);
  ASSERT_TRUE(after);

  // Order: ::after then ::view-transition
  EXPECT_FALSE(transition_pseudo->PseudoAwareNextSibling());
  EXPECT_EQ(transition_pseudo->PseudoAwarePreviousSibling(), after);

  auto* foo_group_pseudo = transition_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionGroup, AtomicString("foo"));
  auto* bar_group_pseudo = transition_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionGroup, AtomicString("bar"));
  auto* root_group_pseudo = transition_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionGroup, AtomicString("root"));

  EXPECT_EQ(root_group_pseudo->PseudoAwareNextSibling(), foo_group_pseudo);
  EXPECT_EQ(root_group_pseudo->PseudoAwarePreviousSibling(), nullptr);

  EXPECT_EQ(foo_group_pseudo->PseudoAwareNextSibling(), bar_group_pseudo);
  EXPECT_EQ(foo_group_pseudo->PseudoAwarePreviousSibling(), root_group_pseudo);

  EXPECT_EQ(bar_group_pseudo->PseudoAwareNextSibling(), nullptr);
  EXPECT_EQ(bar_group_pseudo->PseudoAwarePreviousSibling(), foo_group_pseudo);

  auto* foo_image_pair_pseudo = foo_group_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("foo"));
  auto* bar_image_pair_pseudo = bar_group_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("bar"));

  EXPECT_FALSE(foo_image_pair_pseudo->PseudoAwareNextSibling());
  EXPECT_FALSE(foo_image_pair_pseudo->PseudoAwarePreviousSibling());
  EXPECT_FALSE(bar_image_pair_pseudo->PseudoAwareNextSibling());
  EXPECT_FALSE(bar_image_pair_pseudo->PseudoAwarePreviousSibling());

  auto* foo_old_pseudo = foo_image_pair_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionOld, AtomicString("foo"));
  auto* foo_new_pseudo = foo_image_pair_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionNew, AtomicString("foo"));

  EXPECT_EQ(foo_old_pseudo->PseudoAwareNextSibling(), foo_new_pseudo);
  EXPECT_EQ(foo_old_pseudo->PseudoAwarePreviousSibling(), nullptr);
  EXPECT_EQ(foo_new_pseudo->PseudoAwareNextSibling(), nullptr);
  EXPECT_EQ(foo_new_pseudo->PseudoAwarePreviousSibling(), foo_old_pseudo);
}

// Note: This test includes view transition pseudos due to setup available in
// ViewTransitionTest. For full traversal of non-VT pseudos, see
// NodeTest.PseudoAwareSiblingTraversalAllPseudos in node_test.cc.
TEST_P(ViewTransitionTest, IncludingPseudoTraversal) {
  SetHtmlInnerHTML(R"HTML(
  <style>
    html { display: list-item; }
    html::marker {}
    html::before { content: ''}
    html::after { content: '' }
  </style>
  <div id="foo"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();

  Node* root = &GetDocument();
  Element* html = GetDocument().QuerySelector(AtomicString("html"));
  PseudoElement* vt = html->GetPseudoElement(kPseudoIdViewTransition);
  PseudoElement* vt_group =
      vt->GetPseudoElement(kPseudoIdViewTransitionGroup, AtomicString("root"));
  PseudoElement* vt_image_pair = vt_group->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("root"));
  PseudoElement* vt_old = vt_image_pair->GetPseudoElement(
      kPseudoIdViewTransitionOld, AtomicString("root"));
  PseudoElement* vt_new = vt_image_pair->GetPseudoElement(
      kPseudoIdViewTransitionNew, AtomicString("root"));

  PseudoElement* marker = html->GetPseudoElement(kPseudoIdMarker);
  PseudoElement* before = html->GetPseudoElement(kPseudoIdBefore);
  PseudoElement* after = html->GetPseudoElement(kPseudoIdAfter);

  Element* head = GetDocument().QuerySelector(AtomicString("head"));
  Element* style = GetDocument().QuerySelector(AtomicString("style"));
  Element* body = GetDocument().QuerySelector(AtomicString("body"));
  Element* foo = GetDocument().QuerySelector(AtomicString("#foo"));

  HeapVector<Member<Node>> preorder_traversal = {
      root, html,  marker, before,   head,          body,   style,
      foo,  after, vt,     vt_group, vt_image_pair, vt_old, vt_new};

  HeapVector<Member<Node>> forward_traversal;
  for (Node* cur = preorder_traversal.front(); cur;
       cur = NodeTraversal::NextIncludingPseudo(*cur)) {
    // Simplify the test by ignoring whitespace.
    if (cur->IsTextNode()) {
      continue;
    }
    forward_traversal.push_back(cur);
  }
  EXPECT_EQ(preorder_traversal, forward_traversal);

  HeapVector<Member<Node>> backward_traversal;
  for (Node* cur = preorder_traversal.back(); cur;
       cur = NodeTraversal::PreviousIncludingPseudo(*cur)) {
    if (cur->IsTextNode()) {
      continue;
    }
    backward_traversal.push_back(cur);
  }

  preorder_traversal.Reverse();
  EXPECT_EQ(preorder_traversal, backward_traversal);
}

// This test was added because of a crash in getAnimations. The crash would
// occur because getAnimations attempts to sort the animations into compositing
// order. The comparator used uses tree order in some situations which requires
// pseudo-elements to implement tree traversal methods. The crash occurred only
// on Android, probably due to differences in the std::sort implementation.
TEST_P(ViewTransitionTest, GetAnimationsCrashTest) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #a {
        view-transition-name: a;
      }
      #b {
        view-transition-name: b;
      }
      #c {
        view-transition-name: c;
      }
      #d {
        view-transition-name: d;
      }
      #e {
        view-transition-name: e;
      }
      #f {
        view-transition-name: f;
      }
    </style>
    <div id="a"></div>
    <div id="b"></div>
    <div id="c"></div>
    <div id="d"></div>
    <div id="e"></div>
    <div id="f"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();

  // This test passes if getAnimations() doesn't crash while trying to sort the
  // view-transitions animations.
  ASSERT_GT(GetDocument().getAnimations().size(), 0ul);
}

TEST_P(ViewTransitionTest, ScriptCallAfterNavigationTransition) {
  GetDocument().domWindow()->GetSecurityContext().SetSecurityOriginForTesting(
      SecurityOrigin::Create(KURL("http://test.com")));
  GetDocument()
      .domWindow()
      ->GetFrame()
      ->Loader()
      .SetIsNotOnInitialEmptyDocument();

  auto* current_item = MakeGarbageCollected<HistoryItem>();
  current_item->SetURL(KURL("http://test.com"));
  GetDocument().domWindow()->navigation()->UpdateCurrentEntryForTesting(
      *current_item);

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto page_swap_params = mojom::blink::PageSwapEventParams::New();
  page_swap_params->url = KURL("http://test.com");
  page_swap_params->navigation_type =
      mojom::blink::NavigationTypeForNavigationApi::kPush;
  ViewTransitionSupplement::SnapshotDocumentForNavigation(
      GetDocument(), blink::ViewTransitionToken(), std::move(page_swap_params),
      BindOnce([](const ViewTransitionState&) {}));

  ASSERT_TRUE(GetDocument().GetViewTransitions().GetTransition());

  bool callback_issued = false;

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {
        auto* callback_issued =
            static_cast<bool*>(info.Data().As<v8::External>()->Value(
                gin::kViewTransitionTestBoolTag));
        *callback_issued = true;
      };
  auto start_setup_callback =
      v8::Function::New(
          script_state->GetContext(), start_setup_lambda,
          v8::External::New(script_state->GetIsolate(), &callback_issued,
                            gin::kViewTransitionTestBoolTag))
          .ToLocalChecked();
  DOMViewTransition* script_transition =
      ViewTransitionSupplement::startViewTransition(
          script_state, GetDocument(),
          V8ViewTransitionCallback::Create(start_setup_callback),
          IGNORE_EXCEPTION_FOR_TESTING);

  EXPECT_TRUE(script_transition);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();

  EXPECT_TRUE(callback_issued);
}

TEST_P(ViewTransitionTest, NoEffectOnIframe) {
  SetHtmlInnerHTML(R"HTML(
    <iframe id=frame srcdoc="<html></html>"></iframe>
  )HTML");
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  auto& child_document =
      *To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild())
           ->GetDocument();
  ViewTransitionSupplement::startViewTransition(
      script_state, child_document,
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();
  auto* paint_properties =
      child_document.GetLayoutView()->FirstFragment().PaintProperties();
  EXPECT_TRUE(!paint_properties || !paint_properties->Effect());
}

TEST_P(ViewTransitionTest, SubframeSnapshotLayer) {
  SetHtmlInnerHTML(R"HTML(
    <iframe id=frame srcdoc="<html></html>"></iframe>
  )HTML");
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};

  // This callback sets the elements for the start phase of the transition.
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  auto& child_document =
      *To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild())
           ->GetDocument();
  ViewTransitionSupplement::startViewTransition(
      script_state, child_document,
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);
  auto* transition = ViewTransitionUtils::GetTransition(child_document);
  ASSERT_TRUE(transition);

  UpdateAllLifecyclePhasesForTest();
  auto layer = transition->GetScopeSnapshotLayer();
  ASSERT_TRUE(layer);
  EXPECT_TRUE(layer->is_live_content_layer());

  WillSnapshotCommitState();
  auto new_layer = transition->GetScopeSnapshotLayer();
  ASSERT_TRUE(new_layer);
  EXPECT_NE(layer, new_layer);
  EXPECT_FALSE(new_layer->is_live_content_layer());
}

// A transition must only react to commits of the widget that renders it, not
// to commits of other widgets (local roots) in the same page.
TEST_P(ViewTransitionTest, SubframeIgnoresCommitOfOtherWidget) {
  SetHtmlInnerHTML(R"HTML(
    <iframe id=local srcdoc="<html></html>"></iframe>
    <iframe id=remote srcdoc="<html></html>"></iframe>
  )HTML");
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  // Give the page a second local root, with its own widget, below a remote
  // frame.
  WebLocalFrameImpl* main_frame = web_view_helper_->LocalMainFrame();
  WebRemoteFrameImpl* remote_frame = frame_test_helpers::CreateRemote();
  frame_test_helpers::SwapRemoteFrame(main_frame->FirstChild()->NextSibling(),
                                      remote_frame);
  WebLocalFrameImpl* other_local_root =
      web_view_helper_->CreateLocalChild(*remote_frame);
  ASSERT_NE(other_local_root->FrameWidgetImpl(), main_frame->FrameWidgetImpl());

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  auto& child_document =
      *To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild())
           ->GetDocument();
  auto* dom_transition = ViewTransitionSupplement::startViewTransition(
      script_state, child_document, ASSERT_NO_EXCEPTION);
  auto* transition = ViewTransitionUtils::GetTransition(child_document);
  ASSERT_TRUE(transition);

  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetState(dom_transition), State::kCapturing);
  auto layer = transition->GetScopeSnapshotLayer();
  ASSERT_TRUE(layer);
  EXPECT_TRUE(layer->is_live_content_layer());

  // The other widget's commit doesn't carry the capture request, so the
  // transition keeps waiting and rendering isn't paused.
  WidgetBaseClient* other_widget = other_local_root->FrameWidgetImpl();
  other_widget->WillSnapshotCommitState();
  test::RunPendingTasks();
  EXPECT_EQ(GetState(dom_transition), State::kCapturing);
  EXPECT_EQ(transition->GetScopeSnapshotLayer(), layer);
  EXPECT_TRUE(layer->is_live_content_layer());

  // The commit of the widget that renders the transition pauses rendering.
  WillSnapshotCommitState();
  auto new_layer = transition->GetScopeSnapshotLayer();
  ASSERT_TRUE(new_layer);
  EXPECT_FALSE(new_layer->is_live_content_layer());
}

TEST_P(ViewTransitionTest, ReplaceBody) {
  auto* document = &GetDocument();
  document->documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body>initial</body>");
  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto lambda = [](const v8::FunctionCallbackInfo<v8::Value>& info) {
    auto* doc = static_cast<Document*>(info.Data().As<v8::External>()->Value(
        gin::kViewTransitionTestDocumentTag));
    doc->documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
      <body>
        <style>
          ::view-transition-group(*) { animation-duration: 0s; }
        </style>
        transitioned
      </body>
    )HTML");
  };
  auto* callback = V8ViewTransitionCallback::Create(
      v8::Function::New(script_state->GetContext(), lambda,
                        v8::External::New(script_state->GetIsolate(), document,
                                          gin::kViewTransitionTestDocumentTag))
          .ToLocalChecked());

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, *document, callback, IGNORE_EXCEPTION_FOR_TESTING);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kAnimating);

  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kPendingDone);
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kFinished);

  EXPECT_FALSE(
      document->IsUseCounted(WebFeature::kViewTransitionChangeRootElement));
}

TEST_P(ViewTransitionTest, ViewTransitionDelayLayerTreeViewDeletion) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kDelayLayerTreeViewDeletionOnLocalSwap);

  bool callback_ran = false;
  ViewTransition::ViewTransitionStateCallback callback = base::BindOnce(
      [](bool* callback_ran, const ViewTransitionState& state) {
        EXPECT_TRUE(state.IsDelayLayerTreeViewDeletionEnabled());
        *callback_ran = true;
      },
      &callback_ran);

  auto page_swap_params = mojom::blink::PageSwapEventParams::New();
  page_swap_params->url = KURL("http://test.com");
  page_swap_params->navigation_type =
      mojom::blink::NavigationTypeForNavigationApi::kPush;
  ViewTransitionSupplement::SnapshotDocumentForNavigation(
      GetDocument(), blink::ViewTransitionToken(), std::move(page_swap_params),
      std::move(callback));
  ASSERT_TRUE(GetDocument().GetViewTransitions().GetTransition());

  UpdateAllLifecyclePhasesAndFinishDirectives();
  EXPECT_TRUE(callback_ran);
}

TEST_P(ViewTransitionTest,
       ViewTransitionDelayLayerTreeViewDeletion_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kDelayLayerTreeViewDeletionOnLocalSwap);

  bool callback_ran = false;
  ViewTransition::ViewTransitionStateCallback callback = base::BindOnce(
      [](bool* callback_ran, const ViewTransitionState& state) {
        EXPECT_FALSE(state.IsDelayLayerTreeViewDeletionEnabled());
        *callback_ran = true;
      },
      &callback_ran);

  auto page_swap_params = mojom::blink::PageSwapEventParams::New();
  page_swap_params->url = KURL("http://test.com");
  page_swap_params->navigation_type =
      mojom::blink::NavigationTypeForNavigationApi::kPush;
  ViewTransitionSupplement::SnapshotDocumentForNavigation(
      GetDocument(), blink::ViewTransitionToken(), std::move(page_swap_params),
      std::move(callback));
  ASSERT_TRUE(GetDocument().GetViewTransitions().GetTransition());

  UpdateAllLifecyclePhasesAndFinishDirectives();
  EXPECT_TRUE(callback_ran);
}

// Capturing the outgoing document for a navigation snaps the browser controls
// to fully shown, since they're animated to shown during the navigation.
TEST_P(ViewTransitionTest, NavigationCaptureSnapsBrowserControls) {
  BrowserControls& browser_controls =
      GetDocument().GetPage()->GetBrowserControls();
  cc::BrowserControlsParams params;
  params.top_controls_height = 50;
  params.bottom_controls_height = 20;
  browser_controls.SetParams(params);
  ASSERT_NE(browser_controls.PermittedState(),
            cc::BrowserControlsState::kHidden);
  ASSERT_EQ(browser_controls.TopShownRatio(), 0);
  ASSERT_EQ(browser_controls.BottomShownRatio(), 0);

  EXPECT_TRUE(SnapshotDocumentForNavigation());
  EXPECT_EQ(browser_controls.TopShownRatio(), 1);
  EXPECT_EQ(browser_controls.BottomShownRatio(), 1);
}

// Without browser controls (e.g. on desktop), capturing the outgoing document
// for a navigation shouldn't change the shown ratio. It has no effect on the
// page, but it changes the browser controls metadata of the capture frame,
// which forces a new LocalSurfaceId for the capture frame.
TEST_P(ViewTransitionTest, NavigationCaptureDoesNotSnapZeroHeightControls) {
  BrowserControls& browser_controls =
      GetDocument().GetPage()->GetBrowserControls();
  ASSERT_EQ(browser_controls.TotalHeight(), 0);
  ASSERT_NE(browser_controls.PermittedState(),
            cc::BrowserControlsState::kHidden);
  ASSERT_EQ(browser_controls.TopShownRatio(), 0);
  ASSERT_EQ(browser_controls.BottomShownRatio(), 0);

  EXPECT_TRUE(SnapshotDocumentForNavigation());
  EXPECT_EQ(browser_controls.TopShownRatio(), 0);
  EXPECT_EQ(browser_controls.BottomShownRatio(), 0);
}

// The outgoing document of a cross-document navigation only captures its
// participants since the animation runs on the new document. So it shouldn't
// generate the pseudo-element tree, which costs extra style and layout passes
// in the capture frame.
TEST_P(ViewTransitionTest, NavigationCaptureDoesNotGeneratePseudoElementTree) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      html { view-transition-name: root; }
      div { width: 100px; height: 100px; contain: paint; background: green; }
      #first { view-transition-name: first; }
      #second { view-transition-name: second; }
    </style>
    <div id=first></div>
    <div id=second></div>
  )HTML");

  StartSnapshotDocumentForNavigation();
  ASSERT_TRUE(ViewTransitionUtils::GetTransition(GetDocument()));

  // Nothing else in the page changed, so the capture frame doesn't need any
  // layout.
  const unsigned layout_count = GetLocalFrameView()->LayoutCountForTesting();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetLocalFrameView()->LayoutCountForTesting(), layout_count);

  Element* root = GetDocument().documentElement();
  EXPECT_FALSE(root->GetPseudoElement(kPseudoIdViewTransition));
  EXPECT_FALSE(GetDocument().GetLayoutView()->GetViewTransitionRoot());

  // The participants are still captured.
  EXPECT_TRUE(ShouldCompositeForViewTransition(
      GetDocument().getElementById(AtomicString("first"))));
  EXPECT_TRUE(ShouldCompositeForViewTransition(
      GetDocument().getElementById(AtomicString("second"))));
  EXPECT_TRUE(ElementIsComposited("first"));
  EXPECT_TRUE(ElementIsComposited("second"));

  ViewTransitionTestUtils::ProcessPendingDirectives(GetDocument(),
                                                    LayerTreeHost());
  ASSERT_TRUE(navigation_snapshot_state_.has_value());
  EXPECT_TRUE(navigation_snapshot_state_->IsValid());
  EXPECT_FALSE(root->GetPseudoElement(kPseudoIdViewTransition));
}

// A participant that is too large to be captured fully is clipped. The clip
// depends on geometry that's only known after the participants are discovered,
// so it must be in place by the time the capture frame is painted.
TEST_P(ViewTransitionTest, NavigationCaptureClipsLargeParticipant) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      html { view-transition-name: root; }
      #large {
        width: 100px;
        height: 1000px;
        contain: paint;
        background: green;
        view-transition-name: large;
      }
    </style>
    <div id=large></div>
  )HTML");

  StartSnapshotDocumentForNavigation();
  UpdateAllLifecyclePhasesForTest();

  auto* transition = ViewTransitionUtils::GetTransition(GetDocument());
  ASSERT_TRUE(transition);
  const LayoutObject& large =
      *GetDocument().getElementById(AtomicString("large"))->GetLayoutObject();
  ASSERT_TRUE(transition->NeedsViewTransitionClipNode(large));
  EXPECT_EQ(&large.FirstFragment().LocalBorderBoxProperties().Clip(),
            transition->GetCaptureClip(large));

  ViewTransitionTestUtils::ProcessPendingDirectives(GetDocument(),
                                                    LayerTreeHost());
  ASSERT_TRUE(navigation_snapshot_state_.has_value());
  EXPECT_TRUE(navigation_snapshot_state_->IsValid());
}

TEST_P(ViewTransitionTest,
       ViewTransitionEndPiercesIsolationWhenPropertiesCleared) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #vt { width: 100px; height: 100px; view-transition-name: vt; }
      #iso { contain: paint; width: 100px; height: 100px; }
      #child { opacity: 0.5; width: 50px; height: 50px; }
    </style>
    <div id="vt"><div id="iso"><div id="child"></div></div></div>
  )HTML");

  const auto* child_effect = GetDocument()
                                 .getElementById(AtomicString("child"))
                                 ->GetLayoutObject()
                                 ->FirstFragment()
                                 .PaintProperties()
                                 ->Effect();
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(child_effect->SelfOrAncestorParticipatesInViewTransition());

  GetDocument()
      .getElementById(AtomicString("vt"))
      ->setAttribute(html_names::kStyleAttr,
                     AtomicString("view-transition-name: none"));
  transition->skipTransition();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(child_effect->SelfOrAncestorParticipatesInViewTransition());
}

TEST_P(ViewTransitionTest, ViewTransitionCaptureClipPreservedOnChildUpdate) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #large { width: 100px; height: 1000px; view-transition-name: large; }
      #child { width: 50px; height: 50px; overflow: clip; border-radius: 5px; }
    </style>
    <div id="large"><div id="child"></div></div>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  ViewTransitionSupplement::startViewTransition(script_state, GetDocument(),
                                                ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  const LayoutObject& large =
      *GetDocument().getElementById(AtomicString("large"))->GetLayoutObject();
  auto* child = GetDocument().getElementById(AtomicString("child"));
  const auto* capture_clip =
      ViewTransitionUtils::GetTransition(GetDocument())->GetCaptureClip(large);
  ASSERT_TRUE(capture_clip);

  // Dirty only #child's paint properties while #large stays clean.
  child->setAttribute(html_names::kStyleAttr,
                      AtomicString("border-radius: 10px"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(child->GetLayoutObject()
                ->FirstFragment()
                .PaintProperties()
                ->InnerBorderRadiusClip()
                ->Parent(),
            capture_clip);
}

// The root's snapshot ID is only known after the participants are discovered,
// so the capture frame must update the LayoutView's paint properties after
// that, even if the root is the only participant.
TEST_P(ViewTransitionTest, NavigationCaptureWithOnlyRootParticipant) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      html { view-transition-name: root; }
      div { width: 100px; height: 100px; background: green; }
    </style>
    <div></div>
  )HTML");

  StartSnapshotDocumentForNavigation();
  UpdateAllLifecyclePhasesForTest();

  const auto* properties =
      GetDocument().GetLayoutView()->FirstFragment().PaintProperties();
  ASSERT_TRUE(properties);
  ASSERT_TRUE(properties->ViewTransitionEffect());
  EXPECT_TRUE(properties->ViewTransitionEffect()
                  ->ViewTransitionElementResourceId()
                  .IsValid());

  ViewTransitionTestUtils::ProcessPendingDirectives(GetDocument(),
                                                    LayerTreeHost());
  ASSERT_TRUE(navigation_snapshot_state_.has_value());
  EXPECT_TRUE(navigation_snapshot_state_->IsValid());
}

// The kill switch restores generating the pseudo-element tree on the outgoing
// document.
TEST_P(ViewTransitionTest,
       NavigationCaptureGeneratesPseudoElementTreeIfSkipDisabled) {
  ScopedViewTransitionSkipPseudoTreeForNavigationCaptureForTest
      skip_pseudo_tree(false);
  SetHtmlInnerHTML(R"HTML(
    <style>
      html { view-transition-name: root; }
      div { width: 100px; height: 100px; contain: paint; background: green; }
      #first { view-transition-name: first; }
    </style>
    <div id=first></div>
  )HTML");

  StartSnapshotDocumentForNavigation();
  UpdateAllLifecyclePhasesForTest();

  Element* root = GetDocument().documentElement();
  EXPECT_TRUE(root->GetPseudoElement(kPseudoIdViewTransition));
  EXPECT_TRUE(GetDocument().GetLayoutView()->GetViewTransitionRoot());

  ViewTransitionTestUtils::ProcessPendingDirectives(GetDocument(),
                                                    LayerTreeHost());
  ASSERT_TRUE(navigation_snapshot_state_.has_value());
  EXPECT_TRUE(navigation_snapshot_state_->IsValid());
}

TEST_P(ViewTransitionTest, AutoResizeMismatchedSizes) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      html { view-transition-name: root; }
      body { height: 2000px; margin: 0; }
      #anchor { height: 100px; background: blue; }
      #anchor2 { height: 100px; background: green; }
    </style>
    <div id="anchor"></div>
    <div id="anchor2"></div>
  )HTML");

  GetDocument().scrollingElement()->setScrollTop(150);
  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto lambda = [](const v8::FunctionCallbackInfo<v8::Value>& info) {};
  auto* callback = V8ViewTransitionCallback::Create(
      v8::Function::New(script_state->GetContext(), lambda, {})
          .ToLocalChecked());

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), callback, ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  // Force GetViewportEnabled() to false to trigger the ClientWidth branch.
  GetDocument().GetSettings()->SetViewportEnabled(false);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Defer main frame updates to simulate the race!
  auto defer_update = web_view_helper_->LocalMainFrame()
                          ->FrameWidgetImpl()
                          ->DeferMainFrameUpdate();

  gfx::Size original_size = web_view_helper_->GetWebView()->Size();
  gfx::Size new_size =
      gfx::Size(original_size.width() + 100, original_size.height() + 100);

  // Call Resize directly on LocalFrameView to force the size change!
  GetDocument().View()->Resize(new_size);

  // Call ViewRect, which is possible from scroll anchoring.
  GetDocument().GetLayoutView()->ViewRect();

  UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();

  EXPECT_EQ(GetState(transition), State::kAborted);
}

TEST_P(ViewTransitionTest, RunPostPrePaintStepsOnAbortedTransitionCrash) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #scope {
        width: 100px;
        height: 100px;
        view-transition-name: my-scope;
      }
    </style>
    <div id="scope"></div>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto* scope_element = GetDocument().getElementById(AtomicString("scope"));
  auto* transition = ScopedViewTransition::startViewTransition(
      script_state, *scope_element, IGNORE_EXCEPTION_FOR_TESTING);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  EXPECT_EQ(GetState(transition), State::kDOMCallbackRunning);

  auto* vt = transition->GetViewTransitionForTest();

  // In practice, this happens when a transition is aborted mid-lifecycle due to
  // an asynchronous viewport resize (e.g. from a virtual keyboard on ChromeOS
  // or dynamic browser controls) triggering a skip.
  vt->SkipTransitionSoon(ViewTransition::PromiseResponse::kRejectAbort,
                         ViewTransitionSkipReason::kSnapshotRootChangedSize);
  vt->NotifyDOMCallbackFinished(true);

  EXPECT_EQ(GetState(transition), State::kAborted);
}

TEST_P(ViewTransitionTest, StyleBuilderKeyframesPrecision) {
  ViewTransitionStyleBuilder::ContainerProperties source_properties(
      PhysicalRect(LayoutUnit(), LayoutUnit(), LayoutUnit(100.1f),
                   LayoutUnit(200.1f)),
      gfx::Transform());

  ViewTransitionStyleBuilder builder;
  builder.AddAnimations(ViewTransitionStyleBuilder::AnimationType::kBoth, "tag",
                        source_properties, {}, gfx::Transform());
  String css = builder.Build();
  EXPECT_NE(css.find("width: 100.094px;"), kNotFound) << css;
  EXPECT_NE(css.find("height: 200.094px;"), kNotFound) << css;
}

// View transition content may contain cross-origin frames, so SVG reference
// filters must not apply to it. The ::view-transition-old/new() case is covered
// by external/wpt/css/css-view-transitions/iframe-cross-origin-svg-filter
// .tentative.sub.https.html. This tests the snapshot that the embedder paints
// for a subframe with a view transition, under a filter on the <iframe>.
TEST_P(ViewTransitionTest, SubframeSnapshotLayerWithoutSvgFilter) {
  SetHtmlInnerHTML(R"HTML(
    <svg width=0 height=0>
      <filter id=blur><feGaussianBlur stdDeviation=5></feGaussianBlur></filter>
    </svg>
    <iframe id=frame style="filter: url(#blur)" srcdoc="<html></html>">
    </iframe>
  )HTML");
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  auto& child_document =
      *To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild())
           ->GetDocument();
  ViewTransitionSupplement::startViewTransition(script_state, child_document,
                                                ASSERT_NO_EXCEPTION);
  auto* transition = ViewTransitionUtils::GetTransition(child_document);
  ASSERT_TRUE(transition);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(transition->GetScopeSnapshotLayer());

  Element* iframe = GetDocument().getElementById(AtomicString("frame"));
  EXPECT_EQ(ViewTransitionContentHasReferenceFilter(*iframe->GetLayoutObject()),
            false);
}

// Same as above, but for the snapshot of a scoped view transition, under a
// filter on an ancestor of the scope. This also checks that the removal is
// reported with its own use counter, rather than kPreventSvgFilterPaint.
TEST_P(ViewTransitionTest, ScopeSnapshotLayerWithoutSvgFilter) {
  SetHtmlInnerHTML(R"HTML(
    <svg width=0 height=0>
      <filter id=blur><feGaussianBlur stdDeviation=5></feGaussianBlur></filter>
    </svg>
    <div style="filter: url(#blur)">
      <div id=scope style="width: 100px; height: 100px; contain: strict;
                           position: relative; z-index: 0"></div>
    </div>
  )HTML");
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kViewTransitionPreventSvgFilterPaint));

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  Element* scope_element = GetDocument().getElementById(AtomicString("scope"));
  ScopedViewTransition::startViewTransition(script_state, *scope_element,
                                            ASSERT_NO_EXCEPTION);
  auto* transition = ViewTransitionUtils::GetTransition(*scope_element);
  ASSERT_TRUE(transition);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(transition->GetScopeSnapshotLayer());

  EXPECT_EQ(
      ViewTransitionContentHasReferenceFilter(
          *To<LayoutBoxModelObject>(scope_element->GetLayoutObject())->Layer()),
      false);
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kViewTransitionPreventSvgFilterPaint));
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kPreventSvgFilterPaint));
}

TEST_P(ViewTransitionTest, ScopeSnapshotLayerWithoutSvgFilter_FeatureDisabled) {
  ScopedViewTransitionPreventSvgFilterPaintForTest feature_disabled(false);
  SetHtmlInnerHTML(R"HTML(
    <svg width=0 height=0>
      <filter id=blur><feGaussianBlur stdDeviation=5></feGaussianBlur></filter>
    </svg>
    <div style="filter: url(#blur)">
      <div id=scope style="width: 100px; height: 100px; contain: strict;
                           position: relative; z-index: 0"></div>
    </div>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  Element* scope_element = GetDocument().getElementById(AtomicString("scope"));
  ScopedViewTransition::startViewTransition(script_state, *scope_element,
                                            ASSERT_NO_EXCEPTION);
  auto* transition = ViewTransitionUtils::GetTransition(*scope_element);
  ASSERT_TRUE(transition);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(transition->GetScopeSnapshotLayer());

  EXPECT_EQ(
      ViewTransitionContentHasReferenceFilter(
          *To<LayoutBoxModelObject>(scope_element->GetLayoutObject())->Layer()),
      true);
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kViewTransitionPreventSvgFilterPaint));
}

// Tests that when an ancestor ::view-transition-group() acquires or loses an
// SVG reference filter via late SVG resource resolution (in-place Filter node
// update without a style change), cached ::view-transition-old/new()
// subsequences are invalidated and re-parented above the reference filter.
TEST_P(ViewTransitionTest, PseudoContentWithoutLateResolvedSvgFilter) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      ::view-transition-group(root) {
        animation-duration: 300s;
        filter: url(#late) blur(1px);
      }
      ::view-transition-old(root),
      ::view-transition-new(root) {
        animation: unset;
      }
    </style>
    <svg id="svg" width="0" height="0"></svg>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  auto callback_lambda = [](const v8::FunctionCallbackInfo<v8::Value>&) {};
  auto callback =
      v8::Function::New(script_state->GetContext(), callback_lambda, {})
          .ToLocalChecked();
  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), V8ViewTransitionCallback::Create(callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesAndFinishDirectives();

  PseudoElement* vt = GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition);
  ASSERT_TRUE(vt);
  PseudoElement* group =
      vt->GetPseudoElement(kPseudoIdViewTransitionGroup, AtomicString("root"));
  ASSERT_TRUE(group);
  PseudoElement* image_pair = group->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("root"));
  ASSERT_TRUE(image_pair);
  PseudoElement* vt_old = image_pair->GetPseudoElement(
      kPseudoIdViewTransitionOld, AtomicString("root"));
  PseudoElement* vt_new = image_pair->GetPseudoElement(
      kPseudoIdViewTransitionNew, AtomicString("root"));
  ASSERT_TRUE(vt_old);
  ASSERT_TRUE(vt_new);

  // Initially #late does not exist, so only blur(1px) is on the Filter node.
  const auto* group_filter =
      group->GetLayoutObject()->FirstFragment().PaintProperties()->Filter();
  ASSERT_TRUE(group_filter);
  EXPECT_FALSE(group_filter->HasReferenceFilter());
  EXPECT_EQ(ViewTransitionContentHasReferenceFilter(*vt_old->GetLayoutObject()),
            false);
  EXPECT_EQ(ViewTransitionContentHasReferenceFilter(*vt_new->GetLayoutObject()),
            false);
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kViewTransitionPreventSvgFilterPaint));

  // Dynamically populate #late so the group's Filter node gains a reference
  // filter in place while vt_old/vt_new would otherwise reuse cached
  // subsequences.
  Element* svg = GetDocument().getElementById(AtomicString("svg"));
  svg->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <filter id="late"><feColorMatrix type="saturate" values="0"/></filter>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  group_filter =
      group->GetLayoutObject()->FirstFragment().PaintProperties()->Filter();
  ASSERT_TRUE(group_filter);
  EXPECT_TRUE(group_filter->HasReferenceFilter());
  EXPECT_EQ(ViewTransitionContentHasReferenceFilter(*vt_old->GetLayoutObject()),
            false);
  EXPECT_EQ(ViewTransitionContentHasReferenceFilter(*vt_new->GetLayoutObject()),
            false);
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kViewTransitionPreventSvgFilterPaint));

  // Removing #late drops the reference filter in place; vt_old should repaint
  // back under the group's remaining blur(1px) Filter node.
  svg->SetInnerHTMLWithoutTrustedTypes("");
  UpdateAllLifecyclePhasesForTest();

  group_filter =
      group->GetLayoutObject()->FirstFragment().PaintProperties()->Filter();
  ASSERT_TRUE(group_filter);
  EXPECT_FALSE(group_filter->HasReferenceFilter());
  bool under_group_filter = false;
  const PaintArtifact& artifact = GetLocalFrameView()->GetPaintArtifact();
  for (const PaintChunk& chunk : artifact.GetPaintChunks()) {
    for (const DisplayItem& item : artifact.GetDisplayItemList().ItemsInRange(
             chunk.begin_index, chunk.end_index)) {
      if (item.GetType() == DisplayItem::kForeignLayerViewTransitionContent &&
          item.ClientId() == vt_old->GetLayoutObject()->Id()) {
        for (const EffectPaintPropertyNode* e =
                 &chunk.properties.Effect().Unalias();
             e; e = e->UnaliasedParent()) {
          if (e == group_filter) {
            under_group_filter = true;
            break;
          }
        }
      }
    }
  }
  EXPECT_TRUE(under_group_filter);

  FinishTransition();
  UpdateAllLifecyclePhasesAndFinishDirectives();
}

// Tests that swapping an unresolvable url(#bogus) to a valid url(#valid) on
// ::view-transition-group() (where style-level HasReferenceFilter() is true
// both before and after) still invalidates and re-parents cached
// ::view-transition-old/new() subsequences.
TEST_P(ViewTransitionTest, PseudoContentWithoutSwappedSvgFilterUrl) {
  SetHtmlInnerHTML(R"HTML(
    <style id="vt-style">
      ::view-transition-group(root) {
        animation-duration: 300s;
        filter: url(#bogus) blur(1px);
      }
      ::view-transition-old(root),
      ::view-transition-new(root) {
        animation: unset;
      }
    </style>
    <div id="bogus"></div>
    <svg width="0" height="0">
      <filter id="valid"><feColorMatrix type="saturate" values="0"/></filter>
    </svg>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  auto callback_lambda = [](const v8::FunctionCallbackInfo<v8::Value>&) {};
  auto callback =
      v8::Function::New(script_state->GetContext(), callback_lambda, {})
          .ToLocalChecked();
  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), V8ViewTransitionCallback::Create(callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesAndFinishDirectives();

  PseudoElement* vt = GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition);
  ASSERT_TRUE(vt);
  PseudoElement* group =
      vt->GetPseudoElement(kPseudoIdViewTransitionGroup, AtomicString("root"));
  ASSERT_TRUE(group);
  PseudoElement* image_pair = group->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("root"));
  ASSERT_TRUE(image_pair);
  PseudoElement* vt_old = image_pair->GetPseudoElement(
      kPseudoIdViewTransitionOld, AtomicString("root"));
  PseudoElement* vt_new = image_pair->GetPseudoElement(
      kPseudoIdViewTransitionNew, AtomicString("root"));
  ASSERT_TRUE(vt_old);
  ASSERT_TRUE(vt_new);

  const auto* group_filter =
      group->GetLayoutObject()->FirstFragment().PaintProperties()->Filter();
  ASSERT_TRUE(group_filter);
  EXPECT_FALSE(group_filter->HasReferenceFilter());
  EXPECT_EQ(ViewTransitionContentHasReferenceFilter(*vt_old->GetLayoutObject()),
            false);
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kViewTransitionPreventSvgFilterPaint));

  // Swap url(#bogus) -> url(#valid) while keeping blur(1px).
  GetDocument().getElementById(AtomicString("vt-style"))->setTextContent(R"CSS(
        ::view-transition-group(root) {
          animation-duration: 300s;
          filter: url(#valid) blur(1px);
        }
        ::view-transition-old(root),
        ::view-transition-new(root) {
          animation: unset;
        }
      )CSS");
  UpdateAllLifecyclePhasesForTest();

  group_filter =
      group->GetLayoutObject()->FirstFragment().PaintProperties()->Filter();
  ASSERT_TRUE(group_filter);
  EXPECT_TRUE(group_filter->HasReferenceFilter());
  EXPECT_EQ(ViewTransitionContentHasReferenceFilter(*vt_old->GetLayoutObject()),
            false);
  EXPECT_EQ(ViewTransitionContentHasReferenceFilter(*vt_new->GetLayoutObject()),
            false);
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kViewTransitionPreventSvgFilterPaint));

  FinishTransition();
  UpdateAllLifecyclePhasesAndFinishDirectives();
}

TEST_P(ViewTransitionTest, ScopedViewTransitionRemoveChildDuringCallback) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #scope {
        width: 100px;
        height: 100px;
      }
      #child {
        width: 50px;
        height: 50px;
        view-transition-name: child-item;
      }
    </style>
    <div id="scope">
      <div id="child"></div>
    </div>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  Element* scope_element = GetDocument().getElementById(AtomicString("scope"));
  Element* child_element = GetDocument().getElementById(AtomicString("child"));

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  auto* transition = ScopedViewTransition::startViewTransition(
      script_state, *scope_element,
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);
  auto* vt = transition->GetViewTransitionForTest();

  // Run the capture frame and commit it (without finishing Viz capture rects
  // yet) so the DOM callback runs while waiting for capture rects.
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetState(transition), State::kCapturing);
  vt->WillSnapshotCommitState();
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kWaitingForCaptureRects);

  // Remove the named child and run a main-frame lifecycle update before capture
  // rects arrive from the compositor.
  child_element->remove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kWaitingForCaptureRects);

  // Now finish the capture directive and verify the transition animates.
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kAnimating);
}

TEST_P(ViewTransitionTest, ClearPseudoElementsWithNestedStyleUpdate) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #a { view-transition-name: a; }
      #b { view-transition-name: b; }
      #c { view-transition-name: c; }
      #d { view-transition-name: d; }
      html.hide-vt::view-transition { display: none; }
    </style>
    <input id="inp" list="dl">
    <datalist id="dl"><option id="opt" value="x" disabled></option></datalist>
    <div id="a"></div>
    <div id="b"></div>
    <div id="c"></div>
    <div id="d"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {};
  auto start_setup_callback =
      v8::Function::New(script_state->GetContext(), start_setup_lambda, {})
          .ToLocalChecked();

  ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();

  Element* html = GetDocument().documentElement();
  PseudoElement* vt = html->GetPseudoElement(kPseudoIdViewTransition);
  ASSERT_TRUE(vt);

  Element* inp = GetDocument().getElementById(AtomicString("inp"));
  Element* opt = GetDocument().getElementById(AtomicString("opt"));
  ASSERT_TRUE(inp);
  ASSERT_TRUE(opt);

  inp->Focus();

  for (const char* name : {"root", "a", "b", "c", "d"}) {
    PseudoElement* group =
        vt->GetPseudoElement(kPseudoIdViewTransitionGroup, AtomicString(name));
    ASSERT_TRUE(group);
    group->setAttribute(html_names::kIdAttr, AtomicString("dl"));
  }

  opt->removeAttribute(html_names::kDisabledAttr);
  html->classList().Add(AtomicString("hide-vt"));

  // Disposing a pseudo-element with id="dl" notifies IdTargetObserverRegistry,
  // which triggers a synchronous nested style and layout update from
  // TextFieldInputType::ListAttributeTargetChanged while ClearPseudoElements
  // is iterating over transition_containers_.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(html->GetPseudoElement(kPseudoIdViewTransition));
}

TEST_P(ViewTransitionTest, ContentVisibilityHiddenOnNewlyCreatedGroup) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #a { view-transition-name: a; }
      #b.transitioned { view-transition-name: b; }
      ::view-transition-group(*) { content-visibility: hidden; }
      html.unhide::view-transition-group(*) { content-visibility: visible; }
    </style>
    <div id="a"></div>
    <div id="b"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto start_setup_lambda =
      [](const v8::FunctionCallbackInfo<v8::Value>& info) {
        auto* document =
            static_cast<Document*>(info.Data().As<v8::External>()->Value(
                gin::kViewTransitionTestDocumentTag));
        document->getElementById(AtomicString("b"))
            ->classList()
            .Add(AtomicString("transitioned"));
      };
  auto start_setup_callback =
      v8::Function::New(
          script_state->GetContext(), start_setup_lambda,
          v8::External::New(script_state->GetIsolate(), &GetDocument(),
                            gin::kViewTransitionTestDocumentTag))
          .ToLocalChecked();

  ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(),
      V8ViewTransitionCallback::Create(start_setup_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();

  Element* html = GetDocument().documentElement();
  PseudoElement* vt = html->GetPseudoElement(kPseudoIdViewTransition);
  ASSERT_TRUE(vt);

  PseudoElement* group_b =
      vt->GetPseudoElement(kPseudoIdViewTransitionGroup, AtomicString("b"));
  ASSERT_TRUE(group_b);
  // While locked by content-visibility: hidden, child transition pseudos should
  // not be created.
  EXPECT_FALSE(group_b->GetPseudoElement(kPseudoIdViewTransitionImagePair,
                                         AtomicString("b")));

  // Unlocking content-visibility should create and attach the child transition
  // pseudo-elements.
  html->classList().Add(AtomicString("unhide"));
  UpdateAllLifecyclePhasesForTest();

  PseudoElement* image_pair_b = group_b->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("b"));
  ASSERT_TRUE(image_pair_b);
  EXPECT_TRUE(image_pair_b->GetLayoutObject());
  PseudoElement* new_b = image_pair_b->GetPseudoElement(
      kPseudoIdViewTransitionNew, AtomicString("b"));
  ASSERT_TRUE(new_b);
  EXPECT_TRUE(new_b->GetLayoutObject());
}

// When a transition is skipped during the rendering lifecycle, other captured
// transitions waiting on it must not run their update callbacks from inside
// the lifecycle, since script could then dirty the DOM after style and layout
// are clean.
TEST_P(ViewTransitionTest,
       UpdateCallbackDoesNotRunDuringLifecycleWhenOtherTransitionSkipped) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .scope { width: 100px; height: 50px; contain: layout; }
      .scope div { width: 10px; height: 10px; }
    </style>
    <div id="a" class="scope">
      <div style="view-transition-name: a1"></div>
    </div>
    <div id="b" class="scope">
      <div style="view-transition-name: b1"></div>
    </div>
  )HTML");

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  struct CallbackData {
    bool ran = false;
    bool ran_during_lifecycle = false;
  };
  CallbackData data;

  auto record_lambda = [](const v8::FunctionCallbackInfo<v8::Value>& info) {
    auto* data = static_cast<CallbackData*>(
        info.Data().As<v8::External>()->Value(gin::kViewTransitionTestDataTag));
    data->ran = true;
    data->ran_during_lifecycle = ScriptForbiddenScope::WillBeScriptForbidden();
  };
  auto record_callback =
      v8::Function::New(script_state->GetContext(), record_lambda,
                        v8::External::New(script_state->GetIsolate(), &data,
                                          gin::kViewTransitionTestDataTag))
          .ToLocalChecked();
  auto noop_callback =
      v8::Function::New(script_state->GetContext(),
                        [](const v8::FunctionCallbackInfo<v8::Value>&) {})
          .ToLocalChecked();

  Element* a = GetDocument().getElementById(AtomicString("a"));
  Element* b = GetDocument().getElementById(AtomicString("b"));

  auto* transition_b = ScopedViewTransition::startViewTransition(
      script_state, *b, V8ViewTransitionCallback::Create(record_callback),
      ASSERT_NO_EXCEPTION);
  auto* transition_a = ScopedViewTransition::startViewTransition(
      script_state, *a, V8ViewTransitionCallback::Create(noop_callback),
      ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetState(transition_a), State::kCapturing);
  ASSERT_EQ(GetState(transition_b), State::kCapturing);

  // Commit only `b`'s capture. `b` is now ready to run its callback, but waits
  // for `a`, which is still capturing.
  transition_b->GetViewTransitionForTest()->WillSnapshotCommitState();
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition_b), State::kCapturing);
  EXPECT_FALSE(data.ran);

  // Make `a` skip during the next lifecycle update, since its scope no longer
  // has a layout box.
  a->SetInlineStyleProperty(CSSPropertyID::kDisplay, "none");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition_a), State::kAborted);

  test::RunPendingTasks();
  EXPECT_TRUE(data.ran);
  EXPECT_FALSE(data.ran_during_lifecycle);
}

// #scope gets a scoped transition whose ::view-transition-image-pair(part)
// paints a background. The image-pair's opacity gives it an effect node, which
// carries drawable canvas subtree state. Old/new are hidden, as foreign layers
// are not allowed in drawable canvas subtrees.
constexpr char kScopedTransitionStyle[] = R"HTML(
  <style>
    @keyframes hold { from { opacity: 1; } to { opacity: 1; } }
    #scope, #part { width: 100px; height: 100px; }
    #scope { contain: strict; view-transition-name: none; }
    #part { view-transition-name: part; }
    #scope::view-transition-group(part) { animation: hold 300s; }
    #scope::view-transition-image-pair(part) {
      background: blue;
      opacity: 0.99;
    }
    #scope::view-transition-old(*), #scope::view-transition-new(*) {
      display: none;
    }
  </style>
)HTML";

// The ::view-transition subtree of a display-locked scope must not be painted.
TEST_P(ViewTransitionTest,
       ContentVisibilityHiddenOnScopeSuppressesPseudoPaint) {
  SetHtmlInnerHTML(String(kScopedTransitionStyle) +
                   R"HTML(<div id="scope"><div id="part"></div></div>)HTML");
  Element* scope = GetDocument().getElementById(AtomicString("scope"));
  auto* transition = StartScopedTransitionRemovingPart(*scope);
  Element* pair = scope->GetStyledPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("part"));
  ASSERT_TRUE(pair);
  EXPECT_TRUE(PaintedBackground(*pair));

  scope->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  EXPECT_FALSE(PaintedBackground(*pair));

  scope->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(PaintedBackground(*pair));
}

// Same as above, for a scope that stops being drawable while locked, leaving
// stale drawable canvas subtree state on the pseudo subtree.
TEST_P(ViewTransitionTest, ScopedViewTransitionDisplayLockedInDrawableCanvas) {
  SetHtmlInnerHTML(String(kScopedTransitionStyle) + R"HTML(
    <canvas content="drawable">
      <div id="wrap"><div id="scope"><div id="part"></div></div></div>
    </canvas>
  )HTML");
  Element* wrap = GetDocument().getElementById(AtomicString("wrap"));
  Element* scope = GetDocument().getElementById(AtomicString("scope"));
  // Start the transition before #wrap is drawable.
  auto* transition = StartScopedTransitionRemovingPart(*scope);
  Element* pair = scope->GetStyledPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("part"));
  ASSERT_TRUE(pair);

  wrap->setAttribute(html_names::kDrawableAttr, g_empty_atom);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(PaintedBackground(*pair));

  scope->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  wrap->removeAttribute(html_names::kDrawableAttr);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  EXPECT_FALSE(PaintedBackground(*pair));
}

TEST_P(ViewTransitionTest, ViewTransitionShadowRootsDisabledIgnoresOption) {
  ScopedViewTransitionShadowRootsForTest disabled_flag(false);
  SetHtmlInnerHTML(R"HTML(
    <style>
      #host {
        width: 100px;
        height: 100px;
        contain: layout;
      }
    </style>
    <div id="host"></div>
    <div id="status"></div>
  )HTML");

  Element* host = GetDocument().getElementById(AtomicString("host"));
  ASSERT_TRUE(host);
  ShadowRoot& sr = host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  sr.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #item {
        width: 50px;
        height: 50px;
        view-transition-name: shadow-item;
      }
    </style>
    <div id="item"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  // When ViewTransitionShadowRoots is disabled, bindings must not read the
  // shadowRoots property on either Document or Element startViewTransition().
  web_view_helper_->LocalMainFrame()->ExecuteScript(WebScriptSource(R"JS(
    (() => {
      const host = document.getElementById('host');
      const throwingOptions = {
        get shadowRoots() {
          throw new Error('shadowRoots should not be read when disabled');
        }
      };
      const docVt = document.startViewTransition(throwingOptions);
      docVt.skipTransition();
      const elVt = host.startViewTransition(throwingOptions);
      elVt.skipTransition();
      document.getElementById('status').textContent = 'ok';
    })();
  )JS"));
  test::RunPendingTasks();
  EXPECT_EQ(GetDocument().getElementById(AtomicString("status"))->textContent(),
            "ok");

  // Even if ViewTransitionOptions has shadowRoots populated directly, C++ entry
  // points must ignore it when the feature flag is disabled.
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  auto noop_callback =
      v8::Function::New(script_state->GetContext(),
                        [](const v8::FunctionCallbackInfo<v8::Value>&) {})
          .ToLocalChecked();
  auto* options = ViewTransitionOptions::Create();
  options->setUpdate(V8ViewTransitionCallback::Create(noop_callback));
  options->setShadowRoots({&sr});

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), options, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesAndFinishDirectives();

  PseudoElement* vt_pseudo = GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition);
  ASSERT_TRUE(vt_pseudo);
  EXPECT_FALSE(vt_pseudo->GetPseudoElement(kPseudoIdViewTransitionGroup,
                                           AtomicString("shadow-item")));

  FinishTransition();
  UpdateAllLifecyclePhasesAndFinishDirectives();
}

TEST_P(ViewTransitionTest,
       ViewTransitionShadowRootsDetachedDuringTransitionGC) {
  ScopedViewTransitionShadowRootsForTest enabled_flag(true);
  SetHtmlInnerHTML(R"HTML(
    <style>
      :root { view-transition-name: none; }
      ::view-transition-group(*) { animation-duration: 0s; }
    </style>
    <div id="host" style="width: 100px; height: 100px;"></div>
  )HTML");

  WeakPersistent<ShadowRoot> weak_detached_sr;
  Persistent<DOMViewTransition> transition;
  {
    Element* host = GetDocument().getElementById(AtomicString("host"));
    ASSERT_TRUE(host);
    ShadowRoot& sr = host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
    sr.SetInnerHTMLWithoutTrustedTypes(R"HTML(
      <style>
        #item {
          width: 50px;
          height: 50px;
          background: green;
          view-transition-name: shadow-item;
        }
      </style>
      <div id="item"></div>
    )HTML");

    // Also include an unreferenced detached ShadowRoot in shadowRoots so we can
    // deterministically verify Oilpan retention while active and collection
    // once the transition finishes.
    Element* detached_host =
        GetDocument().CreateRawElement(html_names::kDivTag);
    ShadowRoot& detached_sr =
        detached_host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
    weak_detached_sr = &detached_sr;

    UpdateAllLifecyclePhasesForTest();

    ScriptState* script_state = GetScriptState();
    ScriptState::Scope scope(script_state);
    auto remove_host_lambda =
        [](const v8::FunctionCallbackInfo<v8::Value>& info) {
          auto* doc =
              static_cast<Document*>(info.Data().As<v8::External>()->Value(
                  gin::kViewTransitionTestDocumentTag));
          if (Element* h = doc->getElementById(AtomicString("host"))) {
            h->remove();
          }
        };
    auto remove_host_callback =
        v8::Function::New(
            script_state->GetContext(), remove_host_lambda,
            v8::External::New(script_state->GetIsolate(), &GetDocument(),
                              gin::kViewTransitionTestDocumentTag))
            .ToLocalChecked();

    auto* options = ViewTransitionOptions::Create();
    options->setUpdate(V8ViewTransitionCallback::Create(remove_host_callback));
    options->setShadowRoots({&sr, &detached_sr});

    transition = ViewTransitionSupplement::startViewTransition(
        script_state, GetDocument(), options, ASSERT_NO_EXCEPTION);
  }

  // Capture #item in `sr`, commit the capture so the update callback detaches
  // #host while waiting for capture rects, and run Oilpan GC.
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetState(transition), State::kCapturing);
  transition->GetViewTransitionForTest()->WillSnapshotCommitState();
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kWaitingForCaptureRects);
  EXPECT_FALSE(GetDocument().getElementById(AtomicString("host")));

  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_TRUE(weak_detached_sr);

  // Finish capture directives to enter animating state and verify exit group
  // was created for shadow-item.
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesForTest();

  {
    PseudoElement* vt_pseudo =
        GetDocument().documentElement()->GetPseudoElement(
            kPseudoIdViewTransition);
    ASSERT_TRUE(vt_pseudo);
    EXPECT_TRUE(vt_pseudo->GetPseudoElement(kPseudoIdViewTransitionGroup,
                                            AtomicString("shadow-item")));
  }

  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_TRUE(weak_detached_sr);

  // Advance frames to let the 0s exit animation complete cleanly.
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kPendingDone);
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kFinished);

  transition = nullptr;
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_detached_sr);
}

TEST_P(ViewTransitionTest,
       EarlyCallbackSkipAfterUpdateCallbackDonePreservesPromiseOrder) {
  SetHtmlInnerHTML(R"HTML(
    <div id="result"></div>
    <div id="log"></div>
  )HTML");

  web_view_helper_->LocalMainFrame()->ExecuteScript(WebScriptSource(R"JS(
    (() => {
      const order = [];
      const record = (entry) => {
        order.push(entry);
        document.getElementById('log').textContent = order.join(',');
      };
      const transition = document.startViewTransition(() => {});
      transition.updateCallbackDone.then(() => record('updateCallbackDone'));
      transition.ready
        .then(() => record('ready'))
        .catch(() => record('readyCatch'));
      transition.finished.then(() => record('finished'));

      (async () => {
        await transition.updateCallbackDone;
        transition.skipTransition();
        await transition.finished;
        document.getElementById('result').textContent = order.join(',');
      })();
    })();
  )JS"));

  auto* vt = ViewTransitionUtils::GetTransition(GetDocument());
  ASSERT_TRUE(vt);
  auto* transition = vt->GetScriptDelegate();
  ASSERT_TRUE(transition);

  // Run capture frame and commit it without delivering capture rects yet.
  // The early DOM callback runs and finishes, leaving the transition in
  // kWaitingForCaptureRects.
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetState(transition), State::kCapturing);
  vt->WillSnapshotCommitState();
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kWaitingForCaptureRects);

  // updateCallbackDone must not resolve before capture rects arrive and the
  // transition is ready to activate.
  ScriptState* script_state = GetScriptState();
  {
    ScriptState::Scope scope(script_state);
    script_state->GetContext()->GetMicrotaskQueue()->PerformCheckpoint(
        script_state->GetIsolate());
  }
  EXPECT_EQ(GetDocument().getElementById(AtomicString("log"))->textContent(),
            "");
  EXPECT_EQ(GetDocument().getElementById(AtomicString("result"))->textContent(),
            "");
  EXPECT_EQ(GetState(transition), State::kWaitingForCaptureRects);

  // Delivering capture rects activates the transition, resolving both
  // updateCallbackDone and ready so that skipTransition() after awaiting
  // updateCallbackDone does not reject ready.
  UpdateAllLifecyclePhasesAndFinishDirectives();
  {
    ScriptState::Scope scope(script_state);
    script_state->GetContext()->GetMicrotaskQueue()->PerformCheckpoint(
        script_state->GetIsolate());
  }
  test::RunPendingTasks();
  EXPECT_EQ(GetDocument().getElementById(AtomicString("result"))->textContent(),
            "updateCallbackDone,ready,finished");
}

TEST_P(ViewTransitionTest,
       EarlyCallbackSkipWhileWaitingForCaptureRectsSettlesAllPromises) {
  SetHtmlInnerHTML(R"HTML(
    <div id="log"></div>
  )HTML");

  web_view_helper_->LocalMainFrame()->ExecuteScript(WebScriptSource(R"JS(
    (() => {
      const order = [];
      const record = (entry) => {
        order.push(entry);
        document.getElementById('log').textContent = order.join(',');
      };
      const transition = document.startViewTransition(() => {});
      transition.updateCallbackDone.then(() => record('updateCallbackDone'));
      transition.ready.then(
          () => record('ready'),
          (e) => record('readyRejected:' + e.name));
      transition.finished.then(() => record('finished'));
    })();
  )JS"));

  auto* vt = ViewTransitionUtils::GetTransition(GetDocument());
  ASSERT_TRUE(vt);
  auto* transition = vt->GetScriptDelegate();
  ASSERT_TRUE(transition);

  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetState(transition), State::kCapturing);
  vt->WillSnapshotCommitState();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kWaitingForCaptureRects);

  ScriptState* script_state = GetScriptState();
  {
    ScriptState::Scope scope(script_state);
    script_state->GetContext()->GetMicrotaskQueue()->PerformCheckpoint(
        script_state->GetIsolate());
  }
  EXPECT_EQ(GetDocument().getElementById(AtomicString("log"))->textContent(),
            "");

  // Skipping while waiting for capture rects must reject ready and still
  // resolve updateCallbackDone and finished.
  transition->skipTransition();
  {
    ScriptState::Scope scope(script_state);
    script_state->GetContext()->GetMicrotaskQueue()->PerformCheckpoint(
        script_state->GetIsolate());
  }
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kAborted);
  EXPECT_EQ(GetDocument().getElementById(AtomicString("log"))->textContent(),
            "readyRejected:AbortError,updateCallbackDone,finished");
}

TEST_P(ViewTransitionTest, EarlyCallbackActivationFailurePromiseOrder) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .box { width: 50px; height: 50px; }
    </style>
    <div id="a" class="box"></div>
    <div id="b" class="box"></div>
    <div id="log"></div>
  )HTML");

  web_view_helper_->LocalMainFrame()->ExecuteScript(WebScriptSource(R"JS(
    (() => {
      const order = [];
      const record = (entry) => {
        order.push(entry);
        document.getElementById('log').textContent = order.join(',');
      };
      const transition = document.startViewTransition(() => {
        document.getElementById('a').style.viewTransitionName = 'dup';
        document.getElementById('b').style.viewTransitionName = 'dup';
      });
      transition.updateCallbackDone.then(() => record('updateCallbackDone'));
      transition.ready.then(
          () => record('ready'),
          (e) => record('readyRejected:' + e.name));
      transition.finished.then(() => record('finished'));
    })();
  )JS"));

  auto* vt = ViewTransitionUtils::GetTransition(GetDocument());
  ASSERT_TRUE(vt);
  auto* transition = vt->GetScriptDelegate();
  ASSERT_TRUE(transition);

  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetState(transition), State::kCapturing);
  vt->WillSnapshotCommitState();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kWaitingForCaptureRects);

  ScriptState* script_state = GetScriptState();
  {
    ScriptState::Scope scope(script_state);
    script_state->GetContext()->GetMicrotaskQueue()->PerformCheckpoint(
        script_state->GetIsolate());
  }
  EXPECT_EQ(GetDocument().getElementById(AtomicString("log"))->textContent(),
            "");

  // Delivering capture rects attempts activation, which fails due to duplicate
  // names in the new DOM. updateCallbackDone must resolve before ready rejects
  // and finished resolves.
  UpdateAllLifecyclePhasesAndFinishDirectives();
  {
    ScriptState::Scope scope(script_state);
    script_state->GetContext()->GetMicrotaskQueue()->PerformCheckpoint(
        script_state->GetIsolate());
  }
  test::RunPendingTasks();
  EXPECT_EQ(GetState(transition), State::kAborted);
  EXPECT_EQ(GetDocument().getElementById(AtomicString("log"))->textContent(),
            "updateCallbackDone,readyRejected:InvalidStateError,finished");
}

TEST_P(ViewTransitionTest, SubframeNoOverflowClassicScrollbars) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetHtmlInnerHTML(R"HTML(
    <iframe id="frame" style="width: 200px; height: 200px" srcdoc="
      <!DOCTYPE html>
      <style>
        body { overflow: scroll; }
        ::view-transition-group(*) { animation-duration: 300s; }
      </style>
      <p>hello</p>
    "></iframe>
  )HTML");
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  auto& child_document =
      *To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild())
           ->GetDocument();
  auto* child_layout_view = child_document.GetLayoutView();
  ASSERT_TRUE(child_layout_view);
  auto* scrollable_area = child_layout_view->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);
  ASSERT_TRUE(scrollable_area->VerticalScrollbar());
  ASSERT_TRUE(scrollable_area->HorizontalScrollbar());
  ASSERT_FALSE(scrollable_area->VerticalScrollbar()->IsOverlayScrollbar());
  ASSERT_FALSE(scrollable_area->HorizontalScrollbar()->IsOverlayScrollbar());
  ASSERT_FALSE(scrollable_area->ScrollsOverflow());

  auto* child_properties = child_layout_view->FirstFragment().PaintProperties();
  ASSERT_TRUE(child_properties);
  EXPECT_FALSE(child_properties->Scroll());
  EXPECT_FALSE(child_properties->ScrollTranslation());
  EXPECT_FALSE(child_properties->VerticalScrollbarEffect());
  EXPECT_FALSE(child_properties->HorizontalScrollbarEffect());
  EXPECT_FALSE(child_properties->ScrollCornerEffect());

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, child_document, ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(transition);

  // Capture phase: scrollbar and scroll-corner effects should be created under
  // ViewTransitionScopeRootEffect even without a Scroll/ScrollTranslation node.
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetState(transition), State::kCapturing);
  ASSERT_TRUE(child_properties->ViewTransitionScopeRootEffect());
  ASSERT_TRUE(child_properties->ViewTransitionEffect());
  EXPECT_FALSE(child_properties->Scroll());
  EXPECT_FALSE(child_properties->ScrollTranslation());
  ASSERT_TRUE(child_properties->VerticalScrollbarEffect());
  ASSERT_TRUE(child_properties->HorizontalScrollbarEffect());
  ASSERT_TRUE(child_properties->ScrollCornerEffect());
  EXPECT_EQ(child_properties->VerticalScrollbarEffect()->Parent(),
            child_properties->ViewTransitionScopeRootEffect());
  EXPECT_EQ(child_properties->HorizontalScrollbarEffect()->Parent(),
            child_properties->ViewTransitionScopeRootEffect());
  EXPECT_EQ(child_properties->ScrollCornerEffect()->Parent(),
            child_properties->ViewTransitionScopeRootEffect());

  // Animating phase: should not split ViewTransitionEffect or crash in
  // PropertyTreeManager.
  ViewTransitionTestUtils::ProcessPendingDirectives(child_document,
                                                    LayerTreeHost());
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(child_properties->VerticalScrollbarEffect());
  ASSERT_TRUE(child_properties->HorizontalScrollbarEffect());
  ASSERT_TRUE(child_properties->ScrollCornerEffect());
  EXPECT_EQ(child_properties->VerticalScrollbarEffect()->Parent(),
            child_properties->ViewTransitionScopeRootEffect());
  EXPECT_EQ(child_properties->HorizontalScrollbarEffect()->Parent(),
            child_properties->ViewTransitionScopeRootEffect());
  EXPECT_EQ(child_properties->ScrollCornerEffect()->Parent(),
            child_properties->ViewTransitionScopeRootEffect());

  // Skipping the transition should clear the scrollbar and scroll-corner
  // effects.
  transition->skipTransition();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(child_properties->ViewTransitionScopeRootEffect());
  EXPECT_FALSE(child_properties->ViewTransitionEffect());
  EXPECT_FALSE(child_properties->VerticalScrollbarEffect());
  EXPECT_FALSE(child_properties->HorizontalScrollbarEffect());
  EXPECT_FALSE(child_properties->ScrollCornerEffect());
}

TEST_P(ViewTransitionTest, SubframeAndMainFrameTransitionWithScrollbar) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();

  SetHtmlInnerHTML(R"HTML(
    <style>
      ::view-transition-group(*) { animation-duration: 300s; }
    </style>
    <iframe id="frame" style="width: 200px; height: 200px" srcdoc="
      <!DOCTYPE html>
      <style>
        body { overflow: scroll; }
        ::view-transition-group(*) { animation-duration: 300s; }
        div { width: 500px; height: 500px; }
      </style>
      <div></div>
    "></iframe>
    <p>content after iframe</p>
  )HTML");
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  auto& child_document =
      *To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild())
           ->GetDocument();
  auto* child_layout_view = child_document.GetLayoutView();
  ASSERT_TRUE(child_layout_view);

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);

  auto* main_transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(main_transition);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(main_transition), State::kAnimating);

  auto* child_transition = ViewTransitionSupplement::startViewTransition(
      script_state, child_document, ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(child_transition);
  UpdateAllLifecyclePhasesForTest();
  ViewTransitionTestUtils::ProcessPendingDirectives(child_document,
                                                    LayerTreeHost());
  test::RunPendingTasks();
  ASSERT_EQ(GetState(child_transition), State::kAnimating);

  // Painting both transitions simultaneously must not split the main frame's
  // ViewTransitionEffect.
  UpdateAllLifecyclePhasesForTest();

  auto* main_properties =
      GetDocument().GetLayoutView()->FirstFragment().PaintProperties();
  auto* child_properties = child_layout_view->FirstFragment().PaintProperties();
  ASSERT_TRUE(main_properties && main_properties->ViewTransitionEffect());
  ASSERT_TRUE(child_properties &&
              child_properties->ViewTransitionScopeRootEffect());
  ASSERT_TRUE(child_properties->VerticalScrollbarEffect());
  ASSERT_TRUE(child_properties->HorizontalScrollbarEffect());
  ASSERT_TRUE(child_properties->ScrollCornerEffect());
  EXPECT_EQ(child_properties->VerticalScrollbarEffect()->Parent(),
            child_properties->ViewTransitionScopeRootEffect());
  EXPECT_EQ(child_properties->HorizontalScrollbarEffect()->Parent(),
            child_properties->ViewTransitionScopeRootEffect());
  EXPECT_EQ(child_properties->ScrollCornerEffect()->Parent(),
            child_properties->ViewTransitionScopeRootEffect());
  EXPECT_EQ(child_properties->ViewTransitionScopeRootEffect()->Parent(),
            main_properties->ViewTransitionEffect());

  child_transition->skipTransition();
  main_transition->skipTransition();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
}

TEST_P(ViewTransitionTest, ReplaceDocumentElementAndSkipClearsPseudo) {
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);

  // Removing old <html> destroys its ::view-transition; style recalc creates a
  // new one on the replacement <html> while the transition is still active.
  Element* old_root = GetDocument().documentElement();
  Element* new_root = GetDocument().CreateRawElement(html_names::kHTMLTag);
  GetDocument().replaceChild(new_root, old_root, ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(old_root->GetPseudoElement(kPseudoIdViewTransition));
  ASSERT_TRUE(new_root->GetPseudoElement(kPseudoIdViewTransition));

  // Skipping must invalidate the live <html>, not the detached original one.
  transition->skipTransition();
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(new_root->GetPseudoElement(kPseudoIdViewTransition));
}

TEST_P(ViewTransitionTest, ReplaceDocumentElementAbortsAndClearsPseudo) {
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);

  // By default :root participates, so replacing <html> detaches it. The next
  // full frame auto-aborts and clears ::view-transition from the new <html>.
  Element* new_root = GetDocument().CreateRawElement(html_names::kHTMLTag);
  GetDocument().replaceChild(new_root, GetDocument().documentElement(),
                             ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kAborted);
  EXPECT_FALSE(new_root->GetPseudoElement(kPseudoIdViewTransition));
}

TEST_P(ViewTransitionTest, AutofillPreviewSkippedDuringDiscovery) {
  ScopedInputMultipleFieldsUIForTest multiple_fields(true);
  SetHtmlInnerHTML(R"HTML(
    <style>
      #month {
        view-transition-name: field;
      }
      #month::-webkit-datetime-edit-month-field {
        view-transition-name: month;
      }
    </style>
    <input id="month" type="month">
  )HTML");

  // Preview a value before discovery runs.
  auto* input =
      To<HTMLInputElement>(GetDocument().getElementById(AtomicString("month")));
  input->SetSuggestedValue("2028-05");
  ASSERT_TRUE(input->IsPreviewed());

  // Start the transition.
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  DOMViewTransition* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesAndFinishDirectives();

  // Keep the host control, but skip its previewed shadow field.
  PseudoElement* vt_pseudo = GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition);
  ASSERT_TRUE(vt_pseudo);

  EXPECT_TRUE(vt_pseudo->GetPseudoElement(kPseudoIdViewTransitionGroup,
                                          AtomicString("field")));
  EXPECT_FALSE(vt_pseudo->GetPseudoElement(kPseudoIdViewTransitionGroup,
                                           AtomicString("month")));
}

TEST_P(ViewTransitionTest, AutofillPreviewAbortsActiveTransition) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #password::placeholder {
        view-transition-name: placeholder;
      }
    </style>
    <input id="password" type="password" placeholder="Password">
  )HTML");

  // Start a transition capturing the placeholder.
  ScriptState* script_state = GetScriptState();
  ScriptState::Scope scope(script_state);
  DOMViewTransition* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  UpdateAllLifecyclePhasesAndFinishDirectives();

  PseudoElement* vt_pseudo = GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition);
  ASSERT_TRUE(vt_pseudo);
  ASSERT_TRUE(vt_pseudo->GetPseudoElement(kPseudoIdViewTransitionGroup,
                                          AtomicString("placeholder")));

  // Password autofill holds a suggested value while marked `kAutofilled`.
  auto* input = To<HTMLInputElement>(
      GetDocument().getElementById(AtomicString("password")));
  input->SetSuggestedValue("suggested");
  input->SetAutofillState(WebAutofillState::kAutofilled);
  ASSERT_FALSE(input->IsPreviewed());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kAborted);
}

// Regression test for crbug.com/591883275.
TEST_P(ViewTransitionTest,
       ScopedViewTransitionUnlocksAncestorLocksOnMoveBefore) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #scope { contain: layout; width: 200px; height: 200px; overflow: auto; }
      .spacer { height: 5000px; }
      #inner_lock, #outer_lock { content-visibility: auto; }
      #part { view-transition-name: part; width: 10px; height: 10px; }
    </style>
    <div id="scope">
      <div id="part"></div>
      <div class="spacer"></div>
      <div id="inner_lock">inner</div>
    </div>
    <div class="spacer"></div>
    <div id="outer_lock">outer</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  Element* scope = GetDocument().getElementById(AtomicString("scope"));
  Element* part = GetDocument().getElementById(AtomicString("part"));
  Element* inner_lock =
      GetDocument().getElementById(AtomicString("inner_lock"));
  Element* outer_lock =
      GetDocument().getElementById(AtomicString("outer_lock"));
  ASSERT_TRUE(scope && part && inner_lock && outer_lock);
  ASSERT_TRUE(inner_lock->GetDisplayLockContext());
  ASSERT_TRUE(outer_lock->GetDisplayLockContext());
  ASSERT_TRUE(inner_lock->GetDisplayLockContext()->IsLocked());
  ASSERT_TRUE(outer_lock->GetDisplayLockContext()->IsLocked());

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope script_scope(script_state);
  auto* transition = ScopedViewTransition::startViewTransition(
      script_state, *scope, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();
  ASSERT_EQ(GetState(transition), State::kAnimating);
  ASSERT_TRUE(inner_lock->GetDisplayLockContext()->IsLocked());
  ASSERT_TRUE(outer_lock->GetDisplayLockContext()->IsLocked());

  auto& lock_state = GetDocument().GetDisplayLockDocumentState();
  ASSERT_EQ(lock_state.DescendantIsViewTransitionElementDisplayLockCount(), 0);

  // Moving the participant into a locked ancestor unlocks it and keeps the
  // transition animating.
  inner_lock->moveBefore(part, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kAnimating);
  EXPECT_FALSE(inner_lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(
      inner_lock->GetDisplayLockContext()->DescendantIsViewTransitionElement());
  EXPECT_TRUE(outer_lock->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(lock_state.DescendantIsViewTransitionElementDisplayLockCount(), 1);

  // Moving the scope itself into an outer locked ancestor also unlocks the
  // outer lock while the transition is active.
  outer_lock->moveBefore(scope, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kAnimating);
  EXPECT_FALSE(inner_lock->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(outer_lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(
      outer_lock->GetDisplayLockContext()->DescendantIsViewTransitionElement());
  EXPECT_EQ(lock_state.DescendantIsViewTransitionElementDisplayLockCount(), 2);

  // Once the transition ends, both offscreen locks re-lock.
  transition->skipTransition();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(inner_lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(outer_lock->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(
      inner_lock->GetDisplayLockContext()->DescendantIsViewTransitionElement());
  EXPECT_FALSE(
      outer_lock->GetDisplayLockContext()->DescendantIsViewTransitionElement());
  EXPECT_EQ(lock_state.DescendantIsViewTransitionElementDisplayLockCount(), 0);
}

TEST_P(ViewTransitionTest,
       ViewTransitionDisplayLockBookkeepingAcrossUnlockDisconnectAndGC) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      .spacer { height: 5000px; }
      #lock { content-visibility: auto; }
      #vt { view-transition-name: vt; width: 10px; height: 10px; }
    </style>
    <div id="outside"><div id="vt"></div></div>
    <div id="host">
      <template shadowrootmode="open">
        <style>
          .spacer { height: 5000px; }
          #shadow_lock { content-visibility: auto; }
        </style>
        <div class="spacer"></div>
        <div id="shadow_lock"><slot></slot></div>
      </template>
    </div>
    <div class="spacer"></div>
    <div id="lock"><div id="inner">inner</div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto& state = GetDocument().GetDisplayLockDocumentState();
  auto* outside = GetDocument().getElementById(AtomicString("outside"));
  auto* vt = GetDocument().getElementById(AtomicString("vt"));
  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* lock = DynamicTo<HTMLElement>(
      GetDocument().getElementById(AtomicString("lock")));
  ASSERT_TRUE(outside && vt && host && host->GetShadowRoot() && lock);
  auto* shadow_lock =
      host->GetShadowRoot()->getElementById(AtomicString("shadow_lock"));
  ASSERT_TRUE(shadow_lock);
  auto* lock_context = lock->GetDisplayLockContext();
  WeakPersistent<DisplayLockContext> weak_shadow_context =
      shadow_lock->GetDisplayLockContext();
  ASSERT_TRUE(lock_context && lock_context->IsLocked());
  ASSERT_TRUE(weak_shadow_context && weak_shadow_context->IsLocked());
  EXPECT_EQ(state.DescendantIsViewTransitionElementDisplayLockCount(), 0);

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope script_scope(script_state);
  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();
  ASSERT_EQ(GetState(transition), State::kAnimating);

  // Move participant into `#lock`, then switch `#lock` to visible. Bookkeeping
  // stays tracked until the participant moves back out, so switching back to
  // auto re-locks cleanly.
  lock->moveBefore(vt, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(lock_context->IsLocked());
  EXPECT_TRUE(lock_context->DescendantIsViewTransitionElement());
  EXPECT_EQ(state.DescendantIsViewTransitionElementDisplayLockCount(), 1);

  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(lock_context->DescendantIsViewTransitionElement());
  EXPECT_EQ(state.DescendantIsViewTransitionElementDisplayLockCount(), 1);

  outside->moveBefore(vt, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(lock_context->DescendantIsViewTransitionElement());
  EXPECT_EQ(state.DescendantIsViewTransitionElementDisplayLockCount(), 0);

  lock->RemoveInlineStyleProperty(CSSPropertyID::kContentVisibility);
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(lock_context->IsLocked());
  EXPECT_EQ(state.DescendantIsViewTransitionElementDisplayLockCount(), 0);

  // Move participant into the shadow host so it slots into `#shadow_lock`,
  // then disconnect `#shadow_lock` without removing `vt`.
  host->moveBefore(vt, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(weak_shadow_context->IsLocked());
  EXPECT_TRUE(weak_shadow_context->DescendantIsViewTransitionElement());
  EXPECT_EQ(state.DescendantIsViewTransitionElementDisplayLockCount(), 1);

  shadow_lock->remove();
  EXPECT_FALSE(weak_shadow_context->DescendantIsViewTransitionElement());
  EXPECT_EQ(state.DescendantIsViewTransitionElementDisplayLockCount(), 0);

  // Adopting into another document transfers bookkeeping cleanly, and GC clears
  // the weak sets once the element is dropped.
  Persistent<Document> other_document =
      Document::CreateForTest(*GetDocument().GetExecutionContext());
  auto& other_state = other_document->GetDisplayLockDocumentState();
  other_document->adoptNode(shadow_lock, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(other_state.DisplayLockCount(), 1);
  EXPECT_EQ(other_state.DescendantIsViewTransitionElementDisplayLockCount(), 0);

  transition->skipTransition();
  UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();
  outside = nullptr;
  vt = nullptr;
  host = nullptr;
  lock = nullptr;
  shadow_lock = nullptr;
  lock_context = nullptr;
  transition = nullptr;
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);
  EXPECT_FALSE(weak_shadow_context);
  EXPECT_EQ(other_state.DisplayLockCount(), 0);
  EXPECT_EQ(other_state.DescendantIsViewTransitionElementDisplayLockCount(), 0);
}

TEST_P(ViewTransitionTest,
       StaleViewTransitionLockClearedAfterDeferredTransitionEnd) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #vt { view-transition-name: vt; width: 10px; height: 10px; }
    </style>
    <div id="host">
      <template shadowrootmode="open">
        <style>
          .spacer { height: 5000px; }
          #shadow_lock { content-visibility: auto; }
        </style>
        <slot name="open"></slot>
        <div class="spacer"></div>
        <div id="shadow_lock"><slot name="locked"></slot></div>
      </template>
      <div id="vt" slot="open"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* vt = GetDocument().getElementById(AtomicString("vt"));
  ASSERT_TRUE(host && host->GetShadowRoot() && vt);
  auto* shadow_lock =
      host->GetShadowRoot()->getElementById(AtomicString("shadow_lock"));
  ASSERT_TRUE(shadow_lock);
  auto* lock_context = shadow_lock->GetDisplayLockContext();
  ASSERT_TRUE(lock_context && lock_context->IsLocked());

  ScriptState* script_state = GetScriptState();
  ScriptState::Scope script_scope(script_state);
  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesAndFinishDirectives();
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();
  ASSERT_EQ(GetState(transition), State::kAnimating);

  // Slot `vt` into `#shadow_lock` so the lock tracks the active participant.
  vt->setAttribute(html_names::kSlotAttr, AtomicString("locked"));
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(lock_context->IsLocked());
  ASSERT_TRUE(lock_context->DescendantIsViewTransitionElement());
  auto& lock_state = GetDocument().GetDisplayLockDocumentState();
  ASSERT_EQ(lock_state.DescendantIsViewTransitionElementDisplayLockCount(), 1);

  // Unslot `vt` (dirtying slot assignment) and end the transition while flat
  // tree traversal is deferred. The transition ends without clearing the lock's
  // flag immediately.
  vt->removeAttribute(html_names::kSlotAttr);
  {
    SlotAssignmentRecalcForbiddenScope forbid_slot_recalc;
    transition->skipTransition();
  }
  ASSERT_FALSE(ViewTransitionUtils::HasAnyActiveTransition(GetDocument()));
  ASSERT_TRUE(lock_context->DescendantIsViewTransitionElement());
  ASSERT_EQ(lock_state.DescendantIsViewTransitionElementDisplayLockCount(), 1);

  // A synchronous style update (which does not run WillStartLifecycleUpdate)
  // recalculates slot assignments and must clear the stale flag before style
  // recalc even though no transition is active anymore.
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(lock_context->DescendantIsViewTransitionElement());
  EXPECT_EQ(lock_state.DescendantIsViewTransitionElementDisplayLockCount(), 0);
  EXPECT_TRUE(lock_context->IsLocked());
}

namespace {

class SkipTransitionOnRequestClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  void SetOnRequestCallback(
      base::RepeatingCallback<void(const WebURL&)> callback) {
    on_request_callback_ = std::move(callback);
  }

  std::optional<WebURL> WillSendRequest(
      const WebURL& target,
      const WebSecurityOrigin& security_origin,
      const net::SiteForCookies& site_for_cookies,
      ForRedirect for_redirect,
      const WebURL& upstream_url) override {
    if (on_request_callback_) {
      on_request_callback_.Run(target);
    }
    return frame_test_helpers::TestWebFrameClient::WillSendRequest(
        target, security_origin, site_for_cookies, for_redirect, upstream_url);
  }

 private:
  base::RepeatingCallback<void(const WebURL&)> on_request_callback_;
};

}  // namespace

class ViewTransitionRequestHookTest : public ViewTransitionTest {
 public:
  void SetUp() override { InitializeWithClient(&client_); }

  void TearDown() override {
    client_.SetOnRequestCallback({});
    ViewTransitionTest::TearDown();
  }

  void SetOnRequestCallback(
      base::RepeatingCallback<void(const WebURL&)> callback) {
    client_.SetOnRequestCallback(std::move(callback));
  }

  DOMViewTransition* StartAnimatingTransition() {
    ScriptState* script_state = GetScriptState();
    ScriptState::Scope scope(script_state);
    DOMViewTransition* transition =
        ViewTransitionSupplement::startViewTransition(
            script_state, GetDocument(), ASSERT_NO_EXCEPTION);

    UpdateAllLifecyclePhasesAndFinishDirectives();
    test::RunPendingTasks();
    UpdateAllLifecyclePhasesForTest();
    return transition;
  }

  // Runs style recalc directly on `pseudo` while permitting style invalidation
  // so the test hook can invoke SkipTransition() synchronously mid-recalc
  // without tripping MarkStyleDirtyAllowed() DCHECKs.
  void RecalcPseudoStyleWithDirtyAllowed(PseudoElement* pseudo) {
    StyleEngine::InEnsureComputedStyleScope ensure_scope(
        GetDocument().GetStyleEngine());
    StyleEngine::AllowMarkStyleDirtyFromRecalcScope allow_dirty(
        GetDocument().GetStyleEngine());
    pseudo->RecalcStyle(
        StyleRecalcChange(StyleRecalcChange::kRecalcDescendants),
        StyleRecalcContext());
  }

 private:
  SkipTransitionOnRequestClient client_;
};

INSTANTIATE_PAINT_TEST_SUITE_P(ViewTransitionRequestHookTest);

// Regression test for crbug.com/594373173: exercises
// Element::UpdateTransitionPseudoElements()'s snapshot and transition validity
// check for ::view-transition when SkipTransition() runs synchronously mid-loop
// and frees `view_transition_names_`.
TEST_P(ViewTransitionRequestHookTest,
       SynchronousSkipDuringUpdateTransitionPseudoElements) {
  bool did_trigger_a = false;
  bool did_visit_b = false;

  SetHtmlInnerHTML(R"HTML(
    <style>
      :root { view-transition-name: none; }
      #a { view-transition-name: a; }
      #b { view-transition-name: b; }
      html.trigger::view-transition-group(a) {
        background-image: url("data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' id='sync-skip-a'/>");
      }
      html.trigger::view-transition-group(b) {
        background-image: url("data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' id='sync-skip-b'/>");
      }
    </style>
    <div id="a"></div>
    <div id="b"></div>
  )HTML");

  DOMViewTransition* transition = StartAnimatingTransition();
  ASSERT_EQ(GetState(transition), State::kAnimating);

  Element* html = GetDocument().documentElement();
  PseudoElement* vt = html->GetPseudoElement(kPseudoIdViewTransition);
  ASSERT_TRUE(vt);

  SetOnRequestCallback(base::BindLambdaForTesting(
      [transition, &did_trigger_a, &did_visit_b](const WebURL& url) {
        String url_str = url.GetString();
        if (!did_trigger_a && url_str.contains("sync-skip-a")) {
          did_trigger_a = true;
          transition->GetViewTransitionForTest()->SkipTransition(
              ViewTransition::PromiseResponse::kRejectAbort,
              ViewTransitionSkipReason::kUserSkipped);
        } else if (url_str.contains("sync-skip-b")) {
          did_visit_b = true;
        }
      }));

  html->classList().Add(AtomicString("trigger"));
  RecalcPseudoStyleWithDirtyAllowed(vt);

  EXPECT_TRUE(did_trigger_a);
  EXPECT_EQ(GetState(transition), State::kAborted);
  EXPECT_TRUE(To<ViewTransitionPseudoElementBase>(vt)
                  ->GetViewTransitionNames()
                  .empty());
  EXPECT_FALSE(did_visit_b);
}

// Exercises Element::UpdateTransitionPseudoElements()'s snapshot and transition
// validity check for ::view-transition-group-children when SkipTransition()
// runs synchronously mid-loop.
TEST_P(ViewTransitionRequestHookTest,
       SynchronousSkipDuringUpdateNestedTransitionPseudoElements) {
  bool did_trigger_child1 = false;
  bool did_visit_child2 = false;

  SetHtmlInnerHTML(R"HTML(
    <style>
      :root { view-transition-name: none; }
      #parent { view-transition-name: parent; view-transition-group: contain; }
      #child1 { view-transition-name: child1; view-transition-group: parent; }
      #child2 { view-transition-name: child2; view-transition-group: parent; }
      html.trigger::view-transition-group(child1) {
        background-image: url("data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' id='sync-child1'/>");
      }
      html.trigger::view-transition-group(child2) {
        background-image: url("data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' id='sync-child2'/>");
      }
    </style>
    <div id="parent">
      <div id="child1"></div>
      <div id="child2"></div>
    </div>
  )HTML");

  DOMViewTransition* transition = StartAnimatingTransition();
  ASSERT_EQ(GetState(transition), State::kAnimating);

  Element* html = GetDocument().documentElement();
  PseudoElement* vt = html->GetPseudoElement(kPseudoIdViewTransition);
  ASSERT_TRUE(vt);
  PseudoElement* parent_group = vt->GetPseudoElement(
      kPseudoIdViewTransitionGroup, AtomicString("parent"));
  ASSERT_TRUE(parent_group);
  PseudoElement* group_children = parent_group->GetPseudoElement(
      kPseudoIdViewTransitionGroupChildren, AtomicString("parent"));
  ASSERT_TRUE(group_children);

  SetOnRequestCallback(base::BindLambdaForTesting(
      [transition, &did_trigger_child1, &did_visit_child2](const WebURL& url) {
        String url_str = url.GetString();
        if (!did_trigger_child1 && url_str.contains("sync-child1")) {
          did_trigger_child1 = true;
          transition->GetViewTransitionForTest()->SkipTransition(
              ViewTransition::PromiseResponse::kRejectAbort,
              ViewTransitionSkipReason::kUserSkipped);
        } else if (url_str.contains("sync-child2")) {
          did_visit_child2 = true;
        }
      }));

  html->classList().Add(AtomicString("trigger"));
  RecalcPseudoStyleWithDirtyAllowed(group_children);

  EXPECT_TRUE(did_trigger_child1);
  EXPECT_EQ(GetState(transition), State::kAborted);
  EXPECT_TRUE(To<ViewTransitionPseudoElementBase>(group_children)
                  ->GetViewTransitionNames()
                  .empty());
  EXPECT_FALSE(did_visit_child2);
}

// Exercises Element::UpdateTransitionPseudoElements()'s validity check for
// ::view-transition-image-pair when SkipTransition() runs synchronously while
// updating ::view-transition-old, stopping before updating
// ::view-transition-new.
TEST_P(ViewTransitionRequestHookTest,
       SynchronousSkipDuringUpdateImagePairPseudoElement) {
  bool did_trigger_old = false;
  bool did_visit_new = false;

  SetHtmlInnerHTML(R"HTML(
    <style>
      :root { view-transition-name: none; }
      #a { view-transition-name: a; }
      html.trigger::view-transition-old(a) {
        background-image: url("data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' id='sync-old'/>");
      }
      html.trigger::view-transition-new(a) {
        background-image: url("data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' id='sync-new'/>");
      }
    </style>
    <div id="a"></div>
  )HTML");

  DOMViewTransition* transition = StartAnimatingTransition();
  ASSERT_EQ(GetState(transition), State::kAnimating);

  Element* html = GetDocument().documentElement();
  PseudoElement* vt = html->GetPseudoElement(kPseudoIdViewTransition);
  ASSERT_TRUE(vt);
  PseudoElement* group_a =
      vt->GetPseudoElement(kPseudoIdViewTransitionGroup, AtomicString("a"));
  ASSERT_TRUE(group_a);
  PseudoElement* image_pair = group_a->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("a"));
  ASSERT_TRUE(image_pair);
  ASSERT_TRUE(image_pair->GetPseudoElement(kPseudoIdViewTransitionNew,
                                           AtomicString("a")));

  SetOnRequestCallback(base::BindLambdaForTesting(
      [transition, &did_trigger_old, &did_visit_new](const WebURL& url) {
        String url_str = url.GetString();
        if (!did_trigger_old && url_str.contains("sync-old")) {
          did_trigger_old = true;
          transition->GetViewTransitionForTest()->SkipTransition(
              ViewTransition::PromiseResponse::kRejectAbort,
              ViewTransitionSkipReason::kUserSkipped);
        } else if (url_str.contains("sync-new")) {
          did_visit_new = true;
        }
      }));

  html->classList().Add(AtomicString("trigger"));
  RecalcPseudoStyleWithDirtyAllowed(image_pair);

  EXPECT_TRUE(did_trigger_old);
  EXPECT_EQ(GetState(transition), State::kAborted);
  EXPECT_FALSE(did_visit_new);
  // Without the early exit in Element::UpdateTransitionPseudoElements(),
  // UpdatePseudoElement(kPseudoIdViewTransitionNew) would clear this pseudo.
  EXPECT_TRUE(image_pair->GetPseudoElement(kPseudoIdViewTransitionNew,
                                           AtomicString("a")));
}

}  // namespace blink
