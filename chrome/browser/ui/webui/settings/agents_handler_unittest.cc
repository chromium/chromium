// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/agents_handler.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/ui/webui/settings/agents/mojom/agents.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/models/image_model.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"

namespace settings {

namespace {

using ::testing::IsEmpty;
using ::testing::StartsWith;

class MockAgentsPage : public settings_agents::mojom::AgentsPage {
 public:
  MockAgentsPage() = default;
  ~MockAgentsPage() override = default;

  mojo::PendingRemote<settings_agents::mojom::AgentsPage> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void, OnAgentsChanged, (), (override));

 private:
  mojo::Receiver<settings_agents::mojom::AgentsPage> receiver_{this};
};

agents::Agent CreateTestAgent(const std::string& id,
                              const std::u16string& title,
                              bool with_image_icon) {
  agents::Agent agent(id);
  agent.title = title;
  if (with_image_icon) {
    agent.icon = ui::ImageModel::FromImage(gfx::test::CreateImage(16, 16));
  }
  return agent;
}

}  // namespace

class AgentsHandlerTest : public testing::Test {
 public:
  AgentsHandlerTest() { feature_list_.InitAndEnableFeature(features::kAgents); }

  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    handler_ = std::make_unique<AgentsHandler>(
        handler_remote_.BindNewPipeAndPassReceiver(),
        mock_page_.BindAndGetRemote(), profile_.get(), &web_ui_);
  }

  std::vector<settings_agents::mojom::AgentInfoPtr> GetAgents() {
    base::test::TestFuture<std::vector<settings_agents::mojom::AgentInfoPtr>>
        future;
    handler_remote_->GetAgents(future.GetCallback());
    return future.Take();
  }

  agents::AgentService* GetAgentService() {
    return agents::AgentServiceFactory::GetForProfile(profile_.get());
  }

  MockAgentsPage& mock_page() { return mock_page_; }

 protected:
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  content::TestWebUI web_ui_;
  testing::StrictMock<MockAgentsPage> mock_page_;
  mojo::Remote<settings_agents::mojom::AgentsHandler> handler_remote_;
  std::unique_ptr<AgentsHandler> handler_;
};

TEST_F(AgentsHandlerTest, GetAgentsReturnsEmptyWhenNoAgentsInstalled) {
  EXPECT_THAT(GetAgents(), IsEmpty());
}

