// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/js_features/context_menu/context_menu_java_script_feature.h"

#import <CoreGraphics/CoreGraphics.h>

#import <memory>
#import <optional>
#import <string>
#import <utility>

#import "base/functional/bind.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/test_future.h"
#import "ios/web/js_messaging/java_script_feature_manager.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/navigation/referrer.h"
#import "ios/web/public/test/web_test_with_web_state.h"
#import "ios/web/public/ui/context_menu_params.h"
#import "ios/web/public/web_state.h"
#import "net/http/http_status_code.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"
#import "testing/gtest_mac.h"
#import "url/gurl.h"

using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace web {
namespace {

// Serves a single static HTML response at `path`.
std::unique_ptr<net::test_server::HttpResponse> ServeHtml(
    const std::string& path,
    const std::string& html,
    const net::test_server::HttpRequest& request) {
  if (request.GetURL().path() != path) {
    return nullptr;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");
  response->set_content(html);
  return response;
}

}  // namespace

class ContextMenuJavaScriptFeatureTest : public WebTestWithWebState {
 protected:
  using ElementDetailsFuture =
      base::test::TestFuture<std::string, ContextMenuParams>;

  void SetUp() override {
    WebTestWithWebState::SetUp();
    web_state()->GetView().frame = CGRectMake(0.0, 0.0, 250.0, 250.0);
  }

  ContextMenuJavaScriptFeature* feature() {
    return ContextMenuJavaScriptFeature::FromBrowserState(GetBrowserState());
  }

  // Creates and starts an `EmbeddedTestServer` serving `html` at `path`.
  // Returns nullptr if the server fails to start.
  std::unique_ptr<net::EmbeddedTestServer> StartSinglePageServer(
      const std::string& path,
      const std::string& html) {
    auto server = std::make_unique<net::EmbeddedTestServer>();
    server->RegisterRequestHandler(base::BindRepeating(&ServeHtml, path, html));
    if (!server->Start()) {
      return nullptr;
    }
    return server;
  }

  // Waits until `js_condition` evaluates to true in the main frame and
  // `expected_frame_count` frames are registered in `WebFramesManager`.
  [[nodiscard]] bool WaitForFramesReady(NSString* js_condition,
                                        size_t expected_frame_count) {
    WebFramesManager* frames_manager =
        feature()->GetWebFramesManager(web_state());
    return WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return [ExecuteJavaScript(js_condition) boolValue] &&
             frames_manager->GetAllWebFrames().size() == expected_frame_count;
    });
  }

  // Calls `GetElementAtPoint` for `request_id` at `point`, waits for the
  // callback, verifies the returned request ID matches, and returns the
  // resulting `ContextMenuParams` (or `std::nullopt` on timeout).
  std::optional<ContextMenuParams> FetchElementAtPoint(
      const std::string& request_id,
      CGPoint point) {
    ElementDetailsFuture future;
    feature()->GetElementAtPoint(
        web_state(), request_id, point,
        future.GetCallback<const std::string&, const ContextMenuParams&>());
    if (!future.Wait()) {
      return std::nullopt;
    }
    auto [callback_request_id, params] = future.Take();
    EXPECT_EQ(request_id, callback_request_id);
    return std::move(params);
  }
};

TEST_F(ContextMenuJavaScriptFeatureTest, FetchLinkElement) {
  NSString* html =
      @"<html><head>"
       "<style>body { font-size:14em; }</style>"
       "<meta name=\"viewport\" content=\"user-scalable=no, width=100\">"
       "</head><body><p><a href=\"http://destination/\"> "
       "link</a></p></body></html>";
  LoadHtml(html);

  std::string request_id("123");

  __block bool callback_called = false;
  ContextMenuJavaScriptFeature::FromBrowserState(GetBrowserState())
      ->GetElementAtPoint(
          web_state(), request_id, CGPointMake(10.0, 10.0),
          base::BindOnce(^(const std::string& callback_request_id,
                           const web::ContextMenuParams& params) {
            EXPECT_EQ(request_id, callback_request_id);
            EXPECT_EQ(true, params.is_main_frame);
            EXPECT_EQ(url::Origin::Create(GURL("https://chromium.test/")),
                      params.frame_security_origin);
            EXPECT_NSEQ(@"link", params.text);
            EXPECT_NSEQ(nil, params.title_attribute);
            EXPECT_NSEQ(nil, params.alt_text);
            EXPECT_EQ("http://destination/", params.link_url.spec());
            EXPECT_EQ("", params.src_url.spec());
            EXPECT_EQ(web::ReferrerPolicyDefault, params.referrer_policy);
            callback_called = true;
          }));

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return callback_called;
  }));
}

