// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/display_lock/display_lock_context.h"

#include <memory>
#include <utility>

#include "base/compiler_specific.h"
#include "base/memory/ptr_util.h"
#include "cc/base/features.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_document_state.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/range.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_engine.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/editing/ephemeral_range.h"
#include "third_party/blink/renderer/core/editing/finder/text_finder.h"
#include "third_party/blink/renderer/core/editing/markers/document_marker_controller.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/visible_units.h"
#include "third_party/blink/renderer/core/frame/find_in_page.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/highlight/highlight.h"
#include "third_party/blink/renderer/core/highlight/highlight_registry.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_plugin_element.h"
#include "third_party/blink/renderer/core/html/html_template_element.h"
#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/timing/container_timing.h"
#include "third_party/blink/renderer/core/paint/timing/container_timing_paint_attribution_tracker.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/timing/soft_navigation_context.h"
#include "third_party/blink/renderer/core/timing/soft_navigation_heuristics.h"
#include "third_party/blink/renderer/core/timing/soft_navigation_heuristics_test_util.h"
#include "third_party/blink/renderer/core/timing/soft_navigation_paint_attribution_tracker.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"

namespace blink {
namespace {
class DisplayLockTestFindInPageClient : public mojom::blink::FindInPageClient {
 public:
  DisplayLockTestFindInPageClient()
      : find_results_are_ready_(false), active_index_(-1), count_(-1) {}

  ~DisplayLockTestFindInPageClient() override = default;

  void SetFrame(WebLocalFrameImpl* frame) {
    frame->GetFindInPage()->SetClient(receiver_.BindNewPipeAndPassRemote());
  }

  void SetNumberOfMatches(
      int request_id,
      unsigned int current_number_of_matches,
      mojom::blink::FindMatchUpdateType final_update) final {
    count_ = current_number_of_matches;
    find_results_are_ready_ =
        (final_update == mojom::blink::FindMatchUpdateType::kFinalUpdate);
  }

  void SetActiveMatch(int request_id,
                      const gfx::Rect& active_match_rect,
                      int active_match_ordinal,
                      mojom::blink::FindMatchUpdateType final_update) final {
    active_match_rect_ = active_match_rect;
    active_index_ = active_match_ordinal;
    find_results_are_ready_ =
        (final_update == mojom::blink::FindMatchUpdateType::kFinalUpdate);
  }

  bool FindResultsAreReady() const { return find_results_are_ready_; }
  int Count() const { return count_; }
  int ActiveIndex() const { return active_index_; }
  gfx::Rect ActiveMatchRect() const { return active_match_rect_; }

  void Reset() {
    find_results_are_ready_ = false;
    count_ = -1;
    active_index_ = -1;
    active_match_rect_ = gfx::Rect();
  }

 private:
  gfx::Rect active_match_rect_;
  bool find_results_are_ready_;
  int active_index_;

  int count_;
  mojo::Receiver<mojom::blink::FindInPageClient> receiver_{this};
};

class DisplayLockEmptyEventListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event*) final {}
};
}  // namespace

class DisplayLockContextTest : public testing::Test {
 public:
  void SetUp() override { web_view_helper_.Initialize(); }

  void TearDown() override { web_view_helper_.Reset(); }

  Document& GetDocument() {
    return *static_cast<Document*>(
        web_view_helper_.LocalMainFrame()->GetDocument());
  }
  FindInPage* GetFindInPage() {
    return web_view_helper_.LocalMainFrame()->GetFindInPage();
  }
  WebLocalFrameImpl* LocalMainFrame() {
    return web_view_helper_.LocalMainFrame();
  }

  FrameSelection& Selection() {
    return LocalMainFrame()->GetFrame()->Selection();
  }

  void UpdateAllLifecyclePhasesForTest() {
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  }

  void SetHtmlInnerHTML(const char* content) {
    GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
        String::FromUtf8(content));
    UpdateAllLifecyclePhasesForTest();
  }

  void ResizeAndFocus() {
    web_view_helper_.Resize(gfx::Size(640, 480));
    web_view_helper_.GetWebView()->MainFrameWidget()->SetFocus(true);
    test::RunPendingTasks();
  }

  void LockElement(Element& element, bool activatable) {
    if (activatable) {
      element.setAttribute(html_names::kHiddenAttr,
                           AtomicString("until-found"));
    } else {
      element.setAttribute(html_names::kStyleAttr,
                           AtomicString("content-visibility: hidden"));
    }
    UpdateAllLifecyclePhasesForTest();
  }

  void CommitElement(Element& element, bool update_lifecycle = true) {
    element.setAttribute(html_names::kStyleAttr, g_empty_atom);
    if (update_lifecycle)
      UpdateAllLifecyclePhasesForTest();
  }

  void UnlockImmediate(DisplayLockContext* context) {
    context->SetRequestedState(EContentVisibility::kVisible);
  }

  mojom::blink::FindOptionsPtr FindOptions(bool new_session = true) {
    auto find_options = mojom::blink::FindOptions::New();
    find_options->run_synchronously_for_testing = true;
    find_options->new_session = new_session;
    find_options->forward = true;
    return find_options;
  }

  void Find(String search_text,
            DisplayLockTestFindInPageClient& client,
            bool new_session = true) {
    client.Reset();
    GetFindInPage()->Find(FAKE_FIND_ID, search_text, FindOptions(new_session));
    test::RunPendingTasks();
  }

  bool ReattachWasBlocked(DisplayLockContext* context) {
    return context->blocked_child_recalc_change_.ReattachLayoutTree();
  }

  bool HasSelection(DisplayLockContext* context) {
    return context->render_affecting_state_[static_cast<int>(
        DisplayLockContext::RenderAffectingState::kSubtreeHasSelection)];
  }
  bool SubtreeHasTopLayerElement(DisplayLockContext* context) {
    return context->SubtreeHasTopLayerElement();
  }
  bool HasStashedScrollOffset(DisplayLockContext* context) {
    return context->HasStashedScrollOffset();
  }

  Element* CreateInlineImage(const char* class_name) {
    auto* img = GetDocument().CreateRawElement(html_names::kImgTag);
    img->setAttribute(html_names::kClassAttr, AtomicString(class_name));
    return img;
  }

  void ExpectForceUnlockedInlineImage(Element* img) {
    const LayoutObject* layout_object = img->GetLayoutObject();
    ASSERT_TRUE(layout_object);
    EXPECT_TRUE(layout_object->IsLayoutInline());
    DisplayLockContext* context = img->GetDisplayLockContext();
    ASSERT_TRUE(context);
    EXPECT_FALSE(context->IsLocked());
    EXPECT_TRUE(context->IsForceUnlocked());
    EXPECT_FALSE(img->GetComputedStyle()->SkipsContents());
  }
  DisplayLockUtilities::ScopedForcedUpdate GetScopedForcedUpdate(
      const Node* node,
      DisplayLockContext::ForcedPhase phase,
      bool include_self = false) {
    return DisplayLockUtilities::ScopedForcedUpdate(node, phase, include_self);
  }

  bool IsContextDirtyForPrePaint(DisplayLockContext* context) {
    return context->IsContextDirtyForPrePaint();
  }

  bool HasPendingContainmentValidation() {
    return GetDocument()
        .GetDisplayLockDocumentState()
        .HasPendingContainmentValidation();
  }

  const int FAKE_FIND_ID = 1;

 private:
  test::TaskEnvironment task_environment;

  frame_test_helpers::WebViewHelper web_view_helper_;
};

#define EXPECT_ALL_LOCKS_FORCED(state, expected)                     \
  EXPECT_EQ((state).ActivatableDisplayLocksForced(/*is_auto=*/true), \
            expected);                                               \
  EXPECT_EQ((state).ActivatableDisplayLocksForced(/*is_auto=*/false), expected)

TEST_F(DisplayLockContextTest,
       ForceActivatableLocksExceptContentVisibilityAuto) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      .spacer { height: 10000px; }
      #auto { content-visibility: auto; }
    </style>
    <div class=spacer></div>
    <div id=auto><div id=auto_child>auto</div></div>
    <div id=until_found hidden=until-found>
      <div id=until_found_child>until found</div>
    </div>
  )HTML");

  auto* auto_element = GetDocument().getElementById(AtomicString("auto"));
  auto* until_found = GetDocument().getElementById(AtomicString("until_found"));
  auto* auto_context = auto_element->GetDisplayLockContext();
  auto* until_found_context = until_found->GetDisplayLockContext();
  ASSERT_TRUE(auto_context->IsLocked());
  ASSERT_TRUE(until_found_context->IsLocked());

  {
    auto scope = GetDocument()
                     .GetDisplayLockDocumentState()
                     .GetScopedForceActivatableLocks(
                         /*include_auto_locks=*/false);
    EXPECT_FALSE(auto_context->ShouldLayoutChildren());
    EXPECT_TRUE(until_found_context->ShouldLayoutChildren());

    UpdateAllLifecyclePhasesForTest();
    EXPECT_FALSE(GetDocument()
                     .getElementById(AtomicString("auto_child"))
                     ->GetLayoutObject());
    EXPECT_TRUE(GetDocument()
                    .getElementById(AtomicString("until_found_child"))
                    ->GetLayoutObject());

    {
      // Forcing all activatable locks within the scope also forces
      // content-visibility: auto and marks it for style/layout update.
      auto all_scope = GetDocument()
                           .GetDisplayLockDocumentState()
                           .GetScopedForceActivatableLocks();
      EXPECT_TRUE(auto_context->ShouldLayoutChildren());
      EXPECT_TRUE(until_found_context->ShouldLayoutChildren());

      UpdateAllLifecyclePhasesForTest();
      EXPECT_TRUE(GetDocument()
                      .getElementById(AtomicString("auto_child"))
                      ->GetLayoutObject());
    }

    // Exiting `all_scope` unforces auto locks while `scope` keeps non-auto
    // locks forced.
    EXPECT_FALSE(auto_context->ShouldLayoutChildren());
    EXPECT_TRUE(until_found_context->ShouldLayoutChildren());
  }

  EXPECT_FALSE(auto_context->ShouldLayoutChildren());
  EXPECT_FALSE(until_found_context->ShouldLayoutChildren());
  EXPECT_ALL_LOCKS_FORCED(GetDocument().GetDisplayLockDocumentState(), false);
}

TEST_F(DisplayLockContextTest,
       ForceActivatableLocksNonAutoWithSlotAssignmentChange) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <div id="unlocked_container">
          <slot name="unlocked"></slot>
        </div>
        <div style="height: 10000px;"></div>
        <div id="auto_container" style="content-visibility: auto">
          <slot name="locked"></slot>
        </div>
      </template>
      <div id="slotted" slot="unlocked">
        <div id="inner" hidden="until-found">
          <div id="inner_child">text</div>
        </div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* slotted = GetDocument().getElementById(AtomicString("slotted"));
  auto* inner = GetDocument().getElementById(AtomicString("inner"));
  auto* inner_child = GetDocument().getElementById(AtomicString("inner_child"));
  ASSERT_TRUE(inner->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(inner_child->GetLayoutObject());

  // Reassign `#slotted` to the locked `content-visibility: auto` slot and
  // immediately force non-auto locks before slot assignments are
  // recalculated.
  slotted->setAttribute(html_names::kSlotAttr, AtomicString("locked"));
  {
    auto scope = GetDocument()
                     .GetDisplayLockDocumentState()
                     .GetScopedForceActivatableLocks(
                         /*include_auto_locks=*/false);
    UpdateAllLifecyclePhasesForTest();
    EXPECT_FALSE(inner_child->GetLayoutObject());
  }

  // Reassign `#slotted` back to the unlocked slot and immediately force
  // non-auto locks before slot assignments are recalculated.
  slotted->setAttribute(html_names::kSlotAttr, AtomicString("unlocked"));
  {
    auto scope = GetDocument()
                     .GetDisplayLockDocumentState()
                     .GetScopedForceActivatableLocks(
                         /*include_auto_locks=*/false);
    UpdateAllLifecyclePhasesForTest();
    EXPECT_TRUE(inner_child->GetLayoutObject());
  }
}

TEST_F(DisplayLockContextTest, UnlockWithBlockedChildLayoutMarksAncestors) {
  SetHtmlInnerHTML(
      "<div id='outer'><div id='lock'><div id='inner'>x</div></div></div>");
  auto* element = GetDocument().getElementById(AtomicString("lock"));
  LockElement(*element, false);
  auto* context = element->GetDisplayLockContext();
  ASSERT_TRUE(context);
  ASSERT_TRUE(context->IsLocked());
  auto* holder = element->GetLayoutObject();
  ASSERT_TRUE(holder);

  auto* inner = GetDocument().getElementById(AtomicString("inner"));
  inner->GetLayoutObject()->SetNeedsLayout("test");
  auto* outer = GetDocument().getElementById(AtomicString("outer"));
  EXPECT_TRUE(inner->GetLayoutObject()->NeedsLayout());
  EXPECT_TRUE(holder->ChildNeedsFullLayout());
  EXPECT_FALSE(outer->GetLayoutObject()->NeedsLayout());
  context->NotifyChildLayoutWasBlocked();

  UnlockImmediate(context);

  EXPECT_TRUE(outer->GetLayoutObject()->ChildNeedsFullLayout());
}

TEST_F(DisplayLockContextTest,
       UnlockWithBlockedChildLayoutMarksAncestorsDisabled) {
  ScopedMarkAncestorsOnDisplayLockUnlockForTest scoped_feature(false);
  SetHtmlInnerHTML(
      "<div id='outer'><div id='lock'><div id='inner'>x</div></div></div>");
  auto* element = GetDocument().getElementById(AtomicString("lock"));
  LockElement(*element, false);
  auto* context = element->GetDisplayLockContext();
  ASSERT_TRUE(context);
  ASSERT_TRUE(context->IsLocked());
  auto* holder = element->GetLayoutObject();
  ASSERT_TRUE(holder);

  auto* inner = GetDocument().getElementById(AtomicString("inner"));
  inner->GetLayoutObject()->SetNeedsLayout("test");
  auto* outer = GetDocument().getElementById(AtomicString("outer"));
  EXPECT_TRUE(inner->GetLayoutObject()->NeedsLayout());
  EXPECT_TRUE(holder->ChildNeedsFullLayout());
  EXPECT_FALSE(outer->GetLayoutObject()->NeedsLayout());
  context->NotifyChildLayoutWasBlocked();

  UnlockImmediate(context);

  EXPECT_FALSE(outer->GetLayoutObject()->ChildNeedsFullLayout());
}

TEST_F(DisplayLockContextTest, LockAfterAppendStyleDirtyBits) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    div {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <body><div id="container"><div id="child"></div></div></body>
  )HTML");

  auto* element = GetDocument().getElementById(AtomicString("container"));
  LockElement(*element, false);

  // Finished acquiring the lock.
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldStyleChildren());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldLayoutChildren());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldPaintChildren());
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);

  // If the element is dirty, style recalc would handle it in the next recalc.
  element->setAttribute(
      html_names::kStyleAttr,
      AtomicString("content-visibility: hidden; color: red;"));
  EXPECT_TRUE(GetDocument().body()->ChildNeedsStyleRecalc());
  EXPECT_TRUE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_TRUE(element->GetComputedStyle());
  EXPECT_EQ(
      element->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()),
      Color::FromRGB(255, 0, 0));
  // Manually commit the lock so that we can verify which dirty bits get
  // propagated.
  UnlockImmediate(element->GetDisplayLockContext());
  element->setAttribute(html_names::kStyleAttr, AtomicString("color: red;"));

  auto* child = GetDocument().getElementById(AtomicString("child"));
  EXPECT_TRUE(GetDocument().body()->ChildNeedsStyleRecalc());
  EXPECT_TRUE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(child->NeedsStyleRecalc());
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(GetDocument().body()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(child->NeedsStyleRecalc());

  // Lock the child.
  child->setAttribute(html_names::kStyleAttr,
                      AtomicString("content-visibility: hidden; color: blue;"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(GetDocument().body()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(child->NeedsStyleRecalc());
  ASSERT_TRUE(child->GetComputedStyle());
  EXPECT_EQ(
      child->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()),
      Color::FromRGB(0, 0, 255));

  UnlockImmediate(child->GetDisplayLockContext());
  child->setAttribute(html_names::kStyleAttr, AtomicString("color: blue;"));
  EXPECT_TRUE(GetDocument().body()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_TRUE(element->ChildNeedsStyleRecalc());
  EXPECT_TRUE(child->NeedsStyleRecalc());
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(GetDocument().body()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(child->NeedsStyleRecalc());
  ASSERT_TRUE(child->GetComputedStyle());
  EXPECT_EQ(
      child->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()),
      Color::FromRGB(0, 0, 255));
}

// Regression test for crbug.com/406795493. Custom highlight markers cannot be
// produced for text inside a display-locked subtree, because TextIterator
// (used by DocumentMarkerController to materialize markers) skips locked
// content. HighlightRegistry caches its validation work using DOM and style
// versions only, so once it runs while the subtree is locked it does not
// know to re-walk those ranges when the subtree later unlocks. The fix
// schedules a fresh validation pass from DisplayLockContext::Unlock(); this
// test verifies that contract directly by observing the registry's
// force-validation flag immediately after unlock and the marker presence
// after the next lifecycle update.
TEST_F(DisplayLockContextTest,
       HighlightRegistryRevalidatedAfterContentVisibilityUnlock) {
  SetHtmlInnerHTML(R"HTML(
    <body>
      <div id="target" style="content-visibility: hidden">
        <span id="text">abc</span>
      </div>
    </body>
  )HTML");

  auto* target = GetDocument().getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->GetDisplayLockContext());
  ASSERT_TRUE(target->GetDisplayLockContext()->IsLocked());

  auto* text_element = GetDocument().getElementById(AtomicString("text"));
  ASSERT_TRUE(text_element);
  auto* text = To<Text>(text_element->firstChild());
  ASSERT_TRUE(text);

  HighlightRegistry* registry =
      HighlightRegistry::From(*GetDocument().domWindow());
  auto* range =
      MakeGarbageCollected<Range>(GetDocument(), text, 0, text, text->length());
  HeapVector<Member<AbstractRange>> range_vector;
  range_vector.push_back(range);
  registry->SetForTesting(AtomicString("test-highlight"),
                          Highlight::Create(range_vector));

  UpdateAllLifecyclePhasesForTest();

  // ValidateHighlightMarkers ran while |target| was locked, so TextIterator
  // could not produce a marker for the contained text.
  EXPECT_TRUE(
      GetDocument()
          .Markers()
          .MarkersFor(*text, DocumentMarker::MarkerTypes::CustomHighlight())
          .empty());
  // The cache should be primed: a subsequent validation pass with no DOM or
  // style changes would short-circuit without the fix.
  EXPECT_FALSE(registry->GetForceMarkersValidationForTesting());

  // Unlock the subtree without going through a full style mutation. This
  // exercises the DisplayLockContext::Unlock() path that the fix instruments.
  // Mirror LockAfterAppendStyleDirtyBits: pair UnlockImmediate with clearing
  // the |content-visibility: hidden| style so the next style recalc does not
  // re-lock the element.
  UnlockImmediate(target->GetDisplayLockContext());
  target->setAttribute(html_names::kStyleAttr, g_empty_atom);

  // The fix must schedule a fresh highlight validation pass from Unlock(),
  // before any subsequent lifecycle update has a chance to bump the DOM or
  // style version. Without the fix, the registry never learns that the
  // previously-locked ranges need to be revisited.
  EXPECT_TRUE(registry->GetForceMarkersValidationForTesting())
      << "DisplayLockContext::Unlock should call HighlightRegistry::"
         "ScheduleRepaint so that custom highlight markers are rebuilt for "
         "the now-visible subtree (crbug.com/406795493).";

  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(
      1u, GetDocument()
              .Markers()
              .MarkersFor(*text, DocumentMarker::MarkerTypes::CustomHighlight())
              .size());
}

TEST_F(DisplayLockContextTest, LockedElementIsNotSearchableViaFindInPage) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    #container {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <body><div id="container">testing</div></body>
  )HTML");

  const String search_text = "testing";
  DisplayLockTestFindInPageClient client;
  client.SetFrame(LocalMainFrame());

  auto* container = GetDocument().getElementById(AtomicString("container"));
  LockElement(*container, false /* activatable */);
  Find(search_text, client);
  EXPECT_EQ(0, client.Count());

  // Check if we can find the result after we commit.
  CommitElement(*container);
  Find(search_text, client);
  EXPECT_EQ(1, client.Count());
}

TEST_F(DisplayLockContextTest,
       ActivatableLockedElementIsSearchableViaFindInPage) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    .spacer {
      height: 10000px;
    }
    #container {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <body><div class=spacer></div><div id="container">testing</div></body>
  )HTML");

  const String search_text = "testing";
  DisplayLockTestFindInPageClient client;
  client.SetFrame(LocalMainFrame());

  // Finds on a normal element.
  Find(search_text, client);
  EXPECT_EQ(1, client.Count());
  // Clears selections since we're going to use the same query next time.
  GetFindInPage()->StopFinding(
      mojom::StopFindAction::kStopFindActionClearSelection);

  auto* container = GetDocument().getElementById(AtomicString("container"));
  LockElement(*container, true /* activatable */);

  EXPECT_TRUE(container->GetDisplayLockContext()->IsLocked());
  // Check if we can still get the same result with the same query.
  Find(search_text, client);
  EXPECT_EQ(1, client.Count());
  EXPECT_FALSE(container->GetDisplayLockContext()->IsLocked());
  EXPECT_GT(GetDocument().scrollingElement()->scrollTop(), 1000);
}

TEST_F(DisplayLockContextTest, FindInPageContinuesAfterRelock) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    .spacer {
      height: 10000px;
    }
    #container {
      width: 100px;
      height: 100px;
    }
    .auto { content-visibility: auto }
    </style>
    <body><div class=spacer></div><div id="container" class=auto>testing</div></body>
  )HTML");

  const String search_text = "testing";
  DisplayLockTestFindInPageClient client;
  client.SetFrame(LocalMainFrame());

  // Finds on a normal element.
  Find(search_text, client);
  EXPECT_EQ(1, client.Count());

  auto* container = GetDocument().getElementById(AtomicString("container"));
  GetDocument().scrollingElement()->setScrollTop(0);

  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(container->GetDisplayLockContext()->IsLocked());

  // Clears selections since we're going to use the same query next time.
  GetFindInPage()->StopFinding(
      mojom::StopFindAction::kStopFindActionKeepSelection);

  UpdateAllLifecyclePhasesForTest();

  // This should not crash.
  Find(search_text, client, false);

  EXPECT_EQ(1, client.Count());
}

TEST_F(DisplayLockContextTest, FindInPageTargetBelowLockedSize) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    .spacer { height: 1000px; }
    #container { contain-intrinsic-size: 1px; }
    .auto { content-visibility: auto }
    </style>
    <body>
      <div class=spacer></div>
      <div id=container class=auto>
        <div class=spacer></div>
        <div id=target>testing</div>
      </div>
      <div class=spacer></div>
      <div class=spacer></div>
    </body>
  )HTML");

  const String search_text = "testing";
  DisplayLockTestFindInPageClient client;
  client.SetFrame(LocalMainFrame());

  Find(search_text, client);
  EXPECT_EQ(1, client.Count());

  auto* container = GetDocument().getElementById(AtomicString("container"));
  // The container should be unlocked.
  EXPECT_FALSE(container->GetDisplayLockContext()->IsLocked());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(container->GetDisplayLockContext()->IsLocked());

  EXPECT_FLOAT_EQ(GetDocument().scrollingElement()->scrollTop(), 1769);
}

TEST_F(DisplayLockContextTest,
       ActivatableLockedElementTickmarksAreAtLockedRoots) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    body {
      margin: 0;
      padding: 0;
    }
    .small {
      width: 100px;
      height: 100px;
    }
    .medium {
      width: 150px;
      height: 150px;
    }
    .large {
      width: 200px;
      height: 200px;
    }
    </style>
    <body>
      testing
      <div id="container1" class=small>testing</div>
      <div id="container2" class=medium>testing</div>
      <div id="container3" class=large>
        <div id="container4" class=medium>testing</div>
      </div>
      <div id="container5" class=small>testing</div>
    </body>
  )HTML");

  const String search_text = "testing";
  DisplayLockTestFindInPageClient client;
  client.SetFrame(LocalMainFrame());

  auto* container1 = GetDocument().getElementById(AtomicString("container1"));
  auto* container2 = GetDocument().getElementById(AtomicString("container2"));
  auto* container3 = GetDocument().getElementById(AtomicString("container3"));
  auto* container4 = GetDocument().getElementById(AtomicString("container4"));
  auto* container5 = GetDocument().getElementById(AtomicString("container5"));
  LockElement(*container5, false /* activatable */);
  LockElement(*container4, true /* activatable */);
  LockElement(*container3, true /* activatable */);
  LockElement(*container2, true /* activatable */);
  LockElement(*container1, true /* activatable */);

  EXPECT_TRUE(container1->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(container2->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(container3->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(container4->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(container5->GetDisplayLockContext()->IsLocked());

  // Do a find-in-page.
  Find(search_text, client);
  // "testing" outside of the container divs, and 3 inside activatable divs.
  EXPECT_EQ(4, client.Count());

  auto tick_rects = GetDocument().Markers().LayoutRectsForTextMatchMarkers();
  ASSERT_EQ(4u, tick_rects.size());

  // Sort the layout rects by y coordinate for deterministic checks below.
  std::sort(
      tick_rects.begin(), tick_rects.end(),
      [](const gfx::Rect& a, const gfx::Rect& b) { return a.y() < b.y(); });

  int y_offset = tick_rects[0].height();

  // The first tick rect will be based on the text itself, so we don't need to
  // check that. The next three should be the small, medium and large rects,
  // since those are the locked roots.
  EXPECT_EQ(gfx::Rect(0, y_offset, 100, 100), tick_rects[1]);
  y_offset += tick_rects[1].height();
  EXPECT_EQ(gfx::Rect(0, y_offset, 150, 150), tick_rects[2]);
  y_offset += tick_rects[2].height();
  EXPECT_EQ(gfx::Rect(0, y_offset, 200, 200), tick_rects[3]);
}

TEST_F(DisplayLockContextTest,
       FindInPageWhileLockedContentChangesDoesNotCrash) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    #container {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <body>testing<div id="container">testing</div></body>
  )HTML");

  const String search_text = "testing";
  DisplayLockTestFindInPageClient client;
  client.SetFrame(LocalMainFrame());

  // Lock the container.
  auto* container = GetDocument().getElementById(AtomicString("container"));
  LockElement(*container, true /* activatable */);
  EXPECT_TRUE(container->GetDisplayLockContext()->IsLocked());

  // Find the first "testing", container still locked since the match is outside
  // the container.
  Find(search_text, client);
  EXPECT_EQ(2, client.Count());
  EXPECT_TRUE(container->GetDisplayLockContext()->IsLocked());

  // Change the inner text, this should not DCHECK.
  container->SetInnerHTMLWithoutTrustedTypes("please don't DCHECK");
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(DisplayLockContextTest, FindInPageWithChangedContent) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    #container {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <body><div id="container">testing</div></body>
  )HTML");

  // Check if the result is correct if we update the contents.
  auto* container = GetDocument().getElementById(AtomicString("container"));
  LockElement(*container, true /* activatable */);
  EXPECT_TRUE(container->GetDisplayLockContext()->IsLocked());
  container->SetInnerHTMLWithoutTrustedTypes(
      "testing"
      "<div>testing</div>"
      "tes<div style='display:none;'>x</div>ting");

  DisplayLockTestFindInPageClient client;
  client.SetFrame(LocalMainFrame());
  Find("testing", client);
  EXPECT_EQ(3, client.Count());
  EXPECT_FALSE(container->GetDisplayLockContext()->IsLocked());
}

TEST_F(DisplayLockContextTest, FindInPageWithNoMatchesWontUnlock) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    #container {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <body><div id="container">tes<div>ting</div><div style='display:none;'>testing</div></div></body>
  )HTML");

  auto* container = GetDocument().getElementById(AtomicString("container"));
  LockElement(*container, true /* activatable */);
  LockElement(*container, true /* activatable */);
  EXPECT_TRUE(container->GetDisplayLockContext()->IsLocked());

  DisplayLockTestFindInPageClient client;
  client.SetFrame(LocalMainFrame());
  Find("testing", client);
  // No results found, container stays locked.
  EXPECT_EQ(0, client.Count());
  EXPECT_TRUE(container->GetDisplayLockContext()->IsLocked());
}

