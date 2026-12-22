// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.h"

#import <algorithm>
#import <cstddef>
#import <limits>
#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/run_loop.h"
#import "base/strings/strcat.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/test/values_test_util.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "components/variations/variations_crash_keys.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/test/providers/intelligence/proto_wrappers/test_page_context_wrapper_api.h"
#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"
#import "ios/testing/embedded_test_server_handlers.h"
#import "ios/web/common/features.h"
#import "ios/web/public/js_messaging/java_script_feature_util.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/navigation_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "net/base/url_util.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/request_handler_util.h"
#import "services/network/public/cpp/resource_request.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

const char kMainPagePath[] = "/main.html";
const char kIframe1Path[] = "/iframe1.html";
const char kIframe2Path[] = "/iframe2.html";

const char kIframe1Html[] =
    "<html><head><title>Child 1</title></head><body><p>Child frame 1 "
    "text</p></body></html>";
const char kIframe2Html[] =
    "<html><head><title>Child 2</title></head><body><p>Child frame 2 "
    "text</p></body></html>";

constexpr std::string_view kCrashKeyApcCfg = "JS_apc_cfg";
constexpr std::string_view kCrashKeyApcPhase = "JS_apc_phase";
constexpr std::string_view kCrashParamApi = "api";
constexpr std::string_view kCrashParamErrorMessage = "error_message";
constexpr std::string_view kCrashReportEndpointPrefix =
    "https://clients2.google.com/cr/report";
constexpr std::string_view kPageContextExtractorApiName =
    "pageContextExtractor.extractPageContext";
NSString* const kShadowDomIframeDetachScript =
    @"const host = document.createElement('div');"
    @"document.body.appendChild(host);"
    @"const shadow = host.attachShadow({mode: 'open'});"
    @"const iframe = document.createElement('iframe');"
    @"iframe.src = 'about:blank';"
    @"iframe.style.display = 'none';"
    @"shadow.appendChild(iframe);"
    @"iframe.contentWindow.__gCrWeb = {pageContext: {shouldDetach: true}};"
    @"true;";

// Returns the URL-decoded query parameter `key` from `url`, or `std::nullopt`
// when absent.
std::optional<std::string> GetQueryParam(const GURL& url,
                                         std::string_view key) {
  std::string value;
  if (!net::GetValueForKeyInQuery(url, key, &value)) {
    return std::nullopt;
  }
  return value;
}

}  // namespace

class PageContextExtractorJavaScriptFeatureTest : public PlatformTest {
 protected:
  PageContextExtractorJavaScriptFeatureTest()
      : web_client_(std::make_unique<web::FakeWebClient>()) {}

  explicit PageContextExtractorJavaScriptFeatureTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : scoped_feature_list_(enabled_features, disabled_features),
        web_client_(std::make_unique<web::FakeWebClient>()) {}

  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());
    browser_state_ = std::move(builder).Build();

    web::WebState::CreateParams params(browser_state_.get());
    web_state_ = web::WebState::Create(params);
    web_state_->GetView();
    web_state_->SetKeepRenderProcessAlive(true);

    GetWebClient()->SetJavaScriptFeatures({feature()});

    test_server_.RegisterRequestHandler(base::BindRepeating(
        &net::test_server::HandlePrefixedRequest, kIframe1Path,
        base::BindRepeating(&testing::HandlePageWithHtml, kIframe1Html)));
    test_server_.RegisterRequestHandler(base::BindRepeating(
        net::test_server::HandlePrefixedRequest, kIframe2Path,
        base::BindRepeating(&testing::HandlePageWithHtml, kIframe2Html)));
    ASSERT_TRUE(test_server_.Start());

    xorigin_test_server_.RegisterRequestHandler(base::BindRepeating(
        net::test_server::HandlePrefixedRequest, kIframe2Path,
        base::BindRepeating(&testing::HandlePageWithHtml, kIframe2Html)));
    ASSERT_TRUE(xorigin_test_server_.Start());
  }

  void TearDown() override {
    ios::provider::test::ResetPageContextWrapperApiForTesting();
    PlatformTest::TearDown();
  }

  web::FakeWebClient* GetWebClient() {
    return static_cast<web::FakeWebClient*>(web_client_.Get());
  }
  web::WebState* web_state() { return web_state_.get(); }
  PageContextExtractorJavaScriptFeature* feature() {
    return PageContextExtractorJavaScriptFeature::GetInstance();
  }

  // Run the extraction.
  std::optional<base::Value> RunExtraction(
      web::WebFrame* frame,
      bool include_cross_origin_frame_content,
      bool use_rich_extraction,
      bool use_rich_extraction_with_actionable,
      bool extract_paid_content,
      bool attempt_paid_content_json_fixing,
      const std::string& nonce,
      base::TimeDelta timeout) {
    if (!frame) {
      EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
          base::test::ios::kWaitForJSCompletionTimeout, ^bool {
            return web_state()
                       ->GetPageWorldWebFramesManager()
                       ->GetMainWebFrame() != nullptr;
          }));
      frame = web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame();
    }
    EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForJSCompletionTimeout, ^bool {
          return feature()
                     ->GetWebFramesManager(web_state())
                     ->GetMainWebFrame() != nullptr;
        }));
    base::TimeDelta effective_timeout =
        std::max(timeout, base::test::ios::kWaitForJSCompletionTimeout);
    base::test::TestFuture<std::optional<base::Value>> future;
    feature()->ExtractPageContext(
        frame, include_cross_origin_frame_content, use_rich_extraction,
        use_rich_extraction_with_actionable, extract_paid_content,
        attempt_paid_content_json_fixing,
        /*include_sensitive_payments_for_redaction=*/false,
        /*extract_autofill_otp_redactions=*/false,
        /*extract_password_screenshot_redactions=*/false, nonce,
        effective_timeout, future.GetCallback());
    return future.Take();
  }

  // Runs `CheckShouldDetach` on `frame` (defaulting to the main frame).
  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
  RunCheckShouldDetach(web::WebFrame* frame) {
    EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForJSCompletionTimeout, ^bool {
          return feature()
                     ->GetWebFramesManager(web_state())
                     ->GetMainWebFrame() != nullptr;
        }));
    if (!frame) {
      frame = feature()->GetWebFramesManager(web_state())->GetMainWebFrame();
    }
    base::test::TestFuture<
        std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>>
        future;
    feature()->CheckShouldDetach(frame,
                                 base::test::ios::kWaitForJSCompletionTimeout,
                                 future.GetCallback());
    return future.Take();
  }

  // Waits until element `#target` exposes a same-origin `contentWindow` and
  // sets its test `shouldDetach` flag.
  bool SetTargetSubframeShouldDetach() {
    NSString* const kScript =
        @"const el = document.getElementById('target');"
        @"if (!el || !el.contentWindow) { false; } else {"
        @"  el.contentWindow.__gCrWeb = {pageContext: {shouldDetach: true}};"
        @"  true;"
        @"}";
    return base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForJSCompletionTimeout, ^bool {
          id result = web::test::ExecuteJavaScriptForFeatureAndReturnResult(
              web_state(), kScript, feature());
          return [result isKindOfClass:[NSNumber class]] && [result boolValue];
        });
  }

  // Returns true if the given APC node dictionary contains
  // CLICKABILITY_REASON_CURSOR_POINTER.
  bool HasCursorPointerClickability(const base::DictValue& node) {
    const base::DictValue* interaction_info =
        node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
    if (!interaction_info) {
      return false;
    }
    const base::ListValue* click_reasons =
        interaction_info->FindList("clickabilityReasons");
    if (!click_reasons) {
      return false;
    }
    for (const auto& reason : *click_reasons) {
      if (static_cast<int>(reason.GetDouble()) ==
          optimization_guide::proto::CLICKABILITY_REASON_CURSOR_POINTER) {
        return true;
      }
    }
    return false;
  }

  // Waits for a single non-main child `WebFrame` to register and returns it.
  web::WebFrame* WaitForChildWebFrame() {
    web::WebFramesManager* frames_manager =
        feature()->GetWebFramesManager(web_state());
    if (!base::test::ios::WaitUntilConditionOrTimeout(
            base::test::ios::kWaitForJSCompletionTimeout, ^bool {
              return frames_manager->GetAllWebFrames().size() == 2;
            })) {
      return nullptr;
    }
    for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
      if (frame && !frame->IsMainFrame()) {
        return frame;
      }
    }
    return nullptr;
  }

  // `scoped_feature_list_` is declared first so `FeatureList` initializes
  // before `task_environment_` starts background threads. Subclasses populate
  // `scoped_variations_crash_keys_` after `task_environment_` exists, and
  // declaring it here ensures teardown runs after `task_environment_` and
  // `web_state_` finish and before `scoped_feature_list_` resets.
  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedClosureRunner scoped_variations_crash_keys_;
  web::ScopedTestingWebClient web_client_;
  web::WebTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestProfileIOS> browser_state_;
  std::unique_ptr<web::WebState> web_state_;
  net::EmbeddedTestServer test_server_;
  net::EmbeddedTestServer xorigin_test_server_;
};

// Fixture that disables `kIsolatedWorldDisableLegacyBuiltinOverrides` so
// DOM-clobbering regression tests execute against legacy WebKit behavior
// (`WKContentWorld.defaultClientWorld`) on iOS 27 simulators as well as older
// iOS versions.
class PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest
    : public PageContextExtractorJavaScriptFeatureTest {
 protected:
  PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest()
      : PageContextExtractorJavaScriptFeatureTest(
            {},
            {web::features::kIsolatedWorldDisableLegacyBuiltinOverrides}) {}

  // Loads a page with an `<iframe name="...">` for each name in `prop_names`
  // pointing at `iframe_url`, and verifies both rich APC and innerText
  // extraction still read the real `Document` properties.
  void VerifyIframeDocumentClobbering(
      const std::string& iframe_url,
      const std::vector<const char*>& prop_names);
};

// TODO(crbug.com/504266564): Make sure all the test pages are formatted nicely
// for human readers.

TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContextWithCrossOriginFrames) {
  const std::string main_html =
      base::StrCat({"<html><head><title>Main</title></head><body><p>Main frame "
                    "text</p><iframe "
                    "src=\"",
                    xorigin_test_server_.GetURL(kIframe2Path).spec(),
                    "\"></iframe></body></html>"});
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/true,
      /*use_rich_extraction=*/false,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce",
      base::Milliseconds(100));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  // We expect the child to have a remoteToken.
  const base::ListValue* children =
      result_value->GetDict().FindList("children");
  ASSERT_TRUE(children);
  ASSERT_EQ(1u, children->size());
  const base::Value& child = (*children)[0];
  EXPECT_TRUE(child.GetDict().FindString("remoteToken"));
}

TEST_F(PageContextExtractorJavaScriptFeatureTest, ExtractPageContext) {
  const std::string main_html =
      base::StrCat({"<html><head><title>Main</title></head><body><p>Main frame "
                    "text</p><iframe "
                    "src=\"",
                    kIframe1Path, "\"></iframe><iframe src=\"", kIframe2Path,
                    "\"></iframe></body></html>"});
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/false,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce",
      base::Milliseconds(100));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  base::Value expected_value(
      base::DictValue()
          .Set("currentNodeInnerText", "Main frame text")
          .Set("title", "Main")
          .Set("sourceUrl", test_server_.GetURL(kMainPagePath).spec())
          .Set(
              "children",
              base::ListValue()
                  .Append(base::DictValue()
                              .Set("currentNodeInnerText", "Child frame 1 text")
                              .Set("title", "Child 1")
                              .Set("sourceUrl",
                                   test_server_.GetURL(kIframe1Path).spec()))
                  .Append(base::DictValue()
                              .Set("currentNodeInnerText", "Child frame 2 text")
                              .Set("title", "Child 2")
                              .Set("sourceUrl",
                                   test_server_.GetURL(kIframe2Path).spec()))));

  EXPECT_THAT(*result_value, base::test::IsSupersetOfValue(expected_value));
}

TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContextWithAnchors) {
  const std::string main_html =
      "<html><head><title>Main</title></head><body><a "
      "href=\"http://foo.com\">foo</a></body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/false,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce",
      base::Milliseconds(100));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  base::Value expected_value(
      base::DictValue()
          .Set("currentNodeInnerText", "foo")
          .Set("title", "Main")
          .Set("sourceUrl", test_server_.GetURL(kMainPagePath).spec())
          .Set("links",
               base::ListValue().Append(base::DictValue()
                                            .Set("href", "http://foo.com/")
                                            .Set("linkText", "foo"))));

  EXPECT_THAT(*result_value, base::test::IsSupersetOfValue(expected_value));
}

TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContextWithForceDetach) {
  const std::string main_html = "<html><body><p>Hello</p></body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  const char kForceDetachScript[] = R"(
      if (!window.__gCrWeb) { window.__gCrWeb = {}; }
      if (!window.__gCrWeb.pageContext) { window.__gCrWeb.pageContext = {}; }
      window.__gCrWeb.pageContext.shouldDetach = true;
      true;
  )";
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), base::SysUTF8ToNSString(kForceDetachScript), feature()));

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/false,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce",
      base::Milliseconds(100));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  base::Value expected_value(
      base::DictValue().Set("shouldDetachPageContext", true));

  EXPECT_THAT(*result_value, base::test::IsSupersetOfValue(expected_value));
}

// Validate that <form> elements with nested <input name="name"> or <input
// name="action"> don't clobber the values in the APC.
TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       ExtractPageContextHandlesFormNamedElementPollution) {
  // Create HTML containing a form with children named "name" and "action".
  // Direct properties form.name and form.action will be overridden by DOM
  // Elements, which would result in unexpected type errors.
  const std::string main_html =
      "<html><head><title>Main</title></head><body>"
      "<form name=\"pollutedForm\" action=\"http://examplesite.com/submit\">"
      "  <input name=\"name\" value=\"polluted-input-element-name\">"
      "  <input name=\"action\" value=\"polluted-input-element-action\">"
      "</form>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  const base::DictValue& dict = result_value->GetDict();

  // Drill down to the form node in the extracted Rich Extraction tree:
  // rootNode -> childrenNodes[0] (body) -> childrenNodes[0] (form)
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* body_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(body_children && !body_children->empty());
  const base::DictValue& form_node = (*body_children)[0].GetDict();

  // Verify formName and actionUrl were safely extracted as strings rather than
  // being polluted or skipped.
  const std::string* form_name =
      form_node.FindStringByDottedPath("contentAttributes.formData.formName");
  ASSERT_TRUE(form_name);
  EXPECT_EQ(*form_name, "pollutedForm");

  const std::string* action_url =
      form_node.FindStringByDottedPath("contentAttributes.formData.actionUrl");
  ASSERT_TRUE(action_url);
  EXPECT_EQ(*action_url, "http://examplesite.com/submit");
}

// Validate that <form> elements with nested <input name="contains"> don't crash
// the script or prevent extraction.
TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       ExtractPageContextHandlesFormNamedContainsPollution) {
  // Create HTML containing a form with a child input named "contains".
  // Direct property form.contains will be overridden by DOM Element.
  const std::string main_html =
      "<html><head><title>Main</title></head><body>"
      "<form name=\"pollutedForm\">"
      "  <input name=\"contains\" value=\"polluted-input-element-contains\">"
      "</form>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  const base::DictValue& dict = result_value->GetDict();

  // Root node should have successfully been extracted.
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* body_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(body_children && !body_children->empty());
  const base::DictValue& form_node = (*body_children)[0].GetDict();

  const std::string* form_name =
      form_node.FindStringByDottedPath("contentAttributes.formData.formName");
  ASSERT_TRUE(form_name);
  EXPECT_EQ(*form_name, "pollutedForm");
}

// Validate that <form> elements with nested standard prototype properties like
// tagName, nodeType, ownerDocument don't crash the script or prevent
// extraction.
TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       ExtractPageContextHandlesFormNamedPrototypePropertiesPollution) {
  // Create HTML containing a form with children named after prototype getters.
  // Direct properties form.tagName, form.nodeType, etc. will be overridden by
  // DOM Elements.
  const std::string main_html =
      "<html><head><title>Main</title></head><body>"
      "<form name=\"pollutedForm\">"
      "  <input name=\"nodeType\" value=\"polluted-input-element-nodeType\">"
      "  <input name=\"ownerDocument\" "
      "value=\"polluted-input-element-ownerDocument\">"
      "  <input name=\"tagName\" value=\"polluted-input-element-tagName\">"
      "  <input name=\"isContentEditable\" "
      "value=\"polluted-input-element-isContentEditable\">"
      "  <input name=\"tabIndex\" value=\"polluted-input-element-tabIndex\">"
      "  <input name=\"getBoundingClientRect\" "
      "value=\"polluted-input-element-getBoundingClientRect\">"
      "  <input name=\"getClientRects\" "
      "value=\"polluted-input-element-getClientRects\">"
      "  <input name=\"getRootNode\" "
      "value=\"polluted-input-element-getRootNode\">"
      "  <input name=\"scrollLeft\" "
      "value=\"polluted-input-element-scrollLeft\">"
      "  <input name=\"scrollTop\" value=\"polluted-input-element-scrollTop\">"
      "  <input name=\"scrollWidth\" "
      "value=\"polluted-input-element-scrollWidth\">"
      "  <input name=\"scrollHeight\" "
      "value=\"polluted-input-element-scrollHeight\">"
      "  <input name=\"clientWidth\" "
      "value=\"polluted-input-element-clientWidth\">"
      "  <input name=\"clientHeight\" "
      "value=\"polluted-input-element-clientHeight\">"
      "  <input name=\"textContent\" "
      "value=\"polluted-input-element-textContent\">"
      "</form>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  const base::DictValue& dict = result_value->GetDict();

  // Root node should have successfully been extracted.
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* body_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(body_children && !body_children->empty());
  const base::DictValue& form_node = (*body_children)[0].GetDict();

  const std::string* form_name =
      form_node.FindStringByDottedPath("contentAttributes.formData.formName");
  ASSERT_TRUE(form_name);
  EXPECT_EQ(*form_name, "pollutedForm");
}

// Test the extraction of the page context with RichExtraction.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction) {
  const std::string html =
      "<html><head><title>TreeWalker "
      "Test</title></head><body><h1>Heading</h1><p>Paragraph "
      "text</p></body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 2u);

  // Check Heading
  const base::DictValue& heading_node = (*children)[0].GetDict();
  const base::ListValue* heading_children =
      heading_node.FindList("childrenNodes");
  ASSERT_TRUE(heading_children);
  ASSERT_GE(heading_children->size(), 1u);
  const base::DictValue& heading_text_node = (*heading_children)[0].GetDict();
  const std::string* heading_text = heading_text_node.FindStringByDottedPath(
      "contentAttributes.textInfo.textContent");
  ASSERT_TRUE(heading_text);
  EXPECT_EQ(*heading_text, "Heading");

  // Check Paragraph
  const base::DictValue& p_node = (*children)[1].GetDict();
  const base::ListValue* p_children = p_node.FindList("childrenNodes");
  ASSERT_TRUE(p_children);
  ASSERT_GE(p_children->size(), 1u);
  const base::DictValue& p_text_node = (*p_children)[0].GetDict();
  const std::string* p_text = p_text_node.FindStringByDottedPath(
      "contentAttributes.textInfo.textContent");
  ASSERT_TRUE(p_text);
  EXPECT_EQ(*p_text, "Paragraph text");

  // Check Frame Data
  const base::DictValue* frame_data = dict.FindDict("frameData");
  ASSERT_TRUE(frame_data);
  const std::string* title = frame_data->FindString("title");
  ASSERT_TRUE(title);
  EXPECT_EQ(*title, "TreeWalker Test");
}

TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtractionWithActionable) {
  const std::string html =
      "<html><body><button>Click me</button></body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 1u);

  const base::DictValue& button_node = (*children)[0].GetDict();
  const base::DictValue* interaction_info =
      button_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info);
  EXPECT_TRUE(interaction_info->FindList("clickabilityReasons"));
}

// Tests that anchor links with an href attribute receive clickability reasons
// (CURSOR_POINTER), while anchors without href or with explicit non-pointer
// cursors do not.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_AnchorClickabilityReasons) {
  web::test::LoadHtml(@"<html><body>"
                       "<a href=\"https://example.com\">Clickable Link</a>"
                       "<a name=\"target\">Anchor Without Href</a>"
                       "<a href=\"https://example.com\" style=\"cursor: "
                       "default\">Default Cursor Link</a>"
                       "</body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 3u);

  // `<a href="...">` has CURSOR_POINTER.
  EXPECT_TRUE(HasCursorPointerClickability((*children)[0].GetDict()));

  // `<a name="...">` without href does not have CURSOR_POINTER.
  EXPECT_FALSE(HasCursorPointerClickability((*children)[1].GetDict()));

  // `<a href="..." style="cursor: default">` does not have CURSOR_POINTER.
  EXPECT_FALSE(HasCursorPointerClickability((*children)[2].GetDict()));
}

// Tests that an element inheriting cursor: pointer from an ancestor does NOT
// receive CURSOR_POINTER clickability, unless explicitly set on itself.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_CursorPointerInheritance) {
  web::test::LoadHtml(
      @"<html><body>"
       "<div id=\"parent\" style=\"cursor: pointer\">"
       "  <div id=\"child-inherit\">Inherited Pointer</div>"
       "  <div id=\"child-explicit\" style=\"cursor: pointer\">Explicit "
       "Pointer</div>"
       "</div>"
       "</body></html>",
      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 1u);

  const base::DictValue& parent_node = (*children)[0].GetDict();
  EXPECT_TRUE(HasCursorPointerClickability(parent_node));

  const base::ListValue* parent_children =
      parent_node.FindList("childrenNodes");
  ASSERT_TRUE(parent_children);
  ASSERT_EQ(parent_children->size(), 2u);

  EXPECT_FALSE(HasCursorPointerClickability((*parent_children)[0].GetDict()));
  EXPECT_TRUE(HasCursorPointerClickability((*parent_children)[1].GetDict()));
}

// Tests that a <summary> with cursor: pointer receives CURSOR_POINTER, but its
// nested <span>, <svg>, and <path> children do NOT receive CURSOR_POINTER.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_CursorPointerInheritance_DetailsSummarySvg) {
  web::test::LoadHtml(@"<html><head><style>"
                       "  summary { cursor: pointer; }"
                       "</style></head><body>"
                       "<details class=\"menu-drawer-container\">"
                       "  <summary class=\"header__icon\">"
                       "    <span>"
                       "      <svg viewBox=\"0 0 20 20\">"
                       "        <path d=\"M0 0h20v2H0z\" />"
                       "        <path d=\"M0 6h20v2H0z\" />"
                       "        <path d=\"M0 12h20v2H0z\" />"
                       "      </svg>"
                       "    </span>"
                       "  </summary>"
                       "</details>"
                       "</body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 1u);

  // <summary> is extracted as a direct child of root and receives
  // CURSOR_POINTER.
  const base::DictValue& summary_node = (*children)[0].GetDict();
  EXPECT_TRUE(HasCursorPointerClickability(summary_node));

  // The nested SVG child inside <summary> does NOT receive CURSOR_POINTER.
  const base::ListValue* summary_children =
      summary_node.FindList("childrenNodes");
  ASSERT_TRUE(summary_children);
  ASSERT_GE(summary_children->size(), 1u);
  const base::DictValue& svg_node = (*summary_children)[0].GetDict();
  EXPECT_FALSE(HasCursorPointerClickability(svg_node));
}

