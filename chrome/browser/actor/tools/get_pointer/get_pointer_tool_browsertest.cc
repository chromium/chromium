// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool.h"

#include <memory>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_surface_handle.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_result_builder.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_request.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_result.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "components/actor/core/actor_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/geometry/point_f.h"
#include "url/gurl.h"

namespace actor {
namespace {

class ActorGetPointerToolBrowserTest : public ActorToolsTest {
 public:
  explicit ActorGetPointerToolBrowserTest(bool enable_tool = true) {
    feature_list_.InitWithFeatureState(kActorGetPointerTool, enable_tool);
  }

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// The tool answers with an image and a description of the place that the
// request says the user pointed at.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest, GetPointer) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "document.body.innerHTML = \"<button style='position: fixed; left: 0; "
      "top: 0; width: 100%; height: 100%'>Buy</button>\";"));
  content::WaitForCopyableViewInWebContents(web_contents());

  std::unique_ptr<ToolRequest> request =
      std::make_unique<GetPointerToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          std::vector<PointerLocation>{
              {.point = gfx::PointF(30, 18), .is_press = true}},
          GetPointerResultOptions(), TestTimeouts::action_timeout());
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(result.Get().size(), 1u);
  const ToolResult& tool_result = result.Get()[0].tool_result;
  EXPECT_FALSE(
      tool_result.deprecated_action_result()->requires_page_stabilization);
  ASSERT_NE(tool_result.data(), nullptr);
  const GetPointerToolResult* pointer =
      tool_result.data()->As<GetPointerToolResult>();
  ASSERT_NE(pointer, nullptr);

  EXPECT_EQ(pointer->dict.FindStr("status"), "ok");
  const base::ListValue* points = pointer->dict.FindList("points");
  ASSERT_TRUE(points);
  ASSERT_EQ(points->size(), 1u);
  const base::DictValue& point = points->front().GetDict();
  EXPECT_EQ(point.FindStr("kind"), "press");
  EXPECT_TRUE(point.FindDict("node"));
  EXPECT_FALSE(gfx::JPEGCodec::Decode(pointer->image_data).isNull());
}

}  // namespace
}  // namespace actor