TEST_F(ContextMenuJavaScriptFeatureTest, FetchImageElement) {
  net::EmbeddedTestServer test_server;
  test_server.ServeFilesFromSourceDirectory(
      base::FilePath("ios/testing/data/http_server_files/"));
  ASSERT_TRUE(test_server.Start());

  NSString* html =
      @"<html><head>"
       "<style>body { font-size:14em; }</style>"
       "<meta name=\"viewport\" content=\"user-scalable=no, width=100\">"
       "</head><body><p><a href=\"http://destination/\"><img title=\"MyTitle\" "
       "alt=\"alt text\" height=100 width=100 "
       "src=\"chromium_logo.png\"/></a></p></body></html>";
  LoadHtml(html, test_server.base_url());

  std::string request_id("123");
  std::string expected_src_url =
      test_server.GetURL("/chromium_logo.png").spec();
  url::Origin expected_main_origin =
      url::Origin::Create(test_server.base_url());

  __block bool callback_called = false;
  ContextMenuJavaScriptFeature::FromBrowserState(GetBrowserState())
      ->GetElementAtPoint(
          web_state(), request_id, CGPointMake(10.0, 10.0),
          base::BindOnce(^(const std::string& callback_request_id,
                           const web::ContextMenuParams& params) {
            EXPECT_EQ(request_id, callback_request_id);
            EXPECT_EQ(true, params.is_main_frame);
            EXPECT_EQ(expected_main_origin, params.frame_security_origin);
            EXPECT_NSEQ(nil, params.text);
            EXPECT_NSEQ(@"MyTitle", params.title_attribute);
            EXPECT_NSEQ(@"alt text", params.alt_text);
            EXPECT_EQ("http://destination/", params.link_url.spec());
            EXPECT_EQ(expected_src_url, params.src_url.spec());
            callback_called = true;
          }));

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return callback_called;
  }));
}

// Tests that `GetElementAtPoint` successfully extracts parameters from a link
// element located inside a subframe (iframe), and populated params are correct
// (e.g. is_main_frame is false, frame_id and frame_security_origin match).
TEST_F(ContextMenuJavaScriptFeatureTest, FetchLinkElementInsideIframe) {
  web_state()->GetView().frame = CGRectMake(0.0, 0.0, 250.0, 250.0);

  net::EmbeddedTestServer test_server;
  test_server.ServeFilesFromSourceDirectory(
      base::FilePath("ios/testing/data/http_server_files/"));
  ASSERT_TRUE(test_server.Start());

  GURL iframe_url = test_server.GetURL("/link.html");
  NSString* iframe_src = base::SysUTF8ToNSString(iframe_url.spec());

  NSString* html = [NSString
      stringWithFormat:
          @"<html><head>"
           "<style>body { font-size:14em; }</style>"
           "<meta name=\"viewport\" content=\"user-scalable=no, width=100\">"
           "</head><body>"
           "<iframe id='iframe' src='%@' "
           "style='width:100px;height:100px;border:none;'></iframe>"
           "</body></html>",
          iframe_src];

  LoadHtml(html, test_server.base_url());

  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    id iframe_exists =
        ExecuteJavaScript(@"document.getElementById('iframe') !== null");
    if (![iframe_exists boolValue]) {
      return NO;
    }
    id link_exists = ExecuteJavaScript(
        @"var iframe = document.getElementById('iframe');"
        @"iframe && iframe.contentDocument && "
        @"iframe.contentDocument.getElementById('link') !== null");
    return [link_exists boolValue];
  }));

  std::string request_id("123");

  __block web::WebFrame* iframe = nullptr;
  web::WebFramesManager* frames_manager =
      ContextMenuJavaScriptFeature::FromBrowserState(GetBrowserState())
          ->GetWebFramesManager(web_state());

  // Wait for the iframe to be registered in WebFramesManager.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
      if (!frame->IsMainFrame()) {
        iframe = frame;
        return YES;
      }
    }
    return NO;
  }));
  ASSERT_TRUE(iframe);
  std::string expected_iframe_id = iframe->GetFrameId();

  url::Origin expected_origin = url::Origin::Create(iframe_url);
  std::string expected_pony_url = test_server.GetURL("/pony.html").spec();

  // Retrieve the exact main frame coordinate of the link inside the iframe
  // dynamically.
  NSDictionary* tap_coords =
      ExecuteJavaScript(@"(function (){\n"
                        @"  var iframe = document.getElementById('iframe');\n"
                        @"  var iframe_rect = iframe.getBoundingClientRect();\n"
                        @"  var link_rect = "
                        @"iframe.contentDocument.getElementById('link')."
                        @"getBoundingClientRect();\n"
                        @"  return {\n"
                        @"    x: iframe_rect.left + window.pageXOffset + "
                        @"link_rect.left + link_rect.width / 2,\n"
                        @"    y: iframe_rect.top + window.pageYOffset + "
                        @"link_rect.top + link_rect.height / 2\n"
                        @"  };\n"
                        @"})();");
  ASSERT_TRUE(tap_coords);
  CGPoint tap_point =
      CGPointMake([tap_coords[@"x"] floatValue], [tap_coords[@"y"] floatValue]);

  __block bool callback_called = false;
  ContextMenuJavaScriptFeature::FromBrowserState(GetBrowserState())
      ->GetElementAtPoint(
          web_state(), request_id, tap_point,
          base::BindOnce(^(const std::string& callback_request_id,
                           const web::ContextMenuParams& params) {
            EXPECT_EQ(request_id, callback_request_id);
            EXPECT_EQ(false, params.is_main_frame);
            EXPECT_EQ(expected_iframe_id, params.frame_id);
            EXPECT_EQ(expected_origin, params.frame_security_origin);
            EXPECT_NSEQ(@"Link", params.text);
            EXPECT_EQ(expected_pony_url, params.link_url.spec());
            callback_called = true;
          }));

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return callback_called;
  }));
}

