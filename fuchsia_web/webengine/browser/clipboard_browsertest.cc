// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/time/time.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "content/public/test/browser_test.h"
#include "fuchsia_web/common/test/frame_for_test.h"
#include "fuchsia_web/common/test/frame_test_util.h"
#include "fuchsia_web/common/test/test_navigation_listener.h"
#include "fuchsia_web/webengine/browser/context_impl.h"
#include "fuchsia_web/webengine/browser/frame_impl.h"
#include "fuchsia_web/webengine/test/test_data.h"
#include "fuchsia_web/webengine/test/web_engine_browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"

namespace {

class ClipboardTest : public WebEngineBrowserTest {
 public:
  ClipboardTest() { set_test_server_root(base::FilePath(kTestServerRoot)); }
  ~ClipboardTest() override = default;

  ClipboardTest(const ClipboardTest&) = delete;
  ClipboardTest& operator=(const ClipboardTest&) = delete;
};

// Verifies that the browser-side clipboard read check requires recent user
// interaction with the page.
IN_PROC_BROWSER_TEST_F(ClipboardTest, PasteRequiresRecentInteraction) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL kUrl(embedded_test_server()->GetURL("/title1.html"));

  auto frame =
      FrameForTest::Create(context(), fuchsia::web::CreateFrameParams());
  ASSERT_TRUE(LoadUrlAndExpectResponse(frame.GetNavigationController(),
                                       fuchsia::web::LoadUrlParams(),
                                       kUrl.spec()));
  frame.navigation_listener().RunUntilUrlEquals(kUrl);

  content::WebContents* web_contents = context_impl()
                                           ->GetFrameImplForTest(&frame.ptr())
                                           ->web_contents_for_test();
  ASSERT_TRUE(web_contents);
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  content::ContentBrowserClient* client =
      content::GetContentClientForTesting()->browser();

  // No user input has been received yet.
  ASSERT_FALSE(web_contents->HasRecentInteraction());
  EXPECT_FALSE(client->IsClipboardPasteAllowed(rfh));

  rfh->GetRenderWidgetHost()->SimulateUserInteraction(blink::WebMouseEvent(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now()));
  ASSERT_TRUE(web_contents->HasRecentInteraction());
  EXPECT_TRUE(client->IsClipboardPasteAllowed(rfh));
}

}  // namespace
