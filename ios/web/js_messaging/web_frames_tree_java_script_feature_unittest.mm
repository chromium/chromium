// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/js_messaging/web_frames_tree_java_script_feature.h"

#import <string>

#import "base/files/file_path.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "ios/web/common/features.h"
#import "ios/web/js_messaging/web_frame_internal.h"
#import "ios/web/js_messaging/web_frame_tree_details.h"
#import "ios/web/js_messaging/web_frames_manager_impl.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/navigation_test_util.h"
#import "ios/web/public/test/web_test_with_web_state.h"
#import "ios/web/web_state/web_state_impl.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "testing/gtest/include/gtest/gtest.h"

namespace {
constexpr char kIframeHostUrl[] = "/iframe_host.html";
constexpr char kEchoUrl[] = "/echo";
}  // namespace

namespace web {

// Test fixture for testing with the production WebFramesTreeJavaScriptFeature.
class WebFramesTreeJavaScriptFeatureTest : public WebTestWithWebState {
 protected:
  WebFramesTreeJavaScriptFeatureTest()
      : WebTestWithWebState(std::make_unique<web::FakeWebClient>()) {
    scoped_feature_list_.InitAndEnableFeature(web::features::kWebFrameTree);
  }

  WebFrameTreeDetails* GetTreeDetails(WebFrame* frame) {
    return frame ? frame->GetWebFrameInternal()->GetFrameTreeDetails()
                 : nullptr;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that the content world does not receive the
// org.chromium.registerChildFrame message, but still receives other
// messages sent via postMessage.
TEST_F(WebFramesTreeJavaScriptFeatureTest,
       RegistrationMessageFilteredFromContentWorld) {
  LoadHtml(@"<html><body><script>"
            "  window.receivedRegistrationMessage = false;"
            "  window.receivedOtherMessage = false;"
            "  window.addEventListener('message', (event) => {"
            "    if (event.data && event.data.type === "
            "'org.chromium.registerChildFrame') {"
            "      window.receivedRegistrationMessage = true;"
            "    }"
            "    if (event.data && event.data.type === "
            "'test.other.message') {"
            "      window.receivedOtherMessage = true;"
            "    }"
            "  }, /*use_capture=*/true);"
            "</script></body></html>");

  ExecuteJavaScript(@"window.postMessage({"
                    @"  type: 'org.chromium.registerChildFrame',"
                    @"  parentChildToken: 'token',"
                    @"  secret: 'secret'"
                    @"}, '*');"
                    @"window.postMessage({"
                    @"  type: 'test.other.message',"
                    @"  data: 'hello'"
                    @"}, '*');");

  // Wait for the asynchronous postMessage events to be processed.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        return [ExecuteJavaScript(@"window.receivedOtherMessage") boolValue];
      }));

  EXPECT_FALSE(
      [ExecuteJavaScript(@"window.receivedRegistrationMessage") boolValue]);
  EXPECT_TRUE([ExecuteJavaScript(@"window.receivedOtherMessage") boolValue]);
}

