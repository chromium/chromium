// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agents_flyout/agents_flyout_page_handler.h"

#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/common/extension_id.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using MojoStatus = agents_flyout::mojom::ConversationStatus;

// Returns a page remote whose receiver is dropped, for tests that don't check
// what is pushed to the page.
mojo::PendingRemote<agents_flyout::mojom::Page> CreateUnusedPage() {
  mojo::PendingRemote<agents_flyout::mojom::Page> page;
  std::ignore = page.InitWithNewPipeAndPassReceiver();
  return page;
}

// Records the agents pushed to the page.
class FakePage : public agents_flyout::mojom::Page {
 public:
  mojo::PendingRemote<agents_flyout::mojom::Page> BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  // agents_flyout::mojom::Page:
  void OnAgentsChanged(
      std::vector<agents_flyout::mojom::AgentPtr> agents) override {
    ++on_agents_changed_count_;
    last_agents_ = std::move(agents);
  }

  int on_agents_changed_count() const { return on_agents_changed_count_; }
  const std::vector<agents_flyout::mojom::AgentPtr>& last_agents() const {
    return last_agents_;
  }

 private:
  mojo::Receiver<agents_flyout::mojom::Page> receiver_{this};
  int on_agents_changed_count_ = 0;
  std::vector<agents_flyout::mojom::AgentPtr> last_agents_;
};

class AgentsFlyoutPageHandlerTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(AgentsFlyoutPageHandlerTest, ReturnsNoAgentsWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAgents);
  TestingProfile profile;

  mojo::Remote<agents_flyout::mojom::PageHandler> remote;
  AgentsFlyoutPageHandler handler(CreateUnusedPage(),
                                  remote.BindNewPipeAndPassReceiver(), profile,
                                  base::DoNothing(), base::DoNothing());

  base::test::TestFuture<std::vector<agents_flyout::mojom::AgentPtr>> future;
  remote->GetAgents(future.GetCallback());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(AgentsFlyoutPageHandlerTest, ShowUIRunsCallback) {
  TestingProfile profile;
  base::MockCallback<base::RepeatingClosure> show_ui;

  mojo::Remote<agents_flyout::mojom::PageHandler> remote;
  AgentsFlyoutPageHandler handler(CreateUnusedPage(),
                                  remote.BindNewPipeAndPassReceiver(), profile,
                                  show_ui.Get(), base::DoNothing());

  EXPECT_CALL(show_ui, Run());
  remote->ShowUI();
  remote.FlushForTesting();
}

class AgentsFlyoutPageHandlerPageTest : public AgentsFlyoutPageHandlerTest {
 protected:
  static constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

  AgentsFlyoutPageHandlerPageTest() {
    feature_list_.InitAndEnableFeature(features::kAgents);
    profile_ = std::make_unique<TestingProfile>();
    handler_ = std::make_unique<AgentsFlyoutPageHandler>(
        page_.BindNewPipeAndPassRemote(), remote_.BindNewPipeAndPassReceiver(),
        *profile_, base::DoNothing(), base::DoNothing());
  }

  agents::AgentService* service() {
    return agents::AgentServiceFactory::GetForProfile(profile_.get());
  }

  void SetAgent() {
    std::vector<agents::Agent> agents;
    agents.emplace_back(kExtensionId);
    service()->SetAgentsForTesting(std::move(agents));
  }

  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<TestingProfile> profile_;
  FakePage page_;
  mojo::Remote<agents_flyout::mojom::PageHandler> remote_;
  std::unique_ptr<AgentsFlyoutPageHandler> handler_;
};

TEST_F(AgentsFlyoutPageHandlerPageTest, DoesNotPushAgentsBeforeChange) {
  page_.FlushForTesting();
  EXPECT_EQ(0, page_.on_agents_changed_count());
}

