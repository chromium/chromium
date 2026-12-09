// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/supervised_user/model/supervised_user_interstitial_java_script_feature.h"

#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>

#import "base/memory/raw_ptr.h"
#import "base/values.h"
#import "components/security_interstitials/core/controller_client.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error_container.h"
#import "ios/components/security_interstitials/ios_blocking_page_tab_helper.h"
#import "ios/components/security_interstitials/ios_security_interstitial_page.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/js_messaging/script_message_value.h"
#import "ios/web/public/test/error_test_util.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

constexpr char kOtherInterstitialType[] = "kOtherInterstitial";
constexpr char kTestUrl[] = "https://example.test/";

// An `IOSSecurityInterstitialPage` that records the last command it receives.
class CommandReceivingInterstitialPage
    : public security_interstitials::IOSSecurityInterstitialPage {
 public:
  explicit CommandReceivingInterstitialPage(
      web::WebState* web_state,
      std::string_view interstitial_type = "")
      : IOSSecurityInterstitialPage(web_state, GURL(), /*client=*/nullptr),
        interstitial_type_(interstitial_type) {}

  std::optional<security_interstitials::SecurityInterstitialCommand>
  last_command() const {
    return last_command_;
  }

 private:
  void HandleCommand(
      security_interstitials::SecurityInterstitialCommand command) override {
    last_command_ = command;
  }
  bool ShouldCreateNewNavigation() const override { return false; }
  void PopulateInterstitialStrings(
      base::DictValue& load_time_data) const override {}
  std::string_view GetInterstitialType() const override {
    return interstitial_type_;
  }

  std::string interstitial_type_;
  std::optional<security_interstitials::SecurityInterstitialCommand>
      last_command_;
};

// Subclass exposing the protected constructor and message handler for testing.
class TestSupervisedUserInterstitialJavaScriptFeature
    : public SupervisedUserInterstitialJavaScriptFeature {
 public:
  using SupervisedUserInterstitialJavaScriptFeature::ScriptMessageReceived;
  using SupervisedUserInterstitialJavaScriptFeature::
      SupervisedUserInterstitialJavaScriptFeature;
};

class SupervisedUserInterstitialJavaScriptFeatureTest : public PlatformTest {
 protected:
  SupervisedUserInterstitialJavaScriptFeatureTest() {
    security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
        &web_state_);
    CommitBlockingPageWithType(kSupervisedUserInterstitialType);
  }

  // Commits a navigation and associates a blocking page of `interstitial_type`
  // with it so that commands are routed to the page.
  void CommitBlockingPageWithType(std::string_view interstitial_type) {
    // Clear `page_` before committing a new navigation destroys the previous
    // blocking page.
    page_ = nullptr;
    web::FakeNavigationContext context;
    context.SetHasCommitted(true);
    web_state_.OnNavigationFinished(&context);
    auto page = std::make_unique<CommandReceivingInterstitialPage>(
        &web_state_, interstitial_type);
    page_ = page.get();
    security_interstitials::IOSBlockingPageTabHelper::FromWebState(&web_state_)
        ->AssociateBlockingPage(context.GetNavigationId(), std::move(page));
  }

  // Commits a navigation with no associated blocking page.
  void CommitNonBlockingNavigation() {
    page_ = nullptr;
    web::FakeNavigationContext context;
    context.SetHasCommitted(true);
    web_state_.OnNavigationFinished(&context);
  }

  // Sends a script message containing `body` to the feature.
  void SendMessage(web::ScriptMessageValue body,
                   bool is_user_interacting = true,
                   bool is_main_frame = true,
                   std::optional<GURL> request_url =
                       web::testing::CreateErrorPageFileURL(GURL(kTestUrl)),
                   std::optional<url::Origin> security_origin = std::nullopt) {
    url::Origin origin = security_origin.value_or(
        url::Origin::Create(request_url.value_or(GURL())));
    web::ScriptMessage message(std::move(body), is_user_interacting,
                               is_main_frame, request_url, origin);
    feature_.ScriptMessageReceived(&web_state_, message);
  }

  // Sends a script message containing `command` to the feature.
  void SendCommand(NSString* command,
                   bool is_user_interacting = true,
                   bool is_main_frame = true,
                   std::optional<GURL> request_url =
                       web::testing::CreateErrorPageFileURL(GURL(kTestUrl)),
                   std::optional<url::Origin> security_origin = std::nullopt) {
    SendMessage(web::ScriptMessageValue(@{@"command" : command}),
                is_user_interacting, is_main_frame, request_url,
                security_origin);
  }

  web::FakeWebState web_state_;
  TestSupervisedUserInterstitialJavaScriptFeature feature_;
  raw_ptr<CommandReceivingInterstitialPage> page_ = nullptr;
};