// Tests that script reinjection on document recreation (e.g. document.open())
// preserves parentChildToken and maintains event listener functionality.
TEST_F(WebFramesTreeJavaScriptFeatureTest, DocumentRecreationPreservesToken) {
  LoadHtml(@"<html><body><iframe></iframe></body></html>");

  WebFramesManagerImpl* frames_manager =
      &WebStateImpl::FromWebState(web_state())
           ->GetWebFramesManagerImpl(ContentWorld::kIsolatedWorld);

  // Wait for the initial iframe to register in the frame tree.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        WebFrameTreeDetails* main_tree =
            GetTreeDetails(frames_manager->GetMainWebFrame());
        return main_tree && !main_tree->GetChildren().empty();
      }));

  WebFrameTreeDetails* main_tree =
      GetTreeDetails(frames_manager->GetMainWebFrame());
  ASSERT_TRUE(main_tree);
  std::string initial_child_id = main_tree->GetChildren().begin()->first;

  // Retrieve the initial parentChildToken in the isolated world.
  __block NSString* initial_token = nil;
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        initial_token = web::test::ExecuteJavaScriptForFeatureAndReturnResult(
            web_state(), @"window[Symbol.for('__gCrWebParentChildToken')];",
            WebFramesTreeJavaScriptFeature::GetInstance());
        return initial_token.length > 0;
      }));

  // Recreate the document using document.open(), write (with an iframe), and
  // close.
  ExecuteJavaScript(
      @"document.open();"
      @"document.write('<html><body><iframe></iframe></body></html>');"
      @"document.close();");

  // Retrieve the parentChildToken after document recreation.
  __block NSString* token_after_recreation = nil;
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        token_after_recreation =
            web::test::ExecuteJavaScriptForFeatureAndReturnResult(
                web_state(), @"window[Symbol.for('__gCrWebParentChildToken')];",
                WebFramesTreeJavaScriptFeature::GetInstance());
        return token_after_recreation.length > 0;
      }));

  EXPECT_TRUE([initial_token isEqualToString:token_after_recreation]);

  // Verify the message listener in frame_tree_listeners.ts was reinjected and
  // still filters org.chromium.registerChildFrame from the content world.
  ExecuteJavaScript(
      @"window.receivedRegistrationMessage = false;"
      @"window.receivedOtherMessage = false;"
      @"window.addEventListener('message', (event) => {"
      @"  if (event.data && event.data.type === "
      @"'org.chromium.registerChildFrame') {"
      @"    window.receivedRegistrationMessage = true;"
      @"  }"
      @"  if (event.data && event.data.type === 'test.other.message') {"
      @"    window.receivedOtherMessage = true;"
      @"  }"
      @"}, /*use_capture=*/true);"
      @"window.postMessage({"
      @"  type: 'org.chromium.registerChildFrame',"
      @"  parentChildToken: 'token',"
      @"  secret: 'secret'"
      @"}, '*');"
      @"window.postMessage({"
      @"  type: 'test.other.message',"
      @"  data: 'hello'"
      @"}, '*');");

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        return [ExecuteJavaScript(@"window.receivedOtherMessage") boolValue];
      }));

  EXPECT_FALSE(
      [ExecuteJavaScript(@"window.receivedRegistrationMessage") boolValue]);
  EXPECT_TRUE([ExecuteJavaScript(@"window.receivedOtherMessage") boolValue]);

  // Verify the reinjected listener registers the new iframe in the recreated
  // document.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        WebFrameTreeDetails* current_main_tree =
            GetTreeDetails(frames_manager->GetMainWebFrame());
        if (!current_main_tree) {
          return false;
        }
        for (const auto& [child_id, child_tree] :
             current_main_tree->GetChildren()) {
          if (child_id != initial_child_id) {
            return true;
          }
        }
        return false;
      }));
}

// Tests that frame tree structure (parent/child) is built in WebFrameImpl
// when an iframe registers.
TEST_F(WebFramesTreeJavaScriptFeatureTest, FrameTreeBuilt) {
  LoadHtml(@"<html><body><iframe></iframe></body></html>");

  WebFramesManagerImpl* frames_manager =
      &WebStateImpl::FromWebState(web_state())
           ->GetWebFramesManagerImpl(ContentWorld::kIsolatedWorld);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        WebFrameTreeDetails* main_tree =
            GetTreeDetails(frames_manager->GetMainWebFrame());
        return main_tree && !main_tree->GetChildren().empty();
      }));

  WebFrame* main_frame = frames_manager->GetMainWebFrame();
  ASSERT_TRUE(main_frame);
  WebFrameTreeDetails* main_tree = GetTreeDetails(main_frame);
  ASSERT_TRUE(main_tree);
  EXPECT_EQ(nullptr, main_tree->GetParent());
  EXPECT_EQ(1ul, main_tree->GetChildren().size());

  WebFrameTreeDetails* child_tree =
      main_tree->GetChildren().begin()->second.get();
  ASSERT_TRUE(child_tree);
  EXPECT_EQ(main_tree, child_tree->GetParent());
}

// Tests that removing an iframe from the DOM updates the frame tree.
TEST_F(WebFramesTreeJavaScriptFeatureTest, RemoveFrame) {
  LoadHtml(@"<html><body><iframe id='child_frame'></iframe></body></html>");

  WebFramesManagerImpl* frames_manager =
      &WebStateImpl::FromWebState(web_state())
           ->GetWebFramesManagerImpl(ContentWorld::kIsolatedWorld);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        WebFrameTreeDetails* main_tree =
            GetTreeDetails(frames_manager->GetMainWebFrame());
        return main_tree && !main_tree->GetChildren().empty();
      }));

  WebFrame* main_frame = frames_manager->GetMainWebFrame();
  ASSERT_TRUE(main_frame);
  WebFrameTreeDetails* main_tree = GetTreeDetails(main_frame);
  ASSERT_TRUE(main_tree);
  EXPECT_EQ(1ul, main_tree->GetChildren().size());

  // Remove the iframe from the DOM.
  ExecuteJavaScript(@"document.getElementById('child_frame').remove();");

  // Wait for the frame to be removed from the frame tree.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        return main_tree->GetChildren().empty() &&
               frames_manager->GetAllWebFrames().size() == 1ul;
      }));

  EXPECT_TRUE(main_tree->GetChildren().empty());
}