TEST_F(DisplayLockContextTest,
       NestedActivatableLockedElementIsSearchableViaFindInPage) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <body>
      <style>
        div {
          width: 100px;
          height: 100px;
          contain: style layout;
        }
      </style>
      <div id='container'>
        <div>testing1</div>
        <div id='activatable'>
        testing2
          <div id='nestedNonActivatable'>
            testing3
          </div>
        </div>
        <div id='nonActivatable'>testing4</div>
      </div>
    "</body>"
  )HTML");

  auto* container = GetDocument().getElementById(AtomicString("container"));
  auto* activatable = GetDocument().getElementById(AtomicString("activatable"));
  auto* non_activatable =
      GetDocument().getElementById(AtomicString("nonActivatable"));
  auto* nested_non_activatable =
      GetDocument().getElementById(AtomicString("nestedNonActivatable"));

  LockElement(*non_activatable, false /* activatable */);
  LockElement(*nested_non_activatable, false /* activatable */);
  LockElement(*activatable, true /* activatable */);
  LockElement(*container, true /* activatable */);

  EXPECT_TRUE(container->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(activatable->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(non_activatable->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(nested_non_activatable->GetDisplayLockContext()->IsLocked());

  // We can find testing1 and testing2.
  DisplayLockTestFindInPageClient client;
  client.SetFrame(LocalMainFrame());
  Find("testing", client);
  EXPECT_EQ(2, client.Count());
  EXPECT_EQ(1, client.ActiveIndex());

  EXPECT_FALSE(container->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(activatable->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(non_activatable->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(nested_non_activatable->GetDisplayLockContext()->IsLocked());
}

TEST_F(DisplayLockContextTest,
       NestedActivatableLockedElementIsNotUnlockedByFindInPage) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <body>
      <style>
        div {
          width: 100px;
          height: 100px;
          contain: style layout;
        }
      </style>
      <div id='container'>
        <div id='child'>testing1</div>
      </div>
  )HTML");
  auto* container = GetDocument().getElementById(AtomicString("container"));
  auto* child = GetDocument().getElementById(AtomicString("child"));
  LockElement(*child, true /* activatable */);
  LockElement(*container, true /* activatable */);

  EXPECT_TRUE(container->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(child->GetDisplayLockContext()->IsLocked());
  // We can find testing1 and testing2.
  DisplayLockTestFindInPageClient client;
  client.SetFrame(LocalMainFrame());
  Find("testing", client);
  EXPECT_EQ(1, client.Count());
  EXPECT_EQ(1, client.ActiveIndex());

  EXPECT_FALSE(container->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(child->GetDisplayLockContext()->IsLocked());
}

TEST_F(DisplayLockContextTest, CallUpdateStyleAndLayoutAfterChange) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    #container {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <body><div id="container"><b>t</b>esting</div></body>
  )HTML");
  auto* element = GetDocument().getElementById(AtomicString("container"));
  LockElement(*element, false);

  // Sanity checks to ensure the element is locked.
  EXPECT_TRUE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldStyleChildren());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldLayoutChildren());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldPaintChildren());
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            1);

  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsReattachLayoutTree());
  EXPECT_FALSE(element->ChildNeedsReattachLayoutTree());

  // Testing whitespace reattachment, shouldn't mark for reattachment.
  element->firstChild()->remove();

  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsReattachLayoutTree());
  EXPECT_FALSE(element->ChildNeedsReattachLayoutTree());

  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsReattachLayoutTree());
  EXPECT_FALSE(element->ChildNeedsReattachLayoutTree());

  // Testing whitespace reattachment + dirty style.
  element->SetInnerHTMLWithoutTrustedTypes("<div>something</div>");

  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_TRUE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsReattachLayoutTree());
  EXPECT_FALSE(element->ChildNeedsReattachLayoutTree());

  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_TRUE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsReattachLayoutTree());
  EXPECT_FALSE(element->ChildNeedsReattachLayoutTree());

  // Manually start commit, so that we can verify which dirty bits get
  // propagated.
  CommitElement(*element, false);
  EXPECT_TRUE(element->NeedsStyleRecalc());
  EXPECT_TRUE(element->ChildNeedsStyleRecalc());
  EXPECT_TRUE(GetDocument().body()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsReattachLayoutTree());
  EXPECT_FALSE(element->ChildNeedsReattachLayoutTree());

  // Simulating style recalc happening, will mark for reattachment.
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetDocument().GetStyleEngine().RecalcStyle();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);

  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsReattachLayoutTree());
  EXPECT_TRUE(element->ChildNeedsReattachLayoutTree());
}

TEST_F(DisplayLockContextTest, CallUpdateStyleAndLayoutAfterChangeCSS) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    #container {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    .bg {
      background: blue;
    }
    .locked {
      content-visibility: hidden;
    }
    </style>
    <body><div class=locked id="container"><b>t</b>esting<div id=inner></div></div></body>
  )HTML");
  auto* element = GetDocument().getElementById(AtomicString("container"));
  auto* inner = GetDocument().getElementById(AtomicString("inner"));

  // Sanity checks to ensure the element is locked.
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldStyleChildren());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldLayoutChildren());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldPaintChildren());
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            1);

  EXPECT_TRUE(ReattachWasBlocked(element->GetDisplayLockContext()));
  // Note that we didn't create a layout object for inner, since the layout tree
  // attachment was blocked.
  EXPECT_FALSE(inner->GetLayoutObject());

  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsReattachLayoutTree());
  EXPECT_FALSE(element->ChildNeedsReattachLayoutTree());

  element->classList().Remove(AtomicString("locked"));

  // Class list changed, so we should need self style change.
  EXPECT_TRUE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsReattachLayoutTree());
  EXPECT_FALSE(element->ChildNeedsReattachLayoutTree());

  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(element->NeedsStyleRecalc());
  EXPECT_FALSE(element->ChildNeedsStyleRecalc());
  EXPECT_FALSE(element->NeedsReattachLayoutTree());
  EXPECT_FALSE(element->ChildNeedsReattachLayoutTree());
  // Because we upgraded our style change, we created a layout object for inner.
  EXPECT_TRUE(inner->GetLayoutObject());
}

TEST_F(DisplayLockContextTest, LockedElementAndDescendantsAreNotFocusable) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    #container {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <body>
    <div id="container">
      <input id="textfield", type="text">
    </div>
    </body>
  )HTML");

  // We start off as being focusable.
  ASSERT_TRUE(GetDocument()
                  .getElementById(AtomicString("textfield"))
                  ->IsKeyboardFocusableSlow());
  ASSERT_TRUE(
      GetDocument().getElementById(AtomicString("textfield"))->IsFocusable());
  ASSERT_TRUE(
      GetDocument().getElementById(AtomicString("textfield"))->IsFocusable());
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);

  auto* element = GetDocument().getElementById(AtomicString("container"));
  LockElement(*element, false);

  // Sanity checks to ensure the element is locked.
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldStyleChildren());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldLayoutChildren());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldPaintChildren());
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            1);

  // The input should not be focusable now.
  EXPECT_FALSE(GetDocument()
                   .getElementById(AtomicString("textfield"))
                   ->IsKeyboardFocusableSlow());
  EXPECT_FALSE(
      GetDocument().getElementById(AtomicString("textfield"))->IsFocusable());
  EXPECT_FALSE(
      GetDocument().getElementById(AtomicString("textfield"))->IsFocusable());

  // Calling explicit focus() should also not focus the element.
  GetDocument().getElementById(AtomicString("textfield"))->Focus();
  EXPECT_FALSE(GetDocument().FocusedElement());

  // Now commit the lock and ensure we can focus the input
  CommitElement(*element);

  EXPECT_TRUE(element->GetDisplayLockContext()->ShouldStyleChildren());
  EXPECT_TRUE(element->GetDisplayLockContext()->ShouldLayoutChildren());
  EXPECT_TRUE(element->GetDisplayLockContext()->ShouldPaintChildren());

  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);
  EXPECT_TRUE(GetDocument()
                  .getElementById(AtomicString("textfield"))
                  ->IsKeyboardFocusableSlow());
  EXPECT_TRUE(
      GetDocument().getElementById(AtomicString("textfield"))->IsFocusable());
  EXPECT_TRUE(
      GetDocument().getElementById(AtomicString("textfield"))->IsFocusable());

  // Calling explicit focus() should focus the element
  GetDocument().getElementById(AtomicString("textfield"))->Focus();
  EXPECT_EQ(GetDocument().FocusedElement(),
            GetDocument().getElementById(AtomicString("textfield")));
}

TEST_F(DisplayLockContextTest, DisplayLockPreventsActivation) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <body>
    <div id="shadowHost">
      <div id="slotted"></div>
    </div>
    </body>
  )HTML");

  auto* host = GetDocument().getElementById(AtomicString("shadowHost"));
  auto* slotted = GetDocument().getElementById(AtomicString("slotted"));

  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *host, DisplayLockActivationReason::kAny));
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *slotted, DisplayLockActivationReason::kAny));

  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<div id='container' style='contain:style layout "
      "paint;'><slot></slot></div>");
  UpdateAllLifecyclePhasesForTest();

  auto* container = shadow_root.getElementById(AtomicString("container"));
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *host, DisplayLockActivationReason::kAny));
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *container, DisplayLockActivationReason::kAny));
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *slotted, DisplayLockActivationReason::kAny));

  LockElement(*container, false);

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            1);
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *host, DisplayLockActivationReason::kAny));
  // The container itself is locked but that doesn't mean it should be ignored.
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *container, DisplayLockActivationReason::kAny));
  ASSERT_TRUE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *slotted, DisplayLockActivationReason::kAny));

  // Ensure that we resolve the acquire callback, thus finishing the acquire
  // step.
  UpdateAllLifecyclePhasesForTest();

  CommitElement(*container);

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *host, DisplayLockActivationReason::kAny));
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *container, DisplayLockActivationReason::kAny));
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *slotted, DisplayLockActivationReason::kAny));

  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *host, DisplayLockActivationReason::kAny));
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *container, DisplayLockActivationReason::kAny));
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *slotted, DisplayLockActivationReason::kAny));

  SetHtmlInnerHTML(R"HTML(
    <body>
    <div id="nonviewport" hidden=until-found>
      <div id="nonviewport-child"></div>
    </div>
    </body>
  )HTML");
  auto* non_viewport =
      GetDocument().getElementById(AtomicString("nonviewport-child"));

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);

  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *non_viewport, DisplayLockActivationReason::kAny));
  ASSERT_FALSE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *non_viewport, DisplayLockActivationReason::kFindInPage));
  ASSERT_TRUE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *non_viewport, DisplayLockActivationReason::kUserFocus));
}

TEST_F(DisplayLockContextTest,
       LockedElementAndFlatTreeDescendantsAreNotFocusable) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <body>
    <div id="shadowHost">
      <input id="textfield" type="text">
    </div>
    </body>
  )HTML");

  auto* host = GetDocument().getElementById(AtomicString("shadowHost"));
  auto* text_field = GetDocument().getElementById(AtomicString("textfield"));
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<div id='container' style='contain:style layout "
      "paint;'><slot></slot></div>");

  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(text_field->IsKeyboardFocusableSlow());
  ASSERT_TRUE(text_field->IsFocusable());

  auto* element = shadow_root.getElementById(AtomicString("container"));
  LockElement(*element, false);

  // Sanity checks to ensure the element is locked.
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldStyleChildren());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldLayoutChildren());
  EXPECT_FALSE(element->GetDisplayLockContext()->ShouldPaintChildren());
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            1);

  // The input should not be focusable now.
  EXPECT_FALSE(text_field->IsKeyboardFocusableSlow());
  EXPECT_FALSE(text_field->IsFocusable());

  // Calling explicit focus() should also not focus the element.
  text_field->Focus();
  EXPECT_FALSE(GetDocument().FocusedElement());
}

TEST_F(DisplayLockContextTest, LockedCountsWithMultipleLocks) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    .container {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <body>
    <div id="one" class="container">
      <div id="two" class="container"></div>
    </div>
    <div id="three" class="container"></div>
    </body>
  )HTML");

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);

  auto* one = GetDocument().getElementById(AtomicString("one"));
  auto* two = GetDocument().getElementById(AtomicString("two"));
  auto* three = GetDocument().getElementById(AtomicString("three"));

  LockElement(*one, false);

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            1);

  LockElement(*two, false);

  // Because |two| is nested, the lock counts aren't updated since the lock
  // doesn't actually take effect until style can determine that we should lock.
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            1);

  LockElement(*three, false);

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 2);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            2);

  // Now commit the outer lock.
  CommitElement(*one);

  // The counts remain the same since now the inner lock is determined to be
  // locked.
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 2);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            2);

  // Commit the inner lock.
  CommitElement(*two);

  // Both inner and outer locks should have committed.
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            1);

  // Commit the sibling lock.
  CommitElement(*three);

  // Both inner and outer locks should have committed.
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);
}

TEST_F(DisplayLockContextTest, ActivatableNotCountedAsBlocking) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    .container {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <body>
    <div id="activatable" class="container"></div>
    <div id="nonActivatable" class="container"></div>
    </body>
  )HTML");

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);

  auto* activatable = GetDocument().getElementById(AtomicString("activatable"));
  auto* non_activatable =
      GetDocument().getElementById(AtomicString("nonActivatable"));

  // Initial display lock context should be activatable, since nothing skipped
  // activation for it.
  EXPECT_TRUE(activatable->EnsureDisplayLockContext().IsActivatable(
      DisplayLockActivationReason::kAny));

  LockElement(*activatable, true);

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);
  EXPECT_TRUE(activatable->GetDisplayLockContext()->IsActivatable(
      DisplayLockActivationReason::kAny));

  LockElement(*non_activatable, false);

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 2);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            1);
  EXPECT_FALSE(non_activatable->GetDisplayLockContext()->IsActivatable(
      DisplayLockActivationReason::kAny));

  // Now commit the lock for |non_activatable|.
  CommitElement(*non_activatable);

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);

  // Re-acquire the lock for |activatable| again with the activatable flag.
  LockElement(*activatable, true);

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);
  EXPECT_TRUE(activatable->GetDisplayLockContext()->IsActivatable(
      DisplayLockActivationReason::kAny));
}

