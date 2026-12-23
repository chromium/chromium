// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/spellcheck/idle_spell_check_controller.h"

#include <gtest/gtest.h>

#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_spelling_marker.h"
#include "third_party/blink/public/web/web_text_check_client.h"
#include "third_party/blink/public/web/web_text_checking_completion.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/range.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/editing/commands/undo_stack.h"
#include "third_party/blink/renderer/core/editing/commands/undo_step.h"
#include "third_party/blink/renderer/core/editing/dom_selection.h"
#include "third_party/blink/renderer/core/editing/editor.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/ime/input_method_controller.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/spellcheck/cold_mode_spell_check_requester.h"
#include "third_party/blink/renderer/core/editing/spellcheck/spell_check_requester.h"
#include "third_party/blink/renderer/core/editing/spellcheck/spell_check_test_base.h"
#include "third_party/blink/renderer/core/editing/spellcheck/spell_checker.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/forms/text_control_element.h"
#include "third_party/blink/renderer/core/html/html_object_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/keywords.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

using State = IdleSpellCheckController::State;

class IdleSpellCheckControllerTest : public SpellCheckTestBase,
                                     public testing::WithParamInterface<bool> {
 protected:
  IdleSpellCheckController& IdleChecker() {
    return GetSpellChecker().GetIdleSpellCheckController();
  }

  void SetUp() override {
    scoped_feature_list_.InitWithFeatureState(
        features::kUnrestrictSpellingAndGrammarForTesting, IsUnrestricted());
    SpellCheckTestBase::SetUp();

    // The initial cold mode request is on on document startup. This doesn't
    // work in unit test where SpellChecker is enabled after document startup.
    // Post another request here to ensure the activation of cold mode checker.
    IdleChecker().SetNeedsColdModeInvocation();
  }

  void TransitTo(State state) {
    switch (state) {
      case State::kInactive:
        IdleChecker().Deactivate();
        break;
      case State::kHotModeRequested:
        IdleChecker().RespondToChangedContents();
        break;
      case State::kColdModeTimerStarted:
        break;
      case State::kColdModeRequested:
        IdleChecker().SkipColdModeTimerForTesting();
        break;
      case State::kInHotModeInvocation:
      case State::kInColdModeInvocation:
        NOTREACHED();
    }
  }

  bool IsUnrestricted() { return GetParam(); }

  void RunHotModeChecking(bool should_check) {
    ASSERT_EQ(State::kHotModeRequested, IdleChecker().GetState());
    InvokeChecking(should_check);
  }

  void RunColdModeChecking(bool should_check) {
    ASSERT_EQ(State::kColdModeTimerStarted, IdleChecker().GetState());
    IdleChecker().SkipColdModeTimerForTesting();
    InvokeChecking(should_check);
  }

  void RunHotAndColdModeChecking(bool should_check) {
    ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(should_check));
    ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(should_check));
  }

  // Focuses #lure as the user would, and then moves the selection into #probe
  // through a live Range, which leaves the focus where it is.
  void FocusLureAndMoveSelectionToProbe(const char* html,
                                        bool design_mode = false) {
    IdleChecker().Deactivate();
    SetBodyContent(html);
    LocalFrame::NotifyUserActivation(
        &GetFrame(), mojom::UserActivationNotificationType::kTest);
    Element* lure = QuerySelector("#lure");
    lure->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                            mojom::blink::FocusType::kMouse,
                            /*capabilities=*/nullptr));
    GetFrame().Selection().SetFrameIsFocused(true);
    UpdateAllLifecyclePhasesForTest();

    DomSelection* selection = GetFrame().DomWindow()->getSelection();
    selection->collapse(GetDocument().documentElement(), 0,
                        ASSERT_NO_EXCEPTION);
    if (design_mode) {
      GetDocument().setDesignMode("on");
      UpdateAllLifecyclePhasesForTest();
    }
    Element* probe = QuerySelector("#probe");
    selection->getRangeAt(0, ASSERT_NO_EXCEPTION)
        ->selectNodeContents(probe, ASSERT_NO_EXCEPTION);
    UpdateAllLifecyclePhasesForTest();

    ASSERT_EQ(lure, GetDocument().FocusedElement());
    ASSERT_TRUE(lure->WasLastFocusFromUserGesture());
    ASSERT_EQ(probe, GetFrame()
                         .Selection()
                         .GetSelectionInDomTree()
                         .Focus()
                         .ComputeContainerNode());
  }

  void FocusEditableAtEnd(
      Element& editor,
      mojom::blink::FocusType focus_type = mojom::blink::FocusType::kScript) {
    editor.Focus(FocusParams(SelectionBehaviorOnFocus::kRestore, focus_type,
                             /*capabilities=*/nullptr));
    GetFrame().Selection().SetFrameIsFocused(true);
    UpdateAllLifecyclePhasesForTest();
    if (auto* control = DynamicTo<TextControlElement>(editor)) {
      control->SetSelectionRange(control->Value().length(),
                                 control->Value().length());
    } else {
      GetFrame().Selection().SetSelection(
          SelectionInDomTree::Builder()
              .Collapse(Position::LastPositionInNode(editor))
              .Build(),
          SetSelectionOptions::Builder().SetDoNotSetFocus(true).Build());
    }
    UpdateAllLifecyclePhasesForTest();
    ASSERT_EQ(&editor, GetDocument().FocusedElement());
  }

 private:
  void InvokeChecking(bool should_check) {
    const int sequence_before =
        GetSpellChecker().GetSpellCheckRequester().LastRequestSequence();
    IdleChecker().ForceInvocationForTesting();
    const int sequence_after =
        GetSpellChecker().GetSpellCheckRequester().LastRequestSequence();
    if (should_check) {
      EXPECT_GT(sequence_after, sequence_before);
    } else {
      EXPECT_EQ(sequence_before, sequence_after);
    }
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(, IdleSpellCheckControllerTest, ::testing::Bool());

// Test cases for lifecycle state transitions.

TEST_P(IdleSpellCheckControllerTest, InitializationWithColdMode) {
  EXPECT_EQ(State::kColdModeTimerStarted, IdleChecker().GetState());
}

TEST_P(IdleSpellCheckControllerTest, RequestWhenInactive) {
  TransitTo(State::kInactive);
  IdleChecker().RespondToChangedContents();
  if (IsUnrestricted()) {
    EXPECT_EQ(State::kHotModeRequested, IdleChecker().GetState());
    EXPECT_NE(-1, IdleChecker().IdleCallbackHandle());
  } else {
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
    EXPECT_EQ(-1, IdleChecker().IdleCallbackHandle());
  }
}

TEST_P(IdleSpellCheckControllerTest, RequestWhenHotModeRequested) {
  TransitTo(State::kHotModeRequested);
  if (IsUnrestricted()) {
    EXPECT_NE(-1, IdleChecker().IdleCallbackHandle());
  } else {
    EXPECT_EQ(-1, IdleChecker().IdleCallbackHandle());
  }
  IdleChecker().RespondToChangedContents();
  if (IsUnrestricted()) {
    EXPECT_EQ(State::kHotModeRequested, IdleChecker().GetState());
    EXPECT_NE(-1, IdleChecker().IdleCallbackHandle());
  } else {
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
    EXPECT_EQ(-1, IdleChecker().IdleCallbackHandle());
  }
}

TEST_P(IdleSpellCheckControllerTest, RequestWhenColdModeTimerStarted) {
  TransitTo(State::kColdModeTimerStarted);
  IdleChecker().RespondToChangedContents();
  if (IsUnrestricted()) {
    EXPECT_EQ(State::kHotModeRequested, IdleChecker().GetState());
    EXPECT_NE(-1, IdleChecker().IdleCallbackHandle());
  } else {
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
    EXPECT_EQ(-1, IdleChecker().IdleCallbackHandle());
  }
}

TEST_P(IdleSpellCheckControllerTest, RequestWhenColdModeRequested) {
  TransitTo(State::kColdModeRequested);
  EXPECT_NE(-1, IdleChecker().IdleCallbackHandle());
  IdleChecker().RespondToChangedContents();
  if (IsUnrestricted()) {
    EXPECT_EQ(State::kHotModeRequested, IdleChecker().GetState());
    EXPECT_NE(-1, IdleChecker().IdleCallbackHandle());
  } else {
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
    EXPECT_EQ(-1, IdleChecker().IdleCallbackHandle());
  }
}

TEST_P(IdleSpellCheckControllerTest, HotModeTransitToColdMode) {
  TransitTo(State::kHotModeRequested);
  IdleChecker().ForceInvocationForTesting();
  if (IsUnrestricted()) {
    EXPECT_EQ(State::kColdModeTimerStarted, IdleChecker().GetState());
  } else {
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  }
}

TEST_P(IdleSpellCheckControllerTest, ColdModeTimerStartedToRequested) {
  TransitTo(State::kColdModeTimerStarted);
  IdleChecker().SkipColdModeTimerForTesting();
  EXPECT_EQ(State::kColdModeRequested, IdleChecker().GetState());
  EXPECT_NE(-1, IdleChecker().IdleCallbackHandle());
}

TEST_P(IdleSpellCheckControllerTest, ColdModeStayAtColdMode) {
  TransitTo(State::kColdModeRequested);
  IdleChecker().SetNeedsMoreColdModeInvocationForTesting();
  IdleChecker().ForceInvocationForTesting();
  EXPECT_EQ(State::kColdModeTimerStarted, IdleChecker().GetState());
}

TEST_P(IdleSpellCheckControllerTest, ColdModeToInactive) {
  TransitTo(State::kColdModeRequested);
  IdleChecker().ForceInvocationForTesting();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
}

TEST_P(IdleSpellCheckControllerTest, DetachWhenInactive) {
  TransitTo(State::kInactive);
  GetFrame().DomWindow()->FrameDestroyed();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
}

TEST_P(IdleSpellCheckControllerTest, DetachWhenHotModeRequested) {
  TransitTo(State::kHotModeRequested);
  GetFrame().DomWindow()->FrameDestroyed();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
}

TEST_P(IdleSpellCheckControllerTest, DetachWhenColdModeTimerStarted) {
  TransitTo(State::kColdModeTimerStarted);
  GetFrame().DomWindow()->FrameDestroyed();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
}

TEST_P(IdleSpellCheckControllerTest, DetachWhenColdModeRequested) {
  TransitTo(State::kColdModeRequested);
  GetFrame().DomWindow()->FrameDestroyed();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
}

// https://crbug.com/863784
TEST_P(IdleSpellCheckControllerTest, ColdModeRangeCrossesShadow) {
  SetBodyContent(
      "<div contenteditable style=\"width:800px\">"
      "foo"
      "<menu style=\"all: initial\">1127</menu>"
      "<object><optgroup></optgroup></object>"
      "</div>");
  auto* html_object_element = To<HTMLObjectElement>(QuerySelector("object"));
  html_object_element->RenderFallbackContent(
      HTMLObjectElement::ErrorEventPolicy::kDispatch);
  QuerySelector("div")->Focus();
  UpdateAllLifecyclePhasesForTest();

  // Advance to cold mode invocation
  IdleChecker().ForceInvocationForTesting();
  if (IsUnrestricted()) {
    IdleChecker().SkipColdModeTimerForTesting();
    ASSERT_EQ(State::kColdModeRequested, IdleChecker().GetState());
  } else {
    ASSERT_EQ(State::kInactive, IdleChecker().GetState());
  }

  // Shouldn't crash
  IdleChecker().ForceInvocationForTesting();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
}

TEST_P(IdleSpellCheckControllerTest,
       HotModeRangeDoesNotIncludeVisiblePosition) {
  SetBodyContent(
      "<form contenteditable='true'>"
      "<h2 contenteditable='true'>"
      "<select contenteditable='true'>"
      "<optgroup contenteditable='true'><option "
      "contenteditable='true'>hello</option></optgroup>"
      "<animateColor></animateColor>"
      "</select>"
      "</h2>"
      "<pre contenteditable='true'>"
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
      "aaaaaaaaaaaaaaaaa</pre></form>");
  auto* option_element = QuerySelector("option");
  GetDocument().GetFrame()->Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(option_element, 1))
          .Build(),
      SetSelectionOptions());
  UpdateAllLifecyclePhasesForTest();
  TransitTo(State::kHotModeRequested);
  IdleChecker().RespondToChangedContents();
  // Should not crash
  IdleChecker().ForceInvocationForTesting();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
}