// Tests that `GetElementAtPoint` resolves a link inside a cross-origin iframe
// while hiding `org.chromium.contextMenuMessage` from page-world JavaScript.
TEST_F(ContextMenuJavaScriptFeatureTest,
       FetchLinkElementInsideCrossOriginIframeHidesMessage) {
  net::EmbeddedTestServer main_server;
  ASSERT_TRUE(main_server.Start());

  std::unique_ptr<net::EmbeddedTestServer> child_server = StartSinglePageServer(
      "/child.html",
      "<html><head><style>html,body{margin:0;padding:0;}</style><script>"
      "let seen = 0;"
      "function onMsg(e) {"
      "  if (!e.data || typeof e.data !== 'object') return;"
      "  if (e.data.type === 'org.chromium.contextMenuMessage') {"
      "    seen++;"
      "    window.top.postMessage({event: 'leaked'}, '*');"
      "  }"
      "}"
      "window.addEventListener('message', onMsg, true);"
      "window.addEventListener('message', (e) => {"
      "  onMsg(e);"
      "  if (e.data && e.data.type === 'test.query') {"
      "    window.top.postMessage({event: 'report', seen: seen}, '*');"
      "  }"
      "}, false);"
      "window.onmessage = onMsg;"
      "window.addEventListener('load', () => {"
      "  window.top.postMessage({event: 'ready'}, '*');"
      "});"
      "</script></head><body>"
      "<a id='link' href='http://cross-origin-destination/' "
      "style='display:block;width:200px;height:200px;'>CrossLink</a>"
      "</body></html>");
  ASSERT_TRUE(child_server);

  url::Origin main_origin = url::Origin::Create(main_server.base_url());
  url::Origin child_origin = url::Origin::Create(child_server->base_url());
  ASSERT_NE(main_origin, child_origin);

  GURL child_url = child_server->GetURL("/child.html");
  NSString* html = [NSString
      stringWithFormat:
          @"<html><head>"
           "<meta name='viewport' content='user-scalable=no, width=250'>"
           "<style>html,body{margin:0;padding:0;}</style>"
           "<script>"
           "window.childReady = false;"
           "window.leaked = false;"
           "window.report = null;"
           "window.addEventListener('message', (e) => {"
           "  if (!e.data) return;"
           "  if (e.data.event === 'ready') window.childReady = true;"
           "  if (e.data.event === 'leaked') window.leaked = true;"
           "  if (e.data.event === 'report') window.report = e.data;"
           "});"
           "</script></head><body>"
           "<iframe id='child' src='%@' "
           "style='position:fixed;top:0;left:0;width:200px;height:200px;"
           "border:none;'></iframe>"
           "</body></html>",
          base::SysUTF8ToNSString(child_url.spec())];
  LoadHtml(html, main_server.base_url());

  ASSERT_TRUE(WaitForFramesReady(@"window.childReady", 2u));

  std::optional<ContextMenuParams> params =
      FetchElementAtPoint("cross-origin-1", CGPointMake(50.0, 50.0));
  ASSERT_TRUE(params.has_value());
  EXPECT_FALSE(params->is_main_frame);
  EXPECT_EQ(child_origin, params->frame_security_origin);
  EXPECT_NSEQ(@"CrossLink", params->text);
  EXPECT_EQ("http://cross-origin-destination/", params->link_url.spec());

  ExecuteJavaScript(
      @"document.getElementById('child').contentWindow.postMessage("
      @"    {type: 'test.query'}, '*');");
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return [ExecuteJavaScript(@"window.report !== null") boolValue];
  }));

  NSDictionary* report = ExecuteJavaScript(@"window.report");
  ASSERT_TRUE(report);
  EXPECT_EQ(0, [report[@"seen"] intValue]);
  EXPECT_FALSE([ExecuteJavaScript(@"window.leaked") boolValue]);
}