TEST_F(DisplayLockContextTest, ElementInTemplate) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    #child {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    #grandchild {
      color: blue;
    }
    #container {
      display: none;
    }
    </style>
    <body>
      <template id="template"><div id="child"><div id="grandchild">foo</div></div></template>
      <div id="container"></div>
    </body>
  )HTML");

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);

  auto* template_el = To<HTMLTemplateElement>(
      GetDocument().getElementById(AtomicString("template")));
  auto* child = To<Element>(template_el->content()->firstChild());
  EXPECT_FALSE(child->isConnected());

  // Try to lock an element in a template.
  LockElement(*child, false);

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);
  EXPECT_FALSE(child->GetDisplayLockContext());

  // Commit also works, but does nothing.
  CommitElement(*child);
  EXPECT_FALSE(child->GetDisplayLockContext());

  // Try to lock an element that was moved from a template to a document.
  auto* document_child =
      To<Element>(GetDocument().adoptNode(child, ASSERT_NO_EXCEPTION));
  auto* container = GetDocument().getElementById(AtomicString("container"));
  container->appendChild(document_child);

  LockElement(*document_child, false);

  // These should be 0, since container is display: none, so locking its child
  // is not visible to style.
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);
  ASSERT_FALSE(document_child->GetDisplayLockContext());

  container->setAttribute(html_names::kStyleAttr,
                          AtomicString("display: block;"));
  EXPECT_TRUE(container->NeedsStyleRecalc());
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            1);
  ASSERT_TRUE(document_child->GetDisplayLockContext());
  EXPECT_TRUE(document_child->GetDisplayLockContext()->IsLocked());

  document_child->setAttribute(
      html_names::kStyleAttr,
      AtomicString("content-visibility: hidden; color: red;"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(document_child->NeedsStyleRecalc());

  // Commit will unlock the element and update the style.
  document_child->setAttribute(html_names::kStyleAttr,
                               AtomicString("color: red;"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(document_child->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);

  EXPECT_FALSE(document_child->NeedsStyleRecalc());
  EXPECT_FALSE(document_child->ChildNeedsStyleRecalc());
  ASSERT_TRUE(document_child->GetComputedStyle());
  EXPECT_EQ(document_child->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()),
            Color::FromRGB(255, 0, 0));

  auto* grandchild = GetDocument().getElementById(AtomicString("grandchild"));
  EXPECT_FALSE(grandchild->NeedsStyleRecalc());
  EXPECT_FALSE(grandchild->ChildNeedsStyleRecalc());
  ASSERT_TRUE(grandchild->GetComputedStyle());
  EXPECT_EQ(grandchild->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()),
            Color::FromRGB(0, 0, 255));
}

TEST_F(DisplayLockContextTest, AncestorAllowedTouchAction) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="handler">
        <div id="descendant">
          <div id="locked">
            <div id="lockedchild"></div>
          </div>
        </div>
      </div>
    </div>
  )HTML");

  auto* ancestor_element =
      GetDocument().getElementById(AtomicString("ancestor"));
  auto* handler_element = GetDocument().getElementById(AtomicString("handler"));
  auto* descendant_element =
      GetDocument().getElementById(AtomicString("descendant"));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* lockedchild_element =
      GetDocument().getElementById(AtomicString("lockedchild"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* ancestor_object = ancestor_element->GetLayoutObject();
  auto* handler_object = handler_element->GetLayoutObject();
  auto* descendant_object = descendant_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();
  auto* lockedchild_object = lockedchild_element->GetLayoutObject();

  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*handler_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*lockedchild_object));

  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*lockedchild_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(handler_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(lockedchild_object->InsideBlockingTouchEventHandler());

  auto* callback = MakeGarbageCollected<DisplayLockEmptyEventListener>();
  handler_element->addEventListener(event_type_names::kTouchstart, callback);

  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_TRUE(EffectiveAllowedTouchActionChanged(*handler_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*lockedchild_object));

  EXPECT_TRUE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*lockedchild_object));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*handler_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*lockedchild_object));

  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*lockedchild_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(handler_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(descendant_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(locked_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(lockedchild_object->InsideBlockingTouchEventHandler());

  EXPECT_TRUE(
      IsContextDirtyForPrePaint(locked_object->GetDisplayLockContext()));
  EXPECT_FALSE(locked_object->ShouldCheckForPaintInvalidation());

  // Manually commit the lock so that we can verify which dirty bits get
  // propagated.
  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  EXPECT_FALSE(
      IsContextDirtyForPrePaint(locked_object->GetDisplayLockContext()));
  EXPECT_TRUE(locked_object->ShouldCheckForPaintInvalidation());

  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*handler_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_TRUE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*lockedchild_object));

  EXPECT_TRUE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_TRUE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));
  EXPECT_TRUE(DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*lockedchild_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(handler_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(descendant_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(locked_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(lockedchild_object->InsideBlockingTouchEventHandler());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*handler_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*lockedchild_object));

  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*lockedchild_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(handler_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(descendant_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(locked_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(lockedchild_object->InsideBlockingTouchEventHandler());
}

TEST_F(DisplayLockContextTest, DescendantAllowedTouchAction) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="descendant">
        <div id="locked">
          <div id="handler"></div>
        </div>
      </div>
    </div>
  )HTML");

  auto* ancestor_element =
      GetDocument().getElementById(AtomicString("ancestor"));
  auto* descendant_element =
      GetDocument().getElementById(AtomicString("descendant"));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* handler_element = GetDocument().getElementById(AtomicString("handler"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* ancestor_object = ancestor_element->GetLayoutObject();
  auto* descendant_object = descendant_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();
  auto* handler_object = handler_element->GetLayoutObject();

  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(handler_object->InsideBlockingTouchEventHandler());

  auto* callback = MakeGarbageCollected<DisplayLockEmptyEventListener>();
  handler_element->addEventListener(event_type_names::kTouchstart, callback);

  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_TRUE(EffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_TRUE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_TRUE(EffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_TRUE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(handler_object->InsideBlockingTouchEventHandler());

  // Do the same check again. For now, nothing is expected to change. However,
  // when we separate self and child layout, then some flags would be different.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_TRUE(EffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_TRUE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(handler_object->InsideBlockingTouchEventHandler());

  // Manually commit the lock so that we can verify which dirty bits get
  // propagated.
  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_TRUE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_TRUE(EffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_TRUE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_TRUE(DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_TRUE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(handler_object->InsideBlockingTouchEventHandler());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(EffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*ancestor_object));
  EXPECT_FALSE(
      DescendantEffectiveAllowedTouchActionChanged(*descendant_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*locked_object));
  EXPECT_FALSE(DescendantEffectiveAllowedTouchActionChanged(*handler_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingTouchEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingTouchEventHandler());
  EXPECT_TRUE(handler_object->InsideBlockingTouchEventHandler());
}

TEST_F(DisplayLockContextTest, AncestorWheelEventHandler) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="handler">
        <div id="descendant">
          <div id="locked">
            <div id="lockedchild"></div>
          </div>
        </div>
      </div>
    </div>
  )HTML");

  auto* ancestor_element =
      GetDocument().getElementById(AtomicString("ancestor"));
  auto* handler_element = GetDocument().getElementById(AtomicString("handler"));
  auto* descendant_element =
      GetDocument().getElementById(AtomicString("descendant"));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* lockedchild_element =
      GetDocument().getElementById(AtomicString("lockedchild"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* ancestor_object = ancestor_element->GetLayoutObject();
  auto* handler_object = handler_element->GetLayoutObject();
  auto* descendant_object = descendant_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();
  auto* lockedchild_object = lockedchild_element->GetLayoutObject();

  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*handler_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*lockedchild_object));

  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*handler_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*lockedchild_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(handler_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(lockedchild_object->InsideBlockingWheelEventHandler());

  auto* callback = MakeGarbageCollected<DisplayLockEmptyEventListener>();
  handler_element->addEventListener(event_type_names::kWheel, callback);

  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_TRUE(BlockingWheelEventHandlerChanged(*handler_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*lockedchild_object));

  EXPECT_TRUE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*handler_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*lockedchild_object));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*handler_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*lockedchild_object));

  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*handler_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*lockedchild_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(handler_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(descendant_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(locked_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(lockedchild_object->InsideBlockingWheelEventHandler());

  EXPECT_TRUE(
      IsContextDirtyForPrePaint(locked_object->GetDisplayLockContext()));
  EXPECT_FALSE(locked_object->ShouldCheckForPaintInvalidation());

  // Manually commit the lock so that we can verify which dirty bits get
  // propagated.
  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  EXPECT_FALSE(
      IsContextDirtyForPrePaint(locked_object->GetDisplayLockContext()));
  EXPECT_TRUE(locked_object->ShouldCheckForPaintInvalidation());

  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*handler_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_TRUE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*lockedchild_object));

  EXPECT_TRUE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_TRUE(DescendantBlockingWheelEventHandlerChanged(*handler_object));
  EXPECT_TRUE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*lockedchild_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(handler_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(descendant_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(locked_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(lockedchild_object->InsideBlockingWheelEventHandler());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*handler_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*lockedchild_object));

  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*handler_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*lockedchild_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(handler_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(descendant_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(locked_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(lockedchild_object->InsideBlockingWheelEventHandler());
}

TEST_F(DisplayLockContextTest, DescendantWheelEventHandler) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="descendant">
        <div id="locked">
          <div id="handler"></div>
        </div>
      </div>
    </div>
  )HTML");

  auto* ancestor_element =
      GetDocument().getElementById(AtomicString("ancestor"));
  auto* descendant_element =
      GetDocument().getElementById(AtomicString("descendant"));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* handler_element = GetDocument().getElementById(AtomicString("handler"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* ancestor_object = ancestor_element->GetLayoutObject();
  auto* descendant_object = descendant_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();
  auto* handler_object = handler_element->GetLayoutObject();

  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(handler_object->InsideBlockingWheelEventHandler());

  auto* callback = MakeGarbageCollected<DisplayLockEmptyEventListener>();
  handler_element->addEventListener(event_type_names::kWheel, callback);

  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_TRUE(BlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_TRUE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*handler_object));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_TRUE(BlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_TRUE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(handler_object->InsideBlockingWheelEventHandler());

  // Do the same check again. For now, nothing is expected to change. However,
  // when we separate self and child layout, then some flags would be different.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_TRUE(BlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_TRUE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(handler_object->InsideBlockingWheelEventHandler());

  // Manually commit the lock so that we can verify which dirty bits get
  // propagated.
  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_TRUE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_TRUE(BlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_TRUE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_TRUE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_TRUE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(handler_object->InsideBlockingWheelEventHandler());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(BlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*handler_object));

  EXPECT_FALSE(ancestor_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(descendant_object->InsideBlockingWheelEventHandler());
  EXPECT_FALSE(locked_object->InsideBlockingWheelEventHandler());
  EXPECT_TRUE(handler_object->InsideBlockingWheelEventHandler());
}

TEST_F(DisplayLockContextTest, DescendantNeedsPaintPropertyUpdateBlocked) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="descendant">
        <div id="locked">
          <div id="handler"></div>
        </div>
      </div>
    </div>
  )HTML");

  auto* ancestor_element =
      GetDocument().getElementById(AtomicString("ancestor"));
  auto* descendant_element =
      GetDocument().getElementById(AtomicString("descendant"));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* handler_element = GetDocument().getElementById(AtomicString("handler"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* ancestor_object = ancestor_element->GetLayoutObject();
  auto* descendant_object = descendant_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();
  auto* handler_object = handler_element->GetLayoutObject();

  EXPECT_FALSE(ancestor_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(descendant_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(locked_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(handler_object->NeedsPaintPropertyUpdate());

  EXPECT_FALSE(ancestor_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(descendant_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(locked_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(handler_object->DescendantNeedsPaintPropertyUpdate());

  handler_object->SetNeedsPaintPropertyUpdate();

  EXPECT_FALSE(ancestor_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(descendant_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(locked_object->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(handler_object->NeedsPaintPropertyUpdate());

  EXPECT_TRUE(ancestor_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_TRUE(descendant_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_TRUE(locked_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(handler_object->DescendantNeedsPaintPropertyUpdate());

  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(ancestor_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(descendant_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(locked_object->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(handler_object->NeedsPaintPropertyUpdate());

  EXPECT_FALSE(ancestor_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(descendant_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_TRUE(locked_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(handler_object->DescendantNeedsPaintPropertyUpdate());

  locked_object->SetShouldCheckForPaintInvalidationWithoutLayoutChange();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(ancestor_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(descendant_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(locked_object->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(handler_object->NeedsPaintPropertyUpdate());

  EXPECT_FALSE(ancestor_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(descendant_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_TRUE(locked_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(handler_object->DescendantNeedsPaintPropertyUpdate());

  // Manually commit the lock so that we can verify which dirty bits get
  // propagated.
  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  EXPECT_FALSE(ancestor_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(descendant_object->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(locked_object->NeedsPaintPropertyUpdate());
  EXPECT_TRUE(handler_object->NeedsPaintPropertyUpdate());

  EXPECT_TRUE(ancestor_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_TRUE(descendant_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_TRUE(locked_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(handler_object->DescendantNeedsPaintPropertyUpdate());

  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(ancestor_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(descendant_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(locked_object->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(handler_object->NeedsPaintPropertyUpdate());

  EXPECT_FALSE(ancestor_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(descendant_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(locked_object->DescendantNeedsPaintPropertyUpdate());
  EXPECT_FALSE(handler_object->DescendantNeedsPaintPropertyUpdate());
}

TEST_F(DisplayLockContextTest, PrePaintDirtyStatePropagatedAcrossOuterLock) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #outer, #inner { contain: strict; width: 100px; height: 100px; }
    </style>
    <div id="outer">
      <div id="inner"></div>
    </div>
  )HTML");

  auto* outer = GetDocument().getElementById(AtomicString("outer"));
  auto* inner = GetDocument().getElementById(AtomicString("inner"));

  // Lock #inner (activatable) and clear its compositing-flag re-arm, then
  // trigger a piercing subtree paint property update that stops at #inner.
  LockElement(*inner, true);
  {
    auto forced_scope = GetDocument()
                            .GetDisplayLockDocumentState()
                            .GetScopedForceActivatableLocks();
    UpdateAllLifecyclePhasesForTest();
  }
  GetDocument().body()->setAttribute(
      html_names::kStyleAttr, AtomicString("transform-style: preserve-3d"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(inner->GetLayoutObject()->SubtreePaintPropertyUpdateReasons(),
            static_cast<unsigned>(
                SubtreePaintPropertyUpdateReason::kPreviouslySkipped));

  // Lock #outer (non-activatable) and clear its compositing-flag re-arm, then
  // force activatable locks so #inner propagates its pre-paint dirty state
  // while #outer remains blocked.
  LockElement(*outer, false);
  {
    auto force_outer = GetScopedForcedUpdate(
        outer, DisplayLockContext::ForcedPhase::kPrePaint, true);
    UpdateAllLifecyclePhasesForTest();
  }
  {
    auto forced_scope = GetDocument()
                            .GetDisplayLockDocumentState()
                            .GetScopedForceActivatableLocks();
    UpdateAllLifecyclePhasesForTest();
  }

  // #outer must retain DescendantShouldCheckLayoutForPaintInvalidation() across
  // the blocked walk so that forcing #outer open during a context-less PrePaint
  // walk does not trip CheckTreeBuilderContextState DCHECKs on #inner.
  EXPECT_TRUE(outer->GetLayoutObject()
                  ->DescendantShouldCheckLayoutForPaintInvalidation());
  {
    auto force_outer = GetScopedForcedUpdate(
        outer, DisplayLockContext::ForcedPhase::kPrePaint, true);
    GetDocument().GetLayoutView()->MarkBlockingWheelEventHandlerChanged();
    UpdateAllLifecyclePhasesForTest();
  }
}

class DisplayLockContextRenderingTest : public RenderingTest {
 public:
  DisplayLockContextRenderingTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}

  void SetUp() override {
    EnableCompositing();
    RenderingTest::SetUp();
  }

  bool IsObservingLifecycle(DisplayLockContext* context) const {
    return context->is_registered_for_lifecycle_notifications_;
  }
  bool DescendantDependentFlagUpdateWasBlocked(
      DisplayLockContext* context) const {
    return context->needs_compositing_dependent_flag_update_;
  }
  void LockImmediate(DisplayLockContext* context) {
    context->SetRequestedState(EContentVisibility::kHidden);
  }
  void RunStartOfLifecycleTasks() {
    auto start_of_lifecycle_tasks =
        GetDocument().View()->TakeStartOfLifecycleTasksForTest();
    for (auto& task : start_of_lifecycle_tasks)
      std::move(task).Run();
  }
  DisplayLockUtilities::ScopedForcedUpdate GetScopedForcedUpdate(
      const Node* node,
      DisplayLockContext::ForcedPhase phase,
      bool include_self = false) {
    return DisplayLockUtilities::ScopedForcedUpdate(node, phase, include_self);
  }
};

TEST_F(DisplayLockContextRenderingTest, FrameDocumentRemovedWhileAcquire) {
  SetHtmlInnerHTML(R"HTML(
    <iframe id="frame"></iframe>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <style>
      div {
        contain: style layout;
      }
    </style>
    <div id="target"></target>
  )HTML");

  auto* target = ChildDocument().getElementById(AtomicString("target"));
  GetElementById("frame")->remove();

  LockImmediate(&target->EnsureDisplayLockContext());
}

TEST_F(DisplayLockContextRenderingTest,
       VisualOverflowCalculateOnChildPaintLayer) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .hidden { content-visibility: hidden }
      .paint_layer { contain: paint }
      .composited { will-change: transform }
    </style>
    <div id=lockable class=paint_layer>
      <div id=parent class=paint_layer>
        <div id=child class=paint_layer>
          <span>content</span>
          <span>content</span>
          <span>content</span>
        </div>
      </div>
    </div>
  )HTML");

  auto* parent = GetElementById("parent");
  auto* parent_box = parent->GetLayoutBoxModelObject();
  ASSERT_TRUE(parent_box);
  EXPECT_TRUE(parent_box->Layer());
  EXPECT_TRUE(parent_box->HasSelfPaintingLayer());

  // Lock the container.
  auto* lockable = GetElementById("lockable");
  lockable->classList().Add(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  auto* child_layer = GetPaintLayerByElementId("child");
  child_layer->SetNeedsVisualOverflowRecalc();
  EXPECT_TRUE(child_layer->NeedsVisualOverflowRecalc());

  // The following should not crash/DCHECK.
  UpdateAllLifecyclePhasesForTest();

  // Verify that the display lock knows that the descendant dependent flags
  // update was blocked.
  ASSERT_TRUE(lockable->GetDisplayLockContext());
  EXPECT_TRUE(DescendantDependentFlagUpdateWasBlocked(
      lockable->GetDisplayLockContext()));
  EXPECT_TRUE(child_layer->NeedsVisualOverflowRecalc());

  // After unlocking, we should process the pending visual overflow recalc.
  lockable->classList().Remove(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(child_layer->NeedsVisualOverflowRecalc());
}

TEST_F(DisplayLockContextRenderingTest, FloatChildLocked) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .hidden { content-visibility: hidden }
      #floating { float: left; width: 100px; height: 100px }
    </style>
    <div id=lockable style="width: 200px; height: 50px; position: absolute">
      <div id=floating></div>
    </div>
  )HTML");

  auto* lockable = GetElementById("lockable");
  auto* lockable_box = lockable->GetLayoutBox();
  auto* floating = GetElementById("floating");
  EXPECT_EQ(PhysicalRect(0, 0, 200, 100), lockable_box->VisualOverflowRect());
  EXPECT_EQ(PhysicalRect(0, 0, 200, 100),
            lockable_box->ScrollableOverflowRect());

  lockable->classList().Add(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  // Verify that the display lock knows that the descendant dependent flags
  // update was blocked.
  ASSERT_TRUE(lockable->GetDisplayLockContext());
  EXPECT_TRUE(DescendantDependentFlagUpdateWasBlocked(
      lockable->GetDisplayLockContext()));
  EXPECT_EQ(PhysicalRect(0, 0, 200, 50), lockable_box->VisualOverflowRect());
  EXPECT_EQ(PhysicalRect(0, 0, 200, 50),
            lockable_box->ScrollableOverflowRect());

  floating->setAttribute(html_names::kStyleAttr, AtomicString("height: 200px"));
  // The following should not crash/DCHECK.
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(lockable->GetDisplayLockContext());
  EXPECT_TRUE(DescendantDependentFlagUpdateWasBlocked(
      lockable->GetDisplayLockContext()));
  EXPECT_EQ(PhysicalRect(0, 0, 200, 50), lockable_box->VisualOverflowRect());
  EXPECT_EQ(PhysicalRect(0, 0, 200, 50),
            lockable_box->ScrollableOverflowRect());

  // After unlocking, we should process the pending visual overflow recalc.
  lockable->classList().Remove(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(PhysicalRect(0, 0, 200, 200), lockable_box->VisualOverflowRect());
  EXPECT_EQ(PhysicalRect(0, 0, 200, 200),
            lockable_box->ScrollableOverflowRect());
}

TEST_F(DisplayLockContextRenderingTest,
       VisualOverflowCalculateOnChildPaintLayerInForcedLock) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .hidden { content-visibility: hidden }
      .paint_layer { contain: paint }
      .composited { will-change: transform }
    </style>
    <div id=lockable class=paint_layer>
      <div id=parent class=paint_layer>
        <div id=child class=paint_layer>
          <span>content</span>
          <span>content</span>
          <span>content</span>
        </div>
      </div>
    </div>
  )HTML");

  auto* parent = GetElementById("parent");
  auto* parent_box = parent->GetLayoutBoxModelObject();
  ASSERT_TRUE(parent_box);
  EXPECT_TRUE(parent_box->Layer());
  EXPECT_TRUE(parent_box->HasSelfPaintingLayer());

  // Lock the container.
  auto* lockable = GetElementById("lockable");
  lockable->classList().Add(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  auto* child_layer = GetPaintLayerByElementId("child");
  child_layer->SetNeedsVisualOverflowRecalc();
  EXPECT_TRUE(child_layer->NeedsVisualOverflowRecalc());

  ASSERT_TRUE(lockable->GetDisplayLockContext());
  {
    auto scope = GetScopedForcedUpdate(
        lockable, DisplayLockContext::ForcedPhase::kPrePaint,
        true /* include self */);

    // The following should not crash/DCHECK.
    UpdateAllLifecyclePhasesForTest();
  }

  // Verify that the display lock doesn't keep extra state since the update was
  // processed.
  EXPECT_FALSE(DescendantDependentFlagUpdateWasBlocked(
      lockable->GetDisplayLockContext()));
  EXPECT_FALSE(child_layer->NeedsVisualOverflowRecalc());

  // After unlocking, we should not need to do any extra work.
  lockable->classList().Remove(AtomicString("hidden"));
  EXPECT_FALSE(child_layer->NeedsVisualOverflowRecalc());

  UpdateAllLifecyclePhasesForTest();
}

TEST_F(DisplayLockContextRenderingTest, ObjectsNeedingLayoutConsidersLocks) {
  SetHtmlInnerHTML(R"HTML(
    <div id=a>
      <div id=b>
        <div id=c></div>
        <div id=d></div>
      </div>
      <div id=e>
        <div id=f></div>
        <div id=g></div>
      </div>
    </div>
  )HTML");

  // Dirty all of the leaf nodes.
  auto dirty_all = [this]() {
    GetElementById("c")->GetLayoutObject()->SetNeedsLayout("test");
    GetElementById("d")->GetLayoutObject()->SetNeedsLayout("test");
    GetElementById("f")->GetLayoutObject()->SetNeedsLayout("test");
    GetElementById("g")->GetLayoutObject()->SetNeedsLayout("test");
  };

  unsigned dirty_count = 0;
  unsigned total_count = 0;
  bool is_subtree = false;

  dirty_all();
  GetDocument().View()->CountObjectsNeedingLayout(dirty_count, total_count,
                                                  is_subtree);
  // 7 divs + body + html + layout view
  EXPECT_EQ(dirty_count, 10u);
  EXPECT_EQ(total_count, 10u);

  GetElementById("e")->setAttribute(html_names::kStyleAttr,
                                    AtomicString("content-visibility: hidden"));
  UpdateAllLifecyclePhasesForTest();

  // Note that the dirty_all call propagate the dirty bit from the unlocked
  // subtree all the way up to the layout view, so everything on the way up is
  // dirtied.
  dirty_all();
  GetDocument().View()->CountObjectsNeedingLayout(dirty_count, total_count,
                                                  is_subtree);
  // Element with 2 children is locked, and it itself isn't dirty (just the
  // children are). So, 10 - 3 = 7
  EXPECT_EQ(dirty_count, 7u);
  // We still see the locked element, so the total is 8.
  EXPECT_EQ(total_count, 8u);

  GetElementById("a")->setAttribute(html_names::kStyleAttr,
                                    AtomicString("content-visibility: hidden"));
  UpdateAllLifecyclePhasesForTest();

  // Note that this dirty_all call is now not propagating the dirty bits at all,
  // since they are stopped at the top level div.
  dirty_all();
  GetDocument().View()->CountObjectsNeedingLayout(dirty_count, total_count,
                                                  is_subtree);
  // Top level element is locked and the dirty bits were not propagated, so we
  // expect 0 dirty elements. The total should be 4 ('a' + body + html + layout
  // view);
  EXPECT_EQ(dirty_count, 0u);
  EXPECT_EQ(total_count, 4u);
}

TEST_F(DisplayLockContextRenderingTest,
       PaintDirtyBitsNotPropagatedAcrossBoundary) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    .locked { content-visibility: hidden; }
    div { contain: paint; }
    </style>
    <div id=parent>
      <div id=lockable>
        <div id=child>
          <div id=grandchild></div>
        </div>
      </div>
    </div>
  )HTML");

  auto* parent = GetElementById("parent");
  auto* lockable = GetElementById("lockable");
  auto* child = GetElementById("child");
  auto* grandchild = GetElementById("grandchild");

  auto* parent_box = parent->GetLayoutBoxModelObject();
  auto* lockable_box = lockable->GetLayoutBoxModelObject();
  auto* child_box = child->GetLayoutBoxModelObject();
  auto* grandchild_box = grandchild->GetLayoutBoxModelObject();

  ASSERT_TRUE(parent_box);
  ASSERT_TRUE(lockable_box);
  ASSERT_TRUE(child_box);
  ASSERT_TRUE(grandchild_box);

  ASSERT_TRUE(parent_box->HasSelfPaintingLayer());
  ASSERT_TRUE(lockable_box->HasSelfPaintingLayer());
  ASSERT_TRUE(child_box->HasSelfPaintingLayer());
  ASSERT_TRUE(grandchild_box->HasSelfPaintingLayer());

  auto* parent_layer = parent_box->Layer();
  auto* lockable_layer = lockable_box->Layer();
  auto* child_layer = child_box->Layer();
  auto* grandchild_layer = grandchild_box->Layer();

  EXPECT_FALSE(parent_layer->SelfOrDescendantNeedsRepaint());
  EXPECT_FALSE(lockable_layer->SelfOrDescendantNeedsRepaint());
  EXPECT_FALSE(child_layer->SelfOrDescendantNeedsRepaint());
  EXPECT_FALSE(grandchild_layer->SelfOrDescendantNeedsRepaint());

  lockable->classList().Add(AtomicString("locked"));
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Lockable layer needs repainting after locking.
  EXPECT_FALSE(parent_layer->SelfNeedsRepaint());
  EXPECT_TRUE(lockable_layer->SelfNeedsRepaint());
  EXPECT_FALSE(child_layer->SelfNeedsRepaint());
  EXPECT_FALSE(grandchild_layer->SelfNeedsRepaint());

  // Breadcrumbs are set from the lockable layer.
  EXPECT_TRUE(parent_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(lockable_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(child_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(grandchild_layer->DescendantNeedsRepaint());

  UpdateAllLifecyclePhasesForTest();

  // Everything is clean.
  EXPECT_FALSE(parent_layer->SelfNeedsRepaint());
  EXPECT_FALSE(lockable_layer->SelfNeedsRepaint());
  EXPECT_FALSE(child_layer->SelfNeedsRepaint());
  EXPECT_FALSE(grandchild_layer->SelfNeedsRepaint());

  // Breadcrumbs are clean as well.
  EXPECT_FALSE(parent_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(lockable_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(child_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(grandchild_layer->DescendantNeedsRepaint());

  grandchild_layer->SetNeedsRepaint();

  // Grandchild needs repaint, so everything else should be clean.
  EXPECT_FALSE(parent_layer->SelfNeedsRepaint());
  EXPECT_FALSE(lockable_layer->SelfNeedsRepaint());
  EXPECT_FALSE(child_layer->SelfNeedsRepaint());
  EXPECT_TRUE(grandchild_layer->SelfNeedsRepaint());

  // Breadcrumbs are set from the lockable layer but are stopped at the locked
  // boundary.
  EXPECT_FALSE(parent_layer->DescendantNeedsRepaint());
  EXPECT_TRUE(lockable_layer->DescendantNeedsRepaint());
  EXPECT_TRUE(child_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(grandchild_layer->DescendantNeedsRepaint());

  // Updating the lifecycle does not clean the dirty bits.
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(parent_layer->SelfNeedsRepaint());
  EXPECT_FALSE(lockable_layer->SelfNeedsRepaint());
  EXPECT_FALSE(child_layer->SelfNeedsRepaint());
  EXPECT_TRUE(grandchild_layer->SelfNeedsRepaint());

  EXPECT_FALSE(parent_layer->DescendantNeedsRepaint());
  EXPECT_TRUE(lockable_layer->DescendantNeedsRepaint());
  EXPECT_TRUE(child_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(grandchild_layer->DescendantNeedsRepaint());

  // Unlocking causes lockable to repaint itself.
  lockable->classList().Remove(AtomicString("locked"));
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  EXPECT_FALSE(parent_layer->SelfNeedsRepaint());
  EXPECT_TRUE(lockable_layer->SelfNeedsRepaint());
  EXPECT_FALSE(child_layer->SelfNeedsRepaint());
  EXPECT_TRUE(grandchild_layer->SelfNeedsRepaint());

  EXPECT_TRUE(parent_layer->DescendantNeedsRepaint());
  EXPECT_TRUE(lockable_layer->DescendantNeedsRepaint());
  EXPECT_TRUE(child_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(grandchild_layer->DescendantNeedsRepaint());

  UpdateAllLifecyclePhasesForTest();

  // Everything should be clean.
  EXPECT_FALSE(parent_layer->SelfNeedsRepaint());
  EXPECT_FALSE(lockable_layer->SelfNeedsRepaint());
  EXPECT_FALSE(child_layer->SelfNeedsRepaint());
  EXPECT_FALSE(grandchild_layer->SelfNeedsRepaint());

  // Breadcrumbs are clean as well.
  EXPECT_FALSE(parent_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(lockable_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(child_layer->DescendantNeedsRepaint());
  EXPECT_FALSE(grandchild_layer->DescendantNeedsRepaint());
}

TEST_F(DisplayLockContextRenderingTest,
       NestedLockDoesNotInvalidateOnHideOrShow) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .auto { content-visibility: auto; }
      .hidden { content-visibility: hidden; }
      .item { height: 10px; }
      /* this is important to not invalidate layout when we hide the element! */
      #outer { contain: style layout; }
    </style>
    <div id=outer>
      <div id=unrelated>
        <div id=inner class=auto>Content</div>
      </div>
    </div>
  )HTML");

  auto* inner_element = GetElementById("inner");
  auto* unrelated_element = GetElementById("unrelated");
  auto* outer_element = GetElementById("outer");

  // Ensure that the visibility switch happens. This would also clear the
  // layout.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(outer_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(outer_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->SelfNeedsFullLayout());

  // Verify lock state.
  auto* inner_context = inner_element->GetDisplayLockContext();
  ASSERT_TRUE(inner_context);
  EXPECT_FALSE(inner_context->IsLocked());

  // Lock outer.
  outer_element->setAttribute(html_names::kClassAttr, AtomicString("hidden"));
  // Ensure the lock processes (but don't run intersection observation tasks
  // yet).
  UpdateAllLifecyclePhasesForTest();

  // Verify the lock exists.
  auto* outer_context = outer_element->GetDisplayLockContext();
  ASSERT_TRUE(outer_context);
  EXPECT_TRUE(outer_context->IsLocked());

  // Everything should be layout clean.
  EXPECT_FALSE(outer_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(outer_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->SelfNeedsFullLayout());

  // Inner context should not be observing the lifecycle.
  EXPECT_FALSE(IsObservingLifecycle(inner_context));

  // Process any visibility changes.
  RunStartOfLifecycleTasks();

  // Run the following checks a few times since we should be observing
  // lifecycle.
  for (int i = 0; i < 3; ++i) {
    // It shouldn't change the fact that we're layout clean.
    EXPECT_FALSE(outer_element->GetLayoutObject()->NeedsLayout());
    EXPECT_FALSE(outer_element->GetLayoutObject()->SelfNeedsFullLayout());
    EXPECT_FALSE(unrelated_element->GetLayoutObject()->NeedsLayout());
    EXPECT_FALSE(unrelated_element->GetLayoutObject()->SelfNeedsFullLayout());
    EXPECT_FALSE(inner_element->GetLayoutObject()->NeedsLayout());
    EXPECT_FALSE(inner_element->GetLayoutObject()->SelfNeedsFullLayout());

    // Because we skipped hiding the element, inner_context should be observing
    // lifecycle.
    EXPECT_TRUE(IsObservingLifecycle(inner_context));

    UpdateAllLifecyclePhasesForTest();
  }

  // Unlock outer.
  outer_element->setAttribute(html_names::kClassAttr, g_empty_atom);
  // Ensure the lock processes (but don't run intersection observation tasks
  // yet).
  UpdateAllLifecyclePhasesForTest();

  // Note that although we're not nested, we're still observing the lifecycle
  // because we don't yet know whether we should or should not hide and we only
  // make this decision _before_ the lifecycle actually unlocked outer.
  EXPECT_TRUE(IsObservingLifecycle(inner_context));

  // Verify the lock is gone.
  EXPECT_FALSE(outer_context->IsLocked());

  // Everything should be layout clean.
  EXPECT_FALSE(outer_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(outer_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->SelfNeedsFullLayout());

  // Process visibility changes.
  RunStartOfLifecycleTasks();

  // We now should know we're visible and so we're not observing the lifecycle.
  EXPECT_FALSE(IsObservingLifecycle(inner_context));

  // Also we should still be activated and unlocked.
  EXPECT_FALSE(inner_context->IsLocked());

  // Everything should be layout clean.
  EXPECT_FALSE(outer_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(outer_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->SelfNeedsFullLayout());
}

TEST_F(DisplayLockContextRenderingTest, NestedLockDoesHideWhenItIsOffscreen) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .auto { content-visibility: auto; }
      .hidden { content-visibility: hidden; }
      .item { height: 10px; }
      /* this is important to not invalidate layout when we hide the element! */
      #outer { contain: style layout; }
      .spacer { height: 10000px; }
    </style>
    <div id=future_spacer></div>
    <div id=outer>
      <div id=unrelated>
        <div id=inner class=auto>Content</div>
      </div>
    </div>
  )HTML");

  auto* inner_element = GetElementById("inner");
  auto* unrelated_element = GetElementById("unrelated");
  auto* outer_element = GetElementById("outer");

  // Ensure that the visibility switch happens. This would also clear the
  // layout.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(outer_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(outer_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->SelfNeedsFullLayout());

  // Verify lock state.
  auto* inner_context = inner_element->GetDisplayLockContext();
  ASSERT_TRUE(inner_context);
  EXPECT_FALSE(inner_context->IsLocked());

  // Lock outer.
  outer_element->setAttribute(html_names::kClassAttr, AtomicString("hidden"));
  // Ensure the lock processes (but don't run intersection observation tasks
  // yet).
  UpdateAllLifecyclePhasesForTest();

  // Verify the lock exists.
  auto* outer_context = outer_element->GetDisplayLockContext();
  ASSERT_TRUE(outer_context);
  EXPECT_TRUE(outer_context->IsLocked());

  // Everything should be layout clean.
  EXPECT_FALSE(outer_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(outer_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->SelfNeedsFullLayout());

  // Inner context should not be observing the lifecycle.
  EXPECT_FALSE(IsObservingLifecycle(inner_context));

  // Process any visibility changes.
  RunStartOfLifecycleTasks();

  // It shouldn't change the fact that we're layout clean.
  EXPECT_FALSE(outer_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(outer_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->SelfNeedsFullLayout());

  // Let future spacer become a real spacer!
  GetElementById("future_spacer")
      ->setAttribute(html_names::kClassAttr, AtomicString("spacer"));

  UpdateAllLifecyclePhasesForTest();

  // Because we skipped hiding the element, inner_context should be observing
  // lifecycle.
  EXPECT_TRUE(IsObservingLifecycle(inner_context));

  // Unlock outer.
  outer_element->setAttribute(html_names::kClassAttr, g_empty_atom);
  // Ensure the lock processes (but don't run intersection observation tasks
  // yet).
  UpdateAllLifecyclePhasesForTest();

  // Note that although we're not nested, we're still observing the lifecycle
  // because we don't yet know whether we should or should not hide and we only
  // make this decision _before_ the lifecycle actually unlocked outer.
  EXPECT_TRUE(IsObservingLifecycle(inner_context));

  // Verify the lock is gone.
  EXPECT_FALSE(outer_context->IsLocked());

  // Everything should be layout clean.
  EXPECT_FALSE(outer_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(outer_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->SelfNeedsFullLayout());

  // Process any visibility changes.
  RunStartOfLifecycleTasks();

  // We're still invisible, and we don't know that we're not nested so we're
  // still observing the lifecycle.
  EXPECT_TRUE(IsObservingLifecycle(inner_context));

  // We're unlocked for now.
  EXPECT_FALSE(inner_context->IsLocked());

  // Everything should be layout clean.
  EXPECT_FALSE(outer_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(outer_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(unrelated_element->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(inner_element->GetLayoutObject()->SelfNeedsFullLayout());

  UpdateAllLifecyclePhasesForTest();

  // We figured out that we're actually invisible so no need to observe the
  // lifecycle.
  EXPECT_FALSE(IsObservingLifecycle(inner_context));

  // We're locked.
  EXPECT_TRUE(inner_context->IsLocked());
}

TEST_F(DisplayLockContextRenderingTest,
       LockedCanvasWithFallbackHasFocusableStyle) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .auto { content-visibility: auto; }
      .spacer { height: 3000px; }
    </style>
    <div class=spacer></div>
    <div class=auto>
      <canvas>
        <div id=target tabindex=0></div>
      </canvas>
    </div>
  )HTML");

  auto* target = GetElementById("target");
  EXPECT_TRUE(target->IsFocusable());
}

TEST_F(DisplayLockContextRenderingTest, ForcedUnlockBookkeeping) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .hidden { content-visibility: hidden; }
      .inline { display: inline; }
    </style>
    <div id=target class=hidden></div>
  )HTML");

  auto* target = GetElementById("target");
  auto* context = target->GetDisplayLockContext();

  ASSERT_TRUE(context);
  EXPECT_TRUE(context->IsLocked());
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);

  target->classList().Add(AtomicString("inline"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(context->IsLocked());
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
}

TEST_F(DisplayLockContextRenderingTest, LayoutRootIsSkippedIfLocked) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .hidden { content-visibility: hidden; }
      .contained { contain: strict; }
      .positioned { position: absolute; top: 0; left: 0; }
    </style>
    <div id=hide>
      <div class=contained>
        <div id=new_parent class="contained positioned">
          <div>
            <div id=target></div>
          </div>
        </div>
      </div>
    </div>
  )HTML");

  // Lock an ancestor.
  auto* hide = GetElementById("hide");
  hide->classList().Add(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  auto* target = GetElementById("target");
  auto* new_parent = GetElementById("new_parent");

  // Reparent elements which will invalidate layout without needing to process
  // style (which is blocked by the display-lock).
  new_parent->appendChild(target);

  // Note that we don't check target here, since it doesn't have a layout object
  // after being re-parented.
  EXPECT_TRUE(new_parent->GetLayoutObject()->NeedsLayout());

  // Updating the lifecycle should not update new_parent, since it is in a
  // locked subtree.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(new_parent->GetLayoutObject()->NeedsLayout());

  // Unlocking and updating should update everything.
  hide->classList().Remove(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(hide->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(target->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(new_parent->GetLayoutObject()->NeedsLayout());
}

TEST_F(DisplayLockContextRenderingTest,
       LayoutRootIsProcessedIfLockedAndForced) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .hidden { content-visibility: hidden; }
      .contained { contain: strict; }
      .positioned { position: absolute; top: 0; left: 0; }
    </style>
    <div id=hide>
      <div class=contained>
        <div id=new_parent class="contained positioned">
          <div>
            <div id=target></div>
          </div>
        </div>
      </div>
    </div>
  )HTML");

  // Lock an ancestor.
  auto* hide = GetElementById("hide");
  hide->classList().Add(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  auto* target = GetElementById("target");
  auto* new_parent = GetElementById("new_parent");

  // Reparent elements which will invalidate layout without needing to process
  // style (which is blocked by the display-lock).
  new_parent->appendChild(target);

  // Note that we don't check target here, since it doesn't have a layout object
  // after being re-parented.
  EXPECT_TRUE(new_parent->GetLayoutObject()->NeedsLayout());

  {
    auto scope =
        GetScopedForcedUpdate(hide, DisplayLockContext::ForcedPhase::kLayout,
                              true /* include self */);

    // Updating the lifecycle should update target and new_parent, since it is
    // in a locked but forced subtree.
    UpdateAllLifecyclePhasesForTest();
    EXPECT_FALSE(target->GetLayoutObject()->NeedsLayout());
    EXPECT_FALSE(new_parent->GetLayoutObject()->NeedsLayout());
  }

  // Unlocking and updating should update everything.
  hide->classList().Remove(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(hide->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(target->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(new_parent->GetLayoutObject()->NeedsLayout());
}

TEST_F(DisplayLockContextRenderingTest, ContainStrictChild) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .hidden { content-visibility: hidden; }
      .contained { contain: strict; }
      #target { backface-visibility: hidden; }
    </style>
    <div id=hide>
      <div id=container class=contained>
        <div id=target></div>
      </div>
    </div>
  )HTML");

  // Lock an ancestor.
  auto* hide = GetElementById("hide");
  hide->classList().Add(AtomicString("hidden"));

  // This should not DCHECK.
  UpdateAllLifecyclePhasesForTest();

  hide->classList().Remove(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(DisplayLockContextRenderingTest, UseCounter) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .auto { content-visibility: auto; }
      .hidden { content-visibility: hidden; }
    </style>
    <div id=e1></div>
    <div id=e2></div>
  )HTML");

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kContentVisibilityAuto));
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kContentVisibilityHidden));

  GetElementById("e1")->classList().Add(AtomicString("auto"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kContentVisibilityAuto));
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kContentVisibilityHidden));

  GetElementById("e2")->classList().Add(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kContentVisibilityAuto));
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kContentVisibilityHidden));
}

TEST_F(DisplayLockContextRenderingTest,
       NeedsLayoutTreeUpdateForNodeRespectsForcedLocks) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .hidden { content-visibility: hidden; }
      .contained { contain: strict; }
      .backface_hidden { backface-visibility: hidden; }
    </style>
    <div id=hide>
      <div id=container class=contained>
        <div id=target></div>
      </div>
    </div>
  )HTML");

  // Lock an ancestor.
  auto* hide = GetElementById("hide");
  hide->classList().Add(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  auto* target = GetElementById("target");
  target->classList().Add(AtomicString("backface_hidden"));

  auto scope =
      GetScopedForcedUpdate(hide, DisplayLockContext::ForcedPhase::kPrePaint,
                            true /* include self */);
  EXPECT_TRUE(GetDocument().NeedsLayoutTreeUpdateForNode(*target));
}

TEST_F(DisplayLockContextRenderingTest, InnerScrollerAutoVisibilityMargin) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .auto { content-visibility: auto; }
      #scroller { height: 300px; overflow: scroll }
      #target { height: 10px; width: 10px; }
      .spacer { height: 3000px }
    </style>
    <div id=scroller>
      <div class=spacer></div>
      <div id=target class=auto></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  auto* target = GetElementById("target");
  ASSERT_TRUE(target->GetDisplayLockContext());
  EXPECT_TRUE(target->GetDisplayLockContext()->IsLocked());

  auto* scroller = GetElementById("scroller");
  // 2600 is spacer (3000) minus scroller height (300) minus 100 for some extra
  // padding.
  scroller->setScrollTop(2600);
  UpdateAllLifecyclePhasesForTest();

  // Since the intersection observation is delivered on the next frame, run
  // another lifecycle.
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(target->GetDisplayLockContext()->IsLocked());
}

TEST_F(DisplayLockContextRenderingTest,
       AutoReachesStableStateOnContentSmallerThanLockedSize) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .spacer { height: 20000px; }
      .auto {
        content-visibility: auto;
        contain-intrinsic-size: 1px 20000px;
      }
      .auto > div {
        height: 3000px;
      }
    </style>

    <div class=spacer></div>
    <div id=e1 class=auto><div>content</div></div>
    <div id=e2 class=auto><div>content</div></div>
    <div class=spacer></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  GetDocument().scrollingElement()->setScrollTop(29000);

  Element* element = GetElementById("e1");

  // Note that this test also unlock/relocks #e2 but we only care about #e1
  // settling into a steady state.

  // Initially we start with locked in the viewport.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollTop(), 29000.);

  // It gets unlocked because it's in the viewport.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollTop(), 29000.);

  // By unlocking it, it shrinks so next time it gets relocked.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollTop(), 29000.);

  // However, because c-v auto implies c-i-s auto when relocking it doesn't
  // grow anymore and this is a stable state.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollTop(), 29000.);
}

TEST_F(DisplayLockContextRenderingTest,
       AutoReachesStableStateOnContentSmallerThanLockedSizeInLtr) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      body { writing-mode: vertical-lr }
      .spacer { block-size: 20000px; }
      .auto {
        content-visibility: auto;
        contain-intrinsic-size: 20000px 1px;
      }
      .auto > div {
        block-size: 3000px;
      }
    </style>

    <div class=spacer></div>
    <div id=e1 class=auto><div>content</div></div>
    <div id=e2 class=auto><div>content</div></div>
    <div class=spacer></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  GetDocument().scrollingElement()->setScrollLeft(29000);

  Element* element = GetElementById("e1");

  // Note that this test also unlock/relocks #e2 but we only care about #e1
  // settling into a steady state.

  // Initially we start with locked in the viewport.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollLeft(), 29000.);

  // It gets unlocked because it's in the viewport.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollLeft(), 29000.);

  // By unlocking it, it shrinks so next time it gets relocked.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollLeft(), 29000.);

  // Because c-v auto implies c-i-s auto, the element doesn't grow again so this
  // is a stable state.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollLeft(), 29000.);
}

TEST_F(DisplayLockContextRenderingTest,
       AutoReachesStableStateOnContentSmallerThanLockedSizeInRtl) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      body { writing-mode: vertical-rl }
      .spacer { block-size: 20000px; }
      .auto {
        content-visibility: auto;
        contain-intrinsic-size: 20000px 1px;
      }
      .auto > div {
        block-size: 3000px;
      }
    </style>

    <div class=spacer></div>
    <div id=e1 class=auto><div>content</div></div>
    <div id=e2 class=auto><div>content</div></div>
    <div class=spacer></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  GetDocument().scrollingElement()->setScrollLeft(-29000);

  Element* element = GetElementById("e1");

  // Note that this test also unlock/relocks #e2 but we only care about #e1
  // settling into a steady state.

  // Initially we start with locked in the viewport.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollLeft(), -29000.);

  // It gets unlocked because it's in the viewport.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollLeft(), -29000.);

  // By unlocking it, it shrinks so next time it gets relocked.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollLeft(), -29000.);

  // Because c-v auto implies c-i-s auto, this is a stable state.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().scrollingElement()->scrollLeft(), -29000.);
}

TEST_F(DisplayLockContextRenderingTest, FirstAutoFramePaintsInViewport) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .spacer { height: 10000px }
      .auto {
        content-visibility: auto;
        contain-intrinsic-size: 1px 200px;
      }
      .auto > div { height: 100px }
    </style>

    <div id=visible><div>content</div></div>
    <div class=spacer></div>
    <div id=hidden><div>content</div></div>
  )HTML");

  auto* visible = GetElementById("visible");
  auto* hidden = GetElementById("hidden");

  visible->classList().Add(AtomicString("auto"));
  hidden->classList().Add(AtomicString("auto"));

  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(visible->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(hidden->GetDisplayLockContext()->IsLocked());

  EXPECT_FALSE(visible->GetLayoutObject()->SelfNeedsFullLayout());
  EXPECT_FALSE(hidden->GetLayoutObject()->SelfNeedsFullLayout());

  auto* visible_rect = visible->GetBoundingClientRect();
  auto* hidden_rect = hidden->GetBoundingClientRect();

  EXPECT_FLOAT_EQ(visible_rect->height(), 100);
  EXPECT_FLOAT_EQ(hidden_rect->height(), 200);
}

TEST_F(DisplayLockContextRenderingTest,
       HadIntersectionNotificationsResetsWhenConnected) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .auto { content-visibility: auto; }
    </style>
    <div id=target class=auto></div>
  )HTML");

  auto* element = GetElementById("target");
  auto* context = element->GetDisplayLockContext();
  ASSERT_TRUE(context);
  test::RunPendingTasks();

  EXPECT_TRUE(context->HadAnyViewportIntersectionNotifications());

  element->remove();
  GetDocument().body()->AppendChild(element);

  EXPECT_FALSE(context->HadAnyViewportIntersectionNotifications());

  UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();

  EXPECT_TRUE(context->HadAnyViewportIntersectionNotifications());
}

TEST_F(DisplayLockContextTest, PrintingUnlocksAutoLocks) {
  ResizeAndFocus();

  SetHtmlInnerHTML(R"HTML(
    <style>
    .spacer { height: 30000px; }
    .auto { content-visibility: auto; }
    </style>
    <div class=spacer></div>
    <div id=target class=auto>
      <div id=nested class=auto></div>
    </div>
  )HTML");

  auto* target = GetDocument().getElementById(AtomicString("target"));
  auto* nested = GetDocument().getElementById(AtomicString("nested"));
  ASSERT_TRUE(target->GetDisplayLockContext());
  EXPECT_TRUE(target->GetDisplayLockContext()->IsLocked());
  // Nested should not have a display lock since we would have skipped style.
  EXPECT_FALSE(nested->GetDisplayLockContext());

  {
    // Create a paint preview scope.
    Document::PaintPreviewScope scope(GetDocument(), Document::kPaintingPreview,
                                      /*allow_scrollbars=*/false);
    UpdateAllLifecyclePhasesForTest();

    EXPECT_FALSE(target->GetDisplayLockContext()->IsLocked());
    // Nested should have created a context...
    ASSERT_TRUE(nested->GetDisplayLockContext());
    // ... but it should be unlocked.
    EXPECT_FALSE(nested->GetDisplayLockContext()->IsLocked());
  }

  EXPECT_TRUE(target->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(nested->GetDisplayLockContext()->IsLocked());
}

TEST_F(DisplayLockContextTest, CullRectUpdate) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    #clip {
      width: 100px;
      height: 100px;
      overflow: hidden;
    }
    #container {
      width: 300px;
      height: 300px;
      contain: paint layout;
    }
    .locked {
      content-visibility: hidden;
    }
    </style>
    <div id="clip">
      <div id="container"
           style="width: 300px; height: 300px; contain: paint layout">
        <div id="target" style="position: relative"></div>
      </div>
    </div>
  )HTML");

  // Check if the result is correct if we update the contents.
  auto* container = GetDocument().getElementById(AtomicString("container"));
  auto* target =
      GetDocument().getElementById(AtomicString("target"))->GetLayoutBox();
  EXPECT_EQ(gfx::Rect(0, 0, 100, 100),
            target->FirstFragment().GetCullRect().Rect());

  container->classList().Add(AtomicString("locked"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(gfx::Rect(0, 0, 100, 100),
            target->FirstFragment().GetCullRect().Rect());

  GetDocument()
      .getElementById(AtomicString("clip"))
      ->setAttribute(html_names::kStyleAttr, AtomicString("width: 200px"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(gfx::Rect(0, 0, 100, 100),
            target->FirstFragment().GetCullRect().Rect());

  container->classList().Remove(AtomicString("locked"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(gfx::Rect(0, 0, 200, 100),
            target->FirstFragment().GetCullRect().Rect());
}

TEST_F(DisplayLockContextTest, DisconnectedElementIsUnlocked) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    .locked { content-visibility: hidden; }
    </style>
    <div id="container" class="locked"></div>
  )HTML");

  // Check if the result is correct if we update the contents.
  auto* container = GetDocument().getElementById(AtomicString("container"));
  auto* context = container->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_TRUE(context->IsLocked());
  EXPECT_EQ(context->GetState(), EContentVisibility::kHidden);

  container->remove();

  EXPECT_FALSE(container->GetComputedStyle());
  EXPECT_FALSE(context->IsLocked());
  EXPECT_EQ(context->GetState(), EContentVisibility::kVisible);
}

TEST_F(DisplayLockContextTest, ConnectedElementDefersSubtreeChecks) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
    .spacer { height: 3000px; }
    .locked { content-visibility: auto; }
    </style>
    <div id="s1" class="spacer">first spacer</div>
    <div id="s2" class="spacer">second spacer</div>
    <div id="locked" class="locked">locked container</div>
  )HTML");

  auto* locked = GetDocument().getElementById(AtomicString("locked"));
  auto* context = locked->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_TRUE(context->IsLocked());

  auto* range = GetDocument().createRange();
  range->setStart(
      GetDocument().getElementById(AtomicString("s1"))->firstChild(), 0);
  range->setEnd(GetDocument().getElementById(AtomicString("s2"))->firstChild(),
                5);

  Selection().SetSelection(SelectionInDomTree::Builder()
                               .SetBaseAndExtent(EphemeralRange(range))
                               .Build(),
                           SetSelectionOptions());

  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(HasSelection(context));

  GetDocument().body()->insertBefore(
      locked, GetDocument().getElementById(AtomicString("s2")));

  EXPECT_FALSE(HasSelection(context));

  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(HasSelection(context));
}

TEST_F(DisplayLockContextTest, BlockedReattachOfSlotted) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <style>
          slot { display: block; }
          .locked {
            content-visibility: hidden;
          }
        </style>
        <slot id="slot"></slot>
      </template>
      <span id="slotted"></span>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* slotted = GetDocument().getElementById(AtomicString("slotted"));
  auto* slot = host->GetShadowRoot()->getElementById(AtomicString("slot"));

  EXPECT_TRUE(slot->GetLayoutObject());

  slot->classList().Add(AtomicString("locked"));
  GetDocument().documentElement()->SetForceReattachLayoutTree();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(slotted->GetLayoutObject());
}

TEST_F(DisplayLockContextTest, BlockedReattachOfShadowTree) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      .locked { content-visibility: hidden; }
    </style>
    <div id="host">
      <template shadowrootmode="open">
        <span id="span"></span>
      </template>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* span = host->GetShadowRoot()->getElementById(AtomicString("span"));

  ASSERT_TRUE(host->GetLayoutObject());
  EXPECT_TRUE(span->GetLayoutObject());

  host->classList().Add(AtomicString("locked"));
  GetDocument().documentElement()->SetForceReattachLayoutTree();
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(host->GetLayoutObject());
  EXPECT_FALSE(span->GetLayoutObject());
}

TEST_F(DisplayLockContextTest, BlockedReattachOfPseudoElements) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #locked::before { content: "X"; }
      .locked { content-visibility: hidden; }
    </style>
    <div id="locked"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* locked = GetDocument().getElementById(AtomicString("locked"));

  ASSERT_TRUE(locked->GetLayoutObject());
  ASSERT_TRUE(locked->GetPseudoElement(kPseudoIdBefore));
  EXPECT_TRUE(locked->GetPseudoElement(kPseudoIdBefore)->GetLayoutObject());

  locked->classList().Add(AtomicString("locked"));
  GetDocument().documentElement()->SetForceReattachLayoutTree();
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(locked->GetLayoutObject());
  ASSERT_TRUE(locked->GetPseudoElement(kPseudoIdBefore));
  EXPECT_FALSE(locked->GetPseudoElement(kPseudoIdBefore)->GetLayoutObject());
}

TEST_F(DisplayLockContextTest, BlockedReattachWhitespaceSibling) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #locked { display: inline-block; }
      .locked { content-visibility: hidden; }
    </style>
    <span id="locked"><span>X</span></span> <span>X</span>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* locked = GetDocument().getElementById(AtomicString("locked"));

  EXPECT_TRUE(locked->GetLayoutObject());
  EXPECT_TRUE(locked->firstChild()->GetLayoutObject());
  EXPECT_TRUE(locked->firstChild()->firstChild()->GetLayoutObject());
  EXPECT_TRUE(locked->nextSibling()->GetLayoutObject());
  EXPECT_TRUE(locked->nextSibling()->nextSibling()->GetLayoutObject());

  locked->classList().Add(AtomicString("locked"));
  GetDocument().documentElement()->SetForceReattachLayoutTree();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(locked->GetLayoutObject());
  EXPECT_FALSE(locked->firstChild()->GetLayoutObject());
  EXPECT_FALSE(locked->firstChild()->firstChild()->GetLayoutObject());
  EXPECT_TRUE(locked->nextSibling()->GetLayoutObject());
  EXPECT_TRUE(locked->nextSibling()->nextSibling()->GetLayoutObject());
}

TEST_F(DisplayLockContextTest, ReattachPropagationBlockedByDisplayLock) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #locked { content-visibility: hidden; }
    </style>
    <div id=parent>
      <div id=locked>
        <div id=child>
          <div id=grandchild></div>
        </div>
      </div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* locked = GetDocument().getElementById(AtomicString("locked"));
  auto* grandchild = GetDocument().getElementById(AtomicString("grandchild"));
  auto* parent = GetDocument().getElementById(AtomicString("parent"));

  // Force update all layout objects
  grandchild->GetBoundingClientRect();

  ASSERT_TRUE(locked->GetLayoutObject());
  ASSERT_TRUE(grandchild->GetLayoutObject());
  ASSERT_TRUE(parent->GetLayoutObject());

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  grandchild->SetNeedsReattachLayoutTree();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);

  EXPECT_TRUE(locked->ChildNeedsReattachLayoutTree());
  EXPECT_TRUE(grandchild->NeedsReattachLayoutTree());
  EXPECT_FALSE(parent->ChildNeedsReattachLayoutTree());

  EXPECT_FALSE(GetDocument().GetStyleEngine().NeedsLayoutTreeRebuild());

  auto scope = GetScopedForcedUpdate(
      grandchild, DisplayLockContext::ForcedPhase::kStyleAndLayoutTree);
  // Pretend we are about to style the children.
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  locked->GetDisplayLockContext()->WillStyleChildren();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);

  EXPECT_TRUE(locked->ChildNeedsReattachLayoutTree());
  EXPECT_TRUE(grandchild->NeedsReattachLayoutTree());
  EXPECT_TRUE(parent->ChildNeedsReattachLayoutTree());

  EXPECT_TRUE(GetDocument().GetStyleEngine().NeedsLayoutTreeRebuild());
}

TEST_F(DisplayLockContextTest, NoUpdatesInDisplayNone) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=displaynone style="display:none">
      <div id=displaylocked style="content-visibility:hidden">
        <div id=child>hello</div>
      </div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* displaylocked =
      GetDocument().getElementById(AtomicString("displaylocked"));
  auto* child = GetDocument().getElementById(AtomicString("child"));

  EXPECT_FALSE(displaylocked->GetComputedStyle());
  EXPECT_FALSE(displaylocked->GetLayoutObject());
  EXPECT_FALSE(child->GetComputedStyle());
  EXPECT_FALSE(child->GetLayoutObject());

  // EnsureComputedStyle shouldn't lock elements in a display:none subtree, and
  // certainly shouldn't run layout.
  displaylocked->EnsureComputedStyle();
  child->EnsureComputedStyle();
  EXPECT_FALSE(displaylocked->GetDisplayLockContext());
  EXPECT_FALSE(displaylocked->GetLayoutObject());
  EXPECT_FALSE(child->GetLayoutObject());
}

TEST_F(DisplayLockContextTest, ElementActivateDisplayLockIfNeeded) {
  SetHtmlInnerHTML(R"HTML(
    <div style="height: 10000px"></div>
    <div style="content-visibility: hidden" hidden="until-found"></div>
    <div style="content-visibility: auto"><div id="target"></div></div>
  )HTML");

  auto* target = GetDocument().getElementById(AtomicString("target"));
  // Non-ancestor c-v:hidden should not prevent the activation.
  EXPECT_TRUE(target->ActivateDisplayLockIfNeeded(
      DisplayLockActivationReason::kScrollIntoView));
}

TEST_F(DisplayLockContextTest, ShouldForceUnlockObjectWithFallbackContent) {
  SetHtmlInnerHTML(R"HTML(
    <div style="height: 10000px"></div>
    <object style="content-visibility: auto" id="target">foo bar</object>
  )HTML");

  // The <object> should should be lockable after the initial layout.
  UpdateAllLifecyclePhasesForTest();
  auto* target = To<HTMLPlugInElement>(
      GetDocument().getElementById(AtomicString("target")));
  EXPECT_TRUE(target->GetDisplayLockContext());
  EXPECT_TRUE(target->GetDisplayLockContext()->IsLocked());

  // UpdatePlugin() makes the <object> UseFallbackContent() state, and
  // invalidates its style.
  ASSERT_TRUE(target->NeedsPluginUpdate());
  target->UpdatePlugin();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(target->GetDisplayLockContext()->IsLocked());
}

class SoftNavigationDisplayLockContextTest : public DisplayLockContextTest {
 public:
  SoftNavigationContext* CreateSoftNavigationContext() {
    auto* initial_event_timing = CreatePerformanceEventTimingForTest(
        event_type_names::kClick, base::TimeTicks::Now(), GetDocument().body(),
        GetDocument().domWindow());
    return MakeGarbageCollected<SoftNavigationContext>(
        *GetDocument().domWindow(), initial_event_timing);
  }
};

TEST_F(SoftNavigationDisplayLockContextTest, AncestorSoftNavigationContext) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="target">
        <div id="descendant">
          <div id="locked">
            <div id="lockedchild">Content</div>
          </div>
        </div>
      </div>
    </div>
  )HTML");

  auto* ancestor_element =
      GetDocument().getElementById(AtomicString("ancestor"));
  auto* target_element = GetDocument().getElementById(AtomicString("target"));
  auto* descendant_element =
      GetDocument().getElementById(AtomicString("descendant"));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* lockedchild_element =
      GetDocument().getElementById(AtomicString("lockedchild"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* ancestor_object = ancestor_element->GetLayoutObject();
  auto* target_object = target_element->GetLayoutObject();
  auto* descendant_object = descendant_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();
  auto* lockedchild_object = lockedchild_element->GetLayoutObject();

  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*lockedchild_object));

  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*ancestor_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*target_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*descendant_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*locked_object));
  EXPECT_FALSE(DescendantBlockingWheelEventHandlerChanged(*lockedchild_object));

  EXPECT_TRUE(ancestor_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(target_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(descendant_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(locked_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(lockedchild_object->ShouldInheritSoftNavigationContext());

  SoftNavigationContext* context = CreateSoftNavigationContext();
  SoftNavigationHeuristics* heuristics =
      GetDocument().domWindow()->GetSoftNavigationHeuristics();
  ASSERT_TRUE(heuristics);
  SoftNavigationPaintAttributionTracker* tracker =
      heuristics->GetPaintAttributionTracker();
  ASSERT_TRUE(tracker);
  tracker->MarkNodeAsDirectlyModified(target_element, context);

  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_TRUE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*lockedchild_object));

  EXPECT_TRUE(DescendantSoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*lockedchild_object));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*lockedchild_object));

  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*lockedchild_object));

  EXPECT_TRUE(ancestor_object->ShouldInheritSoftNavigationContext());
  EXPECT_FALSE(target_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(descendant_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(locked_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(lockedchild_object->ShouldInheritSoftNavigationContext());

  EXPECT_FALSE(tracker->IsAttributable(lockedchild_element, context));

  // Manually commit the lock so that we can verify which dirty bits get
  // propagated.
  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_TRUE(SoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*lockedchild_object));

  EXPECT_TRUE(DescendantSoftNavigationContextChanged(*ancestor_object));
  EXPECT_TRUE(DescendantSoftNavigationContextChanged(*target_object));
  EXPECT_TRUE(DescendantSoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*lockedchild_object));

  EXPECT_TRUE(ancestor_object->ShouldInheritSoftNavigationContext());
  EXPECT_FALSE(target_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(descendant_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(locked_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(lockedchild_object->ShouldInheritSoftNavigationContext());

  EXPECT_FALSE(tracker->IsAttributable(lockedchild_element, context));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*lockedchild_object));

  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*lockedchild_object));

  EXPECT_TRUE(ancestor_object->ShouldInheritSoftNavigationContext());
  EXPECT_FALSE(target_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(descendant_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(locked_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(lockedchild_object->ShouldInheritSoftNavigationContext());

  EXPECT_TRUE(tracker->IsAttributable(lockedchild_element, context));
}

TEST_F(SoftNavigationDisplayLockContextTest, DescendantSoftNavigationContext) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="descendant">
        <div id="locked">
          <div id="target">
            <div id="content">Content</div>
          </div>
        </div>
      </div>
    </div>
  )HTML");

  auto* ancestor_element =
      GetDocument().getElementById(AtomicString("ancestor"));
  auto* descendant_element =
      GetDocument().getElementById(AtomicString("descendant"));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* target_element = GetDocument().getElementById(AtomicString("target"));
  auto* content_element = GetDocument().getElementById(AtomicString("content"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* ancestor_object = ancestor_element->GetLayoutObject();
  auto* descendant_object = descendant_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();
  auto* target_object = target_element->GetLayoutObject();
  auto* content_object = content_element->GetLayoutObject();

  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*content_object));

  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*content_object));

  EXPECT_TRUE(ancestor_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(descendant_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(locked_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(target_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(content_object->ShouldInheritSoftNavigationContext());

  auto* context = CreateSoftNavigationContext();
  SoftNavigationHeuristics* heuristics =
      GetDocument().domWindow()->GetSoftNavigationHeuristics();
  ASSERT_TRUE(heuristics);
  SoftNavigationPaintAttributionTracker* tracker =
      heuristics->GetPaintAttributionTracker();
  ASSERT_TRUE(tracker);
  tracker->MarkNodeAsDirectlyModified(target_element, context);

  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*locked_object));
  EXPECT_TRUE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*content_object));

  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*descendant_object));
  EXPECT_TRUE(DescendantSoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*content_object));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*locked_object));
  EXPECT_TRUE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*content_object));

  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*descendant_object));
  EXPECT_TRUE(DescendantSoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*content_object));

  EXPECT_TRUE(ancestor_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(descendant_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(locked_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(target_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(content_object->ShouldInheritSoftNavigationContext());
  EXPECT_FALSE(tracker->IsAttributable(content_element, context));

  // Do the same check again. For now, nothing is expected to change. However,
  // when we separate self and child layout, then some flags would be different.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*locked_object));
  EXPECT_TRUE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*content_object));

  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*descendant_object));
  EXPECT_TRUE(DescendantSoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*content_object));

  EXPECT_TRUE(ancestor_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(descendant_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(locked_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(target_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(content_object->ShouldInheritSoftNavigationContext());
  EXPECT_FALSE(tracker->IsAttributable(content_element, context));

  // Manually commit the lock so that we can verify which dirty bits get
  // propagated.
  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_TRUE(SoftNavigationContextChanged(*locked_object));
  EXPECT_TRUE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*content_object));

  EXPECT_TRUE(DescendantSoftNavigationContextChanged(*ancestor_object));
  EXPECT_TRUE(DescendantSoftNavigationContextChanged(*descendant_object));
  EXPECT_TRUE(DescendantSoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*content_object));

  EXPECT_TRUE(ancestor_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(descendant_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(locked_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(target_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(content_object->ShouldInheritSoftNavigationContext());
  EXPECT_FALSE(tracker->IsAttributable(content_element, context));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(SoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(SoftNavigationContextChanged(*content_object));

  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*ancestor_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*descendant_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*locked_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*target_object));
  EXPECT_FALSE(DescendantSoftNavigationContextChanged(*content_object));

  EXPECT_TRUE(ancestor_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(descendant_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(locked_object->ShouldInheritSoftNavigationContext());
  EXPECT_FALSE(target_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(content_object->ShouldInheritSoftNavigationContext());
  EXPECT_TRUE(tracker->IsAttributable(content_element, context));
}

class ContainerTimingDisplayLockContextTest : public DisplayLockContextTest {
 public:
  ContainerTimingPaintAttributionTracker* GetTracker() {
    return ContainerTiming::From(*GetDocument().domWindow())
        ->PaintAttributionTracker();
  }

 private:
  ScopedContainerTimingForTest scoped_feature_{true};
};

TEST_F(ContainerTimingDisplayLockContextTest, AncestorContainerTimingRoot) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="target">
        <div id="descendant">
          <div id="locked">
            <div id="lockedchild">Content</div>
          </div>
        </div>
      </div>
    </div>
  )HTML");

  auto* target_element = GetDocument().getElementById(AtomicString("target"));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* lockedchild_element =
      GetDocument().getElementById(AtomicString("lockedchild"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* target_object = target_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();

  ContainerTimingPaintAttributionTracker* tracker = GetTracker();
  ASSERT_TRUE(tracker);
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(lockedchild_element));

  // Make target_element a container-timing root; an empty value is still a
  // valid identifier, so this marks the layout object as needing measurement.
  target_element->setAttribute(html_names::kContainertimingAttr, g_empty_atom);
  EXPECT_TRUE(ContainerTimingChanged(*target_object));

  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(ContainerTimingChanged(*target_object));
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(lockedchild_element));

  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());
  EXPECT_TRUE(ContainerTimingChanged(*locked_object));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(target_element, tracker->GetContainerRootFor(lockedchild_element));
}

TEST_F(ContainerTimingDisplayLockContextTest, DescendantContainerTimingRoot) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="descendant">
        <div id="locked">
          <div id="target">
            <div id="content">Content</div>
          </div>
        </div>
      </div>
    </div>
  )HTML");

  auto* ancestor_element =
      GetDocument().getElementById(AtomicString("ancestor"));
  auto* descendant_element =
      GetDocument().getElementById(AtomicString("descendant"));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* target_element = GetDocument().getElementById(AtomicString("target"));
  auto* content_element = GetDocument().getElementById(AtomicString("content"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* ancestor_object = ancestor_element->GetLayoutObject();
  auto* descendant_object = descendant_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();
  auto* target_object = target_element->GetLayoutObject();
  auto* content_object = content_element->GetLayoutObject();

  ContainerTimingPaintAttributionTracker* tracker = GetTracker();
  ASSERT_TRUE(tracker);
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(content_element));

  EXPECT_FALSE(ContainerTimingChanged(*ancestor_object));
  EXPECT_FALSE(ContainerTimingChanged(*descendant_object));
  EXPECT_FALSE(ContainerTimingChanged(*locked_object));
  EXPECT_FALSE(ContainerTimingChanged(*target_object));
  EXPECT_FALSE(ContainerTimingChanged(*content_object));

  EXPECT_FALSE(DescendantContainerTimingChanged(*ancestor_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*descendant_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*locked_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*target_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*content_object));

  // Mark a container timing root on an element inside the locked subtree.
  target_element->setAttribute(html_names::kContainertimingAttr, g_empty_atom);

  // The dirty bit fires on target. Propagation stops at the lock: the locked
  // ancestor records the descendant change but it does not bubble further up.
  EXPECT_FALSE(ContainerTimingChanged(*ancestor_object));
  EXPECT_FALSE(ContainerTimingChanged(*descendant_object));
  EXPECT_FALSE(ContainerTimingChanged(*locked_object));
  EXPECT_TRUE(ContainerTimingChanged(*target_object));
  EXPECT_FALSE(ContainerTimingChanged(*content_object));

  EXPECT_FALSE(DescendantContainerTimingChanged(*ancestor_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*descendant_object));
  EXPECT_TRUE(DescendantContainerTimingChanged(*locked_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*target_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*content_object));

  // Lifecycle update does not walk the locked subtree, so target's bit
  // survives, and the content element is not yet attributed.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(ContainerTimingChanged(*ancestor_object));
  EXPECT_FALSE(ContainerTimingChanged(*descendant_object));
  EXPECT_FALSE(ContainerTimingChanged(*locked_object));
  EXPECT_TRUE(ContainerTimingChanged(*target_object));
  EXPECT_FALSE(ContainerTimingChanged(*content_object));

  EXPECT_FALSE(DescendantContainerTimingChanged(*ancestor_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*descendant_object));
  EXPECT_TRUE(DescendantContainerTimingChanged(*locked_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*target_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*content_object));

  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(content_element));

  // Commit + unlock. The dirty bits previously stranded at the lock should
  // now propagate up to the document root.
  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  EXPECT_TRUE(DescendantContainerTimingChanged(*ancestor_object));
  EXPECT_TRUE(DescendantContainerTimingChanged(*descendant_object));
  EXPECT_TRUE(DescendantContainerTimingChanged(*locked_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*target_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*content_object));

  // Next lifecycle update walks the now-unlocked subtree and registers the
  // container root on target. Content gets attributed to target.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(ContainerTimingChanged(*ancestor_object));
  EXPECT_FALSE(ContainerTimingChanged(*descendant_object));
  EXPECT_FALSE(ContainerTimingChanged(*locked_object));
  EXPECT_FALSE(ContainerTimingChanged(*target_object));
  EXPECT_FALSE(ContainerTimingChanged(*content_object));

  EXPECT_FALSE(DescendantContainerTimingChanged(*ancestor_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*descendant_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*locked_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*target_object));
  EXPECT_FALSE(DescendantContainerTimingChanged(*content_object));

  EXPECT_EQ(target_element, tracker->GetContainerRootFor(content_element));
}

TEST_F(ContainerTimingDisplayLockContextTest, IgnoreInsideLockedSubtree) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="locked">
        <div id="ignored">
          <div id="content">Content</div>
        </div>
      </div>
    </div>
  )HTML");

  auto* ancestor_element =
      GetDocument().getElementById(AtomicString("ancestor"));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* ignored_element = GetDocument().getElementById(AtomicString("ignored"));
  auto* content_element = GetDocument().getElementById(AtomicString("content"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* ignored_object = ignored_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();

  ContainerTimingPaintAttributionTracker* tracker = GetTracker();
  ASSERT_TRUE(tracker);

  // Mark the outer ancestor as a container timing root.
  ancestor_element->setAttribute(html_names::kContainertimingAttr,
                                 g_empty_atom);
  UpdateAllLifecyclePhasesForTest();

  // Content sits inside the lock, so the walk did not reach it yet.
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(content_element));

  // Add containertimingignore inside the locked subtree.
  ignored_element->setAttribute(html_names::kContainertimingignoreAttr,
                                g_empty_atom);

  // Dirty bit fires on the ignored element and stops at the lock.
  EXPECT_TRUE(ContainerTimingChanged(*ignored_object));
  EXPECT_TRUE(DescendantContainerTimingChanged(*locked_object));

  UpdateAllLifecyclePhasesForTest();

  // Locked subtree still not walked.
  EXPECT_TRUE(ContainerTimingChanged(*ignored_object));
  EXPECT_TRUE(DescendantContainerTimingChanged(*locked_object));
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(content_element));

  // Commit + unlock. After the walk, ignore takes effect: content under the
  // ignored subtree must NOT be attributed to the ancestor root.
  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(content_element));
}

TEST_F(ContainerTimingDisplayLockContextTest, LockedElementIsContainerRoot) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="ancestor">
      <div id="locked">
        <div id="content">Content</div>
      </div>
    </div>
  )HTML");

  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* content_element = GetDocument().getElementById(AtomicString("content"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* locked_object = locked_element->GetLayoutObject();

  ContainerTimingPaintAttributionTracker* tracker = GetTracker();
  ASSERT_TRUE(tracker);
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(content_element));

  // The lock element itself becomes a container timing root.
  locked_element->setAttribute(html_names::kContainertimingAttr, g_empty_atom);
  EXPECT_TRUE(ContainerTimingChanged(*locked_object));

  // The walk processes the locked element itself (only its children are
  // skipped), so the root is registered, but content below is not yet
  // attributed.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(content_element));

  // Commit + unlock makes the children visible to pre-paint, and content gets
  // attributed to the locked element as its container root.
  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(locked_element, tracker->GetContainerRootFor(content_element));
}

TEST_F(ContainerTimingDisplayLockContextTest, NestedRootsAcrossLockBoundary) {
  SetHtmlInnerHTML(R"HTML(
    <style>
    #locked {
      width: 100px;
      height: 100px;
      contain: style layout paint;
    }
    </style>
    <div id="outer">
      <div id="descendant">
        <div id="locked">
          <div id="inner">
            <div id="content">Content</div>
          </div>
        </div>
      </div>
    </div>
  )HTML");

  auto* outer_element =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("outer")));
  auto* locked_element = GetDocument().getElementById(AtomicString("locked"));
  auto* inner_element =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("inner")));
  auto* content_element = GetDocument().getElementById(AtomicString("content"));

  LockElement(*locked_element, false);
  EXPECT_TRUE(locked_element->GetDisplayLockContext()->IsLocked());

  auto* inner_object = inner_element->GetLayoutObject();
  auto* locked_object = locked_element->GetLayoutObject();

  ContainerTimingPaintAttributionTracker* tracker = GetTracker();
  ASSERT_TRUE(tracker);

  // Outer root, above the lock.
  outer_element->setAttribute(html_names::kContainertimingAttr,
                              AtomicString("outer"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(content_element));

  // Inner root, inside the lock.
  inner_element->setAttribute(html_names::kContainertimingAttr,
                              AtomicString("inner"));
  EXPECT_TRUE(ContainerTimingChanged(*inner_object));
  EXPECT_TRUE(DescendantContainerTimingChanged(*locked_object));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(ContainerTimingChanged(*inner_object));
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(content_element));

  CommitElement(*locked_element, false);
  UnlockImmediate(locked_element->GetDisplayLockContext());

  UpdateAllLifecyclePhasesForTest();

  // After commit, the inner root is registered and content is attributed to
  // it. The parent-of-root chain crosses the lock boundary correctly.
  EXPECT_EQ(inner_element, tracker->GetContainerRootFor(content_element));
  EXPECT_EQ(outer_element, tracker->GetParentContainerRootFor(inner_element));
  EXPECT_EQ(nullptr, tracker->GetParentContainerRootFor(outer_element));
}

TEST_F(DisplayLockContextRenderingTest,
       VisualOverflowCalculateOnDescendantOfLockedSVGDoesNotCrash) {
  SetHtmlInnerHTML(R"HTML(
    <svg width=100 height=100>
      <g id=outer_lock>
        <foreignObject id=inner_lock width=100 height=100>
          <div id=child style="width: 50px; height: 50px; background: blue;"></div>
        </foreignObject>
      </g>
    </svg>
  )HTML");

  auto* outer = GetElementById("outer_lock");
  auto* inner = GetElementById("inner_lock");

  LockImmediate(&outer->EnsureDisplayLockContext());
  LockImmediate(&inner->EnsureDisplayLockContext());

  UpdateAllLifecyclePhasesForTest();

  // Verify that outer doesn't have a layer, but inner does.
  EXPECT_FALSE(outer->GetLayoutObject()->HasLayer());
  auto* inner_layer = GetPaintLayerByElementId("inner_lock");
  ASSERT_TRUE(inner_layer);

  // Mark inner for overflow recalc.
  inner_layer->SetNeedsVisualOverflowRecalc();

  // Ensure no crash.
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(DisplayLockContextRenderingTest, VisualOverflowUpdateAfterUnlock) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #target {
        width: 100px;
        height: 100px;
        background: blue;
        box-shadow: 10px 10px 0px red;
        contain: style layout;
      }
    </style>
    <div id="target"></div>
  )HTML");

  auto* target = GetElementById("target");
  auto* box = target->GetLayoutBox();
  auto* layer = box->Layer();

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(layer->GetLayoutObject().VisualOverflowRect(),
            PhysicalRect(0, 0, 110, 110));

  LockImmediate(&target->EnsureDisplayLockContext());
  UpdateAllLifecyclePhasesForTest();

  target->setAttribute(html_names::kStyleAttr,
                       AtomicString("box-shadow: 20px 20px 0px red;"));
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(layer->NeedsVisualOverflowRecalc());

  UpdateAllLifecyclePhasesForTest();

  target->GetDisplayLockContext()->SetRequestedState(
      EContentVisibility::kVisible);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(layer->GetLayoutObject().VisualOverflowRect(),
            PhysicalRect(0, 0, 120, 120));
}