TEST_F(AgentsHandlerTest, GetAgentsReturnsInstalledAgentsAndIcons) {
  std::vector<agents::Agent> agents;
  agents.push_back(CreateTestAgent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", u"Alpha",
                                   /*with_image_icon=*/true));
  agents.push_back(CreateTestAgent("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", u"Beta",
                                   /*with_image_icon=*/false));
  // Expect the change notification before fetching via GetAgents().
  EXPECT_CALL(mock_page(), OnAgentsChanged());
  GetAgentService()->SetAgentsForTesting(std::move(agents));
  mock_page().FlushForTesting();

  std::vector<settings_agents::mojom::AgentInfoPtr> result = GetAgents();
  ASSERT_EQ(result.size(), 2U);

  EXPECT_EQ(result[0]->id, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  EXPECT_EQ(result[0]->title, "Alpha");
  ASSERT_TRUE(result[0]->icon_url.has_value());
  EXPECT_THAT(result[0]->icon_url->spec(),
              StartsWith("data:image/png;base64,"));

  EXPECT_EQ(result[1]->id, "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
  EXPECT_EQ(result[1]->title, "Beta");
  EXPECT_FALSE(result[1]->icon_url.has_value());
}

TEST_F(AgentsHandlerTest, AgentsChangedNotifiesPageAndDeduplicatesUpdates) {
  EXPECT_THAT(GetAgents(), IsEmpty());

  // Adding an agent notifies the page.
  EXPECT_CALL(mock_page(), OnAgentsChanged());
  std::vector<agents::Agent> agents;
  agents.push_back(CreateTestAgent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", u"Alpha",
                                   /*with_image_icon=*/false));
  GetAgentService()->SetAgentsForTesting(std::move(agents));
  mock_page().FlushForTesting();
  std::vector<settings_agents::mojom::AgentInfoPtr> result = GetAgents();
  ASSERT_EQ(result.size(), 1U);
  EXPECT_EQ(result[0]->title, "Alpha");
  EXPECT_FALSE(result[0]->icon_url.has_value());

  // Unrelated conversation updates do not trigger redundant notifications.
  agents::Agent::Conversation conversation;
  conversation.id = "conv-1";
  conversation.title = u"Trip";
  ASSERT_TRUE(GetAgentService()->SetConversations(
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", {std::move(conversation)}));
  mock_page().FlushForTesting();

  // Loading an icon on an existing agent (same id and title) triggers a
  // notification and GetAgents() returns the encoded icon data URL.
  EXPECT_CALL(mock_page(), OnAgentsChanged());
  std::vector<agents::Agent> icon_loaded_agents;
  icon_loaded_agents.push_back(CreateTestAgent(
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", u"Alpha", /*with_image_icon=*/true));
  GetAgentService()->SetAgentsForTesting(std::move(icon_loaded_agents));
  mock_page().FlushForTesting();
  result = GetAgents();
  ASSERT_EQ(result.size(), 1U);
  ASSERT_TRUE(result[0]->icon_url.has_value());
  EXPECT_THAT(result[0]->icon_url->spec(),
              StartsWith("data:image/png;base64,"));

  // Unrelated conversation updates after an image icon is loaded also do not
  // trigger redundant notifications (confirming `icon_generation_id` stays
  // stable).
  agents::Agent::Conversation second_conversation;
  second_conversation.id = "conv-2";
  second_conversation.title = u"Budget";
  ASSERT_TRUE(GetAgentService()->SetConversations(
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", {std::move(second_conversation)}));
  mock_page().FlushForTesting();
}

TEST_F(AgentsHandlerTest, GetAgentsUsesDeviceScaleFactorForIcon) {
  class ScaledTestWebUI : public content::TestWebUI {
   public:
    float GetDeviceScaleFactor() override { return 2.0f; }
  };

  SkBitmap bitmap_1x;
  bitmap_1x.allocN32Pixels(16, 16);
  bitmap_1x.eraseColor(SK_ColorRED);

  SkBitmap bitmap_2x;
  bitmap_2x.allocN32Pixels(32, 32);
  bitmap_2x.eraseColor(SK_ColorBLUE);

  gfx::ImageSkia image_skia;
  image_skia.AddRepresentation(gfx::ImageSkiaRep(bitmap_1x, 1.0f));
  image_skia.AddRepresentation(gfx::ImageSkiaRep(bitmap_2x, 2.0f));

  agents::Agent agent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  agent.title = u"Alpha";
  agent.icon = ui::ImageModel::FromImage(gfx::Image(image_skia));
  std::vector<agents::Agent> agents;
  agents.push_back(std::move(agent));
  EXPECT_CALL(mock_page(), OnAgentsChanged());
  GetAgentService()->SetAgentsForTesting(std::move(agents));
  mock_page().FlushForTesting();

  ScaledTestWebUI scaled_web_ui;
  testing::NiceMock<MockAgentsPage> scaled_page;
  mojo::Remote<settings_agents::mojom::AgentsHandler> scaled_remote;
  AgentsHandler scaled_handler(scaled_remote.BindNewPipeAndPassReceiver(),
                               scaled_page.BindAndGetRemote(), profile_.get(),
                               &scaled_web_ui);

  base::test::TestFuture<std::vector<settings_agents::mojom::AgentInfoPtr>>
      future;
  scaled_remote->GetAgents(future.GetCallback());
  std::vector<settings_agents::mojom::AgentInfoPtr> result = future.Take();
  ASSERT_EQ(result.size(), 1U);
  EXPECT_EQ(result[0]->icon_url, GURL(webui::GetBitmapDataUrl(bitmap_2x)));
}

TEST_F(AgentsHandlerTest, DisconnectHandlerRunsWhenRemoteDisconnects) {
  base::test::TestFuture<void> disconnected;
  handler_->SetDisconnectHandler(disconnected.GetCallback());
  handler_remote_.reset();
  EXPECT_TRUE(disconnected.Wait());
}

TEST(AgentsHandlerFeatureDisabledTest, ReturnsEmptyWhenServiceUnavailable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAgents);
  content::BrowserTaskEnvironment task_environment;

  TestingProfile profile;
  content::TestWebUI web_ui;
  testing::StrictMock<MockAgentsPage> mock_page;
  mojo::Remote<settings_agents::mojom::AgentsHandler> handler_remote;
  AgentsHandler handler(handler_remote.BindNewPipeAndPassReceiver(),
                        mock_page.BindAndGetRemote(), &profile, &web_ui);

  base::test::TestFuture<std::vector<settings_agents::mojom::AgentInfoPtr>>
      future;
  handler_remote->GetAgents(future.GetCallback());
  EXPECT_THAT(future.Take(), IsEmpty());
}

}  // namespace settings
