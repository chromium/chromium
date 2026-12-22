// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/page/focus_controller.h"

#include <initializer_list>
#include <memory>
#include <ranges>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/input/focus_type.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/frozen_array.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/dom/column_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/focus_params.h"
#include "third_party/blink/renderer/core/dom/focusable.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_group_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

class FocusControllerTest : public PageTestBase {
 public:
  Element* FindFocusableElementAfter(Element& element,
                                     mojom::blink::FocusType type) {
    if (type != mojom::blink::FocusType::kForward &&
        type != mojom::blink::FocusType::kBackward) {
      return nullptr;
    }
    element.GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kFocus);
    FocusController::OwnerMap owner_map;
    return GetFocusController().FindFocusableElementForImeAutofillAndTesting(
        type, element, owner_map);
  }

 private:
  void SetUp() override { PageTestBase::SetUp(gfx::Size()); }
};

TEST_F(FocusControllerTest, SetInitialFocus) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("<input><textarea>");
  auto* input = To<Element>(GetDocument().body()->firstChild());
  // Set sequential focus navigation point before the initial focus.
  input->Focus();
  input->blur();
  GetFocusController().SetInitialFocus(mojom::blink::FocusType::kForward);
  EXPECT_EQ(input, GetDocument().FocusedElement())
      << "We should ignore sequential focus navigation starting point in "
         "setInitialFocus().";
}

TEST_F(FocusControllerTest, DoNotCrash1) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id='host'></div>This test is for crbug.com/609012<p id='target' "
      "tabindex='0'></p>");
  // <div> with shadow root
  auto* host = To<Element>(GetDocument().body()->firstChild());
  host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  // "This test is for crbug.com/609012"
  Node* text = host->nextSibling();
  // <p>
  auto* target = To<Element>(text->nextSibling());

  // Set sequential focus navigation point at text node.
  GetDocument().SetSequentialFocusNavigationStartingPoint(text);

  GetFocusController().AdvanceFocus(mojom::blink::FocusType::kForward);
  EXPECT_EQ(target, GetDocument().FocusedElement())
      << "This should not hit assertion and finish properly.";
}

TEST_F(FocusControllerTest, DoNotCrash2) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<p id='target' tabindex='0'></p>This test is for crbug.com/609012<div "
      "id='host'></div>");
  // <p>
  auto* target = To<Element>(GetDocument().body()->firstChild());
  // "This test is for crbug.com/609012"
  Node* text = target->nextSibling();
  // <div> with shadow root
  auto* host = To<Element>(text->nextSibling());
  host->AttachShadowRootForTesting(ShadowRootMode::kOpen);

  // Set sequential focus navigation point at text node.
  GetDocument().SetSequentialFocusNavigationStartingPoint(text);

  GetFocusController().AdvanceFocus(mojom::blink::FocusType::kBackward);
  EXPECT_EQ(target, GetDocument().FocusedElement())
      << "This should not hit assertion and finish properly.";
}

TEST_F(FocusControllerTest, SetActiveOnInactiveDocument) {
  // Test for crbug.com/700334
  GetDocument().Shutdown();
  // Document::shutdown() detaches document from its frame, and thus
  // document().page() becomes nullptr.
  // Use DummyPageHolder's page to retrieve FocusController.
  GetPage().GetFocusController().SetActive(true);
}

// This test is for crbug.com/733218
TEST_F(FocusControllerTest, SVGFocusableElementInForm) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<form>"
      "<input id='first'>"
      "<svg width='100px' height='100px' tabindex='0'>"
      "<circle cx='50' cy='50' r='30' />"
      "</svg>"
      "<input id='last'>"
      "</form>");

  auto* form = To<Element>(GetDocument().body()->firstChild());
  auto* first = To<Element>(form->firstChild());
  auto* last = To<Element>(form->lastChild());

  Element* next = GetFocusController().NextFocusableElementForIme(
      first, mojom::blink::FocusType::kForward);
  EXPECT_EQ(next, last)
      << "SVG Element should be skipped even when focusable in form.";

  Element* prev = GetFocusController().NextFocusableElementForIme(
      next, mojom::blink::FocusType::kBackward);
  EXPECT_EQ(prev, first)
      << "SVG Element should be skipped even when focusable in form.";
}

TEST_F(FocusControllerTest, FindFocusableAfterElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id='first'><div id='second'></div><input id='third'><div "
      "id='fourth' tabindex='0'></div>");
  Element* first = GetElementById("first");
  Element* second = GetElementById("second");
  Element* third = GetElementById("third");
  Element* fourth = GetElementById("fourth");
  EXPECT_EQ(third, FindFocusableElementAfter(
                       *first, mojom::blink::FocusType::kForward));
  EXPECT_EQ(third, FindFocusableElementAfter(
                       *second, mojom::blink::FocusType::kForward));
  EXPECT_EQ(fourth, FindFocusableElementAfter(
                        *third, mojom::blink::FocusType::kForward));
  EXPECT_EQ(nullptr, FindFocusableElementAfter(
                         *fourth, mojom::blink::FocusType::kForward));

  EXPECT_EQ(nullptr, FindFocusableElementAfter(
                         *first, mojom::blink::FocusType::kBackward));
  EXPECT_EQ(first, FindFocusableElementAfter(
                       *second, mojom::blink::FocusType::kBackward));
  EXPECT_EQ(first, FindFocusableElementAfter(
                       *third, mojom::blink::FocusType::kBackward));
  EXPECT_EQ(third, FindFocusableElementAfter(
                       *fourth, mojom::blink::FocusType::kBackward));

  EXPECT_EQ(nullptr,
            FindFocusableElementAfter(*first, mojom::blink::FocusType::kNone));
}

TEST_F(FocusControllerTest, FocusablePopoverOwnedByInvokerIsReachableForward) {
  SetBodyInnerHTML(R"HTML(
    <button id="before" tabindex="0">before</button>
    <div id="popover" popover tabindex="0"></div>
    <button id="invoker" tabindex="0" popovertarget="popover">invoker</button>
    <button id="after" tabindex="0">after</button>
  )HTML");

  auto* popover = To<HTMLElement>(GetElementById("popover"));
  Element* invoker = GetElementById("invoker");
  Element* after = GetElementById("after");
  ASSERT_TRUE(popover);
  ASSERT_TRUE(invoker);
  ASSERT_TRUE(after);

  popover->ShowPopoverInternal(invoker, /*exception_state=*/nullptr);
  ASSERT_TRUE(popover->popoverOpen());

  EXPECT_EQ(popover, FindFocusableElementAfter(
                         *invoker, mojom::blink::FocusType::kForward));
  EXPECT_EQ(invoker, FindFocusableElementAfter(
                         *popover, mojom::blink::FocusType::kBackward));
  EXPECT_EQ(after, FindFocusableElementAfter(
                       *popover, mojom::blink::FocusType::kForward));
}

TEST_F(FocusControllerTest, PopoverInternalInvokerLoop) {
  SetBodyInnerHTML(R"HTML(
    <button id="before" tabindex="0">before</button>
    <div id="popover" popover>
      <button id="close" tabindex="-1" popovertarget="popover">close</button>
      <button id="inside" tabindex="0">inside</button>
    </div>
    <button id="after" tabindex="0">after</button>
  )HTML");

  auto* popover = To<HTMLElement>(GetElementById("popover"));
  Element* before = GetElementById("before");
  Element* close = GetElementById("close");
  Element* inside = GetElementById("inside");
  Element* after = GetElementById("after");
  ASSERT_TRUE(popover);
  ASSERT_TRUE(before);
  ASSERT_TRUE(close);
  ASSERT_TRUE(inside);
  ASSERT_TRUE(after);

  popover->ShowPopoverInternal(close, /*exception_state=*/nullptr);
  ASSERT_TRUE(popover->popoverOpen());

  EXPECT_EQ(inside, FindFocusableElementAfter(
                        *before, mojom::blink::FocusType::kForward));
  EXPECT_EQ(inside, FindFocusableElementAfter(
                        *close, mojom::blink::FocusType::kForward));
  EXPECT_EQ(after, FindFocusableElementAfter(
                       *inside, mojom::blink::FocusType::kForward));
  EXPECT_EQ(inside, FindFocusableElementAfter(
                        *after, mojom::blink::FocusType::kBackward));
  EXPECT_EQ(before, FindFocusableElementAfter(
                        *inside, mojom::blink::FocusType::kBackward));
}

TEST_F(FocusControllerTest, NextFocusableElementForIme) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<form>"
      "  <input type='text' id='username'>"
      "  <input type='password' id='password'>"
      "  <input type='submit' value='Login'>"
      "</form>");
  Element* username = GetElementById("username");
  Element* password = GetElementById("password");
  ASSERT_TRUE(username);
  ASSERT_TRUE(password);

  EXPECT_EQ(password, GetFocusController().NextFocusableElementForIme(
                          username, mojom::blink::FocusType::kForward));
  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         username, mojom::blink::FocusType::kBackward));

  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         password, mojom::blink::FocusType::kForward));
  EXPECT_EQ(username, GetFocusController().NextFocusableElementForIme(
                          password, mojom::blink::FocusType::kBackward));
}

