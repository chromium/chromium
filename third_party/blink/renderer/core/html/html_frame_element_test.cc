// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/html_frame_element.h"

#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_init.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

class HTMLFrameElementTest : public testing::Test {
  test::TaskEnvironment task_environment_;
};

class HTMLFrameElementSimTest : public SimTest {};

TEST_F(HTMLFrameElementSimTest, SrcdocUseCounter) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  main_resource.Complete("<iframe srcdoc='<p>iframe</p>'></iframe>");

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kHTMLFrameElementSrcdoc));
  auto* frame = MakeGarbageCollected<HTMLFrameElement>(GetDocument());
  frame->setAttribute(html_names::kSrcdocAttr, g_empty_atom);
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kHTMLFrameElementSrcdoc));

  GetDocument().ClearUseCounterForTesting(WebFeature::kHTMLFrameElementSrcdoc);
  frame->removeAttribute(html_names::kSrcdocAttr);
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kHTMLFrameElementSrcdoc));
}

TEST_F(HTMLFrameElementSimTest, ParsedSrcdocUseCounter) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  main_resource.Complete("<frameset><frame srcdoc='<p>frame</p>'></frameset>");

  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kHTMLFrameElementSrcdoc));
}

// Test that the correct container policy is constructed on a frame element.
// Frame elements do not have any container-policy related attributes, but the
// fullscreen feature should be unconditionally disabled.
TEST_F(HTMLFrameElementTest, DefaultContainerPolicy) {
  const KURL document_url("http://example.com");
  ScopedNullExecutionContext execution_context;
  auto* document = MakeGarbageCollected<Document>(
      DocumentInit::Create()
          .ForTest(execution_context.GetExecutionContext())
          .WithURL(document_url));

  auto* frame_element = MakeGarbageCollected<HTMLFrameElement>(*document);

  frame_element->setAttribute(html_names::kSrcAttr,
                              AtomicString("http://example.net/"));
  frame_element->UpdateContainerPolicyForTests();

  const network::ParsedPermissionsPolicy& container_policy =
      frame_element->GetFramePolicy().container_policy;
  EXPECT_EQ(2UL, container_policy.size());
  // Fullscreen should be disabled in this frame
  EXPECT_EQ(network::mojom::PermissionsPolicyFeature::kFullscreen,
            container_policy[0].feature);
  EXPECT_TRUE(container_policy[0].allowed_origins.empty());
  EXPECT_GE(false, container_policy[0].matches_all_origins);
}

}  // namespace blink