TEST_P(IdleSpellCheckControllerTest, SpellcheckAttribute) {
  SetBodyContent("<div contenteditable=\"true\" spellcheck=\"true\">foo</div>");

  // Focus element and track lifecycle
  QuerySelector("div")->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                                          mojom::blink::FocusType::kMouse,
                                          /*capabilities=*/nullptr));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(State::kHotModeRequested, IdleChecker().GetState());
  IdleChecker().ForceInvocationForTesting();
  IdleChecker().SkipColdModeTimerForTesting();
  ASSERT_EQ(State::kColdModeRequested, IdleChecker().GetState());
  IdleChecker().ForceInvocationForTesting();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());

  // Disable spellcheck attribute and track lifecycle
  QuerySelector("div")->setAttribute(html_names::kSpellcheckAttr,
                                     keywords::kFalse);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());

  // Re-enable spellcheck attribute and track lifecycle
  QuerySelector("div")->setAttribute(html_names::kSpellcheckAttr,
                                     keywords::kTrue);
  UpdateAllLifecyclePhasesForTest();
  if (IsUnrestricted()) {
    EXPECT_EQ(State::kHotModeRequested, IdleChecker().GetState());
    IdleChecker().ForceInvocationForTesting();
    IdleChecker().SkipColdModeTimerForTesting();
    ASSERT_EQ(State::kColdModeRequested, IdleChecker().GetState());
    IdleChecker().ForceInvocationForTesting();
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  } else {
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  }
}