TEST_F(DisplayLockContextRenderingTest,
       NoSpuriousScheduleAnimationOnUnrelatedMove) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #lock { contain: strict; width: 100px; height: 100px; content-visibility: auto; }
      #hidden { display: none; }
    </style>
    <div id="lock"><div id="pop" popover="manual">pop</div></div>
    <div id="hidden"><div id="a"><div id="x"></div></div><div id="b"></div></div>
  )HTML");
  auto* pop = To<HTMLElement>(GetElementById("pop"));
  pop->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  auto* b = GetElementById("b");
  auto* x = GetElementById("x");
  b->moveBefore(x, nullptr, ASSERT_NO_EXCEPTION);
  GetChromeClient().UnsetAnimationScheduled();
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  EXPECT_FALSE(GetChromeClient().AnimationScheduled());
}

TEST_F(DisplayLockContextRenderingTest,
       NoRedundantScheduleAnimationWhenClearHasTopLayerAlreadyPending) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #lock { contain: strict; width: 100px; height: 100px; content-visibility: auto; }
    </style>
    <div id="lock"><div id="pop" popover="manual">pop</div></div>
  )HTML");
  auto* pop = To<HTMLElement>(GetElementById("pop"));
  pop->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // Removing the popover from the DOM immediately removes it from the top
  // layer, marking has_pending_clear_has_top_layer_ on #lock and scheduling an
  // animation.
  GetChromeClient().UnsetAnimationScheduled();
  pop->remove();
  EXPECT_TRUE(GetDocument().TopLayerElements().empty());
  EXPECT_TRUE(GetChromeClient().AnimationScheduled());

  // Calling UpdateTopLayerElementAncestorLocks() again before the next frame
  // should see has_pending_clear_has_top_layer_ and avoid scheduling another
  // animation.
  GetChromeClient().UnsetAnimationScheduled();
  GetDocument()
      .GetDisplayLockDocumentState()
      .UpdateTopLayerElementAncestorLocks();
  EXPECT_FALSE(GetChromeClient().AnimationScheduled());
}

