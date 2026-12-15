// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/interaction/interactive_test.h"

#include <functional>
#include <memory>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>

#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "build/build_config.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_state_observers.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/interaction_sequence.h"
#include "ui/base/interaction/interaction_test_util.h"
#include "ui/base/interaction/interactive_test_definitions.h"
#include "ui/base/interaction/interactive_test_internal.h"
#include "ui/base/interaction/polling_state_observer.h"
#include "ui/base/interaction/state_observer.h"

namespace ui::test {

using internal::kInteractiveTestPivotElementId;

InteractiveTestApi::InteractiveTestApi()
    : private_test_impl_(std::make_unique<internal::InteractiveTestPrivate>()) {
}
InteractiveTestApi::~InteractiveTestApi() = default;

InteractionSequence::StepBuilder InteractiveTestApi::PressButton(
    ElementSpecifier button,
    InputType input_type) {
  StepBuilder builder;
  builder.SetDescription("PressButton()");
  builder.SetElement(button);
  builder.SetMustRemainVisible(false);
  builder.SetStartCallback(base::BindOnce(
      [](InputType input_type, InteractiveTestApi* test,
         InteractionSequence* seq, TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "PressButton",
            test->test_util().PressButton(el, input_type));
      },
      input_type, base::Unretained(this)));
  return builder;
}

InteractionSequence::StepBuilder InteractiveTestApi::SelectMenuItem(
    ElementSpecifier menu_item,
    InputType input_type) {
#if !BUILDFLAG(IS_ANDROID)
  // Android only has `android_browsertests`, which does not count as an
  // interactive test. However, menus should be able to be shown on this
  // platform.
  RequireInteractiveTest();
#endif
  StepBuilder builder;
  builder.SetDescription("SelectMenuItem()");
  builder.SetElement(menu_item);
  builder.SetMustRemainVisible(false);
  builder.SetStartCallback(base::BindOnce(
      [](InputType input_type, InteractiveTestApi* test,
         InteractionSequence* seq, TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "SelectMenuItem",
            test->test_util().SelectMenuItem(el, input_type));
      },
      input_type, base::Unretained(this)));
  return builder;
}

InteractionSequence::StepBuilder InteractiveTestApi::DoDefaultAction(
    ElementSpecifier element,
    InputType input_type) {
  StepBuilder builder;
  builder.SetDescription("DoDefaultAction()");
  builder.SetElement(element);
  builder.SetMustRemainVisible(false);
  builder.SetStartCallback(base::BindOnce(
      [](InputType input_type, InteractiveTestApi* test,
         InteractionSequence* seq, TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "DoDefaultAction",
            test->test_util().DoDefaultAction(el, input_type));
      },
      input_type, base::Unretained(this)));
  return builder;
}

InteractionSequence::StepBuilder InteractiveTestApi::SelectTab(
    ElementSpecifier tab_collection,
    size_t tab_index,
    InputType input_type,
    std::optional<size_t> expected_index_after_selection) {
  StepBuilder builder;
  builder.SetDescription(base::StringPrintf("SelectTab( %zu )", tab_index));
  builder.SetElement(tab_collection);
  builder.SetStartCallback(base::BindOnce(
      [](size_t index, InputType input_type,
         std::optional<size_t> expected_index_after_selection,
         InteractiveTestApi* test, InteractionSequence* seq,
         TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "SelectTab",
            test->test_util().SelectTab(el, index, input_type,
                                        expected_index_after_selection));
      },
      tab_index, input_type, expected_index_after_selection,
      base::Unretained(this)));
  return builder;
}

InteractionSequence::StepBuilder InteractiveTestApi::SelectDropdownItem(
    ElementSpecifier collection,
    size_t item,
    InputType input_type) {
  // "Don't care" option directly sets the value; the other actually require
  // popping out the dropdown menu and selecting an item which is not reliable
  // in non-interactive tests.
  if (input_type != InputType::kDontCare) {
    RequireInteractiveTest();
  }

  StepBuilder builder;
  builder.SetDescription(base::StringPrintf("SelectDropdownItem( %zu )", item));
  builder.SetElement(collection);
  builder.SetStartCallback(base::BindOnce(
      [](size_t item, InputType input_type, InteractiveTestApi* test,
         InteractionSequence* seq, TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "SelectDropdownItem",
            test->test_util().SelectDropdownItem(el, item, input_type));
      },
      item, input_type, base::Unretained(this)));
  return builder;
}