TEST_F(FocusControllerTest, NextFocusableElementForIme_NoFormTag) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "  <input type='text' id='username'>"
      "  <input type='password' id='password'>"
      "  <input type='submit' value='Login'>");
  Element* username = GetElementById("username");
  Element* password = GetElementById("password");
  ASSERT_TRUE(username);
  ASSERT_TRUE(password);

  EXPECT_EQ(password, GetFocusController().NextFocusableElementForIme(
                          username, mojom::blink::FocusType::kForward));
  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         username, mojom::blink::FocusType::kBackward));

  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         password, mojom::blink::FocusType::kForward));
  EXPECT_EQ(username, GetFocusController().NextFocusableElementForIme(
                          password, mojom::blink::FocusType::kBackward));
}

// Ignore a checkbox to streamline form submission.
TEST_F(FocusControllerTest, NextFocusableElementForIme_Checkbox) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<form>"
      "  <input type='text' id='username'>"
      "  <input type='password' id='password'>"
      "  <input type='checkbox' id='remember-me'>"
      "  <input type='submit' value='Login'>"
      "</form>");
  Element* username = GetElementById("username");
  Element* password = GetElementById("password");
  ASSERT_TRUE(username);
  ASSERT_TRUE(password);

  EXPECT_EQ(password, GetFocusController().NextFocusableElementForIme(
                          username, mojom::blink::FocusType::kForward));
  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         username, mojom::blink::FocusType::kBackward));

  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         password, mojom::blink::FocusType::kForward));
  EXPECT_EQ(username, GetFocusController().NextFocusableElementForIme(
                          password, mojom::blink::FocusType::kBackward));
}

// A <select> element should block a form submission.
TEST_F(FocusControllerTest, NextFocusableElementForIme_Select) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<form>"
      "  <input type='text' id='username'>"
      "  <input type='password' id='password'>"
      "  <select id='login_type'>"
      "    <option value='regular'>Regular</option>"
      "    <option value='invisible'>Invisible</option>"
      "  </select>"
      "  <input type='submit' value='Login'>"
      "</form>");
  Element* username = GetElementById("username");
  Element* password = GetElementById("password");
  Element* login_type = GetElementById("login_type");
  ASSERT_TRUE(username);
  ASSERT_TRUE(password);
  ASSERT_TRUE(login_type);

  EXPECT_EQ(password, GetFocusController().NextFocusableElementForIme(
                          username, mojom::blink::FocusType::kForward));
  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         username, mojom::blink::FocusType::kBackward));

  EXPECT_EQ(login_type, GetFocusController().NextFocusableElementForIme(
                            password, mojom::blink::FocusType::kForward));
  EXPECT_EQ(username, GetFocusController().NextFocusableElementForIme(
                          password, mojom::blink::FocusType::kBackward));
}

// A submit button is used to detect the end of a user form within a combined
// form. Combined form is a <form> element that encloses several user form (e.g.
// signin and signup). See the HTML in the test for clarity.
TEST_F(FocusControllerTest, NextFocusableElementForIme_SubmitButton) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<form>"
      "  <div>Login</div>"
      "    <input type='email' id='login_username'>"
      "    <input type='password' id='login_password'>"
      "    <input type='submit' id='login_submit'>"
      "  <div>Create an account</div>"
      "    <input type='email' id='signup_username'>"
      "    <input type='text' id='signup_full_name'>"
      "    <input type='password' id='signup_password'>"
      "    <button type='submit' id='signup_submit'>"
      "  <div>Forgot password?</div>"
      "    <input type='email' id='recover_username'>"
      "    <span>Request a recovery link</span>"
      "</form>");
  // "login_submit" closes the signin form.
  Element* login_password = GetElementById("login_password");
  ASSERT_TRUE(login_password);
  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         login_password, mojom::blink::FocusType::kForward));
  Element* signup_username = GetElementById("signup_username");
  ASSERT_TRUE(signup_username);
  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         signup_username, mojom::blink::FocusType::kBackward));

  // "signup_password" closes the signup form.
  Element* signup_password = GetElementById("signup_password");
  ASSERT_TRUE(signup_password);
  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         signup_password, mojom::blink::FocusType::kForward));
  Element* recover_username = GetElementById("recover_username");
  ASSERT_TRUE(recover_username);
  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         recover_username, mojom::blink::FocusType::kBackward));

  // The end of the recovery form is detected just because it the end of <form>.
  EXPECT_EQ(nullptr, GetFocusController().NextFocusableElementForIme(
                         recover_username, mojom::blink::FocusType::kForward));
}

// Test for FocusController::FindScopeOwnerSlotOrReadingFlowContainer().
TEST_F(FocusControllerTest, FindScopeOwnerSlotOrReadingFlowContainer) {
  const char* main_html =
      "<div id='host'>"
      "<div id='inner1'></div>"
      "<div id='inner2'></div>"
      "</div>";

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      String::FromUtf8(main_html));
  auto* host = To<Element>(GetDocument().body()->firstChild());
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<slot></slot>");

  Element* inner1 = GetDocument().QuerySelector(AtomicString("#inner1"));
  Element* inner2 = GetDocument().QuerySelector(AtomicString("#inner2"));
  auto* slot =
      To<HTMLSlotElement>(shadow_root.QuerySelector(AtomicString("slot")));

  EXPECT_EQ(
      nullptr,
      FocusController::FindScopeOwnerSlotOrScrollMarkerOrReadingFlowContainer(
          *host));
  EXPECT_EQ(
      nullptr,
      FocusController::FindScopeOwnerSlotOrScrollMarkerOrReadingFlowContainer(
          *slot));
  EXPECT_EQ(
      slot,
      FocusController::FindScopeOwnerSlotOrScrollMarkerOrReadingFlowContainer(
          *inner1));
  EXPECT_EQ(
      slot,
      FocusController::FindScopeOwnerSlotOrScrollMarkerOrReadingFlowContainer(
          *inner2));
}

// crbug.com/1508258
TEST_F(FocusControllerTest, FocusHasChangedShouldInvalidateFocusStyle) {
  SetBodyInnerHTML(
      "<style>#host:focus { color:#A0A0A0; }</style>"
      "<div id=host></div>");
  auto& controller = GetFocusController();
  controller.SetFocused(false);

  auto* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<div tabindex=0></div>");
  To<Element>(shadow_root.firstChild())->Focus();

  controller.SetActive(true);
  controller.SetFocused(true);
  GetDocument().UpdateStyleAndLayoutTree();
  const auto* style = host->GetComputedStyle();
  EXPECT_EQ(Color(0xA0, 0xA0, 0xA0),
            style->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(FocusControllerTest, PageFocusPreservesWasLastFocusFromUserGesture) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("<input id=target>");
  Element* target = GetElementById("target");

  GetFocusController().SetActive(true);
  GetFocusController().SetFocused(true);

  // Script-initiated focus.
  target->Focus();
  ASSERT_EQ(target, GetDocument().FocusedElement());
  EXPECT_FALSE(target->WasLastFocusFromUserGesture());

  // Page-level blur and re-focus (e.g., switching to another tab and back)
  // should not change the per-element flag.
  GetFocusController().SetFocused(false);
  EXPECT_FALSE(target->WasLastFocusFromUserGesture());
  GetFocusController().SetFocused(true);
  ASSERT_EQ(target, GetDocument().FocusedElement());
  EXPECT_FALSE(target->WasLastFocusFromUserGesture());

  // User-initiated focus.
  target->blur();
  target->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                            mojom::blink::FocusType::kMouse, nullptr));
  ASSERT_EQ(target, GetDocument().FocusedElement());
  EXPECT_TRUE(target->WasLastFocusFromUserGesture());

  GetFocusController().SetFocused(false);
  EXPECT_TRUE(target->WasLastFocusFromUserGesture());
  GetFocusController().SetFocused(true);
  EXPECT_TRUE(target->WasLastFocusFromUserGesture());
}

TEST_F(FocusControllerTest, FocusCanBeEmulated) {
  SetBodyInnerHTML("<div id=host></div>");
  auto& controller = GetFocusController();
  controller.SetFocused(false);
  EXPECT_FALSE(controller.IsDocumentFocused(GetDocument()));

  controller.SetFocusEmulationEnabled(true);
  EXPECT_TRUE(controller.IsDocumentFocused(GetDocument()));
}

TEST_F(FocusControllerTest, FocusIsRestoredAfterEmulation) {
  SetBodyInnerHTML("<div id=host></div>");
  auto& controller = GetFocusController();
  controller.SetFocused(false);
  controller.SetFocusEmulationEnabled(true);
  EXPECT_TRUE(controller.IsDocumentFocused(GetDocument()));

  controller.SetFocusEmulationEnabled(false);
  EXPECT_FALSE(controller.IsDocumentFocused(GetDocument()));
}

TEST_F(FocusControllerTest, FocusIsRestoredAfterNavigation) {
  SetBodyInnerHTML("<div id=host></div>");
  auto& controller = GetFocusController();
  controller.SetFocused(false);
  controller.SetFocusEmulationEnabled(true);
  EXPECT_TRUE(controller.IsDocumentFocused(GetDocument()));
  // This is similar to what happens during a navigation.
  controller.SetFocusedFrame(nullptr);
  controller.UpdateFocusOnNavigationCommit(GetDocument().GetFrame(), false);
  // The navigation logic ends.
  EXPECT_TRUE(controller.IsDocumentFocused(GetDocument()));
}

namespace {

class OnDetachCallbackClient final : public EmptyLocalFrameClient {
 public:
  using Callback = void (*)(FocusController&);

  explicit OnDetachCallbackClient(Callback callback) : callback_(callback) {}

  void SetFocusController(FocusController* controller) {
    focus_controller_ = controller;
  }

