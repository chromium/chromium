// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/actor/tools/get_screenshot_tool_request.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "chrome/browser/actor/tools/type_tool_request.h"
#include "chrome/browser/optimization_guide/mock_remote_model_executor.h"
#include "chrome/browser/ttc/app/app_browser_test_base.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/streaming/ttc.pb.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/protobuf/src/google/protobuf/message_lite.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "url/gurl.h"

namespace ttc {

using base::test::TestFuture;
namespace proto = optimization_guide::proto;

namespace {

std::string PrintToolResponse(const proto::ToolResponse& response) {
  base::DictValue dict;
  dict.Set("call_id", response.call_id());
  dict.Set("name", response.name());
  if (std::optional<base::Value> parsed_json = base::JSONReader::Read(
          response.response_json(), base::JSON_PARSE_RFC)) {
    dict.Set("response_json", std::move(*parsed_json));
  } else {
    dict.Set("response_json", response.response_json());
  }
  std::optional<std::string> json =
      base::WriteJsonWithOptions(dict, base::OPTIONS_PRETTY_PRINT);
  CHECK(json);
  base::ReplaceSubstringsAfterOffset(&*json, 0, "\r\n", "\n");
  return std::string(base::TrimWhitespaceASCII(*json, base::TRIM_TRAILING));
}

}  // namespace

// Tests tool call request/response serialization across the full TTC stack,
// from incoming server ToolCall frames to outgoing client ToolResponse frames.
class TtcToolsProtocolBrowserTest : public AppBrowserTestBase {
 public:
  TtcToolsProtocolBrowserTest() = default;
  ~TtcToolsProtocolBrowserTest() override = default;

 protected:
  void StartLiveSession() {
    StartSessionAndConnectBackend();
    RespondSessionStatus(proto::SessionStatusResponse::STATE_CONNECTED,
                         "session_1");
    ASSERT_EQ(session_controller()->GetSessionLifecycle(),
              SessionLifecycle::kLive);
  }

  proto::ToolResponse SendToolCallAndWaitForResponse(
      std::string_view tool_name,
      const base::DictValue& arguments = base::DictValue()) {
    TestFuture<proto::ToolResponse> tool_response;
    ON_CALL(*model_execution_session(), Send)
        .WillByDefault(
            [&tool_response](const google::protobuf::MessageLite& message) {
              proto::TtcClientFrame frame;
              ASSERT_TRUE(frame.ParseFromString(message.SerializeAsString()));
              if (frame.has_tool_response() && !tool_response.IsReady()) {
                tool_response.SetValue(frame.tool_response());
              }
            });
    base::ScopedClosureRunner reset_send(base::BindLambdaForTesting([this]() {
      if (model_execution_session()) {
        ON_CALL(*model_execution_session(), Send)
            .WillByDefault(testing::Return());
      }
    }));

    proto::TtcServerFrame tool_frame;
    proto::ToolCall* tool_call =
        tool_frame.mutable_tool_call_batch()->add_tool_calls();
    tool_call->set_call_id("call_" + base::NumberToString(next_call_id_++));
    tool_call->set_name(std::string(tool_name));
    if (!arguments.empty()) {
      std::optional<std::string> args_json = base::WriteJson(arguments);
      CHECK(args_json);
      tool_call->set_arguments_json(std::move(*args_json));
    }
    SimulateResponse(tool_frame);

    return tool_response.Take();
  }

  proto::ToolResponse SendAndWaitForResponseOpenUrl(const GURL& url,
                                                    bool new_tab = false) {
    return SendToolCallAndWaitForResponse(
        actor::OpenUrlToolRequest::kModelFacingName,
        base::DictValue()
            .Set(actor::OpenUrlToolRequest::kUrlParam, url.spec())
            .Set(actor::OpenUrlToolRequest::kNewTabParam, new_tab));
  }