TEST_P(IdleSpellCheckControllerTest, UserActivation) {
  // Update contents when user focus is inactive
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  TransitTo(State::kHotModeRequested);
  UpdateAllLifecyclePhasesForTest();
  IdleChecker().ForceInvocationForTesting();
  if (IsUnrestricted()) {
    IdleChecker().SkipColdModeTimerForTesting();
    ASSERT_EQ(State::kColdModeRequested, IdleChecker().GetState());
    IdleChecker().ForceInvocationForTesting();
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  } else {
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  }

  // Update contents when user focus is active
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  EXPECT_TRUE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  TransitTo(State::kHotModeRequested);
  UpdateAllLifecyclePhasesForTest();
  IdleChecker().ForceInvocationForTesting();
  IdleChecker().SkipColdModeTimerForTesting();
  ASSERT_EQ(State::kColdModeRequested, IdleChecker().GetState());
  IdleChecker().ForceInvocationForTesting();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
}

TEST_P(IdleSpellCheckControllerTest, SelectionFocusType) {
  for (int focus_type = (int)mojom::blink::FocusType::kMinValue;
       focus_type <= (int)mojom::blink::FocusType::kMaxValue; focus_type++) {
    // Setup focusable content
    IdleChecker().Deactivate();
    SetBodyContent(
        "<div contenteditable=\"true\" spellcheck=\"true\">foo</div>");
    UpdateAllLifecyclePhasesForTest();
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());

    // Attempt focus and check resulting state
    QuerySelector("div")->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                                            (mojom::blink::FocusType)focus_type,
                                            /*capabilities=*/nullptr));
    UpdateAllLifecyclePhasesForTest();
    IdleChecker().ForceInvocationForTesting();
    if (!IsUnrestricted() && ((mojom::blink::FocusType)focus_type ==
                                  mojom::blink::FocusType::kNone ||
                              (mojom::blink::FocusType)focus_type ==
                                  mojom::blink::FocusType::kScript ||
                              (mojom::blink::FocusType)focus_type ==
                                  mojom::blink::FocusType::kPage)) {
      ASSERT_EQ(State::kInactive, IdleChecker().GetState());
    } else {
      IdleChecker().SkipColdModeTimerForTesting();
      ASSERT_EQ(State::kColdModeRequested, IdleChecker().GetState());
      IdleChecker().ForceInvocationForTesting();
      EXPECT_EQ(State::kInactive, IdleChecker().GetState());
    }
  }
}

TEST_P(IdleSpellCheckControllerTest, ProgrammaticSelectionChangeToNewElement) {
  IdleChecker().Deactivate();
  SetBodyContent(
      "<div id='div1' contenteditable='true' spellcheck='true'>foo</div>"
      "<div id='div2' contenteditable='true' spellcheck='true'>bar</div>");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());

  // Focus div1 using a mouse user gesture.
  Element* div1 = QuerySelector("#div1");
  ASSERT_NE(div1, nullptr);
  div1->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                          mojom::blink::FocusType::kMouse,
                          /*capabilities=*/nullptr));
  GetDocument().GetFrame()->Selection().SetFrameIsFocused(true);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(State::kHotModeRequested, IdleChecker().GetState());
  EXPECT_EQ(div1, GetDocument().FocusedElement());
  EXPECT_TRUE(div1->WasLastFocusFromUserGesture());

  // Programmatically change selection to div2 (without user gesture).
  Element* div2 = QuerySelector("#div2");
  ASSERT_NE(div2, nullptr);
  EXPECT_FALSE(div2->WasLastFocusFromUserGesture());

  GetDocument().GetFrame()->Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(div2, 0)).Build(),
      SetSelectionOptions());
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(div2, GetDocument().FocusedElement());
  if (IsUnrestricted()) {
    EXPECT_EQ(State::kHotModeRequested, IdleChecker().GetState());
  } else {
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  }
}

TEST_P(IdleSpellCheckControllerTest,
       LiveRangeSelectionInDesignModeRequiresFocusedEditable) {
  ASSERT_NO_FATAL_FAILURE(FocusLureAndMoveSelectionToProbe(
      "<button id='lure'>Focus</button>"
      "<div id='probe' spellcheck='true' "
      "style='position:absolute;left:-9999px'>zzxq notaword</div>",
      /*design_mode=*/true));
  ASSERT_NO_FATAL_FAILURE(RunHotAndColdModeChecking(IsUnrestricted()));
}

TEST_P(IdleSpellCheckControllerTest,
       ScriptFocusAfterLiveRangeDoesNotAuthorizeHotChecking) {
  ASSERT_NO_FATAL_FAILURE(FocusLureAndMoveSelectionToProbe(
      "<button id='lure'>Focus</button>"
      "<div id='probe' contenteditable spellcheck='true'>zzxq notaword</div>"));
  ASSERT_EQ(State::kHotModeRequested, IdleChecker().GetState());
  const int handle = IdleChecker().IdleCallbackHandle();
  const SelectionInDomTree selection =
      GetFrame().Selection().GetSelectionInDomTree();
  Element* probe = QuerySelector("#probe");
  probe->Focus();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(probe, GetDocument().FocusedElement());
  ASSERT_FALSE(probe->WasLastFocusFromUserGesture());
  ASSERT_EQ(selection, GetFrame().Selection().GetSelectionInDomTree());
  ASSERT_EQ(handle, IdleChecker().IdleCallbackHandle());
  ASSERT_NO_FATAL_FAILURE(RunHotAndColdModeChecking(IsUnrestricted()));
}