  void WillBeDetached() override {
    if (focus_controller_ && callback_) {
      callback_(*focus_controller_);
    }
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(focus_controller_);
    EmptyLocalFrameClient::Trace(visitor);
  }

 private:
  Member<FocusController> focus_controller_;
  Callback callback_;
};

class FocusControllerDetachTest : public PageTestBase {
 protected:
  void SetUp() override {}
};

}  // namespace

TEST_F(FocusControllerDetachTest, DisableFocusEmulationDuringFrameDetach) {
  auto* client = MakeGarbageCollected<OnDetachCallbackClient>(
      [](FocusController& controller) {
        controller.SetFocusEmulationEnabled(false);
      });
  SetupPageWithClients(nullptr, client);
  auto& controller = GetFocusController();
  client->SetFocusController(&controller);

  SetBodyInnerHTML("<input id=target>");
  GetDocument().getElementById(AtomicString("target"))->Focus();
  controller.SetFocused(false);
  controller.SetFocusEmulationEnabled(true);
  EXPECT_TRUE(controller.IsDocumentFocused(GetDocument()));

  // Simulates InspectorEmulationAgent::disable() calling
  // SetFocusEmulationEnabled(false) from WebLocalFrameImpl::WillBeDetached()
  // during LocalFrame::DetachImpl(), after FrameSelection::ContextDestroyed().
  GetFrame().Detach(FrameDetachType::kSwapForRemote);
  EXPECT_FALSE(controller.IsFocused());
}

TEST_F(FocusControllerDetachTest, SetFocusedFalseDuringFrameDetach) {
  auto* client = MakeGarbageCollected<OnDetachCallbackClient>(
      [](FocusController& controller) { controller.SetFocused(false); });
  SetupPageWithClients(nullptr, client);
  auto& controller = GetFocusController();
  client->SetFocusController(&controller);

  SetBodyInnerHTML("<input id=target>");
  GetDocument().getElementById(AtomicString("target"))->Focus();
  controller.SetActive(true);
  controller.SetFocused(true);
  EXPECT_TRUE(controller.IsDocumentFocused(GetDocument()));

  GetFrame().Detach(FrameDetachType::kSwapForRemote);
  EXPECT_FALSE(controller.IsFocused());
}

class FocusControllerTestWithIframes : public RenderingTest {
 public:
  FocusControllerTestWithIframes()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}
};

// A captcha should block a form submission.
TEST_F(FocusControllerTestWithIframes, NextFocusableElementForIme_Captcha) {
  SetBodyInnerHTML(
      "<!DOCTYPE html>"
      "<form>"
      "  <input type='text' id='username'>"
      "  <input type='password' id='password'>"
      "  <iframe id='captcha' src='https://captcha.com'></iframe>"
      "  <button type='submit' value='Login'>"
      "</form>");
  SetChildFrameHTML(
      "<!DOCTYPE html>"
      "<div id='checkbox' tabindex='0'>");
  UpdateAllLifecyclePhasesForTest();

  Element* password = GetElementById("password");
  ASSERT_TRUE(password);

  LocalFrame* child_frame = To<LocalFrame>(GetFrame().Tree().FirstChild());
  ASSERT_TRUE(child_frame);
  Document* child_document = child_frame->GetDocument();
  ASSERT_TRUE(child_document);
  Element* checkbox = child_document->getElementById(AtomicString("checkbox"));
  ASSERT_TRUE(checkbox);

  // |NextFocusableElementForIme| finds another element that needs
  // user input - don't auto-submit after filling in the username and password
  // fields.
  EXPECT_EQ(checkbox, GetFocusController().NextFocusableElementForIme(
                          password, mojom::blink::FocusType::kForward));
}

TEST_F(FocusControllerTest, FullCarouselFocusOrderPreScrollMarkerGroupMode) {
  ScopedCSSScrollMarkerGroupModesForTest feature(false);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .scroller { overflow: hidden; width: 50px; height: 100px; }
      .before { scroll-marker-group: before; }
      .after { scroll-marker-group: after; }
      .scroller::scroll-marker-group { height: 100px; }
      .scroller::scroll-button(block-start) { content: "u"; }
      .scroller::scroll-button(inline-start) { content: "l"; }
      .scroller::scroll-button(inline-end) { content: "r"; }
      .scroller::scroll-button(block-end) { content: "d"; }
      .scroller::scroll-button(block-start):focus { outline: 1px solid blue; }
      .scroller::scroll-button(inline-start):focus { outline: 1px solid blue; }
      .scroller::scroll-button(inline-end):focus { outline: 1px solid blue; }
      .scroller::scroll-button(block-end):focus { outline: 1px solid blue; }
      .item { width: 100px; height: 100px; }
      .item::scroll-marker:focus { outline: 1px solid blue; opacity: 0.5; }
      .item::scroll-marker { content: "*" }
      .item::scroll-marker:target-current { color: red; }
    </style>
    <input id="pre-input">
    <div id="before-scroller" class="before scroller" tabindex="0">
      <div id="01" class="item" tabindex="0">1</div>
      <div id="02" class="item" tabindex="0">2</div>
      <div id="03" class="item">3</div>
    </div>

    <div id="after-scroller" class="after scroller" tabindex="0">
      <div id="11" class="item" tabindex="0">1</div>
      <div id="12" class="item">2</div>
      <div id="13" class="item" tabindex="0">3</div>
    </div>
    <input id="post-input">
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* pre_input = GetElementById("pre-input");
  Element* before_scroller = GetElementById("before-scroller");
  Element* after_scroller = GetElementById("after-scroller");
  Element* post_input = GetElementById("post-input");

  before_scroller->setScrollTop(10);
  before_scroller->setScrollLeft(10);
  after_scroller->setScrollTop(10);
  after_scroller->setScrollLeft(10);
  UpdateAllLifecyclePhasesForTest();

  Element* before_block_start_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockStart);
  Element* before_inline_start_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);
  Element* before_inline_end_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineEnd);
  Element* before_block_end_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);

  Element* before_first_child = before_scroller->firstElementChild();
  Element* before_second_child = before_first_child->nextElementSibling();

  auto* before_scroll_marker_group = To<ScrollMarkerGroupPseudoElement>(
      before_scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
  Element* before_first_scroll_marker =
      before_first_child->GetPseudoElement(kPseudoIdScrollMarker);
  Element* before_second_scroll_marker =
      before_second_child->GetPseudoElement(kPseudoIdScrollMarker);

  Element* after_block_start_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockStart);
  Element* after_inline_start_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);
  Element* after_inline_end_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineEnd);
  Element* after_block_end_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);

  Element* after_first_child = after_scroller->firstElementChild();
  Element* after_second_child =
      after_scroller->firstElementChild()->nextElementSibling();
  Element* after_last_child = after_scroller->lastElementChild();

  auto* after_scroll_marker_group = To<ScrollMarkerGroupPseudoElement>(
      after_scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupAfter));
  Element* after_first_scroll_marker =
      after_first_child->GetPseudoElement(kPseudoIdScrollMarker);
  Element* after_second_scroll_marker =
      after_second_child->GetPseudoElement(kPseudoIdScrollMarker);

  std::array<Element*, 18> order = {pre_input,
                                    before_first_scroll_marker,
                                    before_block_start_button,
                                    before_inline_start_button,
                                    before_inline_end_button,
                                    before_block_end_button,
                                    before_scroller,
                                    before_first_child,
                                    before_second_child,
                                    after_first_scroll_marker,
                                    after_block_start_button,
                                    after_inline_start_button,
                                    after_inline_end_button,
                                    after_block_end_button,
                                    after_scroller,
                                    after_first_child,
                                    after_last_child,
                                    post_input};

  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(next, FindFocusableElementAfter(
                        *curr, mojom::blink::FocusType::kForward));
  }
  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(curr, FindFocusableElementAfter(
                        *next, mojom::blink::FocusType::kBackward));
  }

  before_second_scroll_marker->Focus();
  GetFocusController().SetActive(true);
  GetFocusController().SetFocused(true);
  before_scroll_marker_group->ActivateScrollMarker(
      To<ScrollMarkerPseudoElement>(before_second_scroll_marker));
  const auto* style = before_second_scroll_marker->GetComputedStyle();
  EXPECT_TRUE(before_second_scroll_marker->IsFocused());
  EXPECT_EQ(0.5, style->Opacity());
  EXPECT_EQ(before_block_start_button,
            FindFocusableElementAfter(*before_second_scroll_marker,
                                      mojom::blink::FocusType::kForward));
  // https://drafts.csswg.org/css-overflow-5/#scroll-target-focus
  // When a scroll marker is activated, the next tabindex-ordered focus
  // navigation will focus the scroll target if it is focusable, otherwise, it
  // will find the next focusable element from the scroll target as though it
  // were focused.
  EXPECT_EQ(GetDocument().SequentialFocusNavigationStartingPoint(
                mojom::blink::FocusType::kForward),
            before_second_child);
  GetFocusController().AdvanceFocus(mojom::blink::FocusType::kForward,
                                    /*source_capabilities=*/nullptr);
  EXPECT_TRUE(before_second_child->IsFocused());

  after_scroll_marker_group->ActivateScrollMarker(
      To<ScrollMarkerPseudoElement>(after_second_scroll_marker));
  // Should go to the last child of after scroller, as it is the first focusable
  // after second child of after scroller.
  EXPECT_EQ(GetDocument().SequentialFocusNavigationStartingPoint(
                mojom::blink::FocusType::kForward),
            after_second_child);
  GetFocusController().AdvanceFocus(mojom::blink::FocusType::kForward,
                                    /*source_capabilities=*/nullptr);
  EXPECT_TRUE(after_last_child->IsFocused());
}