// Tests that `GetElementAtPoint` traverses nested cross-origin iframes
// (Main -> cross-origin -> cross-origin).
TEST_F(ContextMenuJavaScriptFeatureTest,
       FetchLinkElementInsideNestedCrossOriginIframes) {
  net::EmbeddedTestServer main_server;
  ASSERT_TRUE(main_server.Start());

  std::unique_ptr<net::EmbeddedTestServer> leaf_server = StartSinglePageServer(
      "/leaf.html",
      "<html><head><style>html,body{margin:0;padding:0;}</style><script>"
      "window.addEventListener('load', () => {"
      "  window.top.postMessage({event: 'leaf-ready'}, '*');"
      "});"
      "</script></head><body>"
      "<a href='http://nested-cross-destination/' "
      "style='display:block;width:200px;height:200px;'>NestedCrossLink</a>"
      "</body></html>");
  ASSERT_TRUE(leaf_server);

  GURL leaf_url = leaf_server->GetURL("/leaf.html");
  std::string middle_html = base::StringPrintf(
      "<html><head><style>html,body{margin:0;padding:0;}</style></head><body>"
      "<iframe src='%s' "
      "style='position:fixed;top:0;left:0;width:200px;height:200px;"
      "border:none;'></iframe></body></html>",
      leaf_url.spec().c_str());

  std::unique_ptr<net::EmbeddedTestServer> middle_server =
      StartSinglePageServer("/middle.html", middle_html);
  ASSERT_TRUE(middle_server);

  url::Origin main_origin = url::Origin::Create(main_server.base_url());
  url::Origin middle_origin = url::Origin::Create(middle_server->base_url());
  url::Origin leaf_origin = url::Origin::Create(leaf_server->base_url());
  ASSERT_NE(main_origin, middle_origin);
  ASSERT_NE(middle_origin, leaf_origin);
  ASSERT_NE(main_origin, leaf_origin);

  NSString* html = [NSString
      stringWithFormat:
          @"<html><head>"
           "<meta name='viewport' content='user-scalable=no, width=250'>"
           "<style>html,body{margin:0;padding:0;}</style>"
           "<script>"
           "window.leafReady = false;"
           "window.addEventListener('message', (e) => {"
           "  if (e.data && e.data.event === 'leaf-ready') {"
           "    window.leafReady = true;"
           "  }"
           "});"
           "</script></head><body>"
           "<iframe src='%@' "
           "style='position:fixed;top:0;left:0;width:200px;height:200px;"
           "border:none;'></iframe>"
           "</body></html>",
          base::SysUTF8ToNSString(
              middle_server->GetURL("/middle.html").spec())];
  LoadHtml(html, main_server.base_url());

  ASSERT_TRUE(WaitForFramesReady(@"window.leafReady", 3u));

  std::optional<ContextMenuParams> params =
      FetchElementAtPoint("nested-cross", CGPointMake(50.0, 50.0));
  ASSERT_TRUE(params.has_value());
  EXPECT_FALSE(params->is_main_frame);
  EXPECT_EQ(leaf_origin, params->frame_security_origin);
  EXPECT_NSEQ(@"NestedCrossLink", params->text);
  EXPECT_EQ("http://nested-cross-destination/", params->link_url.spec());
}

