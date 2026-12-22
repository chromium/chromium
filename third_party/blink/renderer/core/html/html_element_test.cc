// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/html_element.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/gesture_event.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_map_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/hit_test_location.h"
#include "third_party/blink/renderer/core/layout/hit_test_request.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/page/page_animator.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

class HTMLElementTest : public RenderingTest {
 public:
  HTMLElementTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}
};

TEST_F(HTMLElementTest, AdjustDirectionalityInFlatTree) {
  SetBodyContent("<bdi><summary><i id=target></i></summary></bdi>");
  UpdateAllLifecyclePhasesForTest();
  GetElementById("target")->remove();
  // Pass if not crashed.
}

TEST_F(HTMLElementTest, DirectStyleMutationTriggered) {
  GetDocument().GetSettings()->SetScriptEnabled(true);

  SetBodyInnerHTML("<div id='box'></div>");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var box = document.getElementById('box');
    box.style.width = '100px';
    box.style.height = '100px';
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_TRUE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest, DirectStyleMutationNotTriggeredOnFirstFrameInDOM) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var box = document.createElement('box');
    document.body.appendChild(box);
    box.style.width = '100px';
    box.style.height = '100px';
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest, DirectStyleMutationNotTriggeredOnFirstPaint) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML("<div id='box' style='display:none'></div>");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var box = document.getElementById('box');
    box.style.display = 'block';
    box.style.width = '100px';
    box.style.height = '100px';
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest, DirectStyleMutationFromString) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML("<div id='box'></div>");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var box = document.getElementById('box');
    box.style = 'width:100px';
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_TRUE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest, DirectStyleMutationCustomPropertyFromString) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML("<div id='box'></div>");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var box = document.getElementById('box');
    box.style = '--foo:100px';
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_TRUE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest, DirectStyleMutationByAttributeStyleMap) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML("<div id='box'></div>");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var box = document.getElementById('box');
    box.attributeStyleMap.set('width', '100px');
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_TRUE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest, DirectStyleMutationCustomPropertyByAttributeStyleMap) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML("<div id='box'></div>");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var box = document.getElementById('box');
    box.attributeStyleMap.set('--foo', '100px');
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_TRUE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest, DirectStyleMutationInFrame) {
  SetBodyInnerHTML(R"HTML(
    <iframe id='iframe'></iframe>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id='box'></div>
  )HTML");

  GetDocument().GetSettings()->SetScriptEnabled(true);
  ChildDocument().GetSettings()->SetScriptEnabled(true);
  EXPECT_FALSE(ChildDocument()
                   .GetPage()
                   ->Animator()
                   .has_inline_style_mutation_for_test());
  RunDocumentLifecycle();
  auto* script = ChildDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var box = document.getElementById('box');
    box.style.width = '100px';
    box.style.height = '100px';
  )JS");
  ChildDocument().body()->appendChild(script);
  EXPECT_TRUE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest, DirectStyleMutationNotTriggeredByInsertStyleSheet) {
  GetDocument().GetSettings()->SetScriptEnabled(true);

  SetBodyInnerHTML("<div id='box'></div>");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var sheet = document.createElement('style');
    sheet.innerHTML = 'div { width:100px; }';
    document.body.appendChild(sheet);
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest, DirectStyleMutationNotTriggeredByToggleStyleChange) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <style>
    .mystyle {
      width: 100px;
    }
    </style>
    <div id='box'></div>
  )HTML");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var box = document.getElementById('box');
    box.classList.toggle('mystyle');
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest,
       DirectStyleMutationNotTriggeredByPseudoClassStyleChange) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    .button {
      width: 50px;
      height: 50px;
    }
    .button:focus {
      width: 100px;
    }
    <button id='box' class='button'></button>
  )HTML");
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
  auto* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  script->setTextContent(R"JS(
    var box = document.getElementById('box');
    box.focus();
  )JS");
  GetDocument().body()->appendChild(script);
  EXPECT_EQ(GetDocument().FocusedElement(), GetElementById("box"));
  EXPECT_FALSE(
      GetDocument().GetPage()->Animator().has_inline_style_mutation_for_test());
}