namespace {

// Creates the states in a separate stack frame so no raw pointer to them
// remains on the caller's stack during conservative stack scanning.
NOINLINE void AddUnreferencedStatesToScope(
    Document* document,
    DisplayLockDocumentState::ScopedForceActivatableDisplayLocks& scope,
    WeakPersistent<DisplayLockDocumentState>& weak_state1,
    WeakPersistent<DisplayLockDocumentState>& weak_state2) {
  auto* state1 = MakeGarbageCollected<DisplayLockDocumentState>(document);
  auto* state2 = MakeGarbageCollected<DisplayLockDocumentState>(document);
  weak_state1 = state1;
  weak_state2 = state2;
  scope.Add(state1->GetScopedForceActivatableLocks());
  scope.Add(state2->GetScopedForceActivatableLocks());
}

}  // namespace

TEST_F(DisplayLockContextTest, ScopedForceActivatableDisplayLocks) {
  DisplayLockDocumentState& state1 =
      GetDocument().GetDisplayLockDocumentState();
  auto* state2 = MakeGarbageCollected<DisplayLockDocumentState>(&GetDocument());

  EXPECT_ALL_LOCKS_FORCED(state1, false);
  EXPECT_ALL_LOCKS_FORCED(*state2, false);

  // Default-constructed scope holds no states and destructs cleanly.
  {
    DisplayLockDocumentState::ScopedForceActivatableDisplayLocks empty_scope;
    EXPECT_ALL_LOCKS_FORCED(state1, false);
  }

  // Forcing only non-auto locks does not force auto locks.
  {
    auto non_auto_scope =
        state1.GetScopedForceActivatableLocks(/*include_auto_locks=*/false);
    EXPECT_FALSE(state1.ActivatableDisplayLocksForced(/*is_auto=*/true));
    EXPECT_TRUE(state1.ActivatableDisplayLocksForced(/*is_auto=*/false));
  }
  EXPECT_ALL_LOCKS_FORCED(state1, false);

  {
    DisplayLockDocumentState::ScopedForceActivatableDisplayLocks combined_scope;
    {
      auto initial_scope = state1.GetScopedForceActivatableLocks();
      EXPECT_ALL_LOCKS_FORCED(state1, true);

      // Move construction transfers ownership without decrementing.
      DisplayLockDocumentState::ScopedForceActivatableDisplayLocks moved_scope(
          std::move(initial_scope));
      EXPECT_ALL_LOCKS_FORCED(state1, true);

      combined_scope.Add(std::move(moved_scope));
    }
    // `initial_scope` and `moved_scope` have been destroyed, but
    // `combined_scope` still holds the lock on `state1`.
    EXPECT_ALL_LOCKS_FORCED(state1, true);

    // Destroy a second lock on `state1` in an inner scope to verify that
    // decrementing from 2 to 1 leaves `state1` forced.
    {
      auto inner_scope = state1.GetScopedForceActivatableLocks();
      EXPECT_ALL_LOCKS_FORCED(state1, true);
    }
    EXPECT_ALL_LOCKS_FORCED(state1, true);

    // Add a duplicate lock on `state1` and a lock on `state2` (growing beyond
    // the inline capacity of 1).
    combined_scope.Add(state1.GetScopedForceActivatableLocks());
    combined_scope.Add(state2->GetScopedForceActivatableLocks());
    EXPECT_ALL_LOCKS_FORCED(state1, true);
    EXPECT_ALL_LOCKS_FORCED(*state2, true);
  }
  EXPECT_ALL_LOCKS_FORCED(state1, false);
  EXPECT_ALL_LOCKS_FORCED(*state2, false);
}

TEST_F(DisplayLockContextTest,
       ScopedForceActivatableDisplayLocksKeepsStatesAliveAcrossGC) {
  WeakPersistent<DisplayLockDocumentState> weak_state1;
  WeakPersistent<DisplayLockDocumentState> weak_state2;
  {
    DisplayLockDocumentState::ScopedForceActivatableDisplayLocks scope;
    AddUnreferencedStatesToScope(&GetDocument(), scope, weak_state1,
                                 weak_state2);
    ASSERT_TRUE(weak_state1);
    ASSERT_TRUE(weak_state2);
    EXPECT_ALL_LOCKS_FORCED(*weak_state1, true);
    EXPECT_ALL_LOCKS_FORCED(*weak_state2, true);

    ThreadState::Current()->CollectAllGarbageForTesting(
        ThreadState::StackState::kMayContainHeapPointers);

    ASSERT_TRUE(weak_state1);
    ASSERT_TRUE(weak_state2);
    EXPECT_ALL_LOCKS_FORCED(*weak_state1, true);
    EXPECT_ALL_LOCKS_FORCED(*weak_state2, true);
  }

  EXPECT_ALL_LOCKS_FORCED(*weak_state1, false);
  EXPECT_ALL_LOCKS_FORCED(*weak_state2, false);

  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);
  EXPECT_FALSE(weak_state1);
  EXPECT_FALSE(weak_state2);
}

TEST_F(DisplayLockContextTest,
       TopLayerPendingSlotAssignmentRecalcDoesNotInvalidateIterator) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <slot name="s">fallback</slot>
        <div style="height: 10000px;"></div>
        <div id="locked" style="content-visibility: auto">
          <slot name="locked-slot"></slot>
        </div>
      </template>
      <dialog id="dlg1" slot="s">top layer 1</dialog>
      <dialog id="dlg2" slot="s">top layer 2</dialog>
    </div>
    <div id="ticker"
         style="content-visibility: hidden; contain: layout style; width: 10px; height: 10px;"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* locked = host->GetShadowRoot()->getElementById(AtomicString("locked"));
  auto* dlg1 =
      To<HTMLDialogElement>(GetDocument().getElementById(AtomicString("dlg1")));
  auto* dlg2 =
      To<HTMLDialogElement>(GetDocument().getElementById(AtomicString("dlg2")));
  auto* ticker = GetDocument().getElementById(AtomicString("ticker"));
  ASSERT_TRUE(locked->GetDisplayLockContext());
  ASSERT_TRUE(ticker->GetDisplayLockContext());

  dlg1->showModal(ASSERT_NO_EXCEPTION);
  dlg2->showModal(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetDocument().TopLayerElements().size(), 4u);

  // Change both dialogs' `slot` attributes so the shadow root has a pending
  // slot assignment recalc that will remove two ::backdrop elements from
  // `Document::TopLayerElements()`.
  dlg1->setAttribute(html_names::kSlotAttr, AtomicString("does-not-exist"));
  dlg2->setAttribute(html_names::kSlotAttr, AtomicString("does-not-exist"));

  // Disconnect and reconnect `ticker` so it runs
  // `DetermineIfSubtreeHasTopLayerElement()` at the start of the next lifecycle
  // update while slot assignment is dirty.
  ticker->remove();
  GetDocument().body()->AppendChild(ticker);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(GetDocument().TopLayerElements().size(), 2u);
  EXPECT_EQ(GetDocument().TopLayerElements()[0], dlg1);
  EXPECT_EQ(GetDocument().TopLayerElements()[1], dlg2);
  EXPECT_FALSE(SubtreeHasTopLayerElement(ticker->GetDisplayLockContext()));

  // Now slot `dlg1` into `s` and `dlg2` into `locked-slot` inside `#locked`
  // and show both as modal.
  dlg1->close();
  dlg2->close();
  dlg1->setAttribute(html_names::kSlotAttr, AtomicString("s"));
  dlg2->setAttribute(html_names::kSlotAttr, AtomicString("locked-slot"));
  dlg1->showModal(ASSERT_NO_EXCEPTION);
  dlg2->showModal(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(SubtreeHasTopLayerElement(locked->GetDisplayLockContext()));
  EXPECT_EQ(GetDocument().TopLayerElements().size(), 4u);

  // Unslot `dlg1` while keeping `dlg2` inside `#locked`, and reconnect `ticker`
  // to trigger the top-layer check while slot assignment is dirty.
  dlg1->setAttribute(html_names::kSlotAttr, AtomicString("does-not-exist"));
  ticker->remove();
  GetDocument().body()->AppendChild(ticker);
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(GetDocument().TopLayerElements().size(), 3u);
  EXPECT_TRUE(SubtreeHasTopLayerElement(locked->GetDisplayLockContext()));

  // Finally unslot `dlg2` as well and verify `#locked` clears its top-layer
  // state without iterator invalidation.
  dlg2->setAttribute(html_names::kSlotAttr, AtomicString("does-not-exist"));
  ticker->remove();
  GetDocument().body()->AppendChild(ticker);
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(GetDocument().TopLayerElements().size(), 2u);
  EXPECT_FALSE(SubtreeHasTopLayerElement(locked->GetDisplayLockContext()));
}

TEST_F(DisplayLockContextTest,
       TopLayerAddedWithPendingSlotAssignmentDetachedWhenAncestorLocks) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #lock { contain: strict; width: 200px; height: 200px; content-visibility: hidden; }
      #pop { position: fixed; width: 100px; height: 100px; }
      ::backdrop { display: none; }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open" shadowrootslotassignment="manual">
        <slot></slot>
      </template>
    </div>
    <div id="lock">
      <div id="pop" popover="manual">popover</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* slot_host = GetDocument().getElementById(AtomicString("slot_host"));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  ASSERT_TRUE(lock->GetDisplayLockContext());

  // Unlock #lock so its DisplayLockContext remains registered while visible.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(lock->GetDisplayLockContext()->IsLocked());

  // Dirty slot assignment in an unrelated shadow root, then open the popover.
  // ElementAddedToTopLayer() must still update display-lock membership
  // synchronously since slot assignment recalc is allowed here.
  slot_host->GetShadowRoot()->AppendChild(
      GetDocument().CreateRawElement(html_names::kSlotTag));
  pop->showPopover(ASSERT_NO_EXCEPTION);

  // Flush style and layout synchronously (without running
  // WillStartLifecycleUpdate()), then hide #lock in the same turn.
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  ASSERT_TRUE(pop->GetLayoutObject());

  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // #lock must have detached #pop even though slot assignment was pending when
  // #pop entered the top layer.
  EXPECT_TRUE(lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_FALSE(pop->GetLayoutObject());

  // Running full lifecycle updates (including pre-paint / compositing inputs)
  // must not hit any DCHECKs or leave #pop attached.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(pop->GetLayoutObject());

  // Unlocking #lock should reattach #pop.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(pop->GetLayoutObject());
}