// Tests that sibling-to-sibling, child-to-parent, and untrusted synthetic
// `MessageEvent` relays of an intercepted `requestId` are all ignored.
TEST_F(ContextMenuJavaScriptFeatureTest,
       RejectsUntrustedAndNonParentContextMenuMessages) {
  net::EmbeddedTestServer main_server;
  ASSERT_TRUE(main_server.Start());

  std::unique_ptr<net::EmbeddedTestServer> attacker_server =
      StartSinglePageServer(
          "/attacker.html",
          "<html><head><script>"
          "window.addEventListener('load', () => {"
          "  document.open();"
          "  window.addEventListener('message', (e) => {"
          "    if (!e.data ||"
          "        e.data.type !== 'org.chromium.contextMenuMessage') {"
          "      return;"
          "    }"
          "    const requestId = e.data.requestId;"
          "    window.top.postMessage("
          "        {event: 'intercepted', requestId: requestId}, '*');"
          "    const victim = window.parent.frames[1];"
          "    victim.postMessage({"
          "      type: 'org.chromium.contextMenuMessage',"
          "      requestId: requestId,"
          "      x: 50,"
          "      y: 50"
          "    }, '*');"
          "    victim.postMessage({type: 'test.ping'}, '*');"
          "    window.parent.postMessage({"
          "      type: 'org.chromium.contextMenuMessage',"
          "      requestId: requestId,"
          "      x: 150,"
          "      y: 50"
          "    }, '*');"
          "    window.parent.postMessage("
          "        {event: 'child-to-parent-done'}, '*');"
          "    victim.postMessage({"
          "      type: 'test.dispatchUntrusted',"
          "      requestId: requestId"
          "    }, '*');"
          "  }, true);"
          "  document.write('<html><body>attacker</body></html>');"
          "  document.close();"
          "  window.top.postMessage({event: 'attacker-ready'}, '*');"
          "});"
          "</script></head><body>init</body></html>");
  ASSERT_TRUE(attacker_server);

  std::unique_ptr<net::EmbeddedTestServer> victim_server =
      StartSinglePageServer(
          "/victim.html",
          "<html><head><style>html,body{margin:0;padding:0;}</style><script>"
          "window.addEventListener('message', (e) => {"
          "  if (!e.data) return;"
          "  if (e.data.type === 'test.ping') {"
          "    window.top.postMessage({event: 'victim-pong'}, '*');"
          "  } else if (e.data.type === 'test.dispatchUntrusted') {"
          "    window.dispatchEvent(new MessageEvent('message', {"
          "      data: {"
          "        type: 'org.chromium.contextMenuMessage',"
          "        requestId: e.data.requestId,"
          "        x: 50,"
          "        y: 50"
          "      },"
          "      source: window.parent"
          "    }));"
          "    window.top.postMessage({event: 'victim-untrusted-done'}, '*');"
          "  }"
          "});"
          "window.addEventListener('load', () => {"
          "  window.top.postMessage({event: 'victim-ready'}, '*');"
          "});"
          "</script></head><body>"
          "<a href='http://victim-secret/' "
          "style='display:block;width:100px;height:100px;'>VictimSecret</a>"
          "</body></html>");
  ASSERT_TRUE(victim_server);

  NSString* html = [NSString
      stringWithFormat:
          @"<html><head>"
           "<meta name='viewport' content='user-scalable=no, width=250'>"
           "<style>html,body{margin:0;padding:0;}</style>"
           "<script>"
           "window.attackerReady = false;"
           "window.victimReady = false;"
           "window.interceptedRequestId = null;"
           "window.victimPong = false;"
           "window.childToParentDone = false;"
           "window.victimUntrustedDone = false;"
           "window.mainSawContextMenu = false;"
           "window.addEventListener('message', (e) => {"
           "  if (!e.data) return;"
           "  if (e.data.type === 'org.chromium.contextMenuMessage') {"
           "    window.mainSawContextMenu = true;"
           "  }"
           "  if (e.data.event === 'attacker-ready') window.attackerReady = "
           "true;"
           "  if (e.data.event === 'victim-ready') window.victimReady = true;"
           "  if (e.data.event === 'intercepted') {"
           "    window.interceptedRequestId = e.data.requestId;"
           "  }"
           "  if (e.data.event === 'victim-pong') window.victimPong = true;"
           "  if (e.data.event === 'child-to-parent-done') {"
           "    window.childToParentDone = true;"
           "  }"
           "  if (e.data.event === 'victim-untrusted-done') {"
           "    window.victimUntrustedDone = true;"
           "  }"
           "});"
           "</script></head><body>"
           "<iframe id='attacker' src='%@' "
           "style='position:fixed;top:0;left:0;width:100px;height:100px;"
           "border:none;'></iframe>"
           "<iframe id='victim' src='%@' "
           "style='position:fixed;top:120px;left:0;width:100px;height:100px;"
           "border:none;'></iframe>"
           "<a href='http://main-secret/' "
           "style='position:fixed;top:0;left:120px;width:100px;height:100px;'>"
           "MainSecret</a>"
           "</body></html>",
          base::SysUTF8ToNSString(
              attacker_server->GetURL("/attacker.html").spec()),
          base::SysUTF8ToNSString(
              victim_server->GetURL("/victim.html").spec())];
  LoadHtml(html, main_server.base_url());

  ASSERT_TRUE(
      WaitForFramesReady(@"window.attackerReady && window.victimReady", 3u));

  ElementDetailsFuture pending_future;
  feature()->GetElementAtPoint(
      web_state(), "pending-req", CGPointMake(50.0, 50.0),
      pending_future
          .GetCallback<const std::string&, const ContextMenuParams&>());

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return
        [ExecuteJavaScript(@"window.victimPong && window.childToParentDone && "
                           @"window.victimUntrustedDone") boolValue];
  }));
  EXPECT_NSEQ(@"pending-req",
              ExecuteJavaScript(@"window.interceptedRequestId"));
  EXPECT_FALSE([ExecuteJavaScript(@"window.mainSawContextMenu") boolValue]);

  // Flush `FindElementResultHandler` IPC through both the main and victim
  // frames so any response from the forged relays would have arrived first.
  std::optional<ContextMenuParams> flush_params =
      FetchElementAtPoint("flush-req", CGPointMake(50.0, 170.0));
  ASSERT_TRUE(flush_params.has_value());
  EXPECT_EQ("http://victim-secret/", flush_params->link_url.spec());

  EXPECT_FALSE(pending_future.IsReady());
}