  proto::ToolResponse SendAndWaitForResponseTypeTool(
      content::RenderFrameHost* frame,
      std::string_view selector,
      std::string_view text,
      bool follow_by_enter = false) {
    std::optional<int> input_id = content::GetDOMNodeId(*frame, selector);
    CHECK(input_id);
    std::string document_id = optimization_guide::DocumentIdentifierUserData::
                                  GetOrCreateForCurrentDocument(frame)
                                      ->serialized_token();
    return SendToolCallAndWaitForResponse(
        actor::TypeToolRequest::kModelFacingName,
        base::DictValue()
            .Set(actor::TypeToolRequest::kDomNodeIdParam,
                 base::DictValue()
                     .Set("document_id", document_id)
                     .Set("dom_node_id", *input_id))
            .Set(actor::TypeToolRequest::kTextParam, text)
            .Set(actor::TypeToolRequest::kFollowByEnterParam, follow_by_enter));
  }

  proto::ToolResponse SendAndWaitForResponseGetScreenshot() {
    return SendToolCallAndWaitForResponse(
        actor::GetScreenshotToolRequest::kModelFacingName);
  }

 private:
  int next_call_id_ = 1;
};

class TtcToolsProtocolGetScreenshotBrowserTest
    : public TtcToolsProtocolBrowserTest {
 public:
  TtcToolsProtocolGetScreenshotBrowserTest() {
    screenshot_feature_list_.InitAndEnableFeature(kTtcGetScreenshot);
  }

 private:
  base::test::ScopedFeatureList screenshot_feature_list_;
};

IN_PROC_BROWSER_TEST_F(TtcToolsProtocolBrowserTest,
                       SuccessfulToolWithoutExtraData) {
  StartLiveSession();

  const GURL target_url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  const proto::ToolResponse response =
      SendAndWaitForResponseOpenUrl(target_url, /*new_tab=*/false);

  EXPECT_EQ(PrintToolResponse(response), R"({
   "call_id": "call_1",
   "name": "open_url",
   "response_json": {
      "status": "ok"
   }
})");
}

IN_PROC_BROWSER_TEST_F(TtcToolsProtocolBrowserTest,
                       SuccessfulToolWithExtraData) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/textinput/simple_textinput.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  StartLiveSession();

  // Requesting `follow_by_enter = true` without cached APC causes policy to
  // strip Enter and attach `"submitted": false` to the tool's response dict.
  const proto::ToolResponse response = SendAndWaitForResponseTypeTool(
      web_contents()->GetPrimaryMainFrame(), "input#text_id", "kittens",
      /*follow_by_enter=*/true);

  EXPECT_EQ(PrintToolResponse(response), R"({
   "call_id": "call_1",
   "name": "type",
   "response_json": {
      "status": "ok",
      "submitted": false
   }
})");
}

IN_PROC_BROWSER_TEST_F(TtcToolsProtocolGetScreenshotBrowserTest,
                       SuccessfulToolWithVisualContent) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  StartLiveSession();

  const proto::ToolResponse response = SendAndWaitForResponseGetScreenshot();

  ASSERT_TRUE(response.has_visual_content());
  EXPECT_EQ(response.visual_content().mime_type(), "image/jpeg");
  SkBitmap bitmap = gfx::JPEGCodec::Decode(
      base::as_byte_span(response.visual_content().image_data()));
  ASSERT_FALSE(bitmap.isNull());
  EXPECT_GT(bitmap.width(), 0);
  EXPECT_GT(bitmap.height(), 0);

  EXPECT_EQ(PrintToolResponse(response),
            base::StringPrintf(R"({
   "call_id": "call_1",
   "name": "get_screenshot",
   "response_json": {
      "height": %d,
      "status": "ok",
      "width": %d
   }
})",
                               bitmap.height(), bitmap.width()));
}

IN_PROC_BROWSER_TEST_F(TtcToolsProtocolBrowserTest, FailingToolCall) {
  StartLiveSession();

  const proto::ToolResponse response = SendToolCallAndWaitForResponse(
      actor::OpenUrlToolRequest::kModelFacingName);

  EXPECT_EQ(PrintToolResponse(response), R"({
   "call_id": "call_1",
   "name": "open_url",
   "response_json": {
      "error": {
         "code": 22,
         "message": "Missing or empty url argument"
      }
   }
})");
}

}  // namespace ttc
