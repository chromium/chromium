// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/dom/pseudo_element_data.h"

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"

namespace blink {

class PseudoElementDataTest : public RenderingTest {
 protected:
  PseudoElement* CreatePseudoElement(PseudoId id) {
    Element* parent = GetDocument().documentElement();
    // PseudoElement::Create() returns nullptr for kPseudoIdExpandIcon unless
    // `parent` is an HTMLMenuItemElement configured to invoke a submenu, so
    // construct the PseudoElement directly here.
    PseudoElement* pseudo =
        id == kPseudoIdExpandIcon
            ? MakeGarbageCollected<PseudoElement>(parent, id)
            : PseudoElement::Create(parent, id);
    static_cast<Node*>(pseudo)->InsertedInto(*parent);
    return pseudo;
  }
};

TEST_F(PseudoElementDataTest, SetGetClear) {
  auto* data = MakeGarbageCollected<PseudoElementData>();

  EXPECT_FALSE(data->HasPseudoElements());
  EXPECT_TRUE(data->GetPseudoElements().empty());
  EXPECT_EQ(nullptr, data->GetPseudoElement(kPseudoIdBefore));

  // Populate within inline capacity (::before, ::after) and spill past it.
  PseudoElement* before = CreatePseudoElement(kPseudoIdBefore);
  PseudoElement* after = CreatePseudoElement(kPseudoIdAfter);
  PseudoElement* backdrop = CreatePseudoElement(kPseudoIdBackdrop);
  PseudoElement* skeleton = CreatePseudoElement(kPseudoIdSkeleton);
  PseudoElement* expand_icon = CreatePseudoElement(kPseudoIdExpandIcon);
  PseudoElement* overscroll =
      CreatePseudoElement(kPseudoIdOverscrollAreaParent);

  data->SetPseudoElement(kPseudoIdBefore, before);
  data->SetPseudoElement(kPseudoIdAfter, after);
  data->SetPseudoElement(kPseudoIdBackdrop, backdrop);
  data->SetPseudoElement(kPseudoIdSkeleton, skeleton);
  data->SetPseudoElement(kPseudoIdExpandIcon, expand_icon);
  data->SetPseudoElement(kPseudoIdOverscrollAreaParent, overscroll);

  EXPECT_TRUE(data->HasPseudoElements());
  EXPECT_EQ(before, data->GetPseudoElement(kPseudoIdBefore));
  EXPECT_EQ(after, data->GetPseudoElement(kPseudoIdAfter));
  EXPECT_EQ(backdrop, data->GetPseudoElement(kPseudoIdBackdrop));
  EXPECT_EQ(skeleton, data->GetPseudoElement(kPseudoIdSkeleton));
  EXPECT_EQ(expand_icon, data->GetPseudoElement(kPseudoIdExpandIcon));
  EXPECT_EQ(overscroll, data->GetPseudoElement(kPseudoIdOverscrollAreaParent));
  EXPECT_EQ(nullptr, data->GetPseudoElement(kPseudoIdMarker));

  EXPECT_THAT(data->GetPseudoElements(),
              testing::UnorderedElementsAre(before, after, backdrop, skeleton,
                                            expand_icon, overscroll));

  // Overwriting a slot replaces the existing pseudo-element.
  PseudoElement* before2 = CreatePseudoElement(kPseudoIdBefore);
  data->SetPseudoElement(kPseudoIdBefore, before2);
  EXPECT_EQ(before2, data->GetPseudoElement(kPseudoIdBefore));

  // Clearing a single slot leaves the rest intact.
  data->SetPseudoElement(kPseudoIdAfter, nullptr);
  EXPECT_EQ(nullptr, data->GetPseudoElement(kPseudoIdAfter));
  EXPECT_TRUE(data->HasPseudoElements());

  // ClearPseudoElements() clears every slot including ::skeleton.
  data->ClearPseudoElements();
  EXPECT_FALSE(data->HasPseudoElements());
  EXPECT_TRUE(data->GetPseudoElements().empty());
  EXPECT_EQ(nullptr, data->GetPseudoElement(kPseudoIdSkeleton));
  EXPECT_EQ(nullptr, data->GetPseudoElement(kPseudoIdBefore));
}

TEST_F(PseudoElementDataTest, RangePredicates) {
  auto* data = MakeGarbageCollected<PseudoElementData>();

  EXPECT_FALSE(data->HasAXIncludedPseudos());
  EXPECT_FALSE(data->HasScrollButtonOrMarkerGroupPseudos());

  // Non-AX pseudo-elements should not trigger either predicate.
  for (PseudoId id : {kPseudoIdBackdrop, kPseudoIdFirstLetter,
                      kPseudoIdSkeleton, kPseudoIdOverscrollAreaParent}) {
    data->SetPseudoElement(id, CreatePseudoElement(id));
    EXPECT_FALSE(data->HasAXIncludedPseudos());
    EXPECT_FALSE(data->HasScrollButtonOrMarkerGroupPseudos());
    data->SetPseudoElement(id, nullptr);
  }

  // AX-included but not scroll-button/marker-group.
  for (PseudoId id : {kPseudoIdBefore, kPseudoIdAfter, kPseudoIdMarker,
                      kPseudoIdScrollMarker}) {
    data->SetPseudoElement(id, CreatePseudoElement(id));
    EXPECT_TRUE(data->HasAXIncludedPseudos());
    EXPECT_FALSE(data->HasScrollButtonOrMarkerGroupPseudos());
    data->SetPseudoElement(id, nullptr);
    EXPECT_FALSE(data->HasAXIncludedPseudos());
  }

  // Scroll-button and scroll-marker-group pseudos trigger both predicates.
  for (PseudoId id :
       {kPseudoIdScrollMarkerGroupBefore, kPseudoIdScrollMarkerGroupAfter,
        kPseudoIdScrollButtonBlockStart, kPseudoIdScrollButtonInlineStart,
        kPseudoIdScrollButtonInlineEnd, kPseudoIdScrollButtonBlockEnd}) {
    data->SetPseudoElement(id, CreatePseudoElement(id));
    EXPECT_TRUE(data->HasAXIncludedPseudos());
    EXPECT_TRUE(data->HasScrollButtonOrMarkerGroupPseudos());
    data->SetPseudoElement(id, nullptr);
    EXPECT_FALSE(data->HasAXIncludedPseudos());
    EXPECT_FALSE(data->HasScrollButtonOrMarkerGroupPseudos());
  }
}

}  // namespace blink