TEST_P(IdleSpellCheckControllerTest, UserFocusedShadowEditableIsChecked) {
  SetBodyContent("<div id='host'></div>");
  ShadowRoot* shadow_root = SetShadowContent(
      "<div id='editor' contenteditable spellcheck='true'>zzxq notaword</div>",
      "host");
  Element* editor = shadow_root->getElementById(AtomicString("editor"));
  ASSERT_TRUE(editor);
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  ASSERT_NO_FATAL_FAILURE(
      FocusEditableAtEnd(*editor, mojom::blink::FocusType::kMouse));
  ASSERT_NO_FATAL_FAILURE(RunHotAndColdModeChecking(true));
}

TEST_P(IdleSpellCheckControllerTest, UserFocusedDesignModeDocumentIsChecked) {
  SetBodyContent("<p spellcheck='true'>zzxq notaword</p>");
  GetDocument().setDesignMode("on");
  Element* html = GetDocument().documentElement();
  html->setAttribute(html_names::kTabindexAttr, AtomicString("0"));
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  html->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                          mojom::blink::FocusType::kMouse,
                          /*capabilities=*/nullptr));
  GetFrame().Selection().SetFrameIsFocused(true);
  GetFrame().Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(QuerySelector("p")->firstChild(), 0))
          .Build(),
      SetSelectionOptions::Builder().SetDoNotSetFocus(true).Build());
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(html, GetDocument().FocusedElement());
  ASSERT_TRUE(html->WasLastFocusFromUserGesture());
  ASSERT_NO_FATAL_FAILURE(RunHotAndColdModeChecking(true));
}

TEST_P(IdleSpellCheckControllerTest, StaleUndoStepSkippedOnDeactivate) {
  if (IsUnrestricted()) {
    return;
  }

  SetBodyContent(
      "<div id='div1' contenteditable='true' spellcheck='true'>foo</div>");
  UpdateAllLifecyclePhasesForTest();

  Element* div1 = QuerySelector("#div1");
  div1->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                          mojom::blink::FocusType::kScript,
                          /*capabilities=*/nullptr));
  GetDocument().execCommand("insertHTML", false, "bar", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // Since execCommand was executed without a user gesture, the controller
  // is deactivated and the watermark is advanced to the sequence number
  // of the newly registered UndoStep.
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  auto undo_steps =
      GetDocument().GetFrame()->GetEditor().GetUndoStack().UndoSteps();
  ASSERT_NE(undo_steps.begin(), undo_steps.end());
  uint64_t last_step_seq = (*undo_steps.begin())->SequenceNumber();
  EXPECT_GE(IdleChecker().LastProcessedUndoStepSequenceForTesting(),
            last_step_seq);
}

TEST_P(IdleSpellCheckControllerTest,
       StaleUndoStepNotSkippedWhenFeatureDisabled) {
  if (IsUnrestricted()) {
    return;
  }

  ScopedSkipStaleUndoStepsInIdleSpellCheckForTest feature(false);

  SetBodyContent(
      "<div id='div1' contenteditable='true' spellcheck='true'>foo</div>");
  UpdateAllLifecyclePhasesForTest();

  Element* div1 = QuerySelector("#div1");
  div1->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                          mojom::blink::FocusType::kScript,
                          /*capabilities=*/nullptr));
  GetDocument().execCommand("insertHTML", false, "bar", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  EXPECT_EQ(0u, IdleChecker().LastProcessedUndoStepSequenceForTesting());
}

TEST_P(IdleSpellCheckControllerTest, ColdModeNestedSpellcheckTrue) {
  if (!IsUnrestricted()) {
    return;
  }

  SetBodyContent(
      "<div contenteditable='true' spellcheck='false'>"
      "hello <span id='check' spellcheck='true'>world</span>"
      "</div>");

  GetDocument().GetFrame()->Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(QuerySelector("#check")->firstChild(), 0))
          .Build(),
      SetSelectionOptions());
  UpdateAllLifecyclePhasesForTest();

  IdleChecker().ForceInvocationForTesting();
  IdleChecker().SkipColdModeTimerForTesting();
  ASSERT_EQ(State::kColdModeRequested, IdleChecker().GetState());
  int sequence_before =
      GetSpellChecker().GetSpellCheckRequester().LastRequestSequence();
  IdleChecker().ForceInvocationForTesting();
  EXPECT_GT(GetSpellChecker().GetSpellCheckRequester().LastRequestSequence(),
            sequence_before);
}

TEST_P(IdleSpellCheckControllerTest, ColdModeNestedSpellcheckFalse) {
  if (!IsUnrestricted()) {
    return;
  }

  SetBodyContent(
      "<div contenteditable='true' spellcheck='true'>"
      "hello <span id='nocheck' spellcheck='false'>world</span>"
      "</div>");

  GetDocument().GetFrame()->Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(QuerySelector("#nocheck")->firstChild(), 0))
          .Build(),
      SetSelectionOptions());
  UpdateAllLifecyclePhasesForTest();

  IdleChecker().ForceInvocationForTesting();
  IdleChecker().SkipColdModeTimerForTesting();
  ASSERT_EQ(State::kColdModeRequested, IdleChecker().GetState());
  int sequence_before =
      GetSpellChecker().GetSpellCheckRequester().LastRequestSequence();
  IdleChecker().ForceInvocationForTesting();
  EXPECT_EQ(sequence_before,
            GetSpellChecker().GetSpellCheckRequester().LastRequestSequence());
}

namespace {

class RecordingSpellCheckClient final : public WebTextCheckClient {
 public:
  bool IsSpellCheckingEnabled() const override { return true; }

  void RequestCheckingOfText(
      const WebString& text,
      const std::vector<WebSpellingMarker>&,
      ShouldForceRefreshTextCheckService,
      std::unique_ptr<WebTextCheckingCompletion> completion) override {
    texts_.push_back(text);
    completion->DidCancelCheckingText();
  }

  const Vector<String>& Texts() const { return texts_; }
  void Clear() { texts_.clear(); }

 private:
  Vector<String> texts_;
};

}  // namespace

class IdleSpellCheckControllerRequestTextTest
    : public IdleSpellCheckControllerTest {
 protected:
  void SetUp() override {
    IdleSpellCheckControllerTest::SetUp();
    static_cast<EmptyLocalFrameClient*>(GetFrame().Client())
        ->SetTextCheckerClientForTesting(&client_);
  }

  void TearDown() override {
    static_cast<EmptyLocalFrameClient*>(GetFrame().Client())
        ->SetTextCheckerClientForTesting(nullptr);
    IdleSpellCheckControllerTest::TearDown();
  }

  RecordingSpellCheckClient client_;
};

