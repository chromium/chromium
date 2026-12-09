// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/agents_settings_handler.h"

#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_ui.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace settings {

namespace {

class AgentsSettingsHandlerTest : public testing::Test {
 public:
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    auto handler = std::make_unique<AgentsSettingsHandler>(profile_.get());
    handler_ = handler.get();
    web_ui_.AddMessageHandler(std::move(handler));
  }

  void TearDown() override { handler_ = nullptr; }

 protected:
  base::test::ScopedFeatureList feature_list_{features::kAgents};
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  content::TestWebUI web_ui_;
  raw_ptr<AgentsSettingsHandler> handler_ = nullptr;
};

TEST_F(AgentsSettingsHandlerTest, GetAndSetAutoApprovePermissions) {
  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  EXPECT_FALSE(service->auto_approve_permissions());

  base::ListValue get_args;
  get_args.Append("callback-1");
  web_ui_.HandleReceivedMessage("getAutoApprovePermissions", get_args);

  ASSERT_EQ(1u, web_ui_.call_data().size());
  const content::TestWebUI::CallData& get_call = *web_ui_.call_data().back();
  EXPECT_EQ("cr.webUIResponse", get_call.function_name());
  EXPECT_EQ("callback-1", get_call.arg1()->GetString());
  EXPECT_TRUE(get_call.arg2()->GetBool());
  EXPECT_FALSE(get_call.arg3()->GetBool());

  base::ListValue set_args;
  set_args.Append(true);
  web_ui_.HandleReceivedMessage("setAutoApprovePermissions", set_args);
  EXPECT_TRUE(service->auto_approve_permissions());

  ASSERT_EQ(2u, web_ui_.call_data().size());
  const content::TestWebUI::CallData& event_call = *web_ui_.call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", event_call.function_name());
  EXPECT_EQ("agents-auto-approve-permissions-changed",
            event_call.arg1()->GetString());
  EXPECT_TRUE(event_call.arg2()->GetBool());

  base::ListValue get_args_2;
  get_args_2.Append("callback-2");
  web_ui_.HandleReceivedMessage("getAutoApprovePermissions", get_args_2);

  ASSERT_EQ(3u, web_ui_.call_data().size());
  const content::TestWebUI::CallData& get_call_2 = *web_ui_.call_data().back();
  EXPECT_EQ("callback-2", get_call_2.arg1()->GetString());
  EXPECT_TRUE(get_call_2.arg2()->GetBool());
  EXPECT_TRUE(get_call_2.arg3()->GetBool());
}

TEST_F(AgentsSettingsHandlerTest, DisallowJavascriptStopsNotifications) {
  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  base::ListValue get_args;
  get_args.Append("callback-1");
  web_ui_.HandleReceivedMessage("getAutoApprovePermissions", get_args);
  ASSERT_EQ(1u, web_ui_.call_data().size());

  // Disallowing JavaScript resets observation so updates are not forwarded.
  handler_->DisallowJavascript();
  service->SetAutoApprovePermissions(true);
  EXPECT_EQ(1u, web_ui_.call_data().size());

  // Re-allowing JavaScript re-subscribes to AgentService updates.
  base::ListValue get_args_2;
  get_args_2.Append("callback-2");
  web_ui_.HandleReceivedMessage("getAutoApprovePermissions", get_args_2);
  ASSERT_EQ(2u, web_ui_.call_data().size());
  EXPECT_TRUE(web_ui_.call_data().back()->arg3()->GetBool());

  service->SetAutoApprovePermissions(false);
  ASSERT_EQ(3u, web_ui_.call_data().size());
  const content::TestWebUI::CallData& event_call = *web_ui_.call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", event_call.function_name());
  EXPECT_EQ("agents-auto-approve-permissions-changed",
            event_call.arg1()->GetString());
  EXPECT_FALSE(event_call.arg2()->GetBool());
}

}  // namespace

}  // namespace settings