// Test the extraction of the text size.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_Text_Size) {
  const std::string html =
      "<html><body style=\"font-size: 16px\">"
      "<p style=\"font-size: 32px\">Extra Large</p>"  // 2.0 -> XL
      "<p style=\"font-size: 19px\">Large</p>"        // ~1.18 -> L
      "<p style=\"font-size: 16px\">Medium</p>"       // 1.0 -> M
      "<p style=\"font-size: 11px\">Small</p>"        // ~0.68 -> S
      "<p style=\"font-size: 10px\">Extra Small</p>"  // ~0.62 -> XS
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 5u);

  const std::vector<optimization_guide::proto::TextSize> expected_sizes = {
      optimization_guide::proto::TEXT_SIZE_XL,         // "Extra Large"
      optimization_guide::proto::TEXT_SIZE_L,          // "Large"
      optimization_guide::proto::TEXT_SIZE_M_DEFAULT,  // "Medium"
      optimization_guide::proto::TEXT_SIZE_S,          // "Small"
      optimization_guide::proto::TEXT_SIZE_XS,         // "Extra Small"
  };

  for (size_t i = 0; i < expected_sizes.size(); ++i) {
    const base::DictValue& node = (*children)[i].GetDict();
    const base::ListValue* node_children = node.FindList("childrenNodes");
    ASSERT_TRUE(node_children);
    const base::DictValue& text_node = (*node_children)[0].GetDict();

    std::optional<double> size = text_node.FindDoubleByDottedPath(
        "contentAttributes.textInfo.textStyle.textSize");
    int actual_size = static_cast<int>(size.value());
    EXPECT_EQ(actual_size, static_cast<int>(expected_sizes[i]))
        << "Failed at text size "
        << *text_node.FindStringByDottedPath(
               "contentAttributes.textInfo.textContent");
  }
}

// Test the extraction of the text color.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_Text_Color) {
  const std::string html = "<html><body><p style=\"color: rgb(0, 255, "
                           "0)\">Green Text</p></body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value) << "Extraction result is empty";
  ASSERT_TRUE(result_value->is_dict())
      << "Result is not a dictionary. Type: " << result_value->type();

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 1u);

  // Check Paragraph
  const base::DictValue& p_node = (*children)[0].GetDict();
  const base::ListValue* p_children = p_node.FindList("childrenNodes");
  ASSERT_TRUE(p_children);
  ASSERT_EQ(p_children->size(), 1u);
  const base::DictValue& p_text_node = (*p_children)[0].GetDict();
  const std::string* p_text = p_text_node.FindStringByDottedPath(
      "contentAttributes.textInfo.textContent");
  ASSERT_TRUE(p_text);
  EXPECT_EQ(*p_text, "Green Text");

  // Check Color
  // Green: (0, 255, 0) -> (255 << 24) | (0 << 16) | (255 << 8) | 0
  // = 4278190080 | 0 | 65280 | 0 = 4278255360
  const std::string* color_str = p_text_node.FindStringByDottedPath(
      "contentAttributes.textInfo.textStyle.color");
  ASSERT_TRUE(color_str);
  EXPECT_EQ(*color_str, "4278255360");
}

// Test the extraction of the table caption.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_Table_Caption) {
  const std::string html =
      "<html><body>"
      "<table>"
      "  <caption style=\"text-transform: uppercase;\">My Table Name</caption>"
      "  <thead><tr><th>Header</th></tr></thead>"
      "  <tbody><tr><td>Body</td></tr></tbody>"
      "</table>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 1u);

  const base::DictValue& table_node = (*children)[0].GetDict();
  std::optional<double> attribute_type =
      table_node.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(attribute_type.has_value());
  EXPECT_EQ(
      static_cast<int>(attribute_type.value()),
      static_cast<int>(optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE));

  const std::string* table_name = table_node.FindStringByDottedPath(
      "contentAttributes.tableData.tableName");
  ASSERT_TRUE(table_name);
  EXPECT_EQ(*table_name, "MY TABLE NAME");
}

// Test the extraction of the table caption when the text is nested inside
// other tags.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_Table_Caption_Nested) {
  const std::string html =
      "<html><body>"
      "<table>"
      "  <caption style=\"text-transform: uppercase;\">"
      "    <span>My <strong>Nested Table</strong> Name</span>"
      "  </caption>"
      "  <thead><tr><th>Header</th></tr></thead>"
      "  <tbody><tr><td>Body</td></tr></tbody>"
      "</table>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 1u);

  const base::DictValue& table_node = (*children)[0].GetDict();
  std::optional<double> attribute_type =
      table_node.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(attribute_type.has_value());
  EXPECT_EQ(
      static_cast<int>(attribute_type.value()),
      static_cast<int>(optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE));

  const std::string* table_name = table_node.FindStringByDottedPath(
      "contentAttributes.tableData.tableName");
  ASSERT_TRUE(table_name);

  // Verifies that text from nested spans and strong tags is correctly extracted
  // and that the uppercase transformation still applies to the nested text.
  EXPECT_EQ(*table_name, "MY NESTED TABLE NAME");
}

// Tests that elements styled with CSS table display types (display: table,
// display: table-row, display: table-cell, display: table-header-group,
// display: table-caption) are extracted as table structures at the JS layer.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_CssTable) {
  const std::string html =
      "<html><body>"
      "<div style=\"display: table;\">"
      "  <div style=\"display: table-caption;\">CSS Table Caption</div>"
      "  <div style=\"display: table-header-group;\">"
      "    <div style=\"display: table-row;\">"
      "      <div style=\"display: table-cell;\">Header</div>"
      "    </div>"
      "  </div>"
      "  <div style=\"display: table-row;\">"
      "    <div style=\"display: table-cell;\">Body</div>"
      "  </div>"
      "</div>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 1u);

  const base::DictValue& table_node = (*children)[0].GetDict();
  std::optional<double> attribute_type =
      table_node.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(attribute_type.has_value());
  EXPECT_EQ(
      static_cast<int>(attribute_type.value()),
      static_cast<int>(optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE));

  const std::string* table_name = table_node.FindStringByDottedPath(
      "contentAttributes.tableData.tableName");
  ASSERT_TRUE(table_name);
  EXPECT_EQ(*table_name, "CSS Table Caption");

  const base::ListValue* rows = table_node.FindList("childrenNodes");
  ASSERT_TRUE(rows);
  ASSERT_EQ(rows->size(), 3u);

  const base::DictValue& header_row = (*rows)[1].GetDict();
  std::optional<double> header_row_type =
      header_row.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(header_row_type.has_value());
  EXPECT_EQ(
      static_cast<int>(header_row_type.value()),
      static_cast<int>(optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW));

  std::optional<double> header_type = header_row.FindDoubleByDottedPath(
      "contentAttributes.tableRowData.rowType");
  ASSERT_TRUE(header_type.has_value());
  EXPECT_EQ(static_cast<int>(header_type.value()),
            static_cast<int>(optimization_guide::proto::TABLE_ROW_TYPE_HEADER));

  const base::DictValue& body_row = (*rows)[2].GetDict();
  std::optional<double> body_row_type =
      body_row.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(body_row_type.has_value());
  EXPECT_EQ(
      static_cast<int>(body_row_type.value()),
      static_cast<int>(optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW));

  std::optional<double> body_type =
      body_row.FindDoubleByDottedPath("contentAttributes.tableRowData.rowType");
  ASSERT_TRUE(body_type.has_value());
  EXPECT_EQ(static_cast<int>(body_type.value()),
            static_cast<int>(optimization_guide::proto::TABLE_ROW_TYPE_BODY));
}

// Verifies that internal SVG structural and metadata elements (like <title>,
// <defs>, and <script>) are strictly excluded from extraction to prevent
// non-visible technical strings from polluting the output.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_Svg) {
  const std::string html = "<html><body><svg width=\"100\" height=\"100\">"
                           "<title>SVG Title</title>"
                           "<desc>SVG Desc</desc>"
                           "<text>SVG Text</text>"
                           "<g><text><tspan>Nested Text</tspan></text></g>"
                           "</svg></body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 1u);

  // Check SVG
  const base::DictValue& svg_node = (*children)[0].GetDict();
  std::optional<double> attribute_type =
      svg_node.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(attribute_type.has_value());
  EXPECT_EQ(
      static_cast<int>(attribute_type.value()),
      static_cast<int>(optimization_guide::proto::CONTENT_ATTRIBUTE_SVG_ROOT));

  // Verify that the SVG is NOT treated as a leaf component.
  const base::ListValue* svg_children = svg_node.FindList("childrenNodes");
  ASSERT_TRUE(svg_children);

  // We expect "SVG Text" and the group containing "Nested Text".
  // <title> and <desc> are excluded.
  ASSERT_EQ(svg_children->size(), 2u);

  // Check for the "SVG Text" node.
  const base::DictValue& text_node = (*svg_children)[0].GetDict();
  EXPECT_EQ(*(text_node.FindStringByDottedPath(
                "contentAttributes.textInfo.textContent")),
            "SVG Text");

  // Check for nested text node.
  const base::DictValue& nested_text_node = (*svg_children)[1].GetDict();
  EXPECT_EQ(*(nested_text_node.FindStringByDottedPath(
                "contentAttributes.textInfo.textContent")),
            "Nested Text");
}

TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ShadowDom) {
  for (bool actionable_mode : {false, true}) {
    const std::string html =
        "<html><body><div id=\"open-host\" role=\"region\">"
        "light text</div></body></html>";
    web::test::LoadHtml(base::SysUTF8ToNSString(html),
                        test_server_.GetURL(kMainPagePath), web_state());
    web::test::ExecuteJavaScript(
        @"const root = document.getElementById('open-host')."
        @"attachShadow({mode: 'open'});"
        @"root.innerHTML = 'direct shadow text<p>shadow paragraph</p>';",
        web_state());

    std::optional<base::Value> result_value = RunExtraction(
        web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
        /*include_cross_origin_frame_content=*/false,
        /*use_rich_extraction=*/true,
        /*use_rich_extraction_with_actionable=*/actionable_mode,
        /*extract_paid_content=*/false,
        /*attempt_paid_content_json_fixing=*/false,
        actionable_mode ? "actionable-nonce" : "nonce", base::Seconds(1));

    ASSERT_TRUE(result_value);
    const base::DictValue* root_node =
        result_value->GetDict().FindDict("rootNode");
    ASSERT_TRUE(root_node);
    const base::ListValue* root_children = root_node->FindList("childrenNodes");
    ASSERT_TRUE(root_children);
    ASSERT_EQ(root_children->size(), 1u);

    const base::DictValue& host_node = (*root_children)[0].GetDict();
    const base::ListValue* host_children = host_node.FindList("childrenNodes");
    ASSERT_TRUE(host_children);
    ASSERT_EQ(host_children->size(), 3u);
    const std::string* direct_shadow_text =
        (*host_children)[0].GetDict().FindStringByDottedPath(
            "contentAttributes.textInfo.textContent");
    ASSERT_TRUE(direct_shadow_text);
    EXPECT_EQ(*direct_shadow_text, "direct shadow text");

    const base::ListValue* paragraph_children =
        (*host_children)[1].GetDict().FindList("childrenNodes");
    ASSERT_TRUE(paragraph_children);
    ASSERT_EQ(paragraph_children->size(), 1u);
    const std::string* shadow_paragraph =
        (*paragraph_children)[0].GetDict().FindStringByDottedPath(
            "contentAttributes.textInfo.textContent");
    ASSERT_TRUE(shadow_paragraph);
    EXPECT_EQ(*shadow_paragraph, "shadow paragraph");

    const std::string* light_text =
        (*host_children)[2].GetDict().FindStringByDottedPath(
            "contentAttributes.textInfo.textContent");
    ASSERT_TRUE(light_text);
    EXPECT_EQ(*light_text, "light text");
  }
}

// Verifies that SVG anchors are correctly extracted.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_Svg_Anchor) {
  const std::string html =
      "<html><body>"
      "<svg width=\"200\" height=\"40\" xmlns=\"http://www.w3.org/2000/svg\">"
      "  <a href=\"relative_page.html\">"
      "    <text>SVG Text</text>"
      "  </a>"
      "</svg>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 1u);

  // Check SVG
  const base::DictValue& svg_node = (*children)[0].GetDict();

  const base::ListValue* svg_children = svg_node.FindList("childrenNodes");
  ASSERT_TRUE(svg_children);
  ASSERT_EQ(svg_children->size(), 1u);

  // Check Anchor
  const base::DictValue& anchor_node = (*svg_children)[0].GetDict();
  std::optional<double> attribute_type =
      anchor_node.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(attribute_type.has_value());
  EXPECT_EQ(
      static_cast<int>(attribute_type.value()),
      static_cast<int>(optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR));

  const std::string* url =
      anchor_node.FindStringByDottedPath("contentAttributes.anchorData.url");
  ASSERT_TRUE(url);
  EXPECT_EQ(*url, "relative_page.html");
}

// Verifies that SVG elements rendered invisible via CSS (display/visibility)
// are excluded.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_Svg_Visibility) {
  const std::string html =
      "<html><body><svg width=\"200\" height=\"200\">"
      "<text>Visible Text</text>"
      "<text style=\"display: none\">Hidden Display Text</text>"
      "<text style=\"visibility: hidden\">Hidden Visibility Text</text>"
      "<g style=\"display: none\"><text>Hidden Group Text</text></g>"
      "</svg></body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 1u);

  // Check SVG
  const base::DictValue& svg_node = (*children)[0].GetDict();
  const base::ListValue* svg_children = svg_node.FindList("childrenNodes");
  ASSERT_TRUE(svg_children);

  ASSERT_EQ(svg_children->size(), 1u);
  const base::DictValue& text_node = (*svg_children)[0].GetDict();
  EXPECT_EQ(*((text_node.FindStringByDottedPath(
                "contentAttributes.textInfo.textContent"))),
            "Visible Text");
}

// Test the extraction of the ARIA label and aria-labelledby.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_BothSourcesOfAriaLabels) {
  const std::string html =
      "<html><body>"
      "  <div id=\"label1\">Label 1</div>"
      "  <div id=\"label2\">Label 2</div>"
      "  <div id=\"label3\">Unused label</div>"
      "  <button aria-label=\"Direct Label\" aria-labelledby=\"label1 "
      "label2\">Click me</button>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(4));

  ASSERT_TRUE(result_value);
  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);

  ASSERT_EQ(children->size(), 4u);

  const base::DictValue& button_node = (*children)[3].GetDict();
  const std::string* label =
      button_node.FindStringByDottedPath("contentAttributes.label");
  ASSERT_TRUE(label);
  EXPECT_EQ(*label, "Label 1 Label 2");
}

// Test the extraction of the ARIA label when only aria-label is present.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_AriaLabelOnly) {
  const std::string html =
      "<html><body>"
      "  <button aria-label=\"Direct Label\">Click me</button>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(4));

  ASSERT_TRUE(result_value);
  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);

  ASSERT_EQ(children->size(), 1u);

  const base::DictValue& button_node = (*children)[0].GetDict();
  const std::string* label =
      button_node.FindStringByDottedPath("contentAttributes.label");
  ASSERT_TRUE(label);
  EXPECT_EQ(*label, "Direct Label");
}

// Test that -webkit-text-security is respected for ARIA label and table name
// extraction.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_TextSecurityBypass) {
  const std::string html =
      "<html><body>"
      "  <span id=\"secret\" style=\"-webkit-text-security: "
      "disc\">9999-8888</span>"
      "  <button id=\"btn\" aria-labelledby=\"secret\">Submit</button>"
      "  <table>"
      "    <caption style=\"-webkit-text-security: disc\">My Secret "
      "Table</caption>"
      "    <thead><tr><th>Header</th></tr></thead>"
      "    <tbody><tr><td>Body</td></tr></tbody>"
      "  </table>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(4));

  ASSERT_TRUE(result_value);
  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);

  // Expected children:
  // 1. Span container (with the masked text inside)
  // 2. Inter-element " " text node between inline <span> and <button>
  // 3. Button (referencing the span via aria-labelledby)
  // 4. Table (with the caption)
  ASSERT_EQ(children->size(), 4u);

  const std::string expected_mask =
      "\u2022\u2022\u2022\u2022\u2022\u2022\u2022";

  // Verify Span's text node is masked correctly.
  const base::DictValue& text_node = (*children)[0].GetDict();
  const std::string* span_text = text_node.FindStringByDottedPath(
      "contentAttributes.textInfo.textContent");
  ASSERT_TRUE(span_text);
  EXPECT_EQ(*span_text, expected_mask);

  // Verify Button's ARIA label is masked correctly.
  const base::DictValue& button_node = (*children)[2].GetDict();
  const std::string* button_label =
      button_node.FindStringByDottedPath("contentAttributes.label");
  ASSERT_TRUE(button_label);
  EXPECT_EQ(*button_label, expected_mask);

  // Verify Table's caption is masked correctly.
  const base::DictValue& table_node = (*children)[3].GetDict();
  std::optional<double> attribute_type =
      table_node.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(attribute_type.has_value());
  EXPECT_EQ(
      static_cast<int>(attribute_type.value()),
      static_cast<int>(optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE));
  const std::string* table_name = table_node.FindStringByDottedPath(
      "contentAttributes.tableData.tableName");
  ASSERT_TRUE(table_name);
  EXPECT_EQ(*table_name, expected_mask);
}

TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_AriaRoles) {
  const std::string html =
      "<html><body>"
      "  <header role=\"banner\">Header</header>"
      "  <nav role=\"navigation\">Nav</nav>"
      "  <div role=\"search\">Search</div>"
      "  <main role=\"main\">Main</main>"
      "  <article role=\"article\">Article</article>"
      "  <section role=\"region\">Section</section>"
      "  <aside role=\"complementary\">Aside</aside>"
      "  <footer role=\"contentinfo\">Footer</footer>"
      "  <div style=\"content-visibility: hidden;\">Hidden</div>"
      "  <div role=\"unknown search\">Fallback</div>"
      "  <footer role=\"banner\">Multi</footer>"
      "</body></html>";

  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(4));

  ASSERT_TRUE(result_value->is_dict());
  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 11u);

  const std::vector<std::vector<int>> expected_roles = {
      {static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_HEADER)},
      {static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_NAV)},
      {static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_SEARCH)},
      {static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_MAIN)},
      {static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_ARTICLE)},
      {static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_SECTION)},
      {static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_ASIDE)},
      {static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_FOOTER)},
      {static_cast<int>(
          optimization_guide::proto::ANNOTATED_ROLE_CONTENT_HIDDEN)},
      // Skips "unknown", maps "search"
      {static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_SEARCH)},
      // Gets FOOTER from tag, and HEADER from aria
      {static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_FOOTER),
       static_cast<int>(optimization_guide::proto::ANNOTATED_ROLE_HEADER)},
  };

  for (size_t i = 0; i < expected_roles.size(); ++i) {
    const base::DictValue& node = (*children)[i].GetDict();
    const base::ListValue* annotated_roles =
        node.FindListByDottedPath("contentAttributes.annotatedRoles");
    ASSERT_TRUE(annotated_roles);
    ASSERT_EQ(annotated_roles->size(), expected_roles[i].size());

    for (size_t j = 0; j < expected_roles[i].size(); ++j) {
      EXPECT_EQ(static_cast<int>((*annotated_roles)[j].GetDouble()),
                expected_roles[i][j])
          << "mismatch for child " << i << " at role index " << j;
    }
  }
}

TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_AXRole_WithActionable) {
  const std::string html =
      "<html><body>"
      "  <div role=\"button\">Button</div>"
      "  <div role=\"random_unknown_role\" tabindex=\"0\">Unknown</div>"
      "  <div tabindex=\"0\">No Role</div>"
      "  <div role=\"\" tabindex=\"0\">Empty Role</div>"
      "  <div role=\"none\" tabindex=\"0\">None</div>"
      "  <div role=\"presentation\" tabindex=\"0\">Presentation</div>"
      "  <div role=\"invalid BUTTON link\">Fallback Button</div>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(4));

  ASSERT_TRUE(result_value->is_dict());
  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);

  ASSERT_EQ(children->size(), 7u);

  // Check the button node structure.
  const base::DictValue& button_node = (*children)[0].GetDict();
  std::optional<double> button_role =
      button_node.FindDoubleByDottedPath("contentAttributes.ariaRole");
  ASSERT_TRUE(button_role.has_value());
  EXPECT_EQ(static_cast<int>(button_role.value()), 9);  // AX_ROLE_BUTTON

  const base::ListValue* button_content_children =
      button_node.FindList("childrenNodes");
  ASSERT_TRUE(button_content_children);
  ASSERT_EQ(button_content_children->size(), 1u);
  const base::DictValue& button_text_node =
      (*button_content_children)[0].GetDict();
  const std::string* button_text = button_text_node.FindStringByDottedPath(
      "contentAttributes.textInfo.textContent");
  ASSERT_TRUE(button_text);
  EXPECT_EQ(*button_text, "Button");

  // Keep the focusable node, but omit unrecognized explicit role metadata.
  const base::DictValue& unknown_node = (*children)[1].GetDict();
  std::optional<double> unknown_role =
      unknown_node.FindDoubleByDottedPath("contentAttributes.ariaRole");
  EXPECT_FALSE(unknown_role.has_value());

  const base::ListValue* unknown_content_children =
      unknown_node.FindList("childrenNodes");
  ASSERT_TRUE(unknown_content_children);
  ASSERT_EQ(unknown_content_children->size(), 1u);
  const base::DictValue& unknown_text_node =
      (*unknown_content_children)[0].GetDict();
  const std::string* unknown_text = unknown_text_node.FindStringByDottedPath(
      "contentAttributes.textInfo.textContent");
  ASSERT_TRUE(unknown_text);
  EXPECT_EQ(*unknown_text, "Unknown");

  // Missing and empty roles also leave the field unset.
  const base::DictValue& no_role_node = (*children)[2].GetDict();
  std::optional<double> missing_role =
      no_role_node.FindDoubleByDottedPath("contentAttributes.ariaRole");
  EXPECT_FALSE(missing_role.has_value());
  EXPECT_FALSE(
      (*children)[3].GetDict().FindByDottedPath("contentAttributes.ariaRole"));

  // Presentational roles are recognized and both serialize as AX_ROLE_NONE.
  for (size_t i : {4u, 5u}) {
    SCOPED_TRACE(i);
    const auto role = (*children)[i].GetDict().FindDoubleByDottedPath(
        "contentAttributes.ariaRole");
    ASSERT_TRUE(role.has_value());
    EXPECT_EQ(static_cast<int>(*role), optimization_guide::proto::AX_ROLE_NONE);
  }

  // Skip invalid tokens and use the first recognized role, ignoring case.
  const auto fallback_role = (*children)[6].GetDict().FindDoubleByDottedPath(
      "contentAttributes.ariaRole");
  ASSERT_TRUE(fallback_role.has_value());
  EXPECT_EQ(static_cast<int>(*fallback_role),
            optimization_guide::proto::AX_ROLE_BUTTON);
}

// Test the extraction of label elements and their associated control IDs.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_LabelForDomNodeId) {
  const std::string html = "<html><body><label for=\"myInput\"><span>My "
                           "<strong>Label</strong></span></label><input "
                           "id=\"myInput\" type=\"text\"></body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,  // Required to trigger
                                                     // label control resolution
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 2u);

  const base::DictValue* label_node = &(*children)[0].GetDict();
  const base::DictValue* input_node = &(*children)[1].GetDict();

  std::optional<double> label_attribute_type =
      label_node->FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_EQ(
      label_attribute_type,
      static_cast<double>(optimization_guide::proto::CONTENT_ATTRIBUTE_LABEL));

  std::optional<double> input_attribute_type =
      input_node->FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_EQ(input_attribute_type,
            static_cast<double>(
                optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL));

  std::optional<double> input_dom_node_id =
      input_node->FindDoubleByDottedPath("contentAttributes.domNodeId");
  ASSERT_TRUE(input_dom_node_id.has_value());

  std::optional<double> label_for_dom_node_id =
      label_node->FindDoubleByDottedPath("contentAttributes.labelForDomNodeId");
  ASSERT_TRUE(label_for_dom_node_id.has_value());
  EXPECT_EQ(*label_for_dom_node_id, *input_dom_node_id);
}

