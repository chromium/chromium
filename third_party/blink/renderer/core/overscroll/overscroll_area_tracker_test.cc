// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/overscroll/overscroll_area_tracker.h"

#include <ranges>
#include <utility>

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "cc/input/scroll_snap_data.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-blink.h"
#include "third_party/blink/public/mojom/scroll/scroll_enums.mojom-blink.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_pointer_event_init.h"
#include "third_party/blink/renderer/core/css/css_default_style_sheets.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/selector_checker.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css/style_recalc_context.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/indexed_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_in_progress_scope.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/pointer_event.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/scroll/scrollable_area.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/graphics/compositor_element_id.h"
#include "third_party/blink/renderer/platform/graphics/paint/clip_paint_property_node.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/googletest/src/googletest/include/gtest/gtest.h"

namespace blink {

class OverscrollAreaTrackerTest : public testing::Test,
                                  ScopedCSSScrollSnapTypePairForTest,
                                  ScopedOverscrollAreasForTest {
 public:
  OverscrollAreaTrackerTest()
      : ScopedCSSScrollSnapTypePairForTest(true),
        ScopedOverscrollAreasForTest(true) {}

  void SetUp() override {
    dummy_page_holder_ =
        std::make_unique<DummyPageHolder>(gfx::Size(0, 0), nullptr);
  }

  Document& GetDocument() { return dummy_page_holder_->GetDocument(); }

  void SetInnerHTML(const char* html) {
    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(html);
  }

  void UpdateAllLifecyclePhasesForTest() {
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  }

  OverscrollAreaTracker* OverscrollAreaTrackerById(const char* id) {
    if (auto* element = GetDocument().getElementById(AtomicString(id))) {
      return element->GetOverscrollAreaTracker();
    }
    return nullptr;
  }

 private:
  test::TaskEnvironment task_environment_;
  std::unique_ptr<DummyPageHolder> dummy_page_holder_;
};

class OverscrollAreaTrackerPageTest : public PageTestBase,
                                      public testing::WithParamInterface<int>,
                                      ScopedCSSScrollSnapTypePairForTest,
                                      ScopedOverscrollAreasForTest {
 public:
  OverscrollAreaTrackerPageTest()
      : ScopedCSSScrollSnapTypePairForTest(true),
        ScopedOverscrollAreasForTest(true) {}
};

TEST_F(OverscrollAreaTrackerTest, AddOverscrollAreaOneChild) {
  AtomicString tests[] = {
      {AtomicString(R"HTML(
<div id="container" overscrollcontainer>
  <div id="menu" overscrollarea></div>
  <button command="toggle-overscroll" commandfor="menu">
</div>
    )HTML")},
      {AtomicString(R"HTML(
<button command="toggle-overscroll" commandfor="menu">
<div id="container" overscrollcontainer>
  <div id="menu" overscrollarea></div>
</div>
    )HTML")},
      {AtomicString(R"HTML(
<div id="container" overscrollcontainer>
  <div id="menu" overscrollarea></div>
</div>
<button command="toggle-overscroll" commandfor="menu">
    )HTML")},
      {AtomicString(R"HTML(
<div id="container" overscrollcontainer>
    <div id="menu" overscrollarea><button command="toggle-overscroll" commandfor="menu"></div>
</div>
    )HTML")},
      {AtomicString(R"HTML(
<div id="ancestor" overscrollcontainer>
  <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea><button command="toggle-overscroll" commandfor="menu"></div>
  </div>
</div>
    )HTML")},
  };

  for (const auto& test : tests) {
    SCOPED_TRACE(test.Utf8().c_str());

    SetInnerHTML(test.Utf8().c_str());
    UpdateAllLifecyclePhasesForTest();

    auto* area_tracker = OverscrollAreaTrackerById("container");
    ASSERT_TRUE(area_tracker);

    Element* menu = GetDocument().getElementById(AtomicString("menu"));

    EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
    EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu);
  }
}

TEST_F(OverscrollAreaTrackerTest, NestedElementDoesNotRegister) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div><div>
        <div id="menu" overscrollarea></div>
      </div></div>
      <button command="toggle-overscroll" commandfor="menu">
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* container = GetDocument().getElementById(AtomicString("container"));
  auto& tracker = container->EnsureOverscrollAreaTracker();
  EXPECT_EQ(tracker.DOMSortedElements().size(), 0u);

  auto* menu = GetDocument().getElementById(AtomicString("menu"));
  EXPECT_EQ(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);
}

TEST_F(OverscrollAreaTrackerTest,
       ButtonWithoutOverscrollAreaAttributeDoesNotCreateArea) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu"></div>
      <button command="toggle-overscroll" commandfor="menu">
    </div>)HTML");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(OverscrollAreaTrackerById("container"));
}

TEST_F(OverscrollAreaTrackerTest, OverscrollAreaAttribute) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>)HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* area_tracker = OverscrollAreaTrackerById("container");
  ASSERT_TRUE(area_tracker);
  Element* menu = GetDocument().getElementById(AtomicString("menu"));
  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu);
}

TEST_F(OverscrollAreaTrackerTest,
       OverscrollAreaAttributeWithoutButtonDoesNotCreateArea) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
    </div>)HTML");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(OverscrollAreaTrackerById("container"));
}

TEST_F(OverscrollAreaTrackerTest, DynamicButtonAddRemove) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(OverscrollAreaTrackerById("container"));

  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
    </div>
    <button id="btn" command="toggle-overscroll" commandfor="menu"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* area_tracker = OverscrollAreaTrackerById("container");
  ASSERT_TRUE(area_tracker);
  Element* menu = GetDocument().getElementById(AtomicString("menu"));
  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu);

  Element* btn = GetDocument().getElementById(AtomicString("btn"));
  btn->remove();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 0u);
}

TEST_F(OverscrollAreaTrackerTest, DynamicCommandAttributeChange) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
    </div>
    <button id="btn" command="toggle-overscroll" commandfor="menu"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* area_tracker = OverscrollAreaTrackerById("container");
  ASSERT_TRUE(area_tracker);
  Element* menu = GetDocument().getElementById(AtomicString("menu"));
  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu);

  Element* btn = GetDocument().getElementById(AtomicString("btn"));
  btn->setAttribute(html_names::kCommandAttr, AtomicString("toggle-foo"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 0u);

  btn->setAttribute(html_names::kCommandAttr,
                    AtomicString("toggle-overscroll"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu);

  btn->setAttribute(html_names::kCommandAttr, AtomicString("show-overscroll"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu);

  btn->setAttribute(html_names::kCommandAttr, AtomicString("hide-overscroll"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu);
}

TEST_F(OverscrollAreaTrackerTest, DynamicCommandForAttributeChange) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu1" overscrollarea></div>
      <div id="menu2" overscrollarea></div>
    </div>
    <button id="btn" command="toggle-overscroll" commandfor="menu1"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* area_tracker = OverscrollAreaTrackerById("container");
  ASSERT_TRUE(area_tracker);
  Element* menu1 = GetDocument().getElementById(AtomicString("menu1"));
  Element* menu2 = GetDocument().getElementById(AtomicString("menu2"));
  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu1);

  Element* btn = GetDocument().getElementById(AtomicString("btn"));
  btn->setAttribute(html_names::kCommandforAttr, AtomicString("menu2"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu2);

  btn->setAttribute(html_names::kCommandforAttr, AtomicString("menu1"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu1);
}

TEST_F(OverscrollAreaTrackerTest, DynamicTargetIdAttributeChange) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
    </div>
    <button id="btn" command="toggle-overscroll" commandfor="menu"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* area_tracker = OverscrollAreaTrackerById("container");
  ASSERT_TRUE(area_tracker);
  Element* menu = GetDocument().getElementById(AtomicString("menu"));
  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu);

  menu->setAttribute(html_names::kIdAttr, AtomicString("other"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 0u);

  menu->setAttribute(html_names::kIdAttr, AtomicString("menu"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu);
}

TEST_F(OverscrollAreaTrackerTest, MultipleIdsReferToFirstElement) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="duplicate" overscrollarea></div>
      <div id="duplicate" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="duplicate"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* area_tracker = OverscrollAreaTrackerById("container");
  ASSERT_TRUE(area_tracker);
  EXPECT_EQ(area_tracker->DOMSortedElements().size(), 1u);
  EXPECT_EQ(area_tracker->DOMSortedElements()[0],
            GetDocument().getElementById(AtomicString("duplicate")));
}

TEST_F(OverscrollAreaTrackerTest, EmptyCommandForIsNotValid) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id=""></div>
      <button command="toggle-overscroll" commandfor="">
    </div>)HTML");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(GetDocument()
                   .getElementById(AtomicString("container"))
                   ->GetOverscrollAreaTracker());
}

TEST_F(OverscrollAreaTrackerTest, MultipleElementsPerController) {
  AtomicString tests[] = {
      {AtomicString(R"HTML(
<div id="container" overscrollcontainer>
  <div id="menu1" overscrollarea></div>
  <div id="menu2" overscrollarea></div>
  <button command="toggle-overscroll" commandfor="menu1">
  <button command="toggle-overscroll" commandfor="menu2">
</div>
    )HTML")},
      {AtomicString(R"HTML(
<div id="container" overscrollcontainer>
  <div id="menu1" overscrollarea></div>
  <div id="menu2" overscrollarea></div>
  <button command="toggle-overscroll" commandfor="menu2">
  <button command="toggle-overscroll" commandfor="menu1">
</div>
    )HTML")},
      {AtomicString(R"HTML(
<div id="container" overscrollcontainer>
  <div id="menu1" overscrollarea>
    <button command="toggle-overscroll" commandfor="menu2">
  </div>
  <div id="menu2" overscrollarea>
    <button command="toggle-overscroll" commandfor="menu1">
  </div>
</div>
    )HTML")},
  };

  for (const auto& test : tests) {
    SCOPED_TRACE(test.Utf8().c_str());

    SetInnerHTML(test.Utf8().c_str());
    UpdateAllLifecyclePhasesForTest();

    auto* area_tracker = OverscrollAreaTrackerById("container");
    ASSERT_TRUE(area_tracker);

    Element* menu1 = GetDocument().getElementById(AtomicString("menu1"));
    Element* menu2 = GetDocument().getElementById(AtomicString("menu2"));

    EXPECT_EQ(area_tracker->DOMSortedElements().size(), 2u);
    EXPECT_EQ(area_tracker->DOMSortedElements()[0], menu1);
    EXPECT_EQ(area_tracker->DOMSortedElements()[1], menu2);
  }
}

TEST_F(OverscrollAreaTrackerTest, ChangingContainer) {
  SetInnerHTML(R"HTML(
    <div id="container0">
      <div id="container1" overscrollcontainer>
        <div id="container2">
          <div id="menu0" overscrollarea></div>
        </div>
        <div id="menu1" overscrollarea></div>
      </div>
    </div>
    <button command="toggle-overscroll" commandfor="menu0"></button>
    <button command="toggle-overscroll" commandfor="menu1"></button>
  )HTML");

  auto* container0 = GetDocument().getElementById(AtomicString("container0"));
  auto& c0tracker = container0->EnsureOverscrollAreaTracker();
  auto* container1 = GetDocument().getElementById(AtomicString("container1"));
  auto& c1tracker = container1->EnsureOverscrollAreaTracker();
  auto* container2 = GetDocument().getElementById(AtomicString("container2"));
  auto& c2tracker = container2->EnsureOverscrollAreaTracker();

  auto* menu0 = GetDocument().getElementById(AtomicString("menu0"));
  auto* menu1 = GetDocument().getElementById(AtomicString("menu1"));

  auto mark_container = [&](Element* e) {
    e->SetAttributeWithoutValidation(html_names::kOverscrollcontainerAttr,
                                     AtomicString(""));
  };
  auto clear_container = [&](Element* e) {
    e->SetAttributeWithoutValidation(html_names::kOverscrollcontainerAttr,
                                     g_null_atom);
  };

  // container1 is a container.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(c0tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(c1tracker.DOMSortedElements().size(), 1);
  EXPECT_EQ(c1tracker.DOMSortedElements()[0], menu1);
  EXPECT_EQ(c2tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);
  EXPECT_EQ(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Parent(),
            container1->GetLayoutObject());

  mark_container(container2);
  // container1 and container2 are containers.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(c0tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(c1tracker.DOMSortedElements().size(), 1);
  EXPECT_EQ(c1tracker.DOMSortedElements()[0], menu1);
  EXPECT_EQ(c2tracker.DOMSortedElements().size(), 1);
  EXPECT_EQ(c2tracker.DOMSortedElements()[0], menu0);
  EXPECT_EQ(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Parent(),
            container2->GetLayoutObject());
  EXPECT_EQ(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Parent(),
            container1->GetLayoutObject());

  clear_container(container1);
  mark_container(container0);
  // container0 and container2 are containers.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(c0tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(c1tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(c2tracker.DOMSortedElements().size(), 1);
  EXPECT_EQ(c2tracker.DOMSortedElements()[0], menu0);
  EXPECT_EQ(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Parent(),
            container2->GetLayoutObject());
  EXPECT_EQ(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);

  clear_container(container2);
  // container0 is a container.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(c0tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(c1tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(c2tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);
  EXPECT_EQ(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);

  clear_container(container0);
  // There are no containers.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(c0tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(c1tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(c2tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);
  EXPECT_EQ(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);

  mark_container(container0);
  mark_container(container1);
  mark_container(container2);
  // container0, container1, and container2 are containers.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(c0tracker.DOMSortedElements().size(), 0);
  EXPECT_EQ(c1tracker.DOMSortedElements().size(), 1);
  EXPECT_EQ(c1tracker.DOMSortedElements()[0], menu1);
  EXPECT_EQ(c2tracker.DOMSortedElements().size(), 1);
  EXPECT_EQ(c2tracker.DOMSortedElements()[0], menu0);
  EXPECT_EQ(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Parent(),
            container2->GetLayoutObject());
  EXPECT_EQ(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Parent(),
            container1->GetLayoutObject());
}

TEST_F(OverscrollAreaTrackerTest, OverscrollElementsAreDOMSorted) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu1" overscrollarea></div>
      <div id="menu2" overscrollarea></div>
      <div id="menu3" overscrollarea></div>
    </div>
    <button id="button1" command="toggle-overscroll" commandfor="menu1"></button>
    <button id="button2" command="toggle-overscroll" commandfor="menu2"></button>
    <button id="button3" command="toggle-overscroll" commandfor="menu3"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* container = GetDocument().getElementById(AtomicString("container"));
  auto& tracker = container->EnsureOverscrollAreaTracker();

  auto* menu1 = GetDocument().getElementById(AtomicString("menu1"));
  auto* menu2 = GetDocument().getElementById(AtomicString("menu2"));
  auto* menu3 = GetDocument().getElementById(AtomicString("menu3"));

  auto* button1 = GetDocument().getElementById(AtomicString("button1"));
  auto* button2 = GetDocument().getElementById(AtomicString("button2"));
  auto* button3 = GetDocument().getElementById(AtomicString("button3"));

  auto verify_order = [&](const char* scope) {
    SCOPED_TRACE(scope);
    EXPECT_EQ(tracker.DOMSortedElements().size(), 3);
    EXPECT_EQ(tracker.DOMSortedElements()[0], menu1);
    EXPECT_EQ(tracker.DOMSortedElements()[1], menu2);
    EXPECT_EQ(tracker.DOMSortedElements()[2], menu3);
  };

  verify_order("initial");

  button2->SetAttributeWithoutValidation(html_names::kCommandAttr, "--foo");
  UpdateAllLifecyclePhasesForTest();
  button2->SetAttributeWithoutValidation(html_names::kCommandAttr,
                                         "toggle-overscroll");
  UpdateAllLifecyclePhasesForTest();

  verify_order("menu2 command changed");

  menu1->SetAttributeWithoutValidation(html_names::kIdAttr, "foo");
  UpdateAllLifecyclePhasesForTest();
  menu1->SetAttributeWithoutValidation(html_names::kIdAttr, "menu1");
  UpdateAllLifecyclePhasesForTest();

  verify_order("menu1 id changed");

  button3->SetAttributeWithoutValidation(html_names::kCommandforAttr, "foo");
  UpdateAllLifecyclePhasesForTest();
  button3->SetAttributeWithoutValidation(html_names::kCommandforAttr, "menu3");
  UpdateAllLifecyclePhasesForTest();

  verify_order("button3 commandfor changed");

  button1->SetAttributeWithoutValidation(html_names::kCommandforAttr, "menu3");
  UpdateAllLifecyclePhasesForTest();
  button3->SetAttributeWithoutValidation(html_names::kCommandforAttr, "menu1");
  UpdateAllLifecyclePhasesForTest();

  verify_order("button1 and button3 commandfor swapped");

  // Our dom order after this should be "menu2 menu3 menu1"
  container->AppendChild(menu1);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(tracker.DOMSortedElements().size(), 3);
  EXPECT_EQ(tracker.DOMSortedElements()[0], menu2);
  EXPECT_EQ(tracker.DOMSortedElements()[1], menu3);
  EXPECT_EQ(tracker.DOMSortedElements()[2], menu1);

  // Our dom order after this should be "menu2 menu1"
  menu3->remove();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(tracker.DOMSortedElements().size(), 2);
  EXPECT_EQ(tracker.DOMSortedElements()[0], menu2);
  EXPECT_EQ(tracker.DOMSortedElements()[1], menu1);

  // Our dom order after this should be "menu1"
  menu2->SetAttributeWithoutValidation(html_names::kIdAttr, "");
  menu2->remove();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(tracker.DOMSortedElements().size(), 1);
  EXPECT_EQ(tracker.DOMSortedElements()[0], menu1);
}

TEST_F(OverscrollAreaTrackerTest, OverscrollAreaRebuildLayoutTree) {
  SetInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu"></div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* container = GetDocument().getElementById(AtomicString("container"));
  auto* menu = GetDocument().getElementById(AtomicString("menu"));

  ASSERT_FALSE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));

  menu->SetAttributeWithoutValidation(html_names::kOverscrollareaAttr,
                                      AtomicString(""));
  UpdateAllLifecyclePhasesForTest();

  PseudoElement* overscroll_area_parent =
      menu->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(overscroll_area_parent);
  ASSERT_TRUE(overscroll_area_parent->GetLayoutObject());
  ASSERT_EQ(overscroll_area_parent->GetLayoutObject()->Parent(),
            container->GetLayoutObject());

  menu->removeAttribute(html_names::kOverscrollareaAttr);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));
}

