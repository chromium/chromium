// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/spellcheck/idle_spell_check_controller.h"

#include <array>

#include "base/debug/crash_logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_idle_request_options.h"
#include "third_party/blink/renderer/core/editing/commands/undo_stack.h"
#include "third_party/blink/renderer/core/editing/commands/undo_step.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/editing/editor.h"
#include "third_party/blink/renderer/core/editing/ephemeral_range.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/iterators/character_iterator.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/spellcheck/cold_mode_spell_check_requester.h"
#include "third_party/blink/renderer/core/editing/spellcheck/hot_mode_spell_check_requester.h"
#include "third_party/blink/renderer/core/editing/spellcheck/spell_check_requester.h"
#include "third_party/blink/renderer/core/editing/spellcheck/spell_check_requester_helper.h"
#include "third_party/blink/renderer/core/editing/spellcheck/spell_checker.h"
#include "third_party/blink/renderer/core/editing/visible_selection.h"
#include "third_party/blink/renderer/core/editing/visible_units.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/scheduler/scripted_idle_task_controller.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cancellable_task.h"

namespace blink {

namespace {

constexpr base::TimeDelta kColdModeTimerInterval = base::Milliseconds(1000);
constexpr base::TimeDelta kConsecutiveColdModeTimerInterval =
    base::Milliseconds(200);
const int kHotModeRequestTimeoutMS = 200;
const int kInvalidHandle = -1;
const int kDummyHandleForForcedInvocation = -2;
constexpr base::TimeDelta kIdleSpellcheckTestTimeout = base::Seconds(10);

}  // namespace

class IdleSpellCheckController::IdleCallback final : public IdleTask {
 public:
  explicit IdleCallback(IdleSpellCheckController* controller)
      : controller_(controller) {}
  IdleCallback(const IdleCallback&) = delete;
  IdleCallback& operator=(const IdleCallback&) = delete;

  void Trace(Visitor* visitor) const final {
    visitor->Trace(controller_);
    IdleTask::Trace(visitor);
  }

 private:
  void invoke(IdleDeadline* deadline) final { controller_->Invoke(deadline); }