InteractionSequence::StepBuilder InteractiveTestApi::EnterText(
    ElementSpecifier element,
    std::u16string text,
    TextEntryMode mode) {
  StepBuilder builder;
  builder.SetDescription(base::StringPrintf("EnterText( \"%s\" )",
                                            base::UTF16ToUTF8(text).c_str()));
  builder.SetElement(element);
  builder.SetStartCallback(base::BindOnce(
      [](std::u16string text, TextEntryMode mode, InteractiveTestApi* test,
         InteractionSequence* seq, TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "EnterText",
            test->test_util().EnterText(el, std::move(text), mode));
      },
      std::move(text), mode, base::Unretained(this)));
  return builder;
}

InteractionSequence::StepBuilder InteractiveTestApi::ActivateSurface(
    ElementSpecifier element) {
  RequireInteractiveTest();
  StepBuilder builder;
  builder.SetDescription("ActivateSurface()");
  builder.SetElement(element);
  builder.SetStartCallback(base::BindOnce(
      [](InteractiveTestApi* test, InteractionSequence* seq,
         TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "ActivateSurface", test->test_util().ActivateSurface(el));
      },
      base::Unretained(this)));
  return builder;
}

InteractionSequence::StepBuilder InteractiveTestApi::FocusElement(
    ElementSpecifier element) {
  RequireInteractiveTest();
  StepBuilder builder;
  builder.SetDescription("FocusElement()");
  builder.SetElement(element);
  builder.SetStartCallback(base::BindOnce(
      [](InteractiveTestApi* test, InteractionSequence* seq,
         TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "FocusElement", test->test_util().FocusElement(el));
      },
      base::Unretained(this)));
  return builder;
}

#if !BUILDFLAG(IS_IOS)
InteractionSequence::StepBuilder InteractiveTestApi::SendAccelerator(
    ElementSpecifier element,
    Accelerator accelerator) {
  StepBuilder builder;
  builder.SetDescription(base::StringPrintf(
      "SendAccelerator( %s )",
      base::UTF16ToUTF8(accelerator.GetShortcutText()).c_str()));
  builder.SetElement(element);
  builder.SetStartCallback(base::BindOnce(
      [](Accelerator accelerator, InteractiveTestApi* test,
         InteractionSequence* seq, TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "SendAccelerator",
            test->test_util().SendAccelerator(el, accelerator));
      },
      accelerator, base::Unretained(this)));
  return builder;
}

InteractionSequence::StepBuilder InteractiveTestApi::SendKeyPress(
    ElementSpecifier element,
    KeyboardCode key,
    int flags) {
  StepBuilder builder;
  std::ostringstream oss;
  oss << "SendKeyPress( " << key << ", " << flags << " )";
  builder.SetDescription(oss.str());
  builder.SetElement(element);
  builder.SetStartCallback(base::BindOnce(
      [](KeyboardCode key, int flags, InteractiveTestApi* test,
         InteractionSequence* seq, TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "SendKeyPress",
            test->test_util().SendKeyPress(el, key, flags));
      },
      key, flags, base::Unretained(this)));
  return builder;
}

#endif  // !BUILDFLAG(IS_IOS)

InteractionSequence::StepBuilder InteractiveTestApi::Confirm(
    ElementSpecifier element) {
  StepBuilder builder;
  builder.SetDescription("Confirm()");
  builder.SetElement(element);
  builder.SetStartCallback(base::BindOnce(
      [](InteractiveTestApi* test, InteractionSequence* seq,
         TrackedElement* el) {
        test->private_test_impl().HandleActionResult(
            seq, el, "Confirm", test->test_util().Confirm(el));
      },
      base::Unretained(this)));
  return builder;
}