TEST_F(OverscrollAreaTrackerTest, BackdropClickDismiss) {
  SetInnerHTML(R"HTML(
    <style>
      #container {
        width: 200px;
        height: 200px;
      }
      #menu {
        width: 200%;
        height: 200%;
        left: -50%;
        top: -50%;
      }
      #menu::backdrop {
        background-color: rgba(0,0,0,0.5);
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* area_tracker = OverscrollAreaTrackerById("container");
  ASSERT_TRUE(area_tracker);
  Element* menu = GetDocument().getElementById(AtomicString("menu"));
  ASSERT_TRUE(menu);

  area_tracker->OpenArea(menu);
  UpdateAllLifecyclePhasesForTest();

  PseudoElement* overscroll_area_parent =
      menu->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(overscroll_area_parent);
  auto* scrollable_area =
      DynamicTo<LayoutBox>(overscroll_area_parent->GetLayoutObject())
          ->GetScrollableArea();
  ASSERT_TRUE(scrollable_area);

  EXPECT_NE(scrollable_area->GetScrollOffset(), ScrollOffset());

  PseudoElement* backdrop = menu->GetPseudoElement(kPseudoIdBackdrop);
  ASSERT_TRUE(backdrop);

  PointerEventInit* init = PointerEventInit::Create();
  init->setBubbles(true);
  init->setPointerId(1);
  PointerEvent* click_event =
      PointerEvent::Create(event_type_names::kClick, init);
  backdrop->DispatchEvent(*click_event);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(scrollable_area->GetScrollOffset(), ScrollOffset());
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollPseudoElementLayoutStructure) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div, #scroller::before {
        /* Prevent wrapping by anonymous blocks. */
        display: block;
      }
      #scroller::before {
        content: "::before pseudo";
      }
    </style>
    <div id="previous-sibling"></div>
    <div id="scroller" overscrollcontainer>
      <div id="child"></div>
      <div id="foo" overscrollarea></div>
      <div id="bar" overscrollarea></div>
    </div>
    <div id="next-sibling"></div>
    <button command="toggle-overscroll" commandfor="foo"></button>
    <button command="toggle-overscroll" commandfor="bar"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* scroller = GetElementById("scroller");
  PseudoElement* overscroll_parent_foo =
      GetElementById("foo")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  PseudoElement* overscroll_parent_bar =
      GetElementById("bar")->GetPseudoElement(kPseudoIdOverscrollAreaParent);

  ASSERT_TRUE(overscroll_parent_foo);
  ASSERT_TRUE(overscroll_parent_bar);
  EXPECT_FALSE(scroller->GetPseudoElement(kPseudoIdOverscrollAreaParent,
                                          AtomicString("--baz")));

  // Order of children and pseudos within content:
  EXPECT_EQ(scroller->GetPseudoElement(kPseudoIdBefore)
                ->GetLayoutObject()
                ->PreviousSibling(),
            overscroll_parent_bar->GetLayoutObject());
  EXPECT_EQ(GetElementById("child")->GetLayoutObject()->PreviousSibling(),
            scroller->GetPseudoElement(kPseudoIdBefore)->GetLayoutObject());

  // Overscroll area parents:
  EXPECT_EQ(overscroll_parent_bar->GetLayoutObject()->Parent(),
            scroller->GetLayoutObject());
  EXPECT_EQ(overscroll_parent_foo->GetLayoutObject()->Parent(),
            scroller->GetLayoutObject());

  // Scroller siblings:
  EXPECT_EQ(scroller->GetLayoutObject()->PreviousSibling(),
            GetElementById("previous-sibling")->GetLayoutObject());
  EXPECT_EQ(scroller->GetLayoutObject()->NextSibling(),
            GetElementById("next-sibling")->GetLayoutObject());
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollPropertyTrees) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        overflow: auto;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="foo" overscrollarea></div>
      <div id="bar" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="foo"></button>
    <button command="toggle-overscroll" commandfor="bar"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* container = GetElementById("container");
  PseudoElement* foo =
      GetElementById("foo")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  PseudoElement* bar =
      GetElementById("bar")->GetPseudoElement(kPseudoIdOverscrollAreaParent);

  // Scroll chains from the element, to the overscroll-area-parents, to the
  // root.
  HeapVector<Member<const ScrollPaintPropertyNode>> scroll_chain(
      {container->GetLayoutObject()
           ->FirstFragment()
           .PaintProperties()
           ->Scroll(),
       bar->GetLayoutObject()->FirstFragment().PaintProperties()->Scroll(),
       foo->GetLayoutObject()->FirstFragment().PaintProperties()->Scroll(),
       GetDocument().View()->GetPage()->GetVisualViewport().GetScrollNode()});
  for (auto [child, parent] : std::views::pairwise(scroll_chain)) {
    EXPECT_EQ(child->Parent(), parent);
  }

  // In non-overlay, translation should be chained through the
  // overscroll-area-parents.
  const ObjectPaintProperties* container_props =
      container->GetLayoutObject()->FirstFragment().PaintProperties();
  const ObjectPaintProperties* bar_props =
      bar->GetLayoutObject()->FirstFragment().PaintProperties();
  const ObjectPaintProperties* foo_props =
      foo->GetLayoutObject()->FirstFragment().PaintProperties();

  HeapVector<Member<const TransformPaintPropertyNodeOrAlias>>
      overlay_transform_chain({
          container_props->ScrollTranslation(),
          container_props->ContentTranslation(),
          bar_props->ScrollTranslation(),
          bar_props->ContentTranslation(),
          bar_props->PaintOffsetTranslation(),
          foo_props->ScrollTranslation(),
          foo_props->PaintOffsetTranslation(),
          container_props->PaintOffsetTranslation(),
      });
  for (auto [child, parent] : std::views::pairwise(overlay_transform_chain)) {
    EXPECT_EQ(child->UnaliasedParent(), parent);
  }

  // Clip follows the scroll tree hierarchy
  HeapVector<Member<const ClipPaintPropertyNode>> overlay_clip_chain(
      {container->GetLayoutObject()
           ->FirstFragment()
           .PaintProperties()
           ->OverflowClip(),
       bar->GetLayoutObject()
           ->FirstFragment()
           .PaintProperties()
           ->OverflowClip(),
       foo->GetLayoutObject()
           ->FirstFragment()
           .PaintProperties()
           ->OverflowClip()});
  HeapVector<Member<const TransformPaintPropertyNode>> overlay_clip_transform(
      {container->GetLayoutObject()
           ->FirstFragment()
           .PaintProperties()
           ->ContentTranslation(),
       bar->GetLayoutObject()
           ->FirstFragment()
           .PaintProperties()
           ->ContentTranslation(),
       foo->GetLayoutObject()
           ->FirstFragment()
           .PaintProperties()
           ->PaintOffsetTranslation()});
  for (wtf_size_t i = 1; i < overlay_clip_chain.size(); ++i) {
    const ClipPaintPropertyNode* parent = overlay_clip_chain[i];
    EXPECT_EQ(&overlay_clip_chain[i]->LocalTransformSpace(),
              overlay_clip_transform[i]);
    if (i > 0) {
      const ClipPaintPropertyNode* child = overlay_clip_chain[i - 1];
      EXPECT_EQ(child->UnaliasedParent(), parent);
    }
  }
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollRootScrollerPropertyTrees) {
  GetDocument().body()->SetAttributeWithoutValidation(
      html_names::kOverscrollcontainerAttr, g_empty_atom);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="foo" overscrollarea></div>
    <div id="bar" overscrollarea></div>
    <button command="toggle-overscroll" commandfor="foo"></button>
    <button command="toggle-overscroll" commandfor="bar"></button>
    <div style="height: 2000px"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* body = GetDocument().body();
  PseudoElement* foo =
      GetElementById("foo")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  PseudoElement* bar =
      GetElementById("bar")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(foo);
  ASSERT_TRUE(bar);

  const ObjectPaintProperties* view_props =
      GetDocument().GetLayoutView()->FirstFragment().PaintProperties();
  const ObjectPaintProperties* body_props =
      body->GetLayoutObject()->FirstFragment().PaintProperties();
  const ObjectPaintProperties* bar_props =
      bar->GetLayoutObject()->FirstFragment().PaintProperties();
  const ObjectPaintProperties* foo_props =
      foo->GetLayoutObject()->FirstFragment().PaintProperties();

  // Scroll chains from body, to the root scroller (LayoutView), to the
  // overscroll-area-parents, to the visual viewport.
  HeapVector<Member<const ScrollPaintPropertyNode>> scroll_chain(
      {body_props->Scroll(), view_props->Scroll(), bar_props->Scroll(),
       foo_props->Scroll(),
       GetDocument().View()->GetPage()->GetVisualViewport().GetScrollNode()});
  for (wtf_size_t i = 1; i < scroll_chain.size(); ++i) {
    const ScrollPaintPropertyNode* child = scroll_chain[i - 1];
    const ScrollPaintPropertyNode* parent = scroll_chain[i];
    EXPECT_EQ(child->Parent(), parent);
  }

  // The overscroll-area-parents of body are fixed to the viewport, above the
  // root scroller's ScrollTranslation. In non-overlay, the root scroller's
  // ScrollTranslation, i.e. the whole document, is chained through them.
  HeapVector<Member<const TransformPaintPropertyNodeOrAlias>> transform_chain({
      body_props->ScrollTranslation(),
      body_props->ContentTranslation(),
      body_props->PaintOffsetTranslation(),
      view_props->ScrollTranslation(),
      bar_props->ScrollTranslation(),
      bar_props->ContentTranslation(),
      bar_props->PaintOffsetTranslation(),
      foo_props->ScrollTranslation(),
      foo_props->PaintOffsetTranslation(),
      view_props->PaintOffsetTranslation(),
  });
  for (wtf_size_t i = 1; i < transform_chain.size(); ++i) {
    const TransformPaintPropertyNodeOrAlias* child = transform_chain[i - 1];
    const TransformPaintPropertyNodeOrAlias* parent = transform_chain[i];
    EXPECT_EQ(child->UnaliasedParent(), parent);
  }
  // The root scroller is not their scroll parent, since it is below them.
  EXPECT_FALSE(
      foo_props->PaintOffsetTranslation()->ScrollParentScrollTranslation());
  EXPECT_FALSE(
      bar_props->PaintOffsetTranslation()->ScrollParentScrollTranslation());

  // The root scroller's OverflowClip doesn't move with the document, so it
  // clips body and the overscroll-area-parents without being reparented.
  HeapVector<Member<const ClipPaintPropertyNode>> clips(
      {body_props->OverflowClip(), bar_props->OverflowClip(),
       foo_props->OverflowClip()});
  HeapVector<Member<const TransformPaintPropertyNode>> clip_transforms(
      {body_props->ContentTranslation(), bar_props->ContentTranslation(),
       foo_props->PaintOffsetTranslation()});
  for (wtf_size_t i = 0; i < clips.size(); ++i) {
    EXPECT_EQ(&clips[i]->LocalTransformSpace(), clip_transforms[i]);
    EXPECT_EQ(clips[i]->UnaliasedParent(), view_props->OverflowClip());
  }
  EXPECT_EQ(&view_props->OverflowClip()->LocalTransformSpace(),
            view_props->PaintOffsetTranslation());
}