INSTANTIATE_TEST_SUITE_P(,
                         IdleSpellCheckControllerRequestTextTest,
                         ::testing::Bool());

TEST_P(IdleSpellCheckControllerRequestTextTest,
       LiveRangeSelectionRequiresFocusedEditable) {
  for (const char* html :
       {// A focused element that isn't editable.
        "<button id='lure'>Focus</button>"
        "<div id='probe' contenteditable spellcheck='true' "
        "style='position:absolute;left:-9999px'>zzxq notaword</div>",
        // Another editing host.
        "<div id='lure' contenteditable spellcheck='true'>focused</div>"
        "<div id='probe' contenteditable spellcheck='true' "
        "style='position:absolute;left:-9999px'>zzxq notaword</div>",
        // A text control.
        "<input id='lure' spellcheck='true' value='focused'>"
        "<div id='probe' contenteditable spellcheck='true' "
        "style='position:absolute;left:-9999px'>zzxq notaword</div>",
        // An element inside the editing host that is checked.
        "<div contenteditable spellcheck='true'>"
        "<button id='lure'>Focus</button>"
        "<span id='probe' style='position:absolute;left:-9999px'>zzxq "
        "notaword</span></div>",
        // Focus is in the nested editor; the selection targets its outer
        // editor.
        "<div contenteditable spellcheck='true' "
        "style='position:absolute;left:-9999px'>"
        "<span id='probe'>zzxq notaword</span>"
        "<div contenteditable='false'>"
        "<div id='lure' contenteditable spellcheck='true' "
        "style='position:fixed;left:0;top:0'>focused</div></div></div>"}) {
    SCOPED_TRACE(html);
    ASSERT_NO_FATAL_FAILURE(FocusLureAndMoveSelectionToProbe(html));

    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(IsUnrestricted()));
    if (IsUnrestricted()) {
      ASSERT_EQ(1u, client_.Texts().size());
      EXPECT_TRUE(client_.Texts().front().contains("zzxq notaword"));
    } else {
      EXPECT_TRUE(client_.Texts().empty());
    }

    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(IsUnrestricted()));
    if (IsUnrestricted()) {
      ASSERT_EQ(1u, client_.Texts().size());
      EXPECT_TRUE(client_.Texts().front().contains("zzxq notaword"));
    } else {
      EXPECT_TRUE(client_.Texts().empty());
    }
  }
}

TEST_P(IdleSpellCheckControllerRequestTextTest,
       FocusedEditablesKeepExistingInputPolicy) {
  for (auto focus_type :
       {mojom::blink::FocusType::kScript, mojom::blink::FocusType::kMouse}) {
    SCOPED_TRACE(static_cast<int>(focus_type));
    for (const char* html :
         {"<input id='editor' spellcheck='true' value='zzxq notaword'>",
          "<textarea id='editor' spellcheck='true'>zzxq notaword</textarea>",
          "<div contenteditable spellcheck='true'>outer text"
          "<div contenteditable='false'>"
          "<div id='editor' contenteditable spellcheck='true'>zzxq "
          "notaword</div></div></div>"}) {
      SCOPED_TRACE(html);
      IdleChecker().Deactivate();
      SetBodyContent(html);
      const bool is_user_focus = focus_type == mojom::blink::FocusType::kMouse;
      Element* editor = QuerySelector("#editor");
      ASSERT_NO_FATAL_FAILURE(FocusEditableAtEnd(*editor, focus_type));
      ASSERT_EQ(is_user_focus, editor->WasLastFocusFromUserGesture());
      // Native IME commits supply activation without requiring a key event.
      LocalFrame::NotifyUserActivation(
          &GetFrame(), mojom::UserActivationNotificationType::kTest);
      if (!is_user_focus) {
        ASSERT_TRUE(
            GetFrame().GetInputMethodController().CommitText(" ", {}, 0));
        UpdateAllLifecyclePhasesForTest();
        const auto* control = DynamicTo<TextControlElement>(editor);
        const String text = control ? control->Value() : editor->textContent();
        EXPECT_EQ(14u, text.length());
        EXPECT_FALSE(editor->WasLastFocusFromUserGesture());
        // IME caret updates notify selection; exercise content eligibility.
        IdleChecker().RespondToChangedContents();
      }

      client_.Clear();
      ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(true));
      ASSERT_EQ(1u, client_.Texts().size());
      EXPECT_TRUE(client_.Texts().front().contains("zzxq notaword"));
      EXPECT_FALSE(client_.Texts().front().contains("outer text"));

      client_.Clear();
      const bool expect_cold_check = is_user_focus || IsUnrestricted();
      ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(expect_cold_check));
      if (expect_cold_check) {
        ASSERT_EQ(1u, client_.Texts().size());
        EXPECT_TRUE(client_.Texts().front().contains("zzxq notaword"));
        EXPECT_FALSE(client_.Texts().front().contains("outer text"));
      }
    }
  }
}