InteractionSequence::StepBuilder InteractiveTestApi::DumpElements() {
  return WithElement(kInteractiveTestPivotElementId,
                     [this](TrackedElement* el) {
                       private_test_impl()
                           .DebugDumpElements(el->context())
                           .PrintTo(COMPACT_GOOGLE_LOG_INFO.stream());
                     });
}

InteractionSequence::StepBuilder InteractiveTestApi::DumpElementsInContext() {
  return WithElement(kInteractiveTestPivotElementId,
                     [this](TrackedElement* el) {
                       private_test_impl()
                           .DebugDumpContext(el->context())
                           .PrintTo(COMPACT_GOOGLE_LOG_INFO.stream());
                     });
}

// static
InteractionSequence::StepBuilder InteractiveTestApi::WaitForShow(
    ElementSpecifier element,
    bool transition_only_on_event) {
  StepBuilder step;
  step.SetDescription("WaitForShow()");
  step.SetElement(element);
  step.SetTransitionOnlyOnEvent(transition_only_on_event);
  return step;
}

// static
InteractionSequence::StepBuilder InteractiveTestApi::WaitForHide(
    ElementSpecifier element,
    bool transition_only_on_event) {
  StepBuilder step;
  step.SetDescription("WaitForHide()");
  step.SetElement(element);
  step.SetType(InteractionSequence::StepType::kHidden);
  step.SetTransitionOnlyOnEvent(transition_only_on_event);
  return step;
}

// static
InteractionSequence::StepBuilder InteractiveTestApi::WaitForEvent(
    ElementSpecifier element,
    CustomElementEventType event) {
  StepBuilder step;
  step.SetDescription(
      base::StringPrintf("WaitForEvent( %s )", event.GetName().c_str()));
  step.SetElement(element);
  step.SetType(InteractionSequence::StepType::kCustomEvent, event);
  return step;
}

// static
InteractiveTestApi::StepBuilder InteractiveTestApi::EnsureNotPresent(
    ElementIdentifier element_to_check) {
  return std::move(
      WithElement(kInteractiveTestPivotElementId,
                  [element_to_check](InteractionSequence* seq,
                                     TrackedElement* reference) {
                    auto* const tracker = ElementTracker::GetElementTracker();
                    auto* const element =
                        seq->IsCurrentStepInAnyContextForTesting()
                            ? tracker->GetElementInAnyContext(element_to_check)
                            : tracker->GetFirstMatchingElement(
                                  element_to_check, reference->context());
                    if (element) {
                      LOG(ERROR) << "Expected element " << element->ToString()
                                 << " not to be present but it was present.";
                      seq->FailForTesting();
                    }
                  })
          .SetDescription(base::StringPrintf(
              "EnsureNotPresent( %s )", element_to_check.GetName().c_str())));
}

// static
InteractiveTestApi::StepBuilder InteractiveTestApi::EnsurePresent(
    ElementSpecifier element_to_check) {
  return std::move(
      WithElement(element_to_check, base::DoNothing())
          .SetDescription(base::StringPrintf(
              "EnsurePresent( %s )",
              internal::DescribeElement(element_to_check).c_str())));
}

InteractiveTestApi::MultiStep InteractiveTestApi::WaitForElementCount(
    ElementIdentifier id,
    size_t count) {
  auto steps = Steps(
      WithElement(internal::kInteractiveTestPivotElementId,
                  [this, id](InteractionSequence* seq, TrackedElement* el) {
                    private_test_impl().AddStateObserver(
                        internal::kWaitForElementCountState.identifier(),
                        el->context(),
                        std::make_unique<internal::ElementCountStateObserver>(
                            id, seq->IsCurrentStepInAnyContextForTesting()
                                    ? ElementContext()
                                    : el->context()));
                  }),
      WaitForState(internal::kWaitForElementCountState, count),
      StopObservingState(internal::kWaitForElementCountState));
  AddDescriptionPrefix(steps, "WaitForElementCount");
  return steps;
}