// The overscroll-area-parents of an overlay body are fixed to the viewport, as
// siblings of the root scroller's ScrollTranslation.
TEST_F(OverscrollAreaTrackerPageTest,
       OverscrollRootScrollerOverlayPropertyTrees) {
  GetDocument().body()->SetAttributeWithoutValidation(
      html_names::kOverscrollcontainerAttr, g_empty_atom);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { overscroll-container-type: overlay; }
    </style>
    <div id="foo" overscrollarea></div>
    <div id="bar" overscrollarea></div>
    <button command="toggle-overscroll" commandfor="foo"></button>
    <button command="toggle-overscroll" commandfor="bar"></button>
    <div style="height: 2000px"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* body = GetDocument().body();
  PseudoElement* foo =
      GetElementById("foo")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  PseudoElement* bar =
      GetElementById("bar")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(foo);
  ASSERT_TRUE(bar);

  const ObjectPaintProperties* view_props =
      GetDocument().GetLayoutView()->FirstFragment().PaintProperties();
  const ObjectPaintProperties* body_props =
      body->GetLayoutObject()->FirstFragment().PaintProperties();
  const ObjectPaintProperties* bar_props =
      bar->GetLayoutObject()->FirstFragment().PaintProperties();
  const ObjectPaintProperties* foo_props =
      foo->GetLayoutObject()->FirstFragment().PaintProperties();

  HeapVector<Member<const ScrollPaintPropertyNode>> scroll_chain(
      {body_props->Scroll(), view_props->Scroll(), bar_props->Scroll(),
       foo_props->Scroll(),
       GetDocument().View()->GetPage()->GetVisualViewport().GetScrollNode()});
  for (wtf_size_t i = 1; i < scroll_chain.size(); ++i) {
    EXPECT_EQ(scroll_chain[i - 1]->Parent(), scroll_chain[i]);
  }

  EXPECT_EQ(view_props->ScrollTranslation()->UnaliasedParent(),
            view_props->PaintOffsetTranslation());
  EXPECT_EQ(body_props->PaintOffsetTranslation()->UnaliasedParent(),
            view_props->ScrollTranslation());
  for (const ObjectPaintProperties* area_parent_props :
       {foo_props, bar_props}) {
    EXPECT_EQ(area_parent_props->PaintOffsetTranslation()->UnaliasedParent(),
              view_props->PaintOffsetTranslation());
    EXPECT_EQ(area_parent_props->OverflowClip()->UnaliasedParent(),
              view_props->OverflowClip());
  }
}

// The overscroll-area-parents of body are sized and positioned like
// fixed-position elements, so they open into the viewport however far the
// document is scrolled.
TEST_F(OverscrollAreaTrackerPageTest, BodyOverscrollAreaParentsFixedToView) {
  GetDocument().body()->SetAttributeWithoutValidation(
      html_names::kOverscrollcontainerAttr, g_empty_atom);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #menu { width: 100px; height: 100%; right: 100%; }
    </style>
    <div id="menu" overscrollarea></div>
    <button command="toggle-overscroll" commandfor="menu"></button>
    <div id="content" style="height: 2000px"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  LayoutView* view = GetDocument().GetLayoutView();
  const LayoutBox* body_box = GetDocument().body()->GetLayoutBox();
  ASSERT_TRUE(body_box->IsOverscrollContainer());
  EXPECT_FALSE(body_box->ShouldApplyLayoutContainment());
  EXPECT_FALSE(body_box->CanContainFixedPositionObjects());
  EXPECT_EQ(GetDocument().ViewportDefiningElement(), GetDocument().body());

  Element* menu = GetElementById("menu");
  const LayoutObject* area_parent =
      menu->GetPseudoElement(kPseudoIdOverscrollAreaParent)->GetLayoutObject();
  ASSERT_TRUE(area_parent);
  EXPECT_TRUE(area_parent->IsFixedPositioned());
  EXPECT_EQ(area_parent->Container(), view);

  const double viewport_height = GetDocument().domWindow()->innerHeight();
  DOMRect* rect = menu->GetBoundingClientRect();
  EXPECT_EQ(rect->right(), 0);
  EXPECT_EQ(rect->top(), 0);
  EXPECT_EQ(rect->height(), viewport_height);

  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, 500), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(GetDocument().domWindow()->scrollY(), 500);
  rect = menu->GetBoundingClientRect();
  EXPECT_EQ(rect->right(), 0);
  EXPECT_EQ(rect->top(), 0);
  EXPECT_EQ(rect->height(), viewport_height);

  // Non-body overscroll containers force layout containment, so they contain
  // their overscroll-area-parents.
  GetElementById("content")->SetAttributeWithoutValidation(
      html_names::kOverscrollcontainerAttr, g_empty_atom);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(GetElementById("content")
                  ->GetLayoutObject()
                  ->ShouldApplyLayoutContainment());
  EXPECT_TRUE(GetElementById("content")
                  ->GetLayoutObject()
                  ->CanContainFixedPositionObjects());

  // When <body> propagates its overflow to the viewport (<html> has visible
  // overflow), the root scroller still scrolls it, so layout containment is not
  // forced and OverscrollAreasReparentView() stays true.
  GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kOverflow,
                                               "auto");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(
      GetDocument().body()->GetLayoutObject()->OverscrollAreasReparentView());
  EXPECT_FALSE(
      GetDocument().body()->GetLayoutObject()->ShouldApplyLayoutContainment());
  EXPECT_FALSE(GetDocument()
                   .body()
                   ->GetLayoutObject()
                   ->CanContainFixedPositionObjects());

  // When <html> also has non-visible overflow, <body> becomes its own scroll
  // container rather than delegating to the viewport, so it forces layout
  // containment and contains its overscroll-area-parents.
  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kOverflow, "auto");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetDocument().body()->GetLayoutObject()->OverscrollAreasReparentView());
  EXPECT_TRUE(
      GetDocument().body()->GetLayoutObject()->ShouldApplyLayoutContainment());
  EXPECT_TRUE(GetDocument()
                  .body()
                  ->GetLayoutObject()
                  ->CanContainFixedPositionObjects());
  EXPECT_EQ(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Container(),
            GetDocument().body()->GetLayoutObject());

  // Restoring <html>'s visible overflow returns <body> to root-scrolled mode.
  GetDocument().documentElement()->RemoveInlineStyleProperty(
      CSSPropertyID::kOverflow);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(
      GetDocument().body()->GetLayoutObject()->OverscrollAreasReparentView());
  EXPECT_FALSE(
      GetDocument().body()->GetLayoutObject()->ShouldApplyLayoutContainment());
  EXPECT_EQ(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Container(),
            view);

  // A fixed-positioned <body> is not moved by the root scroller, so it also
  // forces layout containment and contains its overscroll-area-parents.
  GetDocument().body()->RemoveInlineStyleProperty(CSSPropertyID::kOverflow);
  GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kPosition,
                                               "fixed");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetDocument().body()->GetLayoutObject()->OverscrollAreasReparentView());
  EXPECT_TRUE(
      GetDocument().body()->GetLayoutObject()->ShouldApplyLayoutContainment());
  EXPECT_TRUE(GetDocument()
                  .body()
                  ->GetLayoutObject()
                  ->CanContainFixedPositionObjects());
  EXPECT_EQ(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Container(),
            GetDocument().body()->GetLayoutObject());

  // Author `contain: layout` on a non-scrollable <body> prevents it from
  // propagating overflow to the viewport and contains its
  // overscroll-area-parents on <body>.
  GetDocument().body()->RemoveInlineStyleProperty(CSSPropertyID::kPosition);
  GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kContain,
                                               "layout");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      GetDocument().body()->GetLayoutObject()->OverscrollAreasReparentView());
  EXPECT_TRUE(
      GetDocument().body()->GetLayoutObject()->ShouldApplyLayoutContainment());
  EXPECT_TRUE(GetDocument()
                  .body()
                  ->GetLayoutObject()
                  ->CanContainFixedPositionObjects());
  EXPECT_EQ(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Container(),
            GetDocument().body()->GetLayoutObject());

  // When an ancestor (<html>) establishes a fixed-position containing block,
  // body's overscroll-area-parents are contained by <html> without creating a
  // clip or transform cycle.
  GetDocument().body()->RemoveInlineStyleProperty(CSSPropertyID::kContain);
  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kTransform, "translateX(0)");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->Container(),
            GetDocument().documentElement()->GetLayoutObject());
}