TEST_F(AgentsFlyoutPageHandlerPageTest, PushesAgentsWhenAgentsChange) {
  SetAgent();
  page_.FlushForTesting();
  ASSERT_EQ(1u, page_.last_agents().size());
  EXPECT_EQ(kExtensionId, page_.last_agents()[0]->extension_id);
}

TEST_F(AgentsFlyoutPageHandlerPageTest, PushesUpdatedNotifications) {
  SetAgent();
  page_.FlushForTesting();
  const int count = page_.on_agents_changed_count();

  agents::AgentNotificationManager* manager =
      service()->GetNotificationManager();
  ASSERT_NE(nullptr, manager);
  agents::AgentNotificationContent content;
  content.id = "notif-1";
  content.title = u"Task complete";
  content.body = u"Summary ready";
  content.type = agents::AgentNotificationIndicatorType::kDone;
  ASSERT_TRUE(manager->Deliver(kExtensionId, std::move(content)).has_value());

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return page_.on_agents_changed_count() == count + 1; }));
  ASSERT_EQ(1u, page_.last_agents().size());
  ASSERT_EQ(1u, page_.last_agents()[0]->notifications.size());
  EXPECT_EQ("notif-1", page_.last_agents()[0]->notifications[0]->id);
  EXPECT_EQ("Task complete", page_.last_agents()[0]->notifications[0]->title);
  EXPECT_EQ("Summary ready", page_.last_agents()[0]->notifications[0]->body);
  EXPECT_EQ(MojoStatus::kFinished,
            page_.last_agents()[0]->notifications[0]->status);

  ASSERT_TRUE(manager->RemoveDelivered(kExtensionId, {"notif-1"}));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return page_.on_agents_changed_count() == count + 2; }));
  ASSERT_EQ(1u, page_.last_agents().size());
  EXPECT_TRUE(page_.last_agents()[0]->notifications.empty());
}

// Records click callbacks dispatched through `AgentNotificationManager` for
// verification in page handler tests.
class TestNotificationObserver
    : public agents::AgentNotificationManager::Observer {
 public:
  void OnNotificationClicked(const extensions::ExtensionId& extension_id,
                             const std::string& notification_id) override {
    clicked.emplace_back(extension_id, notification_id);
  }

  std::vector<std::pair<extensions::ExtensionId, std::string>> clicked;
};

class AgentsFlyoutPageHandlerActionTest : public AgentsFlyoutPageHandlerTest {
 protected:
  static constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

  AgentsFlyoutPageHandlerActionTest() {
    feature_list_.InitAndEnableFeature(features::kAgents);
    profile_ = std::make_unique<TestingProfile>();
    std::vector<agents::Agent> agents;
    agents.emplace_back(kExtensionId);
    service()->SetAgentsForTesting(std::move(agents));

    handler_ = std::make_unique<AgentsFlyoutPageHandler>(
        CreateUnusedPage(), remote_.BindNewPipeAndPassReceiver(), *profile_,
        base::DoNothing(), close_ui_.Get());
  }

  agents::AgentService* service() {
    return agents::AgentServiceFactory::GetForProfile(profile_.get());
  }

  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<TestingProfile> profile_;
  base::MockCallback<base::RepeatingClosure> close_ui_;
  mojo::Remote<agents_flyout::mojom::PageHandler> remote_;
  std::unique_ptr<AgentsFlyoutPageHandler> handler_;
};