InteractionSequence::StepBuilder InteractiveTestApi::NameElement(
    std::string_view name,
    AbsoluteElementSpecifier spec) {
  return NameElementRelative(kInteractiveTestPivotElementId, name,
                             GetFindElementCallback(std::move(spec)));
}

InteractiveTestApi::StepBuilder InteractiveTestApi::SetOnIncompatibleAction(
    OnIncompatibleAction action,
    const char* reason) {
  return Do(base::BindOnce(
      [](InteractiveTestApi* test, OnIncompatibleAction action,
         std::string reason) {
        DCHECK(action == OnIncompatibleAction::kFailTest || !reason.empty());
        test->private_test_impl().on_incompatible_action_ = action;
        test->private_test_impl().on_incompatible_action_reason_ = reason;
      },
      base::Unretained(this), action, std::string(reason)));
}

constexpr char kInteractiveErrorMessage[] = R"(

The test verb you are trying to use requires an interactive test environment.

This is one in which the test can safely control things like mouse movement and
window activation, without having to worry about other processes making changes
that can cause flakiness.

Q: But I was just selecting a menu item!
A: In tests where process exclusivity is not guaranteed, if the test application
   loses focus, the menu could unexpectedly close, leading to flakiness. We want
   to preemptively avoid these flakes.

Solutions:
 - Use PressButton() instead of MoveMouseTo() + ClickMouse()
 - Move your browser test from browser_tests to interactive_ui_tests
 - Move your Ash test into chromeos_integration_tests

How to make a browser test interactive:
 - Rename your test file from *_browsertest.cc to *_interactive_uitest.cc
    * e.g. my_system_browsertest.cc -> my_system_interactive_uitest.cc
 - Rename your test class from *Browsertest to *UiTest
    * e.g. MySystemBrowserTest -> MySystemUiTest
 - Edit chrome/test/BUILD.gn to move your test from the "browser_tests" target
   to the "interactive_ui_tests" target.
    * Ensure that if your test only ran in certain configurations, in
      browser_tests, it is gated by the same conditions in interactive_ui_tests.
)";

void InteractiveTestApi::RequireInteractiveTest() {
  CHECK(internal::InteractiveTestPrivate::allow_interactive_test_verbs_)
      << kInteractiveErrorMessage;
}

bool InteractiveTestApi::RunTestSequenceImpl(
    ElementContext context,
    InteractionSequence::Builder builder) {
  builder.SetContext(context);

  private_test_impl_->Init(context);

  builder.SetCompletedCallback(
      base::BindOnce(&internal::InteractiveTestPrivate::OnSequenceComplete,
                     base::Unretained(private_test_impl_.get())));
  builder.SetAbortedCallback(
      base::BindOnce(&internal::InteractiveTestPrivate::OnSequenceAborted,
                     base::Unretained(private_test_impl_.get())));
  builder.SetDelegateForTesting(private_test_impl_.get());
  auto sequence = builder.Build();

  {
    base::test::ScopedRunLoopTimeout timeout(
        FROM_HERE, std::nullopt,
        base::BindRepeating(
            [](base::WeakPtr<InteractionSequence> sequence,
               base::WeakPtr<internal::InteractiveTestPrivate> impl) {
              std::ostringstream oss;
              ElementContext context;
              if (sequence) {
                const auto data = sequence->BuildAbortedData(
                    InteractionSequence::AbortedReason::kSequenceTimedOut);
                oss << internal::kInteractiveTestFailedMessagePrefix << data;
                context = data.context;
                if (data.step_type != InteractionSequence::StepType::kHidden &&
                    context && !data.element && data.element_id) {
                  const size_t elements_in_context =
                      ui::ElementTracker::GetElementTracker()
                          ->GetAllMatchingElements(data.element_id, context)
                          .size();
                  const size_t total_elements =
                      ui::ElementTracker::GetElementTracker()
                          ->GetAllMatchingElementsInAnyContext(data.element_id)
                          .size();
                  if (elements_in_context == 0U && total_elements > 0U) {
                    oss << "\nNote that there were matching elements in other "
                           "contexts; did you forget InSameContext() or "
                           "InAnyContext()?";
                  }
                }
              } else {
                oss << "Interactive test: timeout after test sequence "
                       "destroyed; a failure message may already have been "
                       "logged.";
              }
              if (impl) {
                const auto additional_context = impl->GetAdditionalContext();
                if (!additional_context.empty()) {
                  oss << "\nAdditional test context:";
                  for (const auto& ctx : additional_context) {
                    oss << "\n * " << ctx;
                  }
                }
                oss << "\n";
                impl->DebugDumpElements(context).PrintTo(oss);
                if (!impl->deferred_failures_.empty()) {
                  oss << "\nSome previous steps failed:";
                  for (const auto& failure : impl->deferred_failures_) {
                    oss << "\n" << failure;
                  }
                }
                impl->set_timed_out(true);
              }
              return oss.str();
            },
            sequence->AsWeakPtr(), private_test_impl().GetAsWeakPtr()));
    sequence->RunSynchronouslyForTesting();
  }

  private_test_impl_->Cleanup();

  return private_test_impl_->success_;
}