// Mixing inline and block children in <body overscrollcontainer> wraps the
// out-of-flow ::-internal-overscroll-area-parent in an anonymous block while
// its ContainingBox() is LayoutView; verify coordinate mapping and paint
// property updates still resolve <body> as its overscroll container.
TEST_F(OverscrollAreaTrackerPageTest,
       BodyOverscrollAreaParentWithMixedInlineAndBlockChildren) {
  GetDocument().body()->SetAttributeWithoutValidation(
      html_names::kOverscrollcontainerAttr, g_empty_atom);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .area { width: 100px; height: 100px; right: 100%; }
    </style>
    Inline text before block child
    <div id="first" class="area" overscrollarea></div>
    <div id="second" class="area" overscrollarea></div>
    <button id="btn1" command="toggle-overscroll" commandfor="first"></button>
    <button id="btn2" command="toggle-overscroll" commandfor="second"></button>
    <div style="height: 2000px">Block child</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  LayoutObject* first_parent =
      GetElementById("first")
          ->GetPseudoElement(kPseudoIdOverscrollAreaParent)
          ->GetLayoutObject();
  LayoutObject* second_parent =
      GetElementById("second")
          ->GetPseudoElement(kPseudoIdOverscrollAreaParent)
          ->GetLayoutObject();
  ASSERT_TRUE(first_parent);
  ASSERT_TRUE(second_parent);
  EXPECT_TRUE(first_parent->Parent()->IsAnonymous());
  EXPECT_EQ(first_parent->ContainingBox(), GetDocument().GetLayoutView());

  To<LayoutBox>(first_parent)
      ->GetScrollableArea()
      ->SetScrollOffset(ScrollOffset(-100, 0),
                        mojom::blink::ScrollType::kProgrammatic,
                        cc::ScrollSourceType::kNone);
  second_parent->SetNeedsPaintPropertyUpdate();
  UpdateAllLifecyclePhasesForTest();

  // Opening the first non-overlay area shifts the second area by 100px.
  EXPECT_EQ(GetElementById("second")->GetBoundingClientRect()->left(), 0);

  // When <html> has non-visible overflow, <body> forces layout containment and
  // becomes the containing block of its overscroll-area-parents; verify the
  // second area's offset is still shifted once (not double-counted).
  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kOverflow, "auto");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(second_parent->ContainingBox(),
            GetDocument().body()->GetLayoutBox());
  To<LayoutBox>(first_parent)
      ->GetScrollableArea()
      ->SetScrollOffset(ScrollOffset(-100, 0),
                        mojom::blink::ScrollType::kProgrammatic,
                        cc::ScrollSourceType::kNone);
  second_parent->SetNeedsPaintPropertyUpdate();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetElementById("second")->GetBoundingClientRect()->left(),
            GetDocument().body()->GetBoundingClientRect()->left());
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollOverlayPropertyTrees) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        overflow: auto;
      }
    </style>
    <div id="container" overscrollcontainer style="overscroll-container-type: overlay">
      <div id="foo" overscrollarea></div>
      <div id="bar" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="foo"></button>
    <button command="toggle-overscroll" commandfor="bar"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* container = GetElementById("container");
  PseudoElement* foo =
      GetElementById("foo")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  PseudoElement* bar =
      GetElementById("bar")->GetPseudoElement(kPseudoIdOverscrollAreaParent);

  // ::-internal-overscroll-area-parent skips the scrollers scroll translation.
  for (auto* pseudo_element : {foo, bar}) {
    EXPECT_EQ(pseudo_element->GetLayoutObject()
                  ->FirstFragment()
                  .PaintProperties()
                  ->PaintOffsetTranslation()
                  ->Parent(),
              container->GetLayoutObject()
                  ->FirstFragment()
                  .PaintProperties()
                  ->PaintOffsetTranslation());
  }

  // Scroll chains from the element, to the overscroll-area-parents, to the
  // root.
  HeapVector<Member<const ScrollPaintPropertyNode>> scroll_chain(
      {container->GetLayoutObject()
           ->FirstFragment()
           .PaintProperties()
           ->Scroll(),
       bar->GetLayoutObject()->FirstFragment().PaintProperties()->Scroll(),
       foo->GetLayoutObject()->FirstFragment().PaintProperties()->Scroll(),
       GetDocument().View()->GetPage()->GetVisualViewport().GetScrollNode()});
  for (auto [child, parent] : std::views::pairwise(scroll_chain)) {
    EXPECT_EQ(child->Parent(), parent);
  }
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollPropertyTreeInvalidation) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        overflow: auto;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="foo" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="foo"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* container = GetElementById("container");

  // A content translation is generated for the first fragment.
  EXPECT_TRUE(container->GetLayoutObject()
                  ->FirstFragment()
                  .PaintProperties()
                  ->ContentTranslation());

  // Removing the overscroll container attribute removes this content
  // translation node.
  container->removeAttribute(html_names::kOverscrollcontainerAttr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(container->GetLayoutObject()
                   ->FirstFragment()
                   .PaintProperties()
                   ->ContentTranslation());
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollPseudoElementStyles) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .scroller {
        overflow: auto;
      }
      .custom-scroll {
        scroll-axis-lock: none;
        scroll-behavior: smooth;
      }
    </style>
    <div id="scroller1" class="scroller" overscrollcontainer>
      <div id="foo" overscrollarea></div>
    </div>
    <div id="scroller2" class="scroller" overscrollcontainer>
      <div id="bar" class="custom-scroll" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="foo"></button>
    <button command="toggle-overscroll" commandfor="bar"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  PseudoElement* overscroll_parent_foo =
      GetElementById("foo")->GetPseudoElement(kPseudoIdOverscrollAreaParent);

  ASSERT_TRUE(overscroll_parent_foo);

  // Computed style of the overscroll area parent pseudo-elements
  EXPECT_EQ(EOverflow::kAuto,
            overscroll_parent_foo->GetComputedStyle()->OverflowX());
  EXPECT_EQ(EOverflow::kAuto,
            overscroll_parent_foo->GetComputedStyle()->OverflowY());
  EXPECT_EQ(EScrollbarWidth::kNone,
            overscroll_parent_foo->GetComputedStyle()->ScrollbarWidth());
  EXPECT_EQ(EScrollAxisLock::kAuto,
            overscroll_parent_foo->GetComputedStyle()->ScrollAxisLock());
  EXPECT_EQ(mojom::ScrollBehavior::kAuto,
            overscroll_parent_foo->GetComputedStyle()->GetScrollBehavior());

  // Computed scroll-axis-lock and scroll-behavior inherit from the overscroll
  // area.
  PseudoElement* overscroll_parent_bar =
      GetElementById("bar")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  EXPECT_EQ(EScrollAxisLock::kNone,
            overscroll_parent_bar->GetComputedStyle()->ScrollAxisLock());
  EXPECT_EQ(mojom::ScrollBehavior::kSmooth,
            overscroll_parent_bar->GetComputedStyle()->GetScrollBehavior());
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollContainerWithElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container, #menu {
        width: 200px;
        height: 200px;
      }
      #menu {
        right: 200px; /* Positioned to the left */
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
      <div id="content"></div>
    </div>
    <button id=button command="toggle-overscroll" commandfor="menu"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  ASSERT_TRUE(container);
  PseudoElement* overscroll_area_parent =
      GetElementById("menu")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  Element* menu = GetElementById("menu");
  Element* content = GetElementById("content");
  ASSERT_TRUE(overscroll_area_parent);
  ASSERT_TRUE(menu);
  ASSERT_TRUE(content);

  // We expect the following layout tree:
  // container
  //   overscroll-area-parent
  //     menu
  //   content
  EXPECT_EQ(menu->GetLayoutObject()->Parent(),
            overscroll_area_parent->GetLayoutObject());
  EXPECT_EQ(overscroll_area_parent->GetLayoutObject()->Parent(),
            container->GetLayoutObject());
  EXPECT_EQ(content->GetLayoutObject()->Parent(), container->GetLayoutObject());

  EXPECT_TRUE(container->GetLayoutObject()->IsOverscrollContainer());
  EXPECT_FALSE(container->GetLayoutObject()->IsOverscrollAreaParent());
  EXPECT_FALSE(
      overscroll_area_parent->GetLayoutObject()->IsOverscrollContainer());
  EXPECT_TRUE(
      overscroll_area_parent->GetLayoutObject()->IsOverscrollAreaParent());
  EXPECT_FALSE(menu->GetLayoutObject()->IsOverscrollContainer());
  EXPECT_FALSE(menu->GetLayoutObject()->IsOverscrollAreaParent());
  EXPECT_FALSE(content->GetLayoutObject()->IsOverscrollContainer());
  EXPECT_FALSE(content->GetLayoutObject()->IsOverscrollAreaParent());

  // We should have snap points for the menu and the initial area:
  const cc::SnapContainerData* snap_container_data =
      overscroll_area_parent->GetLayoutBox()
          ->GetScrollableArea()
          ->GetSnapContainerData();
  ASSERT_EQ(snap_container_data->size(), 2);
  const cc::SnapAreaData& parent_area_data = snap_container_data->at(0);
  EXPECT_EQ(
      parent_area_data.element_id,
      CompositorElementIdFromDOMNodeId(overscroll_area_parent->GetDomNodeId()));
  // The snap area coordinates are relative to the top-left of the scrollable
  // overflow, placing the origin scroll position at (200, 0).
  ASSERT_EQ(parent_area_data.rect, gfx::RectF(200, 0, 200, 200));
  const cc::SnapAreaData& child_data = snap_container_data->at(1);
  EXPECT_EQ(child_data.element_id,
            CompositorElementIdFromDOMNodeId(menu->GetDomNodeId()));
  ASSERT_EQ(child_data.rect, gfx::RectF(0, 0, 200, 200));

  cc::TargetSnapAreaElementIds target_ids =
      snap_container_data->GetTargetSnapAreaElementIds();
  EXPECT_EQ(target_ids.x, parent_area_data.element_id);
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollAreaChangingOrigin) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container, #menu, #menu2 {
        width: 200px;
        height: 200px;
        background: white;
      }
      #menu, #menu2 {
        right: 200px; /* Positioned to the left */
        background: gray;
      }
      .right {
        right: auto;
        left: 200px;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div class="right" id="menu" overscrollarea></div>
      <div id="menu2" overscrollarea></div>
      <div id="content"></div>
    </div>
    <button id=button command="toggle-overscroll" commandfor="menu"></button>
    <button id=button command="toggle-overscroll" commandfor="menu2"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  Element* menu = GetElementById("menu");
  Element* menu2 = GetElementById("menu2");
  ASSERT_TRUE(container);
  ASSERT_TRUE(menu);
  ASSERT_TRUE(menu2);
  // Initially we require a 200px translation to offset the left-aligned menu
  // on the content.
  ASSERT_EQ(container->GetLayoutObject()
                ->FirstFragment()
                .PaintProperties()
                ->ContentTranslation()
                ->Get2dTranslation()
                .x(),
            200);
  ASSERT_EQ(menu2->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->FirstFragment()
                .PaintProperties()
                ->ContentTranslation()
                ->Get2dTranslation()
                .x(),
            0);

  menu->classList().Remove(AtomicString("right"));
  UpdateAllLifecyclePhasesForTest();
  // Need 200px offset for both menus.
  ASSERT_EQ(container->GetLayoutObject()
                ->FirstFragment()
                .PaintProperties()
                ->ContentTranslation()
                ->Get2dTranslation()
                .x(),
            200);
  ASSERT_EQ(menu2->GetPseudoElement(kPseudoIdOverscrollAreaParent)
                ->GetLayoutObject()
                ->FirstFragment()
                .PaintProperties()
                ->ContentTranslation()
                ->Get2dTranslation()
                .x(),
            200);

  menu2->classList().Add(AtomicString("right"));
  UpdateAllLifecyclePhasesForTest();
  // When the menu is right aligned we should reset the translation to 0.
  ASSERT_EQ(container->GetLayoutObject()
                ->FirstFragment()
                .PaintProperties()
                ->ContentTranslation()
                ->Get2dTranslation()
                .x(),
            0);

  // Remove the menus one at a time.
  menu2->remove();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(container->GetLayoutObject()
                ->FirstFragment()
                .PaintProperties()
                ->ContentTranslation()
                ->Get2dTranslation()
                .x(),
            200);

  menu->remove();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(container->GetLayoutObject()
                ->FirstFragment()
                .PaintProperties()
                ->ContentTranslation(),
            nullptr);
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollContainerStyleOnText) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="container" overscrollcontainer>
      aa
      <span></span>
      bb
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  EXPECT_TRUE(container->GetLayoutObject()->IsOverscrollContainer());
  for (auto* child = container->GetLayoutObject()->SlowFirstChild(); child;
       child = child->NextSibling()) {
    EXPECT_FALSE(child->IsOverscrollContainer()) << child->DebugName();
  }
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollContainerNegativeScroll) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        width: 200px;
        height: 200px;
      }
      #largeoverscrollarea {
        width: 200%;
        height: 200%;
        /* Overscrolls by 50% / 100px on all sides. */
        left: -50%;
        top: -50%;
      }
      #content {
        height: 100%;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="largeoverscrollarea" overscrollarea></div>
      <div id="content"></div>
    </div>
    <button id=button command="toggle-overscroll"
        commandfor="largeoverscrollarea"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  ASSERT_TRUE(container);
  PseudoElement* overscroll_area_parent =
      GetElementById("largeoverscrollarea")
          ->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  Element* content = GetElementById("content");
  ASSERT_TRUE(overscroll_area_parent);
  ASSERT_TRUE(content);

  PaintLayerScrollableArea* overscrollable_area =
      overscroll_area_parent->GetLayoutBox()->GetScrollableArea();

  // We should be able to overscroll in any direction.
  ASSERT_TRUE(overscrollable_area);
  ASSERT_EQ(overscrollable_area->MinimumScrollOffset().x(), -100);
  ASSERT_EQ(overscrollable_area->MinimumScrollOffset().y(), -100);
  ASSERT_EQ(overscrollable_area->MaximumScrollOffset().x(), 100);
  ASSERT_EQ(overscrollable_area->MaximumScrollOffset().y(), 100);

  // Scrolling to this area pushes the main content.
  overscroll_area_parent->scrollToForTesting(-100, -100);
  UpdateAllLifecyclePhasesForTest();
  DOMRect* content_rect = content->GetBoundingClientRect();
  DOMRect* container_rect = container->GetBoundingClientRect();
  ASSERT_TRUE(content_rect);
  ASSERT_EQ(content_rect->x(), container_rect->x() + 100);
  ASSERT_EQ(content_rect->y(), container_rect->y() + 100);

  // With the content scrolled to (100, 100), a click at (50, 50)
  // should only hit the outer area.
  //    -----------------------
  //   | #largeoverscrollarea  |
  //   |   X <- (50, 50)       |
  //   |          -------------|
  //   |         |  #content   |
  //   |         |             |
  //    -----------------------
  HeapVector<Member<Element>> elements_from_point =
      GetDocument().ElementsFromPoint(container_rect->x() + 50,
                                      container_rect->y() + 50);
  ASSERT_EQ(elements_from_point[0], GetElementById("largeoverscrollarea"));
  ASSERT_EQ(elements_from_point[1], container);
}

TEST_P(OverscrollAreaTrackerPageTest,
       OverscrollContainerWithElementInvalidationChecks) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container, #menu {
        width: 200px;
        height: 200px;
      }
      #menu {
        right: 200px;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
      <div id="content"></div>
    </div>
    <button id=button command="toggle-overscroll" commandfor="menu"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  {
    Element* container = GetElementById("container");
    ASSERT_TRUE(container);
    PseudoElement* overscroll_area_parent =
        GetElementById("menu")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
    Element* menu = GetElementById("menu");
    Element* content = GetElementById("content");
    ASSERT_TRUE(overscroll_area_parent);
    ASSERT_TRUE(menu);
    ASSERT_TRUE(content);
  }

  ASSERT_LE(GetParam(), 2);
  switch (GetParam()) {
    case 0:
      GetElementById("button")->remove();
      break;
    case 1:
      GetElementById("button")->SetAttributeWithoutValidation(
          html_names::kCommandAttr, AtomicString("toggle-foo"));
      break;
    case 2:
      GetElementById("button")->removeAttribute(html_names::kCommandAttr);
      break;
  }

  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  ASSERT_TRUE(container);
  PseudoElement* overscroll_area_parent =
      GetElementById("menu")->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  Element* menu = GetElementById("menu");
  Element* content = GetElementById("content");

  EXPECT_FALSE(overscroll_area_parent);
  EXPECT_TRUE(menu);
  EXPECT_TRUE(content);
}

