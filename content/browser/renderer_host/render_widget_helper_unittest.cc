// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/render_widget_helper.h"

#include <stdint.h>

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/unguessable_token.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"

namespace content {

// Regression test for crbug.com/574921026.
TEST(RenderWidgetHelperTest, HasStoredDevToolsFrameToken) {
  BrowserTaskEnvironment task_environment;
  auto helper = base::MakeRefCounted<RenderWidgetHelper>();

  const blink::LocalFrameToken frame_token;
  const base::UnguessableToken devtools_frame_token =
      base::UnguessableToken::Create();
  const base::UnguessableToken devtools_navigation_token =
      base::UnguessableToken::Create();
  EXPECT_FALSE(helper->HasStoredDevToolsFrameToken(devtools_frame_token));

  helper->StoreNextFrameRoutingID(helper->GetNextRoutingID(), frame_token,
                                  devtools_frame_token, blink::DocumentToken(),
                                  devtools_navigation_token,
                                  /*sandbox_origin_token=*/nullptr);
  EXPECT_TRUE(helper->HasStoredDevToolsFrameToken(devtools_frame_token));
  // Only the DevTools frame token is the ID of a DevTools agent host.
  EXPECT_FALSE(helper->HasStoredDevToolsFrameToken(frame_token.value()));
  EXPECT_FALSE(helper->HasStoredDevToolsFrameToken(devtools_navigation_token));
  EXPECT_FALSE(
      helper->HasStoredDevToolsFrameToken(base::UnguessableToken::Create()));

  // The token goes to the frame when the renderer creates the frame.
  int32_t routing_id;
  base::UnguessableToken taken_devtools_frame_token;
  blink::DocumentToken taken_document_token;
  base::UnguessableToken taken_devtools_navigation_token;
  std::unique_ptr<base::UnguessableToken> taken_sandbox_origin_token;
  ASSERT_TRUE(helper->TakeStoredDataForFrameToken(
      frame_token, routing_id, taken_devtools_frame_token, taken_document_token,
      taken_devtools_navigation_token, taken_sandbox_origin_token));
  EXPECT_EQ(devtools_frame_token, taken_devtools_frame_token);
  EXPECT_FALSE(helper->HasStoredDevToolsFrameToken(devtools_frame_token));
}

}  // namespace content