  const Member<IdleSpellCheckController> controller_;
};

IdleSpellCheckController::~IdleSpellCheckController() = default;

void IdleSpellCheckController::Trace(Visitor* visitor) const {
  visitor->Trace(cold_mode_requester_);
  visitor->Trace(spell_check_requester_);
  ExecutionContextLifecycleObserver::Trace(visitor);
}

IdleSpellCheckController::IdleSpellCheckController(
    LocalDOMWindow& window,
    SpellCheckRequester& requester)
    : ExecutionContextLifecycleObserver(&window),
      idle_callback_handle_(kInvalidHandle),
      cold_mode_requester_(
          MakeGarbageCollected<ColdModeSpellCheckRequester>(window)),
      spell_check_requester_(requester) {}

LocalDOMWindow& IdleSpellCheckController::GetWindow() const {
  DCHECK(GetExecutionContext());
  return *To<LocalDOMWindow>(GetExecutionContext());
}

Document& IdleSpellCheckController::GetDocument() const {
  DCHECK(GetExecutionContext());
  return *GetWindow().document();
}

bool IdleSpellCheckController::IsSpellCheckingEnabled() const {
  if (!GetExecutionContext())
    return false;
  return GetWindow().GetSpellChecker().IsSpellCheckingEnabled();
}

void IdleSpellCheckController::DisposeIdleCallback() {
  if (idle_callback_handle_ != kInvalidHandle && GetExecutionContext()) {
    ScriptedIdleTaskController::From(GetWindow())
        .CancelCallback(idle_callback_handle_);
  }
  idle_callback_handle_ = kInvalidHandle;
}

void IdleSpellCheckController::Deactivate() {
  state_ = State::kInactive;
  if (cold_mode_timer_.IsActive())
    cold_mode_timer_.Cancel();
  cold_mode_requester_->Deactivate();
  DisposeIdleCallback();
  spell_check_requester_->Deactivate();

  // Advance the undo step sequence so that a later hot mode invocation only
  // checks undo steps registered after the controller was reactivated.
  if (GetExecutionContext() &&
      RuntimeEnabledFeatures::SkipStaleUndoStepsInIdleSpellCheckEnabled()) {
    if (const LocalFrame* frame = GetWindow().GetFrame()) {
      const auto undo_steps = frame->GetEditor().GetUndoStack().UndoSteps();
      if (undo_steps.begin() != undo_steps.end()) {
        last_processed_undo_step_sequence_ =
            std::max(last_processed_undo_step_sequence_,
                     (*undo_steps.begin())->SequenceNumber());
      }
    }
  }
}

void IdleSpellCheckController::RespondToChangedSelection() {
  if (!IsSpellCheckingEnabled()) {
    Deactivate();
    return;
  }

  // We can skip this pass if the selection isn't the result of a user gesture.
  // For more see:
  // https://explainers-by-googlers.github.io/user-dictionary-leaks/
  const Element* focused_element = GetDocument().FocusedElement();
  if ((!focused_element || !focused_element->WasLastFocusFromUserGesture()) &&
      !base::FeatureList::IsEnabled(
          features::kUnrestrictSpellingAndGrammarForTesting)) {
    Deactivate();
    base::UmaHistogramBoolean(
        "WebCore.Editing.SpellCheckUserActionLimitation.Hot.Selection", true);
    return;
  }
  base::UmaHistogramBoolean(
      "WebCore.Editing.SpellCheckUserActionLimitation.Hot.Selection", false);

  if (IsInInvocation())
    return;

  needs_invocation_for_changed_selection_ = true;
  SetNeedsInvocation();
}

void IdleSpellCheckController::RespondToChangedFocus() {
  if (!IsSpellCheckingEnabled()) {
    Deactivate();
    return;
  }
  // Idle spell checking only checks the focused editable, and is otherwise
  // started by selection and content changes. Focusing an editable doesn't
  // always change the selection, e.g. when a click puts the caret back where it
  // was before the editable lost focus. Without this, a check skipped while the
  // editable wasn't focused, such as the one requested when a word is removed
  // from the document's custom dictionary, would wait for the next selection
  // change. A check runs only if the editable hasn't been fully checked since,
  // so this costs little when nothing is pending.

  // A check is already pending, e.g. because focusing moved the selection.
  if (state_ == State::kHotModeRequested) {
    return;
  }
  // Only user focus counts. Focus from script authorizes no checking, and
  // must not cancel a check that is already pending either, which
  // RespondToChangedSelection() would do.
  const Element* focused_element = GetDocument().FocusedElement();
  if (!focused_element || !focused_element->WasLastFocusFromUserGesture()) {
    return;
  }
  // Respond only if the selection is in the editable that gained focus. This
  // leaves out non-editable controls, focusable elements inside an editable
  // and read-only text controls. When focus moves to another editable, the
  // selection follows later and responds itself.
  const Position& position =
      GetWindow().GetFrame()->Selection().GetSelectionInDomTree().Focus();
  const Element* root_editable = RootEditableElementOf(position);
  if (!root_editable || !IsFocusedEditingRoot(*root_editable)) {
    return;
  }
  RespondToChangedSelection();
}

void IdleSpellCheckController::RespondToChangedContents() {
  if (!IsSpellCheckingEnabled()) {
    Deactivate();
    return;
  }

  // We can skip this pass if the page isn't being interacted with.
  // This isn't the ideal signal, as it has a 5 second timeout, but it's
  // enough to prevent a user focused field from being taken advantage of.
  // For more see:
  // https://explainers-by-googlers.github.io/user-dictionary-leaks/
  if (!LocalFrame::HasTransientUserActivation(GetWindow().GetFrame()) &&
      !base::FeatureList::IsEnabled(
          features::kUnrestrictSpellingAndGrammarForTesting)) {
    Deactivate();
    base::UmaHistogramBoolean(
        "WebCore.Editing.SpellCheckUserActionLimitation.Hot.Contents", true);
    return;
  }
  base::UmaHistogramBoolean(
      "WebCore.Editing.SpellCheckUserActionLimitation.Hot.Contents", false);

  if (IsInInvocation())
    return;

  needs_invocation_for_changed_contents_ = true;
  SetNeedsInvocation();
}

void IdleSpellCheckController::RespondToChangedEnablement() {
  if (!IsSpellCheckingEnabled()) {
    Deactivate();
    return;
  }

  // We can skip this pass as it must be the result of a script.
  // For more see:
  // https://explainers-by-googlers.github.io/user-dictionary-leaks/
  if (!base::FeatureList::IsEnabled(
          features::kUnrestrictSpellingAndGrammarForTesting)) {
    Deactivate();
    base::UmaHistogramBoolean(
        "WebCore.Editing.SpellCheckUserActionLimitation.Hot.Enablement", true);
    return;
  }
  base::UmaHistogramBoolean(
      "WebCore.Editing.SpellCheckUserActionLimitation.Hot.Enablement", false);

  if (IsInInvocation())
    return;

  needs_invocation_for_changed_enablement_ = true;
  SetNeedsInvocation();
}

void IdleSpellCheckController::SetNeedsInvocation() {
  DCHECK(IsSpellCheckingEnabled());

  if (state_ == State::kHotModeRequested)
    return;

  cold_mode_requester_->ClearProgress();

  if (state_ == State::kColdModeTimerStarted) {
    DCHECK(cold_mode_timer_.IsActive());
    cold_mode_timer_.Cancel();
  }

  if (state_ == State::kColdModeRequested)
    DisposeIdleCallback();

  IdleRequestOptions* options = IdleRequestOptions::Create();
  options->setTimeout(kHotModeRequestTimeoutMS);
  idle_callback_handle_ =
      ScriptedIdleTaskController::From(GetWindow())
          .RegisterCallback(MakeGarbageCollected<IdleCallback>(this), options);
  state_ = State::kHotModeRequested;
}

void IdleSpellCheckController::SetNeedsColdModeInvocation() {
  DCHECK(IsSpellCheckingEnabled());
  if (state_ != State::kInactive && state_ != State::kInHotModeInvocation &&
      state_ != State::kInColdModeInvocation)
    return;

  DCHECK(!cold_mode_timer_.IsActive());
  base::TimeDelta interval = state_ == State::kInColdModeInvocation
                                 ? kConsecutiveColdModeTimerInterval
                                 : kColdModeTimerInterval;
  cold_mode_timer_ = PostDelayedCancellableTask(
      *GetWindow().GetTaskRunner(TaskType::kInternalDefault), FROM_HERE,
      BindOnce(&IdleSpellCheckController::ColdModeTimerFired,
               WrapPersistent(this)),
      interval);
  state_ = State::kColdModeTimerStarted;
}

void IdleSpellCheckController::ColdModeTimerFired() {
  DCHECK_EQ(State::kColdModeTimerStarted, state_);

  if (!IsSpellCheckingEnabled()) {
    Deactivate();
    return;
  }

  idle_callback_handle_ =
      ScriptedIdleTaskController::From(GetWindow())
          .RegisterCallback(MakeGarbageCollected<IdleCallback>(this),
                            IdleRequestOptions::Create());
  state_ = State::kColdModeRequested;
}

bool IdleSpellCheckController::NeedsHotModeCheckingUnderCurrentSelection()
    const {
  const Position& position =
      GetWindow().GetFrame()->Selection().GetSelectionInDomTree().Focus();
  const Element* root_editable = RootEditableElementOf(position);
  if (!root_editable || !root_editable->isConnected()) {
    return false;
  }
  if (!base::FeatureList::IsEnabled(
          features::kUnrestrictSpellingAndGrammarForTesting) &&
      !IsFocusedEditingRoot(*root_editable)) {
    return false;
  }

  if (needs_invocation_for_changed_contents_ ||
      needs_invocation_for_changed_enablement_) {
    return true;
  }

  // If there's only selection movement, we skip hot mode if cold mode has
  // already fully checked the current element.
  DCHECK(needs_invocation_for_changed_selection_);
  // Focus can change after the selection notification without a new
  // notification, so re-check the user gesture here.
  if (!base::FeatureList::IsEnabled(
          features::kUnrestrictSpellingAndGrammarForTesting)) {
    const Element* focused_element = GetDocument().FocusedElement();
    if (!focused_element || !focused_element->WasLastFocusFromUserGesture()) {
      return false;
    }
  }
  const auto* element = DynamicTo<Element>(HighestEditableRoot(position));
  if (!element) {
    return false;
  }
  return !cold_mode_requester_->HasFullyChecked(*element);
}

void IdleSpellCheckController::HotModeInvocation(IdleDeadline* deadline) {
  TRACE_EVENT0("blink", "IdleSpellCheckController::hotModeInvocation");

  // TODO(xiaochengh): Figure out if this has any performance impact.
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kEditing);