TEST_F(OverscrollAreaTrackerTest,
       DisplayContentsContainerNoPseudoLayoutObject) {
  SetInnerHTML(R"HTML(
    <div id="parent">
      <div id="container" style="display: contents;" overscrollcontainer>
        <div id="menu" overscrollarea></div>
      </div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* parent = GetDocument().getElementById(AtomicString("parent"));
  Element* container = GetDocument().getElementById(AtomicString("container"));
  Element* menu = GetDocument().getElementById(AtomicString("menu"));

  ASSERT_TRUE(parent);
  ASSERT_TRUE(container);
  ASSERT_TRUE(menu);

  // Container has no layout object because of display: contents.
  EXPECT_FALSE(container->GetLayoutObject());

  // Menu's pseudo-element ::-internal-overscroll-area-parent exists.
  PseudoElement* overscroll_area_parent =
      menu->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(overscroll_area_parent);

  // But the pseudo-element has no layout object because container has no box.
  EXPECT_FALSE(overscroll_area_parent->GetLayoutObject());

  // Menu itself (originating element) is attached correctly to the parent's
  // layout object.
  LayoutObject* menu_layout = menu->GetLayoutObject();
  ASSERT_TRUE(menu_layout);
  EXPECT_EQ(menu_layout->Parent(), parent->GetLayoutObject());
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollContainerTypeNone) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        overflow: auto;
        overscroll-container-type: none;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="foo" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="foo"></button>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* container = GetElementById("container");
  Element* foo = GetElementById("foo");

  EXPECT_FALSE(container->GetLayoutObject()->IsOverscrollContainer());
  EXPECT_FALSE(foo->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  EXPECT_FALSE(container->GetOverscrollAreaTracker());

  container->SetInlineStyleProperty(CSSPropertyID::kOverscrollContainerType,
                                    "auto");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(container->GetLayoutObject()->IsOverscrollContainer());
  EXPECT_TRUE(foo->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  EXPECT_TRUE(container->GetOverscrollAreaTracker());

  container->SetInlineStyleProperty(CSSPropertyID::kOverscrollContainerType,
                                    "none");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(container->GetLayoutObject()->IsOverscrollContainer());
  EXPECT_FALSE(foo->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  EXPECT_TRUE(
      container->GetOverscrollAreaTracker()->DOMSortedElements().empty());
}

TEST_F(OverscrollAreaTrackerPageTest, StyleRecalcContextContainerChild) {
  SetBodyInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="area" overscrollarea>
        <div id="grandchild"></div>
      </div>
    </div>
    <button command="toggle-overscroll" commandfor="area"></button>
  )HTML");
  Element* container = GetElementById("container");
  Element* area = GetElementById("area");
  Element* grandchild = GetElementById("grandchild");

  EXPECT_FALSE(StyleRecalcContext::FromAncestors(*container)
                   .is_overscroll_container_child);
  EXPECT_TRUE(
      StyleRecalcContext::FromAncestors(*area).is_overscroll_container_child);
  EXPECT_FALSE(StyleRecalcContext::FromAncestors(*grandchild)
                   .is_overscroll_container_child);
  EXPECT_FALSE(StyleRecalcContext::FromParentContext(
                   StyleRecalcContext::FromAncestors(*area), *area)
                   .is_overscroll_container_child);

  // The area of a former container still needs to be unregistered.
  container->SetInlineStyleProperty(CSSPropertyID::kOverscrollContainerType,
                                    "none");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(area->IsValidOverscrollArea());
  EXPECT_TRUE(
      StyleRecalcContext::FromAncestors(*area).is_overscroll_container_child);
}

// The UA style sheet unconditionally sets -internal-overscroll-container on
// [overscrollcontainer]. Verify that when the feature is disabled for a
// document, neither overscroll container style/containment nor area
// registration or area style adjustment takes effect.
TEST_F(OverscrollAreaTrackerPageTest,
       StyleRecalcContextContainerChildFeatureDisabled) {
  ScopedOverscrollAreasForTest disabled(false);
  SetBodyInnerHTML(R"HTML(
    <style>#area::backdrop { display: block; }</style>
    <div id="container" overscrollcontainer>
      <div id="area" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="area"></button>
  )HTML");
  Element* container = GetElementById("container");
  Element* area = GetElementById("area");

  EXPECT_EQ(container->GetComputedStyle()->EffectiveOverscrollContainerType(),
            EOverscrollContainerType::kNone);
  EXPECT_FALSE(container->GetComputedStyle()->ContainsLayout());
  EXPECT_FALSE(container->GetLayoutObject()->IsOverscrollContainer());

  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*area).is_overscroll_container_child);
  EXPECT_FALSE(area->IsValidOverscrollArea());
  EXPECT_EQ(area->GetComputedStyle()->GetPosition(), EPosition::kStatic);
  EXPECT_FALSE(area->GetComputedStyle()->IsInert());
  EXPECT_FALSE(container->GetOverscrollAreaTracker());
  EXPECT_FALSE(area->GetPseudoElement(kPseudoIdBackdrop));
}

// Verify MatchedPropertiesCache does not reuse post-adjustment
// [overscrollcontainer] or [overscrollarea] styles across runtime feature /
// Origin Trial state changes within the same document.
TEST_F(OverscrollAreaTrackerPageTest,
       FeatureToggleDoesNotReuseCachedContainerOrAreaStyle) {
  static constexpr char kMarkup[] = R"HTML(
    <div id="container" overscrollcontainer>
      <div id="area" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="area"></button>
  )HTML";

  {
    ScopedOverscrollAreasForTest disabled(false);
    SetBodyInnerHTML(kMarkup);
    Element* container = GetElementById("container");
    Element* area = GetElementById("area");
    EXPECT_EQ(container->GetComputedStyle()->EffectiveOverscrollContainerType(),
              EOverscrollContainerType::kNone);
    EXPECT_FALSE(container->GetComputedStyle()->ContainsLayout());
    EXPECT_FALSE(area->IsValidOverscrollArea());
    EXPECT_EQ(area->GetComputedStyle()->GetPosition(), EPosition::kStatic);
    EXPECT_FALSE(area->GetComputedStyle()->IsInert());
  }

  SetBodyInnerHTML(kMarkup);
  {
    Element* container = GetElementById("container");
    Element* area = GetElementById("area");
    EXPECT_EQ(container->GetComputedStyle()->EffectiveOverscrollContainerType(),
              EOverscrollContainerType::kAuto);
    EXPECT_TRUE(container->GetComputedStyle()->ContainsLayout());
    EXPECT_TRUE(area->IsValidOverscrollArea());
    EXPECT_EQ(area->GetComputedStyle()->GetPosition(), EPosition::kAbsolute);
    EXPECT_TRUE(area->GetComputedStyle()->IsInert());
  }

  SetBodyInnerHTML("");
  {
    ScopedOverscrollAreasForTest disabled(false);
    SetBodyInnerHTML(kMarkup);
    Element* container = GetElementById("container");
    Element* area = GetElementById("area");
    EXPECT_EQ(container->GetComputedStyle()->EffectiveOverscrollContainerType(),
              EOverscrollContainerType::kNone);
    EXPECT_FALSE(container->GetComputedStyle()->ContainsLayout());
    EXPECT_FALSE(area->IsValidOverscrollArea());
    EXPECT_EQ(area->GetComputedStyle()->GetPosition(), EPosition::kStatic);
    EXPECT_FALSE(area->GetComputedStyle()->IsInert());
  }
}

// When OverscrollAreas is enabled via Origin Trial, the UA style sheet was
// already parsed with the runtime flag disabled. Verify that the UA
// [overscrollcontainer] and ::backdrop rules (:overscroll-closed /
// :overscroll-open) are preserved and both container and area receive the
// expected styles.
TEST_F(OverscrollAreaTrackerPageTest,
       BackdropUAStyleWhenUASheetParsedWithFeatureDisabled) {
  CSSDefaultStyleSheets::TestingScope ua_style_sheets_scope;
  {
    ScopedOverscrollAreasForTest disabled(false);
    // Destroying TestingScope calls CSSDefaultStyleSheets::Reset() while the
    // feature flag is disabled.
    {
      CSSDefaultStyleSheets::TestingScope reset_with_feature_disabled;
    }

    SetBodyInnerHTML(R"HTML(
      <div id="probe_container" overscrollcontainer>
        <div id="probe_area" overscrollarea></div>
      </div>
      <button command="toggle-overscroll" commandfor="probe_area"></button>
    )HTML");
    Element* probe_container = GetElementById("probe_container");
    Element* probe_area = GetElementById("probe_area");
    EXPECT_EQ(
        probe_container->GetComputedStyle()->EffectiveOverscrollContainerType(),
        EOverscrollContainerType::kNone);
    EXPECT_FALSE(probe_container->GetComputedStyle()->ContainsLayout());
    EXPECT_FALSE(probe_area->IsValidOverscrollArea());
    EXPECT_EQ(probe_area->GetComputedStyle()->GetPosition(),
              EPosition::kStatic);
    EXPECT_FALSE(probe_area->GetComputedStyle()->IsInert());

    DummyExceptionStateForTesting closed_exception;
    GetDocument().QuerySelector(AtomicString(":overscroll-closed"),
                                closed_exception);
    EXPECT_TRUE(closed_exception.HadException());

    DummyExceptionStateForTesting open_exception;
    GetDocument().QuerySelector(AtomicString(":overscroll-open"),
                                open_exception);
    EXPECT_TRUE(open_exception.HadException());
  }

  SetBodyInnerHTML(R"HTML(
    <style>
      #container {
        width: 200px;
        height: 200px;
        overflow: auto;
      }
      #area {
        width: 100%;
        height: 100%;
        right: 100%;
      }
      #content {
        height: 600px;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="area" overscrollarea></div>
      <div id="content"></div>
    </div>
    <button command="toggle-overscroll" commandfor="area"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  Element* area = GetElementById("area");
  ASSERT_TRUE(container);
  ASSERT_TRUE(area);
  EXPECT_EQ(container->GetComputedStyle()->EffectiveOverscrollContainerType(),
            EOverscrollContainerType::kAuto);
  EXPECT_TRUE(container->GetComputedStyle()->ContainsLayout());
  EXPECT_TRUE(area->IsValidOverscrollArea());
  EXPECT_EQ(area->GetComputedStyle()->GetPosition(), EPosition::kAbsolute);
  EXPECT_TRUE(area->GetComputedStyle()->IsInert());
  EXPECT_FALSE(area->GetPseudoElement(kPseudoIdBackdrop));

  auto* tracker = container->GetOverscrollAreaTracker();
  ASSERT_TRUE(tracker);
  tracker->OpenArea(area);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(area->GetComputedStyle()->IsInert());
  PseudoElement* backdrop = area->GetPseudoElement(kPseudoIdBackdrop);
  ASSERT_TRUE(backdrop);
  EXPECT_EQ(backdrop->ComputedStyleRef().Display(), EDisplay::kBlock);
  EXPECT_EQ(backdrop->ComputedStyleRef().GetPosition(), EPosition::kAbsolute);
}

TEST_F(OverscrollAreaTrackerPageTest, OverscrollContainerSubtreeTracking) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="outside">
      <div id="container" overscrollcontainer>
        <div id="child">
          <div id="grandchild"></div>
        </div>
      </div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* outside = GetElementById("outside");
  Element* container = GetElementById("container");
  Element* child = GetElementById("child");
  Element* grandchild = GetElementById("grandchild");

  EXPECT_FALSE(outside->GetComputedStyle()->IsInOverscrollContainer());
  EXPECT_TRUE(container->GetComputedStyle()->IsInOverscrollContainer());
  EXPECT_TRUE(child->GetComputedStyle()->IsInOverscrollContainer());
  EXPECT_TRUE(grandchild->GetComputedStyle()->IsInOverscrollContainer());

  container->SetInlineStyleProperty(CSSPropertyID::kOverscrollContainerType,
                                    "none");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(outside->GetComputedStyle()->IsInOverscrollContainer());
  EXPECT_FALSE(container->GetComputedStyle()->IsInOverscrollContainer());
  EXPECT_FALSE(child->GetComputedStyle()->IsInOverscrollContainer());
  EXPECT_FALSE(grandchild->GetComputedStyle()->IsInOverscrollContainer());
}

TEST_F(OverscrollAreaTrackerPageTest, DisplayNoneAreaIsRegistered) {
  SetBodyInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="child"></div>
      <div id="menu" overscrollarea style="display: none"></div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>
  )HTML");
  Element* container = GetElementById("container");
  Element* menu = GetElementById("menu");
  EXPECT_EQ(menu->GetOverscrollContainer(), container);
  EXPECT_FALSE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));

  menu->RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
  UpdateAllLifecyclePhasesForTest();
  PseudoElement* area_parent =
      menu->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(area_parent);
  // Area parents are the first layout children of the container.
  EXPECT_EQ(container->GetLayoutObject()->SlowFirstChild(),
            area_parent->GetLayoutObject());
  EXPECT_EQ(menu->GetLayoutObject()->Parent(), area_parent->GetLayoutObject());

  menu->SetInlineStyleProperty(CSSPropertyID::kDisplay, "none");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(menu->GetOverscrollContainer(), container);
  EXPECT_FALSE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));
}

TEST_F(OverscrollAreaTrackerPageTest, AreaStyleReflectsRegistration) {
  SetBodyInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="menu"></div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>
  )HTML");
  Element* container = GetElementById("container");
  Element* menu = GetElementById("menu");

  menu->SetAttributeWithoutValidation(html_names::kOverscrollareaAttr,
                                      g_empty_atom);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(menu->GetOverscrollContainer(), container);
  EXPECT_EQ(menu->GetComputedStyle()->GetPosition(), EPosition::kAbsolute);
  EXPECT_TRUE(menu->GetComputedStyle()->IsInert());

  menu->removeAttribute(html_names::kOverscrollareaAttr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(menu->IsValidOverscrollArea());
  EXPECT_EQ(menu->GetComputedStyle()->GetPosition(), EPosition::kStatic);
  EXPECT_FALSE(menu->GetComputedStyle()->IsInert());
}