TEST_F(HTMLElementTest, PopoverTopLayerRemovalTiming) {
  SetBodyInnerHTML(R"HTML(
    <div id="target" popover></div>
  )HTML");

  HTMLElement* target = To<HTMLElement>(GetElementById("target"));

  EXPECT_FALSE(target->popoverOpen());
  EXPECT_FALSE(target->IsInTopLayer());
  target->ShowPopoverInternal(/*invoker*/ nullptr, /*exception_state*/ nullptr);
  EXPECT_TRUE(target->popoverOpen());
  EXPECT_TRUE(target->IsInTopLayer());

  // HidePopoverInternal causes :closed to match immediately, but schedules
  // the removal from the top layer.
  target->HidePopoverInternal(
      /*invoker=*/nullptr, HidePopoverFocusBehavior::kFocusPreviousElement,
      HidePopoverTransitionBehavior::kFireEventsAndWaitForTransitions,
      /*exception_state*/ nullptr);
  EXPECT_FALSE(target->popoverOpen());
  EXPECT_TRUE(target->IsInTopLayer());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(target->IsInTopLayer());

  // Document removal should cause immediate top layer removal.
  target->ShowPopoverInternal(/*invoker*/ nullptr, /*exception_state*/ nullptr);
  EXPECT_TRUE(target->popoverOpen());
  EXPECT_TRUE(target->IsInTopLayer());
  target->remove();
  EXPECT_FALSE(target->popoverOpen());
  EXPECT_FALSE(target->IsInTopLayer());
}

TEST_F(HTMLElementTest, DialogTopLayerRemovalTiming) {
  SetBodyInnerHTML(R"HTML(
    <dialog id="target"></dialog>
  )HTML");

  auto* target = To<HTMLDialogElement>(GetElementById("target"));

  EXPECT_FALSE(target->IsInTopLayer());
  target->showModal(ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(target->IsInTopLayer());
  // close() moves focus out of the dialog when it contains it, which flushes
  // style and processes the scheduled top layer removal. Blur first so the
  // scheduling itself is observable.
  GetDocument().ClearFocusedElement();
  target->close();
  EXPECT_TRUE(target->IsInTopLayer());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(target->IsInTopLayer());
}

TEST_F(HTMLElementTest, InertAttributeUseCounted) {
  SetBodyInnerHTML(R"HTML(
    <div inert></div>
  )HTML");
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kInertAttribute));
  GetDocument().ClearUseCounterForTesting(WebFeature::kInertAttribute);

  // Set via setAttribute
  SetBodyInnerHTML(R"HTML(
    <div id=target></div>
  )HTML");
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kInertAttribute));
  GetElementById("target")->setAttribute(html_names::kInertAttr,
                                         AtomicString("true"));
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kInertAttribute));
  GetDocument().ClearUseCounterForTesting(WebFeature::kInertAttribute);

  // Test that the use counter is not incremented when the inert is
  // set via style.
  SetBodyInnerHTML(R"HTML(
    <div style="interactivity: inert;"></div>
  )HTML");
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kInertAttribute));
  GetDocument().ClearUseCounterForTesting(WebFeature::kInertAttribute);
}

