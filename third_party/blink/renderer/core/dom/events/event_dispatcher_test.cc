// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/dom/events/event_dispatcher.h"

#include <utility>

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/event_path.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/mouse_event.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

namespace {

// Keeps the click event, and when an input event fires (from the click's
// activation behavior), records what the kept click event exposes.
class KeptClickRecorder final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event* event) override {
    if (event->type() == event_type_names::kClick) {
      click_ = event;
      return;
    }
    if (event->type() != event_type_names::kInput || !click_) {
      return;
    }
    did_record_ = true;
    is_in_dispatch_post_process_ = click_->IsInDispatchPostProcess();
    target_ = click_->target();
    target_for_bindings_ = click_->targetForBindings();
    src_element_ = click_->srcElement();
  }

  Event* Click() const { return click_; }
  bool DidRecord() const { return did_record_; }
  bool IsInDispatchPostProcess() const { return is_in_dispatch_post_process_; }
  EventTarget* Target() const { return target_; }
  EventTarget* TargetForBindings() const { return target_for_bindings_; }
  EventTarget* SrcElement() const { return src_element_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(click_);
    visitor->Trace(target_);
    visitor->Trace(target_for_bindings_);
    visitor->Trace(src_element_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<Event> click_;
  Member<EventTarget> target_;
  Member<EventTarget> target_for_bindings_;
  Member<EventTarget> src_element_;
  bool did_record_ = false;
  bool is_in_dispatch_post_process_ = false;
};

class CallbackEventListener final : public NativeEventListener {
 public:
  explicit CallbackEventListener(base::RepeatingCallback<void(Event*)> callback)
      : callback_(std::move(callback)) {}

  void Invoke(ExecutionContext*, Event* event) override {
    callback_.Run(event);
  }

 private:
  base::RepeatingCallback<void(Event*)> callback_;
};

// Registers a CallbackEventListener for the lifetime of the scope so tests
// capturing stack locals never leave listeners attached across teardown.
class ScopedCallbackEventListener {
  STACK_ALLOCATED();

 public:
  ScopedCallbackEventListener(EventTarget& target,
                              const AtomicString& event_type,
                              base::RepeatingCallback<void(Event*)> callback)
      : target_(&target),
        event_type_(event_type),
        listener_(
            MakeGarbageCollected<CallbackEventListener>(std::move(callback))) {
    target_->addEventListener(event_type_, listener_);
  }
  ScopedCallbackEventListener(const ScopedCallbackEventListener&) = delete;
  ScopedCallbackEventListener& operator=(const ScopedCallbackEventListener&) =
      delete;
  ~ScopedCallbackEventListener() {
    target_->removeEventListener(event_type_, listener_, /*use_capture=*/false);
  }

 private:
  EventTarget* target_;
  AtomicString event_type_;
  CallbackEventListener* listener_;
};

}  // namespace

// Runs with the RetargetEventTargetInDefaultEventHandlers kill switch enabled
// and disabled.
class EventDispatcherDefaultHandlersTest
    : public PageTestBase,
      public testing::WithParamInterface<bool> {
 protected:
  EventDispatcherDefaultHandlersTest() : scoped_feature_(GetParam()) {}

  bool IsFeatureEnabled() const { return GetParam(); }

  // Creates a checkbox in an open shadow root of a host in the document.
  void SetUpCheckboxInShadowTree() {
    SetBodyInnerHTML("<div id=host></div>");
    host_ = GetElementById("host");
    ShadowRoot& shadow_root =
        host_->AttachShadowRootForTesting(ShadowRootMode::kOpen);
    shadow_root.SetInnerHTMLWithoutTrustedTypes(
        "<input id=checkbox type=checkbox>");
    checkbox_ = To<HTMLInputElement>(
        shadow_root.getElementById(AtomicString("checkbox")));
    ASSERT_TRUE(checkbox_);
  }

  Persistent<Element> host_;
  Persistent<HTMLInputElement> checkbox_;

 private:
  ScopedRetargetEventTargetInDefaultEventHandlersForTest scoped_feature_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         EventDispatcherDefaultHandlersTest,
                         testing::Bool());