// Test the Scroller Info extraction when a canvas is present on the page.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ScrollerInfo) {
  const std::string html =
      "<html><body>"
      "  <div id=\"scroller\" style=\"width: 100px; height: 100px; overflow: "
      "auto;\">"
      "    <div style=\"width: 200px; height: 300px;\"></div>"
      "  </div>"
      "  <canvas></canvas>"
      "  <script>"
      "    let el = document.getElementById('scroller');"
      "    el.scrollLeft = 50;"
      "    el.scrollTop = 70;"
      "  </script>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 1u);

  const base::DictValue& div_node = (*children)[0].GetDict();
  const base::DictValue* interaction_info =
      div_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info);

  const base::DictValue* scroller_info =
      interaction_info->FindDict("scrollerInfo");
  ASSERT_TRUE(scroller_info);

  const base::DictValue* scrolling_bounds =
      scroller_info->FindDict("scrollingBounds");
  ASSERT_TRUE(scrolling_bounds);

  std::optional<double> width = scrolling_bounds->FindDouble("width");
  ASSERT_TRUE(width.has_value());
  EXPECT_EQ(static_cast<int>(width.value()), 200);

  std::optional<double> height = scrolling_bounds->FindDouble("height");
  ASSERT_TRUE(height.has_value());
  EXPECT_EQ(static_cast<int>(height.value()), 300);

  const base::DictValue* visible_area = scroller_info->FindDict("visibleArea");
  ASSERT_TRUE(visible_area);

  std::optional<double> visible_x = visible_area->FindDouble("x");
  ASSERT_TRUE(visible_x.has_value());
  EXPECT_EQ(static_cast<int>(visible_x.value()), 50);

  std::optional<double> visible_y = visible_area->FindDouble("y");
  ASSERT_TRUE(visible_y.has_value());
  EXPECT_EQ(static_cast<int>(visible_y.value()), 70);

  std::optional<double> visible_w = visible_area->FindDouble("width");
  ASSERT_TRUE(visible_w.has_value());
  EXPECT_EQ(static_cast<int>(visible_w.value()), 100);

  std::optional<double> visible_h = visible_area->FindDouble("height");
  ASSERT_TRUE(visible_h.has_value());
  EXPECT_EQ(static_cast<int>(visible_h.value()), 100);

  EXPECT_FALSE(visible_area->FindDouble("top").has_value());
  EXPECT_FALSE(visible_area->FindDouble("left").has_value());
  EXPECT_FALSE(visible_area->FindDouble("bottom").has_value());
  EXPECT_FALSE(visible_area->FindDouble("right").has_value());

  std::optional<bool> user_scrollable_horizontal =
      scroller_info->FindBool("userScrollableHorizontal");
  ASSERT_TRUE(user_scrollable_horizontal.has_value());
  EXPECT_TRUE(user_scrollable_horizontal.value());

  std::optional<bool> user_scrollable_vertical =
      scroller_info->FindBool("userScrollableVertical");
  ASSERT_TRUE(user_scrollable_vertical.has_value());
  EXPECT_TRUE(user_scrollable_vertical.value());
}

// Tests that generic scrollable divs do not extract scroller info in
// non-actionable mode when no canvas is present on the page.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ScrollerInfo_SkippedWithoutCanvas) {
  const std::string html =
      "<html><body>"
      "  <div id=\"scroller\" style=\"width: 100px; height: 100px; overflow: "
      "auto;\">"
      "    <div style=\"width: 200px; height: 300px;\"></div>"
      "  </div>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 1u);

  const base::DictValue& div_node = (*children)[0].GetDict();
  const base::DictValue* interaction_info =
      div_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  EXPECT_FALSE(interaction_info);
}

// Tests that scroller info is extracted for all nodes when a canvas is present.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ScrollerInfo_Canvas) {
  const std::string html =
      "<html><body>"
      "  <canvas id=\"canvas_scroller\" style=\"display: block; width: 100px; "
      "height: 100px; overflow: auto;\">"
      "    <div style=\"width: 200px; height: 300px;\"></div>"
      "  </canvas>"
      "  <div id=\"div_scroller\" style=\"width: 100px; height: 100px; "
      "overflow: auto;\">"
      "    <div style=\"width: 200px; height: 300px;\"></div>"
      "  </div>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);

  ASSERT_GE(children->size(), 2u);

  // 1. Check canvas_scroller
  const base::DictValue& canvas_node = (*children)[0].GetDict();
  const base::DictValue* canvas_interaction_info =
      canvas_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(canvas_interaction_info);
  const base::DictValue* canvas_scroller_info =
      canvas_interaction_info->FindDict("scrollerInfo");
  ASSERT_TRUE(canvas_scroller_info);
  ASSERT_TRUE(canvas_scroller_info->FindDict("scrollingBounds"));
  ASSERT_TRUE(canvas_scroller_info->FindDict("visibleArea"));

  // 2. Check div_scroller
  const base::DictValue& div_node = (*children)[1].GetDict();
  const base::DictValue* div_interaction_info =
      div_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(div_interaction_info);
  const base::DictValue* div_scroller_info =
      div_interaction_info->FindDict("scrollerInfo");
  ASSERT_TRUE(div_scroller_info);
  ASSERT_TRUE(div_scroller_info->FindDict("scrollingBounds"));
  ASSERT_TRUE(div_scroller_info->FindDict("visibleArea"));
}

// Test that absolute positioned elements are not clipped by static ancestors
// with overflow: hidden.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_Geometry_AbsoluteClipping) {
  const std::string html =
      "<html><body>"
      "  <div style=\"position: static; overflow: hidden; width: 100px; "
      "height: 100px;\">"
      "    <div id=\"target\" role=\"region\" style=\"position: absolute; top: "
      "120px; left: 120px; width: 50px; height: 50px;\">"
      "      Absolute Content"
      "    </div>"
      "  </div>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);

  // We expect the static div to be extracted (as it has overflow: hidden and
  // acts as container).
  ASSERT_GE(children->size(), 1u);
  const base::DictValue& div_node = (*children)[0].GetDict();
  const base::ListValue* div_children = div_node.FindList("childrenNodes");
  ASSERT_TRUE(div_children);
  ASSERT_GE(div_children->size(), 1u);

  const base::DictValue& target_node = (*div_children)[0].GetDict();

  const base::DictValue* geometry =
      target_node.FindDictByDottedPath("contentAttributes.geometry");
  ASSERT_TRUE(geometry) << "Geometry not found for target node";

  const base::DictValue* visible_box = geometry->FindDict("visibleBoundingBox");
  ASSERT_TRUE(visible_box) << "visibleBoundingBox not found";

  // If it was clipped to the parent (100x100), width/height would likely be 0
  // or negative since it's at 120,120. So if width is 50, it means it was NOT
  // clipped.
  std::optional<double> width = visible_box->FindDouble("width");
  ASSERT_TRUE(width.has_value());
  EXPECT_EQ(static_cast<int>(width.value()), 50);

  std::optional<double> height = visible_box->FindDouble("height");
  ASSERT_TRUE(height.has_value());
  EXPECT_EQ(static_cast<int>(height.value()), 50);

  const base::DictValue* outer_box = geometry->FindDict("outerBoundingBox");
  ASSERT_TRUE(outer_box);

  // Verify that outer bounds equal visible bounds when there is no clipping.
  EXPECT_EQ(outer_box->FindDouble("width"), width);
  EXPECT_EQ(outer_box->FindDouble("height"), height);
  EXPECT_EQ(outer_box->FindDouble("x"), visible_box->FindDouble("x"));
  EXPECT_EQ(outer_box->FindDouble("y"), visible_box->FindDouble("y"));
}

// Test that absolute positioned elements are clipped by positioned ancestors
// with overflow: hidden.
TEST_F(
    PageContextExtractorJavaScriptFeatureTest,
    ExtractPageContext_RichExtraction_Geometry_AbsoluteClipping_PositionedAncestor) {
  const std::string html =
      "<html><body>"
      "  <div style=\"position: relative; overflow: hidden; width: 100px; "
      "height: 100px;\">"
      "    <div id=\"target\" role=\"region\" style=\"position: absolute; top: "
      "120px; left: 120px; width: 50px; height: 50px;\">"
      "      Absolute Content"
      "    </div>"
      "  </div>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);

  // We expect the relative div to be extracted.
  ASSERT_GE(children->size(), 1u);
  const base::DictValue& div_node = (*children)[0].GetDict();
  const base::ListValue* div_children = div_node.FindList("childrenNodes");
  ASSERT_TRUE(div_children);

  // Since the child is positioned at top: 120px, left: 120px relative to the
  // parent, and the parent container size is 100px x 100px with overflow:
  // hidden, the child is completely clipped. If the element gets extracted, its
  // visible bounding box is omitted by the script.
  if (div_children->size() == 0) {
    // If not extracted because not visible, that's also a valid result of
    // clipping.
    return;
  }

  ASSERT_GE(div_children->size(), 1u);
  const base::DictValue& target_node = (*div_children)[0].GetDict();

  const base::DictValue* geometry =
      target_node.FindDictByDottedPath("contentAttributes.geometry");
  ASSERT_TRUE(geometry);

  const base::DictValue* visible_box = geometry->FindDict("visibleBoundingBox");
  // Since the child is positioned at top: 120px, left: 120px relative to its
  // parent, and the parent container size is 100px x 100px with overflow:
  // hidden, the child is fully clipped and its visible bounding box is omitted
  // by the script.
  EXPECT_FALSE(visible_box)
      << "Expected visibleBoundingBox to be missing for fully clipped element";
}

// Test that absolute positioned elements are clipped by static ancestors with
// overflow: hidden if their containing block is a descendant of the clipping
// ancestor.
// In this scenario, the parent is positioned relative, so it is clipped by the
// static grandparent container. This visible clip bounds constraint is then
// correctly inherited by its absolute positioned child. If the parent instead
// had absolute positioning, it would skip the static grandparent entirely,
// meaning the absolute child would not be clipped.
TEST_F(
    PageContextExtractorJavaScriptFeatureTest,
    ExtractPageContext_RichExtraction_Geometry_AbsoluteClipping_ChainedContainingBlock) {
  const std::string html =
      "<html><body>"
      "  <div style=\"position: static; overflow: hidden; width: 100px; "
      "height: 100px;\">"
      "    <div role=\"region\" style=\"position: relative; overflow: visible; "
      "width: 200px; height: 200px;\">"
      "      <div id=\"target\" role=\"region\" style=\"position: absolute; "
      "top: 120px; left: 120px; width: 50px; height: 50px;\">"
      "        Absolute Content"
      "      </div>"
      "    </div>"
      "  </div>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);

  ASSERT_GE(children->size(), 1u);
  const base::DictValue& static_div = (*children)[0].GetDict();
  const base::ListValue* static_div_children =
      static_div.FindList("childrenNodes");
  ASSERT_TRUE(static_div_children);

  ASSERT_GE(static_div_children->size(), 1u);
  const base::DictValue& relative_div = (*static_div_children)[0].GetDict();
  const base::ListValue* relative_div_children =
      relative_div.FindList("childrenNodes");
  ASSERT_TRUE(relative_div_children);

  if (relative_div_children->size() == 0) {
    return;
  }

  ASSERT_GE(relative_div_children->size(), 1u);
  const base::DictValue& target_node = (*relative_div_children)[0].GetDict();

  const base::DictValue* geometry =
      target_node.FindDictByDottedPath("contentAttributes.geometry");
  ASSERT_TRUE(geometry);

  const base::DictValue* visible_box = geometry->FindDict("visibleBoundingBox");
  EXPECT_FALSE(visible_box) << "Expected visibleBoundingBox to be missing for "
                               "chained fully clipped element";
}

// Verifies that ExtractPageContext payload is a string.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       VerifiesRawJavascriptExtractionResultType) {
  const std::string html = "<html><body><p>Test</p></body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  base::test::TestFuture<base::Value> future;

  base::ListValue parameters;
  parameters.Append("nonce");
  parameters.Append(false);  // include_cross_origin_frame_content
  parameters.Append(false);  // use_rich_extraction
  parameters.Append(false);  // use_rich_extraction_with_actionable
  parameters.Append(false);  // extract_paid_content
  parameters.Append(false);  // attempt_paid_content_json_fixing

  feature()
      ->GetWebFramesManager(web_state())
      ->GetMainWebFrame()
      ->CallJavaScriptFunction(
          "pageContextExtractor.extractPageContext", parameters,
          base::BindOnce(
              [](base::OnceCallback<void(base::Value)> callback,
                 const base::Value* value) {
                std::move(callback).Run(value ? value->Clone() : base::Value());
              },
              future.GetCallback()),
          base::Seconds(1));

  base::Value raw_result = future.Take();

  EXPECT_TRUE(raw_result.is_string()) << "Expected a string payload.";
}

// Test the extraction of Z-order in a standard scenario where the actionable
// element is fully visible and reachable.
//
// Layout and Expected Z-Order (Painting Order):
//
// +-----------------------------------+
// |                                   |
// |  [=========] (1. Button)          |
// |                                   |
// +-----------------------------------+
//
// Expectations:
// - A single actionable button is on the screen.
// - It should receive a documentScopedZOrder of 1.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ZOrder_Generic) {
  const std::string html = R"(
    <html>
      <body style="margin: 0; padding: 0;">
        <button style="position: absolute; top: 10px; left: 10px; width: 100px; height: 50px;">
          Click me
        </button>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 1u);

  const base::DictValue& button_node = (*children)[0].GetDict();
  const base::DictValue* interaction_info =
      button_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info);
  EXPECT_EQ(interaction_info->FindDouble("documentScopedZOrder"), 1.0);
}

// Test the extraction of Z-order when an actionable element is physically
// covered by another element, but the covering element has
// pointer-events: none, making the actionable element underneath reachable.
//
// Layout and Expected Z-Order (Painting Order):
//
// +-----------------------------------+
// |                                   |
// | +-----------------------+         |
// | |///////////////////////|         |
// | |//[=========]//////////|         |
// | |//(1. Button)//////////|         |
// | |///////////////////////|         |
// | +-----------------------+         |
// | (2. Overlay - pointer-events:none)|
// |                                   |
// +-----------------------------------+
//
// Legend:
// - "/": Area covered by the "transparent" overlay where the elements
//        underneath are reachable.
//
// Expectations:
// - The overlay covers the button but has pointer-events: none, making the
// button reachable via raycasts.
// - The overlay is a generic container and not actionable.
// - The button should successfully receive a
// documentScopedZOrder of 1.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ZOrder_PointerEventsNone) {
  const std::string html = R"(
    <html>
      <body style="margin: 0; padding: 0;">
        <button style="position: absolute; top: 10px; left: 10px; width: 100px; height: 50px;">
          Click me
        </button>
        <div style="position: absolute; top: 0; left: 0; width: 200px; height: 100px; background: red; pointer-events: none;">
          Overlay
        </div>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 2u);

  const base::DictValue& button_node = (*children)[0].GetDict();
  const base::DictValue* interaction_info =
      button_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info);
  EXPECT_EQ(interaction_info->FindDouble("documentScopedZOrder"), 1.0);

  const base::DictValue& div_node = (*children)[1].GetDict();
  EXPECT_FALSE(
      div_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo"));
}

// Test the extraction of Z-order when the topmost element at the hit test
// coordinate is a child/descendant of the actionable element (e.g., a span
// inside a button). The parent element should still receive a Z-order.
//
// Layout and Expected Z-Order (Painting Order):
//
// +-----------------------------------+
// |                                   |
// |  [=========]                      |
// |  [ (Span)  ] (1. Button)          |
// |  [=========]                      |
// |                                   |
// +-----------------------------------+
//
// Expectations:
// - The span completely covers the button, but it is a child of the button.
// - Hit tests on the button will hit the span, which is a descendant, meaning
// the button is still considered reachable.
// - The button should receive a documentScopedZOrder of 1.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ZOrder_ChildElementTopMost) {
  const std::string html = R"(
    <html>
      <body style="margin: 0; padding: 0;">
        <button style="position: absolute; top: 10px; left: 10px; width: 100px; height: 50px;">
          <span style="display: block; width: 100%; height: 100%;">
            Click me
          </span>
        </button>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 1u);

  const base::DictValue& button_node = (*children)[0].GetDict();
  const base::DictValue* interaction_info =
      button_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info);
  EXPECT_EQ(interaction_info->FindDouble("documentScopedZOrder"), 1.0);
}

// Test the extraction of Z-order when an actionable element is completely
// outside the visible viewport. It should not receive a Z-order.
//
// Layout and Expected Z-Order (Painting Order):
//
// +-----------------------------------+ (Visible Viewport)
// |                                   |
// |                                   |
// +-----------------------------------+
//  . . . . . . . . . . . . . . . . . .
//  .                                 .
//  . [=========] (Button)            .
//  .                                 .
//  . . . . . . . . . . . . . . . . . .
//
// Expectations:
// - The button is rendered completely outside the visible viewport.
// - elementsFromPoint at an offscreen coordinate returns null/empty.
// - It should not receive a Z-order.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ZOrder_OffScreen) {
  const std::string html = R"(
    <html>
      <head>
        <meta name="viewport" content="width=device-width, initial-scale=1.0">
      </head>
      <body style="margin: 0; padding: 0;">
        <button style="position: absolute; top: 2000px; left: 10px; width: 100px; height: 50px;">
          Click me
        </button>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 1u);

  const base::DictValue& button_node = (*children)[0].GetDict();
  const base::DictValue* interaction_info =
      button_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info);
  EXPECT_FALSE(interaction_info->FindDouble("documentScopedZOrder"));
}

// Tests extraction of Z-order for overlapping actionable elements.
//
// Layout and Expected Z-Order (Painting Order):
//
// +-----------------------------------+ (0. Background)     Y-axis
// |                                   |                       | 0px
// |  [=========] (1. Button 1)        |                       | 10px
// |                                   |                       |
// |                                   |                       |
// | +-----------------------+ - - - - |                       | 90px
// | |///////////////////////|         |                       |
// | |//[=========]//////////|         |                       | 100px
// | |//(2. Button 2)////////|         |                       |
// | |///////////////////////|         |                       |
// | +-----------------------+         |                       | 190px
// | (3. Red Overlay - z-index: 999)   |                       |
// |                                   |                       v
// +-----------------------------------+
//
// Legend:
// - "/": Area covered by the "opaque" overlay where the elements
//        underneath are not reachable.
//
// Expectations:
// - Background and Overlay are generic containers/divs and are thus not
//   considered "actionable". They will not receive a Z-order in the output.
// - Button 1 and Button 2 are actionable elements.
// - Because both buttons possess valid geometry and interaction info, they will
//   both be processed and sorted relative to each other based on their visual
//   stacking. Button 1 receives Z-order 1, and Button 2 receives Z-order 2.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ZOrder_Overlap) {
  const std::string html = R"(
    <html>
      <body style="margin: 0; padding: 0;">
        <div style="width: 100vw; height: 100vh; position: absolute; top: 0; left: 0; background: white;"></div>
        <input type="button" id="btn1" value="Click Me" style="position: absolute; top: 10px; left: 10px; width: 100px; height: 50px;"/>
        <input type="button" id="btn2" value="Hidden" style="position: absolute; top: 100px; left: 10px; width: 100px; height: 50px;"/>
        <div id="overlay" style="position: absolute; top: 90px; left: 0; width: 200px; height: 100px; background: red; z-index: 999;">
          Overlay
        </div>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 3u);

  const base::DictValue* btn1_node = &(*children)[0].GetDict();
  const base::DictValue* btn2_node = &(*children)[1].GetDict();

  const base::DictValue* interaction_info1 =
      btn1_node->FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info1);
  EXPECT_EQ(interaction_info1->FindDouble("documentScopedZOrder"), 1.0);

  const base::DictValue* interaction_info2 =
      btn2_node->FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info2);
  EXPECT_EQ(interaction_info2->FindDouble("documentScopedZOrder"), 2.0);

  // Validate the overlay does not receive a Z-Order.
  const base::DictValue* overlay_node = &(*children)[2].GetDict();
  const base::DictValue* interaction_info3 = overlay_node->FindDictByDottedPath(
      "contentAttributes.nodeInteractionInfo");
  EXPECT_FALSE(interaction_info3 &&
               interaction_info3->FindDouble("documentScopedZOrder"));
}

// Tests that `documentScopedZOrder` inside a same-origin iframe is computed
// within the iframe's own document and is not overwritten by the parent
// frame's z-order pass.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ZOrder_SameOriginIframe) {
  const std::string html = R"(
    <html>
      <body style="margin: 0; padding: 0;">
        <button id="main_btn" style="width: 80px; height: 40px;">Main</button>
        <iframe style="width: 200px; height: 200px; border: none;" srcdoc="
          <html>
            <body style='margin: 0; padding: 0;'>
              <button id='iframe_top' style='position: absolute; top: 10px; left: 10px; width: 80px; height: 40px; z-index: 2;'>Top</button>
              <button id='iframe_bottom' style='position: absolute; top: 10px; left: 10px; width: 80px; height: 40px; z-index: 1;'>Bottom</button>
            </body>
          </html>
        "></iframe>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  // [0]: main button, [1]: " " separator, [2]: iframe.
  ASSERT_EQ(children->size(), 3u);

  const base::DictValue& main_btn = (*children)[0].GetDict();
  EXPECT_EQ(main_btn.FindDoubleByDottedPath(
                "contentAttributes.nodeInteractionInfo.documentScopedZOrder"),
            1.0);

  const base::DictValue& iframe_node = (*children)[2].GetDict();
  const base::ListValue* iframe_children =
      iframe_node.FindList("childrenNodes");
  ASSERT_TRUE(iframe_children);
  ASSERT_EQ(iframe_children->size(), 1u);

  const base::DictValue& iframe_root = (*iframe_children)[0].GetDict();
  const base::ListValue* iframe_body_children =
      iframe_root.FindList("childrenNodes");
  ASSERT_TRUE(iframe_body_children);
  ASSERT_EQ(iframe_body_children->size(), 2u);

  // `iframe_top` appears first in DOM order with `z-index: 2` over
  // `iframe_bottom` (`z-index: 1`), so within the iframe document
  // `iframe_bottom` gets Z-order 1 and `iframe_top` gets Z-order 2.
  const base::DictValue& iframe_top = (*iframe_body_children)[0].GetDict();
  const base::DictValue& iframe_bottom = (*iframe_body_children)[1].GetDict();
  EXPECT_EQ(iframe_bottom.FindDoubleByDottedPath(
                "contentAttributes.nodeInteractionInfo.documentScopedZOrder"),
            1.0);
  EXPECT_EQ(iframe_top.FindDoubleByDottedPath(
                "contentAttributes.nodeInteractionInfo.documentScopedZOrder"),
            2.0);
}

// Tests that an actionable `rootNode` (`ROOT`) stays at `documentScopedZOrder`
// 1 even when a negative `z-index` descendant paints behind `<body>` and is
// hit-tested against an overlapping element.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtraction_ZOrder_ActionableRootNode) {
  const std::string html = R"(
    <html>
      <body onclick="void(0);" style="margin: 0; padding: 0;">
        <button id="standalone_btn" style="position: absolute; top: 10px; left: 10px; width: 80px; height: 40px;">Standalone</button>
        <button id="overlay_btn" style="position: absolute; top: 100px; left: 10px; width: 80px; height: 40px; z-index: 2;">Overlay</button>
        <button id="neg_btn" style="position: absolute; top: 100px; left: 10px; width: 80px; height: 40px; z-index: -1;">Negative</button>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  EXPECT_EQ(root_node->FindDoubleByDottedPath(
                "contentAttributes.nodeInteractionInfo.documentScopedZOrder"),
            1.0);

  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 3u);

  const base::DictValue& standalone_btn = (*children)[0].GetDict();
  const base::DictValue& overlay_btn = (*children)[1].GetDict();
  const base::DictValue& neg_btn = (*children)[2].GetDict();

  EXPECT_EQ(standalone_btn.FindDoubleByDottedPath(
                "contentAttributes.nodeInteractionInfo.documentScopedZOrder"),
            2.0);
  EXPECT_EQ(neg_btn.FindDoubleByDottedPath(
                "contentAttributes.nodeInteractionInfo.documentScopedZOrder"),
            3.0);
  EXPECT_EQ(overlay_btn.FindDoubleByDottedPath(
                "contentAttributes.nodeInteractionInfo.documentScopedZOrder"),
            4.0);
}

TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       ExtractPageContext_FormDisabledWithPollution) {
  // A form element containing an input with name="disabled".
  // Since HTMLFormElement has [LegacyOverrideBuiltIns], accessing form.disabled
  // returns the input element rather than undefined. Strictly checking
  // form.disabled === true prevents the form from being incorrectly marked as
  // disabled.
  const std::string html = R"(
    <html>
      <body>
        <form id="myForm">
          <input name="disabled" type="text" value="Not really disabled">
        </form>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value);
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(children);
  ASSERT_GE(children->size(), 1u);

  // The form element should be the first node in this hierarchy.
  const base::DictValue& form_node = (*children)[0].GetDict();
  std::optional<double> attribute_type =
      form_node.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(attribute_type.has_value());
  ASSERT_EQ(
      static_cast<int>(attribute_type.value()),
      static_cast<int>(optimization_guide::proto::CONTENT_ATTRIBUTE_FORM));

  // Verify the form itself does NOT have isDisabled set to true.
  // Note: If the pollution bug occurred, `nodeInteractionInfo` would be
  // incorrectly populated with `isDisabled = true`. In the correct/fixed case,
  // `nodeInteractionInfo` is either not populated (null) or has `isDisabled =
  // false`.
  const base::DictValue* interaction_info =
      form_node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  if (interaction_info) {
    EXPECT_FALSE(interaction_info->FindBool("isDisabled").value_or(false));
  }
}

