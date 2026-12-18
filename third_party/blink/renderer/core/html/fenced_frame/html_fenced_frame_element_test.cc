// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/fenced_frame/html_fenced_frame_element.h"

#include "base/test/scoped_feature_list.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/inspector/inspector_issue_storage.h"
#include "third_party/blink/renderer/core/inspector/protocol/audits.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

class HTMLFencedFrameElementTest : private ScopedFencedFramesForTest,
                                   public RenderingTest {
 public:
  HTMLFencedFrameElementTest()
      : ScopedFencedFramesForTest(true),
        RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {
    enabled_feature_list_.InitWithFeaturesAndParameters(
        {{blink::features::kFencedFrames, {}}}, {/* disabled_features */});
  }

 private:
  base::test::ScopedFeatureList enabled_feature_list_;
};

TEST_F(HTMLFencedFrameElementTest, ReportFencedFrameRemovalOnCreation) {
  Document& doc = GetDocument();
  InspectorIssueStorage& storage = doc.GetPage()->GetInspectorIssueStorage();
  wtf_size_t initial_size = storage.size();

  MakeGarbageCollected<HTMLFencedFrameElement>(doc);
  EXPECT_EQ(initial_size + 1, storage.size());

  auto* issue = storage.at(initial_size);
  EXPECT_EQ(protocol::Audits::InspectorIssueCodeEnum::DeprecationIssue,
            issue->getCode());
  ASSERT_TRUE(issue->getDetails()->hasDeprecationIssueDetails());
  EXPECT_EQ("FencedFrame",
            issue->getDetails()->getDeprecationIssueDetails()->getType());

  // Verify that the deprecation use counter was also bumped.
  EXPECT_TRUE(doc.IsUseCounted(WebFeature::kHTMLFencedFrameElement));
}

}  // namespace blink