// static
InteractiveTestApi::FindElementCallback
InteractiveTestApi::GetFindElementCallback(AbsoluteElementSpecifier spec) {
  using ContextCallback = base::OnceCallback<TrackedElement*(ElementContext)>;
  return std::visit(
      absl::Overload{
          [](TrackedElement* el) {
            CHECK(el) << "NameElement(TrackedElement*): element must be set.";
            return base::BindOnce(
                [](const SafeElementReference& ref, TrackedElement*) {
                  LOG_IF(ERROR, !ref.get()) << "NameElement(TrackedElement*): "
                                               "element ceased to be valid "
                                               "before step was executed.";
                  return ref.get();
                },
                SafeElementReference(el));
          },
          [](std::reference_wrapper<TrackedElement*> ref) {
            return base::BindOnce(
                [](std::reference_wrapper<TrackedElement*> ref,
                   TrackedElement*) {
                  LOG_IF(ERROR, !ref.get()) << "NameElement(TrackedElement*): "
                                               "element ceased to be valid "
                                               "before step was executed.";
                  return ref.get();
                },
                ref);
          },
          [](ContextCallback& callback) {
            return base::BindOnce(
                [](ContextCallback callback, TrackedElement* relative_to) {
                  return std::move(callback).Run(relative_to->context());
                },
                std::move(callback));
          },
          [](base::OnceCallback<TrackedElement*()>& callback) {
            return base::RectifyCallback<FindElementCallback>(
                std::move(callback));
          }},
      spec);
}

InteractiveTestApi::MultiStep InteractiveTestApi::WaitForElementMatchingImpl(
    ui::ElementIdentifier id,
    base::RepeatingCallback<bool(const TrackedElement*)> predicate,
    bool poll) {
  MultiStep steps;
  if (poll) {
    steps = Steps(
        WithElement(
            internal::kInteractiveTestPivotElementId,
            [this, id, predicate](InteractionSequence* seq,
                                  TrackedElement* el) {
              private_test_impl().AddStateObserver(
                  internal::kWaitForElementMatchingImplState.identifier(),
                  el->context(),
                  std::make_unique<PollingStateObserver<bool>>(
                      [id,
                       context = seq->IsCurrentStepInAnyContextForTesting()
                                     ? ElementContext()
                                     : el->context(),
                       predicate] {
                        return !!internal::ElementMatcherStateObserver::
                                    GetMatchingElement(id, context, predicate);
                      }));
            }),
        WaitForState(internal::kWaitForElementMatchingImplState, true),
        StopObservingState(internal::kWaitForElementMatchingImplState));
  } else {
    steps =
        Steps(WithElement(
                  internal::kInteractiveTestPivotElementId,
                  [this, id, predicate](InteractionSequence* seq,
                                        TrackedElement* el) {
                    private_test_impl().AddStateObserver(
                        internal::kWaitForMatchingElementState.identifier(),
                        el->context(),
                        std::make_unique<internal::ElementMatcherStateObserver>(
                            id,
                            seq->IsCurrentStepInAnyContextForTesting()
                                ? ElementContext()
                                : el->context(),
                            predicate));
                  }),
              WaitForState(internal::kWaitForMatchingElementState, true),
              StopObservingState(internal::kWaitForMatchingElementState));
  }
  AddDescriptionPrefix(steps, "WaitForElementMatching()");
  return steps;
}

