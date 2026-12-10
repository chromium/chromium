// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/svg/svg_use_element.h"

#include "third_party/blink/renderer/core/dom/dom_implementation.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

using LifecycleUpdateReason = DocumentUpdateReason;

class SVGUseElementTest : public PageTestBase {};

TEST_F(SVGUseElementTest, InstanceInvalidatedWhenNonAttachedTargetRemoved) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style></style>
    <svg>
        <unknown>
          <g id="parent">
            <a id="target">
          </g>
          <use id="use" href="#parent">
        </unknown>
    </svg>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  // Remove #target.
  ASSERT_TRUE(GetDocument().getElementById(AtomicString("target")));
  GetDocument().getElementById(AtomicString("target"))->remove();

  // This should cause a rebuild of the <use> shadow tree.
  UpdateAllLifecyclePhasesForTest();

  // There should be no instance for #target anymore, since that element was
  // removed.
  auto* use =
      To<SVGUseElement>(GetDocument().getElementById(AtomicString("use")));
  ASSERT_TRUE(use);
  ASSERT_TRUE(use->GetShadowRoot());
  ASSERT_FALSE(use->GetShadowRoot()->getElementById(AtomicString("target")));
}

TEST_F(SVGUseElementTest,
       InstanceInvalidatedWhenNonAttachedTargetMovedInDocument) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <svg>
      <use id="use" href="#path"/>
      <textPath id="path">
        <textPath>
          <a id="target" systemLanguage="th"></a>
        </textPath>
      </textPath>
    </svg>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  // Move #target in the document (leaving it still "connected").
  Element* target = GetDocument().getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  GetDocument().body()->appendChild(target);

  // This should cause a rebuild of the <use> shadow tree.
  UpdateAllLifecyclePhasesForTest();

  // There should be no instance for #target anymore, since that element was
  // removed.
  auto* use =
      To<SVGUseElement>(GetDocument().getElementById(AtomicString("use")));
  ASSERT_TRUE(use);
  ASSERT_TRUE(use->GetShadowRoot());
  ASSERT_FALSE(use->GetShadowRoot()->getElementById(AtomicString("target")));
}

TEST_F(SVGUseElementTest, NullInstanceRootWhenNotConnectedToDocument) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <svg>
      <defs>
        <rect id="r" width="100" height="100" fill="blue"/>
      </defs>
      <use id="target" href="#r"/>
    </svg>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* target =
      To<SVGUseElement>(GetDocument().getElementById(AtomicString("target")));
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->InstanceRoot());

  target->remove();

  ASSERT_FALSE(target->InstanceRoot());
}

TEST_F(SVGUseElementTest, NullInstanceRootWhenConnectedToInactiveDocument) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <svg>
      <defs>
        <rect id="r" width="100" height="100" fill="blue"/>
      </defs>
      <use id="target" href="#r"/>
    </svg>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* target =
      To<SVGUseElement>(GetDocument().getElementById(AtomicString("target")));
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->InstanceRoot());

  Document* other_document =
      GetDocument().implementation().createHTMLDocument();
  other_document->body()->appendChild(target);

  ASSERT_FALSE(target->InstanceRoot());
}

TEST_F(SVGUseElementTest, NullInstanceRootWhenShadowTreePendingRebuild) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <svg>
      <defs>
        <g id="g"/>
      </defs>
      <use id="target" href="#g"/>
    </svg>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* target =
      To<SVGUseElement>(GetDocument().getElementById(AtomicString("target")));
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->InstanceRoot());

  GetDocument()
      .getElementById(AtomicString("g"))
      ->appendChild(GetDocument().createElementNS(
          AtomicString("http://www.w3.org/2000/svg"), AtomicString("text"),
          ASSERT_NO_EXCEPTION));

  ASSERT_FALSE(target->InstanceRoot());
}

namespace {

class CountingEventListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event*) override { ++count_; }
  int Count() const { return count_; }

 private:
  int count_ = 0;
};

}  // namespace

// Regression test for crbug.com/593057701: rebuilding a <use> shadow tree
// during style and layout tree update must not synchronously dispatch blur
// events.
TEST_F(SVGUseElementTest, RebuildShadowTreeWithFocusedInstanceOmitsBlurEvents) {
  ScopedOmitBlurEventOnElementRemovalForTest omit_blur(false);
  GetFocusController().SetActive(true);
  GetFocusController().SetFocused(true);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <svg>
      <defs>
        <rect id="a" tabindex="0" width="9" height="9"/>
        <rect id="b" tabindex="0" width="9" height="9"/>
      </defs>
      <use id="use" href="#a"/>
    </svg>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* use = To<SVGUseElement>(GetElementById("use"));
  ASSERT_TRUE(use);
  ShadowRoot* shadow_root = use->UserAgentShadowRoot();
  ASSERT_TRUE(shadow_root);
  auto* instance = DynamicTo<Element>(shadow_root->firstChild());
  ASSERT_TRUE(instance);

  instance->Focus();
  ASSERT_EQ(instance, GetDocument().FocusedElement());

  auto* listener = MakeGarbageCollected<CountingEventListener>();
  instance->addEventListener(event_type_names::kBlur, listener);
  instance->addEventListener(event_type_names::kFocusout, listener);
  instance->addEventListener(event_type_names::kDOMFocusOut, listener);

  use->setAttribute(svg_names::kHrefAttr, AtomicString("#b"));
  GetDocument().UpdateStyleAndLayoutTree();

  EXPECT_EQ(nullptr, GetDocument().FocusedElement());
  EXPECT_EQ(0, listener->Count());
}

}  // namespace blink