TEST_F(
    DisplayLockContextTest,
    TopLayerAddedWithPendingSlotAssignmentDetachedUnderAlreadyLockedAncestor) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #lock { contain: strict; width: 200px; height: 200px; }
      #pop { display: block; width: 100px; height: 100px; }
      ::backdrop { display: none; }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open" shadowrootslotassignment="manual">
        <slot></slot>
      </template>
    </div>
    <div id="lock">
      <div id="pop" popover="manual">popover</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* slot_host = GetDocument().getElementById(AtomicString("slot_host"));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  ASSERT_TRUE(pop->GetLayoutObject());

  // Lock #lock while #pop is closed (and still has a LayoutObject due to
  // explicit `display: block`).
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(lock->GetDisplayLockContext()->IsLocked());
  ASSERT_TRUE(pop->GetLayoutObject());

  // Dirty slot assignment and open the popover while #lock is already locked.
  slot_host->GetShadowRoot()->AppendChild(
      GetDocument().CreateRawElement(html_names::kSlotTag));
  pop->showPopover(ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_FALSE(pop->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       TopLayerAddedWithPendingSlotAssignmentKeepsAutoLockUnlocked) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #spacer { height: 10000px; }
      #lock { contain: strict; width: 200px; height: 200px; content-visibility: auto; }
      #pop { position: fixed; width: 100px; height: 100px; }
      ::backdrop { display: none; }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open" shadowrootslotassignment="manual">
        <slot></slot>
      </template>
    </div>
    <div id="spacer"></div>
    <div id="lock">
      <div id="pop" popover="manual">popover</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* slot_host = GetDocument().getElementById(AtomicString("slot_host"));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  ASSERT_TRUE(lock->GetDisplayLockContext());
  ASSERT_TRUE(lock->GetDisplayLockContext()->IsLocked());

  // Dirty slot assignment, then open #pop inside the off-screen auto lock.
  slot_host->GetShadowRoot()->AppendChild(
      GetDocument().CreateRawElement(html_names::kSlotTag));
  pop->showPopover(ASSERT_NO_EXCEPTION);

  // Opening #pop while slot assignment is pending must update top-layer
  // membership immediately so #lock unlocks and #pop renders on forced
  // synchronous style & layout.
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_FALSE(lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_TRUE(pop->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       TopLayerMovedViaMoveBeforeDetachedWhenAncestorLocks) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #lock { contain: strict; width: 200px; height: 200px; content-visibility: hidden; }
      #pop { position: fixed; width: 100px; height: 100px; }
      ::backdrop { display: none; }
    </style>
    <div id="lock"></div>
    <div id="source">
      <div id="pop" popover="manual">popover</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  ASSERT_TRUE(lock->GetDisplayLockContext());

  // Unlock #lock so its DisplayLockContext exists while visible.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(lock->GetDisplayLockContext()->IsLocked());

  // Open #pop outside #lock, then move it inside #lock via moveBefore().
  pop->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(pop->GetLayoutObject());

  lock->moveBefore(pop, nullptr, ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  ASSERT_TRUE(pop->GetLayoutObject());

  // Locking #lock must detach #pop even though #pop entered via moveBefore().
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_TRUE(lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_FALSE(pop->GetLayoutObject());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(pop->GetLayoutObject());

  // Unlocking #lock must reattach #pop.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(pop->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       TopLayerSlottedWithoutBackdropDetachedWhenAncestorLocks) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #pop { position: fixed; width: 100px; height: 100px; }
      ::backdrop { display: none; }
    </style>
    <div id="host">
      <template shadowrootmode="open">
        <style>
          #lock { contain: strict; width: 200px; height: 200px; content-visibility: hidden; }
        </style>
        <slot name="open"></slot>
        <div id="lock"><slot name="locked"></slot></div>
      </template>
      <div id="pop" popover="manual" slot="open">popover</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* lock = host->GetShadowRoot()->getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  ASSERT_TRUE(lock->GetDisplayLockContext());

  // Unlock #lock so its DisplayLockContext exists while visible.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(lock->GetDisplayLockContext()->IsLocked());

  // Open #pop in the open slot, then reassign it to the slot under #lock.
  pop->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(pop->GetLayoutObject());

  pop->setAttribute(html_names::kSlotAttr, AtomicString("locked"));
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  ASSERT_TRUE(pop->GetLayoutObject());

  // Locking #lock must detach #pop even though it had no ::backdrop.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_TRUE(lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_FALSE(pop->GetLayoutObject());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(pop->GetLayoutObject());

  // Unlocking #lock must reattach #pop.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(pop->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       TopLayerMovedViaMoveBeforeKeepsAutoLockUnlocked) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #spacer { height: 10000px; }
      #lock { contain: strict; width: 200px; height: 200px; }
      #pop { position: fixed; width: 100px; height: 100px; }
      ::backdrop { display: none; }
    </style>
    <div id="source">
      <div id="pop" popover="manual">popover</div>
    </div>
    <div id="spacer"></div>
    <div id="lock"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));

  // Create a DisplayLockContext on #lock, then keep it visible.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "auto");
  UpdateAllLifecyclePhasesForTest();
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(lock->GetDisplayLockContext());
  ASSERT_FALSE(lock->GetDisplayLockContext()->IsLocked());

  // Open #pop outside #lock, move it into #lock via moveBefore(), and switch
  // the off-screen #lock back to content-visibility: auto.
  pop->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  lock->moveBefore(pop, nullptr, ASSERT_NO_EXCEPTION);
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "auto");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // #lock must detect the top-layer descendant and remain unlocked.
  EXPECT_FALSE(lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_TRUE(pop->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       NestedDisplayLocksWithPendingSlotAssignmentAndTopLayer) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #spacer { height: 10000px; }
      #outer { contain: strict; width: 200px; height: 200px; content-visibility: auto; }
      #inner { contain: strict; width: 150px; height: 150px; content-visibility: hidden; }
      #pop { position: fixed; width: 100px; height: 100px; }
      ::backdrop { display: none; }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open" shadowrootslotassignment="manual">
        <slot></slot>
      </template>
    </div>
    <div id="spacer"></div>
    <div id="outer">
      <div id="inner">
        <div id="pop" popover="manual">popover</div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* slot_host = GetDocument().getElementById(AtomicString("slot_host"));
  auto* outer = GetDocument().getElementById(AtomicString("outer"));
  auto* inner = GetDocument().getElementById(AtomicString("inner"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  ASSERT_TRUE(outer->GetDisplayLockContext());
  ASSERT_TRUE(outer->GetDisplayLockContext()->IsLocked());

  // Open #pop once so #outer unlocks and #inner creates its DisplayLockContext,
  // then make #inner visible and close #pop so #outer re-locks off-screen while
  // #inner retains its DisplayLockContext.
  pop->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(inner->GetDisplayLockContext());
  inner->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  pop->hidePopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(outer->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(inner->GetDisplayLockContext()->IsLocked());

  // Dirty slot assignment, reopen #pop, and flush layout synchronously: #outer
  // (auto) must unlock immediately so #pop attaches, and locking #inner
  // (hidden) in the same turn must detach #pop while #outer stays unlocked.
  slot_host->GetShadowRoot()->AppendChild(
      GetDocument().CreateRawElement(html_names::kSlotTag));
  pop->showPopover(ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_FALSE(outer->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(inner->GetDisplayLockContext()->IsLocked());
  ASSERT_TRUE(pop->GetLayoutObject());

  inner->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // #outer (auto) stays unlocked because of #pop, while #inner (hidden) locks
  // and detaches #pop.
  EXPECT_FALSE(outer->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(inner->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(pop->GetLayoutObject());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(pop->GetLayoutObject());

  // Unlocking #inner reattaches #pop.
  inner->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(pop->GetLayoutObject());
}

TEST_F(
    DisplayLockContextTest,
    MultipleTopLayerElementsAndBackdropsDetachedWhenAncestorLocksWithDirtySlots) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #lock { contain: strict; width: 200px; height: 200px; content-visibility: hidden; }
      #pop, #dlg { width: 80px; height: 80px; }
      #pop::backdrop { display: none; }
    </style>
    <div id="host">
      <template shadowrootmode="open">
        <slot name="s"></slot>
      </template>
      <dialog id="unslotted_dlg" slot="s">other</dialog>
    </div>
    <div id="lock">
      <div id="pop" popover="manual">popover</div>
      <dialog id="dlg">dialog</dialog>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* unslotted_dlg = To<HTMLDialogElement>(
      GetDocument().getElementById(AtomicString("unslotted_dlg")));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  auto* dlg =
      To<HTMLDialogElement>(GetDocument().getElementById(AtomicString("dlg")));

  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  unslotted_dlg->showModal(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // Dirty slot assignment so recalculating slots will unslot `unslotted_dlg`
  // and remove its ::backdrop from TopLayerElements(), then open both `#pop`
  // and `#dlg` inside `#lock`.
  unslotted_dlg->setAttribute(html_names::kSlotAttr,
                              AtomicString("does-not-exist"));
  pop->showPopover(ASSERT_NO_EXCEPTION);
  dlg->showModal(ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  ASSERT_TRUE(pop->GetLayoutObject());
  ASSERT_TRUE(dlg->GetLayoutObject());
  ASSERT_TRUE(dlg->GetPseudoElement(kPseudoIdBackdrop));

  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  EXPECT_TRUE(lock->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(pop->GetLayoutObject());
  EXPECT_FALSE(dlg->GetLayoutObject());
  EXPECT_FALSE(dlg->GetPseudoElement(kPseudoIdBackdrop));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(pop->GetLayoutObject());
  EXPECT_FALSE(dlg->GetLayoutObject());
}

TEST_F(
    DisplayLockContextTest,
    TopLayerElementWithOwnHiddenLockKeepsSelfAndBackdropWhileDetachingNestedTopLayer) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #lock { contain: strict; width: 200px; height: 200px; }
      #nested_pop { width: 80px; height: 80px; }
      #nested_pop::backdrop { display: none; }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open" shadowrootslotassignment="manual">
        <slot></slot>
      </template>
    </div>
    <dialog id="lock">
      <div id="nested_pop" popover="manual">nested</div>
    </dialog>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* slot_host = GetDocument().getElementById(AtomicString("slot_host"));
  auto* lock =
      To<HTMLDialogElement>(GetDocument().getElementById(AtomicString("lock")));
  auto* nested_pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("nested_pop")));

  // Prime a DisplayLockContext on #lock, then keep it visible.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();

  slot_host->GetShadowRoot()->AppendChild(
      GetDocument().CreateRawElement(html_names::kSlotTag));
  lock->showModal(ASSERT_NO_EXCEPTION);
  nested_pop->showPopover(ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  ASSERT_TRUE(lock->GetLayoutObject());
  ASSERT_TRUE(lock->GetPseudoElement(kPseudoIdBackdrop));
  ASSERT_TRUE(nested_pop->GetLayoutObject());

  // Locking #lock must keep #lock and #lock::backdrop rendered while detaching
  // #nested_pop.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_TRUE(lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(lock->GetLayoutObject());
  EXPECT_TRUE(lock->GetPseudoElement(kPseudoIdBackdrop));
  EXPECT_FALSE(nested_pop->GetLayoutObject());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(lock->GetLayoutObject());
  EXPECT_TRUE(lock->GetPseudoElement(kPseudoIdBackdrop));
  EXPECT_FALSE(nested_pop->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       TopLayerRemovedDuringPendingSlotAssignmentRecalcUpdatesAutoLock) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #spacer { height: 10000px; }
      #lock { contain: strict; width: 200px; height: 200px; content-visibility: auto; }
      .pop { position: fixed; width: 80px; height: 80px; }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open" shadowrootslotassignment="manual">
        <slot></slot>
      </template>
    </div>
    <div id="spacer"></div>
    <div id="lock">
      <div id="pop1" class="pop" popover="manual">1</div>
      <div id="pop2" class="pop" popover="manual">2</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* slot_host = GetDocument().getElementById(AtomicString("slot_host"));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop1 =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop1")));
  auto* pop2 =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop2")));
  ASSERT_TRUE(lock->GetDisplayLockContext()->IsLocked());

  pop1->showPopover(ASSERT_NO_EXCEPTION);
  pop2->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(lock->GetDisplayLockContext()->IsLocked());

  // Dirty slot assignment, then remove #pop1 from DOM. Removal runs inside
  // SlotAssignmentRecalcForbiddenScope while slot assignment is dirty, so
  // ElementRemovedFromTopLayer() must defer safely without violating R5.
  slot_host->GetShadowRoot()->AppendChild(
      GetDocument().CreateRawElement(html_names::kSlotTag));
  pop1->remove();
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_FALSE(lock->GetDisplayLockContext()->IsLocked());

  // Removing #pop2 as well while slot assignment is dirty must eventually
  // clear SubtreeHasTopLayerElement and allow #lock to re-lock.
  slot_host->GetShadowRoot()->AppendChild(
      GetDocument().CreateRawElement(html_names::kSlotTag));
  pop2->remove();
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_TRUE(lock->GetDisplayLockContext()->IsLocked());
}

TEST_F(DisplayLockContextTest,
       TopLayerContainerQueryAndMoveBeforeAfterPendingSlotAssignmentLock) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #lock { contain: strict; width: 200px; height: 200px; content-visibility: hidden; }
      #pop { position: fixed; left: 0; top: 0; width: 100px; height: 100px; }
      ::backdrop { display: none; }
      #cq { width: 100%; height: 100px; container: cq / inline-size; }
      #y { display: block; width: 50px; height: 50px; }
      @container cq (min-width: 150px) {
        #y { display: none; }
      }
      #hidden { display: none; }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open" shadowrootslotassignment="manual">
        <slot></slot>
      </template>
    </div>
    <div id="hidden"></div>
    <div id="lock">
      <div id="pop" popover="manual">
        <div id="cq"><div id="y">content</div></div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* slot_host = GetDocument().getElementById(AtomicString("slot_host"));
  auto* hidden = GetDocument().getElementById(AtomicString("hidden"));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  auto* y = GetDocument().getElementById(AtomicString("y"));

  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();

  slot_host->GetShadowRoot()->AppendChild(
      GetDocument().CreateRawElement(html_names::kSlotTag));
  pop->showPopover(ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  ASSERT_TRUE(y->GetLayoutObject());

  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_FALSE(pop->GetLayoutObject());
  EXPECT_FALSE(y->GetLayoutObject());

  // Widen #pop so `@container cq (min-width: 150px)` would match if #pop were
  // still attached, then move #y into a display:none element and remove it.
  pop->SetInlineStyleProperty(CSSPropertyID::kWidth, "200px");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  hidden->EnsureComputedStyle();
  hidden->moveBefore(y, nullptr, ASSERT_NO_EXCEPTION);
  hidden->SetInlineStyleProperty(CSSPropertyID::kColor, "red");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  hidden->remove();

  EXPECT_FALSE(y->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       TopLayerMovedDirectlyIntoAndOutOfLockedAutoSubtree) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #spacer { height: 10000px; }
      #lock { contain: strict; width: 200px; height: 200px; content-visibility: auto; }
      #pop { position: fixed; width: 100px; height: 100px; }
      ::backdrop { display: none; }
    </style>
    <div id="source">
      <div id="pop" popover="manual">popover</div>
    </div>
    <div id="spacer"></div>
    <div id="lock"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* source = GetDocument().getElementById(AtomicString("source"));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  ASSERT_TRUE(lock->GetDisplayLockContext());
  ASSERT_TRUE(lock->GetDisplayLockContext()->IsLocked());

  // Open #pop outside #lock, then move it directly into the already-locked
  // off-screen #lock via moveBefore(). #lock must unlock and keep #pop
  // attached.
  pop->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  lock->moveBefore(pop, nullptr, ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  EXPECT_FALSE(lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_TRUE(pop->GetLayoutObject());

  // Moving #pop back out of #lock must clear SubtreeHasTopLayerElement and
  // allow #lock to re-lock on the next lifecycle update.
  source->moveBefore(pop, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_TRUE(lock->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(pop->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       TopLayerUnslottedOrMovedIntoDisplayNoneUpdatesAutoLock) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #spacer { height: 10000px; }
      #pop_move { position: fixed; width: 100px; height: 100px; }
      #none_outer { display: none; }
      #auto_move { contain: strict; width: 200px; height: 200px; content-visibility: auto; }
      ::backdrop { display: none; }
    </style>
    <div id="none_outer"><div id="none_inner"></div></div>
    <div id="spacer"></div>
    <div id="auto_move">
      <div id="pop_move" popover="manual">move</div>
    </div>
    <div id="host">
      <template shadowrootmode="open">
        <style>
          #auto_slot { contain: strict; width: 200px; height: 200px; content-visibility: auto; }
        </style>
        <div id="auto_slot"><slot name="s"></slot></div>
      </template>
      <div id="pop_slot" popover="manual" slot="s">slot</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* none_inner = GetDocument().getElementById(AtomicString("none_inner"));
  auto* auto_move = GetDocument().getElementById(AtomicString("auto_move"));
  auto* pop_move =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop_move")));
  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* auto_slot =
      host->GetShadowRoot()->getElementById(AtomicString("auto_slot"));
  auto* pop_slot =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop_slot")));

  ASSERT_TRUE(auto_move->GetDisplayLockContext()->IsLocked());
  ASSERT_TRUE(auto_slot->GetDisplayLockContext()->IsLocked());

  pop_move->showPopover(ASSERT_NO_EXCEPTION);
  pop_slot->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(auto_move->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(auto_slot->GetDisplayLockContext()->IsLocked());

  // Moving #pop_move into an unstyled display:none subtree
  // (ShouldSkipMarkingStyleDirty() == true) and unslotting #pop_slot
  // (RemovedFromFlatTree()) must both clear SubtreeHasTopLayerElement and allow
  // the off-screen auto locks to re-lock.
  none_inner->moveBefore(pop_move, nullptr, ASSERT_NO_EXCEPTION);
  pop_slot->setAttribute(html_names::kSlotAttr, AtomicString("unassigned"));
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(SubtreeHasTopLayerElement(auto_move->GetDisplayLockContext()));
  EXPECT_TRUE(auto_move->GetDisplayLockContext()->IsLocked());
  EXPECT_FALSE(SubtreeHasTopLayerElement(auto_slot->GetDisplayLockContext()));
  EXPECT_TRUE(auto_slot->GetDisplayLockContext()->IsLocked());
}

TEST_F(DisplayLockContextTest,
       DeferredTopLayerAdditionDetachedInWillStartLifecycleUpdate) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #lock { contain: strict; width: 200px; height: 200px; }
      #pop { display: block; width: 100px; height: 100px; }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open" shadowrootslotassignment="manual">
        <slot></slot>
      </template>
    </div>
    <div id="lock"><div id="pop" popover="manual">pop</div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* slot_host = GetDocument().getElementById(AtomicString("slot_host"));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));

  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(lock->GetDisplayLockContext()->IsLocked());
  ASSERT_TRUE(pop->GetLayoutObject());

  slot_host->GetShadowRoot()->AppendChild(
      GetDocument().CreateRawElement(html_names::kSlotTag));
  {
    SlotAssignmentRecalcForbiddenScope forbid;
    GetDocument().AddToTopLayer(pop);
  }
  ASSERT_FALSE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  ASSERT_TRUE(pop->GetLayoutObject());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_FALSE(pop->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       UpdateTopLayerAncestorLocksDefersWhenSlotRecalcForbidden) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="lock" style="content-visibility: hidden"></div>
    <div id="host">
      <template shadowrootmode="open"><slot name="s"></slot></template>
      <div id="pop" popover="manual" slot="s">pop</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  pop->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  pop->setAttribute(html_names::kSlotAttr, AtomicString("other"));
  SlotAssignmentRecalcForbiddenScope forbid;
  GetDocument()
      .GetDisplayLockDocumentState()
      .UpdateTopLayerElementAncestorLocks();
  EXPECT_TRUE(GetDocument().IsSlotAssignmentDirty());
}

TEST_F(DisplayLockContextTest,
       DeferredTopLayerDetachInWillStartLifecycleUpdateRepairsStyleRecalcRoot) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <style>#lock { contain: strict; width: 200px; height: 200px; }</style>
        <slot name="open"></slot>
        <div id="lock"><slot name="locked"></slot></div>
      </template>
      <div id="pop" popover="manual" slot="open" style="display: block">
        <span id="child">hello</span>
      </div>
    </div>
    <div id="other">other</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* lock = host->GetShadowRoot()->getElementById(AtomicString("lock"));
  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  auto* child = GetDocument().getElementById(AtomicString("child"));
  auto* other = GetDocument().getElementById(AtomicString("other"));

  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(lock->GetDisplayLockContext()->IsLocked());
  ASSERT_TRUE(pop->GetLayoutObject());

  // Make #child the style_recalc_root_, then dirty slot assignment to move
  // #pop into #lock while deferring AddToTopLayer().
  child->SetInlineStyleProperty(CSSPropertyID::kColor, "green");
  pop->setAttribute(html_names::kSlotAttr, AtomicString("locked"));
  {
    SlotAssignmentRecalcForbiddenScope forbid;
    GetDocument().AddToTopLayer(pop);
  }
  ASSERT_FALSE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  ASSERT_TRUE(pop->GetLayoutObject());

  // Recalc slot assignments without running style recalc, then let
  // WillStartLifecycleUpdate() run DetachDescendantTopLayerElements() directly.
  GetDocument().GetSlotAssignmentEngine().RecalcSlotAssignments();
  lock->GetDisplayLockContext()->WillStartLifecycleUpdate(
      *GetDocument().View());
  EXPECT_TRUE(SubtreeHasTopLayerElement(lock->GetDisplayLockContext()));
  EXPECT_FALSE(pop->GetLayoutObject());

  // Dirty another element and run full lifecycle to verify style_recalc_root_
  // invariants and that stale ChildNeedsStyleRecalc() bits are cleaned up.
  other->SetInlineStyleProperty(CSSPropertyID::kColor, "blue");
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(DisplayLockContextTest, NoFlatTreeMovedQueueingWithoutDisplayLocks) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="pop" popover="manual">pop</div>
    <div id="host">
      <template shadowrootmode="open"><slot name="s"></slot></template>
      <div id="unassigned"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetDocument().GetDisplayLockDocumentState().DisplayLockCount(), 0);

  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  auto* host = GetDocument().getElementById(AtomicString("host"));
  pop->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  host->GetShadowRoot()->AppendChild(
      GetDocument().CreateRawElement(html_names::kSlotTag));
  GetDocument().GetSlotAssignmentEngine().RecalcSlotAssignments();

  EXPECT_FALSE(GetDocument().GetStyleEngine().HasFlatTreeMovedNodes());
}

TEST_F(DisplayLockContextTest, NoFlatTreeMovedQueueingForSlottedTextNode) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="lock" style="content-visibility: hidden"></div>
    <div id="pop" popover="manual">pop</div>
    <div id="host">
      <template shadowrootmode="open"><slot name="s"></slot></template>
      unassigned text
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* pop =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  auto* host = GetDocument().getElementById(AtomicString("host"));
  pop->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // Slotting a previously unassigned text node (no prior style/layout) via
  // FlatTreeParentChanged() should not queue it in flat_tree_moved_nodes_
  // solely because a top-layer element exists.
  auto* default_slot = GetDocument().CreateRawElement(html_names::kSlotTag);
  host->GetShadowRoot()->AppendChild(default_slot);
  GetDocument().GetSlotAssignmentEngine().RecalcSlotAssignments();
  EXPECT_FALSE(GetDocument().GetStyleEngine().HasFlatTreeMovedNodes());

  // Unslotting the text node via RemovedFromFlatTree() should also not queue
  // it in flat_tree_moved_nodes_.
  UpdateAllLifecyclePhasesForTest();
  default_slot->remove();
  GetDocument().GetSlotAssignmentEngine().RecalcSlotAssignments();
  EXPECT_FALSE(GetDocument().GetStyleEngine().HasFlatTreeMovedNodes());
}

TEST_F(DisplayLockContextTest,
       UpdateTopLayerAncestorLocksKeepsLockedDialogBackdrop) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #dlg { contain: strict; width: 200px; height: 200px; }
    </style>
    <dialog id="dlg">dialog</dialog>
    <div id="a"><div id="x"></div></div>
    <div id="b"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* dlg =
      To<HTMLDialogElement>(GetDocument().getElementById(AtomicString("dlg")));
  auto* b = GetDocument().getElementById(AtomicString("b"));
  auto* x = GetDocument().getElementById(AtomicString("x"));

  dlg->showModal(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(dlg->GetLayoutObject());
  ASSERT_TRUE(dlg->GetPseudoElement(kPseudoIdBackdrop));

  dlg->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(dlg->GetDisplayLockContext()->IsLocked());
  ASSERT_TRUE(dlg->GetLayoutObject());
  ASSERT_TRUE(dlg->GetPseudoElement(kPseudoIdBackdrop));
  ASSERT_TRUE(dlg->GetPseudoElement(kPseudoIdBackdrop)->GetLayoutObject());

  // Trigger UpdateTopLayerElementAncestorLocks() via an unrelated flat-tree
  // move. #dlg and its own ::backdrop must stay attached.
  b->moveBefore(x, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(dlg->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(dlg->GetLayoutObject());
  ASSERT_TRUE(dlg->GetPseudoElement(kPseudoIdBackdrop));
  EXPECT_TRUE(dlg->GetPseudoElement(kPseudoIdBackdrop)->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       ScrollMarkerGroupCleanHiddenAndStyleForcedBehavior) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #hidden_lock { content-visibility: hidden; }
      #auto_lock { content-visibility: auto; }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open">
        <div style="height: 5000px"></div>
        <slot name="a"></slot>
        <div style="overflow: auto; height: 100px; scroll-marker-group: after">
          <div style="height: 5000px"></div>
          <slot name="b"></slot>
        </div>
      </template>
      <div id="hidden_wrapper" slot="a">
        <div id="outer_hidden">
          <div id="hidden_lock">
            <div id="hidden_inner">x</div>
          </div>
        </div>
      </div>
      <div id="auto_wrapper" slot="a">
        <div id="outer_auto">
          <div id="auto_lock">
            <div id="auto_inner">x</div>
          </div>
        </div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* hidden_wrapper =
      GetDocument().getElementById(AtomicString("hidden_wrapper"));
  auto* outer_hidden =
      GetDocument().getElementById(AtomicString("outer_hidden"));
  auto* hidden_lock = GetDocument().getElementById(AtomicString("hidden_lock"));
  auto* hidden_inner =
      GetDocument().getElementById(AtomicString("hidden_inner"));
  auto* auto_wrapper =
      GetDocument().getElementById(AtomicString("auto_wrapper"));
  auto* outer_auto = GetDocument().getElementById(AtomicString("outer_auto"));
  auto* auto_lock = GetDocument().getElementById(AtomicString("auto_lock"));
  auto* auto_inner = GetDocument().getElementById(AtomicString("auto_inner"));
  ASSERT_TRUE(hidden_wrapper && outer_hidden && hidden_lock && hidden_inner &&
              auto_wrapper && outer_auto && auto_lock && auto_inner);

  auto* hidden_context = hidden_lock->GetDisplayLockContext();
  auto* auto_context = auto_lock->GetDisplayLockContext();
  ASSERT_TRUE(hidden_context && auto_context);
  ASSERT_TRUE(hidden_context->IsLocked());
  ASSERT_TRUE(auto_context->IsLocked());

  // Force initial layout of descendants while in slot "a" so both locks have
  // clean style and their descendants have layout objects.
  {
    auto force_hidden = GetScopedForcedUpdate(
        hidden_inner, DisplayLockContext::ForcedPhase::kLayout);
    auto force_auto = GetScopedForcedUpdate(
        auto_inner, DisplayLockContext::ForcedPhase::kLayout);
    UpdateAllLifecyclePhasesForTest();
  }
  ASSERT_TRUE(hidden_context->IsLocked());
  ASSERT_TRUE(auto_context->IsLocked());

  // Reassign both wrappers into the scroll-marker-group scroller and re-attach
  // descendants via a forced layout while neither lock has been restyled yet.
  hidden_wrapper->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  auto_wrapper->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  {
    auto force_hidden = GetScopedForcedUpdate(
        hidden_inner, DisplayLockContext::ForcedPhase::kLayout);
    auto force_auto = GetScopedForcedUpdate(
        auto_inner, DisplayLockContext::ForcedPhase::kLayout);
    UpdateAllLifecyclePhasesForTest();
  }
  ASSERT_TRUE(hidden_context->IsLocked());
  ASSERT_TRUE(auto_context->IsLocked());
  ASSERT_FALSE(hidden_context->ShouldLayoutChildren());
  ASSERT_FALSE(auto_context->ShouldLayoutChildren());

  // For content-visibility: hidden, enabling scroll-marker-group during style
  // recalc does not allow child layout and must not mark ancestors for layout.
  hidden_inner->GetLayoutObject()->SetNeedsLayout("test");
  ASSERT_TRUE(hidden_lock->GetLayoutObject()->ChildNeedsFullLayout());
  ASSERT_FALSE(outer_hidden->GetLayoutObject()->NeedsLayout());
  hidden_lock->SetInlineStyleProperty(CSSPropertyID::kOutlineOffset, "1px");
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(hidden_context->ShouldLayoutChildren());
  EXPECT_FALSE(outer_hidden->GetLayoutObject()->NeedsLayout());

  // Switching hidden -> auto while HasScrollerWithScrollMarkerGroup() is
  // already true transitions child layout to allowed and must mark ancestors.
  hidden_lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility,
                                      "auto");
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(hidden_context->IsLocked());
  EXPECT_TRUE(hidden_context->ShouldLayoutChildren());
  EXPECT_TRUE(outer_hidden->GetLayoutObject()->ChildNeedsFullLayout());

  // Enabling scroll-marker-group on a clean auto lock does not spuriously dirty
  // ancestors.
  ASSERT_FALSE(auto_lock->GetLayoutObject()->NeedsLayout());
  ASSERT_FALSE(outer_auto->GetLayoutObject()->NeedsLayout());
  auto_lock->SetInlineStyleProperty(CSSPropertyID::kOutlineOffset, "1px");
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(auto_context->ShouldLayoutChildren());
  EXPECT_FALSE(outer_auto->GetLayoutObject()->NeedsLayout());

  // Disabling scroll-marker-group while child_layout_was_blocked_ is set must
  // not mark ancestors; re-enabling must update child style during recalc and
  // propagate blocked layout dirty bits to ancestors.
  auto_wrapper->setAttribute(html_names::kSlotAttr, AtomicString("a"));
  UpdateAllLifecyclePhasesForTest();
  auto_context->NotifyChildLayoutWasBlocked();
  auto_lock->SetInlineStyleProperty(CSSPropertyID::kOutlineOffset, "2px");
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(auto_context->ShouldLayoutChildren());
  EXPECT_FALSE(outer_auto->GetLayoutObject()->NeedsLayout());

  auto_wrapper->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  UpdateAllLifecyclePhasesForTest();
  auto_context->NotifyChildLayoutWasBlocked();
  auto_inner->SetInlineStyleProperty(CSSPropertyID::kColor, "green");
  ASSERT_TRUE(auto_lock->ChildNeedsStyleRecalc());
  ASSERT_FALSE(outer_auto->ChildNeedsStyleRecalc());

  auto_lock->SetInlineStyleProperty(CSSPropertyID::kOutlineOffset, "3px");
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(auto_context->ShouldStyleChildren());
  EXPECT_TRUE(auto_context->ShouldLayoutChildren());
  EXPECT_FALSE(auto_lock->ChildNeedsStyleRecalc());
  EXPECT_FALSE(auto_inner->NeedsStyleRecalc());
  EXPECT_TRUE(outer_auto->GetLayoutObject()->ChildNeedsFullLayout());
  UpdateAllLifecyclePhasesForTest();

  // With a style-only forced scope (kStyleAndLayoutTree), layout is still
  // blocked, so enabling scroll-marker-group must still propagate layout dirty
  // bits independently of ShouldStyleChildren().
  auto_wrapper->setAttribute(html_names::kSlotAttr, AtomicString("a"));
  auto_lock->SetInlineStyleProperty(CSSPropertyID::kOutlineOffset, "4px");
  {
    auto force_auto = GetScopedForcedUpdate(
        auto_inner, DisplayLockContext::ForcedPhase::kLayout);
    UpdateAllLifecyclePhasesForTest();
  }
  auto_wrapper->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  {
    auto force_auto = GetScopedForcedUpdate(
        auto_inner, DisplayLockContext::ForcedPhase::kLayout);
    UpdateAllLifecyclePhasesForTest();
  }
  ASSERT_FALSE(auto_context->ShouldLayoutChildren());
  auto_inner->GetLayoutObject()->SetNeedsLayout("test");
  ASSERT_TRUE(auto_lock->GetLayoutObject()->ChildNeedsFullLayout());
  ASSERT_FALSE(outer_auto->GetLayoutObject()->NeedsLayout());
  {
    auto forced_style_only = GetScopedForcedUpdate(
        auto_inner, DisplayLockContext::ForcedPhase::kStyleAndLayoutTree);
    ASSERT_TRUE(auto_context->ShouldStyleChildren());
    ASSERT_FALSE(auto_context->ShouldLayoutChildren());
    auto_lock->SetInlineStyleProperty(CSSPropertyID::kOutlineOffset, "5px");
    GetDocument().UpdateStyleAndLayoutTree();
    EXPECT_TRUE(auto_context->ShouldLayoutChildren());
    EXPECT_TRUE(outer_auto->GetLayoutObject()->ChildNeedsFullLayout());
  }
}

TEST_F(DisplayLockContextTest,
       ScrollMarkerGroupGridWithNeedsSimplifiedLayoutOnly) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #grid_lock {
        content-visibility: auto;
        display: grid;
        position: relative;
        width: 100px;
        height: 100px;
      }
      #oof {
        position: absolute;
        left: 0;
        top: 0;
        width: 10px;
        height: 10px;
      }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open">
        <div style="height: 5000px"></div>
        <slot name="a"></slot>
        <div style="overflow: auto; height: 200px; scroll-marker-group: after">
          <div style="height: 5000px"></div>
          <slot name="b"></slot>
        </div>
      </template>
      <div id="wrapper" slot="a">
        <div id="outer">
          <div id="grid_lock">
            <div id="item">item</div>
            <div id="oof">x</div>
          </div>
        </div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* wrapper = GetDocument().getElementById(AtomicString("wrapper"));
  auto* outer = GetDocument().getElementById(AtomicString("outer"));
  auto* grid_lock = GetDocument().getElementById(AtomicString("grid_lock"));
  auto* oof =
      DynamicTo<HTMLElement>(GetDocument().getElementById(AtomicString("oof")));
  ASSERT_TRUE(wrapper && outer && grid_lock && oof);

  auto* context = grid_lock->GetDisplayLockContext();
  ASSERT_TRUE(context);
  ASSERT_TRUE(context->IsLocked());

  // Force initial layout while in slot "a" so #grid_lock has clean style, then
  // reassign #wrapper into the scroll-marker-group scroller and re-attach
  // descendants so cached grid placement is populated while
  // HasScrollerWithScrollMarkerGroup() is still false.
  oof->offsetTopForBinding();
  wrapper->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  oof->offsetTopForBinding();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(context->IsLocked());
  ASSERT_FALSE(context->ShouldLayoutChildren());
  ASSERT_FALSE(grid_lock->GetLayoutObject()->IsGridPlacementDirty());

  // Dirty only the OOF child while locked so #grid_lock has
  // NeedsSimplifiedLayoutOnly() with its cached fragment intact.
  To<Text>(oof->firstChild())->setData("updated");
  ASSERT_TRUE(grid_lock->GetLayoutObject()->NeedsSimplifiedLayoutOnly());
  ASSERT_FALSE(outer->GetLayoutObject()->NeedsLayout());

  grid_lock->SetInlineStyleProperty(CSSPropertyID::kOutlineOffset, "1px");
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(grid_lock->GetLayoutObject()->ChildNeedsFullLayout());
  EXPECT_TRUE(outer->GetLayoutObject()->ChildNeedsFullLayout());

  // Full lifecycle update runs full child layout on #grid_lock and recomputes
  // cached grid placement without hitting DCHECK(HasCachedPlacementData()).
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(grid_lock->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(grid_lock->GetLayoutObject()->IsGridPlacementDirty());
  auto* item = GetDocument().getElementById(AtomicString("item"));
  ASSERT_TRUE(item);
  bool found_item = false;
  for (const auto& link : To<LayoutBox>(grid_lock->GetLayoutObject())
                              ->GetPhysicalFragment(0)
                              ->Children()) {
    if (link->GetLayoutObject() == item->GetLayoutObject()) {
      found_item = true;
    }
  }
  EXPECT_TRUE(found_item);
}

TEST_F(DisplayLockContextTest,
       PositionTrySpeculativeFallbackDoesNotLeakSkippedContainerRecalc) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #cb { position: relative; width: 200px; height: 200px; }
      #anchor { anchor-name: --a; width: 50px; height: 50px; }
      @position-try --overflow-try {
        left: 180px; top: 180px; width: 100px; height: 100px;
      }
      #oof {
        position: absolute; position-anchor: --a; container-type: anchored;
        left: 180px; top: 180px; width: 100px; height: 100px;
        position-try-fallbacks: --overflow-try;
      }
      #scroller { overflow: auto; height: 50px; }
      @container anchored(fallback: --overflow-try) {
        #scroller { scroll-marker-group: after; }
      }
      #locked { content-visibility: auto; }
      #inner_cq { container-type: inline-size; }
      #child { display: inline; }
    </style>
    <div id="cb">
      <div id="anchor"></div>
      <div id="oof">
        <div id="scroller">
          <div style="height: 5000px"></div>
          <div id="locked">
            <div id="inner_cq">
              <div id="child"></div>
              <div id="content">text</div>
            </div>
          </div>
        </div>
      </div>
    </div>
  )HTML");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_FALSE(GetDocument().GetStyleEngine().SkippedContainerRecalc());
}

TEST_F(DisplayLockContextTest,
       ScrollMarkerGroupSimplifiedLayoutDuringInterleavedContainerQuery) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #subtree_root { contain: strict; width: 300px; height: 200px; }
      #outer_cq { container-type: inline-size; width: 200px; }
      #locked {
        content-visibility: auto;
        position: relative;
        width: 100px;
        height: 100px;
      }
      #oof {
        position: absolute;
        left: 0;
        top: 0;
        width: 10px;
        height: 10px;
      }
    </style>
    <div id="outside">
      <div id="subtree_root">
        <div id="sibling">s</div>
        <div id="outer_cq">
          <div id="trigger">a</div>
          <div id="slot_host">
            <template shadowrootmode="open">
              <div style="height: 5000px"></div>
              <slot name="a"></slot>
              <div style="overflow: auto; height: 100px; scroll-marker-group: after">
                <div style="height: 5000px"></div>
                <slot name="b"></slot>
              </div>
            </template>
            <div id="wrapper" slot="a">
              <div id="locked">
                <div>item</div>
                <div id="oof">x</div>
              </div>
            </div>
          </div>
        </div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* outside = GetDocument().getElementById(AtomicString("outside"));
  auto* subtree_root =
      GetDocument().getElementById(AtomicString("subtree_root"));
  auto* sibling = GetDocument().getElementById(AtomicString("sibling"));
  auto* outer_cq = GetDocument().getElementById(AtomicString("outer_cq"));
  auto* trigger = GetDocument().getElementById(AtomicString("trigger"));
  auto* wrapper = GetDocument().getElementById(AtomicString("wrapper"));
  auto* locked = GetDocument().getElementById(AtomicString("locked"));
  auto* oof =
      DynamicTo<HTMLElement>(GetDocument().getElementById(AtomicString("oof")));
  ASSERT_TRUE(outside && subtree_root && sibling && outer_cq && trigger &&
              wrapper && locked && oof);

  auto* context = locked->GetDisplayLockContext();
  ASSERT_TRUE(context);
  ASSERT_TRUE(context->IsLocked());
  ASSERT_FALSE(context->ShouldLayoutChildren());

  // Force initial layout while in slot "a" so #locked has clean style, then
  // reassign #wrapper into the scroll-marker-group scroller and re-attach #oof
  // so #locked has a cached fragment while HasScrollerWithScrollMarkerGroup()
  // is still false.
  oof->offsetTopForBinding();
  wrapper->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  oof->offsetTopForBinding();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(context->IsLocked());
  ASSERT_FALSE(context->ShouldLayoutChildren());

  // Mark #locked with NeedsSimplifiedLayoutOnly() and #outer_cq with
  // ChildNeedsFullLayout() without pre-populating subtree layout roots so
  // #outer_cq skips style recalc and resumes during subtree layout rooted at
  // #subtree_root.
  oof->GetLayoutObject()->SetNeedsLayout("test", kMarkOnlyThis);
  oof->GetLayoutObject()->MarkContainerChainForLayout(
      /*schedule_relayout=*/false);
  trigger->GetLayoutObject()->SetNeedsLayout("test", kMarkOnlyThis);
  outer_cq->GetLayoutObject()->SetChildNeedsLayout(kMarkOnlyThis);
  ASSERT_TRUE(subtree_root->GetLayoutObject()->IsRelayoutBoundary());
  ASSERT_TRUE(locked->GetLayoutObject()->NeedsSimplifiedLayoutOnly());
  ASSERT_TRUE(outer_cq->GetLayoutObject()->ChildNeedsFullLayout());
  ASSERT_FALSE(outer_cq->GetLayoutObject()->SelfNeedsFullLayout());
  ASSERT_FALSE(outside->GetLayoutObject()->NeedsLayout());
  ASSERT_FALSE(GetDocument().View()->HasSubtreeLayoutRoots());

  // Style recalc dirties #sibling (scheduling #subtree_root as a subtree layout
  // root with ChildNeedsFullLayout() only) and skips #outer_cq. During
  // PerformLayout(), #locked's non-layout style change enables
  // scroll-marker-group; MarkForLayoutIfNeeded() upgrades #locked to full child
  // layout so propagation stops at #outer_cq rather than walking past
  // #subtree_root to #outside / LayoutView.
  sibling->SetInlineStyleProperty(CSSPropertyID::kWidth, "50px");
  locked->SetInlineStyleProperty(CSSPropertyID::kOutlineOffset, "1px");
  GetDocument().UpdateStyleAndLayoutTreeForThisDocument();
  ASSERT_TRUE(outer_cq->SkippedContainerStyleRecalc());
  ASSERT_TRUE(GetDocument().View()->HasSubtreeLayoutRoots());
  ASSERT_FALSE(GetDocument().GetLayoutView()->NeedsLayout());
  ASSERT_FALSE(outside->GetLayoutObject()->NeedsLayout());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(context->IsLocked());
  EXPECT_TRUE(context->ShouldLayoutChildren());
  EXPECT_FALSE(outside->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(subtree_root->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(locked->GetLayoutObject()->NeedsLayout());
}

TEST_F(DisplayLockContextTest, ScrollMarkerGroupWithStashedScrollOffset) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #scroller_lock {
        content-visibility: auto;
        overflow: auto;
        width: 100px;
        height: 100px;
      }
      #tall {
        height: 1000px;
      }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open">
        <slot name="a"></slot>
        <div style="overflow: auto; height: 200px; scroll-marker-group: after">
          <slot name="b"></slot>
        </div>
      </template>
      <div id="wrapper" slot="a">
        <div id="spacer"></div>
        <div id="outer">
          <div id="scroller_lock">
            <div id="tall"></div>
          </div>
        </div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* wrapper = GetDocument().getElementById(AtomicString("wrapper"));
  auto* spacer = GetDocument().getElementById(AtomicString("spacer"));
  auto* outer = GetDocument().getElementById(AtomicString("outer"));
  auto* scroller_lock =
      GetDocument().getElementById(AtomicString("scroller_lock"));
  auto* tall = DynamicTo<HTMLElement>(
      GetDocument().getElementById(AtomicString("tall")));
  ASSERT_TRUE(wrapper && spacer && outer && scroller_lock && tall);

  auto* context = scroller_lock->GetDisplayLockContext();
  ASSERT_TRUE(context);
  ASSERT_FALSE(context->IsLocked());

  // Scroll the scroller while unlocked in slot "a", then push it offscreen so
  // it locks and stashes its scroll offset.
  scroller_lock->setScrollTop(100);
  ASSERT_FLOAT_EQ(scroller_lock->scrollTop(), 100.f);

  spacer->SetInlineStyleProperty(CSSPropertyID::kHeight, "5000px");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  // Force layout while in slot "a" so style is clean, then reassign #wrapper
  // into the scroll-marker-group scroller and force layout again so
  // DidLayoutChildren() clears child_layout_was_blocked_ while keeping the
  // stashed scroll offset and HasScrollerWithScrollMarkerGroup() false.
  tall->offsetTopForBinding();
  wrapper->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  tall->offsetTopForBinding();
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(context->IsLocked());
  ASSERT_FALSE(context->ShouldLayoutChildren());
  ASSERT_TRUE(HasStashedScrollOffset(context));
  ASSERT_FALSE(scroller_lock->GetLayoutObject()->NeedsLayout());
  ASSERT_FALSE(outer->GetLayoutObject()->NeedsLayout());

  // Allowing child layout via scroll-marker-group during style recalc while
  // still locked must not mark ancestors for layout just for the stashed scroll
  // offset (which is only restored once unlocked).
  scroller_lock->SetInlineStyleProperty(CSSPropertyID::kOutlineOffset, "1px");
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(context->IsLocked());
  EXPECT_TRUE(context->ShouldLayoutChildren());
  EXPECT_TRUE(HasStashedScrollOffset(context));
  EXPECT_FALSE(scroller_lock->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(outer->GetLayoutObject()->NeedsLayout());

  // Unlocking later must mark full child layout and restore the stashed scroll
  // offset.
  scroller_lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility,
                                        "visible");
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(context->IsLocked());
  EXPECT_TRUE(scroller_lock->GetLayoutObject()->ChildNeedsFullLayout());
  EXPECT_TRUE(outer->GetLayoutObject()->ChildNeedsFullLayout());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(HasStashedScrollOffset(context));
  EXPECT_FLOAT_EQ(scroller_lock->scrollTop(), 100.f);
}