  HotModeSpellCheckRequester requester(*spell_check_requester_);

  if (NeedsHotModeCheckingUnderCurrentSelection()) {
    requester.CheckSpellingAt(
        GetWindow().GetFrame()->Selection().GetSelectionInDomTree().Focus());
  }

  const uint64_t watermark = last_processed_undo_step_sequence_;
  for (const UndoStep* step :
       GetWindow().GetFrame()->GetEditor().GetUndoStack().UndoSteps()) {
    if (step->SequenceNumber() <= watermark)
      break;
    last_processed_undo_step_sequence_ =
        std::max(step->SequenceNumber(), last_processed_undo_step_sequence_);
    if (deadline->timeRemaining() == 0)
      break;
    // The ending selection stored in undo stack can be invalid, disconnected
    // or have been moved to another document, so we should check its validity
    // before using it.
    if (!step->EndingSelection().IsValidFor(GetDocument()))
      continue;
    const Position& focus = step->EndingSelection().Focus();
    const Element* root_editable = RootEditableElementOf(focus);
    if (!root_editable || root_editable != step->EndingRootEditableElement()) {
      continue;
    }
    requester.CheckSpellingAt(focus);
  }

  needs_invocation_for_changed_selection_ = false;
  needs_invocation_for_changed_contents_ = false;
  needs_invocation_for_changed_enablement_ = false;
}