TEST_F(HTMLElementTest, TitleAttributeDirectionality) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #text { height: 20px; }
      #target { height: 100px; }
    </style>
    <div id="parent">
      <div id="container">
        <div id="text"></div>
        <div id="target"></div>
      </div>
    </div>
  )HTML");

  Element* parent = GetElementById("parent");
  Element* container = GetElementById("container");
  HTMLElement* text = DynamicTo<HTMLElement>(GetElementById("text"));
  Element* target = GetElementById("target");

  AtomicString a_b_c("abc");
  AtomicString aleph_beth_gimel(u"\u05D0\u05D1\u05D2");
  AtomicString kLtr("ltr");
  AtomicString kRtl("rtl");
  AtomicString kAuto("auto");

  auto get_title_direction = [this, target]() -> TextDirection {
    const HitTestRequest hit_request(HitTestRequest::kActive);
    const HitTestLocation hit_location(PhysicalOffset(50, 70));
    HitTestResult hit_result(hit_request, hit_location);
    EXPECT_TRUE(GetLayoutView().HitTest(hit_location, hit_result));
    EXPECT_EQ(hit_result.InnerNode(), target);
    TextDirection dir;
    EXPECT_FALSE(hit_result.Title(dir).IsNull());
    return dir;
  };

  text->setInnerText(aleph_beth_gimel);
  container->setAttribute(html_names::kTitleAttr, a_b_c);
  EXPECT_EQ(get_title_direction(), TextDirection::kLtr);
  container->setAttribute(html_names::kDirAttr, kRtl);
  EXPECT_EQ(get_title_direction(), TextDirection::kRtl);
  container->setAttribute(html_names::kDirAttr, kLtr);
  EXPECT_EQ(get_title_direction(), TextDirection::kLtr);
  container->setAttribute(html_names::kDirAttr,
                          kAuto);  // RTL for contents, LTR for attribute
  EXPECT_EQ(get_title_direction(), TextDirection::kLtr);
  container->removeAttribute(html_names::kDirAttr);
  parent->setAttribute(html_names::kDirAttr, kAuto);  // RTL
  EXPECT_EQ(get_title_direction(), TextDirection::kRtl);
  text->setInnerText(a_b_c);  // now auto is LTR
  container->setAttribute(html_names::kTitleAttr, aleph_beth_gimel);
  EXPECT_EQ(get_title_direction(), TextDirection::kLtr);
  parent->removeAttribute(html_names::kDirAttr);
  container->setAttribute(html_names::kDirAttr,
                          kAuto);  // LTR for contents, RTL for attribute
  EXPECT_EQ(get_title_direction(), TextDirection::kRtl);
}

TEST_F(HTMLElementTest, InterestForLongPressCrash) {
  ScopedLightDismissFromClickForTest light_dismiss(true);

  SetBodyInnerHTML(R"HTML(
    <button id="btn" interestfor="pop">Button</button>
    <div id="pop" popover>Popover</div>
  )HTML");

  Element* btn = GetElementById("btn");

  WebGestureEvent gesture_event(
      WebInputEvent::Type::kGestureLongPress, WebInputEvent::kNoModifiers,
      base::TimeTicks::Now(), WebGestureDevice::kTouchscreen);
  gesture_event.SetPositionInWidget(gfx::PointF(10, 10));
  gesture_event.SetPositionInScreen(gfx::PointF(10, 10));

  GestureEvent* blink_gesture_event =
      GestureEvent::Create(GetDocument().domWindow(), gesture_event);
  btn->DispatchEvent(*blink_gesture_event);
}

TEST_F(HTMLElementTest, MapElementDynamicIdAndNameChanges) {
  SetBodyInnerHTML(R"HTML(
    <map id="map_id" name="map_name"></map>
  )HTML");

  auto* map = To<HTMLMapElement>(GetElementById("map_id"));
  ASSERT_TRUE(map);

  TreeScope& scope = GetDocument();
  EXPECT_EQ(map, scope.GetImageMap("#map_id"));
  EXPECT_EQ(map, scope.GetImageMap("#map_name"));

  // Change id, should be accessible by new id and old name
  map->setAttribute(html_names::kIdAttr, AtomicString("new_id"));
  EXPECT_EQ(nullptr, scope.GetImageMap("#map_id"));
  EXPECT_EQ(map, scope.GetImageMap("#map_name"));
  EXPECT_EQ(map, scope.GetImageMap("#new_id"));

  // Change name, should only be accessible by new id and new name
  map->setAttribute(html_names::kNameAttr, AtomicString("new_name"));
  EXPECT_EQ(nullptr, scope.GetImageMap("#map_name"));
  EXPECT_EQ(map, scope.GetImageMap("#new_id"));
  EXPECT_EQ(map, scope.GetImageMap("#new_name"));

  // Clear name, should only be accessible by id
  map->removeAttribute(html_names::kNameAttr);
  EXPECT_EQ(nullptr, scope.GetImageMap("#new_name"));
  EXPECT_EQ(map, scope.GetImageMap("#new_id"));

  // Clear id, should not be accessible by anything
  map->removeAttribute(html_names::kIdAttr);
  EXPECT_EQ(nullptr, scope.GetImageMap("#new_id"));
}