TEST_P(IdleSpellCheckControllerRequestTextTest,
       NestedColdModeChecksOnlyFocusedRootEditable) {
  for (const char* html :
       {"<div>outsideword</div>"
        "<div id='outer' contenteditable spellcheck='true'>outerword "
        "<div contenteditable='false'>noneditableword "
        "<div id='inner' contenteditable spellcheck='true'>innerword zzxq</div>"
        "<div contenteditable spellcheck='true'>otherword</div></div>"
        " trailing outerword</div>"
        "<div>outsideword</div>",
        "<span>outsideword </span>"
        "<span id='outer' contenteditable spellcheck='true'>outerword "
        "<span contenteditable='false'>noneditableword "
        "<span id='inner' contenteditable spellcheck='true'>innerword "
        "zzxq</span>"
        "<span contenteditable spellcheck='true'>otherword</span></span>"
        " trailing outerword</span>"
        "<span> outsideword</span>"}) {
    SCOPED_TRACE(html);
    IdleChecker().Deactivate();
    SetBodyContent(html);
    LocalFrame::NotifyUserActivation(
        &GetFrame(), mojom::UserActivationNotificationType::kTest);
    Element* inner = QuerySelector("#inner");
    ASSERT_NO_FATAL_FAILURE(
        FocusEditableAtEnd(*inner, mojom::blink::FocusType::kMouse));

    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(true));
    ASSERT_FALSE(client_.Texts().empty());

    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(true));
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
    ASSERT_EQ(1u, client_.Texts().size());
    EXPECT_TRUE(client_.Texts().front().contains("innerword"));
    EXPECT_FALSE(client_.Texts().front().contains("outerword"));
    EXPECT_FALSE(client_.Texts().front().contains("noneditableword"));
    EXPECT_FALSE(client_.Texts().front().contains("otherword"));
    EXPECT_FALSE(client_.Texts().front().contains("trailing"));
    EXPECT_FALSE(client_.Texts().front().contains("outsideword"));

    // Selection movement within the fully-checked inner root should hit the
    // cold-mode cache and skip hot-mode rechecking.
    client_.Clear();
    GetFrame().Selection().SetSelection(
        SelectionInDomTree::Builder()
            .Collapse(Position(inner->firstChild(), 1))
            .Build(),
        SetSelectionOptions::Builder().SetDoNotSetFocus(true).Build());
    UpdateAllLifecyclePhasesForTest();
    ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(false));
    EXPECT_TRUE(client_.Texts().empty());
    ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(false));
    EXPECT_TRUE(client_.Texts().empty());

    // A small DOM change triggers cold-mode local checking, whose sentence
    // expansion must stay within the inner root.
    inner->appendChild(GetDocument().createTextNode(" more"),
                       ASSERT_NO_EXCEPTION);
    UpdateAllLifecyclePhasesForTest();
    IdleChecker().RespondToChangedContents();
    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(true));

    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(true));
    ASSERT_EQ(1u, client_.Texts().size());
    EXPECT_TRUE(client_.Texts().front().contains("innerword"));
    EXPECT_TRUE(client_.Texts().front().contains("more"));
    EXPECT_FALSE(client_.Texts().front().contains("outerword"));
    EXPECT_FALSE(client_.Texts().front().contains("noneditableword"));
    EXPECT_FALSE(client_.Texts().front().contains("otherword"));
    EXPECT_FALSE(client_.Texts().front().contains("trailing"));

    // Emptying the inner root must not expand local checking into the outer
    // editable.
    inner->setTextContent("");
    GetFrame().Selection().SetSelection(
        SelectionInDomTree::Builder().Collapse(Position(inner, 0)).Build(),
        SetSelectionOptions::Builder().SetDoNotSetFocus(true).Build());
    UpdateAllLifecyclePhasesForTest();
    IdleChecker().RespondToChangedContents();
    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(false));
    if (IdleChecker().GetState() == State::kColdModeTimerStarted) {
      ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(false));
    }
    EXPECT_TRUE(client_.Texts().empty());

    // Focusing the outer editor afterwards should still check it because only
    // the inner root was marked fully checked.
    Element* outer = QuerySelector("#outer");
    ASSERT_NO_FATAL_FAILURE(
        FocusEditableAtEnd(*outer, mojom::blink::FocusType::kMouse));
    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(true));
    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(true));
    ASSERT_FALSE(client_.Texts().empty());
    EXPECT_TRUE(client_.Texts().front().contains("outerword"));
  }
}

TEST_P(IdleSpellCheckControllerRequestTextTest,
       ChunkedNestedColdModeStaysWithinInnerRoot) {
  for (bool with_sentence_breaks : {true, false}) {
    SCOPED_TRACE(with_sentence_breaks);
    IdleChecker().Deactivate();
    SetBodyContent(
        "<span>outsideword </span>"
        "<span contenteditable spellcheck='true'>outerword "
        "<span contenteditable='false'>noneditableword "
        "<span id='inner' contenteditable spellcheck='true'></span>"
        "<span contenteditable spellcheck='true'>otherword</span></span>"
        " trailing outerword</span>"
        "<span> outsideword</span>");
    std::string contents =
        with_sentence_breaks ? "starttoken. " : "starttoken ";
    for (int i = 0; i < 600; ++i) {
      contents += with_sentence_breaks ? "innerword zzxq. Another sentence. "
                                       : "innerword zzxq another word ";
    }
    contents += with_sentence_breaks ? "endtoken." : "endtoken";
    Element* inner = QuerySelector("#inner");
    inner->setTextContent(String::FromUtf8(contents));
    LocalFrame::NotifyUserActivation(
        &GetFrame(), mojom::UserActivationNotificationType::kTest);
    ASSERT_NO_FATAL_FAILURE(
        FocusEditableAtEnd(*inner, mojom::blink::FocusType::kMouse));
    GetFrame().Selection().SetSelection(
        SelectionInDomTree::Builder()
            .Collapse(Position(inner->firstChild(), 100))
            .Build(),
        SetSelectionOptions::Builder().SetDoNotSetFocus(true).Build());
    UpdateAllLifecyclePhasesForTest();

    ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(true));

    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(true));
    EXPECT_EQ(State::kInactive, IdleChecker().GetState());
    ASSERT_FALSE(client_.Texts().empty());
    if (with_sentence_breaks) {
      EXPECT_GT(client_.Texts().size(), 1u);
    }
    EXPECT_TRUE(client_.Texts().front().starts_with("starttoken"));
    EXPECT_TRUE(client_.Texts().back().ends_with(
        with_sentence_breaks ? "endtoken." : "endtoken"));
    std::string combined;
    for (const String& chunk : client_.Texts()) {
      EXPECT_FALSE(chunk.contains("outerword"));
      EXPECT_FALSE(chunk.contains("noneditableword"));
      EXPECT_FALSE(chunk.contains("otherword"));
      EXPECT_FALSE(chunk.contains("trailing"));
      EXPECT_FALSE(chunk.contains("outsideword"));
      combined += chunk.Utf8();
    }
    EXPECT_EQ(contents, combined);
  }
}

// Verifies that cold-mode checking on the nested inline editable DOM from
// crrev.com/c/1080215 sends only the focused inner editable's text and does
// not crash.
TEST_P(IdleSpellCheckControllerRequestTextTest,
       NestedInlineEditableDoesNotCrashOrCheckOuterText) {
  std::string long_outer_text;
  for (int i = 0; i < 20; ++i) {
    long_outer_text += " outerword ";
  }
  SetBodyContent("<div contenteditable spellcheck='true'>" + long_outer_text +
                 "<span contenteditable='false'>noneditableword "
                 "<span contenteditable spellcheck='true' "
                 "id='target'>innerword</span> noneditableword</span>" +
                 long_outer_text + "</div>");
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  ASSERT_NO_FATAL_FAILURE(FocusEditableAtEnd(*QuerySelector("#target"),
                                             mojom::blink::FocusType::kMouse));
  ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(true));

  client_.Clear();
  ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(true));
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  ASSERT_EQ(1u, client_.Texts().size());
  EXPECT_EQ("innerword", client_.Texts().front());
}