// Tests that malformed `org.chromium.contextMenuMessage` payloads posted by a
// direct parent (including empty/non-string `requestId`, non-finite/non-numeric
// coordinates, and shadowed `hasOwnProperty`) are suppressed and ignored.
TEST_F(ContextMenuJavaScriptFeatureTest, RejectsMalformedContextMenuMessages) {
  net::EmbeddedTestServer main_server;
  ASSERT_TRUE(main_server.Start());

  std::unique_ptr<net::EmbeddedTestServer> child_server = StartSinglePageServer(
      "/child.html",
      "<html><head><style>html,body{margin:0;padding:0;}</style><script>"
      "let seen = 0;"
      "window.addEventListener('message', (e) => {"
      "  if (!e.data || typeof e.data !== 'object') return;"
      "  if (e.data.type === 'org.chromium.contextMenuMessage') {"
      "    seen++;"
      "  } else if (e.data.type === 'test.query') {"
      "    window.top.postMessage({event: 'report', seen: seen}, '*');"
      "  }"
      "});"
      "window.addEventListener('load', () => {"
      "  window.top.postMessage({event: 'ready'}, '*');"
      "});"
      "</script></head><body>"
      "<a href='http://child-destination/' "
      "style='display:block;width:100px;height:100px;'>ChildLink</a>"
      "</body></html>");
  ASSERT_TRUE(child_server);

  NSString* html = [NSString
      stringWithFormat:
          @"<html><head>"
           "<meta name='viewport' content='user-scalable=no, width=250'>"
           "<style>html,body{margin:0;padding:0;}</style>"
           "<script>"
           "window.childReady = false;"
           "window.report = null;"
           "window.addEventListener('message', (e) => {"
           "  if (!e.data) return;"
           "  if (e.data.event === 'ready') window.childReady = true;"
           "  if (e.data.event === 'report') window.report = e.data;"
           "});"
           "</script></head><body>"
           "<iframe id='sink' src='about:blank' "
           "style='position:fixed;top:0;left:0;width:100px;height:100px;"
           "border:none;'></iframe>"
           "<iframe id='child' src='%@' "
           "style='position:fixed;top:120px;left:0;width:100px;height:100px;"
           "border:none;'></iframe>"
           "</body></html>",
          base::SysUTF8ToNSString(child_server->GetURL("/child.html").spec())];
  LoadHtml(html, main_server.base_url());

  ASSERT_TRUE(WaitForFramesReady(@"window.childReady", 3u));

  // Clear the sink frame's window listeners so `pending-req` stays registered
  // in `ContextMenuJavaScriptFeature` without triggering a response.
  ExecuteJavaScript(@"(function() {"
                    @"  const doc = "
                    @"      document.getElementById('sink').contentDocument;"
                    @"  doc.open();"
                    @"  doc.close();"
                    @"})()");

  ElementDetailsFuture pending_future;
  feature()->GetElementAtPoint(
      web_state(), "pending-req", CGPointMake(50.0, 50.0),
      pending_future
          .GetCallback<const std::string&, const ContextMenuParams&>());

  ExecuteJavaScript(
      @"(function() {"
      @"  const child = document.getElementById('child').contentWindow;"
      @"  const type = 'org.chromium.contextMenuMessage';"
      @"  const payloads = ["
      @"    {type, requestId: '', x: 50, y: 50},"
      @"    {type, requestId: 123, x: 50, y: 50},"
      @"    {type, requestId: 'pending-req', x: NaN, y: 50},"
      @"    {type, requestId: 'pending-req', x: Infinity, y: 50},"
      @"    {type, requestId: 'pending-req', x: '50', y: 50},"
      @"    {type, requestId: 'pending-req', x: 50, y: NaN},"
      @"    {type, requestId: 'pending-req', x: 50, y: -Infinity},"
      @"    {type, requestId: 'pending-req', x: 50, y: '50'},"
      @"    {hasOwnProperty: 1, type},"
      @"  ];"
      @"  for (const payload of payloads) {"
      @"    child.postMessage(payload, '*');"
      @"  }"
      @"  child.postMessage({type: 'test.query'}, '*');"
      @"})()");

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return [ExecuteJavaScript(@"window.report !== null") boolValue];
  }));

  NSDictionary* report = ExecuteJavaScript(@"window.report");
  ASSERT_TRUE(report);
  EXPECT_EQ(0, [report[@"seen"] intValue]);

  // Flush `FindElementResultHandler` IPC through `child` so any response from
  // the malformed payloads would have arrived first.
  std::optional<ContextMenuParams> flush_params =
      FetchElementAtPoint("flush-req", CGPointMake(50.0, 170.0));
  ASSERT_TRUE(flush_params.has_value());
  EXPECT_EQ("http://child-destination/", flush_params->link_url.spec());

  EXPECT_FALSE(pending_future.IsReady());
}