TEST_F(HTMLElementTest, PopoverHideImmediatelyCrash) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #container {
        position: fixed;
        container-type: inline-size;
        width: 200px;
      }
      @container (inline-size > 150px) {
        #target { color: pink; }
      }
    </style>
    <div id="container">
      <div id="pop" popover></div>
      <div id="target"></div>
    </div>
  )HTML");

  HTMLElement* popover = To<HTMLElement>(GetElementById("pop"));
  Element* container = GetElementById("container");

  popover->ShowPopoverInternal(/*invoker=*/nullptr, &ASSERT_NO_EXCEPTION);

  UpdateAllLifecyclePhasesForTest();

  popover->HidePopoverInternal(
      /*invoker=*/nullptr, HidePopoverFocusBehavior::kNone,
      HidePopoverTransitionBehavior::kNoEventsNoWaiting, &ASSERT_NO_EXCEPTION);
  container->SetInlineStyleProperty(CSSPropertyID::kWidth, "100px");

  UpdateAllLifecyclePhasesForTest();
}

// Regression test for https://crbug.com/598272978: verify that
// HTMLElement::TriggersForAttributeName() checks RuntimeEnabledFeatures
// dynamically (not only at static table initialization) across HTML, SVG, and
// MathML elements. Exhaustive coverage of all gated on* attributes lives in
// webexposed/event-handler-content-attributes.html; here we only exercise two
// long-lived platform/embedder-gated flags.
TEST_F(HTMLElementTest, RuntimeEnabledEventHandlerContentAttributes) {
  GetDocument().GetSettings()->SetScriptEnabled(true);

  Element* html = GetDocument().CreateRawElement(html_names::kDivTag);
  Element* svg = GetDocument().createElementNS(
      svg_names::kNamespaceURI, AtomicString("g"), ASSERT_NO_EXCEPTION);
  Element* mathml = GetDocument().createElementNS(
      mathml_names::kNamespaceURI, AtomicString("mi"), ASSERT_NO_EXCEPTION);

  auto expect_active = [&](const QualifiedName& attr,
                           const AtomicString& event_name, bool expected) {
    SCOPED_TRACE(attr.LocalName().Utf8());
    for (Element* el : {html, svg, mathml}) {
      EXPECT_EQ(HTMLElement::EventNameForAttributeName(attr, *el),
                expected ? event_name : g_null_atom);
      el->setAttribute(attr, AtomicString("void 0"));
      EXPECT_EQ(el->HasEventListeners(event_name), expected);
      el->removeAttribute(attr);
      EXPECT_FALSE(el->HasEventListeners(event_name));
    }
  };

  {
    ScopedInstallElementForTest install(false);
    expect_active(html_names::kOninstallresultAttr,
                  event_type_names::kInstallresult, false);
  }
  {
    ScopedInstallElementForTest install(true);
    expect_active(html_names::kOninstallresultAttr,
                  event_type_names::kInstallresult, true);
  }

  {
    ScopedGeolocationElementForTest geo(false);
    expect_active(html_names::kOnlocationAttr, event_type_names::kLocation,
                  false);
  }
  {
    ScopedGeolocationElementForTest geo(true);
    expect_active(html_names::kOnlocationAttr, event_type_names::kLocation,
                  true);
  }
}

}  // namespace blink