TEST_F(DisplayLockContextTest,
       KillswitchDisabledUpgradeForcedScopeUnderScrollMarkerGroup) {
  ScopedDisplayLockPropagateDirtyBitsWhenAllowedForTest disabled(false);
  ResizeAndFocus();
  PageTestBase::LoadAhem(*GetDocument().GetFrame());
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      #locked { content-visibility: auto; width: 200px; }
      #target { display: inline-block; font: 10px/1 Ahem; }
    </style>
    <div id="slot_host">
      <template shadowrootmode="open">
        <div style="height: 5000px"></div>
        <slot name="a"></slot>
        <div style="overflow: auto; height: 100px; scroll-marker-group: after">
          <div style="height: 5000px"></div>
          <slot name="b"></slot>
        </div>
      </template>
      <div id="wrapper" slot="a">
        <div id="outer">
          <div id="locked">
            <div id="target">a</div>
          </div>
        </div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* wrapper = GetDocument().getElementById(AtomicString("wrapper"));
  auto* outer = GetDocument().getElementById(AtomicString("outer"));
  auto* locked = GetDocument().getElementById(AtomicString("locked"));
  auto* target = DynamicTo<HTMLElement>(
      GetDocument().getElementById(AtomicString("target")));
  ASSERT_TRUE(wrapper && outer && locked && target);
  ASSERT_TRUE(locked->GetDisplayLockContext()->IsLocked());

  int initial_width = target->offsetWidthForBinding();
  ASSERT_EQ(initial_width, 10);
  wrapper->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  ASSERT_EQ(target->offsetWidthForBinding(), initial_width);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(locked->GetDisplayLockContext()->ShouldLayoutChildren());

  To<Text>(target->firstChild())->setData("aaaaaaaaaa");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(locked->GetLayoutObject()->ChildNeedsFullLayout());
  ASSERT_FALSE(outer->GetLayoutObject()->NeedsLayout());

  locked->SetInlineStyleProperty(CSSPropertyID::kOutlineOffset, "1px");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(locked->GetDisplayLockContext()->ShouldLayoutChildren());
  ASSERT_TRUE(locked->GetLayoutObject()->ChildNeedsFullLayout());
  ASSERT_FALSE(outer->GetLayoutObject()->NeedsLayout());

  EXPECT_EQ(target->offsetWidthForBinding(), 100);
}

TEST_F(DisplayLockContextTest,
       ForceAlreadyDirtyLockWithNewDirtyChildUnderDirtyParent) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      .on #target { color: rgb(0, 128, 0); }
      #locked { content-visibility: hidden; }
    </style>
    <div id="ancestor">
      <div id="parent">
        <div id="locked">
          <div id="middle">
            <div id="target">e</div>
            <div id="dirty_child">f</div>
          </div>
        </div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* ancestor = GetDocument().getElementById(AtomicString("ancestor"));
  auto* parent = GetDocument().getElementById(AtomicString("parent"));
  auto* locked = GetDocument().getElementById(AtomicString("locked"));
  auto* target = GetDocument().getElementById(AtomicString("target"));
  auto* dirty_child = DynamicTo<HTMLElement>(
      GetDocument().getElementById(AtomicString("dirty_child")));
  ASSERT_TRUE(ancestor && parent && locked && target && dirty_child);

  dirty_child->offsetWidthForBinding();
  UpdateAllLifecyclePhasesForTest();

  // Dirty #parent and #locked before #locked acquires ChildNeedsStyleRecalc(),
  // then dirty #dirty_child and arm a pending invalidation on #target. Forcing
  // #locked must still promote #parent's single root even though #locked
  // already needed style recalc.
  parent->SetInlineStyleProperty(CSSPropertyID::kColor, "rgb(0, 0, 255)");
  locked->SetInlineStyleProperty(CSSPropertyID::kOutlineWidth, "3px");
  dirty_child->SetInlineStyleProperty(CSSPropertyID::kColor, "rgb(255, 0, 0)");
  ancestor->classList().Add(AtomicString("on"));

  {
    auto scope = GetScopedForcedUpdate(
        dirty_child, DisplayLockContext::ForcedPhase::kStyleAndLayoutTree);
    GetDocument().UpdateStyleAndLayoutTree();
  }

  EXPECT_FALSE(parent->NeedsStyleRecalc());
  EXPECT_FALSE(locked->NeedsStyleRecalc());
  EXPECT_EQ(
      parent->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()),
      Color::FromRGB(0, 0, 255));
  EXPECT_EQ(
      target->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()),
      Color::FromRGB(0, 128, 0));
}

TEST_F(DisplayLockContextTest, MoveBeforePreservesLockedElement) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <div id="parent1">
      <div id="lock" style="content-visibility: hidden">a</div>
    </div>
    <div id="parent2"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* parent2 = GetDocument().getElementById(AtomicString("parent2"));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  ASSERT_TRUE(parent2 && lock);
  ASSERT_TRUE(lock->GetDisplayLockContext()->IsLocked());

  parent2->moveBefore(lock, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(lock->GetDisplayLockContext()->IsLocked());
}

TEST_F(DisplayLockContextTest, ForceUnlockPreservesRequestedState) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #target {
        display: inline;
        content-visibility: hidden;
      }
      #target.block {
        display: block;
      }
    </style>
    <div id="target"><span id="child">text</span></div>
  )HTML");

  auto* target = GetDocument().getElementById(AtomicString("target"));
  auto* child = GetDocument().getElementById(AtomicString("child"));
  auto* context = target->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_FALSE(context->IsLocked());
  EXPECT_TRUE(context->IsForceUnlocked());
  EXPECT_EQ(context->GetState(), EContentVisibility::kHidden);
  EXPECT_FALSE(target->GetComputedStyle()->SkipsContents());
  EXPECT_TRUE(child->GetComputedStyle());

  // Becoming eligible clears force-unlock, locks, and sets `SkipsContents`.
  target->classList().Add(AtomicString("block"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(context->IsLocked());
  EXPECT_FALSE(context->IsForceUnlocked());
  EXPECT_EQ(context->GetState(), EContentVisibility::kHidden);
  EXPECT_TRUE(target->GetComputedStyle()->SkipsContents());

  // Becoming ineligible again sets force-unlock while preserving `state_`, and
  // switching to `content-visibility: visible` clears force-unlock.
  target->classList().Remove(AtomicString("block"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(context->IsLocked());
  EXPECT_TRUE(context->IsForceUnlocked());
  EXPECT_EQ(context->GetState(), EContentVisibility::kHidden);
  EXPECT_FALSE(target->GetComputedStyle()->SkipsContents());

  target->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(context->IsLocked());
  EXPECT_FALSE(context->IsForceUnlocked());
  EXPECT_EQ(context->GetState(), EContentVisibility::kVisible);
}

TEST_F(DisplayLockContextTest, MoveBeforeUpdatesFocusDisplayLockState) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      .spacer { height: 5000px; }
      #lock { content-visibility: auto; }
    </style>
    <div id="outside"><button id="btn">click</button></div>
    <div class="spacer"></div>
    <div id="lock"><div id="inner">inner</div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* outside = GetDocument().getElementById(AtomicString("outside"));
  auto* btn =
      DynamicTo<HTMLElement>(GetDocument().getElementById(AtomicString("btn")));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  ASSERT_TRUE(outside && btn && lock);
  auto* context = lock->GetDisplayLockContext();
  ASSERT_TRUE(context && context->IsLocked());

  btn->Focus();
  ASSERT_EQ(GetDocument().FocusedElement(), btn);

  lock->moveBefore(btn, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(context->IsLocked());
  EXPECT_EQ(GetDocument().FocusedElement(), btn);

  outside->moveBefore(btn, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(context->IsLocked());

  lock->moveBefore(btn, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(context->IsLocked());

  outside->moveBefore(btn, nullptr, ASSERT_NO_EXCEPTION);
  btn->blur();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(context->IsLocked());
}

TEST_F(DisplayLockContextTest,
       SlotReassignmentAndUnslottingUpdateFocusDisplayLockState) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <style>
          .spacer { height: 5000px; }
          #lock { content-visibility: auto; }
        </style>
        <slot name="open"></slot>
        <div style="display: none"><slot name="hidden"></slot></div>
        <div class="spacer"></div>
        <div id="lock"><slot name="locked"></slot></div>
      </template>
      <button id="btn" slot="open">click</button>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* btn =
      DynamicTo<HTMLElement>(GetDocument().getElementById(AtomicString("btn")));
  ASSERT_TRUE(host && host->GetShadowRoot() && btn);
  auto* lock = host->GetShadowRoot()->getElementById(AtomicString("lock"));
  ASSERT_TRUE(lock);
  auto* context = lock->GetDisplayLockContext();
  ASSERT_TRUE(context && context->IsLocked());

  btn->Focus();
  ASSERT_EQ(GetDocument().FocusedElement(), btn);

  // Reassigning a focused element into a locked slot unlocks the ancestor lock.
  btn->setAttribute(html_names::kSlotAttr, AtomicString("locked"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(context->IsLocked());
  EXPECT_EQ(GetDocument().FocusedElement(), btn);

  // Reassigning it back out locks the ancestor again.
  btn->setAttribute(html_names::kSlotAttr, AtomicString("open"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(context->IsLocked());

  // Unslotting a focused element also locks the old ancestor.
  btn->setAttribute(html_names::kSlotAttr, AtomicString("locked"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(context->IsLocked());

  btn->removeAttribute(html_names::kSlotAttr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(context->IsLocked());

  // Unslotting and clearing focus before the next lifecycle must still lock
  // the old ancestor even though focused_element_ is cleared before slot
  // recalc.
  btn->setAttribute(html_names::kSlotAttr, AtomicString("open"));
  UpdateAllLifecyclePhasesForTest();
  btn->Focus();
  ASSERT_EQ(GetDocument().FocusedElement(), btn);
  btn->setAttribute(html_names::kSlotAttr, AtomicString("locked"));
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(context->IsLocked());

  btn->removeAttribute(html_names::kSlotAttr);
  GetDocument().ClearFocusedElement();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(context->IsLocked());

  // Moving to a display:none slot and clearing focus before the next lifecycle
  // must also lock the old ancestor.
  btn->setAttribute(html_names::kSlotAttr, AtomicString("open"));
  UpdateAllLifecyclePhasesForTest();
  btn->Focus();
  ASSERT_EQ(GetDocument().FocusedElement(), btn);
  btn->setAttribute(html_names::kSlotAttr, AtomicString("locked"));
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(context->IsLocked());

  btn->setAttribute(html_names::kSlotAttr, AtomicString("hidden"));
  GetDocument().ClearFocusedElement();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(context->IsLocked());
}

TEST_F(DisplayLockContextTest,
       ForcedUpdateSucceedsWhenMoveBeforeLocksFocusDisplayLock) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      .spacer { height: 5000px; }
      #lock { content-visibility: auto; }
      #inner { color: rgb(0, 0, 0); height: 10px; }
    </style>
    <div id="outside"><button id="btn">click</button></div>
    <div class="spacer"></div>
    <div id="lock"><div id="inner">inner</div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* outside = GetDocument().getElementById(AtomicString("outside"));
  auto* btn =
      DynamicTo<HTMLElement>(GetDocument().getElementById(AtomicString("btn")));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* inner = DynamicTo<HTMLElement>(
      GetDocument().getElementById(AtomicString("inner")));
  ASSERT_TRUE(outside && btn && lock && inner);
  auto* context = lock->GetDisplayLockContext();
  ASSERT_TRUE(context && context->IsLocked());

  // Focus `btn` inside `#lock` so `#lock` unlocks and there are no locked
  // display locks in the document.
  btn->Focus();
  lock->moveBefore(btn, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(context->IsLocked());
  ASSERT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);

  // Move `btn` out of `#lock` and mutate `#inner` before the next lifecycle,
  // then trigger a forced style/layout update on `#inner`. `#lock` locks
  // synchronously during the update, so it must still be forced for `#inner`.
  outside->moveBefore(btn, nullptr, ASSERT_NO_EXCEPTION);
  inner->SetInlineStyleProperty(CSSPropertyID::kColor, "rgb(0, 128, 0)");
  inner->SetInlineStyleProperty(CSSPropertyID::kHeight, "123px");
  GetDocument().UpdateStyleAndLayoutForNode(inner, DocumentUpdateReason::kTest);

  EXPECT_TRUE(context->IsLocked());
  EXPECT_FALSE(inner->NeedsStyleRecalc());
  ASSERT_TRUE(inner->GetComputedStyle());
  EXPECT_EQ(
      inner->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()),
      Color(0, 128, 0));
  ASSERT_TRUE(inner->GetLayoutBox());
  EXPECT_EQ(inner->GetLayoutBox()->StitchedSize().height, LayoutUnit(123));
}

TEST_F(DisplayLockContextTest,
       FocusedDisplayLockBookkeepingAcrossUnlockAndRelock) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      .spacer { height: 5000px; }
      #lock { content-visibility: auto; }
    </style>
    <div id="outside"><button id="btn">click</button></div>
    <div class="spacer"></div>
    <div id="lock"><div id="inner">inner</div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto& state = GetDocument().GetDisplayLockDocumentState();
  auto* outside = GetDocument().getElementById(AtomicString("outside"));
  auto* btn =
      DynamicTo<HTMLElement>(GetDocument().getElementById(AtomicString("btn")));
  auto* lock = DynamicTo<HTMLElement>(
      GetDocument().getElementById(AtomicString("lock")));
  ASSERT_TRUE(outside && btn && lock);
  auto* context = lock->GetDisplayLockContext();
  ASSERT_TRUE(context && context->IsLocked());
  EXPECT_EQ(state.FocusedDisplayLockCount(), 0);

  btn->Focus();
  lock->moveBefore(btn, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(context->IsLocked());
  EXPECT_TRUE(context->SubtreeHasFocus());
  EXPECT_EQ(state.FocusedDisplayLockCount(), 1);

  // Switching to content-visibility: visible keeps the context tracked while
  // focus remains in its subtree, and clears it once focus moves out.
  lock->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(context->IsLocked());
  EXPECT_TRUE(context->SubtreeHasFocus());
  EXPECT_EQ(state.FocusedDisplayLockCount(), 1);

  outside->moveBefore(btn, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(context->SubtreeHasFocus());
  EXPECT_EQ(state.FocusedDisplayLockCount(), 0);

  // Switching back to content-visibility: auto off-screen must lock again.
  lock->RemoveInlineStyleProperty(CSSPropertyID::kContentVisibility);
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(context->IsLocked());
  EXPECT_EQ(state.FocusedDisplayLockCount(), 0);
}

TEST_F(DisplayLockContextTest,
       FocusedDisplayLockBookkeepingOnDisconnectAdoptAndGC) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <style>
          .spacer { height: 5000px; }
          #lock { content-visibility: auto; }
        </style>
        <div class="spacer"></div>
        <div id="lock"><slot></slot></div>
      </template>
      <button id="btn">click</button>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto& state = GetDocument().GetDisplayLockDocumentState();
  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* btn =
      DynamicTo<HTMLElement>(GetDocument().getElementById(AtomicString("btn")));
  ASSERT_TRUE(host && host->GetShadowRoot() && btn);
  auto* lock = host->GetShadowRoot()->getElementById(AtomicString("lock"));
  ASSERT_TRUE(lock);
  WeakPersistent<DisplayLockContext> weak_context =
      lock->GetDisplayLockContext();
  ASSERT_TRUE(weak_context);

  btn->Focus();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetDocument().FocusedElement(), btn);
  EXPECT_TRUE(weak_context->SubtreeHasFocus());
  EXPECT_EQ(state.FocusedDisplayLockCount(), 1);

  // Disconnecting the shadow-tree lock while the light-DOM button stays
  // focused immediately clears focus tracking on the disconnected context.
  lock->remove();
  EXPECT_EQ(GetDocument().FocusedElement(), btn);
  EXPECT_FALSE(weak_context->SubtreeHasFocus());
  EXPECT_EQ(state.FocusedDisplayLockCount(), 0);

  // Adopting into another document transfers bookkeeping cleanly.
  Persistent<Document> other_document =
      Document::CreateForTest(*GetDocument().GetExecutionContext());
  other_document->adoptNode(lock, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(state.DisplayLockCount(), 0);
  EXPECT_EQ(state.FocusedDisplayLockCount(), 0);
  EXPECT_EQ(other_document->GetDisplayLockDocumentState().DisplayLockCount(),
            1);
  EXPECT_EQ(
      other_document->GetDisplayLockDocumentState().FocusedDisplayLockCount(),
      0);

  // Recalculate slot assignments (clearing the shadow root's stale slot list
  // entry referencing `lock`'s `<slot>` child) and drain pending state-change
  // tasks so Oilpan can collect `lock` and its DisplayLockContext and clear the
  // weak sets.
  UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();
  host = nullptr;
  btn = nullptr;
  lock = nullptr;
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);
  EXPECT_FALSE(weak_context);
  EXPECT_EQ(GetDocument().GetDisplayLockDocumentState().DisplayLockCount(), 0);
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().FocusedDisplayLockCount(), 0);
  EXPECT_EQ(other_document->GetDisplayLockDocumentState().DisplayLockCount(),
            0);
  EXPECT_EQ(
      other_document->GetDisplayLockDocumentState().FocusedDisplayLockCount(),
      0);
}

TEST_F(DisplayLockContextTest,
       DirtyChildUnderLockedRelayoutBoundaryDoesNotScheduleSubtreeLayout) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #locked {
        content-visibility: hidden;
        position: relative;
        width: 100px;
        height: 100px;
      }
      #oof {
        position: absolute;
      }
    </style>
    <div id="locked">
      text
      <div id="oof">a</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* locked = GetDocument().getElementById(AtomicString("locked"));
  auto* oof =
      DynamicTo<HTMLElement>(GetDocument().getElementById(AtomicString("oof")));
  ASSERT_TRUE(locked && oof);
  ASSERT_TRUE(locked->GetDisplayLockContext()->IsLocked());

  // Force layout so #oof has a LayoutObject and #locked is a relayout boundary.
  oof->offsetWidthForBinding();
  ASSERT_TRUE(locked->GetLayoutObject()->IsRelayoutBoundary());
  ASSERT_FALSE(GetDocument().View()->NeedsLayout());

  // Dirtying a descendant inside the locked subtree marks #locked as needing
  // simplified layout without scheduling #locked as a subtree layout root.
  To<Text>(oof->firstChild())->setData("aaaa");
  EXPECT_TRUE(locked->GetLayoutObject()->NeedsSimplifiedLayoutOnly());
  EXPECT_FALSE(GetDocument().View()->NeedsLayout());
  EXPECT_FALSE(GetDocument().View()->HasSubtreeLayoutRoots());

  // Running a lifecycle update while still locked must leave #locked intact,
  // and unlocking must lay out the dirty OOF child cleanly.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(locked->GetLayoutObject()->NeedsSimplifiedLayoutOnly());

  locked->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(locked->GetLayoutObject()->NeedsLayout());
}

TEST_F(DisplayLockContextTest,
       DirtyLockedElementDirectlyDoesNotPropagateToAncestors) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #locked {
        content-visibility: hidden;
        width: 100px;
        height: 100px;
      }
    </style>
    <div id="parent">
      <div id="locked">text</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* parent = GetDocument().getElementById(AtomicString("parent"));
  auto* locked = GetDocument().getElementById(AtomicString("locked"));
  ASSERT_TRUE(parent && locked);
  ASSERT_TRUE(locked->GetDisplayLockContext()->IsLocked());
  ASSERT_FALSE(parent->GetLayoutObject()->NeedsLayout());
  ASSERT_FALSE(GetDocument().View()->NeedsLayout());

  locked->GetLayoutObject()->SetChildNeedsLayout();
  EXPECT_TRUE(locked->GetLayoutObject()->ChildNeedsFullLayout());
  EXPECT_FALSE(parent->GetLayoutObject()->NeedsLayout());
  EXPECT_FALSE(GetDocument().View()->NeedsLayout());
}

// Regression test for crbug.com/591883275.
TEST_F(DisplayLockContextTest,
       BackdropTopLayerChangeDuringStyleRecalcDoesNotUnlockUnrelatedLock) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      .spacer { height: 5000px; }
      #lock { content-visibility: auto; }
      #dlg::backdrop { background: red; }
      .hide-backdrop #dlg::backdrop { display: none; }
    </style>
    <dialog id="dlg">dialog</dialog>
    <div id="host"><template shadowrootmode="open"><slot name="a"></slot></template></div>
    <div class="spacer"></div>
    <div id="lock"><div id="pop" popover>popover</div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* dlg = DynamicTo<HTMLDialogElement>(
      GetDocument().getElementById(AtomicString("dlg")));
  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* pop =
      DynamicTo<HTMLElement>(GetDocument().getElementById(AtomicString("pop")));
  ASSERT_TRUE(dlg && host && lock && pop);
  auto* context = lock->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_TRUE(context->IsLocked());

  // Open #dlg so its ::backdrop is in the top layer.
  dlg->showModal(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  auto* backdrop = dlg->GetPseudoElement(kPseudoIdBackdrop);
  ASSERT_TRUE(backdrop);
  EXPECT_TRUE(backdrop->IsInTopLayer());

  // Dirty slot assignment with a new text node (so node-move tracking does not
  // run `UpdateTopLayerElementAncestorLocks()` before style recalc) and add
  // #pop to the top layer while slot recalc is forbidden, deferring #lock's
  // top-layer check while keeping #lock locked.
  host->appendChild(GetDocument().createTextNode("x"));
  EXPECT_TRUE(GetDocument().IsSlotAssignmentDirty());
  {
    SlotAssignmentRecalcForbiddenScope forbid_slot_recalc;
    GetDocument().AddToTopLayer(pop);
  }
  EXPECT_TRUE(context->IsLocked());

  // Disposing #dlg's ::backdrop during style recalc must not call `Unlock()`
  // on #lock mid-recalc.
  GetDocument().body()->classList().Add(AtomicString("hide-backdrop"));
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(dlg->GetPseudoElement(kPseudoIdBackdrop));
  EXPECT_TRUE(context->IsLocked());

  // The next lifecycle update runs the deferred top-layer check and cleanly
  // unlocks #lock.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(context->IsLocked());
}

// Regression test for crbug.com/591883275.
TEST_F(DisplayLockContextTest,
       ClosingModalDialogWithBackdropRelocksAutoAncestor) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      .spacer { height: 5000px; }
      #lock { content-visibility: auto; }
      #dlg::backdrop { background: red; }
    </style>
    <div class="spacer"></div>
    <div id="lock"><dialog id="dlg">dialog</dialog></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  auto* lock = GetDocument().getElementById(AtomicString("lock"));
  auto* dlg = DynamicTo<HTMLDialogElement>(
      GetDocument().getElementById(AtomicString("dlg")));
  ASSERT_TRUE(lock && dlg);
  auto* context = lock->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_TRUE(context->IsLocked());

  // Opening #dlg creates a ::backdrop in the top layer and unlocks #lock.
  dlg->showModal(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  auto* backdrop = dlg->GetPseudoElement(kPseudoIdBackdrop);
  ASSERT_TRUE(backdrop);
  EXPECT_TRUE(backdrop->IsInTopLayer());
  EXPECT_TRUE(SubtreeHasTopLayerElement(context));
  EXPECT_FALSE(context->IsLocked());

  // Closing #dlg removes both ::backdrop and #dlg from the top layer so #lock
  // clears its top-layer flag and re-locks on the next lifecycle update.
  dlg->close();
  EXPECT_TRUE(GetDocument().TopLayerElements().empty());
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(SubtreeHasTopLayerElement(context));
  EXPECT_TRUE(context->IsLocked());
}

// Regression test for crbug.com/591883275.
TEST_F(DisplayLockContextTest,
       BackdropWithContentVisibilityAutoDoesNotUnlockMidStyleRecalc) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #dlg::backdrop {
        content-visibility: auto;
        background: red;
      }
    </style>
    <dialog id="dlg">dialog</dialog>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* dlg = DynamicTo<HTMLDialogElement>(
      GetDocument().getElementById(AtomicString("dlg")));
  ASSERT_TRUE(dlg);

  // Creating ::backdrop with content-visibility: auto during style recalc must
  // not trigger an out-of-band Unlock() via AddToTopLayer().
  dlg->showModal(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  auto* backdrop = dlg->GetPseudoElement(kPseudoIdBackdrop);
  ASSERT_TRUE(backdrop);
  EXPECT_TRUE(backdrop->IsInTopLayer());
  auto* backdrop_context = backdrop->GetDisplayLockContext();
  ASSERT_TRUE(backdrop_context);
  EXPECT_FALSE(SubtreeHasTopLayerElement(backdrop_context));

  dlg->close();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(dlg->GetPseudoElement(kPseudoIdBackdrop));
}

// Regression test for crbug.com/593217270.
TEST_F(DisplayLockContextTest,
       SlotReassignmentLeavingDisplayLockAppliesBlockedStyleRecalc) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      body { font-size: 16px; }
      #dest #sel_child { width: 80px; }
      #sel_child { width: 10px; height: 10px; }
      #rem_child { width: 2rem; height: 10px; }
      #dest #inner_child { width: 60px; }
      #inner_child { width: 10px; height: 10px; }
    </style>
    <div id="dest"></div>
    <div id="host">
      <template shadowrootmode="open">
        <div id="outer"><slot name="a"></slot></div>
        <div><slot name="b"></slot></div>
      </template>
      <div id="slotted" slot="a">
        <div id="sel_child"></div>
        <div id="rem_child"></div>
        <div id="inner"><div id="inner_child"></div></div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* dest = GetDocument().getElementById(AtomicString("dest"));
  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* slotted = GetDocument().getElementById(AtomicString("slotted"));
  auto* sel_child = GetDocument().getElementById(AtomicString("sel_child"));
  auto* rem_child = GetDocument().getElementById(AtomicString("rem_child"));
  auto* inner = GetDocument().getElementById(AtomicString("inner"));
  auto* inner_child = GetDocument().getElementById(AtomicString("inner_child"));
  auto* outer = host->GetShadowRoot()->getElementById(AtomicString("outer"));
  ASSERT_TRUE(dest && host && slotted && sel_child && rem_child && inner &&
              inner_child && outer);

  inner->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  outer->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(outer->GetDisplayLockContext()->IsLocked());
  ASSERT_TRUE(inner->GetDisplayLockContext()->IsLocked());

  // Moving the host and changing root font-size propagate kRecalcDescendants,
  // which #outer blocks and stores in blocked_child_recalc_change_.
  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kFontSize, "25px");
  dest->moveBefore(host, nullptr, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(outer->GetDisplayLockContext()->StyleTraversalWasBlocked());
  EXPECT_TRUE(inner->GetDisplayLockContext()->IsLocked());

  // Reassigning #slotted out of #outer must mark #slotted for a subtree style
  // recalc so descendants pick up the blocked changes and nested locks absorb
  // them.
  slotted->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  GetDocument().GetSlotAssignmentEngine().RecalcSlotAssignments();
  EXPECT_EQ(slotted->GetStyleChangeType(), kSubtreeStyleChange);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(sel_child->GetComputedStyle()->Width(), Length::Fixed(80));
  EXPECT_EQ(rem_child->GetComputedStyle()->Width(), Length::Fixed(50));
  EXPECT_TRUE(inner->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(inner->GetDisplayLockContext()->StyleTraversalWasBlocked());

  inner->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(inner_child->GetComputedStyle()->Width(), Length::Fixed(60));
}

// Regression test for crbug.com/593217270 when a lock unlocks (dropping
// LockedDisplayLockCount to 0) before style recalc consumes its blocked
// StyleRecalcChange, and a slotted descendant is reassigned out in the same
// frame.
TEST_F(DisplayLockContextTest,
       SlotReassignmentLeavingUnlockedBlockedDisplayLockAppliesStyleRecalc) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      body { font-size: 16px; }
      #rem_child { width: 2rem; height: 10px; }
    </style>
    <div id="host">
      <template shadowrootmode="open">
        <div id="spacer" style="height: 10000px;"></div>
        <div id="outer">
          <slot name="a"></slot>
        </div>
        <div><slot name="b"></slot></div>
      </template>
      <div id="slotted" slot="a">
        <div id="rem_child"></div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* slotted = GetDocument().getElementById(AtomicString("slotted"));
  auto* rem_child = GetDocument().getElementById(AtomicString("rem_child"));
  auto* outer = host->GetShadowRoot()->getElementById(AtomicString("outer"));
  ASSERT_TRUE(host && slotted && rem_child && outer);
  ASSERT_TRUE(slotted->GetComputedStyle());
  ASSERT_TRUE(rem_child->GetComputedStyle());

  // Lock #outer after #slotted and #rem_child have already been styled.
  outer->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "auto");
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  auto* outer_context = outer->GetDisplayLockContext();
  ASSERT_TRUE(outer_context);
  ASSERT_TRUE(outer_context->IsLocked());

  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kFontSize, "25px");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(outer_context->StyleTraversalWasBlocked());

  // Unlock #outer before style recalc runs so LockedDisplayLockCount() is 0
  // while #outer still holds the blocked StyleRecalcChange.
  outer_context->NotifyIsIntersectingViewport();
  ASSERT_FALSE(outer_context->IsLocked());
  ASSERT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  ASSERT_TRUE(outer_context->StyleTraversalWasBlocked());

  slotted->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(rem_child->GetComputedStyle()->Width(), Length::Fixed(50));
}