TEST_F(FocusControllerTest,
       CarouselWithOnlyButtonsFocusOrderPreScrollMarkerGroupMode) {
  ScopedCSSScrollMarkerGroupModesForTest feature(false);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .scroller { overflow: hidden; width: 50px; height: 100px; }
      .scroller::scroll-button(block-start) { content: "u"; }
      .scroller::scroll-button(inline-start) { content: "l"; }
      .scroller::scroll-button(inline-end) { content: "r"; }
      .scroller::scroll-button(block-end) { content: "d"; }
      .scroller::scroll-button(block-start):focus { outline: 1px solid blue; opacity: 0.5; }
      .scroller::scroll-button(inline-start):focus { outline: 1px solid blue; }
      .scroller::scroll-button(inline-end):focus { outline: 1px solid blue; }
      .scroller::scroll-button(block-end):focus { outline: 1px solid blue; }
      .item { width: 100px; height: 100px; }
    </style>
    <input id="pre-input">
    <div id="before-scroller" class="before scroller" tabindex="0">
      <div id="01" class="item" tabindex="0">1</div>
      <div id="02" class="item" tabindex="0">2</div>
      <div id="03" class="item">3</div>
    </div>

    <div id="after-scroller" class="after scroller" tabindex="0">
      <div id="11" class="item" tabindex="0">1</div>
      <div id="12" class="item">2</div>
      <div id="13" class="item" tabindex="0">3</div>
    </div>
    <input id="post-input">
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* pre_input = GetElementById("pre-input");
  Element* before_scroller = GetElementById("before-scroller");
  Element* after_scroller = GetElementById("after-scroller");
  Element* post_input = GetElementById("post-input");

  before_scroller->setScrollTop(10);
  before_scroller->setScrollLeft(10);
  after_scroller->setScrollTop(10);
  after_scroller->setScrollLeft(10);
  UpdateAllLifecyclePhasesForTest();

  Element* before_block_start_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockStart);
  Element* before_inline_start_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);
  Element* before_inline_end_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineEnd);
  Element* before_block_end_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);

  Element* before_first_child = before_scroller->firstElementChild();
  Element* before_second_child =
      before_scroller->firstElementChild()->nextElementSibling();

  Element* after_block_start_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockStart);
  Element* after_inline_start_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);
  Element* after_inline_end_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineEnd);
  Element* after_block_end_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);

  Element* after_first_child = after_scroller->firstElementChild();
  Element* after_last_child = after_scroller->lastElementChild();

  std::array<Element*, 16> order = {pre_input,
                                    before_block_start_button,
                                    before_inline_start_button,
                                    before_inline_end_button,
                                    before_block_end_button,
                                    before_scroller,
                                    before_first_child,
                                    before_second_child,
                                    after_block_start_button,
                                    after_inline_start_button,
                                    after_inline_end_button,
                                    after_block_end_button,
                                    after_scroller,
                                    after_first_child,
                                    after_last_child,
                                    post_input};

  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(next, FindFocusableElementAfter(
                        *curr, mojom::blink::FocusType::kForward));
  }
  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(curr, FindFocusableElementAfter(
                        *next, mojom::blink::FocusType::kBackward));
  }

  before_block_start_button->Focus();
  GetFocusController().SetActive(true);
  GetFocusController().SetFocused(true);
  const auto* style = before_block_start_button->GetComputedStyle();
  EXPECT_TRUE(before_block_start_button->IsFocused());
  EXPECT_EQ(0.5, style->Opacity());
}

TEST_F(FocusControllerTest,
       CarouselWithOnlyScrollMarkersFocusOrderPreScrollMarkerGroupMode) {
  ScopedCSSScrollMarkerGroupModesForTest feature(false);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .scroller { overflow: hidden; width: 100px; height: 100px; }
      .before { scroll-marker-group: before; }
      .after { scroll-marker-group: after; }
      .scroller::scroll-marker-group { height: 100px; }
      .item { width: 100px; height: 100px; }
      .item::scroll-marker:focus { outline: 1px solid blue; opacity: 0.5; }
      .item::scroll-marker { content: "*" }
      .item::scroll-marker:target-current { color: red; }
    </style>
    <input id="pre-input">
    <div id="before-scroller" class="before scroller" tabindex="0">
      <div id="01" class="item" tabindex="0">1</div>
      <div id="02" class="item" tabindex="0">2</div>
      <div id="03" class="item">3</div>
    </div>

    <div id="after-scroller" class="after scroller" tabindex="0">
      <div id="11" class="item" tabindex="0">1</div>
      <div id="12" class="item">2</div>
      <div id="13" class="item" tabindex="0">3</div>
    </div>
    <input id="post-input">
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* pre_input = GetElementById("pre-input");
  Element* before_scroller = GetElementById("before-scroller");
  Element* after_scroller = GetElementById("after-scroller");
  Element* post_input = GetElementById("post-input");

  Element* before_first_child = before_scroller->firstElementChild();
  Element* before_second_child =
      before_scroller->firstElementChild()->nextElementSibling();

  Element* before_first_scroll_marker =
      before_first_child->GetPseudoElement(kPseudoIdScrollMarker);

  Element* after_first_child = after_scroller->firstElementChild();
  Element* after_last_child = after_scroller->lastElementChild();

  Element* after_first_scroll_marker =
      after_first_child->GetPseudoElement(kPseudoIdScrollMarker);

  std::array<Element*, 10> order = {
      pre_input,          before_first_scroll_marker, before_scroller,
      before_first_child, before_second_child,        after_first_scroll_marker,
      after_scroller,     after_first_child,          after_last_child,
      post_input};

  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(next, FindFocusableElementAfter(
                        *curr, mojom::blink::FocusType::kForward));
  }
  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(curr, FindFocusableElementAfter(
                        *next, mojom::blink::FocusType::kBackward));
  }
}

TEST_F(
    FocusControllerTest,
    CarouselWithOnlyScrollMarkersAndChildrenFocusOrderPreScrollMarkerGroupMode) {
  ScopedCSSScrollMarkerGroupModesForTest feature(false);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .scroller { overflow: hidden; width: 100px; height: 100px; }
      .before { scroll-marker-group: before; }
      .after { scroll-marker-group: after; }
      .scroller::scroll-marker-group { height: 100px; }
      .item { width: 100px; height: 100px; }
    </style>
    <input id="pre-input">
    <div id="before-scroller" class="before scroller" tabindex="0">
      <div id="01" class="item" tabindex="0">1</div>
      <div id="02" class="item" tabindex="0">2</div>
      <div id="03" class="item">3</div>
    </div>

    <div id="after-scroller" class="after scroller" tabindex="0">
      <div id="11" class="item" tabindex="0">1</div>
      <div id="12" class="item">2</div>
      <div id="13" class="item" tabindex="0">3</div>
    </div>
    <input id="post-input">
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* pre_input = GetElementById("pre-input");
  Element* before_scroller = GetElementById("before-scroller");
  Element* after_scroller = GetElementById("after-scroller");
  Element* post_input = GetElementById("post-input");

  Element* before_first_child = before_scroller->firstElementChild();
  Element* before_second_child =
      before_scroller->firstElementChild()->nextElementSibling();


  Element* after_first_child = after_scroller->firstElementChild();
  Element* after_last_child = after_scroller->lastElementChild();

  std::array<Element*, 8> order = {pre_input,          before_scroller,
                                   before_first_child, before_second_child,
                                   after_scroller,     after_first_child,
                                   after_last_child,   post_input};

  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(next, FindFocusableElementAfter(
                        *curr, mojom::blink::FocusType::kForward));
  }
  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(curr, FindFocusableElementAfter(
                        *next, mojom::blink::FocusType::kBackward));
  }
}

TEST_F(FocusControllerTest,
       CarouselWithOnlyScrollMarkerGroupFocusOrderPreScrollMarkerGroupMode) {
  ScopedCSSScrollMarkerGroupModesForTest feature(false);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .scroller { overflow: hidden; width: 100px; height: 100px; }
      .before { scroll-marker-group: before; }
      .after { scroll-marker-group: after; }
      .scroller::scroll-marker-group { height: 100px; }
    </style>
    <input id="pre-input">
    <div id="before-scroller" class="before scroller" tabindex="0"></div>

    <div id="after-scroller" class="after scroller" tabindex="0"></div>
    <input id="post-input">
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* pre_input = GetElementById("pre-input");
  Element* before_scroller = GetElementById("before-scroller");
  Element* after_scroller = GetElementById("after-scroller");
  Element* post_input = GetElementById("post-input");

  std::array<Element*, 4> order = {pre_input, before_scroller, after_scroller,
                                   post_input};

  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(next, FindFocusableElementAfter(
                        *curr, mojom::blink::FocusType::kForward));
  }
  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(curr, FindFocusableElementAfter(
                        *next, mojom::blink::FocusType::kBackward));
  }
}

