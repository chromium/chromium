// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/webui/ui_bundled/chrome_web_ui_ios_controller_factory.h"

#import <cstddef>
#import <memory>
#import <string_view>
#import <utility>
#import <vector>

#import "base/containers/span.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/strcat.h"
#import "base/values.h"
#import "components/prefs/pref_service.h"
#import "components/webui/chrome_urls/pref_names.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/components/webui/web_ui_url_constants.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/webui/web_ui_ios.h"
#import "ios/web/public/webui/web_ui_ios_controller.h"
#import "ios/web/public/webui/web_ui_ios_message_handler.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

// Minimal WebUIIOS stub that exposes a WebState and retains added message
// handlers so factory tests can verify which controller was instantiated.
class TestWebUIIOS final : public web::WebUIIOS {
 public:
  explicit TestWebUIIOS(web::WebState* web_state) : web_state_(web_state) {}
  ~TestWebUIIOS() override = default;

  size_t message_handler_count() const { return handlers_.size(); }

  // web::WebUIIOS:
  web::WebState* GetWebState() const override { return web_state_; }
  web::WebUIIOSController* GetController() const override {
    return controller_.get();
  }
  void SetController(
      std::unique_ptr<web::WebUIIOSController> controller) override {
    controller_ = std::move(controller);
  }
  void AddMessageHandler(
      std::unique_ptr<web::WebUIIOSMessageHandler> handler) override {
    handlers_.push_back(std::move(handler));
  }
  void RegisterMessageCallback(std::string_view message,
                               MessageCallback callback) override {}
  void ProcessWebUIIOSMessage(const GURL& source_url,
                              std::string_view message,
                              const base::ListValue& args) override {}
  void CallJavascriptFunction(std::string_view function_name,
                              base::span<const base::ValueView> args) override {
  }
  void ResolveJavascriptCallback(const base::ValueView callback_id,
                                 const base::ValueView response) override {}
  void RejectJavascriptCallback(const base::ValueView callback_id,
                                const base::ValueView response) override {}
  void FireWebUIListenerSpan(
      base::span<const base::ValueView> values) override {}

 private:
  raw_ptr<web::WebState> web_state_;
  std::vector<std::unique_ptr<web::WebUIIOSMessageHandler>> handlers_;
  std::unique_ptr<web::WebUIIOSController> controller_;
};

GURL MetricsInternalsURL() {
  return GURL(base::StrCat(
      {kChromeUIScheme, "://", kChromeUIMetricsInternalsHost, "/"}));
}

}  // namespace

class ChromeWebUIIOSControllerFactoryTest : public PlatformTest {
 protected:
  // PlatformTest:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
  }

  void TearDown() override {
    profile_.reset();
    PlatformTest::TearDown();
  }

  const ChromeWebUIIOSControllerFactory* factory() const {
    return ChromeWebUIIOSControllerFactory::GetInstance();
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
};

// Tests that chrome://metrics-internals instantiates the disabled placeholder
// controller without message handlers when internal debug pages are disabled.
TEST_F(ChromeWebUIIOSControllerFactoryTest,
       MetricsInternalsDisabledWhenInternalPagesDisabled) {
  GetApplicationContext()->GetLocalState()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, false);

  web::FakeWebState web_state;
  web_state.SetBrowserState(profile_.get());
  TestWebUIIOS web_ui(&web_state);
  const GURL url = MetricsInternalsURL();

  EXPECT_EQ(factory()->GetErrorCodeForWebUIURL(url), 0);
  std::unique_ptr<web::WebUIIOSController> controller =
      factory()->CreateWebUIIOSControllerForURL(&web_ui, url);
  EXPECT_NE(controller, nullptr);
  EXPECT_EQ(web_ui.message_handler_count(), 0u);
}

// Tests that chrome://metrics-internals instantiates MetricsInternalsUI with
// its message handlers for a regular profile when internal debug pages are
// enabled.
TEST_F(ChromeWebUIIOSControllerFactoryTest,
       MetricsInternalsEnabledForRegularProfile) {
  GetApplicationContext()->GetLocalState()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, true);

  web::FakeWebState web_state;
  web_state.SetBrowserState(profile_.get());
  TestWebUIIOS web_ui(&web_state);
  const GURL url = MetricsInternalsURL();

  EXPECT_EQ(factory()->GetErrorCodeForWebUIURL(url), 0);
  std::unique_ptr<web::WebUIIOSController> controller =
      factory()->CreateWebUIIOSControllerForURL(&web_ui, url);
  EXPECT_NE(controller, nullptr);
  EXPECT_GT(web_ui.message_handler_count(), 0u);
}

// Tests that chrome://metrics-internals attaches no message handlers for an
// off-the-record profile even when internal debug pages are enabled.
TEST_F(ChromeWebUIIOSControllerFactoryTest,
       MetricsInternalsBlockedForOffTheRecordProfile) {
  GetApplicationContext()->GetLocalState()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, true);
  const GURL url = MetricsInternalsURL();

  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  ASSERT_NE(otr_profile, nullptr);
  web::FakeWebState otr_web_state;
  otr_web_state.SetBrowserState(otr_profile);
  TestWebUIIOS otr_web_ui(&otr_web_state);
  std::unique_ptr<web::WebUIIOSController> controller =
      factory()->CreateWebUIIOSControllerForURL(&otr_web_ui, url);
  EXPECT_NE(controller, nullptr);
  EXPECT_EQ(otr_web_ui.message_handler_count(), 0u);
}
