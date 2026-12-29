// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/agents_handler.h"

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_capabilities.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/ui/webui/settings/agents/mojom/agents.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_ui.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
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
#include "url/origin.h"

namespace settings {

namespace {

using ::testing::AtLeast;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Pair;
using ::testing::StartsWith;
using ::testing::UnorderedElementsAre;

class MockAgentsPage : public settings_agents::mojom::AgentsPage {
 public:
  MockAgentsPage() = default;
  ~MockAgentsPage() override = default;

  mojo::PendingRemote<settings_agents::mojom::AgentsPage> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void, OnAgentsChanged, (), (override));
  MOCK_METHOD(void, OnOriginListsChanged, (), (override));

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
  AgentsHandlerTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, extensions_features::kApiAgent}, {});
  }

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

  void SetTabAccessAllowed(const std::string& agent_id, bool allowed) {
    base::test::TestFuture<void> future;
    handler_remote_->SetTabAccessAllowed(agent_id, allowed,
                                         future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  void SetAgentPinned(const std::string& agent_id, bool pinned) {
    base::test::TestFuture<void> future;
    handler_remote_->SetAgentPinned(agent_id, pinned, future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  bool HasTabAccess(const std::string& extension_id) {
    return agents::HasCapability(profile_.get(), extension_id,
                                 agents::Capability::kTabs);
  }

  // Loads an extension, which `AgentService` picks up if it's an agent.
  scoped_refptr<const extensions::Extension> LoadExtension(
      const std::string& name,
      bool is_agent) {
    extensions::ExtensionBuilder builder(name);
    if (is_agent) {
      builder.SetManifestKey("agent", base::DictValue());
    }
    scoped_refptr<const extensions::Extension> extension = builder.Build();
    auto* registry = extensions::ExtensionRegistry::Get(profile_.get());
    registry->AddEnabled(extension);
    registry->TriggerOnLoaded(extension.get());
    return extension;
  }

  settings_agents::mojom::OriginListsPtr GetOriginLists() {
    base::test::TestFuture<settings_agents::mojom::OriginListsPtr> future;
    handler_remote_->GetOriginLists(future.GetCallback());
    return future.Take();
  }

  bool AddAlwaysAllowedOrigin(const std::string& origin) {
    base::test::TestFuture<bool> future;
    handler_remote_->AddAlwaysAllowedOrigin(origin, future.GetCallback());
    return future.Take();
  }

  void RemoveAlwaysAllowedOrigin(const url::Origin& origin) {
    base::test::TestFuture<void> future;
    handler_remote_->RemoveAlwaysAllowedOrigin(origin, future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  bool AddAlwaysDisallowedOrigin(const std::string& origin) {
    base::test::TestFuture<bool> future;
    handler_remote_->AddAlwaysDisallowedOrigin(origin, future.GetCallback());
    return future.Take();
  }

  void RemoveAlwaysDisallowedOrigin(const url::Origin& origin) {
    base::test::TestFuture<void> future;
    handler_remote_->RemoveAlwaysDisallowedOrigin(origin, future.GetCallback());
    ASSERT_TRUE(future.Wait());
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

TEST_F(AgentsHandlerTest, SetTabAccessAllowedOnlyAffectsThatAgent) {
  EXPECT_CALL(mock_page(), OnAgentsChanged()).Times(2);
  const std::string agent_id = LoadExtension("Alpha", /*is_agent=*/true)->id();
  const std::string other_id = LoadExtension("Beta", /*is_agent=*/true)->id();
  mock_page().FlushForTesting();

  auto get_tab_access = [this] {
    std::map<std::string, bool> tab_access;
    for (const auto& agent : GetAgents()) {
      tab_access[agent->id] = agent->tab_access_allowed;
    }
    return tab_access;
  };
  EXPECT_THAT(get_tab_access(),
              UnorderedElementsAre(Pair(agent_id, true), Pair(other_id, true)));

  EXPECT_CALL(mock_page(), OnAgentsChanged());
  SetTabAccessAllowed(agent_id, false);
  mock_page().FlushForTesting();
  EXPECT_FALSE(HasTabAccess(agent_id));
  EXPECT_TRUE(HasTabAccess(other_id));
  EXPECT_THAT(get_tab_access(), UnorderedElementsAre(Pair(agent_id, false),
                                                     Pair(other_id, true)));

  // Setting the same value again doesn't notify the page.
  SetTabAccessAllowed(agent_id, false);
  mock_page().FlushForTesting();

  EXPECT_CALL(mock_page(), OnAgentsChanged());
  SetTabAccessAllowed(agent_id, true);
  mock_page().FlushForTesting();
  EXPECT_THAT(get_tab_access(),
              UnorderedElementsAre(Pair(agent_id, true), Pair(other_id, true)));
}

// The page can send the ID of an agent that was just removed.
TEST_F(AgentsHandlerTest, SetTabAccessAllowedIgnoresIdsThatAreNotAgents) {
  EXPECT_THAT(GetAgents(), IsEmpty());
  const std::string extension_id =
      LoadExtension("Extension", /*is_agent=*/false)->id();

  SetTabAccessAllowed(extension_id, false);
  SetTabAccessAllowed("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", false);
  SetTabAccessAllowed("not an ID", false);

  EXPECT_TRUE(HasTabAccess(extension_id));
  EXPECT_TRUE(HasTabAccess("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
}

// Tab access can change outside this page, such as in another settings tab.
TEST_F(AgentsHandlerTest, TabAccessChangedElsewhereNotifiesPage) {
  EXPECT_CALL(mock_page(), OnAgentsChanged());
  const std::string agent_id = LoadExtension("Alpha", /*is_agent=*/true)->id();
  mock_page().FlushForTesting();
  ASSERT_EQ(GetAgents().size(), 1U);

  EXPECT_CALL(mock_page(), OnAgentsChanged());
  agents::SetCapability(profile_.get(), agent_id, agents::Capability::kTabs,
                        false);
  mock_page().FlushForTesting();

  // Other extension prefs don't notify the page.
  extensions::ExtensionPrefs::Get(profile_.get())
      ->UpdateExtensionPref(agent_id, "unrelated", base::Value(true));
  mock_page().FlushForTesting();
}

TEST_F(AgentsHandlerTest, SetAgentPinnedOnlyAffectsThatAgent) {
  EXPECT_CALL(mock_page(), OnAgentsChanged()).Times(2);
  const std::string agent_id = LoadExtension("Alpha", /*is_agent=*/true)->id();
  const std::string other_id = LoadExtension("Beta", /*is_agent=*/true)->id();
  mock_page().FlushForTesting();

  auto get_pinned = [this] {
    std::map<std::string, bool> pinned;
    for (const auto& agent : GetAgents()) {
      pinned[agent->id] = agent->pinned;
    }
    return pinned;
  };
  EXPECT_THAT(get_pinned(),
              UnorderedElementsAre(Pair(agent_id, true), Pair(other_id, true)));

  EXPECT_CALL(mock_page(), OnAgentsChanged());
  SetAgentPinned(agent_id, false);
  mock_page().FlushForTesting();
  EXPECT_FALSE(agents::prefs::IsAgentPinned(profile_->GetPrefs(), agent_id));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(profile_->GetPrefs(), other_id));
  EXPECT_THAT(get_pinned(), UnorderedElementsAre(Pair(agent_id, false),
                                                 Pair(other_id, true)));

  // Setting the same value again doesn't notify the page.
  SetAgentPinned(agent_id, false);
  mock_page().FlushForTesting();

  EXPECT_CALL(mock_page(), OnAgentsChanged());
  SetAgentPinned(agent_id, true);
  mock_page().FlushForTesting();
  EXPECT_THAT(get_pinned(),
              UnorderedElementsAre(Pair(agent_id, true), Pair(other_id, true)));
}

TEST_F(AgentsHandlerTest, SetAgentPinnedIgnoresIdsThatAreNotAgents) {
  EXPECT_THAT(GetAgents(), IsEmpty());
  const std::string extension_id =
      LoadExtension("Extension", /*is_agent=*/false)->id();

  SetAgentPinned(extension_id, false);
  SetAgentPinned("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", false);
  SetAgentPinned("not an ID", false);
  SetAgentPinned("", false);

  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetList(agents::prefs::kAgentsUnpinnedExtensionIds)
                  .empty());
}

TEST_F(AgentsHandlerTest, PinnedChangedElsewhereNotifiesPage) {
  EXPECT_CALL(mock_page(), OnAgentsChanged());
  const std::string agent_id = LoadExtension("Alpha", /*is_agent=*/true)->id();
  mock_page().FlushForTesting();
  ASSERT_EQ(GetAgents().size(), 1U);

  EXPECT_CALL(mock_page(), OnAgentsChanged());
  agents::prefs::SetAgentPinned(profile_->GetPrefs(), agent_id, false);
  mock_page().FlushForTesting();

  // Changes for IDs that aren't enabled agents don't notify the page.
  agents::prefs::SetAgentPinned(profile_->GetPrefs(),
                                "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", false);
  mock_page().FlushForTesting();
}

TEST_F(AgentsHandlerTest, DisconnectHandlerRunsWhenRemoteDisconnects) {
  base::test::TestFuture<void> disconnected;
  handler_->SetDisconnectHandler(disconnected.GetCallback());
  handler_remote_.reset();
  EXPECT_TRUE(disconnected.Wait());
}

TEST_F(AgentsHandlerTest, OriginListsAddMoveRemoveAndValidate) {
  settings_agents::mojom::OriginListsPtr lists = GetOriginLists();
  EXPECT_THAT(lists->always_allowed, IsEmpty());
  EXPECT_THAT(lists->always_disallowed, IsEmpty());

  // Invalid inputs are rejected without notifying the page.
  EXPECT_FALSE(AddAlwaysAllowedOrigin("not-a-site"));
  EXPECT_FALSE(AddAlwaysAllowedOrigin("chrome://settings"));
  EXPECT_FALSE(AddAlwaysDisallowedOrigin("javascript:alert(1)"));
  mock_page().FlushForTesting();

  const url::Origin example_origin =
      url::Origin::Create(GURL("https://example.com"));
  const url::Origin localhost_origin =
      url::Origin::Create(GURL("http://localhost:8080"));

  // Adding a valid origin normalizes it and notifies the page.
  EXPECT_CALL(mock_page(), OnOriginListsChanged());
  EXPECT_TRUE(AddAlwaysAllowedOrigin("example.com/some/path"));
  mock_page().FlushForTesting();
  lists = GetOriginLists();
  EXPECT_THAT(lists->always_allowed, ElementsAre(example_origin));
  EXPECT_THAT(lists->always_disallowed, IsEmpty());

  // Moving an origin to always-disallowed removes it from always-allowed.
  EXPECT_CALL(mock_page(), OnOriginListsChanged()).Times(AtLeast(1));
  EXPECT_TRUE(AddAlwaysDisallowedOrigin("https://example.com"));
  mock_page().FlushForTesting();
  lists = GetOriginLists();
  EXPECT_THAT(lists->always_allowed, IsEmpty());
  EXPECT_THAT(lists->always_disallowed, ElementsAre(example_origin));

  // Adding a second origin to always-allowed and removing from disallowed.
  EXPECT_CALL(mock_page(), OnOriginListsChanged());
  EXPECT_TRUE(AddAlwaysAllowedOrigin("http://localhost:8080"));
  mock_page().FlushForTesting();

  // Opaque / non-HTTP(S) remove requests are ignored without notifying.
  RemoveAlwaysAllowedOrigin(url::Origin());
  RemoveAlwaysDisallowedOrigin(url::Origin::Create(GURL("chrome://settings")));
  mock_page().FlushForTesting();

  EXPECT_CALL(mock_page(), OnOriginListsChanged());
  RemoveAlwaysDisallowedOrigin(example_origin);
  mock_page().FlushForTesting();

  lists = GetOriginLists();
  EXPECT_THAT(lists->always_allowed, ElementsAre(localhost_origin));
  EXPECT_THAT(lists->always_disallowed, IsEmpty());

  EXPECT_CALL(mock_page(), OnOriginListsChanged());
  RemoveAlwaysAllowedOrigin(localhost_origin);
  mock_page().FlushForTesting();

  lists = GetOriginLists();
  EXPECT_THAT(lists->always_allowed, IsEmpty());
  EXPECT_THAT(lists->always_disallowed, IsEmpty());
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

  base::test::TestFuture<void> pin_future;
  handler_remote->SetAgentPinned("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", false,
                                 pin_future.GetCallback());
  ASSERT_TRUE(pin_future.Wait());
  EXPECT_TRUE(agents::prefs::IsAgentPinned(profile.GetPrefs(),
                                           "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
}

}  // namespace settings