TEST_F(FocusControllerTest,
       FullCarouselWithExtraPseudoElementsFocusOrderPreScrollMarkerGroupMode) {
  ScopedCSSScrollMarkerGroupModesForTest feature(false);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .scroller { overflow: hidden; width: 50px; height: 100px; }
      .before { scroll-marker-group: before; }
      .after { scroll-marker-group: after; }
      .scroller::after { content: "after"; }
      .scroller::before { content: "before"; }
      .scroller::scroll-marker-group { height: 100px; }
      .scroller::scroll-button(block-start) { content: "u"; }
      .scroller::scroll-button(inline-start) { content: "l"; }
      .scroller::scroll-button(inline-end) { content: "r"; }
      .scroller::scroll-button(block-end) { content: "d"; }
      .scroller::scroll-button(block-start):focus { outline: 1px solid blue; }
      .scroller::scroll-button(inline-start):focus { outline: 1px solid blue; }
      .scroller::scroll-button(inline-end):focus { outline: 1px solid blue; }
      .scroller::scroll-button(block-end):focus { outline: 1px solid blue; }
      .item { width: 100px; height: 100px; }
      .item::scroll-marker:focus { outline: 1px solid blue; opacity: 0.5; }
      .item::scroll-marker { content: "*" }
      .item::scroll-marker:target-current { color: red; }
    </style>
    <input id="pre-input">
    <div id="before-scroller" class="before scroller" tabindex="0">
      <div id="01" class="item" tabindex="0">1</div>
      <div id="02" class="item" tabindex="0">2</div>
      <div id="03" class="item">3</div>
    </div>

    <div id="after-scroller" class="after scroller" tabindex="0">
      <div id="11" class="item" tabindex="0">1</div>
      <div id="12" class="item">2</div>
      <div id="13" class="item" tabindex="0">3</div>
    </div>
    <input id="post-input">
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* pre_input = GetElementById("pre-input");
  Element* before_scroller = GetElementById("before-scroller");
  Element* after_scroller = GetElementById("after-scroller");
  Element* post_input = GetElementById("post-input");

  before_scroller->setScrollTop(10);
  before_scroller->setScrollLeft(10);
  after_scroller->setScrollTop(10);
  after_scroller->setScrollLeft(10);
  UpdateAllLifecyclePhasesForTest();

  Element* before_block_start_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockStart);
  Element* before_inline_start_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);
  Element* before_inline_end_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineEnd);
  Element* before_block_end_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);

  Element* before_first_child = before_scroller->firstElementChild();
  Element* before_second_child =
      before_scroller->firstElementChild()->nextElementSibling();

  Element* before_first_scroll_marker =
      before_first_child->GetPseudoElement(kPseudoIdScrollMarker);

  Element* after_block_start_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockStart);
  Element* after_inline_start_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);
  Element* after_inline_end_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineEnd);
  Element* after_block_end_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);

  Element* after_first_child = after_scroller->firstElementChild();
  Element* after_last_child = after_scroller->lastElementChild();

  Element* after_first_scroll_marker =
      after_first_child->GetPseudoElement(kPseudoIdScrollMarker);

  std::array<Element*, 18> order = {pre_input,
                                    before_first_scroll_marker,
                                    before_block_start_button,
                                    before_inline_start_button,
                                    before_inline_end_button,
                                    before_block_end_button,
                                    before_scroller,
                                    before_first_child,
                                    before_second_child,
                                    after_first_scroll_marker,
                                    after_block_start_button,
                                    after_inline_start_button,
                                    after_inline_end_button,
                                    after_block_end_button,
                                    after_scroller,
                                    after_first_child,
                                    after_last_child,
                                    post_input};

  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(next, FindFocusableElementAfter(
                        *curr, mojom::blink::FocusType::kForward));
  }
  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(curr, FindFocusableElementAfter(
                        *next, mojom::blink::FocusType::kBackward));
  }
}

TEST_F(FocusControllerTest, FullCarouselFocusOrderInLinksMode) {
  ScopedCSSScrollMarkerGroupModesForTest feature(true);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .scroller { overflow: hidden; width: 50px; height: 100px; }
      .before { scroll-marker-group: before links; }
      .after { scroll-marker-group: after links; }
      .scroller::scroll-marker-group { height: 100px; }
      .scroller::scroll-button(block-start) { content: "u"; }
      .scroller::scroll-button(inline-start) { content: "l"; }
      .scroller::scroll-button(inline-end) { content: "r"; }
      .scroller::scroll-button(block-end) { content: "d"; }
      .item { width: 100px; height: 100px; }
      .item::scroll-marker { content: "*" }
    </style>
    <input id="pre-input">
    <div id="before-scroller" class="before scroller" tabindex="0">
      <div id="01" class="item" tabindex="0">1</div>
      <div id="02" class="item" tabindex="0">2</div>
      <div id="03" class="item">3</div>
    </div>

    <div id="after-scroller" class="after scroller" tabindex="0">
      <div id="11" class="item" tabindex="0">1</div>
      <div id="12" class="item">2</div>
      <div id="13" class="item" tabindex="0">3</div>
    </div>
    <input id="post-input">
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* pre_input = GetElementById("pre-input");
  Element* before_scroller = GetElementById("before-scroller");
  Element* after_scroller = GetElementById("after-scroller");
  Element* post_input = GetElementById("post-input");

  before_scroller->setScrollTop(10);
  before_scroller->setScrollLeft(10);
  after_scroller->setScrollTop(10);
  after_scroller->setScrollLeft(10);
  UpdateAllLifecyclePhasesForTest();

  Element* before_block_start_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockStart);
  Element* before_inline_start_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);
  Element* before_inline_end_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineEnd);
  Element* before_block_end_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);

  Element* before_first_child = before_scroller->firstElementChild();
  Element* before_second_child = before_first_child->nextElementSibling();
  Element* before_third_child = before_second_child->nextElementSibling();

  auto* before_scroll_marker_group = To<ScrollMarkerGroupPseudoElement>(
      before_scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
  Element* before_first_scroll_marker =
      before_first_child->GetPseudoElement(kPseudoIdScrollMarker);
  Element* before_second_scroll_marker =
      before_second_child->GetPseudoElement(kPseudoIdScrollMarker);
  Element* before_third_scroll_marker =
      before_third_child->GetPseudoElement(kPseudoIdScrollMarker);

  Element* after_block_start_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockStart);
  Element* after_inline_start_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);
  Element* after_inline_end_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineEnd);
  Element* after_block_end_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);

  Element* after_first_child = after_scroller->firstElementChild();
  Element* after_second_child =
      after_scroller->firstElementChild()->nextElementSibling();
  Element* after_third_child = after_scroller->lastElementChild();

  Element* after_first_scroll_marker =
      after_first_child->GetPseudoElement(kPseudoIdScrollMarker);
  Element* after_second_scroll_marker =
      after_second_child->GetPseudoElement(kPseudoIdScrollMarker);
  Element* after_third_scroll_marker =
      after_third_child->GetPseudoElement(kPseudoIdScrollMarker);

  std::array<Element*, 22> order = {pre_input,
                                    before_first_scroll_marker,
                                    before_second_scroll_marker,
                                    before_third_scroll_marker,
                                    before_block_start_button,
                                    before_inline_start_button,
                                    before_inline_end_button,
                                    before_block_end_button,
                                    before_scroller,
                                    before_first_child,
                                    before_second_child,
                                    after_first_scroll_marker,
                                    after_second_scroll_marker,
                                    after_third_scroll_marker,
                                    after_block_start_button,
                                    after_inline_start_button,
                                    after_inline_end_button,
                                    after_block_end_button,
                                    after_scroller,
                                    after_first_child,
                                    after_third_child,
                                    post_input};

  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(next, FindFocusableElementAfter(
                        *curr, mojom::blink::FocusType::kForward));
  }
  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(curr, FindFocusableElementAfter(
                        *next, mojom::blink::FocusType::kBackward));
  }

  GetFocusController().SetActive(true);
  GetFocusController().SetFocused(true);
  before_scroll_marker_group->ActivateScrollMarker(
      To<ScrollMarkerPseudoElement>(before_second_scroll_marker));
  // When in `links` mode, we should loose focus from ::scroll-marker.
  EXPECT_FALSE(before_second_scroll_marker->IsFocused());
  // When ::scroll-marker in `links` mode is activated, the next
  // tabindex-ordered focus navigation will focus the scroll target if it is
  // focusable, otherwise, it will find the next focusable element from the
  // scroll target as though it were focused, which is the first ::scroll-marker
  // of the second scroller.
  EXPECT_EQ(GetDocument().SequentialFocusNavigationStartingPoint(
                mojom::blink::FocusType::kForward),
            before_second_child);
  GetFocusController().AdvanceFocus(mojom::blink::FocusType::kForward,
                                    /*source_capabilities=*/nullptr);
  EXPECT_TRUE(after_first_scroll_marker->IsFocused());
}