TEST_F(OverscrollAreaTrackerPageTest, AreaLeavingTopLayerIsRegistered) {
  SetBodyInnerHTML(R"HTML(
    <div id="container" overscrollcontainer>
      <div id="area" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="area"></button>
  )HTML");
  Element* container = GetElementById("container");
  Element* area = GetElementById("area");
  EXPECT_EQ(area->GetOverscrollContainer(), container);

  // Top layer elements can't be overscroll areas.
  LocalFrame::NotifyUserActivation(
      GetDocument().GetFrame(), mojom::UserActivationNotificationType::kTest);
  Fullscreen::RequestFullscreen(*area);
  Fullscreen::DidResolveEnterFullscreenRequest(GetDocument(),
                                               /*granted=*/true);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(area->IsInTopLayer());
  EXPECT_FALSE(area->IsValidOverscrollArea());

  Fullscreen::FullyExitFullscreen(GetDocument());
  Fullscreen::DidExitFullscreen(GetDocument());
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(area->IsInTopLayer());
  EXPECT_EQ(area->GetOverscrollContainer(), container);
}

TEST_F(OverscrollAreaTrackerPageTest, OpenOverscrollAreaLayoutDetach) {
  // The scroll offset of the ::-internal-overscroll-area-parent isn't restored
  // when its scroller is recreated, so an open area comes back closed after
  // any of these changes.
  enum class Change {
    kAreaDisplay,
    kContainerDisplay,
    kAncestorDisplay,
    kNewArea,
    kAreaDisplayNone,
    kContainerDisplayNone,
    kAncestorDisplayNone,
    kContainerReinsert,
    kInvokerRemove,
  };
  const char* kOpen =
      "matches=1 position=open green=1 area_inert=0 content_inert=1";
  const char* kClosed =
      "matches=0 position=closed green=0 area_inert=1 content_inert=0";
  const Change cases[] = {
      Change::kAreaDisplay,         Change::kContainerDisplay,
      Change::kAncestorDisplay,     Change::kNewArea,
      Change::kAreaDisplayNone,     Change::kContainerDisplayNone,
      Change::kAncestorDisplayNone, Change::kContainerReinsert,
      Change::kInvokerRemove,
  };
  for (Change change : cases) {
    SCOPED_TRACE(static_cast<int>(change));
    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
      <style>
        #container {
          width: 200px;
          height: 200px;
        }
        #area {
          width: 100%;
          height: 100%;
          right: 100%;
        }
        #area:overscroll-open {
          color: green;
        }
      </style>
      <div id="ancestor">
        <div id="container" overscrollcontainer>
          <div id="area" overscrollarea></div>
          <div id="content"></div>
        </div>
      </div>
      <button command="toggle-overscroll" commandfor="area"></button>
    )HTML");
    UpdateAllLifecyclePhasesForTest();

    Element* ancestor = GetElementById("ancestor");
    Element* container = GetElementById("container");
    Element* area = GetElementById("area");
    Element* content = GetElementById("content");
    auto state = [&]() -> std::string {
      std::string position = "none";
      if (area->GetLayoutObject()) {
        float area_left = area->GetBoundingClientRect()->left();
        float area_right = area->GetBoundingClientRect()->right();
        float container_left = container->GetBoundingClientRect()->left();
        position = area_left == container_left    ? "open"
                   : area_right == container_left ? "closed"
                                                  : "other";
      }
      bool green = area->GetComputedStyle()->VisitedDependentColor(
                       GetCSSPropertyColor()) == Color::FromRGB(0, 128, 0);
      return std::string("matches=") +
             (area->MatchesOverscrollOpen() ? "1" : "0") +
             " position=" + position + " green=" + (green ? "1" : "0") +
             " area_inert=" +
             (area->GetComputedStyle()->IsInert() ? "1" : "0") +
             " content_inert=" +
             (content->GetComputedStyle()->IsInert() ? "1" : "0");
    };

    container->GetOverscrollAreaTracker()->OpenArea(area);
    UpdateAllLifecyclePhasesForTest();
    ASSERT_EQ(state(), kOpen);

    switch (change) {
      case Change::kAreaDisplay:
        area->SetInlineStyleProperty(CSSPropertyID::kDisplay, "flow-root");
        break;
      case Change::kContainerDisplay:
        container->SetInlineStyleProperty(CSSPropertyID::kDisplay, "flow-root");
        break;
      case Change::kAncestorDisplay:
        ancestor->SetInlineStyleProperty(CSSPropertyID::kDisplay, "flow-root");
        break;
      case Change::kNewArea: {
        // Adding an overscroll area reattaches the container's layout tree.
        Element* new_area = GetDocument().CreateRawElement(html_names::kDivTag);
        new_area->setAttribute(html_names::kIdAttr, AtomicString("new-area"));
        new_area->setAttribute(html_names::kOverscrollareaAttr, g_empty_atom);
        container->AppendChild(new_area);
        Element* new_invoker =
            GetDocument().CreateRawElement(html_names::kButtonTag);
        new_invoker->setAttribute(html_names::kCommandAttr,
                                  AtomicString("toggle-overscroll"));
        new_invoker->setAttribute(html_names::kCommandforAttr,
                                  AtomicString("new-area"));
        GetDocument().body()->AppendChild(new_invoker);
        break;
      }
      case Change::kAreaDisplayNone:
        area->SetInlineStyleProperty(CSSPropertyID::kDisplay, "none");
        UpdateAllLifecyclePhasesForTest();
        EXPECT_FALSE(area->MatchesOverscrollOpen());
        EXPECT_FALSE(content->GetComputedStyle()->IsInert());
        area->RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
        break;
      case Change::kContainerDisplayNone:
        container->SetInlineStyleProperty(CSSPropertyID::kDisplay, "none");
        UpdateAllLifecyclePhasesForTest();
        EXPECT_FALSE(area->MatchesOverscrollOpen());
        container->RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
        break;
      case Change::kAncestorDisplayNone:
        ancestor->SetInlineStyleProperty(CSSPropertyID::kDisplay, "none");
        UpdateAllLifecyclePhasesForTest();
        EXPECT_FALSE(area->MatchesOverscrollOpen());
        ancestor->RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
        break;
      case Change::kContainerReinsert:
        container->remove();
        ancestor->AppendChild(container);
        break;
      case Change::kInvokerRemove: {
        // Without an invoker, the area isn't an overscroll area.
        Element* invoker = GetDocument().QuerySelector(AtomicString("button"));
        invoker->remove();
        UpdateAllLifecyclePhasesForTest();
        EXPECT_FALSE(area->MatchesOverscrollOpen());
        EXPECT_FALSE(content->GetComputedStyle()->IsInert());
        GetDocument().body()->AppendChild(invoker);
        break;
      }
    }
    UpdateAllLifecyclePhasesForTest();
    EXPECT_EQ(state(), kClosed);

    // A restyle of the container's subtree doesn't change anything.
    container->SetNeedsStyleRecalc(kSubtreeStyleChange,
                                   StyleChangeReasonForTracing::Create("test"));
    UpdateAllLifecyclePhasesForTest();
    EXPECT_EQ(state(), kClosed);
  }
}

TEST_F(OverscrollAreaTrackerPageTest, TallOverscrollAreaSnapAndScroll) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        width: 200px;
        height: 200px;
      }
      #menu {
        width: 100px;
        height: 600px;
        right: 200px;
        top: 0;
      }
      #sheet {
        width: 200px;
        height: 600px;
        top: 200px;
        left: 0;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
      <div id="sheet" overscrollarea></div>
      <div id="content"></div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>
    <button command="toggle-overscroll" commandfor="sheet"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  Element* menu = GetElementById("menu");
  Element* sheet = GetElementById("sheet");
  ASSERT_TRUE(container);
  ASSERT_TRUE(menu);
  ASSERT_TRUE(sheet);

  OverscrollAreaTracker* tracker = container->GetOverscrollAreaTracker();
  ASSERT_TRUE(tracker);

  // 1. Open the tall horizontal menu (100x600 positioned to the left of the
  // 200x200 container). It should open horizontally to (-100, 0) and not
  // scroll vertically or snap to the vertical middle (-100, 200).
  tracker->OpenArea(menu);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(menu->MatchesOverscrollOpen());

  PseudoElement* menu_parent =
      menu->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(menu_parent);
  PaintLayerScrollableArea* menu_scrollable =
      menu_parent->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(menu_scrollable);
  EXPECT_EQ(menu_scrollable->GetScrollOffset(), ScrollOffset(-100, 0));

  // Scrolling vertically down and up inside the open tall menu should stay at
  // the scrolled vertical offset without snapping back to the middle (y=200)
  // or dismissing the menu (x=0).
  menu_parent->scrollToForTesting(-100, 50);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(menu_scrollable->GetScrollOffset(), ScrollOffset(-100, 50));
  EXPECT_TRUE(menu->MatchesOverscrollOpen());

  menu_parent->scrollToForTesting(-100, 250);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(menu_scrollable->GetScrollOffset(), ScrollOffset(-100, 250));
  EXPECT_TRUE(menu->MatchesOverscrollOpen());

  // Simulate a directional upward scroll from y=200 by -50px.
  std::unique_ptr<cc::SnapSelectionStrategy> up_strategy =
      cc::SnapSelectionStrategy::CreateForDisplacement(
          gfx::PointF(0, 200), gfx::Vector2dF(0, -50), false);
  std::optional<gfx::PointF> snap_point =
      menu_scrollable->GetSnapPositionAndSetTarget(*up_strategy);
  ASSERT_TRUE(snap_point.has_value());
  EXPECT_EQ(*snap_point, gfx::PointF(0, 150));

  tracker->CloseArea(menu);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(menu->MatchesOverscrollOpen());

  // 2. Open the tall vertical bottom sheet (200x600 positioned below the
  // 200x200 container). It should open to (0, 200) where the top of the sheet
  // meets the top of the container, not to the middle (0, 400) or bottom
  // (0, 600).
  tracker->OpenArea(sheet);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(sheet->MatchesOverscrollOpen());

  PseudoElement* sheet_parent =
      sheet->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(sheet_parent);
  PaintLayerScrollableArea* sheet_scrollable =
      sheet_parent->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(sheet_scrollable);
  EXPECT_EQ(sheet_scrollable->GetScrollOffset(), ScrollOffset(0, 200));
}

TEST_F(OverscrollAreaTrackerPageTest,
       MoveBeforeContainerSynchronouslyRemovesAreaParents) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #container {
        width: 300px;
        height: 200px;
        overflow: clip;
        position: relative;
      }
      .area {
        position: absolute;
        bottom: 100%;
        width: 300px;
        height: 100px;
      }
      .area::backdrop {
        display: block;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="menu0" class="area" overscrollarea></div>
      <div id="menu1" class="area" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="menu0"></button>
    <button command="toggle-overscroll" commandfor="menu1"></button>
    <div id="elsewhere"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  Element* elsewhere = GetElementById("elsewhere");
  Element* menu0 = GetElementById("menu0");
  Element* menu1 = GetElementById("menu1");

  container->GetOverscrollAreaTracker()->OpenArea(menu1);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(menu1->MatchesOverscrollOpen());
  ASSERT_TRUE(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  ASSERT_TRUE(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  ASSERT_TRUE(menu1->GetPseudoElement(kPseudoIdBackdrop));

  elsewhere->moveBefore(container, nullptr, ASSERT_NO_EXCEPTION);

  // Removing the container via moveBefore() clears its tracked overscroll
  // areas, so their ::-internal-overscroll-area-parent and ::backdrop
  // pseudo-elements must be removed synchronously as well.
  EXPECT_FALSE(menu0->GetOverscrollContainer());
  EXPECT_FALSE(menu1->GetOverscrollContainer());
  EXPECT_FALSE(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  EXPECT_FALSE(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  EXPECT_FALSE(menu0->GetPseudoElement(kPseudoIdBackdrop));
  EXPECT_FALSE(menu1->GetPseudoElement(kPseudoIdBackdrop));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(container->parentNode(), elsewhere);
  EXPECT_EQ(menu0->GetOverscrollContainer(), container);
  EXPECT_EQ(menu1->GetOverscrollContainer(), container);
  EXPECT_TRUE(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  EXPECT_TRUE(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  EXPECT_FALSE(menu1->MatchesOverscrollOpen());
}

TEST_F(OverscrollAreaTrackerPageTest,
       MoveBeforeAreaSynchronouslyRemovesAreaParent) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #container {
        width: 300px;
        height: 200px;
        overflow: clip;
        position: relative;
      }
      #menu {
        position: absolute;
        bottom: 100%;
        width: 300px;
        height: 100px;
      }
      #menu::backdrop {
        display: block;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea>
        <div id="child">hello</div>
      </div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>
    <div id="elsewhere"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  Element* elsewhere = GetElementById("elsewhere");
  Element* menu = GetElementById("menu");
  Element* child = GetElementById("child");
  ASSERT_EQ(menu->GetOverscrollContainer(), container);
  ASSERT_TRUE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  ASSERT_TRUE(menu->GetPseudoElement(kPseudoIdBackdrop));

  elsewhere->moveBefore(menu, nullptr, ASSERT_NO_EXCEPTION);

  EXPECT_FALSE(menu->GetOverscrollContainer());
  EXPECT_FALSE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  EXPECT_FALSE(menu->GetPseudoElement(kPseudoIdBackdrop));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(menu->parentNode(), elsewhere);
  EXPECT_FALSE(menu->GetOverscrollContainer());
  EXPECT_FALSE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  EXPECT_FALSE(menu->GetPseudoElement(kPseudoIdBackdrop));
  ASSERT_TRUE(menu->GetLayoutObject());
  EXPECT_EQ(menu->GetLayoutObject()->Parent(), elsewhere->GetLayoutObject());
  ASSERT_TRUE(child->GetLayoutObject());
  EXPECT_EQ(child->GetLayoutObject()->Parent(), menu->GetLayoutObject());
}

TEST_F(OverscrollAreaTrackerPageTest,
       ContentVisibilityHiddenAreaRemovalRemovesAreaParent) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #container {
        width: 300px;
        height: 200px;
        overflow: clip;
        position: relative;
      }
      #menu {
        position: absolute;
        bottom: 100%;
        width: 300px;
        height: 100px;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea>
        <div id="child">hello</div>
      </div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  Element* menu = GetElementById("menu");
  ASSERT_EQ(menu->GetOverscrollContainer(), container);
  ASSERT_TRUE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));

  // Becoming display-locked while removing `overscrollarea` returns early from
  // Element::RecalcStyle() before UpdatePseudoElement(). The area parent must
  // still be removed synchronously when the overscroll container is cleared.
  menu->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  menu->removeAttribute(html_names::kOverscrollareaAttr);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(menu->GetOverscrollContainer());
  EXPECT_FALSE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  ASSERT_TRUE(menu->GetLayoutObject());
  EXPECT_EQ(menu->GetLayoutObject()->Parent(), container->GetLayoutObject());
}