TEST_P(EventDispatcherDefaultHandlersTest, ComposedClick) {
  SetUpCheckboxInShadowTree();
  auto* recorder = MakeGarbageCollected<KeptClickRecorder>();
  GetDocument().addEventListener(event_type_names::kClick, recorder);
  GetDocument().addEventListener(event_type_names::kInput, recorder);

  checkbox_->click();

  // Activation behavior runs either way.
  EXPECT_TRUE(checkbox_->Checked());
  ASSERT_TRUE(recorder->DidRecord());
  // Internal code sees the raw dispatch node either way.
  EXPECT_EQ(checkbox_, recorder->Target());
  EXPECT_EQ(recorder->TargetForBindings(), recorder->SrcElement());
  if (IsFeatureEnabled()) {
    EXPECT_TRUE(recorder->IsInDispatchPostProcess());
    EXPECT_EQ(host_, recorder->TargetForBindings());
  } else {
    // With the kill switch disabled, the new code is bypassed.
    EXPECT_FALSE(recorder->IsInDispatchPostProcess());
    EXPECT_EQ(recorder->Target(), recorder->TargetForBindings());
  }

  // After dispatch, the target is retargeted either way.
  EXPECT_FALSE(recorder->Click()->IsInDispatchPostProcess());
  EXPECT_EQ(host_, recorder->Click()->targetForBindings());
  EXPECT_EQ(host_, recorder->Click()->srcElement());
}