TEST_F(FocusControllerTest, FullCarouselFocusOrderInTabsMode) {
  ScopedCSSScrollMarkerGroupModesForTest feature(true);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .scroller { overflow: hidden; width: 50px; height: 100px; }
      .before { scroll-marker-group: before tabs; }
      .after { scroll-marker-group: after tabs; }
      .scroller::scroll-marker-group { height: 100px; }
      .scroller::scroll-button(block-start) { content: "u"; }
      .scroller::scroll-button(inline-start) { content: "l"; }
      .scroller::scroll-button(inline-end) { content: "r"; }
      .scroller::scroll-button(block-end) { content: "d"; }
      .item { width: 100px; height: 100px; }
      .item::scroll-marker:focus { outline: 1px solid blue; opacity: 0.5; }
      .item::scroll-marker { content: "*" }
      .item::scroll-marker:target-current { color: red; }
    </style>
    <input id="pre-input">
    <div id="before-scroller" class="before scroller" tabindex="0">
      <div id="01" class="item" tabindex="0">1</div>
      <div id="02" class="item" tabindex="0">2</div>
      <div id="03" class="item">3</div>
    </div>

    <div id="after-scroller" class="after scroller" tabindex="0">
      <div id="11" class="item">1</div>
      <div id="12" class="item">2</div>
      <div id="13" class="item" tabindex="0">3</div>
    </div>
    <input id="post-input">
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* pre_input = GetElementById("pre-input");
  Element* before_scroller = GetElementById("before-scroller");
  Element* after_scroller = GetElementById("after-scroller");
  Element* post_input = GetElementById("post-input");

  before_scroller->setScrollTop(10);
  before_scroller->setScrollLeft(10);
  after_scroller->setScrollTop(10);
  after_scroller->setScrollLeft(10);
  UpdateAllLifecyclePhasesForTest();

  Element* before_block_start_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockStart);
  Element* before_inline_start_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);
  Element* before_inline_end_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineEnd);
  Element* before_block_end_button =
      before_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);

  Element* before_first_child = before_scroller->firstElementChild();
  Element* before_second_child = before_first_child->nextElementSibling();

  auto* before_scroll_marker_group = To<ScrollMarkerGroupPseudoElement>(
      before_scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
  Element* before_first_scroll_marker =
      before_first_child->GetPseudoElement(kPseudoIdScrollMarker);
  Element* before_second_scroll_marker =
      before_second_child->GetPseudoElement(kPseudoIdScrollMarker);

  Element* after_block_start_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockStart);
  Element* after_inline_start_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);
  Element* after_inline_end_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonInlineEnd);
  Element* after_block_end_button =
      after_scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);

  Element* after_first_child = after_scroller->firstElementChild();

  Element* after_first_scroll_marker =
      after_first_child->GetPseudoElement(kPseudoIdScrollMarker);

  std::array<Element*, 15> order = {pre_input,
                                    before_first_scroll_marker,
                                    before_first_child,
                                    before_block_start_button,
                                    before_inline_start_button,
                                    before_inline_end_button,
                                    before_block_end_button,
                                    before_scroller,
                                    after_first_scroll_marker,
                                    after_block_start_button,
                                    after_inline_start_button,
                                    after_inline_end_button,
                                    after_block_end_button,
                                    after_scroller,
                                    post_input};

  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(next, FindFocusableElementAfter(
                        *curr, mojom::blink::FocusType::kForward));
  }
  for (auto [curr, next] : std::views::pairwise(order)) {
    EXPECT_EQ(curr, FindFocusableElementAfter(
                        *next, mojom::blink::FocusType::kBackward));
  }

  GetFocusController().SetActive(true);
  GetFocusController().SetFocused(true);
  // When in `tabs` mode, we should keep the focus on ::scroll-marker.
  before_scroll_marker_group->ActivateScrollMarker(
      To<ScrollMarkerPseudoElement>(before_second_scroll_marker));
  const auto* style = before_second_scroll_marker->GetComputedStyle();
  EXPECT_TRUE(before_second_scroll_marker->IsFocused());
  EXPECT_EQ(0.5, style->Opacity());
  // And the next in focus order we go to the ultimate originating element of
  // selected scroll marker.
  EXPECT_EQ(before_second_child,
            FindFocusableElementAfter(*before_second_scroll_marker,
                                      mojom::blink::FocusType::kForward));
}

TEST_F(FocusControllerTest, InsideInactiveColumnTab) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #scroller {
        scroll-marker-group: after tabs;
        overflow-x: auto;
        columns: 1;
        height: 100px;
        scroll-snap-type: x mandatory;
      }

      #scroller::column {
        scroll-snap-align: center;
      }

      #scroller::column::scroll-marker {
        content: "*";
      }

      .spacer {
        height: 100px;
      }
    </style>
    <div id="scroller">
      <a id="target" href="#">target</a>
      <div class="spacer"></div>
      <a id="after" href="#">after</a>
      <div class="spacer"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  Element* scroller = GetElementById("scroller");
  auto* scroll_marker_group = To<ScrollMarkerGroupPseudoElement>(
      scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupAfter));
  const ColumnPseudoElement* first_column =
      scroller->GetColumnPseudoElements()->front();
  Element* first_scroller_marker =
      first_column->GetPseudoElement(kPseudoIdScrollMarker);

  GetFocusController().SetActive(true);
  GetFocusController().SetFocused(true);
  scroll_marker_group->ActivateScrollMarker(
      To<ScrollMarkerPseudoElement>(first_scroller_marker));

  Element* next =
      FindFocusableElementAfter(*target, mojom::blink::FocusType::kForward);
  EXPECT_EQ(next, nullptr);
}

// A helper event listener that removes the scroller from the DOM
// when a focus event occurs during scroll marker activation.
// This is used to test that the focus and activation logic handles
// the destruction of the scroller (and its associated pseudo-elements)
// gracefully and doesn't crash.
class ActivateScrollMarkerDisposeListener final : public NativeEventListener {
 public:
  explicit ActivateScrollMarkerDisposeListener(Element* scroller)
      : scroller_(scroller) {}
  void Invoke(ExecutionContext*, Event* event) override {
    if (scroller_ && scroller_->isConnected()) {
      scroller_->remove();
    }
  }
  void Trace(Visitor* visitor) const override {
    visitor->Trace(scroller_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<Element> scroller_;
};

TEST_F(FocusControllerTest, ActivateScrollMarkerDisposePseudoElement) {
  SetBodyContent(R"HTML(
    <style>
      #scroller {
        scroll-marker-group: after tabs;
        overflow-x: auto;
        columns: 1;
        height: 100px;
        scroll-snap-type: x mandatory;
      }
      #scroller::column {
        scroll-snap-align: center;
      }
      #scroller::column::scroll-marker {
        content: "*";
      }
    </style>
    <div id="scroller">
      <div id="item">Item</div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* scroller = GetElementById("scroller");
  auto* scroll_marker_group = To<ScrollMarkerGroupPseudoElement>(
      scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupAfter));
  const ColumnPseudoElement* first_column =
      scroller->GetColumnPseudoElements()->front();
  Element* first_scroller_marker =
      first_column->GetPseudoElement(kPseudoIdScrollMarker);

  GetFocusController().SetActive(true);
  GetFocusController().SetFocused(true);

  GetDocument().addEventListener(
      event_type_names::kFocusin,
      MakeGarbageCollected<ActivateScrollMarkerDisposeListener>(scroller),
      /*use_capture=*/true);

  // This should not crash, but safely return early due to our isConnected()
  // check.
  scroll_marker_group->ActivateScrollMarker(
      To<ScrollMarkerPseudoElement>(first_scroller_marker));

  EXPECT_FALSE(scroller->isConnected());
}

class FocusControllerSimTest : public SimTest {};

