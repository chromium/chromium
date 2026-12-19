// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/intro/intro_handler.h"

#include <memory>
#include <string_view>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/grit/generated_resources.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_ui.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace {

class IntroHandlerTest : public testing::Test {
 protected:
  void CreateHandler(bool is_device_managed = false) {
    auto handler = std::make_unique<IntroHandler>(
        base::DoNothing(), base::DoNothing(), is_device_managed);
    handler_ = handler.get();
    web_ui_.AddMessageHandler(std::move(handler));
  }

  void InitializeMainView() {
    web_ui_.ProcessWebUIMessage(GURL(), "initializeMainView",
                                base::ListValue());
  }

  void RequestCanPinToTaskbar(std::string_view callback_id) {
    base::ListValue args;
    args.Append(callback_id);
    web_ui_.ProcessWebUIMessage(GURL(), "getCanPinToTaskbar", std::move(args));
  }

  content::BrowserTaskEnvironment task_environment_;
  content::TestWebUI web_ui_;
  raw_ptr<IntroHandler> handler_ = nullptr;
};

TEST_F(IntroHandlerTest, GetCanPinToTaskbarDefaultsToFalse) {
  CreateHandler();

  RequestCanPinToTaskbar("cb-1");

  ASSERT_EQ(1u, web_ui_.call_data().size());
  const content::TestWebUI::CallData& data = *web_ui_.call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("cb-1", data.arg1()->GetString());
  EXPECT_TRUE(data.arg2()->GetBool());
  EXPECT_FALSE(data.arg3()->GetBool());
}

TEST_F(IntroHandlerTest, SetCanPinToTaskbarBeforeRequest) {
  CreateHandler();

  handler_->SetCanPinToTaskbar();
  EXPECT_TRUE(web_ui_.call_data().empty());

  RequestCanPinToTaskbar("cb-1");

  ASSERT_EQ(1u, web_ui_.call_data().size());
  const content::TestWebUI::CallData& data = *web_ui_.call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("cb-1", data.arg1()->GetString());
  EXPECT_TRUE(data.arg2()->GetBool());
  EXPECT_TRUE(data.arg3()->GetBool());
}

TEST_F(IntroHandlerTest, SetCanPinToTaskbarAfterRequestFiresOnce) {
  CreateHandler();

  RequestCanPinToTaskbar("cb-1");
  web_ui_.ClearTrackedCalls();

  handler_->SetCanPinToTaskbar();
  ASSERT_EQ(1u, web_ui_.call_data().size());
  const content::TestWebUI::CallData& enable_call = *web_ui_.call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", enable_call.function_name());
  EXPECT_EQ("can-pin-to-taskbar", enable_call.arg1()->GetString());

  // Calling again does not fire a redundant event.
  handler_->SetCanPinToTaskbar();
  EXPECT_EQ(1u, web_ui_.call_data().size());
}

TEST_F(IntroHandlerTest, GetCanPinToTaskbarDoesNotInitializePolicyObserver) {
  base::HistogramTester histogram_tester;
  CreateHandler(/*is_device_managed=*/true);

  RequestCanPinToTaskbar("cb-1");

  histogram_tester.ExpectTotalCount("ProfilePicker.FirstRun.PolicyStoreState",
                                    0);
}

TEST_F(IntroHandlerTest, InitializeMainViewInitializesAndResetsPolicyObserver) {
  // Ensure the policy store is null so PolicyStoreObserver completes
  // synchronously with the fallback disclaimer.
  g_browser_process->browser_policy_connector()
      ->SetMachineLevelUserCloudPolicyManagerForTesting(nullptr);

  base::HistogramTester histogram_tester;
  CreateHandler(/*is_device_managed=*/true);

  InitializeMainView();

  histogram_tester.ExpectTotalCount("ProfilePicker.FirstRun.PolicyStoreState",
                                    1);
  ASSERT_EQ(1u, web_ui_.call_data().size());
  const content::TestWebUI::CallData& first_call = *web_ui_.call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", first_call.function_name());
  EXPECT_EQ("managed-device-disclaimer-updated",
            first_call.arg1()->GetString());
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_FRE_MANAGED_DESCRIPTION),
            first_call.arg2()->GetString());

  // Calling initializeMainView again while JavaScript is still allowed does not
  // recreate the observer.
  InitializeMainView();
  histogram_tester.ExpectTotalCount("ProfilePicker.FirstRun.PolicyStoreState",
                                    1);
  EXPECT_EQ(1u, web_ui_.call_data().size());

  // Disallowing JavaScript resets the observer via OnJavascriptDisallowed(), so
  // a subsequent initializeMainView creates a fresh observer.
  handler_->DisallowJavascript();
  web_ui_.ClearTrackedCalls();

  InitializeMainView();
  histogram_tester.ExpectTotalCount("ProfilePicker.FirstRun.PolicyStoreState",
                                    2);
  ASSERT_EQ(1u, web_ui_.call_data().size());
  const content::TestWebUI::CallData& second_call = *web_ui_.call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", second_call.function_name());
  EXPECT_EQ("managed-device-disclaimer-updated",
            second_call.arg1()->GetString());
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_FRE_MANAGED_DESCRIPTION),
            second_call.arg2()->GetString());
}

}  // namespace