TEST_P(EventDispatcherDefaultHandlersTest, NonComposedClick) {
  SetUpCheckboxInShadowTree();
  auto* recorder = MakeGarbageCollected<KeptClickRecorder>();
  checkbox_->addEventListener(event_type_names::kClick, recorder);
  checkbox_->addEventListener(event_type_names::kInput, recorder);

  auto* click = MouseEvent::Create();
  click->initEvent(event_type_names::kClick, /*bubbles=*/true,
                   /*cancelable=*/true);
  ASSERT_FALSE(click->composed());
  // Dispatch it untrusted, as script would (EventTarget::DispatchEvent() would
  // mark it trusted).
  checkbox_->dispatchEventForBindings(click, ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(checkbox_->Checked());
  ASSERT_TRUE(recorder->DidRecord());
  EXPECT_EQ(checkbox_, recorder->Target());
  EXPECT_EQ(recorder->TargetForBindings(), recorder->SrcElement());
  if (IsFeatureEnabled()) {
    // The event does not leave the shadow tree, so the final target is null.
    EXPECT_TRUE(recorder->IsInDispatchPostProcess());
    EXPECT_EQ(nullptr, recorder->TargetForBindings());
  } else {
    EXPECT_FALSE(recorder->IsInDispatchPostProcess());
    EXPECT_EQ(recorder->Target(), recorder->TargetForBindings());
  }

  EXPECT_FALSE(click->IsInDispatchPostProcess());
  EXPECT_EQ(nullptr, click->targetForBindings());
  EXPECT_EQ(nullptr, click->srcElement());
}

TEST_P(EventDispatcherDefaultHandlersTest, MouseEventToAndFromElement) {
  SetUpCheckboxInShadowTree();
  Persistent<MouseEvent> click = MouseEvent::Create();
  click->initEvent(event_type_names::kClick, /*bubbles=*/true,
                   /*cancelable=*/true);
  click->SetComposed(true);

  bool did_record = false;
  Persistent<Node> seen_to_element;
  Persistent<Node> seen_from_element;
  ScopedCallbackEventListener on_input(
      GetDocument(), event_type_names::kInput,
      base::BindLambdaForTesting([&](Event*) {
        did_record = true;
        seen_to_element = click->toElement();
        // Because the event is no longer in a dispatch phase, script can
        // reinitialize its type to mouseout so fromElement() reads target.
        click->initEvent(event_type_names::kMouseout, /*bubbles=*/true,
                         /*cancelable=*/true);
        seen_from_element = click->fromElement();
      }));

  checkbox_->dispatchEventForBindings(click, ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(checkbox_->Checked());
  ASSERT_TRUE(did_record);
  if (IsFeatureEnabled()) {
    EXPECT_EQ(host_, seen_to_element);
    EXPECT_EQ(host_, seen_from_element);
  } else {
    EXPECT_EQ(checkbox_, seen_to_element);
    EXPECT_EQ(checkbox_, seen_from_element);
  }
  EXPECT_EQ(host_, click->fromElement());
}

TEST_P(EventDispatcherDefaultHandlersTest,
       NestedDispatchMissingWindowEventContext) {
  SetUpCheckboxInShadowTree();
  Persistent<Event> kept_click;
  ScopedCallbackEventListener on_click(
      GetDocument(), event_type_names::kClick,
      base::BindLambdaForTesting([&](Event* event) { kept_click = event; }));

  bool did_record = false;
  Persistent<EventTarget> seen_target;
  ScopedCallbackEventListener on_input(
      GetDocument(), event_type_names::kInput,
      base::BindLambdaForTesting([&](Event*) {
        ASSERT_TRUE(kept_click);
        ASSERT_TRUE(kept_click->IsPointerEvent());
        // Re-dispatching a PointerEvent with an empty type resets the event
        // path's window event context in InitEventPath() and returns early
        // before EnsureWindowEventContext().
        kept_click->initEvent(g_empty_atom, /*bubbles=*/true,
                              /*cancelable=*/true);
        GetDocument().body()->dispatchEventForBindings(kept_click,
                                                       ASSERT_NO_EXCEPTION);
        EXPECT_FALSE(kept_click->GetEventPath().HasWindowEventContext());
        did_record = true;
        seen_target = kept_click->targetForBindings();
      }));

  checkbox_->click();

  EXPECT_TRUE(checkbox_->Checked());
  ASSERT_TRUE(did_record);
  if (IsFeatureEnabled()) {
    EXPECT_EQ(nullptr, seen_target);
  } else {
    EXPECT_EQ(checkbox_, seen_target);
  }
  EXPECT_FALSE(kept_click->IsInDispatchPostProcess());
  EXPECT_EQ(nullptr, kept_click->targetForBindings());
}

TEST_P(EventDispatcherDefaultHandlersTest, DisconnectedPseudoElementTarget) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller { overflow: scroll; }
      #scroller::scroll-button(block-end) { content: ""; }
    </style>
    <div id="scroller"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* scroller = GetElementById("scroller");
  ASSERT_TRUE(scroller);
  PseudoElement* scroll_button =
      scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);
  ASSERT_TRUE(scroll_button);
  ASSERT_TRUE(scroll_button->isConnected());
  ASSERT_TRUE(scroll_button->HasActivationBehavior());

  Persistent<Event> kept_click;
  ScopedCallbackEventListener on_click(
      GetDocument(), event_type_names::kClick,
      base::BindLambdaForTesting([&](Event* event) {
        kept_click = event;
        scroller->SetInlineStyleProperty(CSSPropertyID::kDisplay,
                                         CSSValueID::kNone);
        UpdateAllLifecyclePhasesForTest();
      }));

  bool did_record = false;
  Persistent<EventTarget> seen_target;
  Persistent<EventTarget> seen_target_for_bindings;
  ScopedCallbackEventListener on_dom_activate(
      GetDocument(), event_type_names::kDOMActivate,
      base::BindLambdaForTesting([&](Event*) {
        ASSERT_TRUE(kept_click);
        did_record = true;
        seen_target = kept_click->target();
        seen_target_for_bindings = kept_click->targetForBindings();
      }));

  auto* click = MouseEvent::Create();
  click->initEvent(event_type_names::kClick, /*bubbles=*/true,
                   /*cancelable=*/true);
  click->SetComposed(true);
  scroll_button->dispatchEventForBindings(click, ASSERT_NO_EXCEPTION);

  EXPECT_FALSE(scroll_button->isConnected());
  ASSERT_TRUE(did_record);
  EXPECT_EQ(nullptr, seen_target);
  if (IsFeatureEnabled()) {
    EXPECT_EQ(scroller, seen_target_for_bindings);
  } else {
    EXPECT_EQ(nullptr, seen_target_for_bindings);
  }
  EXPECT_FALSE(click->IsInDispatchPostProcess());
  EXPECT_EQ(scroller, click->targetForBindings());
}

}  // namespace blink