TEST_F(FocusControllerSimTest,
       FindAdjacentFocusableStaysWithinCrossOriginSubframe) {
  ScopedSequentialFocusPrimitivesForTest feature(true);

  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest sub_resource("https://sub.example.com/child.html", "text/html");

  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <button id="parent-before">Before</button>
    <iframe id="child-frame" src="https://sub.example.com/child.html"
            tabindex="0"></iframe>
    <button id="parent-after">After</button>
  )HTML");
  sub_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <div id="leading-box"></div>
    <button id="child-first">First</button>
    <div id="shadow-host"></div>
    <input id="child-date" type="datetime-local">
    <button id="child-last">Last</button>
    <div id="trailing-box"></div>
  )HTML");
  test::RunPendingTasks();

  Element* parent_before =
      GetDocument().getElementById(AtomicString("parent-before"));
  auto* iframe = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("child-frame")));
  Element* parent_after =
      GetDocument().getElementById(AtomicString("parent-after"));
  ASSERT_TRUE(parent_before);
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(parent_after);

  auto* child_frame = DynamicTo<LocalFrame>(iframe->ContentFrame());
  ASSERT_TRUE(child_frame);
  ASSERT_EQ(iframe, child_frame->DeprecatedLocalOwner());
  Document* child_doc = child_frame->GetDocument();
  ASSERT_TRUE(child_doc);
  ASSERT_FALSE(
      GetDocument().GetExecutionContext()->GetSecurityOrigin()->CanAccess(
          child_doc->GetExecutionContext()->GetSecurityOrigin()));
  ASSERT_FALSE(child_doc->GetExecutionContext()->GetSecurityOrigin()->CanAccess(
      GetDocument().GetExecutionContext()->GetSecurityOrigin()));

  Element* leading_box = child_doc->getElementById(AtomicString("leading-box"));
  Element* child_first = child_doc->getElementById(AtomicString("child-first"));
  Element* shadow_host = child_doc->getElementById(AtomicString("shadow-host"));
  Element* child_date = child_doc->getElementById(AtomicString("child-date"));
  Element* child_last = child_doc->getElementById(AtomicString("child-last"));
  Element* trailing_box =
      child_doc->getElementById(AtomicString("trailing-box"));
  ASSERT_TRUE(leading_box);
  ASSERT_TRUE(child_first);
  ASSERT_TRUE(shadow_host);
  ASSERT_TRUE(child_date);
  ASSERT_TRUE(child_last);
  ASSERT_TRUE(trailing_box);

  ShadowRoot& shadow_root =
      shadow_host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<button id='shadow-btn'>Shadow</button>"
      "<span id='shadow-tail' tabindex='-1'>Tail</span>");
  Element* shadow_btn = shadow_root.getElementById(AtomicString("shadow-btn"));
  Element* shadow_tail =
      shadow_root.getElementById(AtomicString("shadow-tail"));
  ASSERT_TRUE(shadow_btn);
  ASSERT_TRUE(shadow_tail);

  FocusController& focus_controller =
      GetDocument().GetPage()->GetFocusController();

  // Intra-subframe sequential focus queries across light DOM, shadow trees, and
  // UA shadow controls remain intact.
  Focusable* from_doc = child_doc->documentElement()->nextFocusable();
  ASSERT_TRUE(from_doc);
  EXPECT_EQ(child_first, from_doc->target());

  Focusable* from_leading = leading_box->nextFocusable();
  ASSERT_TRUE(from_leading);
  EXPECT_EQ(child_first, from_leading->target());

  Focusable* from_first = child_first->nextFocusable();
  ASSERT_TRUE(from_first);
  EXPECT_EQ(nullptr, from_first->target());
  ASSERT_EQ(1u, from_first->shadowHostChain().size());
  EXPECT_EQ(shadow_host, from_first->shadowHostChain()[0].Get());

  Focusable* from_shadow_btn = shadow_btn->nextFocusable();
  ASSERT_TRUE(from_shadow_btn);
  EXPECT_EQ(child_date, from_shadow_btn->target());

  Focusable* from_shadow_tail = shadow_tail->nextFocusable();
  ASSERT_TRUE(from_shadow_tail);
  EXPECT_EQ(child_date, from_shadow_tail->target());

  Focusable* from_date = child_date->nextFocusable();
  ASSERT_TRUE(from_date);
  EXPECT_EQ(child_last, from_date->target());

  Focusable* from_trailing = trailing_box->previousFocusable();
  ASSERT_TRUE(from_trailing);
  EXPECT_EQ(child_last, from_trailing->target());

  Focusable* from_last_backward = child_last->previousFocusable();
  ASSERT_TRUE(from_last_backward);
  EXPECT_EQ(child_date, from_last_backward->target());

  Focusable* from_shadow_backward = shadow_btn->previousFocusable();
  ASSERT_TRUE(from_shadow_backward);
  EXPECT_EQ(child_first, from_shadow_backward->target());

  // Subframe start and end boundaries must return nullptr rather than ascending
  // into the parent document.
  EXPECT_EQ(nullptr, focus_controller.FindAdjacentFocusableElementFrom(
                         *child_last, mojom::blink::FocusType::kForward));
  EXPECT_EQ(nullptr, focus_controller.FindAdjacentFocusableElementFrom(
                         *child_first, mojom::blink::FocusType::kBackward));
  EXPECT_EQ(nullptr, child_last->nextFocusable());
  EXPECT_EQ(nullptr, trailing_box->nextFocusable());
  EXPECT_EQ(nullptr, child_first->previousFocusable());
  EXPECT_EQ(nullptr, leading_box->previousFocusable());
  EXPECT_EQ(nullptr, child_doc->documentElement()->previousFocusable());

  // Also verify boundaries when a UA shadow control or shadow root is at the
  // start/end of the subframe, and when documentElement itself is focusable.
  child_last->SetBooleanAttribute(html_names::kInertAttr, true);
  EXPECT_EQ(nullptr, child_date->nextFocusable());

  child_date->SetBooleanAttribute(html_names::kInertAttr, true);
  EXPECT_EQ(nullptr, shadow_btn->nextFocusable());
  EXPECT_EQ(nullptr, shadow_tail->nextFocusable());

  child_first->SetBooleanAttribute(html_names::kInertAttr, true);
  EXPECT_EQ(nullptr, shadow_btn->previousFocusable());

  shadow_host->SetBooleanAttribute(html_names::kInertAttr, true);
  child_doc->documentElement()->setAttribute(html_names::kTabindexAttr,
                                             AtomicString("0"));
  EXPECT_EQ(nullptr, child_doc->documentElement()->nextFocusable());
  EXPECT_EQ(nullptr, child_doc->documentElement()->previousFocusable());
  child_doc->documentElement()->removeAttribute(html_names::kTabindexAttr);

  child_first->SetBooleanAttribute(html_names::kInertAttr, false);
  shadow_host->SetBooleanAttribute(html_names::kInertAttr, false);
  child_date->SetBooleanAttribute(html_names::kInertAttr, false);
  child_last->SetBooleanAttribute(html_names::kInertAttr, false);

  // Parent-document traversal treats the iframe element as a single stop.
  Focusable* parent_to_frame = parent_before->nextFocusable();
  ASSERT_TRUE(parent_to_frame);
  EXPECT_EQ(iframe, parent_to_frame->target());
  Focusable* frame_to_after = iframe->nextFocusable();
  ASSERT_TRUE(frame_to_after);
  EXPECT_EQ(parent_after, frame_to_after->target());
  Focusable* after_to_frame = parent_after->previousFocusable();
  ASSERT_TRUE(after_to_frame);
  EXPECT_EQ(iframe, after_to_frame->target());

  // Interactive Tab / Shift+Tab focus navigation continues to cross local frame
  // boundaries into the parent document.
  focus_controller.SetActive(true);
  focus_controller.SetFocused(true);
  child_last->Focus();
  ASSERT_EQ(child_last, child_doc->FocusedElement());
  EXPECT_TRUE(focus_controller.AdvanceFocus(mojom::blink::FocusType::kForward));
  EXPECT_EQ(parent_after, GetDocument().FocusedElement());

  child_first->Focus();
  ASSERT_EQ(child_first, child_doc->FocusedElement());
  EXPECT_TRUE(
      focus_controller.AdvanceFocus(mojom::blink::FocusType::kBackward));
  EXPECT_EQ(parent_before, GetDocument().FocusedElement());
}

TEST_F(FocusControllerSimTest,
       FindAdjacentFocusableWithPopoverDocumentConfinementRollback) {
  ScopedSequentialFocusPrimitivesForTest sequential_focus_feature(true);
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <button id="parent-invoker">Invoker</button>
    <button id="parent-middle">Middle</button>
    <iframe id="child-frame" srcdoc="
      <button id='child-before'>Before</button>
      <div id='child-popover' popover>
        <button id='in-child-popover'>In Popover</button>
      </div>
      <button id='child-after'>After</button>
    "></iframe>
    <button id="parent-after">After Frame</button>
  )HTML");
  test::RunPendingTasks();

  Element* parent_invoker =
      GetDocument().getElementById(AtomicString("parent-invoker"));
  Element* parent_middle =
      GetDocument().getElementById(AtomicString("parent-middle"));
  Element* parent_after =
      GetDocument().getElementById(AtomicString("parent-after"));
  auto* iframe = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("child-frame")));
  ASSERT_TRUE(parent_invoker);
  ASSERT_TRUE(parent_middle);
  ASSERT_TRUE(parent_after);
  ASSERT_TRUE(iframe);
  Document* child_doc = iframe->contentDocument();
  ASSERT_TRUE(child_doc);
  Element* child_before =
      child_doc->getElementById(AtomicString("child-before"));
  Element* child_after = child_doc->getElementById(AtomicString("child-after"));
  auto* child_popover =
      To<HTMLElement>(child_doc->getElementById(AtomicString("child-popover")));
  Element* in_child_popover =
      child_doc->getElementById(AtomicString("in-child-popover"));
  ASSERT_TRUE(child_before);
  ASSERT_TRUE(child_after);
  ASSERT_TRUE(child_popover);
  ASSERT_TRUE(in_child_popover);
  child_popover->ShowPopoverInternal(parent_invoker,
                                     /*exception_state=*/nullptr);
  ASSERT_TRUE(child_popover->popoverOpen());

  FocusController& focus_controller =
      GetDocument().GetPage()->GetFocusController();
  focus_controller.SetActive(true);
  focus_controller.SetFocused(true);
  for (bool is_guard_enabled : {false, true}) {
    SCOPED_TRACE(is_guard_enabled);
    ScopedPopoverInvokerDocumentConfinementForTest popover_feature(
        is_guard_enabled);

    EXPECT_EQ(nullptr, child_after->nextFocusable());
    EXPECT_EQ(nullptr, child_before->previousFocusable());
    Focusable* after_popover = in_child_popover->nextFocusable();
    Focusable* before_popover = in_child_popover->previousFocusable();
    if (is_guard_enabled) {
      ASSERT_TRUE(after_popover);
      EXPECT_EQ(child_after, after_popover->target());
      ASSERT_TRUE(before_popover);
      EXPECT_EQ(child_before, before_popover->target());
    } else {
      EXPECT_EQ(nullptr, after_popover);
      EXPECT_EQ(nullptr, before_popover);
    }
    Focusable* from_invoker = parent_invoker->nextFocusable();
    if (is_guard_enabled) {
      ASSERT_TRUE(from_invoker);
      EXPECT_EQ(parent_middle, from_invoker->target());
    } else {
      EXPECT_EQ(nullptr, from_invoker);
    }

    // Rollback restores cross-document popover links for interactive focus,
    // without letting the adjacent-focus APIs cross frame boundaries.
    parent_invoker->Focus();
    EXPECT_TRUE(
        focus_controller.AdvanceFocus(mojom::blink::FocusType::kForward));
    if (is_guard_enabled) {
      EXPECT_EQ(parent_middle, GetDocument().FocusedElement());
    } else {
      EXPECT_EQ(in_child_popover, child_doc->FocusedElement());
    }
    in_child_popover->Focus();
    EXPECT_TRUE(
        focus_controller.AdvanceFocus(mojom::blink::FocusType::kBackward));
    if (is_guard_enabled) {
      EXPECT_EQ(child_before, child_doc->FocusedElement());
    } else {
      EXPECT_EQ(parent_invoker, GetDocument().FocusedElement());
    }

    child_after->Focus();
    EXPECT_TRUE(
        focus_controller.AdvanceFocus(mojom::blink::FocusType::kForward));
    EXPECT_EQ(parent_after, GetDocument().FocusedElement());
    child_before->Focus();
    EXPECT_TRUE(
        focus_controller.AdvanceFocus(mojom::blink::FocusType::kBackward));
    EXPECT_EQ(parent_middle, GetDocument().FocusedElement());
  }
}