// Tests that page context extraction does not throw an error when the document
// has no documentElement.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_NoDocumentElement) {
  const std::string html = "<html><body></body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Remove the documentElement.
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), @"document.documentElement.remove(); true;", feature()));

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  // Should successfully return none/null, rather than throwing a JS error
  // (which returns std::nullopt).
  ASSERT_TRUE(result_value.has_value());
  EXPECT_TRUE(result_value->is_none());
}

// Tests that page context extraction does not throw a TypeError when traversing
// non-HTMLElement nodes like SVG or MathML elements in actionable mode.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_RichExtractionWithActionable_SvgAndNonHtmlElements) {
  const std::string html =
      "<html><body>"
      "<svg width=\"100\" height=\"100\"><rect width=\"50\" "
      "height=\"50\"/></svg>"
      "<math><mrow><mi>x</mi></mrow></math>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());
  EXPECT_FALSE(result_value->is_none());
}

// Test that custom ARIA form controls capture standard placeholder attributes
// in addition to aria-placeholder.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_AriaControlPlaceholder) {
  const std::string html = R"(
    <html>
      <head>
        <meta name="viewport" content="width=device-width, initial-scale=1.0">
        <style>
          [contenteditable="true"][placeholder]:empty::before {
            content: attr(placeholder);
            color: #888;
            pointer-events: none;
            display: block;
          }
          [contenteditable="true"][aria-placeholder]:empty::before {
            content: attr(aria-placeholder);
            color: #888;
            pointer-events: none;
            display: block;
          }
        </style>
      </head>
      <body style="margin: 0; padding: 20px;">
        <div role="searchbox" contenteditable="true"
             placeholder="Search destination"
             style="width: 300px; height: 40px; border: 1px solid #ccc; padding: 8px; margin-bottom: 10px; display: block;"></div>
        <div role="textbox" contenteditable="true"
             aria-placeholder="Enter username"
             style="width: 300px; height: 40px; border: 1px solid #ccc; padding: 8px; display: block;"></div>
        <input type="text" aria-placeholder="Filter results"
               style="width: 300px; height: 40px; border: 1px solid #ccc; padding: 8px; display: block;">
        <textarea aria-placeholder="Enter description"
                  style="width: 300px; height: 40px; border: 1px solid #ccc; padding: 8px; display: block;"></textarea>
        <input type="text" placeholder="Primary placeholder" aria-placeholder="Secondary placeholder"
               style="width: 300px; height: 40px; border: 1px solid #ccc; padding: 8px; display: block;">
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());
  EXPECT_FALSE(result_value->is_none());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 5u);

  const base::DictValue& searchbox_node = (*root_children)[0].GetDict();
  const std::string* searchbox_placeholder =
      searchbox_node.FindStringByDottedPath(
          "contentAttributes.formControlData.placeholder");
  ASSERT_TRUE(searchbox_placeholder);
  EXPECT_EQ(*searchbox_placeholder, "Search destination");

  const base::DictValue& textbox_node = (*root_children)[1].GetDict();
  const std::string* textbox_placeholder = textbox_node.FindStringByDottedPath(
      "contentAttributes.formControlData.placeholder");
  ASSERT_TRUE(textbox_placeholder);
  EXPECT_EQ(*textbox_placeholder, "Enter username");

  const base::DictValue& input_node = (*root_children)[2].GetDict();
  const std::string* input_placeholder = input_node.FindStringByDottedPath(
      "contentAttributes.formControlData.placeholder");
  ASSERT_TRUE(input_placeholder);
  EXPECT_EQ(*input_placeholder, "Filter results");

  const base::DictValue& textarea_node = (*root_children)[3].GetDict();
  const std::string* textarea_placeholder =
      textarea_node.FindStringByDottedPath(
          "contentAttributes.formControlData.placeholder");
  ASSERT_TRUE(textarea_placeholder);
  EXPECT_EQ(*textarea_placeholder, "Enter description");

  const base::DictValue& precedence_node = (*root_children)[4].GetDict();
  const std::string* precedence_placeholder =
      precedence_node.FindStringByDottedPath(
          "contentAttributes.formControlData.placeholder");
  ASSERT_TRUE(precedence_placeholder);
  EXPECT_EQ(*precedence_placeholder, "Primary placeholder");
}

// Test that interactive elements clipped completely offscreen inside an
// overflow container (such as offscreen carousel slides) do not retain
// nodeInteractionInfo.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_CarouselOffscreenPruning) {
  const std::string html = R"(
    <html>
      <head>
        <meta name="viewport" content="width=device-width, initial-scale=1.0">
      </head>
      <body style="margin: 0; padding: 0;">
        <div style="overflow: hidden; width: 300px; height: 100px; position: relative;">
          <button style="position: absolute; left: 10px; top: 10px; width: 100px; height: 50px;">
            Visible Button
          </button>
          <button style="position: absolute; left: 1000px; top: 10px; width: 100px; height: 50px;">
            Offscreen Cloned Button
          </button>
        </div>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());
  EXPECT_FALSE(result_value->is_none());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 1u);

  const base::DictValue& container_node = (*root_children)[0].GetDict();
  const base::ListValue* container_children =
      container_node.FindList("childrenNodes");
  ASSERT_TRUE(container_children);
  ASSERT_GE(container_children->size(), 2u);

  const base::DictValue& visible_button = (*container_children)[0].GetDict();
  const base::DictValue* visible_interaction_info =
      visible_button.FindDictByDottedPath(
          "contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(visible_interaction_info);

  const base::DictValue& offscreen_button = (*container_children)[1].GetDict();
  const base::DictValue* offscreen_interaction_info =
      offscreen_button.FindDictByDottedPath(
          "contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(offscreen_interaction_info);
  const base::ListValue* disabled_reasons =
      offscreen_interaction_info->FindList("interactionDisabledReasons");
  ASSERT_TRUE(disabled_reasons);
  bool has_visually_unreachable = false;
  for (const base::Value& reason : *disabled_reasons) {
    if (reason.is_int() &&
        reason.GetInt() ==
            static_cast<int>(
                optimization_guide::proto::
                    INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE)) {
      has_visually_unreachable = true;
      break;
    }
  }
  EXPECT_TRUE(has_visually_unreachable);
  const base::ListValue* clickability_reasons =
      offscreen_interaction_info->FindList("clickabilityReasons");
  if (clickability_reasons) {
    EXPECT_TRUE(clickability_reasons->empty());
  }
  EXPECT_FALSE(
      offscreen_interaction_info->FindBool("isFocusable").value_or(false));
}

namespace {

// Verifies that an off-screen interactive element's positive interaction
// signals (`clickabilityReasons`, `isFocusable`, `documentScopedZOrder`,
// `scrollerInfo`) were pruned and
// `INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE` was recorded on
// `nodeInteractionInfo`.
void ExpectNodeInteractionPrunedAsUnreachable(const base::DictValue& node) {
  const base::DictValue* interaction_info =
      node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info);
  const base::ListValue* clickability_reasons =
      interaction_info->FindList("clickabilityReasons");
  if (clickability_reasons) {
    EXPECT_TRUE(clickability_reasons->empty());
  }
  EXPECT_FALSE(interaction_info->FindBool("isFocusable").value_or(false));
  EXPECT_FALSE(interaction_info->FindDouble("documentScopedZOrder"));
  EXPECT_FALSE(interaction_info->FindDict("scrollerInfo"));
  const base::ListValue* disabled_reasons =
      interaction_info->FindList("interactionDisabledReasons");
  ASSERT_TRUE(disabled_reasons);
  bool has_visually_unreachable = false;
  for (const base::Value& reason : *disabled_reasons) {
    if (reason.is_int() &&
        reason.GetInt() ==
            static_cast<int>(
                optimization_guide::proto::
                    INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE)) {
      has_visually_unreachable = true;
      break;
    }
  }
  EXPECT_TRUE(has_visually_unreachable);
}

// Verifies that a reachable interactive element retains its positive
// interaction signals (`clickabilityReasons` or `isFocusable`) and is not
// marked `INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE`.
void ExpectNodeInteractionActionable(const base::DictValue& node) {
  const base::DictValue* interaction_info =
      node.FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info);
  const base::ListValue* clickability_reasons =
      interaction_info->FindList("clickabilityReasons");
  ASSERT_TRUE(clickability_reasons);
  EXPECT_FALSE(clickability_reasons->empty());
  EXPECT_TRUE(interaction_info->FindBool("isFocusable").value_or(false));
  const base::ListValue* disabled_reasons =
      interaction_info->FindList("interactionDisabledReasons");
  if (disabled_reasons) {
    for (const base::Value& reason : *disabled_reasons) {
      EXPECT_NE(reason.GetIfInt(),
                static_cast<int>(
                    optimization_guide::proto::
                        INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE));
    }
  }
}

}  // namespace

// Tests that document-level elements anchored outside the scrollable document
// bounds (negative coordinates via absolute, relative, or transform) have
// positive interaction info pruned as `VISUALLY_UNREACHABLE`, whereas offscreen
// elements within the scrollable document bounds and zero-sized wrappers retain
// actionable `nodeInteractionInfo`.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_AnchoredOffscreen_DocumentBounds) {
  const std::string html = R"(
    <html>
      <head>
        <meta name="viewport" content="width=device-width, initial-scale=1.0">
      </head>
      <body style="margin: 0; padding: 0;">
        <button style="position: absolute; left: -9999px; top: 0; width: 100px; height: 40px;">
          Absolute Negative
        </button>
        <button style="position: relative; left: -9999px; top: 0; width: 100px; height: 40px;">
          Relative Negative
        </button>
        <button style="transform: translate(-9999px, -9999px); width: 100px; height: 40px;">
          Transform Negative
        </button>
        <button style="position: absolute; left: 10px; top: 2000px; width: 100px; height: 40px;">
          Scrollable Below Fold
        </button>
        <button style="position: absolute; left: -9999px; top: 0; width: 0; height: 0; padding: 0; border: 0;">
          Zero Sized Wrapper
        </button>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue* root_node =
      result_value->GetDict().FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  // Includes 1 " " text node at index 2 between the two in-flow buttons.
  ASSERT_EQ(root_children->size(), 6u);

  // 0: `position: absolute; left: -9999px` -> unreachable, pruned.
  ExpectNodeInteractionPrunedAsUnreachable((*root_children)[0].GetDict());

  // 1: `position: relative; left: -9999px` -> unreachable, pruned.
  ExpectNodeInteractionPrunedAsUnreachable((*root_children)[1].GetDict());

  // 3: `transform: translate(-9999px, -9999px)` -> unreachable, pruned.
  ExpectNodeInteractionPrunedAsUnreachable((*root_children)[3].GetDict());

  // 4: `top: 2000px` -> offscreen (no Z-order) but within scrollable document
  // bounds, so actionable interaction info is retained.
  ExpectNodeInteractionActionable((*root_children)[4].GetDict());
  const base::DictValue* scrollable_interaction =
      (*root_children)[4].GetDict().FindDictByDottedPath(
          "contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(scrollable_interaction);
  EXPECT_FALSE(scrollable_interaction->FindDouble("documentScopedZOrder"));

  // 5: Zero-sized element -> not pruned by geometry alone.
  ExpectNodeInteractionActionable((*root_children)[5].GetDict());
}

// Tests that scrolling a document preserves actionable `nodeInteractionInfo`
// for elements scrolled above the current viewport (reachable by scrolling back
// up) while pruning elements at negative document coordinates.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_AnchoredOffscreen_ScrolledDocument) {
  const std::string html = R"(
    <html>
      <head>
        <meta name="viewport" content="width=device-width, initial-scale=1.0">
      </head>
      <body style="margin: 0; padding: 0;">
        <iframe id="scrolled_frame" style="border: 0; width: 200px; height: 200px;"
          srcdoc="
            <body style='margin: 0; padding: 0; height: 5000px;'>
              <button style='position: absolute; left: 10px; top: 100px; width: 100px; height: 40px;'>
                Scrolled Past Top
              </button>
              <button style='position: absolute; left: 10px; top: -500px; width: 100px; height: 40px;'>
                Above Document Origin
              </button>
            </body>
          ">
        </iframe>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(),
      @"document.getElementById('scrolled_frame').contentWindow.scrollTo(0, "
      @"1500); true;",
      feature()));

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue* root_node =
      result_value->GetDict().FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_EQ(root_children->size(), 1u);

  const base::ListValue* iframe_children =
      (*root_children)[0].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(iframe_children);
  ASSERT_EQ(iframe_children->size(), 1u);

  const base::ListValue* doc_children =
      (*iframe_children)[0].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(doc_children);
  ASSERT_EQ(doc_children->size(), 2u);

  // 0: `top: 100px` scrolled above viewport (`scrollTop = 1500`) -> reachable
  // by scrolling back up.
  ExpectNodeInteractionActionable((*doc_children)[0].GetDict());

  // 1: `top: -500px` above document origin -> unreachable even at scrollTop 0.
  ExpectNodeInteractionPrunedAsUnreachable((*doc_children)[1].GetDict());
}

// Tests `isAnchoredOffscreen` handling for `position: fixed` elements and
// subtrees, including offscreen fixed elements, fixed sheets translated
// offscreen, fixed elements inside transformed ancestors, and fixed elements
// interacting with overflow containers.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_AnchoredOffscreen_FixedPosition) {
  const std::string html = R"(
    <html>
      <head>
        <meta name="viewport" content="width=device-width, initial-scale=1.0">
      </head>
      <body style="margin: 0; padding: 0;">
        <button style="position: fixed; top: 2000px; left: 10px; width: 100px; height: 40px;">
          Fixed Offscreen
        </button>
        <div style="position: fixed; left: 0; right: 0; bottom: 0; height: 100px; transform: translateY(100%);">
          <button style="width: 100px; height: 40px;">
            Child In Offscreen Fixed Sheet
          </button>
        </div>
        <div style="position: absolute; top: 2000px; left: 10px; width: 200px; height: 100px; transform: translateZ(0);">
          <button style="position: fixed; top: 0; left: 0; width: 100px; height: 40px;">
            Fixed Inside Transformed Ancestor Below Fold
          </button>
        </div>
        <div style="overflow: auto; width: 200px; height: 200px; position: relative;">
          <div style="height: 2000px;">
            <button style="position: fixed; left: 0; top: 2000px; width: 100px; height: 40px;">
              Fixed Child Of Scroller Offscreen
            </button>
          </div>
        </div>
        <div style="overflow: auto; width: 200px; height: 200px; position: absolute; left: -9999px; top: 0;">
          <div style="position: fixed; overflow: auto; width: 100px; height: 100px; left: 10px; top: 10px;">
            <div style="height: 500px; position: relative;">
              <button style="position: absolute; left: 5px; top: 300px; width: 80px; height: 30px;">
                Scrollable Child Inside Fixed Scroller Escaping Offscreen Ancestor
              </button>
            </div>
          </div>
        </div>
        <div style="overflow: hidden; width: 100px; height: 100px; position: relative;">
          <div style="transform: translateZ(0); width: 100px; height: 100px;">
            <button style="position: fixed; left: 200px; top: 10px; width: 80px; height: 30px;">
              Fixed Clipped By Overflow Hidden Via Unemitted Transform
            </button>
          </div>
        </div>
        <div style="transform: translateZ(0); width: 300px; height: 100px;">
          <div style="overflow: hidden; width: 50px; height: 50px;">
            <button style="position: fixed; left: 100px; top: 10px; width: 80px; height: 30px;">
              Fixed Escaping Inner Overflow Hidden Inside Unemitted Transform
            </button>
          </div>
        </div>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue* root_node =
      result_value->GetDict().FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_EQ(root_children->size(), 7u);

  // 0: `position: fixed; top: 2000px` -> fixed to viewport and outside viewport
  // -> pruned.
  ExpectNodeInteractionPrunedAsUnreachable((*root_children)[0].GetDict());

  // 1: Child `<button>` inside `position: fixed; transform: translateY(100%)`
  // sheet -> inside `isInFixedPosSubtree` and outside viewport -> pruned.
  const base::ListValue* sheet_children =
      (*root_children)[1].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(sheet_children);
  ASSERT_EQ(sheet_children->size(), 1u);
  ExpectNodeInteractionPrunedAsUnreachable((*sheet_children)[0].GetDict());

  // 2: `position: fixed` button inside a non-generic `transform: translateZ(0)`
  // container at `top: 2000px` (hoisted directly to `root_children[2]`) ->
  // anchored to the transformed container rather than the viewport, so
  // reachable by scrolling the document.
  ExpectNodeInteractionActionable((*root_children)[2].GetDict());

  // 3: `position: fixed; top: 2000px` inside a `200px` scroller -> fixed to
  // viewport (scrolling the scroller cannot move it into view) -> pruned.
  const base::ListValue* scroller_children =
      (*root_children)[3].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(scroller_children);
  ASSERT_EQ(scroller_children->size(), 1u);
  ExpectNodeInteractionPrunedAsUnreachable((*scroller_children)[0].GetDict());

  // 4: `position: fixed` scroller at `(10, 10)` inside an unreachable
  // `left: -9999px` outer scroller escapes the outer scroller, so its
  // scrollable child at `top: 300px` retains actionable `nodeInteractionInfo`.
  const base::ListValue* outer_scroller_children =
      (*root_children)[4].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(outer_scroller_children);
  ASSERT_EQ(outer_scroller_children->size(), 1u);
  const base::ListValue* fixed_scroller_children =
      (*outer_scroller_children)[0].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(fixed_scroller_children);
  ASSERT_EQ(fixed_scroller_children->size(), 1u);
  ExpectNodeInteractionActionable((*fixed_scroller_children)[0].GetDict());

  // 5: `position: fixed; left: 200px` button inside an unemitted
  // `transform: translateZ(0)` ancestor inside a `100x100` `overflow: hidden`
  // container -> clipped by `overflow: hidden` and unreachable -> pruned.
  const base::ListValue* overflow_hidden_children =
      (*root_children)[5].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(overflow_hidden_children);
  ASSERT_EQ(overflow_hidden_children->size(), 1u);
  ExpectNodeInteractionPrunedAsUnreachable(
      (*overflow_hidden_children)[0].GetDict());

  // 6: `position: fixed; left: 100px` button inside a `50x50`
  // `overflow: hidden` container whose parent is an unemitted `300x100`
  // `transform: translateZ(0)` container -> anchored to the outer transformed
  // container rather than clipped by the inner `overflow: hidden` box, so
  // visible and actionable.
  const base::ListValue* inner_overflow_hidden_children =
      (*root_children)[6].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(inner_overflow_hidden_children);
  ASSERT_EQ(inner_overflow_hidden_children->size(), 1u);
  EXPECT_TRUE(
      (*inner_overflow_hidden_children)[0].GetDict().FindDictByDottedPath(
          "contentAttributes.geometry.visibleBoundingBox"));
  ExpectNodeInteractionActionable(
      (*inner_overflow_hidden_children)[0].GetDict());
}

// Tests `isAnchoredOffscreen` inside user-scrollable (`overflow: auto`) and
// unreachable overflow containers, verifying that scrollable children below or
// above the scrollport retain actionable `nodeInteractionInfo` while negatively
// offset children and children of unreachable scrollers are pruned as
// `VISUALLY_UNREACHABLE`.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_AnchoredOffscreen_OverflowContainers) {
  const std::string html = R"(
    <html>
      <head>
        <meta name="viewport" content="width=device-width, initial-scale=1.0">
      </head>
      <body style="margin: 0; padding: 0;">
        <div id="scroller" style="overflow: auto; width: 200px; height: 200px; position: relative;">
          <div style="height: 2000px; position: relative;">
            <button style="position: absolute; left: 10px; top: 200px; width: 100px; height: 40px;">
              Reachable Above Scrollport
            </button>
            <button style="position: absolute; left: 10px; top: 1500px; width: 100px; height: 40px;">
              Reachable Below Scrollport
            </button>
            <button style="position: absolute; left: -9999px; top: 100px; width: 100px; height: 40px;">
              Unreachable Negative In Scroller
            </button>
          </div>
        </div>
        <div style="cursor: pointer; overflow: auto; width: 200px; height: 200px; position: absolute; left: -9999px; top: 0;">
          <div style="height: 2000px; position: relative;">
            <button style="position: absolute; left: 10px; top: 50px; width: 100px; height: 40px;">
              Child Of Unreachable Scroller
            </button>
            <iframe id="unreachable_iframe" src="about:blank" style="border: 0; width: 150px; height: 150px;"></iframe>
          </div>
        </div>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Scroll `#scroller` to 800px so `top: 200px` is above its scrollport and
  // `top: 1500px` is below its scrollport; both remain reachable by scrolling.
  // Also populate the same-origin `<iframe>` inside the unreachable scroller.
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(),
      @"document.getElementById('scroller').scrollTop = 800; "
      @"const iframeDoc = "
      @"document.getElementById('unreachable_iframe').contentDocument; "
      @"iframeDoc.body.innerHTML = '<button style=\"width: 80px; height: "
      @"30px;\">Iframe Child In Unreachable Scroller</button>'; true;",
      feature()));

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());
  ASSERT_TRUE(result_value->is_dict());

  const base::DictValue* root_node =
      result_value->GetDict().FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_EQ(root_children->size(), 2u);

  // First container: reachable `#scroller` (the non-generic spacer `<div>` is
  // flattened, so `#scroller`'s children are the 3 `<button>` elements).
  const base::ListValue* scroller_children =
      (*root_children)[0].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(scroller_children);
  ASSERT_EQ(scroller_children->size(), 3u);

  // 0: `top: 200px` (above scrollTop=800) -> reachable by scrolling up.
  ExpectNodeInteractionActionable((*scroller_children)[0].GetDict());
  // 1: `top: 1500px` (below scrollTop=800..1000) -> reachable by scrolling
  // down.
  ExpectNodeInteractionActionable((*scroller_children)[1].GetDict());
  // 2: `left: -9999px` -> outside scroller's reachable rect, pruned.
  ExpectNodeInteractionPrunedAsUnreachable((*scroller_children)[2].GetDict());

  // Second container: unreachable scroller at `left: -9999px`.
  const base::DictValue& unreachable_scroller = (*root_children)[1].GetDict();
  // The unreachable scroller itself (`cursor: pointer`) must have its
  // positive interaction info pruned.
  ExpectNodeInteractionPrunedAsUnreachable(unreachable_scroller);
  const base::ListValue* unreachable_scroller_children =
      unreachable_scroller.FindList("childrenNodes");
  ASSERT_TRUE(unreachable_scroller_children);
  ASSERT_EQ(unreachable_scroller_children->size(), 2u);
  // 0: Direct child `<button>` inside unreachable scroller must be pruned.
  ExpectNodeInteractionPrunedAsUnreachable(
      (*unreachable_scroller_children)[0].GetDict());
  // 1: Child `<button>` inside same-origin `<iframe>` inside unreachable
  // scroller must also be pruned (`isInsideUnreachableOverflowContainer`
  // propagates across same-origin iframes).
  const base::ListValue* iframe_children =
      (*unreachable_scroller_children)[1].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(iframe_children);
  ASSERT_EQ(iframe_children->size(), 1u);
  const base::ListValue* iframe_root_children =
      (*iframe_children)[0].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(iframe_root_children);
  ASSERT_EQ(iframe_root_children->size(), 1u);
  ExpectNodeInteractionPrunedAsUnreachable(
      (*iframe_root_children)[0].GetDict());
}