// Tests that `GetElementAtPoint` resolves a link inside a `data:` iframe with
// an opaque origin while running in the isolated content world.
TEST_F(ContextMenuJavaScriptFeatureTest, FetchLinkElementInsideDataIframe) {
  NSString* html =
      @"<html><head>"
       "<meta name='viewport' content='user-scalable=no, width=250'>"
       "<style>html,body{margin:0;padding:0;}</style>"
       "<script>"
       "window.childReady = false;"
       "window.addEventListener('message', (e) => {"
       "  if (e.data && e.data.event === 'ready') window.childReady = true;"
       "});"
       "</script></head><body>"
       "<iframe id='child' src=\"data:text/html,"
       "<html><head><style>html,body{margin:0;padding:0;}</style><script>"
       "window.addEventListener('load', () => {"
       "  window.top.postMessage({event: 'ready'}, '*');"
       "});"
       "</script></head><body>"
       "<a href='http://data-destination/' "
       "style='display:block;width:200px;height:200px;'>DataLink</a>"
       "</body></html>\" "
       "style='position:fixed;top:0;left:0;width:200px;height:200px;"
       "border:none;'></iframe>"
       "</body></html>";
  LoadHtml(html);

  ASSERT_TRUE(WaitForFramesReady(@"window.childReady", 2u));

  std::optional<ContextMenuParams> params =
      FetchElementAtPoint("data-iframe", CGPointMake(50.0, 50.0));
  ASSERT_TRUE(params.has_value());
  EXPECT_FALSE(params->is_main_frame);
  EXPECT_TRUE(params->frame_security_origin.opaque());
  EXPECT_NSEQ(@"DataLink", params->text);
  EXPECT_EQ(GURL("http://data-destination/"), params->link_url);
}

}  // namespace web
