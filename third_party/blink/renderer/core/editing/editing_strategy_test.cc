// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/editing_strategy.h"

#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"

namespace blink {

class EditingStrategyTest : public EditingTestBase {};

TEST_F(EditingStrategyTest, caretMaxOffset) {
  const char* body_content =
      "<p id='host'>00<b slot='#one' id='one'>1</b><b slot='#two' "
      "id='two'>22</b>333</p>";
  const char* shadow_content = "<slot name=#two></slot><slot name=#one></slot>";
  SetBodyContent(body_content);
  SetShadowContent(shadow_content, "host");
  Node* host = GetElementById("host");
  Node* one = GetElementById("one");
  Node* two = GetElementById("two");

  EXPECT_EQ(4, EditingStrategy::CaretMaxOffset(*host));
  EXPECT_EQ(1, EditingStrategy::CaretMaxOffset(*one));
  EXPECT_EQ(1, EditingStrategy::CaretMaxOffset(*one->firstChild()));
  EXPECT_EQ(2, EditingStrategy::CaretMaxOffset(*two->firstChild()));

  EXPECT_EQ(2, EditingInFlatTreeStrategy::CaretMaxOffset(*host));
  EXPECT_EQ(1, EditingInFlatTreeStrategy::CaretMaxOffset(*one));
  EXPECT_EQ(1, EditingInFlatTreeStrategy::CaretMaxOffset(*one->firstChild()));
  EXPECT_EQ(2, EditingInFlatTreeStrategy::CaretMaxOffset(*two->firstChild()));
}

TEST_F(EditingStrategyTest, CaretMaxOffsetWithFirstLetter) {
  SetBodyContent(
      "<style>div::first-letter { text-transform: uppercase }</style>"
      "<div id='a'>a</div>"
      "<div id='b'>   b</div>"
      "<div id='c'>cde</div>");

  Node* a = GetElementById("a");
  Node* b = GetElementById("b");
  Node* c = GetElementById("c");

  EXPECT_EQ(1, EditingStrategy::CaretMaxOffset(*a->firstChild()));
  EXPECT_EQ(4, EditingStrategy::CaretMaxOffset(*b->firstChild()));
  EXPECT_EQ(3, EditingStrategy::CaretMaxOffset(*c->firstChild()));
}

// Regression test for crbug.com/591919003.
TEST_F(EditingStrategyTest, RootUserSelectAllForPseudoElement) {
  SetBodyContent(
      "<style>"
      "#pseudo-only::before { content: 'x'; user-select: all; }"
      "#inherited { user-select: all; }"
      "#inherited::before { content: 'x'; }"
      "</style>"
      "<div id='pseudo-only'>text</div>"
      "<div id='inherited'>text</div>");
  UpdateAllLifecyclePhasesForTest();

  Element* pseudo_only = GetElementById("pseudo-only");
  PseudoElement* pseudo_only_before =
      pseudo_only->GetPseudoElement(kPseudoIdBefore);
  ASSERT_TRUE(pseudo_only_before);
  EXPECT_EQ(nullptr,
            EditingStrategy::RootUserSelectAllForNode(pseudo_only_before));
  EXPECT_EQ(nullptr, EditingInFlatTreeStrategy::RootUserSelectAllForNode(
                         pseudo_only_before));

  Element* inherited = GetElementById("inherited");
  PseudoElement* inherited_before =
      inherited->GetPseudoElement(kPseudoIdBefore);
  ASSERT_TRUE(inherited_before);
  EXPECT_EQ(inherited,
            EditingStrategy::RootUserSelectAllForNode(inherited_before));
  EXPECT_EQ(inherited, EditingInFlatTreeStrategy::RootUserSelectAllForNode(
                           inherited_before));
}

}  // namespace blink