// Test fieldset extraction logic.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_FieldsetControl) {
  const std::string html = "<html><body>"
                           "  <fieldset name=\"test_fieldset\">"
                           "    <input type=\"text\" name=\"test_input\" />"
                           "  </fieldset>"
                           "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));
  ASSERT_TRUE(result_value.has_value());
  EXPECT_FALSE(result_value->is_none());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 1u);

  const base::DictValue& fieldset_node = (*root_children)[0].GetDict();
  std::optional<double> fieldset_attribute_type =
      fieldset_node.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(fieldset_attribute_type.has_value());
  EXPECT_EQ(*fieldset_attribute_type,
            static_cast<double>(
                optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL));

  std::optional<double> fieldset_form_control_type =
      fieldset_node.FindDoubleByDottedPath(
          "contentAttributes.formControlData.formControlType");
  ASSERT_TRUE(fieldset_form_control_type.has_value());
  EXPECT_EQ(*fieldset_form_control_type,
            static_cast<double>(
                optimization_guide::proto::FORM_CONTROL_TYPE_FIELDSET));

  const std::string* field_name = fieldset_node.FindStringByDottedPath(
      "contentAttributes.formControlData.fieldName");
  ASSERT_TRUE(field_name);
  EXPECT_EQ(*field_name, "test_fieldset");
}

// Test that <select> subtree pruning ensures <option> tags
// are not extracted as child DOM nodes.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_SelectOneControlSubtreePruning) {
  const std::string html =
      "<html><body>"
      "    <select name=\"country\" required>"
      "        <option value=\"us\">United States</option>"
      "        <option value=\"ca\" selected>Canada</option>"
      "        <option value=\"fr\" disabled>France</option>"
      "    </select>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());
  EXPECT_FALSE(result_value->is_none());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 1u);

  const base::DictValue& select_node = (*root_children)[0].GetDict();

  // Verify subtree pruning: <option> tags must NOT be child DOM nodes.
  const base::ListValue* children = select_node.FindList("childrenNodes");
  ASSERT_TRUE(children);
  EXPECT_TRUE(children->empty());
}

// Test attribute type and form control type extraction for a single select
// element
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_SelectOneControlType) {
  const std::string html =
      "<html><body>"
      "    <select name=\"country\" required>"
      "        <option value=\"us\">United States</option>"
      "        <option value=\"ca\" selected>Canada</option>"
      "        <option value=\"fr\" disabled>France</option>"
      "    </select>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 1u);

  const base::DictValue& select_node = (*root_children)[0].GetDict();

  // Verify attribute and form control types.
  std::optional<double> attribute_type =
      select_node.FindDoubleByDottedPath("contentAttributes.attributeType");
  ASSERT_TRUE(attribute_type.has_value());
  EXPECT_EQ(*attribute_type,
            static_cast<double>(
                optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL));

  std::optional<double> form_control_type = select_node.FindDoubleByDottedPath(
      "contentAttributes.formControlData.formControlType");
  ASSERT_TRUE(form_control_type.has_value());
  EXPECT_EQ(*form_control_type,
            static_cast<double>(
                optimization_guide::proto::FORM_CONTROL_TYPE_SELECT_ONE));
}

// Test field name, active value, and required constraint extraction for a
// single select element.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_SelectOneControlAttributes) {
  const std::string html =
      "<html><body>"
      "    <select name=\"country\" required>"
      "        <option value=\"us\">United States</option>"
      "        <option value=\"ca\" selected>Canada</option>"
      "        <option value=\"fr\" disabled>France</option>"
      "    </select>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 1u);

  const base::DictValue& select_node = (*root_children)[0].GetDict();

  // Verify field name, active value, and required constraint.
  const std::string* field_name = select_node.FindStringByDottedPath(
      "contentAttributes.formControlData.fieldName");
  ASSERT_TRUE(field_name);
  EXPECT_EQ(*field_name, "country");

  const std::string* field_value = select_node.FindStringByDottedPath(
      "contentAttributes.formControlData.fieldValue");
  ASSERT_TRUE(field_value);
  EXPECT_EQ(*field_value, "ca");

  std::optional<bool> is_required = select_node.FindBoolByDottedPath(
      "contentAttributes.formControlData.isRequired");
  ASSERT_TRUE(is_required.has_value());
  EXPECT_TRUE(*is_required);
}

// Test extraction of selectOptions array including selected and disabled
// states.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_SelectOneControlOptions) {
  const std::string html =
      "<html><body>"
      "    <select name=\"country\" required>"
      "        <option value=\"us\">United States</option>"
      "        <option value=\"ca\" selected>Canada</option>"
      "        <option value=\"fr\" disabled>France</option>"
      "    </select>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 1u);

  const base::DictValue& select_node = (*root_children)[0].GetDict();

  // Verify selectOptions array extraction.
  const base::ListValue* select_options = select_node.FindListByDottedPath(
      "contentAttributes.formControlData.selectOptions");
  ASSERT_TRUE(select_options);
  ASSERT_EQ(select_options->size(), 3u);

  // Option 0: unselected
  const base::DictValue& option0 = (*select_options)[0].GetDict();
  const std::string* option0_value = option0.FindString("value");
  ASSERT_TRUE(option0_value);
  EXPECT_EQ(*option0_value, "us");
  const std::string* option0_text = option0.FindString("text");
  ASSERT_TRUE(option0_text);
  EXPECT_EQ(*option0_text, "United States");
  EXPECT_FALSE(option0.FindBool("isSelected").value_or(true));
  EXPECT_FALSE(option0.FindBool("disabled").value_or(true));

  // Option 1: selected
  const base::DictValue& option1 = (*select_options)[1].GetDict();
  const std::string* option1_value = option1.FindString("value");
  ASSERT_TRUE(option1_value);
  EXPECT_EQ(*option1_value, "ca");
  const std::string* option1_text = option1.FindString("text");
  ASSERT_TRUE(option1_text);
  EXPECT_EQ(*option1_text, "Canada");
  EXPECT_TRUE(option1.FindBool("isSelected").value_or(false));
  EXPECT_FALSE(option1.FindBool("disabled").value_or(true));

  // Option 2: disabled
  const base::DictValue& option2 = (*select_options)[2].GetDict();
  const std::string* option2_value = option2.FindString("value");
  ASSERT_TRUE(option2_value);
  EXPECT_EQ(*option2_value, "fr");
  const std::string* option2_text = option2.FindString("text");
  ASSERT_TRUE(option2_text);
  EXPECT_EQ(*option2_text, "France");
  EXPECT_FALSE(option2.FindBool("isSelected").value_or(true));
  EXPECT_TRUE(option2.FindBool("disabled").value_or(false));
}

// Test multiple select extraction verifying FORM_CONTROL_TYPE_SELECT_MULTIPLE
// and multi-selection preservation.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_SelectMultipleControl) {
  const std::string html =
      "<html><body>"
      "    <select name=\"filters\" multiple>"
      "        <option value=\"books\" selected>Books</option>"
      "        <option value=\"movies\">Movies</option>"
      "        <option value=\"music\" selected>Music</option>"
      "    </select>"
      "</body></html>";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 1u);

  const base::DictValue& select_node = (*root_children)[0].GetDict();

  // 1. Verify type mapping for `multiple` attribute.
  std::optional<double> form_control_type = select_node.FindDoubleByDottedPath(
      "contentAttributes.formControlData.formControlType");
  ASSERT_TRUE(form_control_type.has_value());
  EXPECT_EQ(*form_control_type,
            static_cast<double>(
                optimization_guide::proto::FORM_CONTROL_TYPE_SELECT_MULTIPLE));

  // 2. Verify all selected options are preserved in selectOptions.
  const base::ListValue* select_options = select_node.FindListByDottedPath(
      "contentAttributes.formControlData.selectOptions");
  ASSERT_TRUE(select_options);
  ASSERT_EQ(select_options->size(), 3u);

  EXPECT_TRUE(
      (*select_options)[0].GetDict().FindBool("isSelected").value_or(false));
  EXPECT_FALSE(
      (*select_options)[1].GetDict().FindBool("isSelected").value_or(true));
  EXPECT_TRUE(
      (*select_options)[2].GetDict().FindBool("isSelected").value_or(false));
}

// Test <select> containing <optgroup> elements and verifying label fallback
// when option inner text is empty.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_SelectWithOptgroupAndLabelFallback) {
  const std::string html = R"(
    <html>
        <body>
            <select name="beverage">
                <optgroup label="Hot Drinks">
                    <option value="coffee">Coffee</option>
                    <option value="tea"></option>
                </optgroup>
                <optgroup label="Cold Drinks">
                    <option value="soda" label="Fizzy Soda"></option>
                </optgroup>
            </select>
        </body>
    </html>
  )";

  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 1u);

  const base::DictValue& select_node = (*root_children)[0].GetDict();

  // 1. Ensure <optgroup> does not appear in the childrenNodes
  const base::ListValue* children = select_node.FindList("childrenNodes");
  ASSERT_TRUE(children);
  EXPECT_TRUE(children->empty());

  // 2. All 3 options should be flattened and collected in selectOptions.
  const base::ListValue* select_options = select_node.FindListByDottedPath(
      "contentAttributes.formControlData.selectOptions");
  ASSERT_TRUE(select_options);
  ASSERT_EQ(select_options->size(), 3u);

  // Option with inner text
  const base::DictValue& option0 = (*select_options)[0].GetDict();
  const std::string* option0_text = option0.FindString("text");
  ASSERT_TRUE(option0_text);
  EXPECT_EQ(*option0_text, "Coffee");
  const std::string* option0_value = option0.FindString("value");
  ASSERT_TRUE(option0_value);
  EXPECT_EQ(*option0_value, "coffee");

  // Option with no inner text or `label` attribute extracts an empty string for
  // `text`.
  const base::DictValue& option1 = (*select_options)[1].GetDict();
  const std::string* option1_text = option1.FindString("text");
  ASSERT_TRUE(option1_text);
  EXPECT_EQ(*option1_text, "");
  const std::string* option1_value = option1.FindString("value");
  ASSERT_TRUE(option1_value);
  EXPECT_EQ(*option1_value, "tea");

  // Option with empty inner text falls back to the <option>'s label attribute
  // ("Fizzy Soda")
  const base::DictValue& option2 = (*select_options)[2].GetDict();
  const std::string* option2_text = option2.FindString("text");
  ASSERT_TRUE(option2_text);
  EXPECT_EQ(*option2_text, "Fizzy Soda");
  const std::string* option2_value = option2.FindString("value");
  ASSERT_TRUE(option2_value);
  EXPECT_EQ(*option2_value, "soda");
}

// Test <select> where <option> tags omit the value attribute, verifying that
// value defaults to the option inner text per the HTML specification.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_SelectOptionValueFallbackToText) {
  const std::string html = R"(
    <html>
      <body>
        <select name="shipping">
          <option>Standard Shipping</option>
          <option selected>Express Delivery</option>
        </select>
      </body>
    </html>
  )";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 1u);

  const base::DictValue& select_node = (*root_children)[0].GetDict();

  // Selected value should match the second option's text
  const std::string* field_value = select_node.FindStringByDottedPath(
      "contentAttributes.formControlData.fieldValue");
  ASSERT_TRUE(field_value);
  EXPECT_EQ(*field_value, "Express Delivery");

  const base::ListValue* select_options = select_node.FindListByDottedPath(
      "contentAttributes.formControlData.selectOptions");
  ASSERT_TRUE(select_options);
  ASSERT_EQ(select_options->size(), 2u);

  const base::DictValue& option0 = (*select_options)[0].GetDict();
  const std::string* option0_text = option0.FindString("text");
  ASSERT_TRUE(option0_text);
  EXPECT_EQ(*option0_text, "Standard Shipping");
  const std::string* option0_value = option0.FindString("value");
  ASSERT_TRUE(option0_value);
  EXPECT_EQ(*option0_value, "Standard Shipping");
  EXPECT_FALSE(option0.FindBool("isSelected").value_or(true));

  const base::DictValue& option1 = (*select_options)[1].GetDict();
  const std::string* option1_text = option1.FindString("text");
  ASSERT_TRUE(option1_text);
  EXPECT_EQ(*option1_text, "Express Delivery");
  const std::string* option1_value = option1.FindString("value");
  ASSERT_TRUE(option1_value);
  EXPECT_EQ(*option1_value, "Express Delivery");
  EXPECT_TRUE(option1.FindBool("isSelected").value_or(false));
}

// Test single <select> without any explicit selected attribute, verifying that
// the first option is selected by default.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_SelectDefaultSelection) {
  const std::string html = R"(
    <html>
      <body>
        <select name="fruits">
            <option value="apple">Apple</option>
            <option value="banana">Banana</option>
            <option value="orange">Orange</option>
        </select>
      </body>
    </html>
  )";

  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());

  const base::DictValue& dict = result_value->GetDict();
  const base::DictValue* root_node = dict.FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::ListValue* root_children = root_node->FindList("childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_GE(root_children->size(), 1u);

  const base::DictValue& select_node = (*root_children)[0].GetDict();
  const std::string* field_value = select_node.FindStringByDottedPath(
      "contentAttributes.formControlData.fieldValue");
  ASSERT_TRUE(field_value);
  EXPECT_EQ(*field_value, "apple");

  const base::ListValue* select_options = select_node.FindListByDottedPath(
      "contentAttributes.formControlData.selectOptions");
  ASSERT_TRUE(select_options);
  ASSERT_EQ(select_options->size(), 3u);
  EXPECT_TRUE(
      (*select_options)[0].GetDict().FindBool("isSelected").value_or(false));
  EXPECT_FALSE(
      (*select_options)[1].GetDict().FindBool("isSelected").value_or(true));
  EXPECT_FALSE(
      (*select_options)[2].GetDict().FindBool("isSelected").value_or(true));
}

// Tests that button, submit, and reset input elements synthesize a child TEXT
// node matching Blink, while skipping explicit empty values, collapsible
// whitespace, and password-redacted inputs.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_ButtonChildTextNode) {
  NSString* html =
      @"<html>"
       "  <head>"
       "    <meta name=\"viewport\""
       "          content=\"width=device-width, initial-scale=1.0\">"
       "  </head>"
       "  <body style=\"margin: 0; padding: 20px;\">"
       "    <form role=\"search\">"
       "      <button value=\"Ignored\""
       "              style=\"width: 150px; height: 40px; display: block;\">"
       "Convert Now</button>"
       "      <input type=\"button\" value=\"Click Me\""
       "             style=\"width: 150px; height: 40px; display: block;"
       "                    font-weight: bold; color: rgb(255, 0, 0);\">"
       "      <input type=\"submit\" value=\"Submit Form\""
       "             style=\"width: 150px; height: 40px; display: block;"
       "                    text-transform: uppercase;\">"
       "      <input type=\"submit\""
       "             style=\"width: 150px; height: 40px; display: block;\">"
       "      <input type=\"reset\""
       "             style=\"width: 150px; height: 40px; display: block;\">"
       "      <input type=\"button\""
       "             style=\"width: 150px; height: 40px; display: block;\">"
       "      <input type=\"submit\" value=\"\""
       "             style=\"width: 150px; height: 40px; display: block;\">"
       "      <input type=\"button\" value=\"   \""
       "             style=\"width: 150px; height: 40px; display: block;"
       "                    white-space: nowrap;\">"
       "      <input type=\"submit\" value=\"secret\""
       "             style=\"width: 150px; height: 40px; display: block;"
       "                    -webkit-text-security: disc;\">"
       "      <input type=\"checkbox\" value=\"checkbox_value\">"
       "    </form>"
       "  </body>"
       "</html>";
  web::test::LoadHtml(html, test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());
  ASSERT_TRUE(result_value->is_dict());

  const base::ListValue* root_children =
      result_value->GetDict().FindListByDottedPath("rootNode.childrenNodes");
  ASSERT_TRUE(root_children);
  ASSERT_EQ(root_children->size(), 1u);

  const base::DictValue& form_node = (*root_children)[0].GetDict();
  const base::ListValue* form_children = form_node.FindList("childrenNodes");
  ASSERT_TRUE(form_children);
  ASSERT_EQ(form_children->size(), 10u);

  auto expect_single_text_child =
      [](const base::DictValue& control_node,
         std::string_view expected_text) -> const base::DictValue* {
    const base::ListValue* children = control_node.FindList("childrenNodes");
    if (!children || children->size() != 1u) {
      ADD_FAILURE() << "Expected 1 child text node for '" << expected_text
                    << "', got " << (children ? children->size() : 0u);
      return nullptr;
    }
    const base::DictValue& text_node = (*children)[0].GetDict();
    const std::string* text_content = text_node.FindStringByDottedPath(
        "contentAttributes.textInfo.textContent");
    EXPECT_TRUE(text_content);
    if (text_content) {
      EXPECT_EQ(*text_content, expected_text);
    }
    const base::ListValue* roles =
        text_node.FindListByDottedPath("contentAttributes.annotatedRoles");
    EXPECT_TRUE(roles && roles->empty());
    EXPECT_TRUE(
        text_node.FindDictByDottedPath("contentAttributes.textInfo.textStyle"));
    EXPECT_TRUE(text_node.FindDictByDottedPath(
        "contentAttributes.geometry.visibleBoundingBox"));
    return &text_node;
  };

  // Check <button> node and its DOM child text node.
  ASSERT_TRUE(
      expect_single_text_child((*form_children)[0].GetDict(), "Convert Now"));

  // Check styled <input type="button"> node and its synthesized child text
  // node, including computed emphasis and color.
  const base::DictValue* button_input_text_node =
      expect_single_text_child((*form_children)[1].GetDict(), "Click Me");
  ASSERT_TRUE(button_input_text_node);
  EXPECT_EQ(button_input_text_node->FindBoolByDottedPath(
                "contentAttributes.textInfo.textStyle.hasEmphasis"),
            true);
  // Red: (255, 0, 0) -> (255 << 24) | (255 << 16) = 4294901760.
  const std::string* button_input_color =
      button_input_text_node->FindStringByDottedPath(
          "contentAttributes.textInfo.textStyle.color");
  ASSERT_TRUE(button_input_color);
  EXPECT_EQ(*button_input_color, "4294901760");

  // Check <input type="submit"> with explicit value and CSS text-transform.
  ASSERT_TRUE(
      expect_single_text_child((*form_children)[2].GetDict(), "SUBMIT FORM"));

  // Check <input type="submit"> without value uses default "Submit" text.
  ASSERT_TRUE(
      expect_single_text_child((*form_children)[3].GetDict(), "Submit"));

  // Check <input type="reset"> without value uses default "Reset" text.
  ASSERT_TRUE(expect_single_text_child((*form_children)[4].GetDict(), "Reset"));

  // Check empty, whitespace-only, and redacted button inputs, and a non-button
  // input with a value, emit no child text node.
  for (size_t index : {5u, 6u, 7u, 8u, 9u}) {
    const base::ListValue* children =
        (*form_children)[index].GetDict().FindList("childrenNodes");
    ASSERT_TRUE(children) << "index " << index;
    EXPECT_TRUE(children->empty()) << "index " << index;
  }
}

// Tests that a button input one level above `maxDepth` synthesizes a child
// TEXT node while a button input sitting at `maxDepth` does not exceed the
// recursion budget.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_ButtonChildTextNodeRespectsMaxDepth) {
  // Each <section> becomes a CONTAINER node costing APC_NODE_DEPTH_COST (2).
  // After 93 <section> ancestors (depth 186), `Shallow` is at depth 188 so its
  // child TEXT node at depth 190 (`maxDepth`) is emitted. Inside the 94th
  // <section> (depth 188), `Deep` is at depth 190 (`maxDepth`), so its child
  // TEXT node at depth 192 must be skipped.
  constexpr int kSectionAncestorCount = 93;
  std::string html = "<html><body>";
  for (int i = 0; i < kSectionAncestorCount; ++i) {
    html += "<section>";
  }
  html += "<input type=\"submit\" value=\"Shallow\""
          "       style=\"width: 100px; height: 30px; display: block;\">"
          "<section>"
          "  <input type=\"submit\" value=\"Deep\""
          "         style=\"width: 100px; height: 30px; display: block;\">"
          "</section>";
  for (int i = 0; i < kSectionAncestorCount; ++i) {
    html += "</section>";
  }
  html += "</body></html>";

  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result_value = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce", base::Seconds(1));

  ASSERT_TRUE(result_value.has_value());
  const base::DictValue* current = result_value->GetDict().FindDict("rootNode");
  ASSERT_TRUE(current);
  for (int i = 0; i < kSectionAncestorCount; ++i) {
    const base::ListValue* children = current->FindList("childrenNodes");
    ASSERT_TRUE(children) << "depth step " << i;
    ASSERT_EQ(children->size(), 1u) << "depth step " << i;
    current = &(*children)[0].GetDict();
  }

  const base::ListValue* level_93_children = current->FindList("childrenNodes");
  ASSERT_TRUE(level_93_children);
  ASSERT_EQ(level_93_children->size(), 2u);

  const base::DictValue& shallow_input = (*level_93_children)[0].GetDict();
  const base::ListValue* shallow_children =
      shallow_input.FindList("childrenNodes");
  ASSERT_TRUE(shallow_children);
  ASSERT_EQ(shallow_children->size(), 1u);
  const base::DictValue& shallow_text_node = (*shallow_children)[0].GetDict();
  const std::string* shallow_text = shallow_text_node.FindStringByDottedPath(
      "contentAttributes.textInfo.textContent");
  ASSERT_TRUE(shallow_text);
  EXPECT_EQ(*shallow_text, "Shallow");
  EXPECT_FALSE(
      shallow_text_node.FindDictByDottedPath("contentAttributes.geometry"));

  const base::ListValue* level_94_children =
      (*level_93_children)[1].GetDict().FindList("childrenNodes");
  ASSERT_TRUE(level_94_children);
  ASSERT_EQ(level_94_children->size(), 1u);
  const base::DictValue& deep_input = (*level_94_children)[0].GetDict();
  const std::string* field_value = deep_input.FindStringByDottedPath(
      "contentAttributes.formControlData.fieldValue");
  ASSERT_TRUE(field_value);
  EXPECT_EQ(*field_value, "Deep");

  const base::ListValue* deep_children = deep_input.FindList("childrenNodes");
  ASSERT_TRUE(deep_children);
  EXPECT_TRUE(deep_children->empty());
}

namespace {

constexpr int kShortOverflowBodyHeight = 50;
constexpr int kOverflowedChildPaddingTop = 200;
constexpr int kBodyScrollProbeOffset = 10;
constexpr char kBelowTheFoldId[] = "below-the-fold";
constexpr char kBelowTheFoldText[] = "BelowTheFold";

// Returns a standards-mode HTML document whose `body` is a short
// `overflow: auto` box (`kShortOverflowBodyHeight` tall) while `extra_css`
// applies. Unless `extra_css` blocks propagation (e.g. non-visible `html`
// `overflow-x` or containment), `body`'s overflow propagates to the viewport so
// `body`'s own box clips nothing. The
// paragraph uses wrapper `padding-top` rather than `margin-top` because a
// child margin would collapse through a non-scroll-container `body`.
std::string BuildShortOverflowAutoBodyHtml(std::string_view extra_css) {
  return base::StrCat({
      "<!DOCTYPE html><html><head>"
      "<meta name=\"viewport\" content=\"width=device-width, "
      "initial-scale=1.0\">"
      "<style>body { height: ",
      base::NumberToString(kShortOverflowBodyHeight),
      "px; overflow: auto; margin: 0; }",
      extra_css,
      "</style></head><body>"
      "<div style=\"padding-top: ",
      base::NumberToString(kOverflowedChildPaddingTop),
      "px;\">"
      "<p id=\"",
      kBelowTheFoldId,
      "\" style=\"margin: 0;\">",
      kBelowTheFoldText,
      "</p></div></body></html>",
  });
}

// Evaluates a numeric JavaScript expression in `feature`'s world.
double EvaluateNumberInFeatureWorld(
    web::WebState* web_state,
    PageContextExtractorJavaScriptFeature* feature,
    NSString* script) {
  id result = web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state, script, feature);
  return [result isKindOfClass:[NSNumber class]]
             ? [result doubleValue]
             : std::numeric_limits<double>::quiet_NaN();
}