TEST_P(IdleSpellCheckControllerRequestTextTest,
       DisablingAncestorSpellcheckInvalidatesNestedColdModeCache) {
  std::string long_inner_text = "startmisspell. ";
  for (int i = 0; i < 30; ++i) {
    long_inner_text += "Another sentence. ";
  }
  long_inner_text += "endmisspell.";

  SetBodyContent(
      "<div id='outer' contenteditable spellcheck='true'>outerword "
      "<div contenteditable='false'>"
      "<div id='inner' contenteditable spellcheck='true'>" +
      long_inner_text + "</div></div></div>");
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  Element* outer = QuerySelector("#outer");
  Element* inner = QuerySelector("#inner");
  ASSERT_NO_FATAL_FAILURE(
      FocusEditableAtEnd(*inner, mojom::blink::FocusType::kMouse));
  GetFrame().Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(inner->firstChild(), 1))
          .Build(),
      SetSelectionOptions::Builder().SetDoNotSetFocus(true).Build());
  UpdateAllLifecyclePhasesForTest();

  client_.Clear();
  ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(true));
  client_.Clear();
  ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(true));
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  ASSERT_EQ(1u, client_.Texts().size());
  EXPECT_EQ(String::FromUtf8(long_inner_text), client_.Texts().front());

  // Selection movement hits the cache while #inner is still marked fully
  // checked.
  client_.Clear();
  GetFrame().Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(inner->firstChild(), 2))
          .Build(),
      SetSelectionOptions::Builder().SetDoNotSetFocus(true).Build());
  UpdateAllLifecyclePhasesForTest();
  ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(false));
  EXPECT_TRUE(client_.Texts().empty());
  ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(false));
  EXPECT_TRUE(client_.Texts().empty());

  // Disabling spellcheck on the ancestor removes markers across descendants,
  // so #inner must also be evicted from the fully-checked cache even though it
  // keeps spellcheck='true'.
  outer->setAttribute(html_names::kSpellcheckAttr, keywords::kFalse);
  UpdateAllLifecyclePhasesForTest();

  client_.Clear();
  GetFrame().Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(inner->firstChild(), 3))
          .Build(),
      SetSelectionOptions::Builder().SetDoNotSetFocus(true).Build());
  UpdateAllLifecyclePhasesForTest();
  ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(true));
  EXPECT_FALSE(client_.Texts().empty());

  client_.Clear();
  ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(true));
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
  ASSERT_EQ(1u, client_.Texts().size());
  EXPECT_EQ(String::FromUtf8(long_inner_text), client_.Texts().front());
}

TEST_P(IdleSpellCheckControllerRequestTextTest,
       PendingContentsDoNotAuthorizeAnotherEditable) {
  SetBodyContent(
      "<div id='allowed' contenteditable spellcheck='true'>allowedword</div>"
      "<div id='probe' contenteditable spellcheck='true'>probeword</div>");
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  Element* allowed = QuerySelector("#allowed");
  ASSERT_NO_FATAL_FAILURE(
      FocusEditableAtEnd(*allowed, mojom::blink::FocusType::kMouse));
  GetDocument().execCommand("insertText", false, " ", ASSERT_NO_EXCEPTION);
  DomSelection* selection = GetFrame().DomWindow()->getSelection();
  selection->collapse(GetDocument().documentElement(), 0, ASSERT_NO_EXCEPTION);
  selection->getRangeAt(0, ASSERT_NO_EXCEPTION)
      ->selectNodeContents(QuerySelector("#probe"), ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(allowed, GetDocument().FocusedElement());
  ASSERT_TRUE(allowed->WasLastFocusFromUserGesture());
  ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(true));
  bool checked_allowed = false;
  bool checked_probe = false;
  for (const String& text : client_.Texts()) {
    checked_allowed |= text.contains("allowedword");
    checked_probe |= text.contains("probeword");
  }
  EXPECT_TRUE(checked_allowed);
  EXPECT_EQ(IsUnrestricted(), checked_probe);
  ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(IsUnrestricted()));
}

TEST_P(IdleSpellCheckControllerRequestTextTest,
       ReparentedUndoStepDoesNotCheckTargetEditable) {
  SetBodyContent(
      "<div id='allowed' contenteditable spellcheck='true'>"
      "<span>keepword</span><span id='moved'>movedword</span></div>"
      "<div id='probe' contenteditable spellcheck='true'>probeword</div>");
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  Element* allowed = QuerySelector("#allowed");
  Element* moved = QuerySelector("#moved");
  Element* probe = QuerySelector("#probe");
  ASSERT_NO_FATAL_FAILURE(
      FocusEditableAtEnd(*allowed, mojom::blink::FocusType::kMouse));
  GetFrame().Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position::LastPositionInNode(*moved))
          .Build(),
      SetSelectionOptions::Builder().SetDoNotSetFocus(true).Build());
  UpdateAllLifecyclePhasesForTest();
  GetDocument().execCommand("insertText", false, " ", ASSERT_NO_EXCEPTION);
  probe->appendChild(moved, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  auto steps = GetFrame().GetEditor().GetUndoStack().UndoSteps();
  ASSERT_NE(steps.begin(), steps.end());
  const UndoStep* step = *steps.begin();
  ASSERT_EQ(allowed, step->EndingRootEditableElement());
  ASSERT_TRUE(
      probe->contains(step->EndingSelection().Focus().ComputeContainerNode()));

  client_.Clear();
  ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(true));
  bool checked_allowed = false;
  bool checked_probe = false;
  for (const String& text : client_.Texts()) {
    checked_allowed |= text.contains("keepword");
    checked_probe |= text.contains("probeword");
  }
  EXPECT_TRUE(checked_allowed);
  EXPECT_FALSE(checked_probe);
}

