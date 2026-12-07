// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/fragment_data.h"

#include "base/test/gtest_util.h"
#include "third_party/blink/renderer/core/paint/find_properties_needing_update.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"

namespace blink {

class FragmentDataTest : public RenderingTest {};

TEST_F(FragmentDataTest, PreClip) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #target {
        width: 400px; height: 400px; position: absolute;
        clip: rect(0, 50px, 100px, 0);
        clip-path: inset(0%);
        filter: blur(10px);
      }
    </style>
    <div id='target'></div>
  )HTML");

  LayoutObject* target = GetLayoutObjectByElementId("target");
  const ObjectPaintProperties* properties =
      target->FirstFragment().PaintProperties();
  EXPECT_TRUE(properties->ClipPathClip());
  EXPECT_TRUE(properties->CssClip());
  EXPECT_TRUE(properties->PixelMovingFilterClipExpander());
  EXPECT_EQ(properties->CssClip(),
            properties->PixelMovingFilterClipExpander()->Parent());
  EXPECT_EQ(properties->ClipPathClip(), properties->CssClip()->Parent());
  EXPECT_EQ(properties->ClipPathClip()->Parent(),
            &target->FirstFragment().PreClip());
}

#if DCHECK_IS_ON()
TEST_F(FragmentDataTest, FindPropertiesNeedingUpdateChecksMutations) {
  SetBodyInnerHTML(R"HTML(
    <div id="target" style="opacity: 0.5; width: 10px; height: 10px;"></div>
  )HTML");

  LayoutObject* target = GetLayoutObjectByElementId("target");
  ASSERT_TRUE(target->FirstFragment().PaintProperties()->Effect());
  ASSERT_TRUE(target->FirstFragment().HasLocalBorderBoxProperties());

  EXPECT_DCHECK_DEATH({
    FindPropertiesNeedingUpdateScope scope(*target, target->FirstFragment(),
                                           /*force_subtree_update=*/false);
    target->GetMutableForPainting()
        .FirstFragment()
        .EnsurePaintProperties()
        .ClearEffect();
  });

  EXPECT_DCHECK_DEATH({
    FindPropertiesNeedingUpdateScope scope(*target, target->FirstFragment(),
                                           /*force_subtree_update=*/false);
    target->GetMutableForPainting().FirstFragment().SetLocalBorderBoxProperties(
        PropertyTreeState::Root());
  });
}
#endif

}  // namespace blink
