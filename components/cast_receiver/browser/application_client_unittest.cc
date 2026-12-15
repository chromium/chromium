// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_receiver/browser/application_client.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "components/url_rewrite/browser/url_request_rewrite_rules_manager.h"
#include "components/url_rewrite/mojom/url_request_rewrite.mojom.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/resource_request.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "url/gurl.h"

namespace cast_receiver {
namespace {

using ::testing::IsEmpty;
using ::testing::SizeIs;

class RecordingThrottleDelegate : public blink::URLLoaderThrottle::Delegate {
 public:
  void CancelWithError(int error_code,
                       std::string_view custom_reason) override {
    cancelled_error_ = error_code;
  }
  void Resume() override {}

  int cancelled_error() const { return cancelled_error_; }

 private:
  int cancelled_error_ = net::OK;
};

url_rewrite::mojom::UrlRequestRewriteRulesPtr MakeDenyHostRules(
    std::string host) {
  auto rule = url_rewrite::mojom::UrlRequestRule::New();
  rule->hosts_filter.emplace(std::vector<std::string>{std::move(host)});
  rule->actions.push_back(url_rewrite::mojom::UrlRequestAction::NewPolicy(
      url_rewrite::mojom::UrlRequestAccessPolicy::kDeny));
  auto rules = url_rewrite::mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(std::move(rule));
  return rules;
}

bool IsHeaderCorsExempt(std::string_view) {
  return false;
}

class ApplicationClientTest : public content::RenderViewHostTestHarness {
 protected:
  ApplicationClient application_client_{base::BindRepeating(
      []() -> network::mojom::NetworkContext* { return nullptr; })};
};

TEST_F(ApplicationClientTest,
       CreateFetchLaterURLLoaderThrottleFactoryReturnsNullForInvalidInputs) {
  auto cors_cb = base::BindRepeating(&IsHeaderCorsExempt);
  EXPECT_FALSE(application_client_.CreateFetchLaterURLLoaderThrottleFactory(
      nullptr, cors_cb));
  // WebContents without OnWebContentsCreated() has no ApplicationControls.
  EXPECT_FALSE(application_client_.CreateFetchLaterURLLoaderThrottleFactory(
      web_contents(), cors_cb));
}

TEST_F(ApplicationClientTest,
       CreateFetchLaterURLLoaderThrottleFactoryEnforcesRules) {
  application_client_.OnWebContentsCreated(web_contents());
  ASSERT_TRUE(application_client_.GetApplicationControls(*web_contents())
                  .GetUrlRequestRewriteRulesManager()
                  .OnRulesUpdated(MakeDenyHostRules("blocked.example")));

  auto factory = application_client_.CreateFetchLaterURLLoaderThrottleFactory(
      web_contents(), base::BindRepeating(&IsHeaderCorsExempt));
  ASSERT_TRUE(factory);

  auto throttles = factory.Run();
  ASSERT_THAT(throttles, SizeIs(1));

  network::ResourceRequest blocked_request;
  blocked_request.url = GURL("https://blocked.example/later");
  RecordingThrottleDelegate delegate;
  throttles[0]->set_delegate(&delegate);
  bool defer = false;
  throttles[0]->WillStartRequest(&blocked_request, &defer);
  EXPECT_EQ(delegate.cancelled_error(), net::ERR_ABORTED);
}

TEST_F(ApplicationClientTest,
       CreateFetchLaterURLLoaderThrottleFactoryTracksUpdatesAfterClose) {
  application_client_.OnWebContentsCreated(web_contents());
  auto factory = application_client_.CreateFetchLaterURLLoaderThrottleFactory(
      web_contents(), base::BindRepeating(&IsHeaderCorsExempt));
  ASSERT_TRUE(factory);

  EXPECT_THAT(factory.Run(), IsEmpty());

  auto& rules_manager =
      application_client_.GetApplicationControls(*web_contents())
          .GetUrlRequestRewriteRulesManager();
  ASSERT_TRUE(rules_manager.OnRulesUpdated(MakeDenyHostRules("other.example")));
  ASSERT_TRUE(
      rules_manager.OnRulesUpdated(MakeDenyHostRules("blocked.example")));

  // Destroy WebContents (and its ApplicationControls / RulesManager).
  DeleteContents();

  auto throttles = factory.Run();
  ASSERT_THAT(throttles, SizeIs(1));

  network::ResourceRequest blocked_request;
  blocked_request.url = GURL("https://blocked.example/later");
  RecordingThrottleDelegate delegate;
  throttles[0]->set_delegate(&delegate);
  bool defer = false;
  throttles[0]->WillStartRequest(&blocked_request, &defer);
  EXPECT_EQ(delegate.cancelled_error(), net::ERR_ABORTED);
}

}  // namespace
}  // namespace cast_receiver