// Scrolls `document.body` by `kBodyScrollProbeOffset`, restores `scrollTop` to
// `0`, and returns the offset `body` reached (`0` when `body`'s overflow
// propagated to the viewport; `kBodyScrollProbeOffset` when `body` is its own
// scroll container).
double ProbeBodyScrollOffset(web::WebState* web_state,
                             PageContextExtractorJavaScriptFeature* feature) {
  return EvaluateNumberInFeatureWorld(
      web_state, feature,
      [NSString stringWithFormat:
                    @"(() => { const body = document.body; body.scrollTop = %d;"
                    @" const offset = body.scrollTop; body.scrollTop = 0; "
                    @"return offset; })()",
                    kBodyScrollProbeOffset]);
}

// Recursively searches `node` for a text node whose `textContent` equals
// `expected_text`.
const base::DictValue* FindTextNodeByContent(const base::DictValue& node,
                                             std::string_view expected_text) {
  const std::string* text_content =
      node.FindStringByDottedPath("contentAttributes.textInfo.textContent");
  if (text_content && *text_content == expected_text) {
    return &node;
  }
  const base::ListValue* children = node.FindList("childrenNodes");
  if (!children) {
    return nullptr;
  }
  for (const base::Value& child : *children) {
    if (!child.is_dict()) {
      continue;
    }
    if (const base::DictValue* match =
            FindTextNodeByContent(child.GetDict(), expected_text)) {
      return match;
    }
  }
  return nullptr;
}

// Returns the deepest ancestor with `expected_type` in `node`'s subtree that
// contains a text node with `expected_text`, or nullptr if none.
const base::DictValue* FindDeepestNodeForText(
    const base::DictValue& node,
    optimization_guide::proto::ContentAttributeType expected_type,
    std::string_view expected_text) {
  const base::ListValue* children = node.FindList("childrenNodes");
  if (children) {
    for (const base::Value& child : *children) {
      if (!child.is_dict()) {
        continue;
      }
      if (const base::DictValue* match = FindDeepestNodeForText(
              child.GetDict(), expected_type, expected_text)) {
        return match;
      }
    }
  }
  std::optional<double> attr_type =
      node.FindDoubleByDottedPath("contentAttributes.attributeType");
  if (attr_type && static_cast<int>(*attr_type) == expected_type &&
      FindTextNodeByContent(node, expected_text)) {
    return &node;
  }
  return nullptr;
}

// Returns the deepest `CONTENT_ATTRIBUTE_CONTAINER` ancestor in `node`'s
// subtree that contains a text node with `expected_text`, or nullptr if none.
const base::DictValue* FindDeepestContainerForText(
    const base::DictValue& node,
    std::string_view expected_text) {
  return FindDeepestNodeForText(
      node, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER,
      expected_text);
}

// Returns true if any node in `node`'s subtree has
// `CONTENT_ATTRIBUTE_CONTAINER`.
bool TreeContainsAnyContainer(const base::DictValue& node) {
  std::optional<double> attr_type =
      node.FindDoubleByDottedPath("contentAttributes.attributeType");
  if (attr_type && static_cast<int>(*attr_type) ==
                       optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER) {
    return true;
  }
  const base::ListValue* children = node.FindList("childrenNodes");
  if (!children) {
    return false;
  }
  for (const base::Value& child : *children) {
    if (child.is_dict() && TreeContainsAnyContainer(child.GetDict())) {
      return true;
    }
  }
  return false;
}

}  // namespace

// Tests that when `body`'s non-visible `overflow` propagates to the viewport,
// content that overflows `body`'s box while remaining inside the viewport keeps
// an unclipped `visibleBoundingBox`. This covers the cases where WebKit still
// propagates although Blink would not: `content-visibility` on `body`, and
// `overflow-y: clip` alone on `html`.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_PropagatedOverflowBodyDoesNotClipDescendants) {
  web_state()->GetView().frame = CGRectMake(0, 0, 400, 800);
  struct PropagationCase {
    const char* rule;
    const char* nonce;
  };
  for (const PropagationCase& test_case : {
           PropagationCase{"", "nonce_default"},
           PropagationCase{"body { content-visibility: auto; }",
                           "nonce_body_content_visibility"},
           PropagationCase{"html { overflow-y: clip; }",
                           "nonce_html_overflow_y_clip"},
       }) {
    SCOPED_TRACE(test_case.rule);
    const std::string html = BuildShortOverflowAutoBodyHtml(test_case.rule);
    web::test::LoadHtml(base::SysUTF8ToNSString(html),
                        test_server_.GetURL(kMainPagePath), web_state());

    // Computed styles still report `overflow-y: auto` on `body` even though
    // WebKit propagated it to the viewport.
    ASSERT_EQ(
        EvaluateNumberInFeatureWorld(
            web_state(), feature(),
            @"getComputedStyle(document.body).overflowY === 'auto' ? 1 : 0"),
        1.0);
    ASSERT_EQ(ProbeBodyScrollOffset(web_state(), feature()), 0.0);
    const double overflowed_top =
        EvaluateNumberInFeatureWorld(web_state(), feature(),
                                     @"document.getElementById('below-the-fold'"
                                     @").getBoundingClientRect().top");
    ASSERT_EQ(overflowed_top, kOverflowedChildPaddingTop);
    ASSERT_LT(overflowed_top,
              EvaluateNumberInFeatureWorld(
                  web_state(), feature(),
                  @"window.visualViewport ? window.visualViewport.height : "
                  @"document.documentElement.clientHeight"));

    std::optional<base::Value> result_value = RunExtraction(
        web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
        /*include_cross_origin_frame_content=*/false,
        /*use_rich_extraction=*/true,
        /*use_rich_extraction_with_actionable=*/true,
        /*extract_paid_content=*/false,
        /*attempt_paid_content_json_fixing=*/false, test_case.nonce,
        base::Seconds(1));

    ASSERT_TRUE(result_value.has_value());
    ASSERT_TRUE(result_value->is_dict());
    const base::DictValue* root_node =
        result_value->GetDict().FindDict("rootNode");
    ASSERT_TRUE(root_node);
    const base::DictValue* overflowed_child =
        FindTextNodeByContent(*root_node, kBelowTheFoldText);
    ASSERT_TRUE(overflowed_child);
    const base::DictValue* visible_box = overflowed_child->FindDictByDottedPath(
        "contentAttributes.geometry.visibleBoundingBox");
    ASSERT_TRUE(visible_box);
    const base::DictValue* outer_box = overflowed_child->FindDictByDottedPath(
        "contentAttributes.geometry.outerBoundingBox");
    ASSERT_TRUE(outer_box);
    EXPECT_EQ(*visible_box, *outer_box);
  }
}

// Tests that when `html` sets non-visible `overflow-x` or `content-visibility`,
// or either `html` or `body` applies CSS containment (`contain` or a size
// `container-type`), `body`'s `overflow` remains on its own box rather than
// propagating to the viewport, so `body` still clips descendants outside its
// box.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_NonPropagatingOverflowBodyClipsDescendants) {
  web_state()->GetView().frame = CGRectMake(0, 0, 400, 800);
  struct NonPropagationCase {
    const char* rule;
    const char* nonce;
  };
  for (const NonPropagationCase& test_case : {
           NonPropagationCase{"html { overflow: hidden; }",
                              "nonce_html_overflow"},
           NonPropagationCase{"html { overflow-x: clip; }",
                              "nonce_html_overflow_x_clip"},
           NonPropagationCase{"html { content-visibility: auto; }",
                              "nonce_html_content_visibility"},
           NonPropagationCase{"html { contain: layout; }", "nonce_html"},
           NonPropagationCase{"body { contain: layout; }", "nonce_body"},
           NonPropagationCase{"body { container-type: inline-size; }",
                              "nonce_body_container_type"},
           NonPropagationCase{"html { container-type: size; }",
                              "nonce_html_container_type"},
       }) {
    SCOPED_TRACE(test_case.rule);
    const std::string html = BuildShortOverflowAutoBodyHtml(test_case.rule);
    web::test::LoadHtml(base::SysUTF8ToNSString(html),
                        test_server_.GetURL(kMainPagePath), web_state());

    ASSERT_EQ(ProbeBodyScrollOffset(web_state(), feature()),
              kBodyScrollProbeOffset);
    const double overflowed_top =
        EvaluateNumberInFeatureWorld(web_state(), feature(),
                                     @"document.getElementById('below-the-fold'"
                                     @").getBoundingClientRect().top");
    ASSERT_GT(overflowed_top, kShortOverflowBodyHeight);
    ASSERT_LT(overflowed_top,
              EvaluateNumberInFeatureWorld(
                  web_state(), feature(),
                  @"window.visualViewport ? window.visualViewport.height : "
                  @"document.documentElement.clientHeight"));

    std::optional<base::Value> result_value = RunExtraction(
        web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
        /*include_cross_origin_frame_content=*/false,
        /*use_rich_extraction=*/true,
        /*use_rich_extraction_with_actionable=*/true,
        /*extract_paid_content=*/false,
        /*attempt_paid_content_json_fixing=*/false, test_case.nonce,
        base::Seconds(1));

    ASSERT_TRUE(result_value.has_value());
    ASSERT_TRUE(result_value->is_dict());
    const base::DictValue* root_node =
        result_value->GetDict().FindDict("rootNode");
    ASSERT_TRUE(root_node);
    const base::DictValue* clipped_child =
        FindTextNodeByContent(*root_node, kBelowTheFoldText);
    ASSERT_TRUE(clipped_child);
    EXPECT_TRUE(clipped_child->FindDictByDottedPath(
        "contentAttributes.geometry.outerBoundingBox"));
    EXPECT_FALSE(clipped_child->FindDictByDottedPath(
        "contentAttributes.geometry.visibleBoundingBox"));
  }
}

// Test fixture with JS error reporting and variations crash keys enabled,
// intercepting uploaded crash report URLs via a queued `TestFuture`.
class PageContextExtractorJavaScriptFeatureCrashKeysTest
    : public PageContextExtractorJavaScriptFeatureTest {
 protected:
  PageContextExtractorJavaScriptFeatureCrashKeysTest()
      : PageContextExtractorJavaScriptFeatureTest(
            {web::features::kLogCrWebJavaScriptErrors},
            {web::features::kAssertOnJavaScriptErrors}) {
    scoped_variations_crash_keys_ = variations::InitCrashKeysForTesting();
  }

  void SetUp() override {
    PageContextExtractorJavaScriptFeatureTest::SetUp();
    test_url_loader_factory_.SetInterceptor(base::BindRepeating(
        [](base::RepeatingCallback<void(GURL)> on_report,
           const network::ResourceRequest& request) {
          if (request.url.is_valid() &&
              base::StartsWith(request.url.spec(),
                               kCrashReportEndpointPrefix)) {
            on_report.Run(request.url);
          }
        },
        crash_report_urls_.GetRepeatingCallback()));
  }

  void TearDown() override {
    test_url_loader_factory_.SetInterceptor(base::DoNothing());
    PageContextExtractorJavaScriptFeatureTest::TearDown();
  }

  // Waits for the next intercepted JS crash report URL and returns it, or an
  // empty `GURL` on timeout.
  GURL WaitForNextCrashReportUrl() {
    EXPECT_TRUE(crash_report_urls_.Wait());
    return crash_report_urls_.IsReady() ? crash_report_urls_.Take() : GURL();
  }

  // Verifies that no crash report has been intercepted so far.
  void ExpectNoCrashReport() { EXPECT_FALSE(crash_report_urls_.IsReady()); }

  // Verifies that no `JS_apc_*` crash keys remain on `window_expr`'s document
  // by triggering an unrelated `CrWebApi` error with `unique_error_message`
  // (distinct per call so 1-hour deduplication does not suppress it).
  void ExpectNoLeakedApcCrashKeys(NSString* window_expr,
                                  const std::string& unique_error_message) {
    SCOPED_TRACE(unique_error_message);
    web::test::ExecuteJavaScriptForFeature(
        web_state(),
        [NSString
            stringWithFormat:
                @"(() => {"
                 "  const win = %@;"
                 "  const crweb = win.__gCrWeb.getRegisteredApi('crweb');"
                 "  crweb.addFunction("
                 "      'throwUnrelatedError',"
                 "      new win.Function('msg', 'throw new Error(msg);'));"
                 "  win.__gCrWeb.callFunctionInGcrWeb("
                 "      'crweb', 'throwUnrelatedError', ['%@']);"
                 "})();",
                window_expr, base::SysUTF8ToNSString(unique_error_message)],
        feature());
    GURL report_url = WaitForNextCrashReportUrl();
    ASSERT_TRUE(report_url.is_valid());
    EXPECT_EQ(GetQueryParam(report_url, kCrashParamApi),
              "crweb.throwUnrelatedError");
    EXPECT_EQ(GetQueryParam(report_url, kCrashParamErrorMessage),
              unique_error_message);
    EXPECT_FALSE(GetQueryParam(report_url, kCrashKeyApcCfg).has_value());
    EXPECT_FALSE(GetQueryParam(report_url, kCrashKeyApcPhase).has_value());
    EXPECT_EQ(report_url.query().find("JS_apc_"), std::string::npos);
  }

  base::test::TestFuture<GURL> crash_report_urls_{
      base::test::TestFutureMode::kQueue};
};

// Tests that uncaught synchronous JS exceptions during rich extraction upload
// `JS_apc_cfg` (gated to rich-mode flags) and the active `JS_apc_phase`.
TEST_F(PageContextExtractorJavaScriptFeatureCrashKeysTest,
       ExtractPageContext_ReportsCrashKeysForRichExtraction) {
  web::test::LoadHtml(@"<html><head><title>Main</title></head>"
                       "<body><button id=\"target\">Pay</button></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        return web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame() !=
                   nullptr &&
               feature()->GetWebFramesManager(web_state())->GetMainWebFrame() !=
                   nullptr;
      }));
  web::WebFrame* main_frame =
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame();
  ASSERT_TRUE(main_frame);

  // Use `new Function` so JSC's top stack frame is not `@http://...` (which
  // `catchAndReportErrors` redacts to a single deduplicated message).
  web::test::ExecuteJavaScriptForFeature(
      web_state(),
      @"const origGetComputedStyle = window.getComputedStyle.bind(window);"
       "const origHasFocus = Document.prototype.hasFocus;"
       "const throwTypeError ="
       "    new Function('msg', 'throw new TypeError(msg);');"
       "window.__throwPhase = 'tree_walk';"
       "window.getComputedStyle = function(el, pseudo) {"
       "  if (window.__throwPhase === 'tree_walk' && el && el.id === 'target') "
       "{"
       "    throwTypeError('fail_tree_walk');"
       "  }"
       "  return origGetComputedStyle(el, pseudo);"
       "};"
       "Document.prototype.hasFocus = function() {"
       "  if (window.__throwPhase === 'frame_data') {"
       "    throwTypeError('fail_frame_data');"
       "  }"
       "  return origHasFocus.call(this);"
       "};"
       "undefined;",
      feature());

  // 1. Rich actionable extraction with all flags enabled throws during
  // `tree_walk`; `xorig` is omitted because it applies only to `inner_text`.
  {
    base::test::TestFuture<std::optional<base::Value>> future;
    feature()->ExtractPageContext(
        main_frame,
        /*include_cross_origin_frame_content=*/true,
        /*use_rich_extraction=*/true,
        /*use_rich_extraction_with_actionable=*/true,
        /*extract_paid_content=*/true,
        /*attempt_paid_content_json_fixing=*/true,
        /*include_sensitive_payments_for_redaction=*/true,
        /*extract_autofill_otp_redactions=*/true,
        /*extract_password_screenshot_redactions=*/true, "nonce-rich-act",
        base::test::ios::kWaitForJSCompletionTimeout, future.GetCallback());
    EXPECT_FALSE(future.Take().has_value());
  }

  GURL tree_walk_url = WaitForNextCrashReportUrl();
  ASSERT_TRUE(tree_walk_url.is_valid());
  EXPECT_EQ(GetQueryParam(tree_walk_url, kCrashParamApi),
            kPageContextExtractorApiName);
  EXPECT_EQ(GetQueryParam(tree_walk_url, kCrashParamErrorMessage),
            "fail_tree_walk");
  EXPECT_EQ(GetQueryParam(tree_walk_url, kCrashKeyApcCfg),
            "rich_act|paid,jfix,pay,otp,pwd");
  EXPECT_EQ(GetQueryParam(tree_walk_url, kCrashKeyApcPhase), "tree_walk");

  // 2. Rich non-actionable extraction throws during `frame_data`; `jfix` is
  // omitted when `extract_paid_content` is false.
  web::test::ExecuteJavaScriptForFeature(
      web_state(), @"window.__throwPhase = 'frame_data'; undefined;",
      feature());
  EXPECT_FALSE(RunExtraction(main_frame,
                             /*include_cross_origin_frame_content=*/false,
                             /*use_rich_extraction=*/true,
                             /*use_rich_extraction_with_actionable=*/false,
                             /*extract_paid_content=*/false,
                             /*attempt_paid_content_json_fixing=*/true,
                             "nonce-rich-frame-data", base::Seconds(1))
                   .has_value());

  GURL frame_data_url = WaitForNextCrashReportUrl();
  ASSERT_TRUE(frame_data_url.is_valid());
  EXPECT_EQ(GetQueryParam(frame_data_url, kCrashParamErrorMessage),
            "fail_frame_data");
  EXPECT_EQ(GetQueryParam(frame_data_url, kCrashKeyApcCfg), "rich|none");
  EXPECT_EQ(GetQueryParam(frame_data_url, kCrashKeyApcPhase), "frame_data");
}

// Tests that uncaught exceptions during non-rich (`inner_text`) extraction
// report `inner_text` mode with `xorig` (omitting rich-only flags) and
// `JS_apc_phase=inner_text`.
TEST_F(PageContextExtractorJavaScriptFeatureCrashKeysTest,
       ExtractPageContext_ReportsCrashKeysForInnerTextMode) {
  web::test::LoadHtml(@"<html><body><p>Inner text body</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());
  web::test::ExecuteJavaScriptForFeature(
      web_state(),
      @"const throwInnerTextError = new Function("
       "    \"throw new TypeError('fail_inner_text');\");"
       "document.body.getElementsByTagName = function() {"
       "  throwInnerTextError();"
       "};"
       "undefined;",
      feature());

  EXPECT_FALSE(
      RunExtraction(
          web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
          /*include_cross_origin_frame_content=*/true,
          /*use_rich_extraction=*/false,
          /*use_rich_extraction_with_actionable=*/true,
          /*extract_paid_content=*/true,
          /*attempt_paid_content_json_fixing=*/true, "nonce-inner-throw",
          base::Seconds(1))
          .has_value());

  GURL report_url = WaitForNextCrashReportUrl();
  ASSERT_TRUE(report_url.is_valid());
  EXPECT_EQ(GetQueryParam(report_url, kCrashParamApi),
            kPageContextExtractorApiName);
  EXPECT_EQ(GetQueryParam(report_url, kCrashParamErrorMessage),
            "fail_inner_text");
  EXPECT_EQ(GetQueryParam(report_url, kCrashKeyApcCfg), "inner_text|xorig");
  EXPECT_EQ(GetQueryParam(report_url, kCrashKeyApcPhase), "inner_text");
}

// Tests that normal extractions, `detach_check` and same-origin child-frame
// early returns, and unreportable non-`Error` throws each leave zero stale
// `JS_apc_*` crash keys on the document, and that child-iframe walks do not
// overwrite the parent's `JS_apc_phase`.
TEST_F(PageContextExtractorJavaScriptFeatureCrashKeysTest,
       ExtractPageContext_DoesNotLeakCrashKeys) {
  // Place `<iframe id="child-iframe">` before `<p id="main-p">` so the child
  // iframe walk runs before `main-p` is visited in the parent's `tree_walk`.
  const std::string main_html = base::StrCat(
      {"<html><head><title>Main</title></head><body><iframe id=\"child-iframe\""
       " src=\"",
       kIframe1Path,
       "\"></iframe><p id=\"main-p\">Main frame text</p></body></html>"});
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        return web_state()
                       ->GetPageWorldWebFramesManager()
                       ->GetAllWebFrames()
                       .size() == 2u &&
               feature()
                       ->GetWebFramesManager(web_state())
                       ->GetAllWebFrames()
                       .size() == 2u;
      }));
  web::WebFrame* main_frame =
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame();
  ASSERT_TRUE(main_frame);
  web::WebFrame* child_frame = nullptr;
  for (web::WebFrame* frame :
       web_state()->GetPageWorldWebFramesManager()->GetAllWebFrames()) {
    if (!frame->IsMainFrame()) {
      child_frame = frame;
      break;
    }
  }
  ASSERT_TRUE(child_frame);

  // 1. Normal rich extraction clears crash keys.
  ASSERT_TRUE(RunExtraction(main_frame,
                            /*include_cross_origin_frame_content=*/false,
                            /*use_rich_extraction=*/true,
                            /*use_rich_extraction_with_actionable=*/true,
                            /*extract_paid_content=*/false,
                            /*attempt_paid_content_json_fixing=*/false,
                            "nonce-rich-ok", base::Seconds(1))
                  .has_value());
  ExpectNoCrashReport();
  ExpectNoLeakedApcCrashKeys(@"window", "unrelated_after_rich_ok");

  // 2. Normal `inner_text` extraction clears crash keys.
  ASSERT_TRUE(RunExtraction(main_frame,
                            /*include_cross_origin_frame_content=*/false,
                            /*use_rich_extraction=*/false,
                            /*use_rich_extraction_with_actionable=*/false,
                            /*extract_paid_content=*/false,
                            /*attempt_paid_content_json_fixing=*/false,
                            "nonce-inner-ok", base::Seconds(1))
                  .has_value());
  ExpectNoCrashReport();
  ExpectNoLeakedApcCrashKeys(@"window", "unrelated_after_inner_ok");

  // 3. `detach_check` early return clears crash keys.
  web::test::ExecuteJavaScriptForFeature(
      web_state(),
      @"window.__gCrWeb.pageContext = {shouldDetach: true}; undefined;",
      feature());
  std::optional<base::Value> detach_result =
      RunExtraction(main_frame,
                    /*include_cross_origin_frame_content=*/false,
                    /*use_rich_extraction=*/true,
                    /*use_rich_extraction_with_actionable=*/false,
                    /*extract_paid_content=*/false,
                    /*attempt_paid_content_json_fixing=*/false, "nonce-detach",
                    base::Seconds(1));
  ASSERT_TRUE(detach_result.has_value());
  ASSERT_TRUE(detach_result->is_dict());
  EXPECT_EQ(detach_result->GetDict().FindBool("shouldDetachPageContext"), true);
  ExpectNoCrashReport();
  ExpectNoLeakedApcCrashKeys(@"window", "unrelated_after_detach");
  web::test::ExecuteJavaScriptForFeature(
      web_state(),
      @"window.__gCrWeb.pageContext.shouldDetach = false; undefined;",
      feature());

  // 4. Same-origin child-frame early return clears crash keys on the child
  // frame's document.
  std::optional<base::Value> child_origin_result =
      RunExtraction(child_frame,
                    /*include_cross_origin_frame_content=*/false,
                    /*use_rich_extraction=*/true,
                    /*use_rich_extraction_with_actionable=*/false,
                    /*extract_paid_content=*/false,
                    /*attempt_paid_content_json_fixing=*/false,
                    "nonce-origin-check", base::Seconds(1));
  ASSERT_TRUE(child_origin_result.has_value());
  EXPECT_TRUE(child_origin_result->is_none());
  ExpectNoCrashReport();
  ExpectNoLeakedApcCrashKeys(
      @"document.getElementById('child-iframe').contentWindow",
      "unrelated_after_child_same_origin");

  // 5. Unreportable non-`Error` throw clears crash keys on `main_frame`.
  web::test::ExecuteJavaScriptForFeature(
      web_state(),
      @"const childWin = document.getElementById('child-iframe').contentWindow;"
       "const origChildGetComputedStyle ="
       "    childWin.getComputedStyle.bind(childWin);"
       "const origMainGetComputedStyle ="
       "    window.getComputedStyle.bind(window);"
       "const throwMainTypeError ="
       "    new Function('msg', 'throw new TypeError(msg);');"
       "window.__childWalkCalls = 0;"
       "window.__throwMode = 'non_error';"
       "childWin.getComputedStyle = function(el, pseudo) {"
       "  window.__childWalkCalls++;"
       "  return origChildGetComputedStyle(el, pseudo);"
       "};"
       "window.getComputedStyle = function(el, pseudo) {"
       "  if (el && el.id === 'main-p') {"
       "    if (window.__throwMode === 'non_error') {"
       "      throw 'raw_string_exception';"
       "    }"
       "    if (window.__throwMode === 'real_error') {"
       "      throwMainTypeError('confirm_parent_tree_walk_phase');"
       "    }"
       "  }"
       "  return origMainGetComputedStyle(el, pseudo);"
       "};"
       "undefined;",
      feature());

  EXPECT_FALSE(RunExtraction(main_frame,
                             /*include_cross_origin_frame_content=*/false,
                             /*use_rich_extraction=*/true,
                             /*use_rich_extraction_with_actionable=*/false,
                             /*extract_paid_content=*/false,
                             /*attempt_paid_content_json_fixing=*/false,
                             "nonce-non-error", base::Seconds(1))
                   .has_value());
  ExpectNoCrashReport();
  ExpectNoLeakedApcCrashKeys(@"window", "unrelated_after_non_error");

  // 6. After the preceding child iframe completes all phases cleanly, a parent
  // throw on `<p id="main-p">` still reports `JS_apc_phase=tree_walk`.
  web::test::ExecuteJavaScriptForFeature(web_state(),
                                         @"window.__childWalkCalls = 0;"
                                          "window.__throwMode = 'real_error';",
                                         feature());
  EXPECT_FALSE(RunExtraction(main_frame,
                             /*include_cross_origin_frame_content=*/false,
                             /*use_rich_extraction=*/true,
                             /*use_rich_extraction_with_actionable=*/false,
                             /*extract_paid_content=*/false,
                             /*attempt_paid_content_json_fixing=*/false,
                             "nonce-parent-phase", base::Seconds(1))
                   .has_value());

  GURL parent_phase_url = WaitForNextCrashReportUrl();
  ASSERT_TRUE(parent_phase_url.is_valid());
  NSNumber* child_walk_calls =
      web::test::ExecuteJavaScriptForFeatureAndReturnResult(
          web_state(), @"window.__childWalkCalls;", feature());
  EXPECT_GT(child_walk_calls.intValue, 0);
  EXPECT_EQ(GetQueryParam(parent_phase_url, kCrashKeyApcCfg), "rich|none");
  EXPECT_EQ(GetQueryParam(parent_phase_url, kCrashKeyApcPhase), "tree_walk");
}