TEST_F(OverscrollAreaTrackerPageTest,
       SizeContainerAreaRemovalRemovesAreaParent) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #container {
        width: 300px;
        height: 200px;
        overflow: clip;
        position: relative;
      }
      #menu {
        position: absolute;
        bottom: 100%;
        width: 300px;
        height: 100px;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea>
        <div id="child">hello</div>
      </div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  Element* menu = GetElementById("menu");
  Element* child = GetElementById("child");
  ASSERT_EQ(menu->GetOverscrollContainer(), container);
  ASSERT_TRUE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));

  // Becoming a size container while removing `overscrollarea` skips descendant
  // style recalc before UpdatePseudoElement(). The area parent must still be
  // removed synchronously when the overscroll container is cleared.
  menu->SetInlineStyleProperty(CSSPropertyID::kContainerType, "size");
  menu->removeAttribute(html_names::kOverscrollareaAttr);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(menu->GetOverscrollContainer());
  EXPECT_FALSE(menu->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  ASSERT_TRUE(menu->GetLayoutObject());
  EXPECT_EQ(menu->GetLayoutObject()->Parent(), container->GetLayoutObject());
  ASSERT_TRUE(child->GetLayoutObject());
  EXPECT_EQ(child->GetLayoutObject()->Parent(), menu->GetLayoutObject());
}

namespace {

class DraggableRegionsChromeClient final : public EmptyChromeClient {
 public:
  bool SupportsDraggableRegions() override { return true; }

  void DraggableRegionsChanged() override {
    if (callback_) {
      callback_.Run();
    }
  }

  void SetDraggableRegionsChangedCallback(base::RepeatingClosure callback) {
    callback_ = std::move(callback);
  }

 private:
  base::RepeatingClosure callback_;
};

}  // namespace

class OverscrollAreaTrackerReentrancyTest : public PageTestBase,
                                            ScopedCSSScrollSnapTypePairForTest,
                                            ScopedOverscrollAreasForTest,
                                            ScopedCanvasDrawElementForTest {
 public:
  OverscrollAreaTrackerReentrancyTest()
      : ScopedCSSScrollSnapTypePairForTest(true),
        ScopedOverscrollAreasForTest(true),
        ScopedCanvasDrawElementForTest(true) {}

  void SetUp() override {
    chrome_client_ = MakeGarbageCollected<DraggableRegionsChromeClient>();
    SetupPageWithClients(chrome_client_);
  }

  void TearDown() override {
    chrome_client_->SetDraggableRegionsChangedCallback({});
    PageTestBase::TearDown();
  }

 protected:
  // Sets up `#container` with four overscroll areas `[menu0, menu1, menu2,
  // menu3]` (where `#menu1` is open and contains an `app-region: drag` child
  // so scrolling `#menu1` closed in `CloseArea(menu1)` synchronously triggers
  // `ChromeClient::DraggableRegionsChanged()`), plus `#container2`.
  void SetUpReentrancyDOM() {
    SetBodyInnerHTML(R"HTML(
      <style>
        #container, #container2 {
          width: 300px;
          height: 200px;
          overflow: clip;
          position: relative;
        }
        .area {
          position: absolute;
          bottom: 100%;
          width: 300px;
          height: 100px;
        }
        #menu1::backdrop {
          display: block;
          background: rgba(0, 128, 0, 0.5);
        }
        #drag {
          width: 100px;
          height: 30px;
          app-region: drag;
        }
      </style>
      <div id="container" overscrollcontainer>
        <div id="menu0" class="area" overscrollarea></div>
        <div id="menu1" class="area" overscrollarea>
          <div id="drag">drag</div>
        </div>
        <div id="menu2" class="area" overscrollarea></div>
        <div id="menu3" class="area" overscrollarea></div>
        <div style="height: 200px"></div>
      </div>
      <div id="container2" overscrollcontainer>
        <div style="height: 200px"></div>
      </div>
      <button command="toggle-overscroll" commandfor="menu0"></button>
      <button command="toggle-overscroll" commandfor="menu1"></button>
      <button command="toggle-overscroll" commandfor="menu2"></button>
      <button command="toggle-overscroll" commandfor="menu3"></button>
    )HTML");
    UpdateAllLifecyclePhasesForTest();

    Element* container = GetElementById("container");
    Element* menu1 = GetElementById("menu1");
    ASSERT_TRUE(container);
    ASSERT_TRUE(menu1);
    container->GetOverscrollAreaTracker()->OpenArea(menu1);
    UpdateAllLifecyclePhasesForTest();
    ASSERT_TRUE(menu1->MatchesOverscrollOpen());
  }

  void ClickBackdrop(Element* area) {
    ASSERT_TRUE(area);
    PseudoElement* backdrop = area->GetPseudoElement(kPseudoIdBackdrop);
    ASSERT_TRUE(backdrop);

    PointerEventInit* init = PointerEventInit::Create();
    init->setBubbles(true);
    init->setPointerId(1);
    PointerEvent* click_event =
        PointerEvent::Create(event_type_names::kClick, init);
    backdrop->DispatchEvent(*click_event);
  }

  Persistent<DraggableRegionsChromeClient> chrome_client_;
};

// Regression test for crbug.com/586425049 (pure Shadow DOM `<slot>` fallback
// detach): appending `<div slot="s">` before clicking `#menu1::backdrop`
// dirties slot assignments. Verify that `CloseArea(menu1)` ->
// `LocalFrameView::UpdateDocumentDraggableRegions()` defers draggable-region
// collection (`DraggableRegionsDirty()`) instead of recalculating slot
// assignments mid-scroll and detaching fallback `[overscrollarea]` children
// `menu0..menu3` during `CloseAllAreas()`, and that the subsequent lifecycle
// update cleans slot assignments and flushes draggable regions.
TEST_F(OverscrollAreaTrackerReentrancyTest,
       CloseAllAreasSlotFallbackDetachReentrancy) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #drag {
        width: 100px;
        height: 30px;
        app-region: drag;
      }
    </style>
    <div id="host">
      <div id="drag" slot="inside" drawable>drag</div>
    </div>
  )HTML");

  Element* host = GetElementById("host");
  ASSERT_TRUE(host);
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        display: block;
        width: 300px;
        height: 200px;
        overflow: clip;
        position: relative;
      }
      .area {
        position: absolute;
        bottom: 100%;
        width: 300px;
        height: 100px;
      }
      #menu1::backdrop {
        display: block;
        background: rgba(0, 128, 0, 0.5);
      }
    </style>
    <slot id="container" name="s" overscrollcontainer>
      <div id="menu0" class="area" overscrollarea></div>
      <div id="menu1" class="area" overscrollarea></div>
      <div id="menu2" class="area" overscrollarea></div>
      <div id="menu3" class="area" overscrollarea></div>
      <div style="height: 200px"></div>
    </slot>
    <button command="toggle-overscroll" commandfor="menu0"></button>
    <button command="toggle-overscroll" commandfor="menu1"></button>
    <button command="toggle-overscroll" commandfor="menu2"></button>
    <button command="toggle-overscroll" commandfor="menu3"></button>
    <canvas content="drawable" width="300" height="30">
      <slot name="inside"></slot>
    </canvas>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* slot_container =
      shadow_root.getElementById(AtomicString("container"));
  Element* menu1 = shadow_root.getElementById(AtomicString("menu1"));
  ASSERT_TRUE(slot_container);
  ASSERT_TRUE(menu1);
  ASSERT_TRUE(slot_container->GetOverscrollAreaTracker());
  ASSERT_EQ(
      slot_container->GetOverscrollAreaTracker()->DOMSortedElements().size(),
      4u);

  slot_container->GetOverscrollAreaTracker()->OpenArea(menu1);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(menu1->MatchesOverscrollOpen());

  Element* assigned = GetDocument().CreateRawElement(html_names::kDivTag);
  assigned->setAttribute(html_names::kSlotAttr, AtomicString("s"));
  host->AppendChild(assigned);
  ASSERT_TRUE(GetDocument().IsSlotAssignmentDirty());

  ClickBackdrop(menu1);
  EXPECT_TRUE(GetDocument().DraggableRegionsDirty());
  EXPECT_TRUE(GetDocument().IsSlotAssignmentDirty());
  PseudoElement* menu1_parent =
      menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(menu1_parent);
  ASSERT_TRUE(menu1_parent->GetLayoutBox());
  ScrollableArea* menu1_scrollable =
      menu1_parent->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(menu1_scrollable);
  EXPECT_EQ(menu1_scrollable->GetScrollOffset(), ScrollOffset());
  EXPECT_FALSE(menu1->MatchesOverscrollOpen());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetDocument().DraggableRegionsDirty());
  EXPECT_FALSE(GetDocument().IsSlotAssignmentDirty());
  EXPECT_TRUE(
      slot_container->GetOverscrollAreaTracker()->DOMSortedElements().empty());
  EXPECT_FALSE(menu1->MatchesOverscrollOpen());
}

// Regression test for crbug.com/586425049 (erase variant): removing unvisited
// overscroll areas synchronously during CloseAllAreas() shrinks
// `overscroll_members_` in place and must not cause container-overflow or
// null-dereference on subsequent loop iterations.
TEST_F(OverscrollAreaTrackerReentrancyTest,
       CloseAllAreasReentrancyErasesUnvisitedAreas) {
  SetUpReentrancyDOM();

  Element* container = GetElementById("container");
  Element* menu1 = GetElementById("menu1");
  Element* menu2 = GetElementById("menu2");
  Element* menu3 = GetElementById("menu3");
  bool reentered = false;

  chrome_client_->SetDraggableRegionsChangedCallback(
      base::BindLambdaForTesting([&]() {
        if (reentered) {
          return;
        }
        reentered = true;
        menu2->remove();
        menu3->remove();
      }));

  ClickBackdrop(menu1);
  EXPECT_TRUE(reentered);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(menu1->MatchesOverscrollOpen());
  EXPECT_EQ(container->GetOverscrollAreaTracker()->DOMSortedElements().size(),
            2u);
}

// Verifies that if synchronous re-entrancy moves an unvisited overscroll area
// (`menu2`) to a different overscroll container (`container2`) and opens it
// there, `container`'s CloseAllAreas() skips `menu2`
// (`GetOverscrollContainer() != container_`) while still closing remaining
// areas (`menu3`) in `container`.
TEST_F(OverscrollAreaTrackerReentrancyTest,
       CloseAllAreasReentrancySkipsAreaMovedToAnotherContainer) {
  SetUpReentrancyDOM();

  Element* container = GetElementById("container");
  Element* container2 = GetElementById("container2");
  Element* menu1 = GetElementById("menu1");
  Element* menu2 = GetElementById("menu2");
  Element* menu3 = GetElementById("menu3");

  // Also open `menu3` in `container` before dismissing via backdrop click.
  container->GetOverscrollAreaTracker()->OpenArea(menu3);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(menu3->MatchesOverscrollOpen());

  bool reentered = false;
  chrome_client_->SetDraggableRegionsChangedCallback(
      base::BindLambdaForTesting([&]() {
        if (reentered) {
          return;
        }
        reentered = true;
        container2->AppendChild(menu2);
        UpdateAllLifecyclePhasesForTest();
        ASSERT_EQ(menu2->GetOverscrollContainer(), container2);
        container2->GetOverscrollAreaTracker()->OpenArea(menu2);
      }));

  ClickBackdrop(menu1);
  EXPECT_TRUE(reentered);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(menu1->MatchesOverscrollOpen());
  EXPECT_TRUE(menu2->MatchesOverscrollOpen());
  EXPECT_FALSE(menu3->MatchesOverscrollOpen());
}