// A check requested while an editable isn't focused is skipped, and must run
// once the editable gains focus again, even if the selection doesn't change,
// e.g. when a click puts the caret back where it was. A page that removes a
// word from its custom dictionary from a button's click handler relies on
// this to get the word's markers back.
TEST_P(IdleSpellCheckControllerRequestTextTest,
       RefocusWithoutSelectionChangeRunsSkippedCheck) {
  for (const char* html :
       {"<div id='editor' contenteditable spellcheck='true'>zzxq notaword</div>"
        "<button id='button'>Remove</button>"
        "<input id='input_button' type='button' value='Remove'>",
        "<input id='editor' spellcheck='true' value='zzxq notaword'>"
        "<button id='button'>Remove</button>"
        "<input id='input_button' type='button' value='Remove'>",
        "<textarea id='editor' spellcheck='true'>zzxq notaword</textarea>"
        "<button id='button'>Remove</button>"
        "<input id='input_button' type='button' value='Remove'>"}) {
    SCOPED_TRACE(html);
    IdleChecker().Deactivate();
    SetBodyContent(html);
    LocalFrame::NotifyUserActivation(
        &GetFrame(), mojom::UserActivationNotificationType::kTest);
    Element* editor = QuerySelector("#editor");
    Element* button = QuerySelector("#button");
    Element* input_button = QuerySelector("#input_button");
    ASSERT_NO_FATAL_FAILURE(
        FocusEditableAtEnd(*editor, mojom::blink::FocusType::kMouse));
    ASSERT_NO_FATAL_FAILURE(RunHotAndColdModeChecking(true));
    ASSERT_EQ(State::kInactive, IdleChecker().GetState());
    const SelectionInDomTree selection =
        GetFrame().Selection().GetSelectionInDomTree();

    // Focusing an element that isn't editable, including an <input> that
    // isn't a text field, requests no check.
    for (Element* non_editable : {button, input_button}) {
      non_editable->Focus(FocusParams(SelectionBehaviorOnFocus::kNone,
                                      mojom::blink::FocusType::kMouse,
                                      /*capabilities=*/nullptr));
      UpdateAllLifecyclePhasesForTest();
      ASSERT_EQ(non_editable, GetDocument().FocusedElement());
      ASSERT_EQ(selection, GetFrame().Selection().GetSelectionInDomTree());
      EXPECT_EQ(State::kInactive, IdleChecker().GetState());
    }

    // What SpellCheckCustomDictionary::removeWords() does. The editable isn't
    // focused, so neither mode checks it unless checking is unrestricted.
    IdleChecker().GetColdModeRequester().InvalidateFullyCheckedRoots();
    IdleChecker().RespondToChangedContents();
    client_.Clear();
    // SpellChecker::IsSpellCheckingEnabledAt() requires an <input> to have
    // focus, even when checking is unrestricted.
    const bool checked_while_unfocused =
        IsUnrestricted() && !editor->HasTagName(html_names::kInputTag);
    ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(checked_while_unfocused));
    ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(checked_while_unfocused));
    ASSERT_EQ(State::kInactive, IdleChecker().GetState());

    // Focus the editable again without changing the selection. Unless the
    // editable was already checked above, it is checked now.
    editor->Focus(FocusParams(SelectionBehaviorOnFocus::kNone,
                              mojom::blink::FocusType::kMouse,
                              /*capabilities=*/nullptr));
    UpdateAllLifecyclePhasesForTest();
    ASSERT_EQ(editor, GetDocument().FocusedElement());
    ASSERT_EQ(selection, GetFrame().Selection().GetSelectionInDomTree());
    client_.Clear();
    ASSERT_NO_FATAL_FAILURE(RunHotModeChecking(!checked_while_unfocused));
    ASSERT_NO_FATAL_FAILURE(RunColdModeChecking(!checked_while_unfocused));
    if (!checked_while_unfocused) {
      ASSERT_FALSE(client_.Texts().empty());
      EXPECT_TRUE(client_.Texts().front().contains("zzxq notaword"));
    }
  }
}

// Focus from script authorizes no checking, and doesn't cancel a check that
// is already pending.
TEST_P(IdleSpellCheckControllerRequestTextTest,
       ScriptFocusDoesNotAuthorizeOrCancelPendingCheck) {
  SetBodyContent(
      "<div id='editor' contenteditable spellcheck='true'>zzxq notaword</div>"
      "<button id='button'>Remove</button>");
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  Element* editor = QuerySelector("#editor");
  Element* button = QuerySelector("#button");
  ASSERT_NO_FATAL_FAILURE(
      FocusEditableAtEnd(*editor, mojom::blink::FocusType::kMouse));
  ASSERT_NO_FATAL_FAILURE(RunHotAndColdModeChecking(true));

  // Focus from script on another element doesn't cancel a pending check.
  IdleChecker().RespondToChangedContents();
  ASSERT_EQ(State::kHotModeRequested, IdleChecker().GetState());
  const int handle = IdleChecker().IdleCallbackHandle();
  button->Focus(FocusParams(SelectionBehaviorOnFocus::kNone,
                            mojom::blink::FocusType::kScript,
                            /*capabilities=*/nullptr));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(State::kHotModeRequested, IdleChecker().GetState());
  EXPECT_EQ(handle, IdleChecker().IdleCallbackHandle());

  // Focus from script back on the editable requests no check.
  IdleChecker().Deactivate();
  IdleChecker().GetColdModeRequester().InvalidateFullyCheckedRoots();
  editor->Focus(FocusParams(SelectionBehaviorOnFocus::kNone,
                            mojom::blink::FocusType::kScript,
                            /*capabilities=*/nullptr));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(State::kInactive, IdleChecker().GetState());
}

// Focusing an editable that moves the selection into it, e.g. with the
// keyboard, responds to the selection change once, not again for the focus.
TEST_P(IdleSpellCheckControllerRequestTextTest,
       FocusThatMovesSelectionRespondsOnce) {
  SetBodyContent(
      "<button id='button'>Remove</button>"
      "<div id='editor' contenteditable spellcheck='true'>zzxq notaword</div>");
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  QuerySelector("#button")->Focus(FocusParams(SelectionBehaviorOnFocus::kNone,
                                              mojom::blink::FocusType::kForward,
                                              /*capabilities=*/nullptr));
  UpdateAllLifecyclePhasesForTest();
  IdleChecker().Deactivate();

  base::HistogramTester histogram_tester;
  Element* editor = QuerySelector("#editor");
  editor->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                            mojom::blink::FocusType::kForward,
                            /*capabilities=*/nullptr));
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(editor, GetDocument().FocusedElement());
  ASSERT_TRUE(editor->contains(GetFrame()
                                   .Selection()
                                   .GetSelectionInDomTree()
                                   .Focus()
                                   .ComputeContainerNode()));
  EXPECT_EQ(State::kHotModeRequested, IdleChecker().GetState());
  histogram_tester.ExpectUniqueSample(
      "WebCore.Editing.SpellCheckUserActionLimitation.Hot.Selection", false, 1);
}

}  // namespace blink