// Tests that valid commands sent by the supervised user interstitial are
// dispatched to the blocking page.
TEST_F(SupervisedUserInterstitialJavaScriptFeatureTest,
       DispatchesCommandsForSupervisedUserInterstitial) {
  SendCommand(@"requestUrlAccessLocal");
  EXPECT_EQ(security_interstitials::CMD_PROCEED, page_->last_command());

  SendCommand(@"requestUrlAccessRemote");
  EXPECT_EQ(security_interstitials::CMD_REQUEST_SITE_ACCESS_PERMISSION,
            page_->last_command());

  SendCommand(@"back");
  EXPECT_EQ(security_interstitials::CMD_DONT_PROCEED, page_->last_command());
}

// Tests that commands sent from a subframe are ignored.
TEST_F(SupervisedUserInterstitialJavaScriptFeatureTest,
       IgnoresCommandFromSubframe) {
  SendCommand(@"requestUrlAccessLocal", /*is_user_interacting=*/true,
              /*is_main_frame=*/false);
  EXPECT_FALSE(page_->last_command().has_value());
}

// Tests that commands sent from non-file web URLs or without a request URL are
// ignored.
TEST_F(SupervisedUserInterstitialJavaScriptFeatureTest,
       IgnoresCommandFromNonFileUrl) {
  SendCommand(@"requestUrlAccessLocal", /*is_user_interacting=*/true,
              /*is_main_frame=*/true, GURL(kTestUrl));
  EXPECT_FALSE(page_->last_command().has_value());

  SendCommand(@"requestUrlAccessLocal", /*is_user_interacting=*/true,
              /*is_main_frame=*/true, /*request_url=*/std::nullopt);
  EXPECT_FALSE(page_->last_command().has_value());
}

// Tests that commands sent from arbitrary `file://` URLs that are not `ios/web`
// error pages are ignored.
TEST_F(SupervisedUserInterstitialJavaScriptFeatureTest,
       IgnoresCommandFromArbitraryFileUrl) {
  SendCommand(@"requestUrlAccessLocal", /*is_user_interacting=*/true,
              /*is_main_frame=*/true, GURL("file:///error_page.html"));
  EXPECT_FALSE(page_->last_command().has_value());
}

// Tests that commands whose security origin does not match the error page URL
// are ignored.
TEST_F(SupervisedUserInterstitialJavaScriptFeatureTest,
       IgnoresCommandWithMismatchedSecurityOrigin) {
  const GURL error_page_url =
      web::testing::CreateErrorPageFileURL(GURL(kTestUrl));
  SendCommand(@"requestUrlAccessLocal", /*is_user_interacting=*/true,
              /*is_main_frame=*/true, error_page_url,
              url::Origin::Create(GURL(kTestUrl)));
  EXPECT_FALSE(page_->last_command().has_value());

  SendCommand(@"requestUrlAccessLocal", /*is_user_interacting=*/true,
              /*is_main_frame=*/true, error_page_url, url::Origin());
  EXPECT_FALSE(page_->last_command().has_value());
}

// Tests that commands without touch-based user interaction (e.g., assistive
// technologies or external keyboards) are still dispatched.
TEST_F(SupervisedUserInterstitialJavaScriptFeatureTest,
       DispatchesCommandWithoutUserInteraction) {
  SendCommand(@"requestUrlAccessLocal", /*is_user_interacting=*/false);
  EXPECT_EQ(security_interstitials::CMD_PROCEED, page_->last_command());
}

// Tests that commands are not dispatched to blocking pages of other
// interstitial types (including default untyped security interstitials).
TEST_F(SupervisedUserInterstitialJavaScriptFeatureTest,
       IgnoresCommandForOtherInterstitialType) {
  CommitBlockingPageWithType(/*interstitial_type=*/"");
  SendCommand(@"requestUrlAccessLocal");
  EXPECT_FALSE(page_->last_command().has_value());

  CommitBlockingPageWithType(kOtherInterstitialType);
  SendCommand(@"requestUrlAccessLocal");
  EXPECT_FALSE(page_->last_command().has_value());
}

// Tests that commands are safely ignored when no blocking page is committed.
TEST_F(SupervisedUserInterstitialJavaScriptFeatureTest,
       IgnoresCommandWithoutBlockingPage) {
  CommitNonBlockingNavigation();
  SendCommand(@"requestUrlAccessLocal");
  EXPECT_EQ(nullptr,
            security_interstitials::IOSBlockingPageTabHelper::FromWebState(
                &web_state_)
                ->GetCurrentBlockingPage());
}

// Tests that malformed or unrecognized command payloads are ignored.
TEST_F(SupervisedUserInterstitialJavaScriptFeatureTest,
       IgnoresInvalidCommandBodies) {
  SendMessage(
      web::ScriptMessageValue(std::string_view("requestUrlAccessLocal")));
  EXPECT_FALSE(page_->last_command().has_value());

  SendMessage(web::ScriptMessageValue(@{}));
  EXPECT_FALSE(page_->last_command().has_value());

  SendCommand(@"unknownCommand");
  EXPECT_FALSE(page_->last_command().has_value());
}

}  // namespace
