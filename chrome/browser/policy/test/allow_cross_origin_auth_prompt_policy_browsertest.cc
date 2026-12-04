// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/test/run_until.h"
#include "base/values.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/ui/login/login_handler.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"
#include "url/gurl.h"

namespace policy {

namespace {

constexpr char kAuthImagePath[] = "/auth_image.gif";

// JSON-encoded message sent via `domAutomationController.send()` when the
// image finishes loading.
constexpr char kImageLoadedMessage[] = "\"loaded:1\"";

enum class CrossSiteImageLoadResult {
  kInfraErrorExecJsFailed,
  kInfraErrorTimeout,
  kLoginPromptAppeared,
  kLoadedWithoutLoginPrompt,
  kLoadError,
};

}  // namespace

// Checks that `AllowCrossOriginAuthPrompt` decides, on a live tab, whether a
// cross-site image's 401 challenge reaches the platform HTTP auth prompt.
class AllowCrossOriginAuthPromptPolicyTest : public PolicyTest {
 protected:
  // PolicyTest:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    // `base::Unretained` is safe because `BrowserTestBase::TearDown()` shuts
    // down `embedded_test_server()` before the test fixture is destroyed.
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &AllowCrossOriginAuthPromptPolicyTest::HandleAuthImage,
        base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    // Dismiss any lingering auth prompt before `PostRunTestOnMainThread()`
    // finishes the Android Activity.
    for (LoginHandler* handler : LoginHandler::GetAllLoginHandlersForTest()) {
      handler->CancelAuth(/*notify_others=*/false);
    }
    PolicyTest::TearDownOnMainThread();
  }

  content::WebContents* GetWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  bool RendererPrefsAllowCrossOriginAuthPrompt() {
    return GetWebContents()
        ->GetMutableRendererPrefs()
        ->allow_cross_origin_auth_prompt;
  }

  // Loads `kAuthImagePath` from `image_host` as an image of the current page
  // and waits until a `LoginHandler` appears or the image load settles.
  CrossSiteImageLoadResult LoadCrossSiteImage(content::DOMMessageQueue& queue,
                                              std::string_view image_host) {
    // Append an auto-incrementing query parameter to avoid renderer/HTTP cache
    // hits when loading images from the same host across policy transitions.
    const GURL url = embedded_test_server()->GetURL(
        image_host,
        base::StrCat({kAuthImagePath, "?",
                      base::NumberToString(++next_image_request_id_)}));
    const testing::AssertionResult exec_result =
        content::ExecJs(GetWebContents(), content::JsReplace(R"(
        (() => {
          const img = new Image();
          img.onload = () =>
              domAutomationController.send('loaded:' + img.naturalWidth);
          img.onerror = () => domAutomationController.send('error');
          img.src = $1;
        })();)",
                                                             url));
    if (!exec_result) {
      ADD_FAILURE() << exec_result.message();
      return CrossSiteImageLoadResult::kInfraErrorExecJsFailed;
    }
    if (!base::test::RunUntil([&queue]() {
          return queue.HasMessages() ||
                 !LoginHandler::GetAllLoginHandlersForTest().empty();
        })) {
      ADD_FAILURE() << "Timed out waiting for image load or auth prompt";
      return CrossSiteImageLoadResult::kInfraErrorTimeout;
    }
    std::string message;
    if (!queue.PopMessage(&message)) {
      return CrossSiteImageLoadResult::kLoginPromptAppeared;
    }
    if (message == kImageLoadedMessage) {
      return CrossSiteImageLoadResult::kLoadedWithoutLoginPrompt;
    }
    static constexpr char kImageErrorMessage[] = "\"error\"";
    if (message == kImageErrorMessage) {
      return CrossSiteImageLoadResult::kLoadError;
    }
    ADD_FAILURE() << "Unexpected image load message: " << message;
    return CrossSiteImageLoadResult::kLoadError;
  }

  // Waits for the image load started by `LoadCrossSiteImage()` to finish
  // loading after credentials are supplied.
  void WaitImageLoaded(content::DOMMessageQueue& queue) {
    std::string message;
    ASSERT_TRUE(queue.WaitForMessage(&message));
    EXPECT_EQ(message, kImageLoadedMessage);
  }

  // Written on the `EmbeddedTestServer` thread, read on the UI thread.
  std::atomic<int> unauthorized_hits_{0};
  std::atomic<int> authorized_hits_{0};

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleAuthImage(
      const net::test_server::HttpRequest& request) {
    if (request.GetURL().path() != kAuthImagePath) {
      return nullptr;
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->AddCustomHeader("Cache-Control", "no-store");
    if (!request.headers.contains("Authorization")) {
      ++unauthorized_hits_;
      response->set_code(net::HTTP_UNAUTHORIZED);
      response->AddCustomHeader("WWW-Authenticate", "Basic realm=\"policy\"");
      return response;
    }
    ++authorized_hits_;
    // 1x1 transparent GIF.
    static constexpr std::string_view kGif1x1 =
        base::MakeStringViewWithNulChars(
            "GIF89a\x01\x00\x01\x00\x80\x00\x00\x00\x00\x00\xff\xff\xff!\xf9"
            "\x04\x01\x00\x00\x00\x00,\x00\x00\x00\x00\x01\x00\x01\x00\x00\x02"
            "\x02\x44\x01\x00;");
    response->set_code(net::HTTP_OK);
    response->set_content_type("image/gif");
    response->set_content(kGif1x1);
    return response;
  }

  // Auto-incrementing query ID appended by `LoadCrossSiteImage()` on the UI
  // thread to avoid renderer/HTTP cache hits across policy transitions.
  int next_image_request_id_ = 0;
};