// Tests that actionable mode preserves generic containers with explicit
// semantic ARIA roles or non-empty explicit ARIA labels (including
// `aria-labeledby` and IDL-reflected `ariaLabelledByElements`), skips
// presentational/generic wrappers, and leaves default mode unchanged.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_ActionableModeEmitsElementsWithInterestingAria) {
  web_state()->GetView().frame = CGRectMake(0, 0, 400, 800);
  const std::string html = R"HTML(
    <!DOCTYPE html>
    <html>
      <body>
        <span id="ext-label" hidden>Specifications</span>
        <span id="ext-label-2" hidden>Details</span>
        <span id="blank-label" hidden>   </span>
        <div style="height: 5000px"></div>
        <div id="heading" role="heading" aria-level="3">HeadingText</div>
        <div id="list" role="list">
          <p>ListParentText</p>
          <div id="listitem" role="listitem">ListItemText</div>
        </div>
        <div id="rowgroup" role="rowgroup"><p>RowGroupText</p></div>
        <div id="tablist" role="tablist"><p>TabListText</p></div>
        <div id="listbox" role="listbox"><p>ListBoxText</p></div>
        <div id="inert-listbox" role="listbox" inert>
          <p>InertListBoxText</p>
        </div>
        <div id="toolbar" role="toolbar"><p>ToolbarText</p></div>
        <div id="group" role="group"><p>GroupText</p></div>
        <div id="aria-img" role="img"><p>AriaImgText</p></div>
        <div id="aria-label-div" aria-label="Filters">
          <p>PriceRangeText</p>
        </div>
        <div id="aria-labelledby-div" aria-labelledby="ext-label">
          <p>LabelledByText</p>
        </div>
        <div id="aria-labeledby-div" aria-labeledby="ext-label">
          <p>LabeledByText</p>
        </div>
        <div id="idl-labelledby-div"><p>IdlLabelledByText</p></div>
        <div id="whitespace-label-with-labelledby" aria-label="   "
             aria-labelledby="blank-label ext-label ext-label-2">
          <p>FallthroughText</p>
        </div>
        <div id="labeled-presentation" role="presentation"
             aria-label="Labeled Wrapper"><p>LabeledPresentationText</p></div>
        <div id="generic-focusable" role="generic" tabindex="0">
          <p>GenericFocusableText</p>
        </div>
        <div id="plain-div"><p>PlainDivText</p></div>
        <div id="role-none" role="none"><p>RoleNoneText</p></div>
        <div id="role-presentation" role="presentation">
          <p>RolePresentationText</p>
        </div>
        <div id="role-generic" role="generic"><p>RoleGenericText</p></div>
        <div id="role-invalid" role="not-a-role"><p>RoleInvalidText</p></div>
        <div id="whitespace-label" aria-label="   ">
          <p>WhitespaceLabelText</p>
        </div>
        <div id="empty-labelledby" aria-labelledby="blank-label">
          <p>EmptyLabelledByText</p>
        </div>
        <div id="missing-labelledby" aria-labelledby="does-not-exist">
          <p>MissingLabelledByText</p>
        </div>
        <div id="unresolved-labelledby-precedence"
             aria-labelledby="does-not-exist" aria-labeledby="ext-label">
          <p>UnresolvedLabelledByPrecedenceText</p>
        </div>
        <div id="idl-empty-overrides-labeledby" aria-labeledby="ext-label">
          <p>IdlEmptyOverridesLabeledByText</p>
        </div>
        <div id="title-only" title="Tooltip"><p>TitleOnlyText</p></div>
        <iframe style="width: 200px; height: 100px;" srcdoc="
          <html><body>
            <span id='iframe-label' hidden>IframeLabel</span>
            <div aria-labelledby='iframe-label'>
              <p>IframeLabelledByText</p>
            </div>
          </body></html>
        "></iframe>
      </body>
    </html>
  )HTML";
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());
  web::test::ExecuteJavaScript(
      @"const extLabel = document.getElementById('ext-label');"
      @"document.getElementById('idl-labelledby-div').ariaLabelledByElements ="
      @"    [extLabel];"
      @"document.getElementById('idl-empty-overrides-labeledby')"
      @"    .ariaLabelledByElements = [];",
      web_state());

  constexpr base::TimeDelta kExtractionTimeout = base::Seconds(4);

  // 1. Actionable mode preserves off-viewport elements with semantic ARIA
  // roles or explicit ARIA labels and skips presentational/generic wrappers.
  std::optional<base::Value> actionable_result = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce_actionable",
      kExtractionTimeout);
  ASSERT_TRUE(actionable_result.has_value());
  ASSERT_TRUE(actionable_result->is_dict());
  const base::DictValue* actionable_root =
      actionable_result->GetDict().FindDict("rootNode");
  ASSERT_TRUE(actionable_root);

  using optimization_guide::proto::AXRole;
  struct RoleCase {
    const char* marker_text;
    AXRole expected_role;
  };
  const RoleCase kRoleCases[] = {
      {"HeadingText", optimization_guide::proto::AX_ROLE_HEADING},
      {"ListParentText", optimization_guide::proto::AX_ROLE_LIST},
      {"ListItemText", optimization_guide::proto::AX_ROLE_LISTITEM},
      {"RowGroupText", optimization_guide::proto::AX_ROLE_ROWGROUP},
      {"TabListText", optimization_guide::proto::AX_ROLE_TABLIST},
      {"ListBoxText", optimization_guide::proto::AX_ROLE_LISTBOX},
      {"InertListBoxText", optimization_guide::proto::AX_ROLE_LISTBOX},
      {"ToolbarText", optimization_guide::proto::AX_ROLE_TOOLBAR},
      {"GroupText", optimization_guide::proto::AX_ROLE_GROUP},
      {"AriaImgText", optimization_guide::proto::AX_ROLE_IMAGE},
      {"GenericFocusableText",
       optimization_guide::proto::AX_ROLE_GENERICCONTAINER},
  };
  for (const auto& test_case : kRoleCases) {
    SCOPED_TRACE(test_case.marker_text);
    const base::DictValue* container =
        FindDeepestContainerForText(*actionable_root, test_case.marker_text);
    ASSERT_TRUE(container);
    std::optional<double> aria_role =
        container->FindDoubleByDottedPath("contentAttributes.ariaRole");
    ASSERT_TRUE(aria_role.has_value());
    EXPECT_EQ(static_cast<int>(*aria_role),
              static_cast<int>(test_case.expected_role));
    EXPECT_TRUE(container->FindDictByDottedPath(
        "contentAttributes.geometry.outerBoundingBox"));
    EXPECT_FALSE(container->FindDictByDottedPath(
        "contentAttributes.geometry.visibleBoundingBox"));
  }

  struct LabelCase {
    const char* marker_text;
    const char* expected_label;
    std::optional<AXRole> expected_role;
  };
  const LabelCase kLabelCases[] = {
      {"PriceRangeText", "Filters", std::nullopt},
      {"LabelledByText", "Specifications", std::nullopt},
      {"LabeledByText", "Specifications", std::nullopt},
      {"IdlLabelledByText", "Specifications", std::nullopt},
      {"FallthroughText", "Specifications Details", std::nullopt},
      {"LabeledPresentationText", "Labeled Wrapper",
       optimization_guide::proto::AX_ROLE_NONE},
  };
  for (const auto& test_case : kLabelCases) {
    SCOPED_TRACE(test_case.marker_text);
    const base::DictValue* container =
        FindDeepestContainerForText(*actionable_root, test_case.marker_text);
    ASSERT_TRUE(container);
    std::optional<std::string_view> label =
        container->FindStrByDottedPath("contentAttributes.label");
    ASSERT_TRUE(label.has_value());
    EXPECT_EQ(*label, test_case.expected_label);
    if (test_case.expected_role.has_value()) {
      std::optional<double> aria_role =
          container->FindDoubleByDottedPath("contentAttributes.ariaRole");
      ASSERT_TRUE(aria_role.has_value());
      EXPECT_EQ(static_cast<int>(*aria_role),
                static_cast<int>(*test_case.expected_role));
    }
    EXPECT_TRUE(container->FindDictByDottedPath(
        "contentAttributes.geometry.outerBoundingBox"));
    EXPECT_FALSE(container->FindDictByDottedPath(
        "contentAttributes.geometry.visibleBoundingBox"));
  }

  for (const char* skipped_marker :
       {"PlainDivText", "RoleNoneText", "RolePresentationText",
        "RoleGenericText", "RoleInvalidText", "WhitespaceLabelText",
        "EmptyLabelledByText", "MissingLabelledByText",
        "UnresolvedLabelledByPrecedenceText", "IdlEmptyOverridesLabeledByText",
        "TitleOnlyText"}) {
    SCOPED_TRACE(skipped_marker);
    EXPECT_TRUE(FindTextNodeByContent(*actionable_root, skipped_marker));
    EXPECT_EQ(FindDeepestContainerForText(*actionable_root, skipped_marker),
              nullptr);
  }

  // Verify cross-realm `aria-labelledby` resolution inside a same-origin
  // iframe (where subframe elements come from a different JS realm).
  const base::DictValue* iframe_container =
      FindDeepestContainerForText(*actionable_root, "IframeLabelledByText");
  ASSERT_TRUE(iframe_container);
  EXPECT_EQ(iframe_container->FindStrByDottedPath("contentAttributes.label"),
            "IframeLabel");

  // 2. Default (non-actionable) mode should not emit extra CONTAINER nodes for
  // any of these ARIA-only wrappers.
  std::optional<base::Value> default_result = RunExtraction(
      web_state()->GetPageWorldWebFramesManager()->GetMainWebFrame(),
      /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce_default",
      kExtractionTimeout);
  ASSERT_TRUE(default_result.has_value());
  ASSERT_TRUE(default_result->is_dict());
  const base::DictValue* default_root =
      default_result->GetDict().FindDict("rootNode");
  ASSERT_TRUE(default_root);
  EXPECT_TRUE(FindTextNodeByContent(*default_root, "HeadingText"));
  EXPECT_TRUE(FindTextNodeByContent(*default_root, "PriceRangeText"));
  EXPECT_FALSE(TreeContainsAnyContainer(*default_root));
}

// Tests that `CheckShouldDetach` returns false by default on a normal page.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       CheckShouldDetach_FalseByDefault) {
  web::test::LoadHtml(@"<html><body><p>Hello</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->should_detach);
}

// Tests that `CheckShouldDetach` returns true when the main frame signals
// detachment.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       CheckShouldDetach_MainFrameDetaches) {
  web::test::LoadHtml(@"<html><body><p>Hello</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  NSString* const kForceDetachScript =
      @"if (!window.__gCrWeb) { window.__gCrWeb = {}; }"
      @"window.__gCrWeb.pageContext = {shouldDetach: true};"
      @"true;";
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), kForceDetachScript, feature()));

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->should_detach);
}

// Tests that `CheckShouldDetach` returns true when a same-origin `about:blank`
// child iframe signals detachment.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       CheckShouldDetach_SameOriginAboutBlankIframe) {
  web::test::LoadHtml(@"<html><body><p>Main</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  NSString* const kAboutBlankIframeDetachScript =
      @"const iframe = document.createElement('iframe');"
      @"iframe.src = 'about:blank';"
      @"document.body.appendChild(iframe);"
      @"iframe.contentWindow.__gCrWeb = {pageContext: {shouldDetach: true}};"
      @"true;";
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), kAboutBlankIframeDetachScript, feature()));

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->should_detach);
}

// Tests that `CheckShouldDetach` traverses nested same-origin `about:blank`
// grandchildren and detects their detach signals.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       CheckShouldDetach_NestedSameOriginAboutBlankGrandchild) {
  web::test::LoadHtml(@"<html><body><p>Main</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  NSString* const kNestedAboutBlankScript =
      @"const outer = document.createElement('iframe');"
      @"outer.src = 'about:blank';"
      @"document.body.appendChild(outer);"
      @"const inner = outer.contentDocument.createElement('iframe');"
      @"inner.src = 'about:blank';"
      @"outer.contentDocument.body.appendChild(inner);"
      @"inner.contentWindow.__gCrWeb = {pageContext: {shouldDetach: true}};"
      @"true;";
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), kNestedAboutBlankScript, feature()));

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->should_detach);
}

// Tests that `CheckShouldDetach` pierces open shadow roots and traverses hidden
// `about:blank` iframes inside them.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       CheckShouldDetach_HiddenIframeInOpenShadowDom) {
  web::test::LoadHtml(@"<html><body><p>Main</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), kShadowDomIframeDetachScript, feature()));

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->should_detach);
}

// Tests that `CheckShouldDetach` returns false when same-origin subframes (in
// light DOM and open Shadow DOM) do not signal detachment.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       CheckShouldDetach_NonDetachingSubframesReturnFalse) {
  web::test::LoadHtml(@"<html><body><p>Main</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  NSString* const kNonDetachingSubframesScript =
      @"const lightIframe = document.createElement('iframe');"
      @"lightIframe.src = 'about:blank';"
      @"document.body.appendChild(lightIframe);"
      @"lightIframe.contentWindow.__gCrWeb = {pageContext: {shouldDetach: "
      @"false}};"
      @"const host = document.createElement('div');"
      @"document.body.appendChild(host);"
      @"const shadow = host.attachShadow({mode: 'open'});"
      @"const shadowIframe = document.createElement('iframe');"
      @"shadowIframe.src = 'about:blank';"
      @"shadow.appendChild(shadowIframe);"
      @"true;";
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), kNonDetachingSubframesScript, feature()));

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->should_detach);
}

// Tests that `CheckShouldDetach` continues inspecting subsequent same-origin
// subframes when preceded by cross-origin or sandboxed iframes.
TEST_F(
    PageContextExtractorJavaScriptFeatureTest,
    CheckShouldDetach_CrossOriginAndSandboxedIframesDoNotBlockSameOriginDetach) {
  const std::string main_html = base::StrCat(
      {"<html><body><p>Main</p><iframe src=\"",
       xorigin_test_server_.GetURL(kIframe2Path).spec(),
       "\"></iframe><iframe sandbox srcdoc=\"<p>Sandboxed</p>\"></iframe>"
       "</body></html>"});
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  NSString* const kAppendDetachingSameOriginScript =
      @"const sameOrigin = document.createElement('iframe');"
      @"sameOrigin.src = 'about:blank';"
      @"document.body.appendChild(sameOrigin);"
      @"sameOrigin.contentWindow.__gCrWeb = {pageContext: {shouldDetach: "
      @"true}};"
      @"true;";
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), kAppendDetachingSameOriginScript, feature()));

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->should_detach);
}

// Tests that `CheckShouldDetach` inspects same-origin `<frame>` elements.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       CheckShouldDetach_SameOriginFrameElementDetaches) {
  web::test::LoadHtml(@"<!DOCTYPE html><html><frameset>"
                      @"<frame id=\"target\" src=\"about:blank\">"
                      @"</frameset></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  ASSERT_TRUE(SetTargetSubframeShouldDetach());

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->should_detach);
}

// Tests that `CheckShouldDetach` inspects same-origin `<object>` elements.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       CheckShouldDetach_SameOriginObjectElementDetaches) {
  const std::string main_html = base::StrCat(
      {"<html><body><object id=\"target\" type=\"text/html\" data=\"",
       test_server_.GetURL(kIframe1Path).spec(), "\"></object></body></html>"});
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  ASSERT_TRUE(SetTargetSubframeShouldDetach());

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->should_detach);
}

// Tests that `CheckShouldDetach` invokes its callback with `std::nullopt` when
// JS evaluation times out.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       CheckShouldDetach_TimeoutReturnsNullopt) {
  web::test::LoadHtml(@"<html><body><p>Hello</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  NSString* const kTimeoutScript =
      @"window.__gCrWeb = {pageContext: {shouldTimeout: true}};"
      @"true;";
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), kTimeoutScript, feature()));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        return feature()->GetWebFramesManager(web_state())->GetMainWebFrame() !=
               nullptr;
      }));
  web::WebFrame* main_frame =
      feature()->GetWebFramesManager(web_state())->GetMainWebFrame();
  base::test::TestFuture<
      std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>>
      future;
  feature()->CheckShouldDetach(main_frame, base::Milliseconds(10),
                               future.GetCallback());
  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = future.Take();
  EXPECT_FALSE(result.has_value());
}

// Tests that `CheckShouldDetach` handles a null `WebFrame*` by invoking the
// callback with `std::nullopt`.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       CheckShouldDetach_NullFrameReturnsNullopt) {
  base::test::TestFuture<
      std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>>
      future;
  feature()->CheckShouldDetach(/*frame=*/nullptr, base::Milliseconds(100),
                               future.GetCallback());
  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      result = future.Take();
  EXPECT_FALSE(result.has_value());
}

// Tests that `ExtractPageContext` detaches in both light and rich extraction
// modes when a hidden `about:blank` iframe in open Shadow DOM signals detach.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_DetachesOnAboutBlankIframeInRichAndLightModes) {
  web::test::LoadHtml(@"<html><body><p>Main</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), kShadowDomIframeDetachScript, feature()));

  for (bool use_rich_extraction : {false, true}) {
    SCOPED_TRACE(use_rich_extraction);
    std::optional<base::Value> result_value = RunExtraction(
        /*frame=*/nullptr,
        /*include_cross_origin_frame_content=*/false, use_rich_extraction,
        /*use_rich_extraction_with_actionable=*/false,
        /*extract_paid_content=*/false,
        /*attempt_paid_content_json_fixing=*/false,
        use_rich_extraction ? "nonce-rich" : "nonce-light",
        base::Milliseconds(100));
    ASSERT_TRUE(result_value.has_value());
    ASSERT_TRUE(result_value->is_dict());
    EXPECT_EQ(result_value->GetDict().FindBool("shouldDetachPageContext"),
              true);
  }
}

// Tests that `CheckShouldDetach` and `ExtractPageContext` collect requested
// meta tags case-insensitively and clobber-safely across light DOM and open
// Shadow DOM `about:blank` subframes while ignoring unrequested tags.
TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       CollectsRequestedEligibilityMetaTagsAcrossDomAndSubframes) {
  ios::provider::test::SetPageContextEligibilityMetaTagNamesForTesting(
      {"test-acct"});

  web::test::LoadHtml(
      @"<html><head>"
      @"<meta name=\"TEST-ACCT\" content=\"alice@gmail.com\">"
      @"<meta name=\"TEST-ACCT\" content=\"alice@gmail.com\">"
      @"<meta name=\"viewport\" content=\"width=device-width\">"
      @"</head><body>"
      @"<form name=\"querySelectorAll\"><input name=\"getAttribute\"></form>"
      @"<p>Main</p></body></html>",
      test_server_.GetURL(kMainPagePath), web_state());

  NSString* const kInjectShadowSubframeMetaScript =
      @"const host = document.createElement('div');"
      @"document.body.appendChild(host);"
      @"const shadow = host.attachShadow({mode: 'open'});"
      @"const iframe = document.createElement('iframe');"
      @"iframe.src = 'about:blank';"
      @"shadow.appendChild(iframe);"
      @"const meta = iframe.contentDocument.createElement('meta');"
      @"meta.setAttribute('name', 'test-acct');"
      @"meta.setAttribute('content', 'alice@enterprise.example');"
      @"iframe.contentDocument.head.appendChild(meta);"
      @"true;";
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), kInjectShadowSubframeMetaScript, feature()));

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      detach_result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(detach_result.has_value());
  EXPECT_FALSE(detach_result->should_detach);
  ASSERT_EQ(detach_result->meta_tags.size(), 2u);
  EXPECT_EQ(detach_result->meta_tags[0].name, "test-acct");
  EXPECT_EQ(detach_result->meta_tags[0].content, "alice@gmail.com");
  EXPECT_EQ(detach_result->meta_tags[1].name, "test-acct");
  EXPECT_EQ(detach_result->meta_tags[1].content, "alice@enterprise.example");

  for (bool use_rich_extraction : {false, true}) {
    SCOPED_TRACE(use_rich_extraction);
    std::optional<base::Value> result_value = RunExtraction(
        /*frame=*/nullptr,
        /*include_cross_origin_frame_content=*/false, use_rich_extraction,
        /*use_rich_extraction_with_actionable=*/false,
        /*extract_paid_content=*/false,
        /*attempt_paid_content_json_fixing=*/false,
        use_rich_extraction ? "nonce-rich" : "nonce-light",
        base::Milliseconds(100));
    ASSERT_TRUE(result_value.has_value());
    ASSERT_TRUE(result_value->is_dict());
    std::vector<ios::provider::PageContextMetaTag> extracted_tags =
        PageContextExtractorJavaScriptFeature::ParseEligibilityMetaTags(
            result_value->GetDict());
    ASSERT_EQ(extracted_tags.size(), 2u);
    EXPECT_EQ(extracted_tags[0].name, "test-acct");
    EXPECT_EQ(extracted_tags[0].content, "alice@gmail.com");
    EXPECT_EQ(extracted_tags[1].name, "test-acct");
    EXPECT_EQ(extracted_tags[1].content, "alice@enterprise.example");
  }
}

