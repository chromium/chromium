// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/forms/html_range_group_element.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/html_unknown_element.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

class HTMLRangeGroupElementTest : public PageTestBase {};

TEST_F(HTMLRangeGroupElementTest, CreatesRangeGroupElementWhenFeatureEnabled) {
  ScopedRangeGroupForTest scoped_feature(/*enabled=*/true);
  SetBodyInnerHTML(
      "<rangegroup id=group><input id=child type=range></rangegroup>");

  auto* const group = To<HTMLRangeGroupElement>(
      GetDocument().getElementById(AtomicString("group")));
  auto* const control = static_cast<HTMLFormControlElement*>(group);
  Element* const child = GetDocument().getElementById(AtomicString("child"));

  ASSERT_TRUE(child);
  EXPECT_FALSE(group->UserAgentShadowRoot());
  EXPECT_EQ(control->FormControlType(),
            mojom::blink::FormControlType::kRangeGroup);

  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(child->GetLayoutObject());
}

TEST_F(HTMLRangeGroupElementTest, CreatesUnknownElementWhenFeatureDisabled) {
  ScopedRangeGroupForTest scoped_feature(/*enabled=*/false);
  SetBodyInnerHTML("<rangegroup id=group></rangegroup>");
  GetDocument().GetSettings()->SetScriptEnabled(true);

  Element* const group = GetDocument().getElementById(AtomicString("group"));
  ASSERT_TRUE(group);
  EXPECT_TRUE(IsA<HTMLUnknownElement>(group));

  ClassicScript::CreateUnspecifiedScript(
      "document.body.dataset.constructorType = "
      "typeof HTMLRangeGroupElement;")
      ->RunScript(GetDocument().domWindow());
  EXPECT_EQ(
      GetDocument().body()->getAttribute(AtomicString("data-constructor-type")),
      "undefined");
}

}  // namespace blink