IN_PROC_BROWSER_TEST_F(AllowCrossOriginAuthPromptPolicyTest,
                       CrossSiteImagePrompt) {
  // Navigate to host-a.test; JS executed in the context of host-a.test will
  // load images served from other hosts (host-b.test and host-c.test).
  ASSERT_TRUE(content::NavigateToURL(
      GetWebContents(),
      embedded_test_server()->GetURL("host-a.test", "/title1.html")));
  content::DOMMessageQueue queue(GetWebContents());

  // AllowCrossOriginAuthPrompt policy unset: the 401 is served, then cancelled
  // without a prompt.
  EXPECT_FALSE(RendererPrefsAllowCrossOriginAuthPrompt());
  ASSERT_EQ(LoadCrossSiteImage(queue, "host-b.test"),
            CrossSiteImageLoadResult::kLoadError);
  EXPECT_EQ(unauthorized_hits_.load(), 1);
  EXPECT_EQ(authorized_hits_.load(), 0);

  // AllowCrossOriginAuthPrompt policy enabled: the open tab picks up the
  // change, the 401 reaches the platform `LoginHandler`, and the image loads
  // once credentials are supplied.
  PolicyMap policies;
  SetPolicy(&policies, key::kAllowCrossOriginAuthPrompt, base::Value(true));
  UpdateProviderPolicy(policies);
  EXPECT_TRUE(RendererPrefsAllowCrossOriginAuthPrompt());
  ASSERT_EQ(LoadCrossSiteImage(queue, "host-b.test"),
            CrossSiteImageLoadResult::kLoginPromptAppeared);
  std::vector<LoginHandler*> handlers =
      LoginHandler::GetAllLoginHandlersForTest();
  ASSERT_EQ(handlers.size(), 1u);
  handlers.front()->SetAuth(u"user", u"pass");
  ASSERT_NO_FATAL_FAILURE(WaitImageLoaded(queue));
  EXPECT_EQ(unauthorized_hits_.load(), 2);
  EXPECT_EQ(authorized_hits_.load(), 1);
  ASSERT_TRUE(base::test::RunUntil(
      []() { return LoginHandler::GetAllLoginHandlersForTest().empty(); }));

  // AllowCrossOriginAuthPrompt policy disabled: a host without cached
  // credentials is suppressed again.
  SetPolicy(&policies, key::kAllowCrossOriginAuthPrompt, base::Value(false));
  UpdateProviderPolicy(policies);
  EXPECT_FALSE(RendererPrefsAllowCrossOriginAuthPrompt());
  EXPECT_EQ(LoadCrossSiteImage(queue, "host-c.test"),
            CrossSiteImageLoadResult::kLoadError);
  EXPECT_EQ(unauthorized_hits_.load(), 3);
  EXPECT_EQ(authorized_hits_.load(), 1);
}

}  // namespace policy