TEST_F(AgentsFlyoutPageHandlerActionTest,
       ConvertsAndClicksDeliveredNotifications) {
  agents::AgentNotificationManager* manager =
      service()->GetNotificationManager();
  ASSERT_NE(nullptr, manager);
  TestNotificationObserver notif_observer;
  base::ScopedObservation<agents::AgentNotificationManager,
                          agents::AgentNotificationManager::Observer>
      notif_obs(&notif_observer);
  notif_obs.Observe(manager);

  agents::AgentNotificationContent content;
  content.id = "notif-1";
  content.title = u"Task complete";
  content.body = u"Summary ready";
  content.type = agents::AgentNotificationIndicatorType::kNeedsAttention;
  ASSERT_TRUE(manager->Deliver(kExtensionId, std::move(content)).has_value());

  agents::AgentNotificationContent typeless;
  typeless.id = "notif-2";
  typeless.title = u"Flight delayed";
  ASSERT_TRUE(manager->Deliver(kExtensionId, std::move(typeless)).has_value());

  base::test::TestFuture<std::vector<agents_flyout::mojom::AgentPtr>> future;
  remote_->GetAgents(future.GetCallback());
  const std::vector<agents_flyout::mojom::AgentPtr>& result = future.Get();
  ASSERT_EQ(1u, result.size());
  ASSERT_EQ(2u, result[0]->notifications.size());
  EXPECT_EQ("notif-1", result[0]->notifications[0]->id);
  EXPECT_EQ("Task complete", result[0]->notifications[0]->title);
  EXPECT_EQ("Summary ready", result[0]->notifications[0]->body);
  EXPECT_EQ(MojoStatus::kNeedsHumanInput, result[0]->notifications[0]->status);
  EXPECT_FALSE(result[0]->notifications[0]->timestamp.is_null());
  EXPECT_EQ("notif-2", result[0]->notifications[1]->id);
  EXPECT_EQ("Flight delayed", result[0]->notifications[1]->title);
  EXPECT_FALSE(result[0]->notifications[1]->status.has_value());
  EXPECT_FALSE(result[0]->notifications[1]->timestamp.is_null());

  EXPECT_CALL(close_ui_, Run()).Times(3);
  remote_->ClickNotification(kExtensionId, "notif-1");
  remote_->ClickNotification(kExtensionId, "unknown");
  remote_->ClickNotification("unknown-agent", "notif-1");
  remote_.FlushForTesting();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return notif_observer.clicked.size() == 1u; }));

  ASSERT_EQ(1u, notif_observer.clicked.size());
  EXPECT_EQ(kExtensionId, notif_observer.clicked[0].first);
  EXPECT_EQ("notif-1", notif_observer.clicked[0].second);
  // Clicking a notification relays the event without removing the entry.
  EXPECT_EQ(2u, manager->GetDelivered(kExtensionId).size());
}

TEST_F(AgentsFlyoutPageHandlerActionTest,
       ClickNotificationIgnoresCrossAgentAndMissingIds) {
  constexpr char kOtherExtensionId[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
  std::vector<agents::Agent> agents;
  agents.emplace_back(kExtensionId);
  agents.emplace_back(kOtherExtensionId);
  service()->SetAgentsForTesting(std::move(agents));

  agents::AgentNotificationManager* manager =
      service()->GetNotificationManager();
  ASSERT_NE(nullptr, manager);
  agents::AgentNotificationContent content;
  content.id = "notif-1";
  content.title = u"Task complete";
  ASSERT_TRUE(manager->Deliver(kExtensionId, std::move(content)).has_value());

  TestNotificationObserver notif_observer;
  base::ScopedObservation<agents::AgentNotificationManager,
                          agents::AgentNotificationManager::Observer>
      notif_obs(&notif_observer);
  notif_obs.Observe(manager);

  EXPECT_CALL(close_ui_, Run()).Times(3);
  remote_->ClickNotification(kOtherExtensionId, "notif-1");
  remote_->ClickNotification(kExtensionId, "missing");
  // Dispatch a valid click last so RunUntil waits past the ignored clicks
  // without RunUntilIdle().
  remote_->ClickNotification(kExtensionId, "notif-1");
  remote_.FlushForTesting();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return notif_observer.clicked.size() == 1u; }));
  EXPECT_EQ(kExtensionId, notif_observer.clicked[0].first);
  EXPECT_EQ("notif-1", notif_observer.clicked[0].second);
}

}  // namespace