TEST_F(FocusControllerSimTest,
       FindAdjacentFocusableIgnoresInvalidPopoverInvokers) {
  ScopedSequentialFocusPrimitivesForTest feature(true);

  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <div id="parent-div-invoker">Non-focusable</div>
    <button id="parent-invoker">Invoker</button>
    <button id="parent-middle">Middle</button>
    <div id="parent-popover" popover>
      <button id="in-parent-popover">In Parent Popover</button>
    </div>
    <button id="parent-after">Parent After</button>
    <iframe id="child-frame" srcdoc="
      <div id='child-div-invoker'>Non-focusable</div>
      <button id='child-before'>Child Before</button>
      <div id='child-popover' popover>
        <button id='in-child-popover'>In Child Popover</button>
      </div>
      <button id='child-after'>Child After</button>
    "></iframe>
  )HTML");
  test::RunPendingTasks();

  Element* parent_div_invoker =
      GetDocument().getElementById(AtomicString("parent-div-invoker"));
  Element* parent_invoker =
      GetDocument().getElementById(AtomicString("parent-invoker"));
  Element* parent_middle =
      GetDocument().getElementById(AtomicString("parent-middle"));
  auto* parent_popover = To<HTMLElement>(
      GetDocument().getElementById(AtomicString("parent-popover")));
  Element* in_parent_popover =
      GetDocument().getElementById(AtomicString("in-parent-popover"));
  Element* parent_after =
      GetDocument().getElementById(AtomicString("parent-after"));
  auto* iframe = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("child-frame")));
  ASSERT_TRUE(parent_div_invoker);
  ASSERT_TRUE(parent_invoker);
  ASSERT_TRUE(parent_middle);
  ASSERT_TRUE(parent_popover);
  ASSERT_TRUE(in_parent_popover);
  ASSERT_TRUE(parent_after);
  ASSERT_TRUE(iframe);

  Document* child_doc = iframe->contentDocument();
  ASSERT_TRUE(child_doc);
  Element* child_div_invoker =
      child_doc->getElementById(AtomicString("child-div-invoker"));
  Element* child_before =
      child_doc->getElementById(AtomicString("child-before"));
  auto* child_popover =
      To<HTMLElement>(child_doc->getElementById(AtomicString("child-popover")));
  Element* in_child_popover =
      child_doc->getElementById(AtomicString("in-child-popover"));
  Element* child_after = child_doc->getElementById(AtomicString("child-after"));
  ASSERT_TRUE(child_div_invoker);
  ASSERT_TRUE(child_before);
  ASSERT_TRUE(child_popover);
  ASSERT_TRUE(in_child_popover);
  ASSERT_TRUE(child_after);

  // 1) Connected same-document popover invoker reorders focus scope as
  // expected.
  parent_popover->ShowPopoverInternal(parent_invoker,
                                      /*exception_state=*/nullptr);
  ASSERT_TRUE(parent_popover->popoverOpen());
  Focusable* same_doc_to_popover = parent_invoker->nextFocusable();
  ASSERT_TRUE(same_doc_to_popover);
  EXPECT_EQ(in_parent_popover, same_doc_to_popover->target());
  Focusable* same_doc_out_of_popover = in_parent_popover->nextFocusable();
  ASSERT_TRUE(same_doc_out_of_popover);
  EXPECT_EQ(parent_middle, same_doc_out_of_popover->target());
  Focusable* same_doc_back_to_invoker = in_parent_popover->previousFocusable();
  ASSERT_TRUE(same_doc_back_to_invoker);
  EXPECT_EQ(parent_invoker, same_doc_back_to_invoker->target());
  parent_popover->hidePopover(ASSERT_NO_EXCEPTION);

  // 2) Cross-document focusable invoker (parent -> child popover) does not
  // link focus scopes across documents or skip the popover in its own document.
  child_popover->ShowPopoverInternal(parent_invoker,
                                     /*exception_state=*/nullptr);
  ASSERT_TRUE(child_popover->popoverOpen());
  Focusable* from_parent_invoker = parent_invoker->nextFocusable();
  ASSERT_TRUE(from_parent_invoker);
  EXPECT_EQ(parent_middle, from_parent_invoker->target());
  Focusable* from_child_before = child_before->nextFocusable();
  ASSERT_TRUE(from_child_before);
  EXPECT_EQ(in_child_popover, from_child_before->target());
  Focusable* from_child_popover_forward = in_child_popover->nextFocusable();
  ASSERT_TRUE(from_child_popover_forward);
  EXPECT_EQ(child_after, from_child_popover_forward->target());
  Focusable* from_child_popover_backward =
      in_child_popover->previousFocusable();
  ASSERT_TRUE(from_child_popover_backward);
  EXPECT_EQ(child_before, from_child_popover_backward->target());
  child_popover->hidePopover(ASSERT_NO_EXCEPTION);

  // 3) Cross-document non-focusable invoker (from documentElement forward walk
  // and backward walk) does not cross documents.
  child_popover->ShowPopoverInternal(parent_div_invoker,
                                     /*exception_state=*/nullptr);
  ASSERT_TRUE(child_popover->popoverOpen());
  Focusable* from_parent_doc = GetDocument().documentElement()->nextFocusable();
  ASSERT_TRUE(from_parent_doc);
  EXPECT_EQ(parent_invoker, from_parent_doc->target());
  EXPECT_EQ(nullptr, parent_invoker->previousFocusable());
  child_popover->hidePopover(ASSERT_NO_EXCEPTION);

  parent_popover->ShowPopoverInternal(child_div_invoker,
                                      /*exception_state=*/nullptr);
  ASSERT_TRUE(parent_popover->popoverOpen());
  Focusable* from_child_doc = child_doc->documentElement()->nextFocusable();
  ASSERT_TRUE(from_child_doc);
  EXPECT_EQ(child_before, from_child_doc->target());
  EXPECT_EQ(nullptr, child_before->previousFocusable());
  parent_popover->hidePopover(ASSERT_NO_EXCEPTION);

  // 4) Disconnected invoker does not crash or corrupt intra-document traversal.
  Element* disconnected_invoker =
      GetDocument().CreateRawElement(html_names::kButtonTag);
  parent_popover->ShowPopoverInternal(disconnected_invoker,
                                      /*exception_state=*/nullptr);
  ASSERT_TRUE(parent_popover->popoverOpen());
  Focusable* from_middle_to_popover = parent_middle->nextFocusable();
  ASSERT_TRUE(from_middle_to_popover);
  EXPECT_EQ(in_parent_popover, from_middle_to_popover->target());
  Focusable* disconnected_forward = in_parent_popover->nextFocusable();
  ASSERT_TRUE(disconnected_forward);
  EXPECT_EQ(parent_after, disconnected_forward->target());
  Focusable* disconnected_backward = in_parent_popover->previousFocusable();
  ASSERT_TRUE(disconnected_backward);
  EXPECT_EQ(parent_middle, disconnected_backward->target());
  parent_popover->hidePopover(ASSERT_NO_EXCEPTION);

  // 5) Invoker inside a detached ShadowRoot (IsInTreeScope() == true,
  // isConnected() == false) does not crash or corrupt intra-document traversal.
  Element* detached_host = GetDocument().CreateRawElement(html_names::kDivTag);
  ShadowRoot& detached_shadow =
      detached_host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  detached_shadow.SetInnerHTMLWithoutTrustedTypes(
      "<button id='detached-shadow-invoker'>Detached Shadow</button>");
  Element* detached_shadow_invoker =
      detached_shadow.getElementById(AtomicString("detached-shadow-invoker"));
  ASSERT_TRUE(detached_shadow_invoker);
  ASSERT_TRUE(detached_shadow_invoker->IsInTreeScope());
  ASSERT_FALSE(detached_shadow_invoker->isConnected());

  parent_popover->ShowPopoverInternal(detached_shadow_invoker,
                                      /*exception_state=*/nullptr);
  ASSERT_TRUE(parent_popover->popoverOpen());
  Focusable* detached_shadow_forward = in_parent_popover->nextFocusable();
  ASSERT_TRUE(detached_shadow_forward);
  EXPECT_EQ(parent_after, detached_shadow_forward->target());
  Focusable* detached_shadow_backward = in_parent_popover->previousFocusable();
  ASSERT_TRUE(detached_shadow_backward);
  EXPECT_EQ(parent_middle, detached_shadow_backward->target());
}

}  // namespace blink