TEST_F(DisplayLockContextTest,
       ValidationLoopForceUnlocksIneligibleInlineImages) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      .inline-img {
        content: linear-gradient(red, blue) linear-gradient(red, blue);
        content-visibility: hidden;
      }
    </style>
    <div id="host"></div>
  )HTML");

  // Build nested `<img>` elements via DOM since the HTML parser treats `<img>`
  // as a void element. Both produce `LayoutInline` and must be unlocked across
  // loop iterations so the innermost child is styled and attached.
  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* outer = CreateInlineImage("inline-img");
  auto* inner = CreateInlineImage("inline-img");
  auto* child = GetDocument().CreateRawElement(html_names::kSpanTag);
  child->setTextContent("visible");
  inner->AppendChild(child);
  outer->AppendChild(inner);
  host->AppendChild(outer);

  UpdateAllLifecyclePhasesForTest();

  ExpectForceUnlockedInlineImage(outer);
  ExpectForceUnlockedInlineImage(inner);
  EXPECT_TRUE(child->GetComputedStyle());
  EXPECT_TRUE(child->GetLayoutObject());

  // Restyling while force-unlocked keeps it unlocked without clearing `state_`,
  // and switching to `content-visibility: visible` clears force-unlocked.
  DisplayLockContext* outer_context = outer->GetDisplayLockContext();
  ASSERT_TRUE(outer_context);
  outer->SetInlineStyleProperty(CSSPropertyID::kColor, "red");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(outer_context->IsLocked());
  EXPECT_TRUE(outer_context->IsForceUnlocked());
  EXPECT_EQ(outer_context->GetState(), EContentVisibility::kHidden);

  outer->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(outer_context->IsLocked());
  EXPECT_FALSE(outer_context->IsForceUnlocked());
  EXPECT_EQ(outer_context->GetState(), EContentVisibility::kVisible);
}

TEST_F(DisplayLockContextTest, ValidationDisabledByKillswitch) {
  ScopedDisplayLockLayoutObjectEligibilityForTest disabled(false);
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      .inline-img {
        content: linear-gradient(red, blue) linear-gradient(red, blue);
        content-visibility: hidden;
      }
    </style>
    <div id="host"></div>
  )HTML");

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* img = CreateInlineImage("inline-img");
  auto* child = GetDocument().CreateRawElement(html_names::kSpanTag);
  child->setTextContent("skipped");
  img->AppendChild(child);
  host->AppendChild(img);

  UpdateAllLifecyclePhasesForTest();

  const LayoutObject* layout_object = img->GetLayoutObject();
  ASSERT_TRUE(layout_object);
  EXPECT_TRUE(layout_object->IsLayoutInline());
  DisplayLockContext* context = img->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_TRUE(context->IsLocked());
  EXPECT_FALSE(context->IsForceUnlocked());
  EXPECT_TRUE(img->GetComputedStyle()->SkipsContents());
  EXPECT_FALSE(child->GetComputedStyle());
}

TEST_F(DisplayLockContextTest, ValidationLoopTracksParentContentReplacement) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #parent.replaced {
        content: linear-gradient(red, blue);
      }
      #child {
        content-visibility: hidden;
      }
    </style>
    <div id="parent">
      <div id="child"><span id="inner">text</span></div>
    </div>
  )HTML");

  auto* parent = GetDocument().getElementById(AtomicString("parent"));
  auto* child = GetDocument().getElementById(AtomicString("child"));
  auto* inner = GetDocument().getElementById(AtomicString("inner"));
  auto* context = child->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_TRUE(context->IsLocked());
  EXPECT_FALSE(inner->GetComputedStyle());

  // Turning `#parent` into a replaced `LayoutImage` suppresses `#child`'s
  // `LayoutObject` without restyling `#child`; detach-for-reattach validation
  // must force-unlock `#child`.
  parent->classList().Add(AtomicString("replaced"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(child->GetLayoutObject());
  EXPECT_FALSE(context->IsLocked());
  EXPECT_TRUE(context->IsForceUnlocked());
  EXPECT_FALSE(child->GetComputedStyle()->SkipsContents());
  EXPECT_TRUE(inner->GetComputedStyle());

  // Restoring `#parent` reattaches `#child` as a `LayoutBlockFlow` and relocks.
  parent->classList().Remove(AtomicString("replaced"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(child->GetLayoutObject());
  EXPECT_TRUE(context->IsLocked());
  EXPECT_FALSE(context->IsForceUnlocked());
  EXPECT_TRUE(child->GetComputedStyle()->SkipsContents());
}

TEST_F(DisplayLockContextTest,
       ValidationLoopClearsSkippedContainerUnderRelockedElement) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #parent.replaced {
        content: linear-gradient(red, blue);
      }
      #target {
        content-visibility: hidden;
      }
      #cq {
        container-type: inline-size;
      }
    </style>
    <div id="parent" class="replaced">
      <div id="target">
        <div>
          <div id="cq"><span>text</span></div>
        </div>
      </div>
    </div>
  )HTML");

  auto* parent = GetDocument().getElementById(AtomicString("parent"));
  auto* target = GetDocument().getElementById(AtomicString("target"));
  auto* context = target->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_FALSE(context->IsLocked());
  EXPECT_TRUE(context->IsForceUnlocked());

  // Removing `content` on `#parent` reattaches `#target` without changing
  // `#target`'s style, so `#target` stays unlocked during pass 1 (leaving
  // `#cq` skipped) and relocks via `ValidationLoopScope`, which must
  // clear `#cq`'s skipped container state on the retry pass.
  parent->classList().Remove(AtomicString("replaced"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(context->IsLocked());
  EXPECT_FALSE(context->IsForceUnlocked());
  EXPECT_TRUE(target->GetComputedStyle()->SkipsContents());
  EXPECT_FALSE(GetDocument().GetStyleEngine().SkippedContainerRecalc());
}

TEST_F(DisplayLockContextTest,
       InterleavedValidationDoesNotDirtyExternalTopLayerElements) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #outside_lock.locked {
        content-visibility: hidden;
      }
      #cq {
        container-type: inline-size;
        width: 200px;
      }
      @container (width > 100px) {
        .inline-img {
          content: linear-gradient(red, blue) linear-gradient(red, blue);
          content-visibility: hidden;
        }
      }
    </style>
    <div id="outside_lock">
      <dialog id="outside_dialog"></dialog>
    </div>
    <div id="cq"></div>
  )HTML");

  // Show the dialog, then lock its ancestor so it remains in
  // `Document::TopLayerElements()` without a `ComputedStyle` and without
  // needing style recalc.
  auto* outside_lock =
      GetDocument().getElementById(AtomicString("outside_lock"));
  auto* dialog = To<HTMLDialogElement>(
      GetDocument().getElementById(AtomicString("outside_dialog")));
  dialog->showModal(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  outside_lock->classList().Add(AtomicString("locked"));
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(dialog->IsInTopLayer());
  ASSERT_FALSE(dialog->GetComputedStyle());
  ASSERT_FALSE(dialog->NeedsStyleRecalc());

  // Trigger interleaved display-lock validation inside `#cq`; unlocking
  // `.inline-img` must not dirty `#outside_dialog` outside `#cq`.
  auto* cq = GetDocument().getElementById(AtomicString("cq"));
  auto* img = CreateInlineImage("inline-img");
  auto* child = GetDocument().CreateRawElement(html_names::kSpanTag);
  child->setTextContent("inside");
  img->AppendChild(child);
  cq->AppendChild(img);

  UpdateAllLifecyclePhasesForTest();

  ExpectForceUnlockedInlineImage(img);
  EXPECT_TRUE(child->GetComputedStyle());
  EXPECT_TRUE(child->GetLayoutObject());
  EXPECT_FALSE(dialog->NeedsStyleRecalc());
}

TEST_F(DisplayLockContextTest,
       ValidationDefersUnderSkippedSizeContainerOnAncestorReattach) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #outer.flex { display: flex; }
      #cq { container-type: inline-size; width: 200px; }
      #locked { content-visibility: hidden; contain-intrinsic-size: 80px 60px; }
    </style>
    <div id="outer">
      <div id="cq">
        <div id="locked"><div id="secret">secret</div></div>
      </div>
    </div>
  )HTML");

  auto* outer = GetDocument().getElementById(AtomicString("outer"));
  auto* cq = GetDocument().getElementById(AtomicString("cq"));
  auto* locked = GetDocument().getElementById(AtomicString("locked"));
  auto* secret = GetDocument().getElementById(AtomicString("secret"));
  auto* context = locked->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_TRUE(context->IsLocked());
  EXPECT_FALSE(secret->GetComputedStyle());

  outer->classList().Add(AtomicString("flex"));
  cq->SetInlineStyleProperty(CSSPropertyID::kWidth, "100px");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(locked->GetLayoutObject());
  EXPECT_TRUE(context->IsLocked());
  EXPECT_FALSE(context->IsForceUnlocked());
  EXPECT_FALSE(secret->GetComputedStyle());
}

TEST_F(DisplayLockContextTest,
       ValidationDefersUnderLockedAncestorOnAncestorReattach) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      @keyframes m {
        from { opacity: 0.5; }
        to { opacity: 0.5; }
      }
      #outer.flex { display: flex; }
      #outer_lock.hidden, #inner_lock { content-visibility: hidden; }
      #leaf { animation: m 10s linear; }
    </style>
    <div id="outer">
      <div id="outer_lock">
        <div id="inner_lock"><div id="leaf"></div></div>
      </div>
    </div>
  )HTML");

  auto* outer = GetDocument().getElementById(AtomicString("outer"));
  auto* outer_lock = GetDocument().getElementById(AtomicString("outer_lock"));
  auto* inner_lock = GetDocument().getElementById(AtomicString("inner_lock"));
  auto* leaf = GetDocument().getElementById(AtomicString("leaf"));
  auto* inner_context = inner_lock->GetDisplayLockContext();
  ASSERT_TRUE(inner_context);
  EXPECT_TRUE(inner_context->IsLocked());
  EXPECT_FALSE(leaf->GetComputedStyle());

  outer_lock->classList().Add(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();

  // Reattaching `#outer` detaches `#inner_lock`, while attachment stops at the
  // locked `#outer_lock`. `#inner_lock` must remain locked rather than being
  // transiently force-unlocked.
  outer->classList().Add(AtomicString("flex"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(inner_lock->GetLayoutObject());
  EXPECT_TRUE(inner_context->IsLocked());
  EXPECT_FALSE(inner_context->IsForceUnlocked());

  outer_lock->classList().Remove(AtomicString("hidden"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(inner_lock->GetLayoutObject());
  EXPECT_TRUE(inner_context->IsLocked());
  EXPECT_FALSE(inner_context->IsForceUnlocked());
  EXPECT_FALSE(leaf->GetComputedStyle());
  EXPECT_TRUE(GetDocument().getAnimations().empty());
}

TEST_F(DisplayLockContextTest,
       InterleavedValidationDoesNotDirtyExternalSVGUseInstances) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #cq { container-type: inline-size; width: 200px; }
      @container (width > 100px) {
        #replaced_parent { content: linear-gradient(red, blue); }
        #s { content-visibility: hidden; }
      }
    </style>
    <div id="cq">
      <div id="replaced_parent">
        <svg id="s" width="40" height="40">
          <rect width="40" height="40" fill="green"></rect>
        </svg>
      </div>
    </div>
    <div id="outside">
      <svg width="40" height="40"><use id="u" href="#s"></use></svg>
    </div>
  )HTML");

  auto* svg = To<SVGElement>(GetDocument().getElementById(AtomicString("s")));
  auto* context = svg->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_FALSE(svg->GetLayoutObject());
  EXPECT_FALSE(context->IsLocked());
  EXPECT_TRUE(context->IsForceUnlocked());

  EXPECT_FALSE(svg->InstancesForElement().empty());
  for (SVGElement* instance : svg->InstancesForElement()) {
    EXPECT_FALSE(instance->NeedsStyleRecalc());
    EXPECT_FALSE(instance->ChildNeedsStyleRecalc());
  }
}

TEST_F(DisplayLockContextTest, TableCellContentVisibilityForceUnlocked) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <table>
      <tr>
        <td id="cell">
          <div id="child">visible</div>
        </td>
      </tr>
    </table>
  )HTML");

  auto* cell = GetDocument().getElementById(AtomicString("cell"));
  auto* child = GetDocument().getElementById(AtomicString("child"));

  // Adding `content-visibility: hidden` to a table cell should force-unlock in
  // pass 1 (no validation retry pass on `cell`).
  const unsigned before_count =
      GetDocument().GetStyleEngine().StyleForElementCount();
  cell->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      GetDocument().GetStyleEngine().StyleForElementCount() - before_count, 1u);

  auto* context = cell->GetDisplayLockContext();
  ASSERT_TRUE(context);
  EXPECT_FALSE(context->IsLocked());
  EXPECT_TRUE(context->IsForceUnlocked());
  EXPECT_TRUE(child->GetComputedStyle());
  EXPECT_TRUE(child->GetLayoutObject());
}

TEST_F(DisplayLockContextTest,
       NewlyStyledElementDefersContainmentValidationUntilAttach) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #replaced { content: linear-gradient(red, blue); }
    </style>
    <div id="host"></div>
    <div id="replaced"></div>
  )HTML");

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* target = GetDocument().CreateRawElement(html_names::kDivTag);
  target->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "auto");
  host->AppendChild(target);

  // Newly styled elements need layout tree reattachment, so `DidStyleSelf()`
  // defers containment validation until `DidAttachLayoutTree()`.
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetDocument().GetStyleEngine().RecalcStyle();
  ASSERT_TRUE(target->GetDisplayLockContext());
  EXPECT_TRUE(target->NeedsReattachLayoutTree());
  EXPECT_FALSE(target->GetLayoutObject());
  EXPECT_FALSE(HasPendingContainmentValidation());

  GetDocument().GetStyleEngine().RebuildLayoutTree();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);
  EXPECT_TRUE(target->GetLayoutObject());
  EXPECT_FALSE(HasPendingContainmentValidation());

  UpdateAllLifecyclePhasesForTest();

  // When a replaced parent suppresses the newly styled element's box,
  // `DidStyleSelf()` still defers while `DidAttachLayoutTree()` queues
  // validation and force-unlocks it.
  auto* replaced = GetDocument().getElementById(AtomicString("replaced"));
  auto* suppressed = GetDocument().CreateRawElement(html_names::kDivTag);
  suppressed->SetInlineStyleProperty(CSSPropertyID::kContentVisibility,
                                     "hidden");
  replaced->AppendChild(suppressed);

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetDocument().GetStyleEngine().RecalcStyle();
  ASSERT_TRUE(suppressed->GetDisplayLockContext());
  EXPECT_TRUE(suppressed->NeedsReattachLayoutTree());
  EXPECT_FALSE(HasPendingContainmentValidation());

  GetDocument().GetStyleEngine().RebuildLayoutTree();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);
  EXPECT_FALSE(suppressed->GetLayoutObject());
  EXPECT_TRUE(HasPendingContainmentValidation());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(suppressed->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(suppressed->GetDisplayLockContext()->IsForceUnlocked());
}

TEST_F(DisplayLockContextTest,
       AlreadyForceUnlockedBoxlessElementSkipsAncestorWalkInValidation) {
  ResizeAndFocus();
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host">
      <template shadowrootmode="open"><slot name="s"></slot></template>
      <div id="target" slot="s"
           style="display: contents; content-visibility: hidden">
        <span>child</span>
      </div>
      <span id="other" slot="s">other</span>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* host = GetDocument().getElementById(AtomicString("host"));
  auto* target = GetDocument().getElementById(AtomicString("target"));
  auto* other = GetDocument().getElementById(AtomicString("other"));
  auto* context = target->GetDisplayLockContext();
  ASSERT_TRUE(context);
  ASSERT_FALSE(target->GetLayoutObject());
  ASSERT_TRUE(context->IsForceUnlocked());
  ASSERT_FALSE(context->IsLocked());

  // Dirty slot assignment on `#host` without dirtying `#target`'s style.
  // Checking `IsContainmentValid()` on an already-force-unlocked boxless
  // element must return early before walking flat-tree ancestors (which would
  // trigger slot assignment recalc).
  other->setAttribute(html_names::kSlotAttr, AtomicString("other"));
  ASSERT_TRUE(host->GetShadowRoot()->NeedsSlotAssignmentRecalc());
  ASSERT_FALSE(target->NeedsStyleRecalc());

  EXPECT_TRUE(context->IsContainmentValid());
  EXPECT_TRUE(host->GetShadowRoot()->NeedsSlotAssignmentRecalc());
}

TEST_F(DisplayLockContextTest, ValidationLoopDropsChildAnimationsWhenRelocked) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      @keyframes fade { from { opacity: 0.2; } to { opacity: 0.8; } }
      #s {
        content: linear-gradient(red, blue);
        content-visibility: hidden;
      }
      #child { animation: fade 10s linear; }
    </style>
    <span id="s"><span id="child">text</span></span>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* span = GetDocument().getElementById(AtomicString("s"));
  ASSERT_TRUE(span->GetDisplayLockContext());
  EXPECT_TRUE(span->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(GetDocument().getAnimations().empty());

  // Reverting `content` unlocks `#s` as a non-atomic inline, so `#child`'s
  // animation must start cleanly once unlocked.
  span->SetInlineStyleProperty(CSSPropertyID::kContent, "normal");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(span->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().getAnimations().size(), 1u);
}

TEST_F(DisplayLockContextTest,
       ValidationLoopDropsScrollMarkerAnimationsWhenRelocked) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <style>
      @keyframes fade { from { opacity: 0.2; } to { opacity: 0.8; } }
      #scroller { overflow: auto; scroll-marker-group: after; }
      #s {
        content: linear-gradient(red, blue);
        content-visibility: hidden;
      }
      #item::scroll-marker { content: "m"; animation: fade 10s linear; }
    </style>
    <div id="scroller">
      <span id="s"><span id="item"></span></span>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* span = GetDocument().getElementById(AtomicString("s"));
  ASSERT_TRUE(span->GetDisplayLockContext());
  EXPECT_TRUE(span->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(GetDocument().getAnimations().empty());

  span->SetInlineStyleProperty(CSSPropertyID::kContent, "normal");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(span->GetDisplayLockContext()->IsLocked());
  EXPECT_EQ(GetDocument().getAnimations().size(), 1u);
}

// Verifies that unlocking a display-locked documentElement propagates pending
// ChildNeedsReattachLayoutTree() bits and updates LayoutTreeRebuildRoot.
// Regression test for https://crbug.com/595980177.
TEST_F(DisplayLockContextTest, DocumentElementDisplayLockPropagatesReattach) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <div id="child">child</div>
    <div id="other">other</div>
  )HTML");
  Element* html = GetDocument().documentElement();
  Element* child = GetDocument().getElementById(AtomicString("child"));
  Element* other = GetDocument().getElementById(AtomicString("other"));
  ASSERT_TRUE(html && child && other);

  html->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(html->GetDisplayLockContext()->IsLocked());
  ASSERT_TRUE(child->GetLayoutObject());

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  child->SetNeedsReattachLayoutTree();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);

  EXPECT_TRUE(html->ChildNeedsReattachLayoutTree());
  EXPECT_TRUE(child->NeedsReattachLayoutTree());
  EXPECT_FALSE(GetDocument().GetStyleEngine().NeedsLayoutTreeRebuild());

  html->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(html->ChildNeedsReattachLayoutTree());
  EXPECT_FALSE(child->NeedsReattachLayoutTree());

  other->SetInlineStyleProperty(CSSPropertyID::kDisplay, "inline");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(other->GetLayoutObject());
  EXPECT_TRUE(other->GetLayoutObject()->IsLayoutInline());
}

// Verifies that unlocking a display-locked documentElement with pending child
// reattach updates LayoutTreeRebuildRoot before styling descendants that also
// mark for reattach in the same pass. Regression test for
// https://crbug.com/595980177.
TEST_F(DisplayLockContextTest,
       DocumentElementDisplayLockUnlockWithDescendantReattach) {
  ResizeAndFocus();
  SetHtmlInnerHTML(R"HTML(
    <div id="child">child</div>
    <div id="other">other</div>
  )HTML");
  Element* html = GetDocument().documentElement();
  Element* child = GetDocument().getElementById(AtomicString("child"));
  Element* other = GetDocument().getElementById(AtomicString("other"));
  ASSERT_TRUE(html && child && other);

  html->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(html->GetDisplayLockContext()->IsLocked());

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  child->SetNeedsReattachLayoutTree();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);
  ASSERT_TRUE(html->ChildNeedsReattachLayoutTree());
  ASSERT_TRUE(child->NeedsReattachLayoutTree());

  html->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "visible");
  other->SetInlineStyleProperty(CSSPropertyID::kDisplay, "inline");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(html->ChildNeedsReattachLayoutTree());
  EXPECT_FALSE(child->NeedsReattachLayoutTree());
  ASSERT_TRUE(other->GetLayoutObject());
  EXPECT_TRUE(other->GetLayoutObject()->IsLayoutInline());
}

}  // namespace blink