// Tests that `ExtractPageContext` on a non-top-most same-origin iframe
// traverses nested `about:blank` subframes and returns
// `eligibilityMetaTagsOnly` with its meta tags.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_NonTopMostSameOriginFrameReturnsMetaTagsOnly) {
  ios::provider::test::SetPageContextEligibilityMetaTagNamesForTesting(
      {"test-acct"});

  const std::string main_html = base::StrCat(
      {"<html><head><title>Main</title></head><body>"
       "<iframe id=\"child\" src=\"",
       test_server_.GetURL(kIframe1Path).spec(), "\"></iframe></body></html>"});
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  web::WebFrame* child_frame = WaitForChildWebFrame();
  ASSERT_TRUE(child_frame);

  base::test::TestFuture<const base::Value*> inject_future;
  ASSERT_TRUE(child_frame->ExecuteJavaScript(
      u"(() => {"
      u"  const m = document.createElement('meta');"
      u"  m.name = 'test-acct';"
      u"  m.content = 'child@enterprise.example';"
      u"  document.head.appendChild(m);"
      u"  const nested = document.createElement('iframe');"
      u"  nested.src = 'about:blank';"
      u"  document.body.appendChild(nested);"
      u"  const nestedMeta = nested.contentDocument.createElement('meta');"
      u"  nestedMeta.setAttribute('name', 'test-acct');"
      u"  nestedMeta.setAttribute('content', 'grandchild@enterprise.example');"
      u"  nested.contentDocument.head.appendChild(nestedMeta);"
      u"  return true;"
      u"})();",
      inject_future.GetCallback()));
  ASSERT_TRUE(inject_future.Wait());

  std::optional<base::Value> result_value =
      RunExtraction(child_frame,
                    /*include_cross_origin_frame_content=*/false,
                    /*use_rich_extraction=*/true,
                    /*use_rich_extraction_with_actionable=*/false,
                    /*extract_paid_content=*/false,
                    /*attempt_paid_content_json_fixing=*/false, "nonce",
                    base::Milliseconds(100));
  ASSERT_TRUE(result_value.has_value());
  ASSERT_TRUE(result_value->is_dict());
  EXPECT_EQ(result_value->GetDict().FindBool("eligibilityMetaTagsOnly"), true);
  std::vector<ios::provider::PageContextMetaTag> tags =
      PageContextExtractorJavaScriptFeature::ParseEligibilityMetaTags(
          result_value->GetDict());
  ASSERT_EQ(tags.size(), 2u);
  EXPECT_EQ(tags[0].name, "test-acct");
  EXPECT_EQ(tags[0].content, "child@enterprise.example");
  EXPECT_EQ(tags[1].name, "test-acct");
  EXPECT_EQ(tags[1].content, "grandchild@enterprise.example");
}

// Tests that exceeding `MAX_ELIGIBILITY_META_TAGS` (64) distinct requested
// meta tags fails closed with `shouldDetachPageContext: true` in both
// `CheckShouldDetach` and `ExtractPageContext`.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       DetachesWhenEligibilityMetaTagsExceedLimit) {
  ios::provider::test::SetPageContextEligibilityMetaTagNamesForTesting(
      {"test-acct"});

  web::test::LoadHtml(@"<html><head><title>Overflow</title></head>"
                      @"<body><p>Content</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  NSString* const kInjectManyTagsScript =
      @"for (let i = 0; i < 65; ++i) {"
      @"  const meta = document.createElement('meta');"
      @"  meta.setAttribute('name', 'test-acct');"
      @"  meta.setAttribute('content', 'user' + i + '@example.com');"
      @"  document.head.appendChild(meta);"
      @"}"
      @"true;";
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), kInjectManyTagsScript, feature()));

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      detach_result = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(detach_result.has_value());
  EXPECT_TRUE(detach_result->should_detach);

  for (bool use_rich_extraction : {false, true}) {
    SCOPED_TRACE(use_rich_extraction);
    std::optional<base::Value> result_value = RunExtraction(
        /*frame=*/nullptr,
        /*include_cross_origin_frame_content=*/false, use_rich_extraction,
        /*use_rich_extraction_with_actionable=*/false,
        /*extract_paid_content=*/false,
        /*attempt_paid_content_json_fixing=*/false,
        use_rich_extraction ? "nonce-rich" : "nonce-light",
        base::Milliseconds(100));
    ASSERT_TRUE(result_value.has_value());
    ASSERT_TRUE(result_value->is_dict());
    EXPECT_EQ(result_value->GetDict().FindBool("shouldDetachPageContext"),
              true);
  }
}

// Tests that `GetPageContextEligibilityMetaTagNames()` receives the frame's
// HTTP(S) URL (or inherited security origin URL for `about:srcdoc`) and skips
// meta tag collection when the provider returns an empty list for that URL.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       UsesFrameEligibilityUrlToScopeMetaTagExtraction) {
  std::vector<GURL> queried_urls;
  base::ScopedClosureRunner reset_provider(base::BindOnce(
      &ios::provider::test::ResetPageContextWrapperApiForTesting));
  const GURL iframe1_url = test_server_.GetURL(kIframe1Path);
  const GURL main_url = test_server_.GetURL(kMainPagePath);
  ios::provider::test::SetPageContextEligibilityMetaTagNamesCallbackForTesting(
      base::BindRepeating(
          [](std::vector<GURL>* urls, const GURL& target_url, const GURL& url) {
            urls->push_back(url);
            if (url == target_url) {
              return std::vector<std::string>{"test-acct"};
            }
            return std::vector<std::string>{};
          },
          &queried_urls, iframe1_url));

  // Unrelated URL returns no requested tags, so `<meta name="test-acct">` is
  // ignored in both `CheckShouldDetach` and `ExtractPageContext`.
  web::test::LoadHtml(
      @"<html><head><meta name=\"test-acct\" content=\"ignored@example.com\">"
      @"</head><body><p>Main</p></body></html>",
      main_url, web_state());

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      main_detach = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(main_detach.has_value());
  EXPECT_TRUE(main_detach->meta_tags.empty());

  std::optional<base::Value> main_extract =
      RunExtraction(/*frame=*/nullptr,
                    /*include_cross_origin_frame_content=*/false,
                    /*use_rich_extraction=*/true,
                    /*use_rich_extraction_with_actionable=*/false,
                    /*extract_paid_content=*/false,
                    /*attempt_paid_content_json_fixing=*/false, "nonce-main",
                    base::Milliseconds(100));
  ASSERT_TRUE(main_extract.has_value());
  ASSERT_TRUE(main_extract->is_dict());
  EXPECT_TRUE(PageContextExtractorJavaScriptFeature::ParseEligibilityMetaTags(
                  main_extract->GetDict())
                  .empty());
  EXPECT_EQ(queried_urls, (std::vector<GURL>{main_url, main_url}));

  // Matching URL collects the requested meta tag.
  queried_urls.clear();
  web::test::LoadHtml(
      @"<html><head><meta name=\"test-acct\" content=\"scoped@example.com\">"
      @"</head><body><p>Iframe1</p></body></html>",
      iframe1_url, web_state());

  std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
      iframe_detach = RunCheckShouldDetach(/*frame=*/nullptr);
  ASSERT_TRUE(iframe_detach.has_value());
  ASSERT_EQ(iframe_detach->meta_tags.size(), 1u);
  EXPECT_EQ(iframe_detach->meta_tags[0].content, "scoped@example.com");
  EXPECT_EQ(queried_urls, (std::vector<GURL>{iframe1_url}));

  // `about:srcdoc` child frame falls back to the inherited security origin URL.
  queried_urls.clear();
  web::test::LoadHtml(
      @"<html><body><iframe srcdoc=\"<p>Srcdoc</p>\"></iframe></body></html>",
      main_url, web_state());
  web::WebFrame* srcdoc_frame = WaitForChildWebFrame();
  ASSERT_TRUE(srcdoc_frame);
  RunCheckShouldDetach(srcdoc_frame);
  ASSERT_EQ(queried_urls.size(), 1u);
  EXPECT_EQ(queried_urls[0], test_server_.base_url());
}

// Tests that `ExtractPageContext` on a non-top-most same-origin iframe returns
// `eligibilityMetaTagsOnly` when requested (even with 0 matching tags), and
// returns null when no eligibility meta tags were requested.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_NonTopMostSameOriginFrameEmptyTagsVsUnrequested) {
  const std::string main_html = base::StrCat(
      {"<html><head><title>Main</title></head><body>"
       "<iframe id=\"child\" src=\"",
       test_server_.GetURL(kIframe1Path).spec(), "\"></iframe></body></html>"});
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  web::WebFrame* child_frame = WaitForChildWebFrame();
  ASSERT_TRUE(child_frame);

  // When no meta tags are requested, non-top-most same-origin frame returns
  // null.
  ios::provider::test::SetPageContextEligibilityMetaTagNamesForTesting({});
  std::optional<base::Value> unrequested_result =
      RunExtraction(child_frame,
                    /*include_cross_origin_frame_content=*/false,
                    /*use_rich_extraction=*/true,
                    /*use_rich_extraction_with_actionable=*/false,
                    /*extract_paid_content=*/false,
                    /*attempt_paid_content_json_fixing=*/false, "nonce-unreq",
                    base::Milliseconds(100));
  ASSERT_TRUE(unrequested_result.has_value());
  EXPECT_TRUE(unrequested_result->is_none());

  // When meta tags are requested and none match in DOM, return
  // `eligibilityMetaTagsOnly: true` with an empty list.
  ios::provider::test::SetPageContextEligibilityMetaTagNamesForTesting(
      {"test-acct"});
  std::optional<base::Value> empty_requested_result =
      RunExtraction(child_frame,
                    /*include_cross_origin_frame_content=*/false,
                    /*use_rich_extraction=*/true,
                    /*use_rich_extraction_with_actionable=*/false,
                    /*extract_paid_content=*/false,
                    /*attempt_paid_content_json_fixing=*/false, "nonce-empty",
                    base::Milliseconds(100));
  ASSERT_TRUE(empty_requested_result.has_value());
  ASSERT_TRUE(empty_requested_result->is_dict());
  EXPECT_EQ(
      empty_requested_result->GetDict().FindBool("eligibilityMetaTagsOnly"),
      true);
  EXPECT_TRUE(PageContextExtractorJavaScriptFeature::ParseEligibilityMetaTags(
                  empty_requested_result->GetDict())
                  .empty());
}

// Tests that `ExtractPageContext` on a body-less frame still returns
// `eligibilityMetaTagsOnly: true` with collected meta tags in both Light and
// Rich extraction modes.
TEST_F(PageContextExtractorJavaScriptFeatureTest,
       ExtractPageContext_BodylessFrameReturnsMetaTagsOnly) {
  ios::provider::test::SetPageContextEligibilityMetaTagNamesForTesting(
      {"test-acct"});
  web::test::LoadHtml(
      @"<html><head><meta name=\"test-acct\" content=\"a@example.com\">"
      @"</head><body></body></html>",
      test_server_.GetURL(kMainPagePath), web_state());
  ASSERT_TRUE(web::test::ExecuteJavaScriptForFeatureAndReturnResult(
      web_state(), @"document.body.remove(); true;", feature()));

  for (bool use_rich_extraction : {false, true}) {
    SCOPED_TRACE(use_rich_extraction);
    std::optional<base::Value> result_value = RunExtraction(
        /*frame=*/nullptr,
        /*include_cross_origin_frame_content=*/false, use_rich_extraction,
        /*use_rich_extraction_with_actionable=*/false,
        /*extract_paid_content=*/false,
        /*attempt_paid_content_json_fixing=*/false,
        use_rich_extraction ? "nonce-rich" : "nonce-light",
        base::Milliseconds(100));
    ASSERT_TRUE(result_value.has_value());
    ASSERT_TRUE(result_value->is_dict());
    EXPECT_EQ(result_value->GetDict().FindBool("eligibilityMetaTagsOnly"),
              true);
    std::vector<ios::provider::PageContextMetaTag> tags =
        PageContextExtractorJavaScriptFeature::ParseEligibilityMetaTags(
            result_value->GetDict());
    ASSERT_EQ(tags.size(), 1u);
    EXPECT_EQ(tags[0].name, "test-acct");
    EXPECT_EQ(tags[0].content, "a@example.com");
  }
}

void PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest::
    VerifyIframeDocumentClobbering(const std::string& iframe_url,
                                   const std::vector<const char*>& prop_names) {
  const GURL page_url = test_server_.GetURL(kMainPagePath);
  web::WebFramesManager* frames_manager =
      feature()->GetWebFramesManager(web_state());
  for (const char* prop_name : prop_names) {
    SCOPED_TRACE(prop_name);
    const std::string html = base::StrCat({
        "<html><head><title>Real Title</title>"
        "<script type=\"application/ld+json\">"
        "{\"@context\":\"https://schema.org\",\"isAccessibleForFree\":false}"
        "</script></head><body>"
        "<iframe name=\"",
        prop_name,
        "\" src=\"",
        iframe_url,
        "\"></iframe>"
        "<p>RealBodyText</p></body></html>",
    });
    web::test::LoadHtml(base::SysUTF8ToNSString(html), page_url, web_state());
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForJSCompletionTimeout, ^bool {
          return frames_manager->GetAllWebFrames().size() >= 2u;
        }));

    std::optional<base::Value> rich = RunExtraction(
        /*frame=*/nullptr, /*include_cross_origin_frame_content=*/false,
        /*use_rich_extraction=*/true,
        /*use_rich_extraction_with_actionable=*/false,
        /*extract_paid_content=*/true,
        /*attempt_paid_content_json_fixing=*/false, "nonce_rich",
        base::Seconds(1));
    ASSERT_TRUE(rich.has_value());
    ASSERT_TRUE(rich->is_dict());
    const base::DictValue* frame_data = rich->GetDict().FindDict("frameData");
    ASSERT_TRUE(frame_data);
    EXPECT_EQ(frame_data->FindBool("containsPaidContent"), true);
    EXPECT_EQ(frame_data->FindStr("title"), "Real Title");
    EXPECT_EQ(frame_data->FindStr("sourceUrl"), page_url.spec());
    const base::DictValue* root_node = rich->GetDict().FindDict("rootNode");
    ASSERT_TRUE(root_node);
    EXPECT_TRUE(FindTextNodeByContent(*root_node, "RealBodyText"));

    std::optional<base::Value> light = RunExtraction(
        /*frame=*/nullptr, /*include_cross_origin_frame_content=*/false,
        /*use_rich_extraction=*/false,
        /*use_rich_extraction_with_actionable=*/false,
        /*extract_paid_content=*/false,
        /*attempt_paid_content_json_fixing=*/false, "nonce_light",
        base::Seconds(1));
    ASSERT_TRUE(light.has_value());
    ASSERT_TRUE(light->is_dict());
    EXPECT_EQ(light->GetDict().FindStr("title"), "Real Title");
    std::optional<std::string_view> inner_text =
        light->GetDict().FindStr("currentNodeInnerText");
    ASSERT_TRUE(inner_text.has_value());
    EXPECT_NE(inner_text->find("RealBodyText"), std::string_view::npos);
  }
}

// Verifies that multiple elements named `head` or `body` (which resolve to
// `HTMLCollection` under legacy WebKit `Document` named-property overrides) do
// not break rich APC or innerText extraction.
TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       ExtractPageContext_HandlesMultiElementHeadAndBodyClobbering) {
  const GURL page_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(
      @"<html><head><title>Real Title</title>"
       "<script type=\"application/ld+json\">"
       "{\"@context\":\"https://schema.org\",\"isAccessibleForFree\":false}"
       "</script></head><body>"
       "<img name=\"head\"><img name=\"head\">"
       "<img name=\"body\"><img name=\"body\">"
       "<p>RealBodyText</p></body></html>",
      page_url, web_state());

  std::optional<base::Value> rich = RunExtraction(
      /*frame=*/nullptr, /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/true,
      /*attempt_paid_content_json_fixing=*/false, "nonce_rich",
      base::Seconds(1));
  ASSERT_TRUE(rich.has_value());
  ASSERT_TRUE(rich->is_dict());
  const base::DictValue* frame_data = rich->GetDict().FindDict("frameData");
  ASSERT_TRUE(frame_data);
  EXPECT_EQ(frame_data->FindBool("containsPaidContent"), true);
  EXPECT_EQ(frame_data->FindStr("title"), "Real Title");
  const base::DictValue* root_node = rich->GetDict().FindDict("rootNode");
  ASSERT_TRUE(root_node);
  EXPECT_TRUE(FindTextNodeByContent(*root_node, "RealBodyText"));

  std::optional<base::Value> light = RunExtraction(
      /*frame=*/nullptr, /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/false,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce_light",
      base::Seconds(1));
  ASSERT_TRUE(light.has_value());
  ASSERT_TRUE(light->is_dict());
  EXPECT_EQ(light->GetDict().FindStr("title"), "Real Title");
  std::optional<std::string_view> inner_text =
      light->GetDict().FindStr("currentNodeInnerText");
  ASSERT_TRUE(inner_text.has_value());
  EXPECT_NE(inner_text->find("RealBodyText"), std::string_view::npos);
}

// Verifies that single same-origin iframes named `head`, `body`, `title`, or
// `URL` (which resolve to cyclic `WindowProxy` objects) do not break extraction
// in rich APC or innerText mode.
TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       ExtractPageContext_HandlesSameOriginIframeDocumentClobbering) {
  VerifyIframeDocumentClobbering(test_server_.GetURL(kIframe1Path).spec(),
                                 {"head", "body", "title", "URL"});
}

// Verifies that clobbered `body` and `title` inside a same-origin child
// iframe's own document do not break rich APC or innerText extraction.
TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       ExtractPageContext_HandlesSameOriginChildDocumentClobbering) {
  const GURL page_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(
      @"<html><head><title>Parent Title</title></head><body>"
       "<p>ParentText</p>"
       "<iframe srcdoc=\"<html><head><title>Child Title</title></head><body>"
       "<img name='body'><img name='body'><iframe name='title'></iframe>"
       "<p>ChildBodyText</p></body></html>\"></iframe>"
       "</body></html>",
      page_url, web_state());

  std::optional<base::Value> rich = RunExtraction(
      /*frame=*/nullptr, /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce_child_rich",
      base::Seconds(1));
  ASSERT_TRUE(rich.has_value());
  ASSERT_TRUE(rich->is_dict());
  const base::DictValue* root_node = rich->GetDict().FindDict("rootNode");
  ASSERT_TRUE(root_node);
  EXPECT_TRUE(FindTextNodeByContent(*root_node, "ParentText"));
  EXPECT_TRUE(FindTextNodeByContent(*root_node, "ChildBodyText"));
  const base::DictValue* iframe_node = FindDeepestNodeForText(
      *root_node, optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME,
      "ChildBodyText");
  ASSERT_TRUE(iframe_node);
  EXPECT_EQ(iframe_node->FindStrByDottedPath(
                "contentAttributes.iframeData.content.localFrameData.title"),
            "Child Title");

  std::optional<base::Value> light = RunExtraction(
      /*frame=*/nullptr, /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/false,
      /*use_rich_extraction_with_actionable=*/false,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce_child_light",
      base::Seconds(1));
  ASSERT_TRUE(light.has_value());
  ASSERT_TRUE(light->is_dict());
  const base::ListValue* children = light->GetDict().FindList("children");
  ASSERT_TRUE(children);
  ASSERT_EQ(children->size(), 1u);
  const base::DictValue& child_dict = (*children)[0].GetDict();
  EXPECT_EQ(child_dict.FindStr("title"), "Child Title");
  std::optional<std::string_view> child_text =
      child_dict.FindStr("currentNodeInnerText");
  ASSERT_TRUE(child_text.has_value());
  EXPECT_NE(child_text->find("ChildBodyText"), std::string_view::npos);
}

// Verifies that single cross-origin iframes named `head`, `body`, `title`,
// `URL`, or `defaultView` do not throw `SecurityError` in rich APC or innerText
// mode.
TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       ExtractPageContext_HandlesCrossOriginIframeDocumentClobbering) {
  VerifyIframeDocumentClobbering(
      xorigin_test_server_.GetURL(kIframe2Path).spec(),
      {"head", "body", "title", "URL", "defaultView"});
}

// Verifies that clobbering additional `Document` getters and methods (such as
// `defaultView`, `documentElement`, `querySelector*`, `createTreeWalker`,
// `getSelection`, `hasFocus`, `elementsFromPoint`, `getElementById`,
// `activeElement`, `compatMode`, `fullscreenElement`,
// `webkitFullscreenElement`, and `createRange`), including `aria-labeledby`
// inside both the document and an open shadow root, does not break rich
// actionable APC extraction.
TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       ExtractPageContext_HandlesAdditionalDocumentPropertyClobbering) {
  web_state()->GetView().frame = CGRectMake(0, 0, 400, 800);
  const GURL page_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(
      @"<!DOCTYPE html><html><head><title>Real Title</title></head><body>"
       "<img name=\"defaultView\"><img name=\"documentElement\">"
       "<img name=\"querySelector\"><img name=\"querySelectorAll\">"
       "<img name=\"createTreeWalker\"><img name=\"getSelection\">"
       "<img name=\"hasFocus\"><img name=\"elementsFromPoint\">"
       "<img name=\"getElementById\"><img name=\"activeElement\">"
       "<img name=\"activeElement\">"
       "<img name=\"compatMode\"><img name=\"fullscreenElement\">"
       "<img name=\"webkitFullscreenElement\"><img name=\"createRange\">"
       "<button style=\"position:absolute;top:0;left:0;width:100px;"
       "height:40px;\">First</button>"
       "<button style=\"position:absolute;top:0;left:0;width:100px;"
       "height:40px;\">Second</button>"
       "<span id=\"ext-label\" hidden>External Label</span>"
       "<div aria-labeledby=\"ext-label\"><p>LabelledText</p></div>"
       "<div id=\"shadow-host\"></div>"
       "<script>"
       "const sr = Document.prototype.getElementById"
       "    .call(document, 'shadow-host').attachShadow({mode: 'open'});"
       "sr.innerHTML = '<span id=\"s-lbl\" hidden>Shadow Label</span>'"
       "    + '<div aria-labeledby=\"s-lbl\"><p>ShadowText</p></div>';"
       "</script>"
       "</body></html>",
      page_url, web_state());

  std::optional<base::Value> rich = RunExtraction(
      /*frame=*/nullptr, /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/true,
      /*attempt_paid_content_json_fixing=*/false, "nonce_actionable",
      base::Seconds(1));
  ASSERT_TRUE(rich.has_value());
  ASSERT_TRUE(rich->is_dict());
  // With two `<img name="activeElement">` elements, unguarded
  // `document.activeElement` resolves to an `HTMLCollection` instead of
  // `document.body`, so `focusedDomNodeId` is only populated when
  // `safeDocumentActiveElement` runs.
  EXPECT_TRUE(rich->GetDict().FindByDottedPath(
      "frameData.frameInteractionInfo.focusedDomNodeId"));
  const base::DictValue* root_node = rich->GetDict().FindDict("rootNode");
  ASSERT_TRUE(root_node);
  const base::DictValue* container =
      FindDeepestContainerForText(*root_node, "LabelledText");
  ASSERT_TRUE(container);
  EXPECT_EQ(container->FindStrByDottedPath("contentAttributes.label"),
            "External Label");
  const base::DictValue* shadow_container =
      FindDeepestContainerForText(*root_node, "ShadowText");
  ASSERT_TRUE(shadow_container);
  EXPECT_EQ(shadow_container->FindStrByDottedPath("contentAttributes.label"),
            "Shadow Label");
}

// Verifies DOM clobbering (`<input name="ariaLabelledByElements">` inside a
// `<form>`) does not break `safeAriaLabelledByElements()` or drop `aria-label`
// under legacy WebKit named-property overrides.
TEST_F(PageContextExtractorJavaScriptFeatureLegacyBuiltinOverridesTest,
       ExtractPageContext_ActionableModeHandlesFormAriaLabelledByClobbering) {
  web_state()->GetView().frame = CGRectMake(0, 0, 400, 800);
  web::test::LoadHtml(
      @"<!DOCTYPE html><html><body>"
       "<form id=\"clobbered-form\" aria-label=\"Clobbered Form\">"
       "  <input name=\"ariaLabelledByElements\">"
       "  <p>ClobberedFormText</p>"
       "</form>"
       "</body></html>",
      test_server_.GetURL(kMainPagePath), web_state());

  std::optional<base::Value> result = RunExtraction(
      /*frame=*/nullptr, /*include_cross_origin_frame_content=*/false,
      /*use_rich_extraction=*/true,
      /*use_rich_extraction_with_actionable=*/true,
      /*extract_paid_content=*/false,
      /*attempt_paid_content_json_fixing=*/false, "nonce_clobbered_form",
      base::Seconds(1));
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result->is_dict());
  const base::DictValue* root = result->GetDict().FindDict("rootNode");
  ASSERT_TRUE(root);
  const base::DictValue* clobbered_form = FindDeepestNodeForText(
      *root, optimization_guide::proto::CONTENT_ATTRIBUTE_FORM,
      "ClobberedFormText");
  ASSERT_TRUE(clobbered_form);
  EXPECT_EQ(clobbered_form->FindStrByDottedPath("contentAttributes.label"),
            "Clobbered Form");
}