// Tests that dynamically adding an iframe after page load builds the frame
// tree correctly.
TEST_F(WebFramesTreeJavaScriptFeatureTest, AddFrameAfterPageLoad) {
  LoadHtml(@"<html><body></body></html>");

  WebFramesManagerImpl* frames_manager =
      &WebStateImpl::FromWebState(web_state())
           ->GetWebFramesManagerImpl(ContentWorld::kIsolatedWorld);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        return frames_manager->GetMainWebFrame() != nullptr;
      }));

  WebFrame* main_frame = frames_manager->GetMainWebFrame();
  ASSERT_TRUE(main_frame);
  WebFrameTreeDetails* main_tree = GetTreeDetails(main_frame);
  ASSERT_TRUE(main_tree);
  EXPECT_EQ(nullptr, main_tree->GetParent());
  EXPECT_TRUE(main_tree->GetChildren().empty());

  // Dynamically add an iframe after page load.
  ExecuteJavaScript(@"const iframe = document.createElement('iframe');"
                    @"document.body.appendChild(iframe); void 0;");

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        return !main_tree->GetChildren().empty();
      }));

  EXPECT_EQ(1ul, main_tree->GetChildren().size());
  WebFrameTreeDetails* child_tree =
      main_tree->GetChildren().begin()->second.get();
  ASSERT_TRUE(child_tree);
  EXPECT_EQ(main_tree, child_tree->GetParent());
}

// Tests that navigating away and then navigating back restores the frame tree.
TEST_F(WebFramesTreeJavaScriptFeatureTest, NavigateBackRestoresTree) {
  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  test_server.ServeFilesFromSourceDirectory(
      base::FilePath("ios/testing/data/http_server_files/"));
  ASSERT_TRUE(test_server.Start());

  WebFramesManagerImpl* frames_manager =
      &WebStateImpl::FromWebState(web_state())
           ->GetWebFramesManagerImpl(ContentWorld::kIsolatedWorld);

  // Load a page with an iframe.
  test::LoadUrl(web_state(), test_server.GetURL(kIframeHostUrl));
  ASSERT_TRUE(test::WaitForPageToFinishLoading(web_state()));

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        WebFrameTreeDetails* main_tree =
            GetTreeDetails(frames_manager->GetMainWebFrame());
        return main_tree && !main_tree->GetChildren().empty();
      }));

  WebFrame* main_frame = frames_manager->GetMainWebFrame();
  ASSERT_TRUE(main_frame);
  WebFrameTreeDetails* main_tree = GetTreeDetails(main_frame);
  ASSERT_TRUE(main_tree);
  EXPECT_EQ(1ul, main_tree->GetChildren().size());

  // Load a second page with no iframes.
  test::LoadUrl(web_state(), test_server.GetURL(kEchoUrl));
  ASSERT_TRUE(test::WaitForPageToFinishLoading(web_state()));

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        WebFrameTreeDetails* page2_main_tree =
            GetTreeDetails(frames_manager->GetMainWebFrame());
        return page2_main_tree && page2_main_tree->GetChildren().empty();
      }));

  // Navigate back to the first page.
  ASSERT_TRUE(web_state()->GetNavigationManager()->CanGoBack());
  web_state()->GetNavigationManager()->GoBack();
  ASSERT_TRUE(test::WaitForPageToFinishLoading(web_state()));

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        WebFrameTreeDetails* restored_main_tree =
            GetTreeDetails(frames_manager->GetMainWebFrame());
        return restored_main_tree && !restored_main_tree->GetChildren().empty();
      }));

  WebFrame* restored_main_frame = frames_manager->GetMainWebFrame();
  ASSERT_TRUE(restored_main_frame);
  WebFrameTreeDetails* restored_main_tree = GetTreeDetails(restored_main_frame);
  ASSERT_TRUE(restored_main_tree);
  EXPECT_EQ(1ul, restored_main_tree->GetChildren().size());
  WebFrameTreeDetails* restored_child_tree =
      restored_main_tree->GetChildren().begin()->second.get();
  ASSERT_TRUE(restored_child_tree);
  EXPECT_EQ(restored_main_tree, restored_child_tree->GetParent());
}

}  // namespace web