InteractiveTestApi::MultiStep InteractiveTestApi::NameElementWithSecondaryId(
    ui::ElementIdentifier id,
    std::string_view secondary_id,
    std::string_view name,
    bool wait_for_present) {
  MultiStep steps;
  std::string to_find(secondary_id);
  const auto predicate = [to_find](const ui::TrackedElement* el) {
    return el->GetSecondaryIdentifier() == to_find;
  };
  auto name_step = NameElementMatching(id, name, predicate);
  if (wait_for_present) {
    // Don't allow waiting between finding the element and naming it.
    steps += WithoutDelay(WaitForElementMatching(id, predicate),
                          std::move(name_step));
  } else {
    steps += std::move(name_step);
  }
  AddDescriptionPrefix(steps, "NameElementWithSecondaryId()");
  return steps;
}

InteractionSequence::StepBuilder InteractiveTestApi::NameElementMatchingImpl(
    ui::ElementIdentifier id,
    std::string_view name,
    base::RepeatingCallback<bool(const TrackedElement*)> predicate) {
  return WithElement(
      internal::kInteractiveTestPivotElementId,
      [id, name = std::string(name), predicate](InteractionSequence* seq,
                                                TrackedElement* pivot) {
        auto* const result =
            internal::ElementMatcherStateObserver::GetMatchingElement(
                id,
                seq->IsCurrentStepInAnyContextForTesting() ? ElementContext()
                                                           : pivot->context(),
                predicate);
        if (!result) {
          LOG(ERROR) << "NameElement(): No element found.";
          seq->FailForTesting();
          return;
        }
        seq->NameElement(result, name);
      });
}

// static
void InteractiveTestApi::AddStep(InteractionSequence::Builder& builder,
                                 MultiStep multi_step) {
  for (auto& step : multi_step)
    builder.AddStep(step);
}

// static
void InteractiveTestApi::AddStep(MultiStep& dest, StepBuilder src) {
  dest.emplace_back(std::move(src));
}

// static
void InteractiveTestApi::AddStep(MultiStep& dest, MultiStep src) {
  for (auto& step : src) {
    dest.emplace_back(std::move(step));
  }
}

// static
void InteractiveTestApi::AddStep(MultiStep& dest,
                                 StepBuilder step,
                                 int step_number) {
  step.AddStepFrame(InteractionSequence::StepFrame("", step_number));
  dest.emplace_back(std::move(step));
}

// static
void InteractiveTestApi::AddStep(MultiStep& dest,
                                 MultiStep steps,
                                 int step_number) {
  for (auto& step : steps) {
    step.AddStepFrame(InteractionSequence::StepFrame("", step_number));
    dest.emplace_back(std::move(step));
  }
}

// static
void InteractiveTestApi::AddStep(InteractionSequence::Builder& builder,
                                 StepBuilder step,
                                 int step_number) {
  step.AddStepFrame(InteractionSequence::StepFrame("test", step_number));
  builder.AddStep(std::move(step));
}

// static
void InteractiveTestApi::AddStep(InteractionSequence::Builder& builder,
                                 MultiStep steps,
                                 int step_number) {
  for (auto& step : steps) {
    step.AddStepFrame(InteractionSequence::StepFrame("test", step_number));
    builder.AddStep(std::move(step));
  }
}

// static
void InteractiveTestApi::AddStep(
    InteractionSequence::Builder& builder,
    std::unique_ptr<InteractionSequence::Step> step,
    int step_number) {
  if (step) {
    step->step_stack.emplace_back("test", step_number);
  }
  builder.AddStep(std::move(step));
}

// static
void InteractiveTestApi::AddDescriptionPrefix(MultiStep& steps,
                                              std::string_view prefix) {
  for (auto& step : steps) {
    step.AddDescriptionPrefix(prefix);
  }
}

}  // namespace ui::test