// Regression test for crbug.com/584005727: two-stage re-slotting of iframes
// holding focused date inputs with autofill previews into
// <canvas content="drawable"> while rebuilding overscroll area layout trees
// must not run author blur handlers during slot assignment recalc or
// layout-tree rebuild, and must not UAF OverscrollAreaTracker's
// DOMSortedElements() backing when the container is removed.
TEST(OverscrollAreaTrackerWebViewTest,
     RebuildLayoutTreeDuringSlotReassignment) {
  class BlurPhaseTracker final : public NativeEventListener {
   public:
    explicit BlurPhaseTracker(Document& main_document)
        : main_document_(&main_document) {}

    void Invoke(ExecutionContext*, Event*) override {
      ++blur_count_;
      if (main_document_->GetStyleEngine().InRebuildLayoutTree() ||
          SlotAssignmentRecalcInProgressScope::IsActive()) {
        ++unsafe_blur_count_;
      }
    }

    int BlurCount() const { return blur_count_; }
    int UnsafeBlurCount() const { return unsafe_blur_count_; }

    void Trace(Visitor* visitor) const override {
      visitor->Trace(main_document_);
      NativeEventListener::Trace(visitor);
    }

   private:
    Member<Document> main_document_;
    int blur_count_ = 0;
    int unsafe_blur_count_ = 0;
  };

  ScopedCSSScrollSnapTypePairForTest scroll_snap_pair(true);
  ScopedOverscrollAreasForTest overscroll_areas(true);
  ScopedCanvasDrawElementForTest canvas_draw_element(true);
  // Disable both OmitBlurEventOnElementRemoval and
  // OmitBlurEventOnUserAgentShadowElementRemoval so removing a focused
  // subfield dispatches blur and exercises the re-entrancy path.
  ScopedOmitBlurEventOnElementRemovalForTest omit_blur(false);
  ScopedOmitBlurEventOnUserAgentShadowElementRemovalForTest omit_ua_blur(false);

  test::TaskEnvironment task_environment;
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view = web_view_helper.Initialize();
  web_view->GetPage()->GetSettings().SetDateTimeSubfieldsFocusableForTesting(
      true);
  web_view_helper.Resize(gfx::Size(800, 600));
  web_view->MainFrameWidget()->SetFocus(true);
  web_view->SetIsActive(true);

  WebLocalFrameImpl* frame = web_view->MainFrameImpl();
  frame_test_helpers::LoadHTMLString(
      frame,
      R"HTML(
        <!doctype html>
        <div id="host_outer">
          <template shadowrootmode="open">
            <slot name="outside"></slot>
            <canvas content="drawable">
              <div drawable><slot name="inside"></slot></div>
            </canvas>
          </template>
          <iframe id="f1" slot="outside"></iframe>
        </div>
        <div id="container" overscrollcontainer style="width: 200px; height: 200px;">
          <div id="area1" overscrollarea style="width: 100%; height: 100%; right: 100%;">
            <div id="host_dirty" style="display: contents;">
              <template shadowrootmode="open">
                <slot name="outside"></slot>
                <canvas content="drawable">
                  <div drawable><slot name="inside"></slot></div>
                </canvas>
              </template>
              <iframe id="f2" slot="outside"></iframe>
            </div>
          </div>
          <div id="area2" overscrollarea style="width: 100%; height: 100%; right: 100%;"></div>
        </div>
        <button id="btn1" type="button" command="show-overscroll" commandfor="area1"></button>
        <button id="btn2" type="button" command="toggle-overscroll" commandfor="area2"></button>
      )HTML",
      url_test_helpers::ToKURL("https://example.com/"));

  frame->ExecuteScript(WebScriptSource(R"JS({
    const f1 = document.getElementById('f1');
    f1.contentDocument.open();
    f1.contentDocument.write(
        '<!doctype html><input id="d1" type="date" value="2001-02-03">');
    f1.contentDocument.close();

    const f2 = document.getElementById('f2');
    f2.contentDocument.open();
    f2.contentDocument.write(
        '<!doctype html><input id="d2" type="date" value="2001-02-03">');
    f2.contentDocument.close();

    document.body.offsetTop;
    f1.contentDocument.body.offsetTop;
    f2.contentDocument.body.offsetTop;
    document.getElementById('btn1').click();
  })JS"));
  web_view->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kBeginMainFrame);

  Document* main_doc = frame->GetFrame()->GetDocument();
  auto* child1 = To<WebLocalFrameImpl>(frame->FirstChild());
  ASSERT_NE(child1, nullptr);
  auto* child2 = To<WebLocalFrameImpl>(child1->NextSibling());
  ASSERT_NE(child2, nullptr);

  auto* d1 = To<HTMLInputElement>(
      child1->GetFrame()->GetDocument()->getElementById(AtomicString("d1")));
  auto* d2 = To<HTMLInputElement>(
      child2->GetFrame()->GetDocument()->getElementById(AtomicString("d2")));
  Element* container = main_doc->getElementById(AtomicString("container"));
  Element* area1 = main_doc->getElementById(AtomicString("area1"));
  Element* area2 = main_doc->getElementById(AtomicString("area2"));
  ASSERT_TRUE(d1);
  ASSERT_TRUE(d2);
  ASSERT_TRUE(container);
  ASSERT_TRUE(area1);
  ASSERT_TRUE(area2);
  ASSERT_TRUE(area1->MatchesOverscrollOpen());

  d1->SetValue("2001-02-04");
  d2->SetValue("2001-02-04");
  d1->SetSuggestedValue("2005-06-07");
  d2->SetSuggestedValue("2005-06-07");
  web_view->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kBeginMainFrame);

  auto* blur_tracker = MakeGarbageCollected<BlurPhaseTracker>(*main_doc);
  d1->addEventListener(event_type_names::kBlur, blur_tracker);
  d2->addEventListener(event_type_names::kBlur, blur_tracker);

  frame->ExecuteScript(WebScriptSource(R"JS({
    const f1 = document.getElementById('f1');
    const f2 = document.getElementById('f2');
    const d1 = f1.contentDocument.getElementById('d1');
    const d2 = f2.contentDocument.getElementById('d2');
    const area1 = document.getElementById('area1');
    const container = document.getElementById('container');

    d2.addEventListener('blur', () => {
      container.remove();
    }, { once: true });

    // Making the input inert after focusing prevents DateTimeEditElement::
    // GetLayout() from refocusing the rebuilt subfield, so removing the old
    // focused subfield dispatches blur.
    d1.focus();
    d1.inert = true;
    f1.contentDocument.body.offsetTop;

    d1.addEventListener('blur', () => {
      d2.focus();
      d2.inert = true;
      f2.contentDocument.body.offsetTop;
      d2.setAttribute('value', '2003-04-05');
      area1.style.listStylePosition = 'inside';
      f2.setAttribute('slot', 'inside');
      f1.remove();
    }, { once: true });

    d1.setAttribute('value', '2003-04-05');
    f1.setAttribute('slot', 'inside');
  })JS"));

  web_view->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kBeginMainFrame);

  EXPECT_EQ(blur_tracker->UnsafeBlurCount(), 0);
  EXPECT_EQ(blur_tracker->BlurCount(), 2);
  EXPECT_TRUE(d1->SuggestedValue().IsNull());
  EXPECT_TRUE(d2->SuggestedValue().IsNull());
  EXPECT_FALSE(container->isConnected());
  EXPECT_EQ(area1->GetOverscrollContainer(), nullptr);
  EXPECT_EQ(area2->GetOverscrollContainer(), nullptr);
  EXPECT_EQ(area1->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);
  EXPECT_EQ(area2->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);
}

// Verifies that parser removal of an overscroll container whose descendant
// shadow host has a dirty slot assignment detaches its overscroll
// pseudo-elements cleanly without triggering slot assignment recalculation.
TEST_F(OverscrollAreaTrackerTest,
       DetachOverscrollPseudoElementsWithDirtySlotAssignment) {
  SetInnerHTML(R"HTML(
    <style>
      #container {
        width: 300px;
        height: 200px;
        overflow: clip;
        position: relative;
      }
      .area {
        position: absolute;
        bottom: 100%;
        width: 300px;
        height: 100px;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="menu0" class="area" overscrollarea>
        <div id="host"></div>
      </div>
      <div id="menu1" class="area" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="menu0"></button>
    <button command="toggle-overscroll" commandfor="menu1"></button>
  )HTML");
  Element* host = GetDocument().getElementById(AtomicString("host"));
  ASSERT_TRUE(host);
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      R"HTML(<slot name="s"></slot>)HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* container = GetDocument().getElementById(AtomicString("container"));
  Element* menu0 = GetDocument().getElementById(AtomicString("menu0"));
  Element* menu1 = GetDocument().getElementById(AtomicString("menu1"));
  ASSERT_TRUE(container);
  ASSERT_EQ(menu0->GetOverscrollContainer(), container);
  ASSERT_EQ(menu1->GetOverscrollContainer(), container);
  ASSERT_TRUE(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  ASSERT_TRUE(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent));

  Element* slotted = GetDocument().CreateRawElement(html_names::kDivTag);
  slotted->setAttribute(html_names::kSlotAttr, AtomicString("s"));
  host->AppendChild(slotted);
  ASSERT_TRUE(GetDocument().IsSlotAssignmentDirty());

  GetDocument().body()->ParserRemoveChild(*container);

  // Removing `container` disconnects `host`'s shadow root, moving its dirty
  // state to the disconnected set without recalculating slot assignments.
  EXPECT_TRUE(shadow_root.NeedsSlotAssignmentRecalc());
  EXPECT_EQ(menu0->GetOverscrollContainer(), nullptr);
  EXPECT_EQ(menu1->GetOverscrollContainer(), nullptr);
  EXPECT_EQ(menu0->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);
  EXPECT_EQ(menu1->GetPseudoElement(kPseudoIdOverscrollAreaParent), nullptr);
}

class OverscrollAreaTrackerDeathTest : public PageTestBase,
                                       ScopedCSSScrollSnapTypePairForTest,
                                       ScopedOverscrollAreasForTest {
 public:
  OverscrollAreaTrackerDeathTest()
      : ScopedCSSScrollSnapTypePairForTest(true),
        ScopedOverscrollAreasForTest(true) {}
};

// Verifies that if RebuildOverscrollAreaLayoutTree() encounters a dirty shadow
// root while rebuilding ::-internal-overscroll-area-parent (as in
// crbug.com/584005727), SlotAssignmentRecalcForbiddenScope crashes cleanly
// instead of running lazy slot assignment recalc during DOMSortedElements()
// iteration.
TEST_F(OverscrollAreaTrackerDeathTest,
       RebuildOverscrollAreaLayoutTreeForbidsSlotAssignmentRecalc) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #container {
        width: 300px;
        height: 200px;
        overflow: clip;
        position: relative;
      }
      .area {
        position: absolute;
        bottom: 100%;
        width: 300px;
        height: 100px;
      }
    </style>
    <div id="container" overscrollcontainer>
      <div id="area1" class="area" overscrollarea>
        <div id="host" style="display: contents">
          <div id="slotted" slot="s"></div>
        </div>
      </div>
      <div id="area2" class="area" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="area1"></button>
    <button command="toggle-overscroll" commandfor="area2"></button>
  )HTML");

  Element* host = GetElementById("host");
  ASSERT_TRUE(host);
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      R"HTML(<slot name="s"></slot>)HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* area1 = GetElementById("area1");
  Element* area2 = GetElementById("area2");
  ASSERT_TRUE(area1);
  ASSERT_TRUE(area2);
  PseudoElement* pseudo1 =
      area1->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(pseudo1);

  EXPECT_CHECK_DEATH_WITH(
      {
        GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
        // Dirty both pseudo1 and area2 so LayoutTreeRebuildRoot is #container
        // and RebuildOverscrollAreaLayoutTree() rebuilds pseudo1.
        pseudo1->SetNeedsReattachLayoutTree();
        area2->SetNeedsReattachLayoutTree();
        shadow_root.SetNeedsAssignmentRecalc();
        GetStyleEngine().RebuildLayoutTree();
      },
      "recalc-forbidden");
}

TEST_F(OverscrollAreaTrackerPageTest,
       OverscrollCommandFlushesStyleAndLayoutOnContainerChange) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #c1, #c2 { width: 200px; height: 200px; overflow: auto; }
      #area { width: 100px; height: 100px; right: 100%; }
    </style>
    <div id="c1">
      <div id="area" overscrollarea></div>
    </div>
    <div id="c2" overscrollcontainer></div>
    <button id="toggle" command="toggle-overscroll" commandfor="area"></button>
    <button id="show" command="show-overscroll" commandfor="area"></button>
    <button id="hide" command="hide-overscroll" commandfor="area"></button>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* c1 = GetElementById("c1");
  Element* c2 = GetElementById("c2");
  Element* area = GetElementById("area");
  auto* toggle = To<HTMLElement>(GetElementById("toggle"));
  auto* show = To<HTMLElement>(GetElementById("show"));
  auto* hide = To<HTMLElement>(GetElementById("hide"));

  ASSERT_FALSE(area->GetOverscrollContainer());

  // 1. Adding `overscrollcontainer` without flushing style/layout must
  //    register #area and open it.
  c1->setAttribute(html_names::kOverscrollcontainerAttr, g_empty_atom);
  toggle->click();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(area->GetOverscrollContainer(), c1);
  EXPECT_TRUE(area->MatchesOverscrollOpen());

  // 2. Moving #area to #c2 with only style flushed (so GetOverscrollContainer()
  //    and ::-internal-overscroll-area-parent exist, but layout and
  //    SnapContainerData have not run yet) must flush layout and open #area.
  c2->AppendChild(area);
  GetDocument().UpdateStyleAndLayoutTree();
  ASSERT_EQ(area->GetOverscrollContainer(), c2);
  PseudoElement* area_parent =
      area->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  ASSERT_TRUE(area_parent);
  ASSERT_FALSE(
      area_parent->GetLayoutBox()->GetScrollableArea()->GetSnapContainerData());
  show->click();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(area->GetOverscrollContainer(), c2);
  EXPECT_TRUE(area->MatchesOverscrollOpen());

  // 3. Removing `overscrollcontainer` from #c2 while #area is closed and
  //    immediately invoking `show-overscroll` must flush and be a no-op rather
  //    than scrolling the stale scroller.
  hide->click();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(area->MatchesOverscrollOpen());

  c2->removeAttribute(html_names::kOverscrollcontainerAttr);
  ASSERT_EQ(area->GetOverscrollContainer(), c2);
  show->click();
  EXPECT_FALSE(area->GetOverscrollContainer());
  EXPECT_FALSE(area->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(area->MatchesOverscrollOpen());
}

INSTANTIATE_TEST_SUITE_P(All,
                         OverscrollAreaTrackerPageTest,
                         ::testing::Values(0, 1, 2));

}  // namespace blink