void IdleSpellCheckController::Invoke(IdleDeadline* deadline) {
  DCHECK_NE(idle_callback_handle_, kInvalidHandle);
  idle_callback_handle_ = kInvalidHandle;

  if (!IsSpellCheckingEnabled()) {
    Deactivate();
    return;
  }

  // If focus node has canonical position null then spellcheck should not
  // be executed.
  Position selection_focus =
      GetWindow().GetFrame()->Selection().GetSelectionInDomTree().Focus();
  if (selection_focus) {
    GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kEditing);
    if (CanonicalPositionOf(EphemeralRange(selection_focus).StartPosition())
            .IsNull()) {
      Deactivate();
      return;
    }
  }

  if (state_ == State::kHotModeRequested) {
    state_ = State::kInHotModeInvocation;
    HotModeInvocation(deadline);
    SetNeedsColdModeInvocation();
  } else if (state_ == State::kColdModeRequested) {
    state_ = State::kInColdModeInvocation;
    cold_mode_requester_->Invoke(deadline);
    if (cold_mode_requester_->FullyCheckedCurrentRootEditable()) {
      state_ = State::kInactive;
    } else {
      SetNeedsColdModeInvocation();
    }
  } else {
    // TODO(crbug.com/1424540): The other states are unexpected but reached in
    // real world. We work around it and dump debugging information.
    static auto* state_data = base::debug::AllocateCrashKeyString(
        "spellchecker-state-on-invocation", base::debug::CrashKeySize::Size32);
    base::debug::SetCrashKeyString(state_data, GetStateAsString());
    DUMP_WILL_BE_NOTREACHED() << GetStateAsString();
    Deactivate();
  }
}

void IdleSpellCheckController::ContextDestroyed() {
  Deactivate();
}

void IdleSpellCheckController::ForceInvocationForTesting() {
  if (!IsSpellCheckingEnabled())
    return;

  bool cross_origin_isolated_capability =
      GetExecutionContext() &&
      GetExecutionContext()->CrossOriginIsolatedCapability();

  auto* deadline = MakeGarbageCollected<IdleDeadline>(
      base::TimeTicks::Now() + kIdleSpellcheckTestTimeout,
      cross_origin_isolated_capability,
      IdleDeadline::CallbackType::kCalledWhenIdle);

  switch (state_) {
    case State::kColdModeTimerStarted:
      cold_mode_timer_.Cancel();
      state_ = State::kColdModeRequested;
      idle_callback_handle_ = kDummyHandleForForcedInvocation;
      Invoke(deadline);
      break;
    case State::kHotModeRequested:
    case State::kColdModeRequested:
      if (GetExecutionContext()) {
        ScriptedIdleTaskController::From(GetWindow())
            .CancelCallback(idle_callback_handle_);
      }
      Invoke(deadline);
      break;
    case State::kInactive:
      break;
    case State::kInHotModeInvocation:
    case State::kInColdModeInvocation:
      NOTREACHED();
  }
}

void IdleSpellCheckController::SkipColdModeTimerForTesting() {
  DCHECK(cold_mode_timer_.IsActive());
  cold_mode_timer_.Cancel();
  ColdModeTimerFired();
}

void IdleSpellCheckController::SetNeedsMoreColdModeInvocationForTesting() {
  cold_mode_requester_->SetNeedsMoreInvocationForTesting();
}

void IdleSpellCheckController::SetSpellCheckingDisabled(
    const Element& element) {
  cold_mode_requester_->RemoveFromFullyChecked(element);
}

const char* IdleSpellCheckController::GetStateAsString() const {
  static const auto kTexts = std::to_array<const char*>({
#define V(state) #state,
      FOR_EACH_IDLE_SPELL_CHECK_CONTROLLER_STATE(V)
#undef V
  });

  auto index = std::to_underlying(state_);
  if (index < std::size(kTexts)) {
    return kTexts[index];
  }
  return "Invalid";
}

}  // namespace blink
