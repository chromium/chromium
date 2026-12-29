// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_service.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/map_util.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version_info/channel.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_navigation_review.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_permissions_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/test_extension_system.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/sync/model/string_ordinal.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/uninstall_reason.h"
#include "extensions/browser/unloaded_extension_reason.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/extension_urls.h"
#include "extensions/common/features/feature_channel.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/image_model.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/agents/agent_headless_tab_manager.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#endif

namespace agents {
namespace {

Agent::Conversation::Task MakeSampleTask() {
  Agent::Conversation::Task task;
  task.title = u"Book flights";
  task.description = u"Compare flight prices";
  task.permissions.allowed_read_tabs = {tabs::TabHandle(1)};
  task.permissions.allowed_write_tabs = {tabs::TabHandle(2)};
  task.permissions.allowed_origins = {
      url::Origin::Create(GURL("https://example.com")),
  };
  return task;
}

bool CheckNavigationAllowed(AgentService* service,
                            tabs::TabHandle tab,
                            const GURL& source,
                            const GURL& destination) {
  base::test::TestFuture<bool> future;
  std::string request_id = service->ReviewWriteableTabNavigation(
      tab, source, destination, /*is_redirect=*/false,
      /*is_api_initiated=*/true, future.GetCallback());
  EXPECT_TRUE(request_id.empty());
  // Review decisions are always posted asynchronously, never reentrantly.
  EXPECT_FALSE(future.IsReady());
  return future.Get();
}

class TestObserver : public AgentService::Observer {
 public:
  void OnAgentsChanged() override { ++change_count_; }

  int change_count() const { return change_count_; }

 private:
  int change_count_ = 0;
};

// Records conversation status changes and the order of notifications.
class StatusChangeObserver : public AgentService::Observer {
 public:
  using StatusChange = std::
      tuple<extensions::ExtensionId, std::string, Agent::Conversation::Status>;

  explicit StatusChangeObserver(AgentService& service) {
    observation_.Observe(&service);
  }

  void OnAgentsChanged() override { events_.push_back("changed"); }
  void OnConversationStatusChanged(
      const extensions::ExtensionId& extension_id,
      const std::string& conversation_id,
      Agent::Conversation::Status status) override {
    events_.push_back("status");
    status_changes_.emplace_back(extension_id, conversation_id, status);
  }

  const std::vector<StatusChange>& status_changes() const {
    return status_changes_;
  }
  const std::vector<std::string>& events() const { return events_; }

 private:
  std::vector<StatusChange> status_changes_;
  std::vector<std::string> events_;
  base::ScopedObservation<AgentService, AgentService::Observer> observation_{
      this};
};

// Shuts down the service from the first notification of the given kind.
class ShutdownObserver : public StatusChangeObserver {
 public:
  enum class ShutdownOn { kAgentsChanged, kConversationStatusChanged };

  ShutdownObserver(AgentService& service, ShutdownOn shutdown_on)
      : StatusChangeObserver(service),
        service_(service),
        shutdown_on_(shutdown_on) {}

  void OnAgentsChanged() override {
    StatusChangeObserver::OnAgentsChanged();
    MaybeShutdown(ShutdownOn::kAgentsChanged);
  }
  void OnConversationStatusChanged(
      const extensions::ExtensionId& extension_id,
      const std::string& conversation_id,
      Agent::Conversation::Status status) override {
    StatusChangeObserver::OnConversationStatusChanged(extension_id,
                                                      conversation_id, status);
    MaybeShutdown(ShutdownOn::kConversationStatusChanged);
  }

 private:
  void MaybeShutdown(ShutdownOn notification) {
    if (notification == shutdown_on_ && !shut_down_) {
      shut_down_ = true;
      static_cast<KeyedService&>(*service_).Shutdown();
    }
  }

  const raw_ref<AgentService> service_;
  const ShutdownOn shutdown_on_;
  bool shut_down_ = false;
};

class AgentServiceTest : public testing::Test {
 protected:
  AgentServiceTest()
      : AgentServiceTest({features::kAgents, extensions_features::kApiAgent}) {}
  explicit AgentServiceTest(
      const std::vector<base::test::FeatureRef>& enabled_features) {
    feature_list_.InitWithFeatures(enabled_features, {});
  }

  void LoadExtension(
      const scoped_refptr<const extensions::Extension>& extension) {
    auto* registry = extensions::ExtensionRegistry::Get(&profile_);
    registry->AddEnabled(extension);
    registry->TriggerOnLoaded(extension.get());
  }

  void UnloadExtension(
      const scoped_refptr<const extensions::Extension>& extension) {
    auto* registry = extensions::ExtensionRegistry::Get(&profile_);
    registry->RemoveEnabled(extension->id());
    registry->TriggerOnUnloaded(extension.get(),
                                extensions::UnloadedExtensionReason::DISABLE);
  }

  extensions::ExtensionId LoadAgentWithConversations(
      AgentService* service,
      std::vector<std::string> conversation_ids,
      const std::string& name = "Test Agent") {
    scoped_refptr<const extensions::Extension> extension =
        extensions::ExtensionBuilder(name)
            .SetManifestKey("agent", base::DictValue())
            .Build();
    LoadExtension(extension);
    std::vector<Agent::Conversation> conversations;
    conversations.reserve(conversation_ids.size());
    for (std::string& id : conversation_ids) {
      Agent::Conversation conversation;
      conversation.id = std::move(id);
      conversations.push_back(std::move(conversation));
    }
    EXPECT_TRUE(
        service->SetConversations(extension->id(), std::move(conversations)));
    return extension->id();
  }

  static Agent::Conversation MakeConversation(
      std::string id,
      Agent::Conversation::Status status,
      int64_t last_activity_ms = 0) {
    Agent::Conversation conversation;
    conversation.id = std::move(id);
    conversation.status = status;
    conversation.last_activity_time =
        base::Time::FromMillisecondsSinceUnixEpoch(last_activity_ms);
    return conversation;
  }

  static Agent::Conversation::Task MakeTask(
      base::flat_set<tabs::TabHandle> write_tabs,
      base::flat_set<tabs::TabHandle> read_tabs = {}) {
    Agent::Conversation::Task task;
    task.title = u"Task";
    task.permissions.allowed_write_tabs = std::move(write_tabs);
    task.permissions.allowed_read_tabs = std::move(read_tabs);
    return task;
  }

  void WaitForPendingIconLoads() {
    // Wait for the ThreadPool image load and its UI-thread reply to finish.
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  std::optional<NavigableInfo> ResolveNavigable(
      std::string_view navigable_id) const {
    const NavigableInfo* info = base::FindOrNull(navigables_, navigable_id);
    return info ? std::optional<NavigableInfo>(*info) : std::nullopt;
  }

  AgentPermissionsManager* RegisterAndAttachSession(
      AgentService* service,
      const extensions::ExtensionId& id,
      std::string_view session_id,
      std::string_view conversation_id) {
    AgentPermissionsManager* manager = service->GetPermissionsManager(id);
    EXPECT_NE(nullptr, manager);
    if (manager) {
      EXPECT_TRUE(manager->RegisterSession(
          session_id, base::BindRepeating(&AgentServiceTest::ResolveNavigable,
                                          base::Unretained(this))));
      EXPECT_TRUE(manager->AttachSession(session_id, conversation_id));
    }
    return manager;
  }

  RequestAccessResult RequestAccess(AgentPermissionsManager* manager,
                                    std::string_view session_id,
                                    const NavigableAccessLevels& navigables) {
    base::test::TestFuture<RequestAccessResult> future;
    manager->RequestAccess(session_id, navigables, future.GetCallback());
    return future.Take();
  }

  base::test::ScopedFeatureList feature_list_;
  // Verify the `agent` manifest key works on the stable channel.
  extensions::ScopedCurrentChannel current_channel_{
      version_info::Channel::STABLE};
  content::BrowserTaskEnvironment task_environment_;
  // Declared before `profile_` so `navigables_` outlives `AgentService` and its
  // `AgentPermissionsManager`s, whose resolvers read it.
  base::flat_map<std::string, NavigableInfo> navigables_;
  TestingProfile profile_;
};

TEST(AgentServiceFactoryTest, FactoryReturnsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAgents);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  EXPECT_EQ(nullptr, AgentServiceFactory::GetForProfile(&profile));
}

TEST_F(AgentServiceTest, FactoryReturnsServiceWhenFeatureEnabled) {
  EXPECT_NE(nullptr, AgentServiceFactory::GetForProfile(&profile_));
}

TEST_F(AgentServiceTest, AgentDefaultsToPlaceholderIcon) {
  Agent agent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  EXPECT_EQ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", agent.extension_id);
  EXPECT_EQ(Agent::GetPlaceholderIcon(), agent.icon);
  EXPECT_TRUE(agent.title.empty());
  EXPECT_FALSE(agent.website_url.is_valid());
  EXPECT_TRUE(agent.conversations.empty());
  EXPECT_TRUE(agent.shortcuts.empty());
}

TEST_F(AgentServiceTest, PopulatesFromEnabledAgentExtensions) {
  auto* registry = extensions::ExtensionRegistry::Get(&profile_);

  scoped_refptr<const extensions::Extension> detailed_agent =
      extensions::ExtensionBuilder("Full Agent Name")
          .SetManifestKey("agent", base::DictValue().Set(
                                       "homepage_url", "https://example.com/"))
          .SetManifestKey("short_name", "Short Agent")
          .Build();
  // Set a top-level homepage_url and a Web Store update_url to check
  // website_url does not fall back to them when agent.homepage_url is omitted.
  scoped_refptr<const extensions::Extension> minimal_agent =
      extensions::ExtensionBuilder("Minimal Agent")
          .SetManifestKey("agent", base::DictValue())
          .SetManifestKey("homepage_url", "https://example.com/")
          .SetManifestKey("update_url",
                          extension_urls::kChromeWebstoreUpdateURL)
          .Build();
  scoped_refptr<const extensions::Extension> disabled_agent =
      extensions::ExtensionBuilder("Disabled Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  scoped_refptr<const extensions::Extension> non_agent =
      extensions::ExtensionBuilder("Regular Extension").Build();

  registry->AddEnabled(detailed_agent);
  registry->AddEnabled(minimal_agent);
  registry->AddDisabled(disabled_agent);
  registry->AddEnabled(non_agent);

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  EXPECT_THAT(service->agents(),
              testing::UnorderedElementsAre(
                  testing::AllOf(testing::Field(&Agent::extension_id,
                                                detailed_agent->id()),
                                 testing::Field(&Agent::title, u"Short Agent"),
                                 testing::Field(&Agent::website_url,
                                                GURL("https://example.com/"))),
                  testing::AllOf(
                      testing::Field(&Agent::extension_id, minimal_agent->id()),
                      testing::Field(&Agent::title, u"Minimal Agent"),
                      testing::Field(&Agent::website_url, GURL()))));
}

TEST_F(AgentServiceTest, WebsiteUrlUsesAgentHomepageUrl) {
  scoped_refptr<const extensions::Extension> relative_agent_homepage =
      extensions::ExtensionBuilder("Relative Agent Homepage")
          .SetManifestKey("agent",
                          base::DictValue().Set("homepage_url", "newtab.html"))
          .Build();
  scoped_refptr<const extensions::Extension> web_agent_homepage =
      extensions::ExtensionBuilder("Web Agent Homepage")
          .SetManifestKey(
              "agent",
              base::DictValue().Set("homepage_url", "https://agent.example/"))
          .Build();
  scoped_refptr<const extensions::Extension> takes_precedence_over_all =
      extensions::ExtensionBuilder("All Homepage Fields")
          .SetManifestKey("agent",
                          base::DictValue().Set("homepage_url", "agent.html"))
          .SetManifestKey("homepage_url", "https://example.com/")
          .SetManifestKey("options_page", "options.html")
          .Build();
  LoadExtension(relative_agent_homepage);
  LoadExtension(web_agent_homepage);
  LoadExtension(takes_precedence_over_all);

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  const Agent* agent = service->GetAgent(relative_agent_homepage->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_EQ(relative_agent_homepage->GetResourceURL("newtab.html"),
            agent->website_url);

  agent = service->GetAgent(web_agent_homepage->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_EQ(GURL("https://agent.example/"), agent->website_url);

  agent = service->GetAgent(takes_precedence_over_all->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_EQ(takes_precedence_over_all->GetResourceURL("agent.html"),
            agent->website_url);
}

TEST_F(AgentServiceTest, WebsiteUrlFallsBackToOptionsPage) {
  scoped_refptr<const extensions::Extension> options_only =
      extensions::ExtensionBuilder("Options Agent")
          .SetManifestKey("agent", base::DictValue())
          .SetManifestKey("options_page", "options.html")
          .Build();
  scoped_refptr<const extensions::Extension> homepage_and_options =
      extensions::ExtensionBuilder("Homepage Agent")
          .SetManifestKey("agent", base::DictValue())
          .SetManifestKey("homepage_url", "https://example.com/")
          .SetManifestKey("options_page", "options.html")
          .Build();
  LoadExtension(options_only);
  LoadExtension(homepage_and_options);

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const Agent* agent = service->GetAgent(options_only->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_EQ(options_only->ResolveExtensionURL("options.html"),
            agent->website_url);
  agent = service->GetAgent(homepage_and_options->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_EQ(homepage_and_options->ResolveExtensionURL("options.html"),
            agent->website_url);
}

TEST_F(AgentServiceTest, UpdatesAndNotifiesOnLoadAndUnload) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  EXPECT_TRUE(service->agents().empty());

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  scoped_refptr<const extensions::Extension> non_agent =
      extensions::ExtensionBuilder("Regular Extension").Build();
  LoadExtension(non_agent);
  EXPECT_TRUE(service->agents().empty());
  EXPECT_EQ(0, observer.change_count());

  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_extension);
  ASSERT_EQ(1u, service->agents().size());
  EXPECT_EQ(agent_extension->id(), service->agents()[0].extension_id);
  EXPECT_EQ(1, observer.change_count());

  UnloadExtension(non_agent);
  ASSERT_EQ(1u, service->agents().size());
  EXPECT_EQ(1, observer.change_count());

  UnloadExtension(agent_extension);
  EXPECT_TRUE(service->agents().empty());
  EXPECT_EQ(2, observer.change_count());
}

TEST_F(AgentServiceTest, IgnoresDuplicateOnExtensionLoaded) {
  auto* registry = extensions::ExtensionRegistry::Get(&profile_);
  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  registry->AddEnabled(agent_extension);

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  ASSERT_EQ(1u, service->agents().size());

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  registry->TriggerOnLoaded(agent_extension.get());
  ASSERT_EQ(1u, service->agents().size());
  EXPECT_EQ(agent_extension->id(), service->agents()[0].extension_id);
  EXPECT_EQ(0, observer.change_count());
}

TEST_F(AgentServiceTest, SortsAgentsByExtensionId) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  // Load the agents out of order.
  for (char c : {'b', 'c', 'a'}) {
    LoadExtension(extensions::ExtensionBuilder("Test Agent")
                      .SetID(std::string(32, c))
                      .SetManifestKey("agent", base::DictValue())
                      .Build());
  }

  EXPECT_THAT(service->agents(),
              testing::ElementsAre(
                  testing::Field(&Agent::extension_id, std::string(32, 'a')),
                  testing::Field(&Agent::extension_id, std::string(32, 'b')),
                  testing::Field(&Agent::extension_id, std::string(32, 'c'))));
}

TEST_F(AgentServiceTest, GetAgent) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  scoped_refptr<const extensions::Extension> non_agent =
      extensions::ExtensionBuilder("Regular Extension").Build();
  LoadExtension(agent_extension);
  LoadExtension(non_agent);

  ASSERT_EQ(1u, service->agents().size());
  EXPECT_EQ(&service->agents()[0], service->GetAgent(agent_extension->id()));
  EXPECT_EQ(nullptr, service->GetAgent(non_agent->id()));
}

TEST_F(AgentServiceTest, GetPermissionsManager) {
  scoped_refptr<const extensions::Extension> first_agent =
      extensions::ExtensionBuilder("First Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  extensions::ExtensionRegistry::Get(&profile_)->AddEnabled(first_agent);

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  EXPECT_EQ(nullptr, service->GetPermissionsManager("unknown-extension-id"));

  AgentPermissionsManager* first_manager =
      service->GetPermissionsManager(first_agent->id());
  ASSERT_NE(nullptr, first_manager);

  scoped_refptr<const extensions::Extension> second_agent =
      extensions::ExtensionBuilder("Second Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  ASSERT_NE(first_agent->id(), second_agent->id());
  LoadExtension(second_agent);

  AgentPermissionsManager* second_manager =
      service->GetPermissionsManager(second_agent->id());
  ASSERT_NE(nullptr, second_manager);
  EXPECT_NE(first_manager, second_manager);
  EXPECT_EQ(first_manager, service->GetPermissionsManager(first_agent->id()));

  UnloadExtension(first_agent);
  EXPECT_EQ(nullptr, service->GetPermissionsManager(first_agent->id()));
  EXPECT_EQ(second_manager, service->GetPermissionsManager(second_agent->id()));
}

TEST_F(AgentServiceTest, PermissionsManagerResolvesOwnAgentConversationsOnly) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_a =
      extensions::ExtensionBuilder("Agent A")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  scoped_refptr<const extensions::Extension> agent_b =
      extensions::ExtensionBuilder("Agent B")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  ASSERT_NE(agent_a->id(), agent_b->id());
  LoadExtension(agent_a);
  LoadExtension(agent_b);

  Agent::Conversation conversation;
  conversation.id = "conv-a";
  ASSERT_TRUE(service->SetConversations(agent_a->id(), {conversation}));

  AgentPermissionsManager* manager_a =
      service->GetPermissionsManager(agent_a->id());
  AgentPermissionsManager* manager_b =
      service->GetPermissionsManager(agent_b->id());
  ASSERT_NE(nullptr, manager_a);
  ASSERT_NE(nullptr, manager_b);

  ASSERT_TRUE(manager_a->RegisterSession("session-a"));
  ASSERT_TRUE(manager_b->RegisterSession("session-b"));

  EXPECT_FALSE(manager_a->AttachSession("session-a", "unknown-conv"));
  EXPECT_TRUE(manager_a->AttachSession("session-a", "conv-a"));
  EXPECT_FALSE(manager_b->AttachSession("session-b", "conv-a"));
}

TEST_F(AgentServiceTest, SetAgentsForTestingUpdatesPermissionsManagers) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  const extensions::ExtensionId id_a(32, 'a');
  const extensions::ExtensionId id_b(32, 'b');
  const extensions::ExtensionId id_c(32, 'c');

  std::vector<Agent> initial;
  initial.emplace_back(id_a);
  initial.emplace_back(id_b);
  service->SetAgentsForTesting(std::move(initial));

  ASSERT_NE(nullptr, service->GetPermissionsManager(id_a));
  AgentPermissionsManager* manager_b = service->GetPermissionsManager(id_b);
  ASSERT_NE(nullptr, manager_b);
  EXPECT_EQ(nullptr, service->GetPermissionsManager(id_c));

  // The manager of an agent that stays in the list keeps its sessions.
  ASSERT_TRUE(manager_b->RegisterSession("session-b"));

  std::vector<Agent> replacement;
  replacement.emplace_back(id_b);
  replacement.emplace_back(id_c);
  service->SetAgentsForTesting(std::move(replacement));

  EXPECT_EQ(nullptr, service->GetPermissionsManager(id_a));
  AgentPermissionsManager* kept_manager_b =
      service->GetPermissionsManager(id_b);
  ASSERT_NE(nullptr, kept_manager_b);
  EXPECT_TRUE(
      kept_manager_b->GetGrantedAccessForTesting("session-b").has_value());
  EXPECT_NE(nullptr, service->GetPermissionsManager(id_c));
}

TEST_F(AgentServiceTest, ShutdownClearsManagersAndDropsPendingAccessCallbacks) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_extension);

  AgentPermissionsManager* manager =
      service->GetPermissionsManager(agent_extension->id());
  ASSERT_NE(nullptr, manager);
  ASSERT_TRUE(manager->RegisterSession("session-1"));

  bool callback_called = false;
  bool callback_destroyed = false;
  AgentPermissionsManager::RequestAccessCallback callback = base::BindOnce(
      [](bool* called, base::ScopedClosureRunner, RequestAccessResult) {
        *called = true;
      },
      &callback_called,
      base::ScopedClosureRunner(base::BindOnce(
          [](bool* destroyed) { *destroyed = true; }, &callback_destroyed)));
  manager->RequestAccess("session-1", {{"nav-1", TabAccessLevel::kRead}},
                         std::move(callback));

  static_cast<KeyedService*>(service)->Shutdown();

  EXPECT_EQ(nullptr, service->GetPermissionsManager(agent_extension->id()));
  EXPECT_TRUE(service->agents().empty());
  ASSERT_TRUE(base::test::RunUntil([&] { return callback_destroyed; }));
  EXPECT_FALSE(callback_called);
}

TEST_F(AgentServiceTest, PermissionsManagerEvaluatesActiveTaskPermissions) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"conv-1"});
  AgentPermissionsManager* manager =
      RegisterAndAttachSession(service, id, "session-1", "conv-1");
  ASSERT_NE(nullptr, manager);

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {tabs::TabHandle(1)};
  ASSERT_TRUE(service->StartTask(id, "conv-1", task));
  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};

  const NavigableAccessLevels requested = {{"nav-1", TabAccessLevel::kWrite}};
  EXPECT_TRUE(RequestAccess(manager, "session-1", requested).approved);

  ASSERT_TRUE(service->StopTask(id, "conv-1"));
  EXPECT_FALSE(RequestAccess(manager, "session-1", requested).approved);
}

TEST_F(AgentServiceTest, PermissionsManagerNotifiedOnTaskShrinkStopAndRemoval) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"conv-1", "conv-2"});
  AgentPermissionsManager* manager =
      RegisterAndAttachSession(service, id, "session-1", "conv-1");
  ASSERT_NE(nullptr, manager);
  ASSERT_EQ(manager,
            RegisterAndAttachSession(service, id, "session-2", "conv-2"));

  navigables_["nav-1"] = {.tab = tabs::TabHandle(1)};
  navigables_["nav-2"] = {.tab = tabs::TabHandle(2)};

  std::vector<std::pair<NavigableAccessLevels, std::optional<std::string>>>
      changes1;
  std::vector<std::pair<NavigableAccessLevels, std::optional<std::string>>>
      changes2;
  manager->SetOnAccessChanged(
      "session-1",
      base::BindRepeating(
          [](std::vector<std::pair<NavigableAccessLevels,
                                   std::optional<std::string>>>* out,
             const NavigableAccessLevels& navigables,
             std::optional<std::string> reason) {
            out->emplace_back(navigables, std::move(reason));
          },
          &changes1));
  manager->SetOnAccessChanged(
      "session-2",
      base::BindRepeating(
          [](std::vector<std::pair<NavigableAccessLevels,
                                   std::optional<std::string>>>* out,
             const NavigableAccessLevels& navigables,
             std::optional<std::string> reason) {
            out->emplace_back(navigables, std::move(reason));
          },
          &changes2));

  Agent::Conversation::Task task1;
  task1.permissions.allowed_write_tabs = {tabs::TabHandle(1)};
  ASSERT_TRUE(service->StartTask(id, "conv-1", task1));
  Agent::Conversation::Task task2;
  task2.permissions.allowed_write_tabs = {tabs::TabHandle(2)};
  ASSERT_TRUE(service->StartTask(id, "conv-2", task2));

  ASSERT_TRUE(
      RequestAccess(manager, "session-1", {{"nav-1", TabAccessLevel::kWrite}})
          .approved);
  ASSERT_TRUE(
      RequestAccess(manager, "session-2", {{"nav-2", TabAccessLevel::kWrite}})
          .approved);

  // Downgrading tab 1 from write to read notifies session-1 asynchronously.
  Agent::Conversation::Permissions read_only;
  read_only.allowed_read_tabs = {tabs::TabHandle(1)};
  ASSERT_TRUE(service->UpdateTaskPermissions(id, "conv-1", read_only));
  EXPECT_TRUE(changes1.empty());
  task_environment_.RunUntilIdle();
  ASSERT_EQ(changes1.size(), 1u);
  EXPECT_EQ(changes1[0].first,
            NavigableAccessLevels({{"nav-1", TabAccessLevel::kRead}}));
  EXPECT_EQ(changes1[0].second, "Task permissions changed.");
  EXPECT_TRUE(changes2.empty());

  // Stopping conv-1's task revokes remaining read access on session-1.
  ASSERT_TRUE(service->StopTask(id, "conv-1"));
  EXPECT_EQ(changes1.size(), 1u);
  task_environment_.RunUntilIdle();
  ASSERT_EQ(changes1.size(), 2u);
  EXPECT_EQ(changes1[1].first,
            NavigableAccessLevels({{"nav-1", TabAccessLevel::kNone}}));
  EXPECT_EQ(changes1[1].second, "The task stopped.");
  EXPECT_TRUE(changes2.empty());

  // A metadata-only SetConversations() update (e.g. title change) or removing
  // an unrelated conversation does not reconcile untouched conversations, even
  // if a previously granted navigable is no longer resolvable (e.g. its tab
  // closed in the meantime).
  navigables_.erase("nav-2");
  Agent::Conversation conv1_kept;
  conv1_kept.id = "conv-1";
  Agent::Conversation conv2_renamed;
  conv2_renamed.id = "conv-2";
  conv2_renamed.title = u"Updated Title";
  ASSERT_TRUE(service->SetConversations(id, {conv1_kept, conv2_renamed}));
  ASSERT_TRUE(service->SetConversations(id, {conv2_renamed}));
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(changes2.empty());

  // Replacing conv-2's active task via SetConversations() reconciles conv-2
  // with the task-changed reason. Restore nav-2 so we specifically verify a
  // write->read permission shrink on task replacement.
  navigables_["nav-2"] = {.tab = tabs::TabHandle(2)};
  Agent::Conversation conv2_replaced = conv2_renamed;
  conv2_replaced.active_task = MakeTask({}, {tabs::TabHandle(2)});
  ASSERT_TRUE(service->SetConversations(id, {conv2_replaced}));
  EXPECT_TRUE(changes2.empty());
  task_environment_.RunUntilIdle();
  ASSERT_EQ(changes2.size(), 1u);
  EXPECT_EQ(changes2[0].first,
            NavigableAccessLevels({{"nav-2", TabAccessLevel::kRead}}));
  EXPECT_EQ(changes2[0].second, "The task changed.");

  // Dropping conv-2 via SetConversations() revokes session-2's remaining access
  // with the conversation-ended reason.
  ASSERT_TRUE(service->SetConversations(id, {}));
  EXPECT_EQ(changes2.size(), 1u);
  task_environment_.RunUntilIdle();
  ASSERT_EQ(changes2.size(), 2u);
  EXPECT_EQ(changes2[1].first,
            NavigableAccessLevels({{"nav-2", TabAccessLevel::kNone}}));
  EXPECT_EQ(changes2[1].second, "The conversation ended.");
}

TEST_F(AgentServiceTest, SetAgentsForTesting) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  std::vector<Agent> agents;
  agents.emplace_back(std::string(32, 'b'));
  agents.emplace_back(std::string(32, 'a'));
  service->SetAgentsForTesting(std::move(agents));

  EXPECT_THAT(service->agents(),
              testing::ElementsAre(
                  testing::Field(&Agent::extension_id, std::string(32, 'a')),
                  testing::Field(&Agent::extension_id, std::string(32, 'b'))));
  EXPECT_EQ(1, observer.change_count());
}

TEST_F(AgentServiceTest, SetConversations) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_extension);

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  EXPECT_FALSE(service->SetConversations("unknown-extension-id", {}));
  EXPECT_EQ(0, observer.change_count());

  Agent::Conversation first;
  first.id = "first";
  first.title = u"First";
  EXPECT_TRUE(service->SetConversations(agent_extension->id(), {first}));
  EXPECT_EQ(1, observer.change_count());
  const Agent* agent = service->GetAgent(agent_extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(agent->conversations,
              testing::ElementsAre(
                  testing::Field(&Agent::Conversation::title, u"First")));

  // Setting the same conversations again succeeds without notifying.
  EXPECT_TRUE(service->SetConversations(agent_extension->id(), {first}));
  EXPECT_EQ(1, observer.change_count());

  Agent::Conversation second;
  second.id = "second";
  second.title = u"Second";
  EXPECT_TRUE(service->SetConversations(agent_extension->id(), {second}));
  EXPECT_EQ(2, observer.change_count());
  agent = service->GetAgent(agent_extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(agent->conversations,
              testing::ElementsAre(
                  testing::Field(&Agent::Conversation::title, u"Second")));
}

TEST_F(AgentServiceTest, UpdateConversation) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_extension);

  Agent::Conversation first;
  first.id = "first";
  first.title = u"First";
  first.subtitle = u"Details";
  first.status = Agent::Conversation::Status::kNeedsHumanInput;
  first.last_activity_time = base::Time::FromMillisecondsSinceUnixEpoch(1000);
  Agent::Conversation second;
  second.id = "second";
  second.title = u"Second";
  ASSERT_TRUE(
      service->SetConversations(agent_extension->id(), {first, second}));

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  AgentService::ConversationUpdate title_update;
  title_update.title = u"Updated";
  EXPECT_FALSE(service->UpdateConversation("unknown-extension-id", "first",
                                           title_update));
  EXPECT_FALSE(service->UpdateConversation(agent_extension->id(), "missing",
                                           title_update));
  EXPECT_EQ(0, observer.change_count());

  // Empty update succeeds without notifying.
  EXPECT_TRUE(service->UpdateConversation(agent_extension->id(), "first",
                                          AgentService::ConversationUpdate()));
  EXPECT_EQ(0, observer.change_count());

  // Updating fields to their existing values succeeds without notifying.
  AgentService::ConversationUpdate same_values;
  same_values.title = first.title;
  same_values.subtitle = first.subtitle;
  same_values.status = first.status;
  same_values.last_activity_time = first.last_activity_time;
  EXPECT_TRUE(
      service->UpdateConversation(agent_extension->id(), "first", same_values));
  EXPECT_EQ(0, observer.change_count());

  // Update title only.
  EXPECT_TRUE(service->UpdateConversation(agent_extension->id(), "first",
                                          title_update));
  EXPECT_EQ(1, observer.change_count());
  Agent::Conversation expected_first = first;
  expected_first.title = u"Updated";
  const Agent* agent = service->GetAgent(agent_extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(agent->conversations,
              testing::ElementsAre(expected_first, second));

  // Update subtitle, then clear it to empty.
  AgentService::ConversationUpdate subtitle_update;
  subtitle_update.subtitle = u"New details";
  EXPECT_TRUE(service->UpdateConversation(agent_extension->id(), "first",
                                          subtitle_update));
  EXPECT_EQ(2, observer.change_count());
  expected_first.subtitle = u"New details";
  EXPECT_THAT(agent->conversations,
              testing::ElementsAre(expected_first, second));

  AgentService::ConversationUpdate clear_subtitle;
  clear_subtitle.subtitle = u"";
  EXPECT_TRUE(service->UpdateConversation(agent_extension->id(), "first",
                                          clear_subtitle));
  EXPECT_EQ(3, observer.change_count());
  expected_first.subtitle = u"";
  EXPECT_THAT(agent->conversations,
              testing::ElementsAre(expected_first, second));

  // Clearing an already-empty subtitle does not notify.
  EXPECT_TRUE(service->UpdateConversation(agent_extension->id(), "first",
                                          clear_subtitle));
  EXPECT_EQ(3, observer.change_count());

  // Update status only.
  AgentService::ConversationUpdate status_update;
  status_update.status = Agent::Conversation::Status::kOngoing;
  EXPECT_TRUE(service->UpdateConversation(agent_extension->id(), "first",
                                          status_update));
  EXPECT_EQ(4, observer.change_count());
  expected_first.status = Agent::Conversation::Status::kOngoing;
  EXPECT_THAT(agent->conversations,
              testing::ElementsAre(expected_first, second));

  // Update last_activity_time only.
  AgentService::ConversationUpdate time_update;
  time_update.last_activity_time =
      base::Time::FromMillisecondsSinceUnixEpoch(5000);
  EXPECT_TRUE(
      service->UpdateConversation(agent_extension->id(), "first", time_update));
  EXPECT_EQ(5, observer.change_count());
  expected_first.last_activity_time =
      base::Time::FromMillisecondsSinceUnixEpoch(5000);
  EXPECT_THAT(agent->conversations,
              testing::ElementsAre(expected_first, second));

  // Update multiple fields together in a single notification.
  AgentService::ConversationUpdate multi_update;
  multi_update.title = u"Final";
  multi_update.subtitle = u"Summary";
  multi_update.status = Agent::Conversation::Status::kFinished;
  multi_update.last_activity_time =
      base::Time::FromMillisecondsSinceUnixEpoch(9000);
  EXPECT_TRUE(service->UpdateConversation(agent_extension->id(), "first",
                                          std::move(multi_update)));
  EXPECT_EQ(6, observer.change_count());
  expected_first.title = u"Final";
  expected_first.subtitle = u"Summary";
  expected_first.status = Agent::Conversation::Status::kFinished;
  expected_first.last_activity_time =
      base::Time::FromMillisecondsSinceUnixEpoch(9000);
  expected_first.unseen = true;
  EXPECT_THAT(agent->conversations,
              testing::ElementsAre(expected_first, second));
}

TEST_F(AgentServiceTest, SetConversationsPreservesActiveTask) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_extension);

  Agent::Conversation::Task task;
  task.title = u"Book flights";
  task.description = u"Compare flight prices";
  task.permissions.allowed_read_tabs = {tabs::TabHandle(1), tabs::TabHandle(2)};
  task.permissions.allowed_write_tabs = {tabs::TabHandle(2)};
  task.permissions.allowed_origins = {
      url::Origin::Create(GURL("https://example.com")),
      url::Origin::Create(GURL("https://chromium.org")),
  };

  Agent::Conversation first;
  first.id = "first";
  first.title = u"First";
  first.active_task = task;

  Agent::Conversation second;
  second.id = "second";
  second.title = u"Second";

  ASSERT_TRUE(
      service->SetConversations(agent_extension->id(), {first, second}));

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  // Replacing with an incoming conversation that leaves `active_task` unset
  // preserves the existing task and does not notify when nothing else changed.
  Agent::Conversation first_without_task;
  first_without_task.id = "first";
  first_without_task.title = u"First";
  EXPECT_TRUE(service->SetConversations(agent_extension->id(),
                                        {first_without_task, second}));
  EXPECT_EQ(0, observer.change_count());
  const Agent* agent = service->GetAgent(agent_extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(agent->conversations, testing::ElementsAre(first, second));

  // Updating other fields while leaving `active_task` unset notifies and
  // preserves the existing task and its permissions.
  Agent::Conversation first_updated;
  first_updated.id = "first";
  first_updated.title = u"First updated";
  EXPECT_TRUE(service->SetConversations(agent_extension->id(),
                                        {first_updated, second}));
  EXPECT_EQ(1, observer.change_count());
  Agent::Conversation expected_first = first_updated;
  expected_first.active_task = task;
  EXPECT_THAT(agent->conversations,
              testing::ElementsAre(expected_first, second));

  // Removing a conversation drops its active task; re-adding the same ID
  // starts with no active task.
  EXPECT_TRUE(service->SetConversations(agent_extension->id(), {second}));
  EXPECT_EQ(2, observer.change_count());
  EXPECT_THAT(agent->conversations, testing::ElementsAre(second));

  EXPECT_TRUE(service->SetConversations(agent_extension->id(),
                                        {first_without_task, second}));
  EXPECT_EQ(3, observer.change_count());
  ASSERT_EQ(2u, agent->conversations.size());
  EXPECT_EQ(std::nullopt, agent->conversations[0].active_task);
}

TEST_F(AgentServiceTest, StartTask) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"first", "second"});
  const Agent* agent = service->GetAgent(id);
  ASSERT_NE(nullptr, agent);
  ASSERT_EQ(2u, agent->conversations.size());

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  const Agent::Conversation::Task first_task = MakeSampleTask();

  EXPECT_FALSE(service->StartTask("unknown-extension-id", "first", first_task));
  EXPECT_FALSE(service->StartTask(id, "missing", first_task));
  EXPECT_EQ(0, observer.change_count());
  EXPECT_EQ(std::nullopt, agent->conversations[0].active_task);
  EXPECT_EQ(std::nullopt, agent->conversations[1].active_task);

  EXPECT_TRUE(service->StartTask(id, "first", first_task));
  EXPECT_EQ(1, observer.change_count());
  EXPECT_EQ(first_task, agent->conversations[0].active_task);
  EXPECT_EQ(std::nullopt, agent->conversations[1].active_task);

  // Starting a task while one is already active fails without replacing it.
  Agent::Conversation::Task second_task;
  second_task.title = u"Order groceries";
  EXPECT_FALSE(service->StartTask(id, "first", second_task));
  EXPECT_EQ(1, observer.change_count());
  EXPECT_EQ(first_task, agent->conversations[0].active_task);
}

TEST_F(AgentServiceTest, UpdateTaskPermissions) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"first"});
  const Agent* agent = service->GetAgent(id);
  ASSERT_NE(nullptr, agent);
  ASSERT_EQ(1u, agent->conversations.size());

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  Agent::Conversation::Permissions updated_permissions;
  updated_permissions.allowed_read_tabs = {tabs::TabHandle(3)};
  updated_permissions.allowed_write_tabs = {tabs::TabHandle(4)};
  updated_permissions.allowed_origins = {
      url::Origin::Create(GURL("https://chromium.org")),
  };

  EXPECT_FALSE(service->UpdateTaskPermissions("unknown-extension-id", "first",
                                              updated_permissions));
  EXPECT_FALSE(
      service->UpdateTaskPermissions(id, "missing", updated_permissions));
  EXPECT_FALSE(
      service->UpdateTaskPermissions(id, "first", updated_permissions));
  EXPECT_EQ(0, observer.change_count());
  EXPECT_EQ(std::nullopt, agent->conversations[0].active_task);

  const Agent::Conversation::Task task = MakeSampleTask();
  ASSERT_TRUE(service->StartTask(id, "first", task));
  EXPECT_EQ(1, observer.change_count());

  // Updating with equal permissions succeeds without notifying.
  EXPECT_TRUE(service->UpdateTaskPermissions(id, "first", task.permissions));
  EXPECT_EQ(1, observer.change_count());
  EXPECT_EQ(task, agent->conversations[0].active_task);

  // Updating with different permissions replaces them and preserves metadata.
  EXPECT_TRUE(service->UpdateTaskPermissions(id, "first", updated_permissions));
  EXPECT_EQ(2, observer.change_count());
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_EQ(task.title, agent->conversations[0].active_task->title);
  EXPECT_EQ(task.description, agent->conversations[0].active_task->description);
  EXPECT_EQ(updated_permissions,
            agent->conversations[0].active_task->permissions);
}

TEST_F(AgentServiceTest, StopTask) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"first"});
  const Agent* agent = service->GetAgent(id);
  ASSERT_NE(nullptr, agent);
  ASSERT_EQ(1u, agent->conversations.size());

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  EXPECT_FALSE(service->StopTask("unknown-extension-id", "first"));
  EXPECT_FALSE(service->StopTask(id, "missing"));
  EXPECT_FALSE(service->StopTask(id, "first"));
  EXPECT_EQ(0, observer.change_count());

  ASSERT_TRUE(service->StartTask(id, "first", MakeSampleTask()));
  EXPECT_EQ(1, observer.change_count());

  EXPECT_TRUE(service->StopTask(id, "first"));
  EXPECT_EQ(2, observer.change_count());
  EXPECT_EQ(std::nullopt, agent->conversations[0].active_task);

  // A new task can start on the same conversation after stopping the old one.
  Agent::Conversation::Task next_task;
  next_task.title = u"Plan itinerary";
  next_task.description = u"Draft a 3-day schedule";
  EXPECT_TRUE(service->StartTask(id, "first", next_task));
  EXPECT_EQ(3, observer.change_count());
  EXPECT_EQ(next_task, agent->conversations[0].active_task);
}

TEST_F(AgentServiceTest, SetShortcuts) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_extension);

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  EXPECT_FALSE(service->SetShortcuts("unknown-extension-id", {}));
  EXPECT_EQ(0, observer.change_count());

  Agent::Shortcut first;
  first.id = "first";
  first.title = u"First";
  EXPECT_TRUE(service->SetShortcuts(agent_extension->id(), {first}));
  EXPECT_EQ(1, observer.change_count());
  const Agent* agent = service->GetAgent(agent_extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(agent->shortcuts, testing::ElementsAre(testing::Field(
                                    &Agent::Shortcut::title, u"First")));

  // Setting the same shortcuts again succeeds without notifying.
  EXPECT_TRUE(service->SetShortcuts(agent_extension->id(), {first}));
  EXPECT_EQ(1, observer.change_count());

  Agent::Shortcut second;
  second.id = "second";
  second.title = u"Second";
  EXPECT_TRUE(service->SetShortcuts(agent_extension->id(), {second}));
  EXPECT_EQ(2, observer.change_count());
  agent = service->GetAgent(agent_extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(agent->shortcuts, testing::ElementsAre(testing::Field(
                                    &Agent::Shortcut::title, u"Second")));
}

TEST_F(AgentServiceTest, NotifyFlyoutAction) {
  using FlyoutAction = AgentService::FlyoutAction;
  class FlyoutObserver : public AgentService::Observer {
   public:
    void OnAgentsChanged() override {}
    void OnFlyoutAction(const extensions::ExtensionId& extension_id,
                        const FlyoutAction& action) override {
      actions.emplace_back(extension_id, action.type, action.id);
    }
    std::vector<
        std::tuple<extensions::ExtensionId, FlyoutAction::Type, std::string>>
        actions;
  };

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_extension);
  const extensions::ExtensionId& id = agent_extension->id();
  Agent::Conversation conversation;
  conversation.id = "c";
  service->SetConversations(id, {conversation});
  Agent::Shortcut shortcut;
  shortcut.id = "s";
  service->SetShortcuts(id, {shortcut});

  FlyoutObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  EXPECT_TRUE(service->NotifyFlyoutAction(
      id, {.type = FlyoutAction::Type::kNewConversation}));
  EXPECT_TRUE(service->NotifyFlyoutAction(
      id, {.type = FlyoutAction::Type::kChatAboutTab, .tab_id = 1}));
  EXPECT_TRUE(service->NotifyFlyoutAction(
      id, {.type = FlyoutAction::Type::kOpenConversation, .id = "c"}));
  EXPECT_TRUE(service->NotifyFlyoutAction(
      id, {.type = FlyoutAction::Type::kOpenShortcut, .id = "s"}));
  // Unknown agents and IDs are ignored.
  EXPECT_FALSE(service->NotifyFlyoutAction(
      "zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz",
      {.type = FlyoutAction::Type::kNewConversation}));
  EXPECT_FALSE(service->NotifyFlyoutAction(
      id, {.type = FlyoutAction::Type::kOpenConversation, .id = "s"}));
  EXPECT_FALSE(service->NotifyFlyoutAction(
      id, {.type = FlyoutAction::Type::kOpenShortcut, .id = "c"}));
  // Fields that the action's type doesn't use are rejected.
  EXPECT_FALSE(service->NotifyFlyoutAction(
      id, {.type = FlyoutAction::Type::kNewConversation, .id = "c"}));
  EXPECT_FALSE(service->NotifyFlyoutAction(
      id, {.type = FlyoutAction::Type::kChatAboutTab, .id = "c", .tab_id = 1}));
  EXPECT_FALSE(service->NotifyFlyoutAction(
      id, {.type = FlyoutAction::Type::kNewConversation, .tab_id = 1}));
  EXPECT_FALSE(service->NotifyFlyoutAction(
      id,
      {.type = FlyoutAction::Type::kOpenConversation, .id = "c", .tab_id = 1}));
  EXPECT_FALSE(service->NotifyFlyoutAction(
      id, {.type = FlyoutAction::Type::kOpenShortcut, .id = "s", .tab_id = 1}));

  EXPECT_THAT(
      observer.actions,
      testing::ElementsAre(
          std::make_tuple(id, FlyoutAction::Type::kNewConversation, ""),
          std::make_tuple(id, FlyoutAction::Type::kChatAboutTab, ""),
          std::make_tuple(id, FlyoutAction::Type::kOpenConversation, "c"),
          std::make_tuple(id, FlyoutAction::Type::kOpenShortcut, "s")));
}

TEST_F(AgentServiceTest, LoadsExtensionIcon) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  base::ScopedTempDir extension_dir;
  ASSERT_TRUE(extension_dir.CreateUniqueTempDir());
  scoped_refptr<base::RefCountedMemory> png_bytes =
      gfx::test::CreatePNGBytes(128);
  ASSERT_TRUE(base::WriteFile(extension_dir.GetPath().AppendASCII("icon.png"),
                              *png_bytes));

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Agent With Icon")
          .SetPath(extension_dir.GetPath())
          .SetManifestKey("agent", base::DictValue())
          .SetManifestKey("icons", base::DictValue().Set("128", "icon.png"))
          .Build();
  LoadExtension(extension);
  ASSERT_EQ(1u, service->agents().size());
  EXPECT_EQ(Agent::GetPlaceholderIcon(), service->agents()[0].icon);
  EXPECT_EQ(1, observer.change_count());

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.change_count() == 2; }));
  const ui::ImageModel& icon = service->agents()[0].icon;
  EXPECT_NE(Agent::GetPlaceholderIcon(), icon);
  EXPECT_TRUE(icon.IsImage());
  EXPECT_EQ(gfx::Size(16, 16), icon.Size());
}

TEST_F(AgentServiceTest, KeepsPlaceholderIconWhenExtensionHasNoIcons) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Agent Without Icon")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(extension);
  ASSERT_EQ(1u, service->agents().size());
  EXPECT_EQ(1, observer.change_count());

  WaitForPendingIconLoads();
  EXPECT_EQ(Agent::GetPlaceholderIcon(), service->agents()[0].icon);
  EXPECT_EQ(1, observer.change_count());
}

TEST_F(AgentServiceTest, IgnoresStaleIconAfterReload) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  base::ScopedTempDir extension_dir;
  ASSERT_TRUE(extension_dir.CreateUniqueTempDir());
  scoped_refptr<base::RefCountedMemory> png_bytes =
      gfx::test::CreatePNGBytes(128);
  ASSERT_TRUE(base::WriteFile(extension_dir.GetPath().AppendASCII("icon.png"),
                              *png_bytes));

  scoped_refptr<const extensions::Extension> initial =
      extensions::ExtensionBuilder("Agent With Icon")
          .SetPath(extension_dir.GetPath())
          .SetManifestKey("agent", base::DictValue())
          .SetManifestKey("icons", base::DictValue().Set("128", "icon.png"))
          .Build();
  scoped_refptr<const extensions::Extension> reloaded =
      extensions::ExtensionBuilder("Agent Without Icon")
          .SetID(initial->id())
          .SetManifestKey("agent", base::DictValue())
          .Build();

  LoadExtension(initial);
  UnloadExtension(initial);
  LoadExtension(reloaded);
  ASSERT_EQ(1u, service->agents().size());
  EXPECT_EQ(3, observer.change_count());

  WaitForPendingIconLoads();
  EXPECT_EQ(Agent::GetPlaceholderIcon(), service->agents()[0].icon);
  EXPECT_EQ(3, observer.change_count());
}

TEST_F(AgentServiceTest, AgentGetStatusPriority) {
  Agent agent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  EXPECT_EQ(Agent::Status::kIdle, agent.GetStatus());

  // Already-seen completed conversations do not show a status.
  Agent::Conversation seen_finished;
  seen_finished.id = "seen";
  seen_finished.status = Agent::Conversation::Status::kFinished;
  seen_finished.unseen = false;
  agent.conversations = {seen_finished};
  EXPECT_EQ(Agent::Status::kIdle, agent.GetStatus());

  // Unseen completed takes priority over idle.
  Agent::Conversation unseen_finished;
  unseen_finished.id = "unseen";
  unseen_finished.status = Agent::Conversation::Status::kFinished;
  unseen_finished.unseen = true;
  agent.conversations.push_back(unseen_finished);
  EXPECT_EQ(Agent::Status::kUnseenCompleted, agent.GetStatus());

  // Ongoing takes priority over unseen completed.
  Agent::Conversation ongoing;
  ongoing.id = "ongoing";
  ongoing.status = Agent::Conversation::Status::kOngoing;
  agent.conversations.push_back(ongoing);
  EXPECT_EQ(Agent::Status::kOngoing, agent.GetStatus());

  // Needs human input takes priority over ongoing and unseen completed.
  Agent::Conversation needs_input;
  needs_input.id = "needs_input";
  needs_input.status = Agent::Conversation::Status::kNeedsHumanInput;
  agent.conversations.push_back(needs_input);
  EXPECT_EQ(Agent::Status::kNeedsHumanInput, agent.GetStatus());

  // Already-seen failed conversations do not show a status.
  Agent::Conversation seen_failed;
  seen_failed.id = "seen_failed";
  seen_failed.status = Agent::Conversation::Status::kFailed;
  seen_failed.unseen = false;
  agent.conversations = {seen_failed};
  EXPECT_EQ(Agent::Status::kIdle, agent.GetStatus());

  // Unseen failed takes priority over all other statuses regardless of order.
  Agent::Conversation failed;
  failed.id = "failed";
  failed.status = Agent::Conversation::Status::kFailed;
  failed.unseen = true;
  agent.conversations = {seen_finished, unseen_finished, ongoing, needs_input,
                         failed};
  EXPECT_EQ(Agent::Status::kFailed, agent.GetStatus());
  agent.conversations = {failed, needs_input, ongoing};
  EXPECT_EQ(Agent::Status::kFailed, agent.GetStatus());
  agent.conversations = {failed};
  EXPECT_EQ(Agent::Status::kFailed, agent.GetStatus());
}

TEST_F(AgentServiceTest, TracksAndClearsUnseenCompletedConversations) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_extension);
  const extensions::ExtensionId& id = agent_extension->id();

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  EXPECT_FALSE(service->MarkConversationsSeen("unknown-extension-id"));
  EXPECT_EQ(0, observer.change_count());

  // An ongoing conversation is not unseen.
  Agent::Conversation conv;
  conv.id = "c1";
  conv.title = u"Task";
  conv.status = Agent::Conversation::Status::kOngoing;
  conv.last_activity_time = base::Time::FromMillisecondsSinceUnixEpoch(1000);
  ASSERT_TRUE(service->SetConversations(id, {conv}));
  EXPECT_EQ(1, observer.change_count());
  ASSERT_EQ(1u, service->GetAgent(id)->conversations.size());
  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);
  EXPECT_EQ(Agent::Status::kOngoing, service->GetAgent(id)->GetStatus());

  // Transitioning to kFinished marks the conversation unseen.
  conv.status = Agent::Conversation::Status::kFinished;
  conv.last_activity_time = base::Time::FromMillisecondsSinceUnixEpoch(2000);
  ASSERT_TRUE(service->SetConversations(id, {conv}));
  EXPECT_EQ(2, observer.change_count());
  EXPECT_TRUE(service->GetAgent(id)->conversations[0].unseen);
  EXPECT_EQ(Agent::Status::kUnseenCompleted,
            service->GetAgent(id)->GetStatus());

  // Re-sending the same finished conversation keeps it unseen without
  // notifying again.
  ASSERT_TRUE(service->SetConversations(id, {conv}));
  EXPECT_EQ(2, observer.change_count());
  EXPECT_TRUE(service->GetAgent(id)->conversations[0].unseen);

  // Marking seen clears unseen and notifies once; calling again is a no-op.
  EXPECT_TRUE(service->MarkConversationsSeen(id));
  EXPECT_EQ(3, observer.change_count());
  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);
  EXPECT_EQ(Agent::Status::kIdle, service->GetAgent(id)->GetStatus());

  EXPECT_TRUE(service->MarkConversationsSeen(id));
  EXPECT_EQ(3, observer.change_count());

  // Subsequent SetConversations calls preserve seen state when status and
  // last_activity_time are unchanged (even if another conversation is added).
  Agent::Conversation other;
  other.id = "c2";
  other.title = u"Other";
  other.status = Agent::Conversation::Status::kOngoing;
  other.last_activity_time = base::Time::FromMillisecondsSinceUnixEpoch(2500);
  ASSERT_TRUE(service->SetConversations(id, {conv, other}));
  EXPECT_EQ(4, observer.change_count());
  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);
  EXPECT_EQ(Agent::Status::kOngoing, service->GetAgent(id)->GetStatus());

  // Removing the other conversation leaves the already-seen finished one idle.
  ASSERT_TRUE(service->SetConversations(id, {conv}));
  EXPECT_EQ(5, observer.change_count());
  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);
  EXPECT_EQ(Agent::Status::kIdle, service->GetAgent(id)->GetStatus());

  // Advancing last_activity_time on the finished conversation marks it unseen
  // again.
  conv.last_activity_time = base::Time::FromMillisecondsSinceUnixEpoch(3000);
  ASSERT_TRUE(service->SetConversations(id, {conv}));
  EXPECT_EQ(6, observer.change_count());
  EXPECT_TRUE(service->GetAgent(id)->conversations[0].unseen);
  EXPECT_EQ(Agent::Status::kUnseenCompleted,
            service->GetAgent(id)->GetStatus());
}

TEST_F(AgentServiceTest, NotifyFlyoutActionMarksOpenedConversationSeen) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_extension);
  const extensions::ExtensionId& id = agent_extension->id();

  Agent::Conversation c1;
  c1.id = "c1";
  c1.status = Agent::Conversation::Status::kFinished;
  Agent::Conversation c2;
  c2.id = "c2";
  c2.status = Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service->SetConversations(id, {c1, c2}));
  ASSERT_TRUE(service->GetAgent(id)->conversations[0].unseen);
  ASSERT_TRUE(service->GetAgent(id)->conversations[1].unseen);

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  // Opening c1 marks only c1 as seen and notifies OnAgentsChanged.
  EXPECT_TRUE(service->NotifyFlyoutAction(
      id, {.type = AgentService::FlyoutAction::Type::kOpenConversation,
           .id = "c1"}));
  EXPECT_EQ(1, observer.change_count());
  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);
  EXPECT_TRUE(service->GetAgent(id)->conversations[1].unseen);
  EXPECT_EQ(Agent::Status::kUnseenCompleted,
            service->GetAgent(id)->GetStatus());

  // Opening c2 clears the last unseen conversation.
  EXPECT_TRUE(service->NotifyFlyoutAction(
      id, {.type = AgentService::FlyoutAction::Type::kOpenConversation,
           .id = "c2"}));
  EXPECT_EQ(2, observer.change_count());
  EXPECT_FALSE(service->GetAgent(id)->conversations[1].unseen);
  EXPECT_EQ(Agent::Status::kIdle, service->GetAgent(id)->GetStatus());
}

TEST_F(AgentServiceTest, UpdateConversationTracksUnseenState) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_extension);
  const extensions::ExtensionId& id = agent_extension->id();

  Agent::Conversation conv;
  conv.id = "c1";
  conv.title = u"Task";
  conv.status = Agent::Conversation::Status::kOngoing;
  conv.last_activity_time = base::Time::FromMillisecondsSinceUnixEpoch(1000);
  ASSERT_TRUE(service->SetConversations(id, {conv}));
  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);

  // Transitioning to kFinished marks the conversation unseen.
  AgentService::ConversationUpdate finish_update;
  finish_update.status = Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service->UpdateConversation(id, "c1", finish_update));
  EXPECT_TRUE(service->GetAgent(id)->conversations[0].unseen);
  EXPECT_EQ(Agent::Status::kUnseenCompleted,
            service->GetAgent(id)->GetStatus());

  // Marking seen clears unseen; updating title alone keeps it seen.
  ASSERT_TRUE(service->MarkConversationsSeen(id));
  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);

  AgentService::ConversationUpdate title_update;
  title_update.title = u"Task renamed";
  ASSERT_TRUE(service->UpdateConversation(id, "c1", title_update));
  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);

  // Updating last_activity_time on a finished conversation marks it unseen.
  AgentService::ConversationUpdate activity_update;
  activity_update.last_activity_time =
      base::Time::FromMillisecondsSinceUnixEpoch(2000);
  ASSERT_TRUE(service->UpdateConversation(id, "c1", activity_update));
  EXPECT_TRUE(service->GetAgent(id)->conversations[0].unseen);

  // Transitioning away from kFinished clears unseen.
  AgentService::ConversationUpdate ongoing_update;
  ongoing_update.status = Agent::Conversation::Status::kOngoing;
  ASSERT_TRUE(service->UpdateConversation(id, "c1", ongoing_update));
  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);
}

TEST_F(AgentServiceTest, SetConversationsMarksFailedConversationUnseen) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});

  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFailed)}));

  EXPECT_TRUE(service->GetAgent(id)->conversations[0].unseen);
}

TEST_F(AgentServiceTest,
       SetConversationsKeepsFailedConversationSeenWithSameActivityTime) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  const Agent::Conversation failed =
      MakeConversation("c1", Agent::Conversation::Status::kFailed, 1000);
  ASSERT_TRUE(service->SetConversations(id, {failed}));
  ASSERT_TRUE(service->MarkConversationsSeen(id));

  ASSERT_TRUE(service->SetConversations(id, {failed}));

  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);
}

TEST_F(AgentServiceTest,
       SetConversationsMarksFailedConversationUnseenOnNewActivity) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  ASSERT_TRUE(service->SetConversations(
      id,
      {MakeConversation("c1", Agent::Conversation::Status::kFailed, 1000)}));
  ASSERT_TRUE(service->MarkConversationsSeen(id));

  ASSERT_TRUE(service->SetConversations(
      id,
      {MakeConversation("c1", Agent::Conversation::Status::kFailed, 2000)}));

  EXPECT_TRUE(service->GetAgent(id)->conversations[0].unseen);
}

TEST_F(AgentServiceTest,
       SetConversationsMarksConversationUnseenWhenFinishedBecomesFailed) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  ASSERT_TRUE(service->SetConversations(
      id,
      {MakeConversation("c1", Agent::Conversation::Status::kFinished, 1000)}));
  ASSERT_TRUE(service->MarkConversationsSeen(id));

  ASSERT_TRUE(service->SetConversations(
      id,
      {MakeConversation("c1", Agent::Conversation::Status::kFailed, 1000)}));

  EXPECT_TRUE(service->GetAgent(id)->conversations[0].unseen);
}

TEST_F(AgentServiceTest, UpdateConversationMarksFailedConversationUnseen) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});

  AgentService::ConversationUpdate update;
  update.status = Agent::Conversation::Status::kFailed;
  ASSERT_TRUE(service->UpdateConversation(id, "c1", update));

  EXPECT_TRUE(service->GetAgent(id)->conversations[0].unseen);
}

TEST_F(AgentServiceTest,
       UpdateConversationMarksConversationUnseenWhenFinishedBecomesFailed) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFinished)}));
  ASSERT_TRUE(service->MarkConversationsSeen(id));

  AgentService::ConversationUpdate update;
  update.status = Agent::Conversation::Status::kFailed;
  ASSERT_TRUE(service->UpdateConversation(id, "c1", update));

  EXPECT_TRUE(service->GetAgent(id)->conversations[0].unseen);
}

TEST_F(AgentServiceTest, NotifyFlyoutActionMarksOpenedFailedConversationSeen) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFailed)}));
  ASSERT_EQ(Agent::Status::kFailed, service->GetAgent(id)->GetStatus());

  ASSERT_TRUE(service->NotifyFlyoutAction(
      id, {.type = AgentService::FlyoutAction::Type::kOpenConversation,
           .id = "c1"}));

  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);
  EXPECT_EQ(Agent::Status::kIdle, service->GetAgent(id)->GetStatus());
}

TEST_F(AgentServiceTest, MarkConversationsSeenClearsUnseenFailedConversation) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFailed)}));
  ASSERT_EQ(Agent::Status::kFailed, service->GetAgent(id)->GetStatus());

  ASSERT_TRUE(service->MarkConversationsSeen(id));

  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);
  EXPECT_EQ(Agent::Status::kIdle, service->GetAgent(id)->GetStatus());
}

TEST_F(AgentServiceTest,
       SetConversationsDoesNotReportStatusChangesForFirstConversations) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(extension);
  StatusChangeObserver observer(*service);

  ASSERT_TRUE(service->SetConversations(
      extension->id(),
      {MakeConversation("c1", Agent::Conversation::Status::kNeedsHumanInput)}));

  EXPECT_TRUE(observer.status_changes().empty());
}

TEST_F(AgentServiceTest, SetConversationsReportsAddedOngoingConversation) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  StatusChangeObserver observer(*service);

  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kOngoing)}));

  EXPECT_THAT(observer.status_changes(),
              testing::ElementsAre(
                  std::tuple(id, "c1", Agent::Conversation::Status::kOngoing)));
}

TEST_F(AgentServiceTest, SetConversationsReportsAddedNeedsInputConversation) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  StatusChangeObserver observer(*service);

  ASSERT_TRUE(service->SetConversations(
      id,
      {MakeConversation("c1", Agent::Conversation::Status::kNeedsHumanInput)}));

  EXPECT_THAT(observer.status_changes(),
              testing::ElementsAre(std::tuple(
                  id, "c1", Agent::Conversation::Status::kNeedsHumanInput)));
}

TEST_F(AgentServiceTest, SetConversationsReportsConversationFinishing) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});
  StatusChangeObserver observer(*service);

  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFinished)}));

  EXPECT_THAT(observer.status_changes(),
              testing::ElementsAre(std::tuple(
                  id, "c1", Agent::Conversation::Status::kFinished)));
}

TEST_F(AgentServiceTest, SetConversationsReportsConversationFailing) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});
  StatusChangeObserver observer(*service);

  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFailed)}));

  EXPECT_THAT(observer.status_changes(),
              testing::ElementsAre(
                  std::tuple(id, "c1", Agent::Conversation::Status::kFailed)));
}

TEST_F(AgentServiceTest, SetConversationsDoesNotReportUnchangedStatus) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFinished)}));
  StatusChangeObserver observer(*service);

  ASSERT_TRUE(service->SetConversations(
      id,
      {MakeConversation("c1", Agent::Conversation::Status::kFinished, 1000)}));

  EXPECT_TRUE(observer.status_changes().empty());
}

TEST_F(AgentServiceTest,
       SetConversationsReportsStatusChangeAfterNotifyingAgentsChanged) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  StatusChangeObserver observer(*service);

  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFinished)}));

  EXPECT_THAT(observer.events(), testing::ElementsAre("changed", "status"));
}

TEST_F(AgentServiceTest,
       SetConversationsDoesNotReportFirstConversationsAfterReload) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(extension);
  ASSERT_TRUE(service->SetConversations(extension->id(), {}));
  UnloadExtension(extension);
  LoadExtension(extension);
  StatusChangeObserver observer(*service);

  ASSERT_TRUE(service->SetConversations(
      extension->id(),
      {MakeConversation("c1", Agent::Conversation::Status::kNeedsHumanInput)}));

  EXPECT_TRUE(observer.status_changes().empty());
}

TEST_F(AgentServiceTest, UpdateConversationReportsStatusChange) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});
  StatusChangeObserver observer(*service);

  AgentService::ConversationUpdate update;
  update.status = Agent::Conversation::Status::kNeedsHumanInput;
  ASSERT_TRUE(service->UpdateConversation(id, "c1", update));

  EXPECT_THAT(observer.status_changes(),
              testing::ElementsAre(std::tuple(
                  id, "c1", Agent::Conversation::Status::kNeedsHumanInput)));
}

TEST_F(AgentServiceTest, UpdateConversationDoesNotReportUnchangedStatus) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  ASSERT_TRUE(service->SetConversations(
      id,
      {MakeConversation("c1", Agent::Conversation::Status::kNeedsHumanInput)}));
  StatusChangeObserver observer(*service);

  AgentService::ConversationUpdate update;
  update.status = Agent::Conversation::Status::kNeedsHumanInput;
  update.title = u"New title";
  ASSERT_TRUE(service->UpdateConversation(id, "c1", update));

  EXPECT_TRUE(observer.status_changes().empty());
}

TEST_F(AgentServiceTest, UpdateConversationReportsStatusChangeForSeededAgent) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id(32, 'a');
  std::vector<Agent> agents;
  agents.emplace_back(id).conversations.push_back(
      MakeConversation("c1", Agent::Conversation::Status::kOngoing));
  service->SetAgentsForTesting(std::move(agents));
  StatusChangeObserver observer(*service);

  AgentService::ConversationUpdate update;
  update.status = Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service->UpdateConversation(id, "c1", update));

  EXPECT_THAT(observer.status_changes(),
              testing::ElementsAre(std::tuple(
                  id, "c1", Agent::Conversation::Status::kFinished)));
}

TEST_F(AgentServiceTest,
       SetConversationsSkipsStatusChangesAfterShutdownInAgentsChanged) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  ShutdownObserver observer(*service,
                            ShutdownObserver::ShutdownOn::kAgentsChanged);

  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFinished)}));

  EXPECT_TRUE(observer.status_changes().empty());
}

TEST_F(AgentServiceTest,
       SetConversationsStopsStatusChangesAfterShutdownInStatusChanged) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  ShutdownObserver observer(
      *service, ShutdownObserver::ShutdownOn::kConversationStatusChanged);

  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFinished),
           MakeConversation("c2", Agent::Conversation::Status::kFailed)}));

  EXPECT_THAT(observer.status_changes(),
              testing::ElementsAre(std::tuple(
                  id, "c1", Agent::Conversation::Status::kFinished)));
}

TEST_F(AgentServiceTest,
       UpdateConversationClearsUnseenWhenFailedBecomesOngoing) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  const extensions::ExtensionId id = LoadAgentWithConversations(service, {});
  ASSERT_TRUE(service->SetConversations(
      id, {MakeConversation("c1", Agent::Conversation::Status::kFailed)}));

  AgentService::ConversationUpdate update;
  update.status = Agent::Conversation::Status::kOngoing;
  ASSERT_TRUE(service->UpdateConversation(id, "c1", update));

  EXPECT_FALSE(service->GetAgent(id)->conversations[0].unseen);
}

TEST_F(AgentServiceTest, AutoApprovePermissions) {
  PrefService* pref_service = profile_.GetPrefs();
  ASSERT_NE(nullptr, pref_service);
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  EXPECT_FALSE(service->GetAutoApprovePermissions());
  EXPECT_FALSE(pref_service->GetBoolean(prefs::kAgentsAutoApprovePermissions));

  service->SetAutoApprovePermissions(true);
  EXPECT_TRUE(service->GetAutoApprovePermissions());
  EXPECT_TRUE(pref_service->GetBoolean(prefs::kAgentsAutoApprovePermissions));

  pref_service->SetBoolean(prefs::kAgentsAutoApprovePermissions, false);
  EXPECT_FALSE(service->GetAutoApprovePermissions());
}

TEST_F(AgentServiceTest, IsTabInAnyActiveTaskWriteSet) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"conv-1"});

  EXPECT_FALSE(service->IsTabInAnyActiveTaskWriteSet(tabs::TabHandle(1)));
  EXPECT_FALSE(service->IsTabInAnyActiveTaskWriteSet(tabs::TabHandle(2)));

  ASSERT_TRUE(service->StartTask(id, "conv-1", MakeSampleTask()));
  EXPECT_FALSE(service->IsTabInAnyActiveTaskWriteSet(tabs::TabHandle(1)));
  EXPECT_TRUE(service->IsTabInAnyActiveTaskWriteSet(tabs::TabHandle(2)));
  EXPECT_FALSE(service->IsTabInAnyActiveTaskWriteSet(tabs::TabHandle(3)));

  ASSERT_TRUE(service->StopTask(id, "conv-1"));
  EXPECT_FALSE(service->IsTabInAnyActiveTaskWriteSet(tabs::TabHandle(2)));
}

class AgentServiceOriginGatingTest : public AgentServiceTest {
 protected:
  AgentServiceOriginGatingTest()
      : AgentServiceTest({features::kAgents, extensions_features::kApiAgent,
                          features::kAgentsOriginGating}) {}
};

TEST_F(AgentServiceOriginGatingTest,
       ReviewWriteableTabNavigationPredicateOrdering) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"conv-1"});
  const tabs::TabHandle kWriteTab(2);
  ASSERT_TRUE(service->StartTask(id, "conv-1", MakeSampleTask()));

  // about:blank is always allowed.
  EXPECT_TRUE(CheckNavigationAllowed(
      service, kWriteTab, GURL("https://other.example/"), GURL("about:blank")));

  // Allowed origin succeeds; other origins and schemes are blocked.
  EXPECT_TRUE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                     GURL("https://example.com/path")));
  EXPECT_TRUE(CheckNavigationAllowed(service, kWriteTab, GURL(),
                                     GURL("https://example.com/path")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                      GURL("https://other.example/path")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab, GURL(),
                                      GURL("https://other.example/path")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                      GURL("http://example.com/path")));

  // Same-origin http(s) navigations are allowed even when unlisted.
  EXPECT_TRUE(CheckNavigationAllowed(service, kWriteTab,
                                     GURL("https://current.example/a"),
                                     GURL("https://current.example/b")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab,
                                      GURL("https://current.example/a"),
                                      GURL("https://other.example/b")));

  // Non-http(s) schemes are blocked before same-origin and allowlist checks.
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab,
                                      GURL("chrome://settings"),
                                      GURL("chrome://settings/privacy")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab,
                                      GURL("https://example.com/"),
                                      GURL("blob:https://example.com/123")));
}

TEST_F(AgentServiceOriginGatingTest,
       ReviewWriteableTabNavigationAutoApproveAllowsHttpOnly) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"conv-1"});
  const tabs::TabHandle kWriteTab(1);
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {kWriteTab};
  ASSERT_TRUE(service->StartTask(id, "conv-1", task));

  service->SetAutoApprovePermissions(true);
  EXPECT_TRUE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                     GURL("https://unlisted.example/")));
  EXPECT_TRUE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                     GURL("http://unlisted.example/")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                      GURL("chrome://settings/")));
  EXPECT_FALSE(
      CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                             GURL("chrome-extension://abcdef/a.html")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                      GURL("file:///tmp/test.html")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                      GURL("data:text/html,hello")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab,
                                      GURL("https://unlisted.example/"),
                                      GURL("blob:https://unlisted.example/1")));

  // Decisions are not cached when auto-approve is turned back off.
  service->SetAutoApprovePermissions(false);
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                      GURL("https://unlisted.example/")));
}

TEST_F(AgentServiceOriginGatingTest,
       ReviewWriteableTabNavigationUnionsActiveWriteTasksLive) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id1 =
      LoadAgentWithConversations(service, {"conv-1", "conv-2", "conv-3"});
  scoped_refptr<const extensions::Extension> ext2 =
      extensions::ExtensionBuilder("Second Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(ext2);
  Agent::Conversation conv_other;
  conv_other.id = "other-conv";
  ASSERT_TRUE(service->SetConversations(ext2->id(), {conv_other}));

  const tabs::TabHandle kTab(1);
  const tabs::TabHandle kOtherTab(2);

  Agent::Conversation::Task task1;
  task1.permissions.allowed_write_tabs = {kTab};
  task1.permissions.allowed_origins = {
      url::Origin::Create(GURL("https://a.example"))};
  ASSERT_TRUE(service->StartTask(id1, "conv-1", task1));

  // Read-only access to `kTab` must not grant its origins.
  Agent::Conversation::Task read_only_task;
  read_only_task.permissions.allowed_read_tabs = {kTab};
  read_only_task.permissions.allowed_origins = {
      url::Origin::Create(GURL("https://read-only.example"))};
  ASSERT_TRUE(service->StartTask(id1, "conv-2", read_only_task));

  // Write access to a different tab must not grant its origins to `kTab`.
  Agent::Conversation::Task other_tab_task;
  other_tab_task.permissions.allowed_write_tabs = {kOtherTab};
  other_tab_task.permissions.allowed_origins = {
      url::Origin::Create(GURL("https://other-tab.example"))};
  ASSERT_TRUE(service->StartTask(id1, "conv-3", other_tab_task));

  Agent::Conversation::Task task2;
  task2.permissions.allowed_write_tabs = {kTab};
  task2.permissions.allowed_origins = {
      url::Origin::Create(GURL("https://b.example"))};
  ASSERT_TRUE(service->StartTask(ext2->id(), "other-conv", task2));

  EXPECT_TRUE(CheckNavigationAllowed(service, kTab, GURL("about:blank"),
                                     GURL("https://a.example/")));
  EXPECT_TRUE(CheckNavigationAllowed(service, kTab, GURL("about:blank"),
                                     GURL("https://b.example/")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kTab, GURL("about:blank"),
                                      GURL("https://read-only.example/")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kTab, GURL("about:blank"),
                                      GURL("https://other-tab.example/")));

  // Updating permissions or stopping a task takes effect immediately.
  Agent::Conversation::Permissions updated;
  updated.allowed_write_tabs = {kTab};
  updated.allowed_origins = {url::Origin::Create(GURL("https://c.example"))};
  ASSERT_TRUE(service->UpdateTaskPermissions(id1, "conv-1", updated));
  EXPECT_FALSE(CheckNavigationAllowed(service, kTab, GURL("about:blank"),
                                      GURL("https://a.example/")));
  EXPECT_TRUE(CheckNavigationAllowed(service, kTab, GURL("about:blank"),
                                     GURL("https://c.example/")));

  ASSERT_TRUE(service->StopTask(ext2->id(), "other-conv"));
  EXPECT_FALSE(CheckNavigationAllowed(service, kTab, GURL("about:blank"),
                                      GURL("https://b.example/")));
}

TEST_F(AgentServiceOriginGatingTest,
       ReviewWriteableTabNavigationReturnsFalseAfterShutdown) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(true);

  static_cast<KeyedService*>(service)->Shutdown();

  EXPECT_FALSE(CheckNavigationAllowed(service, tabs::TabHandle(1),
                                      GURL("about:blank"),
                                      GURL("https://example.com/")));
}

TEST_F(AgentServiceOriginGatingTest,
       ReviewWriteableTabNavigationBlocksWhileActuationPaused) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(true);

  const tabs::TabHandle kPausedTab(1);
  const tabs::TabHandle kOtherTab(2);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {kPausedTab, kOtherTab};
  task.permissions.allowed_origins = {
      url::Origin::Create(GURL("https://allowed.example"))};
  ASSERT_TRUE(service->StartTask(id, "c1", task));

  EXPECT_TRUE(CheckNavigationAllowed(service, kPausedTab,
                                     GURL("https://allowed.example/start"),
                                     GURL("https://allowed.example/next")));
  EXPECT_TRUE(CheckNavigationAllowed(service, kPausedTab, GURL("about:blank"),
                                     GURL("https://other.example/")));

  // Pausing actuation on `kPausedTab` rejects all API-initiated navigations on
  // that tab (allowed origin, auto-approve, same-origin, and `about:blank`),
  // while leaving `kOtherTab` unaffected.
  ASSERT_TRUE(service->PauseTabActuation(kPausedTab));
  EXPECT_TRUE(service->IsTabActuationPaused(kPausedTab));
  EXPECT_FALSE(service->IsTabActuationPaused(kOtherTab));
  EXPECT_FALSE(CheckNavigationAllowed(service, kPausedTab,
                                      GURL("https://allowed.example/start"),
                                      GURL("https://allowed.example/next")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kPausedTab, GURL("about:blank"),
                                      GURL("https://other.example/")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kPausedTab,
                                      GURL("https://allowed.example/start"),
                                      GURL("about:blank")));
  EXPECT_TRUE(CheckNavigationAllowed(service, kOtherTab, GURL("about:blank"),
                                     GURL("https://allowed.example/")));

  // Resuming actuation restores navigation permission.
  ASSERT_TRUE(service->ResumeTabActuation(kPausedTab));
  EXPECT_FALSE(service->IsTabActuationPaused(kPausedTab));
  EXPECT_TRUE(CheckNavigationAllowed(service, kPausedTab,
                                     GURL("https://allowed.example/start"),
                                     GURL("https://allowed.example/next")));
}

TEST_F(AgentServiceOriginGatingTest,
       ProfileOriginListsOverrideTaskAndAreOverriddenByAutoApprove) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  PrefService* pref_service = profile_.GetPrefs();
  ASSERT_NE(nullptr, pref_service);

  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});
  const tabs::TabHandle kWriteTab(1);
  const url::Origin kTaskAllowed =
      url::Origin::Create(GURL("https://task.example"));
  const url::Origin kSettingsAllowed =
      url::Origin::Create(GURL("https://settings-allowed.example"));
  const url::Origin kDisallowed =
      url::Origin::Create(GURL("https://blocked.example"));

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {kWriteTab};
  task.permissions.allowed_origins = {kTaskAllowed, kDisallowed};
  ASSERT_TRUE(service->StartTask(id, "c1", task));

  ASSERT_TRUE(prefs::AddAlwaysAllowedOrigin(pref_service, kSettingsAllowed));
  ASSERT_TRUE(prefs::AddAlwaysDisallowedOrigin(pref_service, kDisallowed));

  // Profile always-allowed permits navigation even when not in task origins.
  EXPECT_TRUE(
      CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                             GURL("https://settings-allowed.example/")));
  // With auto-approve disabled, profile always-disallowed blocks even if in
  // task origins or same-origin.
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                      GURL("https://blocked.example/page")));
  EXPECT_FALSE(CheckNavigationAllowed(service, kWriteTab,
                                      GURL("https://blocked.example/start"),
                                      GURL("https://blocked.example/next")));
  // Task-allowed origin continues to work.
  EXPECT_TRUE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                     GURL("https://task.example/")));
  // For now, auto-approve (YOLO) mode overrides always-disallowed origins.
  service->SetAutoApprovePermissions(true);
  EXPECT_TRUE(CheckNavigationAllowed(service, kWriteTab, GURL("about:blank"),
                                     GURL("https://blocked.example/page")));
  EXPECT_TRUE(CheckNavigationAllowed(service, kWriteTab,
                                     GURL("https://blocked.example/start"),
                                     GURL("https://blocked.example/next")));
}

TEST_F(AgentServiceOriginGatingTest,
       ReviewWriteableTabNavigationPolicyBannerAndSelfCritic) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  PrefService* pref_service = profile_.GetPrefs();
  ASSERT_NE(nullptr, pref_service);

  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});
  const tabs::TabHandle kWriteTab(1);
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {kWriteTab};
  ASSERT_TRUE(service->StartTask(id, "c1", task));

  const url::Origin kDisallowed =
      url::Origin::Create(GURL("https://disallowed.example"));
  const url::Origin kAlwaysAllowed =
      url::Origin::Create(GURL("https://always.example"));
  ASSERT_TRUE(prefs::AddAlwaysDisallowedOrigin(pref_service, kDisallowed));
  ASSERT_TRUE(prefs::AddAlwaysAllowedOrigin(pref_service, kAlwaysAllowed));

  int policy_calls = 0;
  NavigationReviewDecision next_policy_decision =
      NavigationReviewDecision::kAllow;
  service->SetChromeNavigationPolicyCallbackForTesting(
      base::BindLambdaForTesting(
          [&](const NavigationReviewRequest& req,
              base::OnceCallback<void(NavigationReviewDecision)> cb) {
            ++policy_calls;
            std::move(cb).Run(next_policy_decision);
          }));

  int banner_calls = 0;
  bool next_banner_allow = false;
  service->SetNavigationPermissionBannerCallback(
      base::BindLambdaForTesting([&](const NavigationReviewRequest& req,
                                     base::OnceCallback<void(bool)> cb) {
        ++banner_calls;
        std::move(cb).Run(next_banner_allow);
        return base::OnceClosure();
      }));

  std::vector<NavigationReviewRequest> dispatched_requests;
  service->SetNavigationReviewDispatchCallback(
      base::BindLambdaForTesting([&](const NavigationReviewRequest& req) {
        dispatched_requests.push_back(req);
        return NavigationReviewDispatchResult::kDispatched;
      }));

  auto run_review = [&](const GURL& source, const GURL& dest, bool is_api) {
    base::test::TestFuture<bool> future;
    std::string req_id = service->ReviewWriteableTabNavigation(
        kWriteTab, source, dest, /*is_redirect=*/false, is_api,
        future.GetCallback());
    EXPECT_TRUE(req_id.empty());
    EXPECT_FALSE(future.IsReady());
    return future.Get();
  };

  // Always-disallowed and always-allowed short-circuit before Chrome policy.
  EXPECT_FALSE(run_review(GURL("about:blank"),
                          GURL("https://disallowed.example/a"),
                          /*is_api=*/true));
  EXPECT_FALSE(run_review(GURL("about:blank"),
                          GURL("https://disallowed.example/b"),
                          /*is_api=*/false));
  EXPECT_TRUE(run_review(GURL("about:blank"), GURL("https://always.example/a"),
                         /*is_api=*/true));
  EXPECT_EQ(0, policy_calls);
  EXPECT_TRUE(dispatched_requests.empty());

  // Chrome policy kDeny blocks without invoking self-critic or banner.
  next_policy_decision = NavigationReviewDecision::kDeny;
  EXPECT_FALSE(run_review(GURL("about:blank"),
                          GURL("https://chrome-denied.example/"),
                          /*is_api=*/false));
  EXPECT_EQ(1, policy_calls);
  EXPECT_EQ(0, banner_calls);
  EXPECT_TRUE(dispatched_requests.empty());

  // Chrome policy kPrompt invokes banner; user approval grants kUser origin.
  next_policy_decision = NavigationReviewDecision::kPrompt;
  next_banner_allow = true;
  EXPECT_TRUE(run_review(GURL("about:blank"),
                         GURL("https://chrome-prompted.example/"),
                         /*is_api=*/false));
  EXPECT_EQ(2, policy_calls);
  EXPECT_EQ(1, banner_calls);
  EXPECT_TRUE(dispatched_requests.empty());
  // Second navigation to the user-approved origin fast-paths.
  EXPECT_TRUE(run_review(GURL("about:blank"),
                         GURL("https://chrome-prompted.example/next"),
                         /*is_api=*/true));
  EXPECT_EQ(2, policy_calls);

  // Chrome policy kAllow forwards to agent self-critic.
  next_policy_decision = NavigationReviewDecision::kAllow;
  {
    base::test::TestFuture<bool> result;
    std::string req_id = service->ReviewWriteableTabNavigation(
        kWriteTab, GURL("https://start.example/"),
        GURL("https://critic-allow.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/true, result.GetCallback());
    ASSERT_FALSE(req_id.empty());
    EXPECT_FALSE(result.IsReady());
    ASSERT_EQ(1u, dispatched_requests.size());
    EXPECT_EQ(req_id, dispatched_requests.back().request_id);
    // Another extension cannot respond to this request.
    EXPECT_FALSE(service->RespondToNavigationReview(
        "other-extension", req_id, NavigationReviewDecision::kAllow));
    EXPECT_TRUE(service->RespondToNavigationReview(
        id, req_id, NavigationReviewDecision::kAllow));
    // Callback is posted asynchronously rather than invoked synchronously.
    EXPECT_FALSE(result.IsReady());
    EXPECT_TRUE(result.Get());
    // Duplicate response is rejected.
    EXPECT_FALSE(service->RespondToNavigationReview(
        id, req_id, NavigationReviewDecision::kDeny));
  }

  // Subsequent navigation to a self-critic (`kAgent`) approved origin STILL
  // runs Chrome's policy stub (so an agent cannot cache past Chrome policy),
  // but skips a second self-critic dispatch when Chrome returns `kAllow`.
  {
    const int policy_calls_before = policy_calls;
    const size_t dispatches_before = dispatched_requests.size();
    next_policy_decision = NavigationReviewDecision::kAllow;
    EXPECT_TRUE(run_review(GURL("https://start.example/"),
                           GURL("https://critic-allow.example/second"),
                           /*is_api=*/true));
    EXPECT_EQ(policy_calls_before + 1, policy_calls);
    EXPECT_EQ(dispatches_before, dispatched_requests.size());

    // Chrome policy can still deny a specific URL on a `kAgent`-approved
    // origin.
    next_policy_decision = NavigationReviewDecision::kDeny;
    EXPECT_FALSE(run_review(GURL("https://start.example/"),
                            GURL("https://critic-allow.example/blocked"),
                            /*is_api=*/true));
    EXPECT_EQ(policy_calls_before + 2, policy_calls);
    next_policy_decision = NavigationReviewDecision::kAllow;
  }

  // Self-critic kDeny cancels navigation.
  {
    base::test::TestFuture<bool> result;
    std::string req_id = service->ReviewWriteableTabNavigation(
        kWriteTab, GURL("https://start.example/"),
        GURL("https://critic-deny.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/false, result.GetCallback());
    ASSERT_FALSE(req_id.empty());
    EXPECT_TRUE(service->RespondToNavigationReview(
        id, req_id, NavigationReviewDecision::kDeny));
    EXPECT_FALSE(result.IsReady());
    EXPECT_FALSE(result.Get());
  }

  // Self-critic kPrompt invokes banner and records kUser provenance on allow.
  next_banner_allow = true;
  {
    base::test::TestFuture<bool> result;
    std::string req_id = service->ReviewWriteableTabNavigation(
        kWriteTab, GURL("https://start.example/"),
        GURL("https://critic-prompt.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/false, result.GetCallback());
    ASSERT_FALSE(req_id.empty());
    EXPECT_TRUE(service->RespondToNavigationReview(
        id, req_id, NavigationReviewDecision::kPrompt));
    EXPECT_FALSE(result.IsReady());
    EXPECT_TRUE(result.Get());
    EXPECT_EQ(2, banner_calls);
  }

  // Verify provenance recorded in `GetTaskAllowedOrigins()`.
  std::optional<std::vector<AllowedOriginEntry>> allowed =
      service->GetTaskAllowedOrigins(id, "c1");
  ASSERT_TRUE(allowed.has_value());
  EXPECT_THAT(
      *allowed,
      testing::ElementsAre(
          AllowedOriginEntry{kAlwaysAllowed, OriginPermissionSource::kUser},
          AllowedOriginEntry{
              url::Origin::Create(GURL("https://chrome-prompted.example")),
              OriginPermissionSource::kUser},
          AllowedOriginEntry{
              url::Origin::Create(GURL("https://critic-allow.example")),
              OriginPermissionSource::kAgent},
          AllowedOriginEntry{
              url::Origin::Create(GURL("https://critic-prompt.example")),
              OriginPermissionSource::kUser}));

  // Stopping the task cancels any in-flight self-critic review (blocking API
  // navigations) asynchronously without reentrancy.
  {
    base::test::TestFuture<bool> result;
    std::string req_id = service->ReviewWriteableTabNavigation(
        kWriteTab, GURL("https://start.example/"),
        GURL("https://pending.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/true, result.GetCallback());
    ASSERT_FALSE(req_id.empty());
    ASSERT_TRUE(service->StopTask(id, "c1"));
    EXPECT_FALSE(result.IsReady());
    EXPECT_FALSE(result.Get());
  }
}

TEST_F(AgentServiceOriginGatingTest,
       NavigationReviewLifecyclePauseRevocationCancelUnloadAndDispatchResults) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  PrefService* pref_service = profile_.GetPrefs();
  ASSERT_NE(nullptr, pref_service);

  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});
  const tabs::TabHandle kWriteTab(1);
  const tabs::TabHandle kOtherTab(2);
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {kWriteTab, kOtherTab};
  ASSERT_TRUE(service->StartTask(id, "c1", task));

  // Unowned plain tab never gets blocked even for non-HTTP(S) or disallowed
  // origins on renderer-initiated navigations.
  ASSERT_TRUE(prefs::AddAlwaysDisallowedOrigin(
      pref_service, url::Origin::Create(GURL("https://blocked.example"))));
  {
    base::test::TestFuture<bool> result;
    std::string req_id = service->ReviewWriteableTabNavigation(
        tabs::TabHandle(99), GURL("https://start.example/"),
        GURL("https://blocked.example/"), /*is_redirect=*/true,
        /*is_api_initiated=*/false, result.GetCallback());
    EXPECT_TRUE(req_id.empty());
    EXPECT_FALSE(result.IsReady());
    EXPECT_TRUE(result.Get());
  }
  {
    base::test::TestFuture<bool> result;
    std::string req_id = service->ReviewWriteableTabNavigation(
        tabs::TabHandle(99), GURL("https://start.example/"),
        GURL("mailto:user@example.com"), /*is_redirect=*/true,
        /*is_api_initiated=*/false, result.GetCallback());
    EXPECT_TRUE(req_id.empty());
    EXPECT_FALSE(result.IsReady());
    EXPECT_TRUE(result.Get());
  }

  // Dispatch fallback: kNoListener blocks API and allows renderer; kFailed
  // fails closed for BOTH API and renderer.
  NavigationReviewDispatchResult dispatch_result =
      NavigationReviewDispatchResult::kNoListener;
  service->SetNavigationReviewDispatchCallback(base::BindLambdaForTesting(
      [&](const NavigationReviewRequest&) { return dispatch_result; }));
  {
    base::test::TestFuture<bool> api_res;
    base::test::TestFuture<bool> renderer_res;
    EXPECT_TRUE(service
                    ->ReviewWriteableTabNavigation(
                        kWriteTab, GURL("https://start.example/"),
                        GURL("https://nolistener.example/"),
                        /*is_redirect=*/false, /*is_api_initiated=*/true,
                        api_res.GetCallback())
                    .empty());
    EXPECT_TRUE(service
                    ->ReviewWriteableTabNavigation(
                        kWriteTab, GURL("https://start.example/"),
                        GURL("https://nolistener.example/"),
                        /*is_redirect=*/false, /*is_api_initiated=*/false,
                        renderer_res.GetCallback())
                    .empty());
    EXPECT_FALSE(api_res.Get());
    EXPECT_TRUE(renderer_res.Get());
  }
  dispatch_result = NavigationReviewDispatchResult::kFailed;
  {
    base::test::TestFuture<bool> api_res;
    base::test::TestFuture<bool> renderer_res;
    EXPECT_TRUE(service
                    ->ReviewWriteableTabNavigation(
                        kWriteTab, GURL("https://start.example/"),
                        GURL("https://dispatch-fail.example/"),
                        /*is_redirect=*/false, /*is_api_initiated=*/true,
                        api_res.GetCallback())
                    .empty());
    EXPECT_TRUE(service
                    ->ReviewWriteableTabNavigation(
                        kWriteTab, GURL("https://start.example/"),
                        GURL("https://dispatch-fail.example/"),
                        /*is_redirect=*/false, /*is_api_initiated=*/false,
                        renderer_res.GetCallback())
                    .empty());
    EXPECT_FALSE(api_res.Get());
    EXPECT_FALSE(renderer_res.Get());
  }

  // Switch dispatcher to kDispatched and install a cancelable async banner.
  dispatch_result = NavigationReviewDispatchResult::kDispatched;
  int banner_cancel_count = 0;
  base::OnceCallback<void(bool)> pending_banner_cb;
  service->SetNavigationPermissionBannerCallback(base::BindLambdaForTesting(
      [&](const NavigationReviewRequest&,
          base::OnceCallback<void(bool)> cb) -> base::OnceClosure {
        pending_banner_cb = std::move(cb);
        return base::BindLambdaForTesting([&]() { ++banner_cancel_count; });
      }));

  // 1) PauseTabActuation fails closed (false) for ALL already-in-flight
  // reviews (both API and renderer-initiated, since they started before user
  // takeover) asynchronously, and cancels any open banner.
  {
    base::test::TestFuture<bool> api_res;
    base::test::TestFuture<bool> renderer_res;
    std::string api_req = service->ReviewWriteableTabNavigation(
        kWriteTab, GURL("https://start.example/"),
        GURL("https://pause-api.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/true, api_res.GetCallback());
    std::string renderer_req = service->ReviewWriteableTabNavigation(
        kWriteTab, GURL("https://start.example/"),
        GURL("https://pause-renderer.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/false, renderer_res.GetCallback());
    ASSERT_FALSE(api_req.empty());
    ASSERT_FALSE(renderer_req.empty());
    ASSERT_TRUE(service->RespondToNavigationReview(
        id, renderer_req, NavigationReviewDecision::kPrompt));
    EXPECT_TRUE(pending_banner_cb);

    ASSERT_TRUE(service->PauseTabActuation(kWriteTab));
    EXPECT_FALSE(api_res.IsReady());
    EXPECT_FALSE(renderer_res.IsReady());
    EXPECT_EQ(1, banner_cancel_count);
    EXPECT_FALSE(api_res.Get());
    EXPECT_FALSE(renderer_res.Get());
    // Late banner callback after pause is ignored and does not grant origin.
    std::move(pending_banner_cb).Run(true);
    EXPECT_TRUE(service->GetTaskAllowedOrigins(id, "c1")->empty());

    // New renderer navigations started AFTER pause still proceed.
    base::test::TestFuture<bool> post_pause_renderer_res;
    EXPECT_TRUE(service
                    ->ReviewWriteableTabNavigation(
                        kWriteTab, GURL("https://start.example/"),
                        GURL("https://post-pause-renderer.example/"),
                        /*is_redirect=*/false, /*is_api_initiated=*/false,
                        post_pause_renderer_res.GetCallback())
                    .empty());
    EXPECT_TRUE(post_pause_renderer_res.Get());

    ASSERT_TRUE(service->ResumeTabActuation(kWriteTab));
  }

  // 2) CancelPendingNavigationReview (throttle destruction) cancels open
  // banner without invoking the navigation callback.
  {
    bool callback_called = false;
    std::string req_id = service->ReviewWriteableTabNavigation(
        kWriteTab, GURL("https://start.example/"),
        GURL("https://cancel-banner.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/false,
        base::BindLambdaForTesting([&](bool) { callback_called = true; }));
    ASSERT_FALSE(req_id.empty());
    ASSERT_TRUE(service->RespondToNavigationReview(
        id, req_id, NavigationReviewDecision::kPrompt));
    service->CancelPendingNavigationReview(req_id);
    base::RunLoop().RunUntilIdle();
    EXPECT_FALSE(callback_called);
    EXPECT_EQ(2, banner_cancel_count);
  }

  // 3) UpdateTaskPermissions revoking write access fails closed (false) for
  // ALL already-in-flight reviews and prevents late self-critic responses from
  // granting origins.
  {
    base::test::TestFuture<bool> api_res;
    base::test::TestFuture<bool> renderer_res;
    std::string api_req = service->ReviewWriteableTabNavigation(
        kWriteTab, GURL("https://start.example/"),
        GURL("https://revoke-api.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/true, api_res.GetCallback());
    std::string renderer_req = service->ReviewWriteableTabNavigation(
        kWriteTab, GURL("https://start.example/"),
        GURL("https://revoke-renderer.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/false, renderer_res.GetCallback());
    ASSERT_FALSE(api_req.empty());
    ASSERT_FALSE(renderer_req.empty());

    Agent::Conversation::Permissions updated;
    updated.allowed_write_tabs = {kOtherTab};
    ASSERT_TRUE(service->UpdateTaskPermissions(id, "c1", std::move(updated)));
    EXPECT_FALSE(api_res.IsReady());
    EXPECT_FALSE(renderer_res.IsReady());
    EXPECT_FALSE(api_res.Get());
    EXPECT_FALSE(renderer_res.Get());
    EXPECT_FALSE(service->RespondToNavigationReview(
        id, api_req, NavigationReviewDecision::kAllow));
    EXPECT_TRUE(service->GetTaskAllowedOrigins(id, "c1")->empty());
  }

  // 4) StopTask and SetConversations fail closed (false) for both API and
  // renderer reviews that were already in flight.
  {
    base::test::TestFuture<bool> api_res;
    base::test::TestFuture<bool> renderer_res;
    std::string api_req = service->ReviewWriteableTabNavigation(
        kOtherTab, GURL("https://start.example/"),
        GURL("https://drop-conv-api.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/true, api_res.GetCallback());
    std::string renderer_req = service->ReviewWriteableTabNavigation(
        kOtherTab, GURL("https://start.example/"),
        GURL("https://drop-conv-renderer.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/false, renderer_res.GetCallback());
    ASSERT_FALSE(api_req.empty());
    ASSERT_FALSE(renderer_req.empty());
    ASSERT_TRUE(service->SetConversations(id, {}));
    EXPECT_FALSE(api_res.IsReady());
    EXPECT_FALSE(renderer_res.IsReady());
    EXPECT_FALSE(api_res.Get());
    EXPECT_FALSE(renderer_res.Get());
  }

  // 5) OnExtensionUnloaded fails closed (false) for pending reviews of the
  // unloaded agent.
  {
    Agent::Conversation c2;
    c2.id = "c2";
    ASSERT_TRUE(service->SetConversations(id, {c2}));
    Agent::Conversation::Task t2;
    t2.permissions.allowed_write_tabs = {kOtherTab};
    ASSERT_TRUE(service->StartTask(id, "c2", t2));

    base::test::TestFuture<bool> api_res;
    base::test::TestFuture<bool> renderer_res;
    std::string api_req = service->ReviewWriteableTabNavigation(
        kOtherTab, GURL("https://start.example/"),
        GURL("https://unload-agent-api.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/true, api_res.GetCallback());
    std::string renderer_req = service->ReviewWriteableTabNavigation(
        kOtherTab, GURL("https://start.example/"),
        GURL("https://unload-agent-renderer.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/false, renderer_res.GetCallback());
    ASSERT_FALSE(api_req.empty());
    ASSERT_FALSE(renderer_req.empty());
    scoped_refptr<const extensions::Extension> ext =
        extensions::ExtensionRegistry::Get(&profile_)
            ->enabled_extensions()
            .GetByID(id);
    ASSERT_TRUE(ext);
    UnloadExtension(ext);
    EXPECT_FALSE(api_res.IsReady());
    EXPECT_FALSE(renderer_res.IsReady());
    EXPECT_FALSE(api_res.Get());
    EXPECT_FALSE(renderer_res.Get());
  }
}

TEST(AgentServiceNavigationReviewTimeoutTest, SelfCriticTimeoutFailsClosed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kAgents, extensions_features::kApiAgent,
       features::kAgentsOriginGating},
      {});
  extensions::ScopedCurrentChannel current_channel(
      version_info::Channel::STABLE);
  content::BrowserTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  TestingProfile profile;

  AgentService* service = AgentServiceFactory::GetForProfile(&profile);
  ASSERT_NE(nullptr, service);
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Timeout Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  auto* registry = extensions::ExtensionRegistry::Get(&profile);
  registry->AddEnabled(extension);
  registry->TriggerOnLoaded(extension.get());

  Agent::Conversation conv;
  conv.id = "c1";
  ASSERT_TRUE(service->SetConversations(extension->id(), {conv}));
  const tabs::TabHandle kWriteTab(1);
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {kWriteTab};
  ASSERT_TRUE(service->StartTask(extension->id(), "c1", task));

  service->SetNavigationReviewDispatchCallback(
      base::BindLambdaForTesting([](const NavigationReviewRequest&) {
        return NavigationReviewDispatchResult::kDispatched;
      }));

  base::test::TestFuture<bool> result;
  std::string req_id = service->ReviewWriteableTabNavigation(
      kWriteTab, GURL("https://start.example/"),
      GURL("https://timeout.example/"), /*is_redirect=*/false,
      /*is_api_initiated=*/true, result.GetCallback());
  ASSERT_FALSE(req_id.empty());
  EXPECT_FALSE(result.IsReady());

  task_environment.FastForwardBy(base::Seconds(29));
  EXPECT_FALSE(result.IsReady());

  task_environment.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(result.Get());
  // Late response after timeout is rejected.
  EXPECT_FALSE(service->RespondToNavigationReview(
      extension->id(), req_id, NavigationReviewDecision::kAllow));
}

TEST_F(AgentServiceOriginGatingTest,
       PerAgentOriginSettingsAndFourLayerPrecedence) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  PrefService* pref_service = profile_.GetPrefs();
  ASSERT_NE(nullptr, pref_service);

  const extensions::ExtensionId id1 =
      LoadAgentWithConversations(service, {"c1"});
  scoped_refptr<const extensions::Extension> ext2 =
      extensions::ExtensionBuilder("Agent Two")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(ext2);
  Agent::Conversation c2;
  c2.id = "c2";
  ASSERT_TRUE(service->SetConversations(ext2->id(), {c2}));

  const tabs::TabHandle kTab1(1);
  const tabs::TabHandle kTab2(2);
  Agent::Conversation::Task task1;
  task1.permissions.allowed_write_tabs = {kTab1};
  ASSERT_TRUE(service->StartTask(id1, "c1", task1));
  Agent::Conversation::Task task2;
  task2.permissions.allowed_write_tabs = {kTab2};
  ASSERT_TRUE(service->StartTask(ext2->id(), "c2", task2));

  const url::Origin kPolicyDisallowed =
      url::Origin::Create(GURL("https://policy-block.example"));
  const url::Origin kUserDisallowed =
      url::Origin::Create(GURL("https://user-block.example"));
  const url::Origin kAgentDisallowed =
      url::Origin::Create(GURL("https://agent-block.example"));
  const url::Origin kAgentAllowed =
      url::Origin::Create(GURL("https://agent-allow.example"));
  const url::Origin kChromeDenied =
      url::Origin::Create(GURL("https://chrome-deny.example"));

  service->SetEnterprisePolicyDisallowedOriginsForTesting({kPolicyDisallowed});
  ASSERT_TRUE(prefs::AddAlwaysDisallowedOrigin(pref_service, kUserDisallowed));

  // Agent 1 sets its own per-agent origin settings; unknown agent and invalid
  // origins (non-HTTP(S), opaque, port 0, or over list limit) fail.
  EXPECT_EQ(std::nullopt, service->GetAgentOriginSettings("unknown"));
  EXPECT_EQ(
      std::nullopt,
      service->SetAgentOriginSettings(
          "unknown", std::vector<url::Origin>{kAgentAllowed}, std::nullopt));
  EXPECT_EQ(std::nullopt, service->SetAgentOriginSettings(
                              id1,
                              std::vector<url::Origin>{url::Origin::Create(
                                  GURL("chrome://settings"))},
                              std::nullopt));
  EXPECT_EQ(std::nullopt, service->SetAgentOriginSettings(
                              id1,
                              std::vector<url::Origin>{url::Origin::Create(
                                  GURL("https://example.com:0"))},
                              std::nullopt));
  EXPECT_EQ(std::nullopt,
            service->SetAgentOriginSettings(
                id1, std::nullopt, std::vector<url::Origin>{url::Origin()}));
  {
    std::vector<url::Origin> too_many;
    too_many.reserve(kMaxPerAgentOriginListSize + 1);
    for (size_t i = 0; i <= kMaxPerAgentOriginListSize; ++i) {
      too_many.push_back(url::Origin::Create(
          GURL("https://site" + base::NumberToString(i) + ".example")));
    }
    EXPECT_EQ(std::nullopt,
              service->SetAgentOriginSettings(id1, too_many, std::nullopt));
  }

  std::optional<AgentOriginSettings> updated = service->SetAgentOriginSettings(
      id1,
      std::vector<url::Origin>{kPolicyDisallowed, kUserDisallowed,
                               kAgentAllowed, kAgentAllowed, kAgentDisallowed,
                               kChromeDenied},
      std::vector<url::Origin>{kAgentDisallowed});
  ASSERT_TRUE(updated.has_value());
  // Deduplicated and disallow takes precedence over allow within agent lists.
  EXPECT_THAT(updated->always_allowed_origins,
              testing::ElementsAre(kPolicyDisallowed, kUserDisallowed,
                                   kAgentAllowed, kChromeDenied));
  EXPECT_THAT(updated->always_disallowed_origins,
              testing::ElementsAre(kAgentDisallowed));
  // Global user settings are untouched by per-agent updates.
  EXPECT_TRUE(prefs::GetAlwaysAllowedOrigins(pref_service).empty());
  EXPECT_THAT(prefs::GetAlwaysDisallowedOrigins(pref_service),
              testing::ElementsAre(kUserDisallowed));

  int policy_calls = 0;
  int critic_calls = 0;
  service->SetChromeNavigationPolicyCallbackForTesting(
      base::BindLambdaForTesting(
          [&](const NavigationReviewRequest& req,
              base::OnceCallback<void(NavigationReviewDecision)> cb) {
            ++policy_calls;
            const url::Origin dest = url::Origin::Create(req.destination_url);
            if (dest == kChromeDenied) {
              std::move(cb).Run(NavigationReviewDecision::kDeny);
              return;
            }
            std::move(cb).Run(NavigationReviewDecision::kAllow);
          }));
  service->SetNavigationReviewDispatchCallback(
      base::BindLambdaForTesting([&](const NavigationReviewRequest&) {
        ++critic_calls;
        return NavigationReviewDispatchResult::kDispatched;
      }));

  auto run_review = [&](tabs::TabHandle tab, const GURL& dest) {
    base::test::TestFuture<bool> future;
    std::string req_id = service->ReviewWriteableTabNavigation(
        tab, GURL("https://start.example/"), dest, /*is_redirect=*/false,
        /*is_api_initiated=*/true, future.GetCallback());
    EXPECT_TRUE(req_id.empty());
    EXPECT_FALSE(future.IsReady());
    return future.Get();
  };

  // Layer 1 (enterprise policy) & Layer 2 (global user) disallow block even
  // when listed in Agent 1's per-agent always_allowed.
  EXPECT_FALSE(run_review(kTab1, GURL("https://policy-block.example/")));
  EXPECT_FALSE(run_review(kTab1, GURL("https://user-block.example/")));
  // Layer 4 (per-agent disallow) blocks Agent 1 without blocking Agent 2.
  EXPECT_FALSE(run_review(kTab1, GURL("https://agent-block.example/")));
  EXPECT_EQ(0, policy_calls);

  // Layer 3 (Chrome policy) still runs BEFORE Agent 1's per-agent allow list
  // and can deny an origin Agent 1 put in its own per-agent always_allowed.
  EXPECT_FALSE(run_review(kTab1, GURL("https://chrome-deny.example/")));
  EXPECT_EQ(1, policy_calls);
  EXPECT_EQ(0, critic_calls);

  // When Chrome policy returns kAllow, Agent 1's per-agent always_allowed
  // allows immediately without invoking the self-critic.
  EXPECT_TRUE(run_review(kTab1, GURL("https://agent-allow.example/")));
  EXPECT_EQ(2, policy_calls);
  EXPECT_EQ(0, critic_calls);

  // Agent 2 does NOT inherit Agent 1's per-agent always_allowed (it reaches
  // the self-critic instead).
  {
    base::test::TestFuture<bool> future;
    std::string req_id = service->ReviewWriteableTabNavigation(
        kTab2, GURL("https://start.example/"),
        GURL("https://agent-allow.example/"), /*is_redirect=*/false,
        /*is_api_initiated=*/true, future.GetCallback());
    EXPECT_FALSE(req_id.empty());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(1, critic_calls);
    service->CancelPendingNavigationReview(req_id);
  }

  // `GetTaskAllowedOrigins()` includes Agent 1's effective per-agent allowed
  // origins with `kAgent` provenance, excluding policy/user/agent disallowed.
  std::optional<std::vector<AllowedOriginEntry>> allowed1 =
      service->GetTaskAllowedOrigins(id1, "c1");
  ASSERT_TRUE(allowed1.has_value());
  EXPECT_THAT(
      *allowed1,
      testing::ElementsAre(
          AllowedOriginEntry{kAgentAllowed, OriginPermissionSource::kAgent},
          AllowedOriginEntry{kChromeDenied, OriginPermissionSource::kAgent}));

  // Stored in `ExtensionPrefs`, so uninstalling an agent automatically deletes
  // its per-agent origin settings without affecting other agents.
  extensions::ExtensionPrefs* ext_prefs =
      extensions::ExtensionPrefs::Get(&profile_);
  ASSERT_NE(nullptr, ext_prefs);
  ASSERT_TRUE(service->SetAgentOriginSettings(
      ext2->id(), std::vector<url::Origin>{kAgentAllowed}, std::nullopt));
  ASSERT_TRUE(service->SetAgentOriginSettings(
      id1, std::vector<url::Origin>{kAgentAllowed}, std::nullopt));
  ext_prefs->DeleteExtensionPrefs(id1);
  std::optional<AgentOriginSettings> after_delete =
      service->GetAgentOriginSettings(id1);
  ASSERT_TRUE(after_delete.has_value());
  EXPECT_TRUE(after_delete->always_allowed_origins.empty());
  EXPECT_TRUE(after_delete->always_disallowed_origins.empty());
  std::optional<AgentOriginSettings> ext2_settings =
      service->GetAgentOriginSettings(ext2->id());
  ASSERT_TRUE(ext2_settings.has_value());
  EXPECT_THAT(ext2_settings->always_allowed_origins,
              testing::ElementsAre(kAgentAllowed));
}

TEST_F(AgentServiceTest, GetTaskAllowedOriginsTracksProvenanceAndPrecedence) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  PrefService* pref_service = profile_.GetPrefs();
  ASSERT_NE(nullptr, pref_service);

  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});

  // Unknown agent, unknown conversation, or no active task returns nullopt.
  EXPECT_EQ(std::nullopt, service->GetTaskAllowedOrigins("unknown", "c1"));
  EXPECT_EQ(std::nullopt, service->GetTaskAllowedOrigins(id, "missing"));
  EXPECT_EQ(std::nullopt, service->GetTaskAllowedOrigins(id, "c1"));

  const url::Origin kAgentOrigin =
      url::Origin::Create(GURL("https://a-agent.example"));
  const url::Origin kChromeOrigin =
      url::Origin::Create(GURL("https://b-chrome.example"));
  const url::Origin kUserOrigin =
      url::Origin::Create(GURL("https://c-user.example"));
  const url::Origin kSettingsOrigin =
      url::Origin::Create(GURL("https://d-settings.example"));
  const url::Origin kEnterpriseOrigin =
      url::Origin::Create(GURL("https://e-enterprise.example"));
  const url::Origin kDisallowedOrigin =
      url::Origin::Create(GURL("https://f-disallowed.example"));

  Agent::Conversation::Task task;
  task.permissions.allowed_origins = {kChromeOrigin, kUserOrigin,
                                      kEnterpriseOrigin, kDisallowedOrigin};
  task.permissions.allowed_origin_sources = {
      {kChromeOrigin, OriginPermissionSource::kChrome},
      {kEnterpriseOrigin, OriginPermissionSource::kAgent},
  };
  ASSERT_TRUE(service->StartTask(id, "c1", task));

  ASSERT_TRUE(service->GrantTaskOriginPermission(
      id, "c1", kAgentOrigin, OriginPermissionSource::kAgent));
  // Higher-precedence grant upgrades an existing task origin, while lower does
  // not downgrade it.
  ASSERT_TRUE(service->GrantTaskOriginPermission(
      id, "c1", kChromeOrigin, OriginPermissionSource::kAgent));
  ASSERT_TRUE(prefs::AddAlwaysAllowedOrigin(pref_service, kSettingsOrigin));
  ASSERT_TRUE(
      prefs::AddAlwaysDisallowedOrigin(pref_service, kDisallowedOrigin));
  EXPECT_FALSE(service->GrantTaskOriginPermission(
      id, "c1", kDisallowedOrigin, OriginPermissionSource::kUser));
  service->SetEnterprisePolicyAllowedOriginsForTesting(
      {kEnterpriseOrigin, kDisallowedOrigin});

  std::optional<std::vector<AllowedOriginEntry>> allowed =
      service->GetTaskAllowedOrigins(id, "c1");
  ASSERT_TRUE(allowed.has_value());
  EXPECT_THAT(
      *allowed,
      testing::ElementsAre(
          AllowedOriginEntry{kAgentOrigin, OriginPermissionSource::kAgent},
          AllowedOriginEntry{kChromeOrigin, OriginPermissionSource::kChrome},
          AllowedOriginEntry{kUserOrigin, OriginPermissionSource::kUser},
          AllowedOriginEntry{kSettingsOrigin, OriginPermissionSource::kUser},
          AllowedOriginEntry{kEnterpriseOrigin,
                             OriginPermissionSource::kEnterprisePolicy}));

  // Upgrading `kAgentOrigin` via settings elevates its reported source to
  // `kUser`.
  ASSERT_TRUE(prefs::AddAlwaysAllowedOrigin(pref_service, kAgentOrigin));
  allowed = service->GetTaskAllowedOrigins(id, "c1");
  ASSERT_TRUE(allowed.has_value());
  EXPECT_EQ(OriginPermissionSource::kUser, (*allowed)[0].granted_by);
}

TEST_F(AgentServiceTest, GetTaskAllowedOriginsSnapshotsOnStopTask) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  PrefService* pref_service = profile_.GetPrefs();
  ASSERT_NE(nullptr, pref_service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1", "c2"});

  // Conversations that have never run a task have no allowed-origins snapshot.
  EXPECT_EQ(std::nullopt, service->GetTaskAllowedOrigins(id, "c1"));
  EXPECT_EQ(std::nullopt, service->GetTaskAllowedOrigins(id, "c2"));

  const url::Origin kUserOrigin =
      url::Origin::Create(GURL("https://a-user.example"));
  const url::Origin kAgentOrigin =
      url::Origin::Create(GURL("https://b-agent.example"));
  const url::Origin kSettingsOrigin =
      url::Origin::Create(GURL("https://c-settings.example"));
  const url::Origin kLaterSettingsOrigin =
      url::Origin::Create(GURL("https://d-later.example"));

  ASSERT_TRUE(prefs::AddAlwaysAllowedOrigin(pref_service, kSettingsOrigin));
  Agent::Conversation::Task task;
  task.permissions.allowed_origins = {kUserOrigin};
  ASSERT_TRUE(service->StartTask(id, "c1", task));
  ASSERT_TRUE(service->GrantTaskOriginPermission(
      id, "c1", kAgentOrigin, OriginPermissionSource::kAgent));

  // Stopping the task snapshots the effective allowed origins and sources.
  ASSERT_TRUE(service->StopTask(id, "c1"));

  // Subsequent changes to settings do not mutate the finished-task snapshot.
  prefs::RemoveAlwaysAllowedOrigin(pref_service, kSettingsOrigin);
  ASSERT_TRUE(
      prefs::AddAlwaysAllowedOrigin(pref_service, kLaterSettingsOrigin));
  ASSERT_TRUE(prefs::AddAlwaysDisallowedOrigin(pref_service, kUserOrigin));

  std::optional<std::vector<AllowedOriginEntry>> snapshot =
      service->GetTaskAllowedOrigins(id, "c1");
  ASSERT_TRUE(snapshot.has_value());
  EXPECT_THAT(
      *snapshot,
      testing::ElementsAre(
          AllowedOriginEntry{kUserOrigin, OriginPermissionSource::kUser},
          AllowedOriginEntry{kAgentOrigin, OriginPermissionSource::kAgent},
          AllowedOriginEntry{kSettingsOrigin, OriginPermissionSource::kUser}));

  // Mirroring conversation metadata via SetConversations preserves the
  // snapshot on finished conversations.
  Agent::Conversation updated_c1;
  updated_c1.id = "c1";
  updated_c1.title = u"Finished";
  updated_c1.status = Agent::Conversation::Status::kFinished;
  Agent::Conversation updated_c2;
  updated_c2.id = "c2";
  updated_c2.title = u"Second";
  ASSERT_TRUE(service->SetConversations(id, {updated_c1, updated_c2}));
  snapshot = service->GetTaskAllowedOrigins(id, "c1");
  ASSERT_TRUE(snapshot.has_value());
  EXPECT_EQ(3u, snapshot->size());

  // Stopping a task with zero allowed origins snapshots an empty list rather
  // than std::nullopt.
  prefs::RemoveAlwaysAllowedOrigin(pref_service, kLaterSettingsOrigin);
  ASSERT_TRUE(service->StartTask(id, "c2", Agent::Conversation::Task()));
  ASSERT_TRUE(service->StopTask(id, "c2"));
  std::optional<std::vector<AllowedOriginEntry>> empty_snapshot =
      service->GetTaskAllowedOrigins(id, "c2");
  ASSERT_TRUE(empty_snapshot.has_value());
  EXPECT_THAT(*empty_snapshot, testing::IsEmpty());

  // Starting a new task in `c1` replaces the finished-task snapshot with live
  // origins for the new task.
  prefs::RemoveAlwaysDisallowedOrigin(pref_service, kUserOrigin);
  Agent::Conversation::Task next_task;
  next_task.permissions.allowed_origins = {kLaterSettingsOrigin};
  ASSERT_TRUE(service->StartTask(id, "c1", next_task));
  std::optional<std::vector<AllowedOriginEntry>> live =
      service->GetTaskAllowedOrigins(id, "c1");
  ASSERT_TRUE(live.has_value());
  EXPECT_THAT(*live, testing::ElementsAre(AllowedOriginEntry{
                         kLaterSettingsOrigin, OriginPermissionSource::kUser}));
}

TEST_F(AgentServiceTest, SetTabStatesValidationAndAtomicity) {
  using Activity = Agent::Conversation::Task::TabState;
  using State = TabActivityState;

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});
  auto set_states = [&](base::flat_map<tabs::TabHandle, Activity> states) {
    return service->SetTabStates(id, "c1", std::move(states));
  };
  auto state = [&](tabs::TabHandle tab) {
    return service->GetTabActivityState(tab);
  };

  const tabs::TabHandle write_tab(10);
  const tabs::TabHandle read_tab(20);
  const tabs::TabHandle unrelated_tab(30);

  EXPECT_EQ(State::kIdle, state(tabs::TabHandle::Null()));
  EXPECT_EQ(State::kIdle, state(write_tab));

  // Unknown agent, unknown conversation, and missing active task (even with an
  // empty map) all fail.
  EXPECT_FALSE(service->SetTabStates("unknown", "c1", {}));
  EXPECT_FALSE(service->SetTabStates(id, "missing", {}));
  EXPECT_FALSE(set_states({}));
  EXPECT_FALSE(set_states({{read_tab, Activity::kReading}}));
  EXPECT_FALSE(set_states({{write_tab, Activity::kWorking}}));

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  // StartTask clears any pre-populated `tab_states` on the incoming Task;
  // write tabs default to kWorking and read-only tabs stay kIdle.
  Agent::Conversation::Task task = MakeTask({write_tab}, {read_tab});
  task.tab_states = {{tabs::TabHandle::Null(), Activity::kReading},
                     {write_tab, Activity::kPaused},
                     {read_tab, Activity::kReading}};
  ASSERT_TRUE(service->StartTask(id, "c1", std::move(task)));
  EXPECT_EQ(1, observer.change_count());
  EXPECT_EQ(State::kWorking, state(write_tab));
  EXPECT_EQ(State::kIdle, state(read_tab));

  // Null handles, unpermitted reading, read-only working/paused, and mixed
  // batches fail atomically without mutating state or notifying observers.
  EXPECT_FALSE(set_states({{tabs::TabHandle::Null(), Activity::kReading}}));
  EXPECT_FALSE(set_states({{unrelated_tab, Activity::kReading}}));
  EXPECT_FALSE(set_states(
      {{write_tab, Activity::kPaused}, {read_tab, Activity::kWorking}}));
  EXPECT_FALSE(set_states({{read_tab, Activity::kPaused}}));
  EXPECT_EQ(1, observer.change_count());
  EXPECT_EQ(State::kWorking, state(write_tab));
  EXPECT_EQ(State::kIdle, state(read_tab));
}

TEST_F(AgentServiceTest, SetTabStatesOverridesAndUserPause) {
  using Activity = Agent::Conversation::Task::TabState;
  using State = TabActivityState;

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});
  auto set_states = [&](base::flat_map<tabs::TabHandle, Activity> states) {
    return service->SetTabStates(id, "c1", std::move(states));
  };
  auto state = [&](tabs::TabHandle tab) {
    return service->GetTabActivityState(tab);
  };

  const tabs::TabHandle write1(10);
  const tabs::TabHandle write2(20);
  const tabs::TabHandle read_tab(30);

  // Pause and resume fail on idle tabs.
  EXPECT_FALSE(service->PauseTabActuation(write1));
  EXPECT_FALSE(service->ResumeTabActuation(write1));

  ASSERT_TRUE(
      service->StartTask(id, "c1", MakeTask({write1, write2}, {read_tab})));

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  // Explicit overrides apply per tab while omitted write tabs keep defaulting
  // to kWorking; repeating identical overrides does not re-notify.
  ASSERT_TRUE(set_states(
      {{write2, Activity::kPaused}, {read_tab, Activity::kReading}}));
  EXPECT_EQ(1, observer.change_count());
  EXPECT_EQ(State::kWorking, state(write1));
  EXPECT_EQ(State::kPausedByAgent, state(write2));
  EXPECT_EQ(State::kReading, state(read_tab));

  ASSERT_TRUE(set_states(
      {{write2, Activity::kPaused}, {read_tab, Activity::kReading}}));
  EXPECT_EQ(1, observer.change_count());

  // Write-permitted tabs may also report kReading; passing {} resets overrides
  // to permission defaults (write -> kWorking, read -> kIdle).
  ASSERT_TRUE(set_states({{write1, Activity::kReading}}));
  EXPECT_EQ(State::kReading, state(write1));
  EXPECT_EQ(State::kWorking, state(write2));
  EXPECT_EQ(State::kIdle, state(read_tab));
  EXPECT_FALSE(service->PauseTabActuation(write1));

  ASSERT_TRUE(set_states({}));
  EXPECT_EQ(State::kWorking, state(write1));
  EXPECT_EQ(State::kWorking, state(write2));
  EXPECT_EQ(State::kIdle, state(read_tab));

  // User pause rejects kPausedByAgent, accepts kWorking (notifying once;
  // repeating is a no-op), stays kPausedByUser across SetTabStates updates,
  // and reveals the current override on resume (notifying once; repeating is a
  // no-op).
  ASSERT_TRUE(set_states({{write2, Activity::kPaused}}));
  const int count_before_pause = observer.change_count();
  EXPECT_FALSE(service->PauseTabActuation(write2));
  EXPECT_EQ(count_before_pause, observer.change_count());

  ASSERT_TRUE(service->PauseTabActuation(write1));
  EXPECT_EQ(count_before_pause + 1, observer.change_count());
  EXPECT_EQ(State::kPausedByUser, state(write1));
  EXPECT_FALSE(service->PauseTabActuation(write1));
  EXPECT_EQ(count_before_pause + 1, observer.change_count());

  ASSERT_TRUE(set_states({{write1, Activity::kReading}}));
  EXPECT_EQ(State::kPausedByUser, state(write1));
  ASSERT_TRUE(set_states({{write1, Activity::kPaused}}));
  EXPECT_EQ(State::kPausedByUser, state(write1));

  const int count_before_resume = observer.change_count();
  ASSERT_TRUE(service->ResumeTabActuation(write1));
  EXPECT_EQ(count_before_resume + 1, observer.change_count());
  EXPECT_EQ(State::kPausedByAgent, state(write1));
  EXPECT_FALSE(service->ResumeTabActuation(write1));
  EXPECT_EQ(count_before_resume + 1, observer.change_count());
}

TEST_F(AgentServiceTest, TabStatesPruningAcrossPermissionsAndTaskLifecycle) {
  using Activity = Agent::Conversation::Task::TabState;
  using State = TabActivityState;

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"});
  auto set_states = [&](base::flat_map<tabs::TabHandle, Activity> states) {
    return service->SetTabStates(id, "c1", std::move(states));
  };
  auto state = [&](tabs::TabHandle tab) {
    return service->GetTabActivityState(tab);
  };

  const tabs::TabHandle tab1(10);
  const tabs::TabHandle tab2(20);
  const tabs::TabHandle tab3(30);
  ASSERT_TRUE(service->StartTask(id, "c1", MakeTask({tab1, tab2})));
  ASSERT_TRUE(service->PauseTabActuation(tab1));
  ASSERT_TRUE(
      set_states({{tab1, Activity::kPaused}, {tab2, Activity::kReading}}));
  EXPECT_EQ(State::kPausedByUser, state(tab1));
  EXPECT_EQ(State::kReading, state(tab2));

  // Downgrading tab1 and tab2 to read-only prunes tab1's kPaused + user pause
  // (to kIdle), preserves tab2's kReading, and newly added write tab3 defaults
  // to kWorking. Re-adding tab1 to allowed_write_tabs starts cleanly in
  // kWorking rather than stale kPausedByUser.
  Agent::Conversation::Permissions updated;
  updated.allowed_read_tabs = {tab1, tab2};
  updated.allowed_write_tabs = {tab3};
  ASSERT_TRUE(service->UpdateTaskPermissions(id, "c1", updated));
  EXPECT_EQ(State::kIdle, state(tab1));
  EXPECT_EQ(State::kReading, state(tab2));
  EXPECT_EQ(State::kWorking, state(tab3));
  const base::flat_map<tabs::TabHandle, Activity> expected_after_update = {
      {tab2, Activity::kReading}};
  EXPECT_EQ(expected_after_update,
            service->GetAgent(id)->conversations[0].active_task->tab_states);

  updated.allowed_write_tabs = {tab1, tab3};
  ASSERT_TRUE(service->UpdateTaskPermissions(id, "c1", updated));
  EXPECT_EQ(State::kWorking, state(tab1));

  // SetConversations preserves active_task overrides when incoming active_task
  // is unset, and prunes unpermitted tab_states when an active_task is passed.
  Agent::Conversation c1_renamed;
  c1_renamed.id = "c1";
  c1_renamed.title = u"Renamed";
  ASSERT_TRUE(service->SetConversations(id, {c1_renamed}));
  EXPECT_EQ(State::kReading, state(tab2));
  EXPECT_EQ(State::kWorking, state(tab3));

  Agent::Conversation c1_with_task;
  c1_with_task.id = "c1";
  c1_with_task.active_task = MakeTask({tab3}, {tab2});
  c1_with_task.active_task->tab_states = {{tab1, Activity::kReading},
                                          {tab2, Activity::kPaused},
                                          {tab3, Activity::kPaused}};
  ASSERT_TRUE(service->SetConversations(id, {c1_with_task}));
  EXPECT_EQ(State::kIdle, state(tab1));
  EXPECT_EQ(State::kIdle, state(tab2));
  EXPECT_EQ(State::kPausedByAgent, state(tab3));
  const base::flat_map<tabs::TabHandle, Activity> expected_after_set = {
      {tab3, Activity::kPaused}};
  EXPECT_EQ(expected_after_set,
            service->GetAgent(id)->conversations[0].active_task->tab_states);

  // StopTask clears all task states (including kReading) and user pauses.
  ASSERT_TRUE(
      set_states({{tab2, Activity::kReading}, {tab3, Activity::kWorking}}));
  ASSERT_TRUE(service->PauseTabActuation(tab3));
  ASSERT_TRUE(service->StopTask(id, "c1"));
  EXPECT_EQ(State::kIdle, state(tab2));
  EXPECT_EQ(State::kIdle, state(tab3));

  // Removing a conversation via SetConversations prunes user pause so
  // re-adding it and starting a task begins in kWorking.
  ASSERT_TRUE(service->StartTask(id, "c1", MakeTask({tab3})));
  ASSERT_TRUE(service->PauseTabActuation(tab3));
  EXPECT_EQ(State::kPausedByUser, state(tab3));
  ASSERT_TRUE(service->SetConversations(id, {}));
  EXPECT_EQ(State::kIdle, state(tab3));

  Agent::Conversation c1_restored;
  c1_restored.id = "c1";
  ASSERT_TRUE(service->SetConversations(id, {c1_restored}));
  ASSERT_TRUE(service->StartTask(id, "c1", MakeTask({tab3})));
  EXPECT_EQ(State::kWorking, state(tab3));

  // Unloading the agent extension prunes user pause.
  ASSERT_TRUE(service->PauseTabActuation(tab3));
  EXPECT_EQ(State::kPausedByUser, state(tab3));
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionRegistry::Get(&profile_)
          ->enabled_extensions()
          .GetByID(id);
  ASSERT_TRUE(extension);
  UnloadExtension(extension);
  EXPECT_EQ(State::kIdle, state(tab3));
}

TEST_F(AgentServiceTest, TabActivityStatePrecedenceAcrossAgents) {
  using Activity = Agent::Conversation::Task::TabState;
  using State = TabActivityState;

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id_a =
      LoadAgentWithConversations(service, {"c1", "c1_second"}, "Agent A");
  const extensions::ExtensionId id_b =
      LoadAgentWithConversations(service, {"c2"}, "Agent B");
  ASSERT_NE(id_a, id_b);

  const tabs::TabHandle tab(42);

  // Precedence ladder: kReading < kPausedByAgent < kWorking < kPausedByUser
  // across both multiple conversations of one agent and multiple agents.
  ASSERT_TRUE(service->StartTask(id_a, "c1", MakeTask({}, {tab})));
  ASSERT_TRUE(service->SetTabStates(id_a, "c1", {{tab, Activity::kReading}}));
  EXPECT_EQ(State::kReading, service->GetTabActivityState(tab));

  ASSERT_TRUE(service->StartTask(id_b, "c2", MakeTask({tab})));
  ASSERT_TRUE(service->SetTabStates(id_b, "c2", {{tab, Activity::kPaused}}));
  EXPECT_EQ(State::kPausedByAgent, service->GetTabActivityState(tab));

  ASSERT_TRUE(service->StartTask(id_a, "c1_second", MakeTask({tab})));
  EXPECT_EQ(State::kWorking, service->GetTabActivityState(tab));

  ASSERT_TRUE(service->PauseTabActuation(tab));
  EXPECT_EQ(State::kPausedByUser, service->GetTabActivityState(tab));

  // Tab-scoped user pause persists while Agent B retains write access even
  // after Agent A stops its write task, revealing the next-highest active
  // state on resume.
  ASSERT_TRUE(service->StopTask(id_a, "c1_second"));
  EXPECT_EQ(State::kPausedByUser, service->GetTabActivityState(tab));

  ASSERT_TRUE(service->ResumeTabActuation(tab));
  EXPECT_EQ(State::kPausedByAgent, service->GetTabActivityState(tab));

  ASSERT_TRUE(service->StopTask(id_b, "c2"));
  EXPECT_EQ(State::kReading, service->GetTabActivityState(tab));
}

TEST_F(AgentServiceTest, GetTabIndicatorInfoAndStopTaskDoneTabs) {
  using Activity = Agent::Conversation::Task::TabState;
  using State = TabActivityState;

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id_a =
      LoadAgentWithConversations(service, {"c1"}, "Agent A");
  const extensions::ExtensionId id_b =
      LoadAgentWithConversations(service, {"c2"}, "Agent B");
  const extensions::ExtensionId first_id = std::min(id_a, id_b);

  const tabs::TabHandle write_tab(42);
  const tabs::TabHandle read_tab(43);
  const tabs::TabHandle unrelated_tab(99);

  EXPECT_EQ(State::kIdle, service->GetTabIndicatorInfo(write_tab).state);
  EXPECT_TRUE(service->GetTabIndicatorInfo(write_tab).extension_id.empty());

  // Equal-priority ties resolve deterministically by sorted extension_id.
  ASSERT_TRUE(
      service->StartTask(id_a, "c1", MakeTask({write_tab}, {read_tab})));
  ASSERT_TRUE(service->StartTask(id_b, "c2", MakeTask({write_tab})));
  TabIndicatorInfo tied_info = service->GetTabIndicatorInfo(write_tab);
  EXPECT_EQ(State::kWorking, tied_info.state);
  EXPECT_EQ(first_id, tied_info.extension_id);
  EXPECT_EQ(service->GetAgent(first_id)->title, tied_info.agent_name);

  // Active kWorking outranks kNeedsHumanInput; when the working task pauses,
  // kNeedsHumanInput takes precedence over kReading and kPausedByAgent.
  ASSERT_TRUE(service->SetTabStates(id_a, "c1",
                                    {{write_tab, Activity::kNeedsHumanInput}}));
  TabIndicatorInfo working_info = service->GetTabIndicatorInfo(write_tab);
  EXPECT_EQ(State::kWorking, working_info.state);
  EXPECT_EQ(id_b, working_info.extension_id);

  ASSERT_TRUE(
      service->SetTabStates(id_b, "c2", {{write_tab, Activity::kPaused}}));
  TabIndicatorInfo attention_info = service->GetTabIndicatorInfo(write_tab);
  EXPECT_EQ(State::kNeedsHumanInput, attention_info.state);
  EXPECT_EQ(id_a, attention_info.extension_id);
  EXPECT_EQ(u"Agent A", attention_info.agent_name);

  // StopTask rejects unpermitted or null done_tabs without stopping the task.
  EXPECT_FALSE(service->StopTask(id_a, "c1", {unrelated_tab}));
  EXPECT_FALSE(service->StopTask(id_a, "c1", {tabs::TabHandle::Null()}));
  EXPECT_TRUE(
      service->GetAgent(id_a)->conversations[0].active_task.has_value());

  // StopTask with permitted done_tabs marks both read and write tabs as kDone.
  ASSERT_TRUE(service->StopTask(id_b, "c2"));
  ASSERT_TRUE(service->StopTask(id_a, "c1", {write_tab, read_tab}));
  TabIndicatorInfo done_info = service->GetTabIndicatorInfo(write_tab);
  EXPECT_EQ(State::kDone, done_info.state);
  EXPECT_EQ(id_a, done_info.extension_id);
  EXPECT_EQ(State::kDone, service->GetTabActivityState(read_tab));

  // Metadata updates via SetConversations preserve done_tabs;
  // ClearTabDoneIndicator clears only the targeted tab; StartTask clears
  // remaining done_tabs.
  Agent::Conversation updated;
  updated.id = "c1";
  updated.title = u"Updated";
  ASSERT_TRUE(service->SetConversations(id_a, {updated}));
  EXPECT_EQ(State::kDone, service->GetTabActivityState(write_tab));
  EXPECT_EQ(State::kDone, service->GetTabActivityState(read_tab));

  service->ClearTabDoneIndicator(write_tab);
  EXPECT_EQ(State::kIdle, service->GetTabActivityState(write_tab));
  EXPECT_EQ(State::kDone, service->GetTabActivityState(read_tab));

  ASSERT_TRUE(service->StartTask(id_a, "c1", MakeTask({write_tab})));
  EXPECT_EQ(State::kIdle, service->GetTabActivityState(read_tab));
  EXPECT_EQ(State::kWorking, service->GetTabActivityState(write_tab));

  // User pause reports the owning active-write agent in GetTabIndicatorInfo.
  ASSERT_TRUE(service->PauseTabActuation(write_tab));
  TabIndicatorInfo paused_info = service->GetTabIndicatorInfo(write_tab);
  EXPECT_EQ(State::kPausedByUser, paused_info.state);
  EXPECT_EQ(id_a, paused_info.extension_id);
}

TEST_F(AgentServiceTest, DoneTabsClearOnLiveTabActivateOrDelete) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"c1"}, "Agent A");

  // Exercise AgentService's own live tab subscriptions directly (with no
  // AgentTabController attached, as on Desktop Android or non-normal windows).
  tabs::MockTabInterface tab;
  tabs::TabInterface::DidActivateCallback activate_cb;
  tabs::TabInterface::WillDetach detach_cb;
  bool is_activated = false;
  ON_CALL(tab, IsActivated()).WillByDefault([&]() { return is_activated; });
  ON_CALL(tab, RegisterDidActivate(testing::_))
      .WillByDefault([&](tabs::TabInterface::DidActivateCallback cb) {
        activate_cb = std::move(cb);
        return base::CallbackListSubscription();
      });
  ON_CALL(tab, RegisterWillDetach(testing::_))
      .WillByDefault([&](tabs::TabInterface::WillDetach cb) {
        detach_cb = std::move(cb);
        return base::CallbackListSubscription();
      });

  const tabs::TabHandle handle = tab.GetHandle();

  // Stopping while inactive marks kDone; activating the tab clears it.
  ASSERT_TRUE(service->StartTask(id, "c1", MakeTask({handle})));
  ASSERT_TRUE(service->StopTask(id, "c1", {handle}));
  EXPECT_EQ(TabActivityState::kDone, service->GetTabActivityState(handle));
  ASSERT_TRUE(activate_cb);
  activate_cb.Run(&tab);
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(handle));

  // Stopping while already active skips kDone.
  is_activated = true;
  ASSERT_TRUE(service->StartTask(id, "c1", MakeTask({handle})));
  ASSERT_TRUE(service->StopTask(id, "c1", {handle}));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(handle));

  // Reinsertion detach preserves kDone; kDelete clears it.
  is_activated = false;
  ASSERT_TRUE(service->StartTask(id, "c1", MakeTask({handle})));
  ASSERT_TRUE(service->StopTask(id, "c1", {handle}));
  EXPECT_EQ(TabActivityState::kDone, service->GetTabActivityState(handle));
  ASSERT_TRUE(detach_cb);
  detach_cb.Run(&tab, tabs::TabInterface::DetachReason::kInsertIntoOtherWindow);
  EXPECT_EQ(TabActivityState::kDone, service->GetTabActivityState(handle));
  detach_cb.Run(&tab, tabs::TabInterface::DetachReason::kDelete);
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(handle));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(AgentServiceTest, RegisterAndGetAgentForTabGroup) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;

  testing::NiceMock<MockBrowserWindowInterface> browser;
  TestTabStripModelDelegate delegate;
  TabStripModel tab_strip(&delegate, &profile_);
  ON_CALL(browser, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(std::as_const(browser), GetProfile())
      .WillByDefault(testing::Return(&profile_));
  ON_CALL(browser, GetType())
      .WillByDefault(testing::Return(BrowserWindowInterface::TYPE_NORMAL));
  ON_CALL(browser, GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  ON_CALL(std::as_const(browser), GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  delegate.SetBrowserWindowInterface(&browser);

  auto append_grouped_tab = [&]() -> tabs::TabCollectionHandle {
    auto tab = std::make_unique<tabs::TabModel>(
        content::WebContents::Create(
            content::WebContents::CreateParams(&profile_)),
        &tab_strip);
    const int index = tab_strip.count();
    tab_strip.AppendTab(std::move(tab), /*foreground=*/true);
    const tab_groups::TabGroupId group_id = tab_strip.AddToNewGroup({index});
    return tab_strip.group_model()
        ->GetTabGroup(group_id)
        ->GetCollectionHandle();
  };

  const tabs::TabCollectionHandle group_a = append_grouped_tab();
  const tabs::TabCollectionHandle group_b = append_grouped_tab();
  const tabs::TabCollectionHandle unknown_group = append_grouped_tab();
  const tabs::TabCollectionHandle dead_group(999);
  ASSERT_EQ(nullptr, dead_group.Get());

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  EXPECT_EQ(nullptr,
            service->GetAgentForTabGroup(tabs::TabCollectionHandle::Null()));
  EXPECT_EQ(nullptr, service->GetAgentForTabGroup(group_a));
  EXPECT_FALSE(service->RegisterTabGroup("unknown-agent", group_a));

  const extensions::ExtensionId id_a =
      LoadAgentWithConversations(service, {"c1", "c2"}, "Agent A");
  const extensions::ExtensionId id_b =
      LoadAgentWithConversations(service, {"c3"}, "Agent B");

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  EXPECT_FALSE(
      service->RegisterTabGroup(id_a, tabs::TabCollectionHandle::Null()));
  EXPECT_FALSE(service->RegisterTabGroup(id_a, dead_group));
  EXPECT_EQ(0, observer.change_count());

  EXPECT_TRUE(service->RegisterTabGroup(id_a, group_a));
  EXPECT_EQ(1, observer.change_count());
  // Re-registering the same group handle is a no-op and does not notify.
  EXPECT_TRUE(service->RegisterTabGroup(id_a, group_a));
  EXPECT_EQ(1, observer.change_count());

  EXPECT_TRUE(service->RegisterTabGroup(id_b, group_b));
  EXPECT_EQ(2, observer.change_count());

  EXPECT_EQ(nullptr,
            service->GetAgentForTabGroup(tabs::TabCollectionHandle::Null()));
  EXPECT_EQ(nullptr, service->GetAgentForTabGroup(unknown_group));
  EXPECT_EQ(service->GetAgent(id_a), service->GetAgentForTabGroup(group_a));
  EXPECT_EQ(service->GetAgent(id_b), service->GetAgentForTabGroup(group_b));

  // Updating or dropping conversations preserves registered tab groups.
  ASSERT_TRUE(service->SetConversations(id_a, {}));
  EXPECT_EQ(service->GetAgent(id_a), service->GetAgentForTabGroup(group_a));
  EXPECT_EQ(service->GetAgent(id_b), service->GetAgentForTabGroup(group_b));

  // Unloading the extension disassociates its tab groups.
  scoped_refptr<const extensions::Extension> extension_b =
      extensions::ExtensionRegistry::Get(&profile_)
          ->enabled_extensions()
          .GetByID(id_b);
  ASSERT_TRUE(extension_b);
  UnloadExtension(extension_b);
  EXPECT_EQ(nullptr, service->GetAgentForTabGroup(group_b));
  EXPECT_EQ(service->GetAgent(id_a), service->GetAgentForTabGroup(group_a));

  tab_strip.CloseAllTabs();
}

TEST_F(AgentServiceTest, RegisterTabGroupPrunesStaleHandles) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;

  testing::NiceMock<MockBrowserWindowInterface> browser;
  TestTabStripModelDelegate delegate;
  TabStripModel tab_strip(&delegate, &profile_);
  ON_CALL(browser, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(std::as_const(browser), GetProfile())
      .WillByDefault(testing::Return(&profile_));
  ON_CALL(browser, GetType())
      .WillByDefault(testing::Return(BrowserWindowInterface::TYPE_NORMAL));
  ON_CALL(browser, GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  ON_CALL(std::as_const(browser), GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  delegate.SetBrowserWindowInterface(&browser);

  auto append_grouped_tab = [&]() -> tabs::TabCollectionHandle {
    auto tab = std::make_unique<tabs::TabModel>(
        content::WebContents::Create(
            content::WebContents::CreateParams(&profile_)),
        &tab_strip);
    const int index = tab_strip.count();
    tab_strip.AppendTab(std::move(tab), /*foreground=*/true);
    const tab_groups::TabGroupId group_id = tab_strip.AddToNewGroup({index});
    return tab_strip.group_model()
        ->GetTabGroup(group_id)
        ->GetCollectionHandle();
  };

  const tabs::TabCollectionHandle group1_handle = append_grouped_tab();
  const tabs::TabCollectionHandle group2_handle = append_grouped_tab();

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {}, "Travel Agent");

  ASSERT_TRUE(service->RegisterTabGroup(id, group1_handle));
  EXPECT_EQ(service->GetAgent(id), service->GetAgentForTabGroup(group1_handle));

  tab_strip.RemoveFromGroup({0});
  EXPECT_EQ(nullptr, group1_handle.Get());
  EXPECT_FALSE(service->RegisterTabGroup(id, group1_handle));

  ASSERT_TRUE(service->RegisterTabGroup(id, group2_handle));
  EXPECT_EQ(nullptr, service->GetAgentForTabGroup(group1_handle));
  EXPECT_EQ(service->GetAgent(id), service->GetAgentForTabGroup(group2_handle));

  tab_strip.CloseAllTabs();
}

TEST_F(AgentServiceTest, PaneManagerCleansUpOnExtensionUnload) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  AgentPaneManager* pane_manager = service->GetPaneManager();
  ASSERT_NE(nullptr, pane_manager);

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Pane Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(extension);

  CreatePaneOptions options;
  options.url = GURL("chrome-extension://" + extension->id() + "/panel.html");
  options.mode = AgentPaneMode::kHidden;
  auto pane = pane_manager->CreatePane(extension->id(), std::move(options));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  EXPECT_EQ(1u, pane_manager->GetPanes(PaneFilter()).size());

  UnloadExtension(extension);
  EXPECT_TRUE(pane_manager->GetPanes(PaneFilter()).empty());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(AgentServiceTest, PauseTabActuationEnforcesWriteRevocationAcrossAgents) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id_a =
      LoadAgentWithConversations(service, {"c1"}, "Agent A");
  const extensions::ExtensionId id_b =
      LoadAgentWithConversations(service, {"c2"}, "Agent B");

  const tabs::TabHandle kTab(42);
  ASSERT_TRUE(service->StartTask(id_a, "c1", MakeTask({kTab})));
  ASSERT_TRUE(service->StartTask(id_b, "c2", MakeTask({kTab}, {kTab})));

  AgentPermissionsManager* manager_a = service->GetPermissionsManager(id_a);
  AgentPermissionsManager* manager_b = service->GetPermissionsManager(id_b);
  ASSERT_NE(nullptr, manager_a);
  ASSERT_NE(nullptr, manager_b);

  auto resolver = base::BindRepeating(
      [](tabs::TabHandle tab, std::string_view)
          -> std::optional<NavigableInfo> { return NavigableInfo{.tab = tab}; },
      kTab);
  ASSERT_TRUE(manager_a->RegisterSession("sess-a", resolver));
  ASSERT_TRUE(manager_a->AttachSession("sess-a", "c1"));
  ASSERT_TRUE(manager_b->RegisterSession("sess-b", resolver));
  ASSERT_TRUE(manager_b->AttachSession("sess-b", "c2"));

  {
    base::test::TestFuture<RequestAccessResult> fa;
    base::test::TestFuture<RequestAccessResult> fb;
    manager_a->RequestAccess("sess-a", {{"nav-1", TabAccessLevel::kWrite}},
                             fa.GetCallback());
    manager_b->RequestAccess("sess-b", {{"nav-1", TabAccessLevel::kWrite}},
                             fb.GetCallback());
    EXPECT_TRUE(fa.Take().approved);
    EXPECT_TRUE(fb.Take().approved);
  }

  NavigableAccessLevels lowered_a;
  NavigableAccessLevels lowered_b;
  manager_a->SetOnAccessChanged(
      "sess-a",
      base::BindRepeating(
          [](NavigableAccessLevels* out, const NavigableAccessLevels& levels,
             std::optional<std::string>) { *out = levels; },
          &lowered_a));
  manager_b->SetOnAccessChanged(
      "sess-b",
      base::BindRepeating(
          [](NavigableAccessLevels* out, const NavigableAccessLevels& levels,
             std::optional<std::string>) { *out = levels; },
          &lowered_b));

  // Pausing `kTab` lowers write access to `kRead` across both agents (both
  // write-only and write+read, since write implies read), keeps `kRead`
  // allowed, and rejects new `kWrite` requests until resumed.
  ASSERT_TRUE(service->PauseTabActuation(kTab));
  EXPECT_EQ(lowered_a,
            (NavigableAccessLevels{{"nav-1", TabAccessLevel::kRead}}));
  EXPECT_EQ(lowered_b,
            (NavigableAccessLevels{{"nav-1", TabAccessLevel::kRead}}));
  EXPECT_EQ(manager_a->GetGrantedAccessForTesting("sess-a"),
            (NavigableAccessLevels{{"nav-1", TabAccessLevel::kRead}}));
  EXPECT_EQ(manager_b->GetGrantedAccessForTesting("sess-b"),
            (NavigableAccessLevels{{"nav-1", TabAccessLevel::kRead}}));

  {
    base::test::TestFuture<RequestAccessResult> ra;
    base::test::TestFuture<RequestAccessResult> rb;
    manager_a->RequestAccess("sess-a", {{"nav-1", TabAccessLevel::kRead}},
                             ra.GetCallback());
    manager_b->RequestAccess("sess-b", {{"nav-1", TabAccessLevel::kRead}},
                             rb.GetCallback());
    EXPECT_TRUE(ra.Take().approved);
    EXPECT_TRUE(rb.Take().approved);
  }

  {
    base::test::TestFuture<RequestAccessResult> fa;
    base::test::TestFuture<RequestAccessResult> fb;
    manager_a->RequestAccess("sess-a", {{"nav-1", TabAccessLevel::kWrite}},
                             fa.GetCallback());
    manager_b->RequestAccess("sess-b", {{"nav-1", TabAccessLevel::kWrite}},
                             fb.GetCallback());
    EXPECT_FALSE(fa.Take().approved);
    EXPECT_FALSE(fb.Take().approved);
  }

  ASSERT_TRUE(service->ResumeTabActuation(kTab));
  {
    base::test::TestFuture<RequestAccessResult> fa;
    base::test::TestFuture<RequestAccessResult> fb;
    manager_a->RequestAccess("sess-a", {{"nav-1", TabAccessLevel::kWrite}},
                             fa.GetCallback());
    manager_b->RequestAccess("sess-b", {{"nav-1", TabAccessLevel::kWrite}},
                             fb.GetCallback());
    EXPECT_TRUE(fa.Take().approved);
    EXPECT_TRUE(fb.Take().approved);
  }
}

TEST_F(AgentServiceTest, RecordAgentCreatedTab) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  scoped_refptr<const extensions::Extension> agent_a =
      extensions::ExtensionBuilder("Agent A")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  scoped_refptr<const extensions::Extension> agent_b =
      extensions::ExtensionBuilder("Agent B")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent_a);
  LoadExtension(agent_b);

  const tabs::TabHandle kTab1(101);
  const tabs::TabHandle kTab2(102);

  // Unknown extension and null handle are ignored.
  service->RecordAgentCreatedTab("unknown-ext", kTab1, "conv-1");
  EXPECT_FALSE(service->IsTabCreatedByAgent("unknown-ext", kTab1));
  service->RecordAgentCreatedTab(agent_a->id(), tabs::TabHandle::Null(),
                                 "conv-1");
  EXPECT_FALSE(
      service->IsTabCreatedByAgent(agent_a->id(), tabs::TabHandle::Null()));

  // Set up two conversations with active tasks on `agent_a`.
  Agent::Conversation conv1;
  conv1.id = "conv-1";
  conv1.title = u"Conv 1";
  Agent::Conversation conv2;
  conv2.id = "conv-2";
  conv2.title = u"Conv 2";
  ASSERT_TRUE(service->SetConversations(agent_a->id(), {conv1, conv2}));

  Agent::Conversation::Task task1;
  task1.title = u"Task 1";
  task1.permissions.allowed_read_tabs = {kTab1};
  ASSERT_TRUE(service->StartTask(agent_a->id(), "conv-1", task1));

  Agent::Conversation::Task task2;
  task2.title = u"Task 2";
  ASSERT_TRUE(service->StartTask(agent_a->id(), "conv-2", task2));

  TestObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  // Recording with an active conversation promotes `kTab1` from read to write
  // on `conv-1` only and notifies observers once.
  service->RecordAgentCreatedTab(agent_a->id(), kTab1, "conv-1");
  EXPECT_TRUE(service->IsTabCreatedByAgent(agent_a->id(), kTab1));
  EXPECT_FALSE(service->IsTabCreatedByAgent(agent_b->id(), kTab1));
  EXPECT_EQ(observer.change_count(), 1);

  const Agent* a = service->GetAgent(agent_a->id());
  ASSERT_NE(a, nullptr);
  ASSERT_EQ(a->conversations.size(), 2u);
  ASSERT_TRUE(a->conversations[0].active_task.has_value());
  EXPECT_TRUE(
      a->conversations[0].active_task->permissions.allowed_write_tabs.contains(
          kTab1));
  EXPECT_FALSE(
      a->conversations[0].active_task->permissions.allowed_read_tabs.contains(
          kTab1));
  ASSERT_TRUE(a->conversations[1].active_task.has_value());
  EXPECT_FALSE(
      a->conversations[1].active_task->permissions.allowed_write_tabs.contains(
          kTab1));

  // Duplicate call is idempotent and does not re-notify.
  service->RecordAgentCreatedTab(agent_a->id(), kTab1, "conv-1");
  EXPECT_EQ(observer.change_count(), 1);

  // Recording without a conversation ID marks the tab as created without
  // mutating active tasks.
  service->RecordAgentCreatedTab(agent_a->id(), kTab2);
  EXPECT_TRUE(service->IsTabCreatedByAgent(agent_a->id(), kTab2));
  EXPECT_FALSE(
      a->conversations[0].active_task->permissions.allowed_write_tabs.contains(
          kTab2));
  EXPECT_EQ(observer.change_count(), 1);

  // Clearing a single agent's created tab removes only that agent's record.
  service->RecordAgentCreatedTab(agent_b->id(), kTab1);
  ASSERT_TRUE(service->IsTabCreatedByAgent(agent_a->id(), kTab1));
  ASSERT_TRUE(service->IsTabCreatedByAgent(agent_b->id(), kTab1));
  service->ClearAgentCreatedTabForAgent(agent_a->id(), kTab1);
  EXPECT_FALSE(service->IsTabCreatedByAgent(agent_a->id(), kTab1));
  EXPECT_TRUE(service->IsTabCreatedByAgent(agent_a->id(), kTab2));
  EXPECT_TRUE(service->IsTabCreatedByAgent(agent_b->id(), kTab1));

  // Unloading the extension clears its recorded created tabs.
  UnloadExtension(agent_a);
  EXPECT_FALSE(service->IsTabCreatedByAgent(agent_a->id(), kTab1));
  EXPECT_FALSE(service->IsTabCreatedByAgent(agent_a->id(), kTab2));
  EXPECT_TRUE(service->IsTabCreatedByAgent(agent_b->id(), kTab1));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(AgentServiceTest, RecordAgentCreatedTabClearedOnUserNavigation) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;

  testing::NiceMock<MockBrowserWindowInterface> browser;
  TestTabStripModelDelegate delegate;
  TabStripModel tab_strip(&delegate, &profile_);
  ON_CALL(browser, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(std::as_const(browser), GetProfile())
      .WillByDefault(testing::Return(&profile_));
  ON_CALL(browser, GetType())
      .WillByDefault(testing::Return(BrowserWindowInterface::TYPE_NORMAL));
  ON_CALL(browser, GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  ON_CALL(std::as_const(browser), GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip));
  delegate.SetBrowserWindowInterface(&browser);

  auto tab = std::make_unique<tabs::TabModel>(
      content::WebContents::Create(
          content::WebContents::CreateParams(&profile_)),
      &tab_strip);
  tabs::TabInterface* raw_tab = tab.get();
  tab_strip.AppendTab(std::move(tab), /*foreground=*/true);

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  scoped_refptr<const extensions::Extension> agent =
      extensions::ExtensionBuilder("Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent);

  const tabs::TabHandle handle = raw_tab->GetHandle();
  service->RecordAgentCreatedTab(agent->id(), handle);
  ASSERT_TRUE(service->IsTabCreatedByAgent(agent->id(), handle));

  // API-initiated browser navigations (e.g. BiDi browsingContext.navigate)
  // keep the agent-created marker.
  {
    auto nav = content::NavigationSimulator::CreateBrowserInitiated(
        GURL("https://example.com/"), raw_tab->GetContents());
    nav->SetTransition(ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                                 ui::PAGE_TRANSITION_FROM_API));
    nav->Commit();
  }
  EXPECT_TRUE(service->IsTabCreatedByAgent(agent->id(), handle));

  // Renderer-initiated navigations keep the agent-created marker.
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://example.com/next"),
      raw_tab->GetContents()->GetPrimaryMainFrame());
  EXPECT_TRUE(service->IsTabCreatedByAgent(agent->id(), handle));

  // A user-initiated browser navigation (e.g. omnibox) clears the marker.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      raw_tab->GetContents(), GURL("https://bank.example/"));
  EXPECT_FALSE(service->IsTabCreatedByAgent(agent->id(), handle));

  tab_strip.CloseAllTabs();
}

TEST_F(AgentServiceTest,
       SetConversationsAndSetAgentsForTestingPrunePaneConversations) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  AgentPaneManager* pane_manager = service->GetPaneManager();
  ASSERT_NE(nullptr, pane_manager);

  const extensions::ExtensionId agent_id =
      LoadAgentWithConversations(service, {"c1", "c2"});

  CreatePaneOptions opts1;
  opts1.url = GURL("chrome-extension://" + agent_id + "/1.html");
  opts1.mode = AgentPaneMode::kHidden;
  opts1.conversation_id = "c1";
  auto pane1 = pane_manager->CreatePane(agent_id, std::move(opts1));
  ASSERT_TRUE(pane1.has_value()) << pane1.error();

  CreatePaneOptions opts2;
  opts2.url = GURL("chrome-extension://" + agent_id + "/2.html");
  opts2.mode = AgentPaneMode::kHidden;
  opts2.conversation_id = "c2";
  auto pane2 = pane_manager->CreatePane(agent_id, std::move(opts2));
  ASSERT_TRUE(pane2.has_value()) << pane2.error();

  // Removing `c1` via `SetConversations()` clears `pane1`'s conversation ID
  // while keeping `pane2` attached to `c2`.
  Agent::Conversation c2;
  c2.id = "c2";
  ASSERT_TRUE(service->SetConversations(agent_id, {c2}));
  EXPECT_EQ(std::nullopt,
            pane_manager->GetPane(pane1->pane_id)->conversation_id);
  EXPECT_EQ("c2", pane_manager->GetPane(pane2->pane_id)->conversation_id);

  // Replacing agent state via `SetAgentsForTesting()` without `c2` also prunes
  // `pane2`'s stale conversation ID.
  Agent remaining(agent_id);
  service->SetAgentsForTesting({std::move(remaining)});
  EXPECT_EQ(std::nullopt,
            pane_manager->GetPane(pane2->pane_id)->conversation_id);

  // Close panes before `rvh_test_enabler` goes out of scope.
  service->SetAgentsForTesting({});
  EXPECT_TRUE(pane_manager->GetPanes(PaneFilter()).empty());
}

TEST_F(AgentServiceTest, StartAndStopTaskSyncPaneCaptureProtection) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {"conv-1"});
  AgentPaneManager* pane_manager = service->GetPaneManager();
  ASSERT_NE(nullptr, pane_manager);

  CreatePaneOptions opts;
  opts.url = GURL("chrome-extension://" + id + "/panel.html");
  opts.mode = AgentPaneMode::kHidden;
  opts.conversation_id = "conv-1";
  auto pane = pane_manager->CreatePane(id, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  content::WebContents* wc = pane_manager->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);
  EXPECT_FALSE(wc->IsBeingCaptured());

  ASSERT_TRUE(service->StartTask(id, "conv-1", MakeSampleTask()));
  EXPECT_TRUE(wc->IsBeingCaptured());

  ASSERT_TRUE(service->StopTask(id, "conv-1"));
  EXPECT_FALSE(wc->IsBeingCaptured());

  // Destroy the pane's WebContents while `rvh_test_enabler` is still alive.
  ASSERT_TRUE(pane_manager->ClosePane(id, pane->pane_id).has_value());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST(AgentServicePersistedPermissionsTest, LruEvictionAndSlidingTtl) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kAgents, extensions_features::kApiAgent}, {});
  extensions::ScopedCurrentChannel current_channel(
      version_info::Channel::STABLE);
  content::BrowserTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  TestingProfile profile;

  AgentService* service = AgentServiceFactory::GetForProfile(&profile);
  ASSERT_NE(nullptr, service);
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Cache Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  auto* registry = extensions::ExtensionRegistry::Get(&profile);
  registry->AddEnabled(extension);
  registry->TriggerOnLoaded(extension.get());
  const extensions::ExtensionId& id = extension->id();

  // Fill the origin cache to capacity, then touch origin 0 so origin 1 becomes
  // the least-recently-used entry and gets evicted when one more is inserted.
  const auto make_origin = [](size_t i) {
    return url::Origin::Create(
        GURL("https://site" + base::NumberToString(i) + ".example"));
  };
  for (size_t i = 0; i < AgentService::kMaxPersistedOriginsPerAgent; ++i) {
    Agent::Conversation::Permissions perms;
    perms.allowed_origins.insert(make_origin(i));
    service->RecordGrantedPermissions(id, perms);
  }
  // Read-only lookup does not touch LRU recency, while a refreshing lookup
  // moves origin 0 to most-recently-used so origin 1 is evicted on overflow.
  EXPECT_TRUE(service->HasPersistedOriginPermission(id, make_origin(1),
                                                    /*refresh_ttl=*/false));
  EXPECT_TRUE(service->HasPersistedOriginPermission(id, make_origin(0),
                                                    /*refresh_ttl=*/true));

  Agent::Conversation::Permissions overflow;
  overflow.allowed_origins.insert(
      make_origin(AgentService::kMaxPersistedOriginsPerAgent));
  service->RecordGrantedPermissions(id, overflow);

  EXPECT_TRUE(service->HasPersistedOriginPermission(id, make_origin(0)));
  EXPECT_FALSE(service->HasPersistedOriginPermission(id, make_origin(1)));
  EXPECT_TRUE(service->HasPersistedOriginPermission(
      id, make_origin(AgentService::kMaxPersistedOriginsPerAgent)));

  // Sliding TTL: a read-only lookup (as used by queryTaskPermissions()) does
  // not extend origin 2's lifetime, whereas a refreshing lookup (on task
  // commit) extends origin 0's lifetime.
  task_environment.FastForwardBy(AgentService::kPersistedPermissionLifetime -
                                 base::Minutes(1));
  EXPECT_TRUE(service->HasPersistedOriginPermission(id, make_origin(2),
                                                    /*refresh_ttl=*/false));
  EXPECT_TRUE(service->HasPersistedOriginPermission(id, make_origin(0),
                                                    /*refresh_ttl=*/true));

  task_environment.FastForwardBy(base::Minutes(2));
  EXPECT_TRUE(service->HasPersistedOriginPermission(id, make_origin(0)));
  EXPECT_FALSE(service->HasPersistedOriginPermission(id, make_origin(2)));

  // After another full lifetime without rechecks, origin 0 also expires.
  task_environment.FastForwardBy(AgentService::kPersistedPermissionLifetime);
  EXPECT_FALSE(service->HasPersistedOriginPermission(id, make_origin(0)));

  // Always-disallowed origins are eagerly evicted when the pref changes (even
  // with no intervening lookup) and are not recorded while disallowed.
  const url::Origin disallowed_origin =
      url::Origin::Create(GURL("https://blocked.example"));
  {
    Agent::Conversation::Permissions perms;
    perms.allowed_origins.insert(disallowed_origin);
    service->RecordGrantedPermissions(id, perms);
  }
  EXPECT_TRUE(service->HasPersistedOriginPermission(id, disallowed_origin));
  ASSERT_TRUE(
      prefs::AddAlwaysDisallowedOrigin(profile.GetPrefs(), disallowed_origin));
  // Recording while disallowed is ignored.
  {
    Agent::Conversation::Permissions perms;
    perms.allowed_origins.insert(disallowed_origin);
    service->RecordGrantedPermissions(id, perms);
  }
  prefs::RemoveAlwaysDisallowedOrigin(profile.GetPrefs(), disallowed_origin);
  EXPECT_FALSE(service->HasPersistedOriginPermission(id, disallowed_origin));
}

TEST(AgentServicePersistedPermissionsTest, TabPrecedenceRevokeAndUnload) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kAgents, extensions_features::kApiAgent}, {});
  extensions::ScopedCurrentChannel current_channel(
      version_info::Channel::STABLE);
  content::BrowserTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  TestingProfile profile;

  AgentService* service = AgentServiceFactory::GetForProfile(&profile);
  ASSERT_NE(nullptr, service);
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Tab Cache Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  auto* registry = extensions::ExtensionRegistry::Get(&profile);
  registry->AddEnabled(extension);
  registry->TriggerOnLoaded(extension.get());
  const extensions::ExtensionId& id = extension->id();

  tabs::MockTabInterface read_tab;
  tabs::MockTabInterface write_tab;
  ON_CALL(read_tab, RegisterWillDetach(testing::_))
      .WillByDefault([](tabs::TabInterface::WillDetach) {
        return base::CallbackListSubscription();
      });
  ON_CALL(write_tab, RegisterWillDetach(testing::_))
      .WillByDefault([](tabs::TabInterface::WillDetach) {
        return base::CallbackListSubscription();
      });
  const tabs::TabHandle read_handle = read_tab.GetHandle();
  const tabs::TabHandle write_handle = write_tab.GetHandle();
  const url::Origin origin = url::Origin::Create(GURL("https://a.example"));

  // Read grant satisfies read only; write grant satisfies both read and write.
  {
    Agent::Conversation::Permissions perms;
    perms.allowed_read_tabs.insert(read_handle);
    perms.allowed_write_tabs.insert(write_handle);
    perms.allowed_origins.insert(origin);
    service->RecordGrantedPermissions(id, perms);
  }
  EXPECT_TRUE(service->HasPersistedTabPermission(id, read_handle,
                                                 /*require_write=*/false));
  EXPECT_FALSE(service->HasPersistedTabPermission(id, read_handle,
                                                  /*require_write=*/true));
  EXPECT_TRUE(service->HasPersistedTabPermission(id, write_handle,
                                                 /*require_write=*/false));
  EXPECT_TRUE(service->HasPersistedTabPermission(id, write_handle,
                                                 /*require_write=*/true));

  // A new read grant does not downgrade an unexpired write grant.
  {
    Agent::Conversation::Permissions perms;
    perms.allowed_read_tabs.insert(write_handle);
    service->RecordGrantedPermissions(id, perms);
  }
  EXPECT_TRUE(service->HasPersistedTabPermission(id, write_handle,
                                                 /*require_write=*/true));

  // RevokePersistedTabPermission() clears only the revoked tab.
  service->RevokePersistedTabPermission(id, write_handle);
  EXPECT_FALSE(service->HasPersistedTabPermission(id, write_handle,
                                                  /*require_write=*/false));
  EXPECT_TRUE(service->HasPersistedTabPermission(id, read_handle,
                                                 /*require_write=*/false));
  EXPECT_TRUE(service->HasPersistedOriginPermission(id, origin));

  // Unloading the extension clears all remaining persisted grants.
  registry->RemoveEnabled(id);
  registry->TriggerOnUnloaded(extension.get(),
                              extensions::UnloadedExtensionReason::DISABLE);
  EXPECT_FALSE(service->HasPersistedTabPermission(id, read_handle,
                                                  /*require_write=*/false));
  EXPECT_FALSE(service->HasPersistedOriginPermission(id, origin));
}

TEST_F(AgentServiceTest,
       SetTabInputLockedControlsScrimAndRespectsUserPauseAndLifecycle) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  const extensions::ExtensionId agent_a =
      LoadAgentWithConversations(service, {"c1"}, "Agent A");
  const extensions::ExtensionId agent_b =
      LoadAgentWithConversations(service, {"c2"}, "Agent B");
  const tabs::TabHandle kReadTab(10);
  const tabs::TabHandle kWriteTab(20);

  EXPECT_FALSE(service->IsTabInputLocked(kWriteTab));
  EXPECT_FALSE(service->SetTabInputLocked(agent_a, "c1", kWriteTab, false));

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs = {kReadTab};
  task_a.permissions.allowed_write_tabs = {kWriteTab};
  ASSERT_TRUE(service->StartTask(agent_a, "c1", task_a));

  // Normal writeable tabs start locked; read-only tabs cannot be toggled.
  EXPECT_TRUE(service->IsTabInputLocked(kWriteTab));
  EXPECT_FALSE(service->IsTabInputLocked(kReadTab));
  EXPECT_FALSE(service->SetTabInputLocked(agent_a, "c1", kReadTab, false));
  EXPECT_FALSE(service->SetTabInputLocked(agent_a, "c1",
                                          tabs::TabHandle::Null(), false));

  // Unlocking and re-locking notifies observers only on actual transitions.
  TestObserver observer;
  service->AddObserver(&observer);
  EXPECT_TRUE(service->SetTabInputLocked(agent_a, "c1", kWriteTab, false));
  EXPECT_FALSE(service->IsTabInputLocked(kWriteTab));
  EXPECT_EQ(1, observer.change_count());
  EXPECT_TRUE(service->SetTabInputLocked(agent_a, "c1", kWriteTab, false));
  EXPECT_EQ(1, observer.change_count());
  EXPECT_TRUE(service->SetTabInputLocked(agent_a, "c1", kWriteTab, true));
  EXPECT_TRUE(service->IsTabInputLocked(kWriteTab));
  EXPECT_EQ(2, observer.change_count());
  service->RemoveObserver(&observer);

  // User pause clears unlocked state, rejects agent attempts to toggle while
  // paused, and defaults back to locked when the user resumes actuation.
  ASSERT_TRUE(service->SetTabInputLocked(agent_a, "c1", kWriteTab, false));
  EXPECT_FALSE(service->IsTabInputLocked(kWriteTab));
  ASSERT_TRUE(service->PauseTabActuation(kWriteTab));
  EXPECT_FALSE(service->IsTabInputLocked(kWriteTab));
  EXPECT_FALSE(service->SetTabInputLocked(agent_a, "c1", kWriteTab, true));
  EXPECT_FALSE(service->SetTabInputLocked(agent_a, "c1", kWriteTab, false));
  ASSERT_TRUE(service->ResumeTabActuation(kWriteTab));
  EXPECT_TRUE(service->IsTabInputLocked(kWriteTab));

  // When two tasks share write access, input stays locked if any task keeps it
  // locked, and unlocks once all write-holding tasks unlock.
  Agent::Conversation::Task task_b;
  task_b.title = u"Task B";
  task_b.permissions.allowed_write_tabs = {kWriteTab};
  ASSERT_TRUE(service->StartTask(agent_b, "c2", task_b));
  ASSERT_TRUE(service->SetTabInputLocked(agent_a, "c1", kWriteTab, false));
  EXPECT_TRUE(service->IsTabInputLocked(kWriteTab));
  ASSERT_TRUE(service->SetTabInputLocked(agent_b, "c2", kWriteTab, false));
  EXPECT_FALSE(service->IsTabInputLocked(kWriteTab));
  ASSERT_TRUE(service->StopTask(agent_b, "c2"));

  // Revoking and re-granting write access resets the tab to locked (`true`).
  Agent::Conversation::Permissions empty_perms;
  ASSERT_TRUE(service->UpdateTaskPermissions(agent_a, "c1", empty_perms));
  EXPECT_FALSE(service->IsTabInputLocked(kWriteTab));
  ASSERT_TRUE(
      service->UpdateTaskPermissions(agent_a, "c1", task_a.permissions));
  EXPECT_TRUE(service->IsTabInputLocked(kWriteTab));

  // Stopping the task clears the lock state.
  ASSERT_TRUE(service->StopTask(agent_a, "c1"));
  EXPECT_FALSE(service->IsTabInputLocked(kWriteTab));
}

TEST_F(AgentServiceTest, UninstallClearsUnpinnedPrefEntry) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  auto* registry = extensions::ExtensionRegistry::Get(&profile_);
  scoped_refptr<const extensions::Extension> agent =
      extensions::ExtensionBuilder("Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(agent);

  prefs::SetAgentPinned(profile_.GetPrefs(), agent->id(), false);
  EXPECT_FALSE(prefs::IsAgentPinned(profile_.GetPrefs(), agent->id()));

  // Unloading an extension for disable or update preserves its unpinned state.
  registry->RemoveEnabled(agent->id());
  registry->TriggerOnUnloaded(agent.get(),
                              extensions::UnloadedExtensionReason::DISABLE);
  EXPECT_FALSE(prefs::IsAgentPinned(profile_.GetPrefs(), agent->id()));

  LoadExtension(agent);
  registry->RemoveEnabled(agent->id());
  registry->TriggerOnUnloaded(agent.get(),
                              extensions::UnloadedExtensionReason::UPDATE);
  EXPECT_FALSE(prefs::IsAgentPinned(profile_.GetPrefs(), agent->id()));

  // Uninstalling clears the unpinned pref entry so a reinstall starts pinned.
  registry->TriggerOnUninstalled(agent.get(),
                                 extensions::UNINSTALL_REASON_USER_INITIATED);
  EXPECT_TRUE(prefs::IsAgentPinned(profile_.GetPrefs(), agent->id()));
}

TEST_F(AgentServiceTest, ExtensionSystemReadyPrunesStaleUnpinnedPrefEntries) {
  auto* registry = extensions::ExtensionRegistry::Get(&profile_);
  scoped_refptr<const extensions::Extension> enabled_agent =
      extensions::ExtensionBuilder("Enabled Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  scoped_refptr<const extensions::Extension> disabled_agent =
      extensions::ExtensionBuilder("Disabled Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  scoped_refptr<const extensions::Extension> prefs_only_agent =
      extensions::ExtensionBuilder("Prefs Only Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  registry->AddEnabled(enabled_agent);
  registry->AddDisabled(disabled_agent);
  // Persisted install absent from ExtensionRegistry (e.g.
  // `--disable-extensions`).
  extensions::ExtensionPrefs::Get(&profile_)->OnExtensionInstalled(
      prefs_only_agent.get(), /*disable_reasons=*/{}, syncer::StringOrdinal(),
      /*install_parameter=*/"");

  constexpr char kStaleExtensionId[] = "cccccccccccccccccccccccccccccccc";
  prefs::SetAgentPinned(profile_.GetPrefs(), enabled_agent->id(), false);
  prefs::SetAgentPinned(profile_.GetPrefs(), disabled_agent->id(), false);
  prefs::SetAgentPinned(profile_.GetPrefs(), prefs_only_agent->id(), false);
  prefs::SetAgentPinned(profile_.GetPrefs(), kStaleExtensionId, false);

  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  auto* extension_system = static_cast<extensions::TestExtensionSystem*>(
      extensions::ExtensionSystem::Get(&profile_));
  ASSERT_NE(nullptr, extension_system);
  extension_system->SetReady();

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return prefs::IsAgentPinned(profile_.GetPrefs(), kStaleExtensionId);
  }));
  EXPECT_FALSE(prefs::IsAgentPinned(profile_.GetPrefs(), enabled_agent->id()));
  EXPECT_FALSE(prefs::IsAgentPinned(profile_.GetPrefs(), disabled_agent->id()));
  EXPECT_FALSE(
      prefs::IsAgentPinned(profile_.GetPrefs(), prefs_only_agent->id()));
}

TEST_F(AgentServiceTest, FlyoutUrlBadgeAndEntryPointAction) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId agent_id =
      LoadAgentWithConversations(service, {"c1"}, "Action Agent");

  // SetFlyoutUrl accepts valid same-extension chrome-extension:// URLs and
  // empty GURL, and rejects non-extension or cross-extension URLs.
  EXPECT_FALSE(
      service->SetFlyoutUrl(agent_id, GURL("https://evil.example/flyout")));
  const std::string other_extension_id = agent_id == std::string(32, 'b')
                                             ? std::string(32, 'c')
                                             : std::string(32, 'b');
  EXPECT_FALSE(service->SetFlyoutUrl(
      agent_id,
      GURL("chrome-extension://" + other_extension_id + "/flyout.html")));
  EXPECT_FALSE(service->SetFlyoutUrl("unknown-agent", GURL()));
  const GURL flyout_url("chrome-extension://" + agent_id + "/flyout.html");
  EXPECT_TRUE(service->SetFlyoutUrl(agent_id, flyout_url));
  EXPECT_EQ(flyout_url, service->GetAgent(agent_id)->flyout_url);
  EXPECT_TRUE(service->SetFlyoutUrl(agent_id, GURL()));
  EXPECT_TRUE(service->GetAgent(agent_id)->flyout_url.is_empty());

  // Clear initial conversation so badge drives idle agent status.
  ASSERT_TRUE(service->SetConversations(agent_id, {}));

  // SetBadge rejects non-positive counts and ignores count for kWorking.
  Agent::Badge invalid_badge;
  invalid_badge.type = Agent::Badge::Type::kDone;
  invalid_badge.count = 0;
  EXPECT_FALSE(service->SetBadge(agent_id, invalid_badge));

  Agent::Badge working_badge;
  working_badge.type = Agent::Badge::Type::kWorking;
  working_badge.count = 3;
  working_badge.tooltip = u"Running";
  EXPECT_TRUE(service->SetBadge(agent_id, working_badge));
  ASSERT_TRUE(service->GetAgent(agent_id)->badge.has_value());
  EXPECT_FALSE(service->GetAgent(agent_id)->badge->count.has_value());
  EXPECT_EQ(Agent::Status::kOngoing, service->GetAgent(agent_id)->GetStatus());
  EXPECT_EQ(u"Running",
            service->GetAgent(agent_id)->GetEffectiveBadgeTooltip());

  Agent::Badge error_badge;
  error_badge.type = Agent::Badge::Type::kError;
  error_badge.count = 2;
  EXPECT_TRUE(service->SetBadge(agent_id, error_badge));
  EXPECT_EQ(2, service->GetAgent(agent_id)->badge->count);
  EXPECT_EQ(Agent::Status::kFailed, service->GetAgent(agent_id)->GetStatus());

  // Chrome's active-actuation indicator takes precedence over ClearBadge() and
  // lower-priority badges.
  Agent::Conversation conv;
  conv.id = "c1";
  conv.title = u"Work";
  conv.status = Agent::Conversation::Status::kFinished;
  conv.unseen = false;
  ASSERT_TRUE(service->SetConversations(agent_id, {conv}));
  ASSERT_TRUE(service->MarkConversationsSeen(agent_id));
  Agent::Conversation::Task task;
  task.title = u"Actuate";
  task.permissions.allowed_write_tabs = {tabs::TabHandle(1)};
  ASSERT_TRUE(service->StartTask(agent_id, "c1", task));
  // Even if the agent sets a badge with a custom tooltip while actuating,
  // Chrome's active-actuation status takes precedence and suppresses the
  // partner tooltip.
  Agent::Badge spoof_badge;
  spoof_badge.type = Agent::Badge::Type::kDone;
  spoof_badge.tooltip = u"Idle";
  ASSERT_TRUE(service->SetBadge(agent_id, spoof_badge));
  EXPECT_EQ(Agent::Status::kOngoing, service->GetAgent(agent_id)->GetStatus());
  EXPECT_TRUE(service->GetAgent(agent_id)->GetEffectiveBadgeTooltip().empty());
  ASSERT_TRUE(service->ClearBadge(agent_id));
  EXPECT_EQ(Agent::Status::kOngoing, service->GetAgent(agent_id)->GetStatus());
  ASSERT_TRUE(service->StopTask(agent_id, "c1"));
  EXPECT_EQ(Agent::Status::kIdle, service->GetAgent(agent_id)->GetStatus());

  // NotifyEntryPointAction validates window_id and tab_id constraints.
  EXPECT_FALSE(service->NotifyEntryPointAction(
      agent_id,
      {.type = AgentService::EntryPointAction::Type::kClick, .window_id = -1}));
  EXPECT_FALSE(service->NotifyEntryPointAction(
      agent_id, {.type = AgentService::EntryPointAction::Type::kClick,
                 .window_id = 1,
                 .tab_id = 42}));
  EXPECT_TRUE(service->NotifyEntryPointAction(
      agent_id, {.type = AgentService::EntryPointAction::Type::kChatAboutTab,
                 .window_id = 1,
                 .tab_id = 42}));
}

TEST_F(AgentServiceTest, DefaultFlyoutUrlSeededFromManifest) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);

  base::DictValue agent_manifest;
  agent_manifest.Set("default_flyout", "panel/flyout.html");
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Flyout Agent")
          .SetManifestKey("agent", std::move(agent_manifest))
          .Build();
  LoadExtension(extension);

  const Agent* agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_EQ(extension->GetResourceURL("panel/flyout.html"), agent->flyout_url);
}

TEST_F(AgentServiceTest, NotificationManagerCleansUpOnExtensionUnload) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  AgentNotificationManager* manager = service->GetNotificationManager();
  ASSERT_NE(nullptr, manager);

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Notify Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(extension);

  AgentNotificationContent content;
  content.id = "n1";
  content.title = u"Update";
  ASSERT_TRUE(
      manager->Deliver(extension->id(), std::move(content)).has_value());
  ASSERT_EQ(1u, manager->GetDelivered(extension->id()).size());

  UnloadExtension(extension);
  EXPECT_TRUE(manager->GetDelivered(extension->id()).empty());
}

TEST_F(AgentServiceTest, StandaloneTaskLifecycleAndSessionDetachment) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Task Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(extension);

  // StartStandaloneTask works without a prior SetConversations() call.
  Agent::Conversation::Task task;
  task.title = u"Research";
  task.description = u"Compare options";
  task.permissions.allowed_read_tabs = {tabs::TabHandle(1)};
  task.permissions.allowed_write_tabs = {tabs::TabHandle(2)};
  const url::Origin example = url::Origin::Create(GURL("https://example.com"));
  const url::Origin agent_only =
      url::Origin::Create(GURL("https://agent-only.example"));
  task.permissions.allowed_origins = {example, agent_only};
  task.permissions.allowed_origin_sources[example] =
      OriginPermissionSource::kUser;
  task.permissions.allowed_origin_sources[agent_only] =
      OriginPermissionSource::kAgent;

  ASSERT_TRUE(service->StartStandaloneTask(extension->id(), "task-1", task));
  // Duplicate active taskId is rejected.
  EXPECT_FALSE(service->StartStandaloneTask(extension->id(), "task-1", task));

  // While the standalone task is active, toolbar status reflects kOngoing.
  const Agent* agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_EQ(Agent::Status::kOngoing, agent->GetStatus());

  // Attaching a BiDi session grants access while active.
  AgentPermissionsManager* manager =
      RegisterAndAttachSession(service, extension->id(), "sess-1", "task-1");
  ASSERT_NE(nullptr, manager);
  navigables_["nav-2"] = {.tab = tabs::TabHandle(2)};
  EXPECT_TRUE(
      RequestAccess(manager, "sess-1", {{"nav-2", TabAccessLevel::kWrite}})
          .approved);

  // Legacy SetConversations() preserves live standalone tasks.
  Agent::Conversation legacy_conv;
  legacy_conv.id = "legacy-1";
  legacy_conv.title = u"Legacy";
  legacy_conv.status = Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service->SetConversations(extension->id(), {legacy_conv}));
  // Newly reported finished conversations start unseen; mark seen so post-stop
  // status reflects only the standalone task being cleared.
  ASSERT_TRUE(service->MarkConversationsSeen(extension->id()));
  EXPECT_EQ(Agent::Status::kOngoing, agent->GetStatus());
  EXPECT_EQ(1u, service->GetActiveTasks(extension->id()).size());

  std::vector<ActiveTaskInfo> active = service->GetActiveTasks(extension->id());
  ASSERT_EQ(1u, active.size());
  EXPECT_EQ("task-1", active[0].task_id);
  EXPECT_EQ(u"Research", active[0].title);
  EXPECT_EQ(u"Compare options", active[0].description);
  EXPECT_THAT(active[0].permissions.allowed_write_tabs,
              testing::UnorderedElementsAre(tabs::TabHandle(2)));

  // Live snapshot matches active task.
  auto live_snap =
      service->GetTaskPermissionsSnapshot(extension->id(), "task-1");
  ASSERT_TRUE(live_snap.has_value());
  EXPECT_THAT(live_snap->allowed_read_tabs,
              testing::UnorderedElementsAre(tabs::TabHandle(1)));
  EXPECT_THAT(live_snap->allowed_write_tabs,
              testing::UnorderedElementsAre(tabs::TabHandle(2)));
  // Only user/enterprise-trusted origins appear in the task snapshot.
  EXPECT_THAT(live_snap->allowed_origins,
              testing::UnorderedElementsAre(example));

  // StopTask removes the implicit standalone entry (so status returns to
  // kIdle and conversations do not leak) and detaches BiDi sessions
  // permanently.
  ASSERT_TRUE(service->StopTask(extension->id(), "task-1"));
  EXPECT_TRUE(service->GetActiveTasks(extension->id()).empty());
  EXPECT_EQ(1u, agent->conversations.size());
  EXPECT_EQ("legacy-1", agent->conversations[0].id);
  EXPECT_EQ(Agent::Status::kIdle, agent->GetStatus());
  EXPECT_FALSE(service->GetTaskPermissionsSnapshot(extension->id(), "task-1")
                   .has_value());

  // Restarting with the same taskId does NOT re-enable the detached session.
  ASSERT_TRUE(service->StartStandaloneTask(extension->id(), "task-1", task));
  EXPECT_FALSE(
      RequestAccess(manager, "sess-1", {{"nav-2", TabAccessLevel::kWrite}})
          .approved);
  EXPECT_FALSE(manager->AttachSession("sess-1", "task-1"));
  // A legacy SetConversations() reusing the standalone task's ID without an
  // `active_task` must preserve `is_standalone_task` so StopTask() still
  // removes the entry.
  Agent::Conversation matching_conv;
  matching_conv.id = "task-1";
  matching_conv.title = u"Legacy Rename";
  matching_conv.status = Agent::Conversation::Status::kOngoing;
  ASSERT_TRUE(
      service->SetConversations(extension->id(), {legacy_conv, matching_conv}));
  ASSERT_TRUE(service->StopTask(extension->id(), "task-1"));
  EXPECT_EQ(1u, agent->conversations.size());
  EXPECT_EQ("legacy-1", agent->conversations[0].id);
  EXPECT_FALSE(service->GetTaskPermissionsSnapshot(extension->id(), "task-1")
                   .has_value());
}

class RecordingTaskEventObserver : public AgentService::Observer {
 public:
  struct StoppedRecord {
    extensions::ExtensionId ext_id;
    std::string task_id;
    TaskStopReason reason;
  };

  void OnAgentsChanged() override { log.push_back("agents_changed"); }
  void OnTaskStopped(const extensions::ExtensionId& ext_id,
                     const std::string& task_id,
                     TaskStopReason reason) override {
    log.push_back("task_stopped:" + task_id);
    stopped_events.push_back({ext_id, task_id, reason});
  }
  void OnTaskPermissionsChanged(
      const extensions::ExtensionId& ext_id,
      const TaskPermissionsChangeEvent& event) override {
    log.push_back("perm_changed:" + event.task_id);
    perm_events.emplace_back(ext_id, event);
  }

  std::vector<std::string> log;
  std::vector<StoppedRecord> stopped_events;
  std::vector<std::pair<extensions::ExtensionId, TaskPermissionsChangeEvent>>
      perm_events;
};

TEST_F(AgentServiceTest, TaskEventsPauseResumeRevokeAndStop) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Events Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(extension);
  const extensions::ExtensionId id = extension->id();

  RecordingTaskEventObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  tabs::MockTabInterface write_tab_obj;
  ON_CALL(write_tab_obj, RegisterWillDetach(testing::_))
      .WillByDefault([](tabs::TabInterface::WillDetach) {
        return base::CallbackListSubscription();
      });
  const tabs::TabHandle write_tab = write_tab_obj.GetHandle();
  Agent::Conversation::Task task;
  task.title = u"Work";
  task.permissions.allowed_write_tabs = {write_tab};
  ASSERT_TRUE(service->StartStandaloneTask(id, "t1", task));
  observer.log.clear();

  // Pause & resume emit kUserPaused and kUserResumed after OnAgentsChanged().
  ASSERT_TRUE(service->PauseTabActuation(write_tab));
  ASSERT_EQ(1u, observer.perm_events.size());
  EXPECT_EQ(id, observer.perm_events[0].first);
  EXPECT_EQ("t1", observer.perm_events[0].second.task_id);
  EXPECT_EQ(TaskPermissionsChangeReason::kUserPaused,
            observer.perm_events[0].second.reason);
  EXPECT_THAT(observer.perm_events[0].second.paused_write_tabs,
              testing::UnorderedElementsAre(write_tab));
  EXPECT_THAT(observer.log,
              testing::ElementsAre("agents_changed", "perm_changed:t1"));

  observer.log.clear();
  ASSERT_TRUE(service->ResumeTabActuation(write_tab));
  ASSERT_EQ(2u, observer.perm_events.size());
  EXPECT_EQ(TaskPermissionsChangeReason::kUserResumed,
            observer.perm_events[1].second.reason);
  EXPECT_TRUE(observer.perm_events[1].second.paused_write_tabs.empty());
  EXPECT_THAT(observer.log,
              testing::ElementsAre("agents_changed", "perm_changed:t1"));

  // RevokeTabFromTask rejects invalid inputs, clears done_tabs across the
  // agent's conversations, leaves persisted tab grants intact, and emits
  // kUserRevoked.
  EXPECT_FALSE(service->RevokeTabFromTask(id, "t1", tabs::TabHandle::Null()));
  EXPECT_FALSE(service->RevokeTabFromTask(id, "missing", write_tab));
  EXPECT_FALSE(service->RevokeTabFromTask(id, "t1", tabs::TabHandle(999)));

  Agent::Conversation legacy;
  legacy.id = "legacy";
  legacy.title = u"Legacy";
  legacy.status = Agent::Conversation::Status::kFinished;
  legacy.done_tabs = {write_tab};
  ASSERT_TRUE(service->SetConversations(id, {legacy}));
  Agent::Conversation::Permissions persisted;
  persisted.allowed_write_tabs = {write_tab};
  service->RecordGrantedPermissions(id, persisted);

  observer.log.clear();
  ASSERT_TRUE(service->RevokeTabFromTask(id, "t1", write_tab));
  EXPECT_TRUE(service->HasPersistedTabPermission(id, write_tab,
                                                 /*require_write=*/true,
                                                 /*refresh_ttl=*/false));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(write_tab));
  ASSERT_EQ(3u, observer.perm_events.size());
  EXPECT_EQ(TaskPermissionsChangeReason::kUserRevoked,
            observer.perm_events[2].second.reason);
  EXPECT_TRUE(
      observer.perm_events[2].second.permissions.allowed_write_tabs.empty());
  EXPECT_THAT(observer.log,
              testing::ElementsAre("agents_changed", "perm_changed:t1"));

  // StopTaskWithReason returns false for unknown tasks and emits OnTaskStopped
  // for kUserStopped and kPolicyRevoked; StopTask() and UnloadExtension() do
  // not.
  EXPECT_FALSE(
      service->StopTaskWithReason(id, "missing", TaskStopReason::kUserStopped));
  observer.log.clear();
  ASSERT_TRUE(
      service->StopTaskWithReason(id, "t1", TaskStopReason::kUserStopped));
  ASSERT_EQ(1u, observer.stopped_events.size());
  EXPECT_EQ(id, observer.stopped_events[0].ext_id);
  EXPECT_EQ("t1", observer.stopped_events[0].task_id);
  EXPECT_EQ(TaskStopReason::kUserStopped, observer.stopped_events[0].reason);
  EXPECT_THAT(observer.log,
              testing::ElementsAre("agents_changed", "task_stopped:t1"));

  ASSERT_TRUE(service->StartStandaloneTask(id, "t2", task));
  ASSERT_TRUE(
      service->StopTaskWithReason(id, "t2", TaskStopReason::kPolicyRevoked));
  ASSERT_EQ(2u, observer.stopped_events.size());
  EXPECT_EQ(TaskStopReason::kPolicyRevoked, observer.stopped_events[1].reason);

  ASSERT_TRUE(service->StartStandaloneTask(id, "t3", task));
  ASSERT_TRUE(service->StopTask(id, "t3"));
  EXPECT_EQ(2u, observer.stopped_events.size());

  ASSERT_TRUE(service->StartStandaloneTask(id, "t4", task));
  UnloadExtension(extension);
  EXPECT_EQ(2u, observer.stopped_events.size());
}

TEST_F(AgentServiceTest, TaskEventsPolicyChangesFilteredToAffectedTasks) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId empty_agent =
      LoadAgentWithConversations(service, {}, "Empty Agent");
  const extensions::ExtensionId origin_agent =
      LoadAgentWithConversations(service, {}, "Origin Agent");

  RecordingTaskEventObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  const url::Origin example = url::Origin::Create(GURL("https://example.com"));
  const url::Origin other = url::Origin::Create(GURL("https://other.test"));

  Agent::Conversation::Task empty_task;
  empty_task.title = u"Empty";
  ASSERT_TRUE(service->StartStandaloneTask(empty_agent, "empty", empty_task));

  Agent::Conversation::Task origin_task;
  origin_task.title = u"Origin";
  origin_task.permissions.allowed_origins = {example};
  origin_task.permissions.allowed_origin_sources[example] =
      OriginPermissionSource::kAgent;
  ASSERT_TRUE(
      service->StartStandaloneTask(origin_agent, "origin", origin_task));
  observer.log.clear();

  // Unrelated origin edits and disallowing an already-untrusted kAgent origin
  // emit no events.
  prefs::AddAlwaysDisallowedOrigin(profile_.GetPrefs(), other);
  prefs::AddAlwaysAllowedOrigin(profile_.GetPrefs(), other);
  prefs::AddAlwaysDisallowedOrigin(profile_.GetPrefs(), example);
  EXPECT_TRUE(observer.perm_events.empty());

  // Moving `example` from disallowed to allowed emits exactly one
  // kPolicyChanged event (for `origin_agent` only, without OnAgentsChanged()).
  prefs::AddAlwaysAllowedOrigin(profile_.GetPrefs(), example);
  ASSERT_EQ(1u, observer.perm_events.size());
  EXPECT_EQ(origin_agent, observer.perm_events[0].first);
  EXPECT_EQ(TaskPermissionsChangeReason::kPolicyChanged,
            observer.perm_events[0].second.reason);
  EXPECT_THAT(observer.perm_events[0].second.permissions.allowed_origins,
              testing::UnorderedElementsAre(example));
  EXPECT_THAT(observer.log, testing::ElementsAre("perm_changed:origin"));

  // Moving `example` back from allowed to disallowed emits exactly one event;
  // removing the disallow entry emits none because `example` is still kAgent.
  prefs::AddAlwaysDisallowedOrigin(profile_.GetPrefs(), example);
  ASSERT_EQ(2u, observer.perm_events.size());
  EXPECT_TRUE(
      observer.perm_events[1].second.permissions.allowed_origins.empty());
  prefs::RemoveAlwaysDisallowedOrigin(profile_.GetPrefs(), example);
  EXPECT_EQ(2u, observer.perm_events.size());

  // Toggling auto-approve notifies only the task with a requested origin.
  service->SetAutoApprovePermissions(true);
  ASSERT_EQ(3u, observer.perm_events.size());
  EXPECT_EQ(origin_agent, observer.perm_events[2].first);
  EXPECT_THAT(observer.perm_events[2].second.permissions.allowed_origins,
              testing::UnorderedElementsAre(example));
  service->SetAutoApprovePermissions(false);
  ASSERT_EQ(4u, observer.perm_events.size());
  EXPECT_TRUE(
      observer.perm_events[3].second.permissions.allowed_origins.empty());

  // Enterprise-policy test setters emit only when effective origins change.
  service->SetEnterprisePolicyAllowedOriginsForTesting({other});
  EXPECT_EQ(4u, observer.perm_events.size());
  service->SetEnterprisePolicyAllowedOriginsForTesting({example});
  service->SetEnterprisePolicyAllowedOriginsForTesting({example});
  ASSERT_EQ(5u, observer.perm_events.size());
  EXPECT_THAT(observer.perm_events[4].second.permissions.allowed_origins,
              testing::UnorderedElementsAre(example));
  service->SetEnterprisePolicyDisallowedOriginsForTesting({example});
  service->SetEnterprisePolicyDisallowedOriginsForTesting({example});
  ASSERT_EQ(6u, observer.perm_events.size());
  EXPECT_TRUE(
      observer.perm_events[5].second.permissions.allowed_origins.empty());
}

TEST_F(AgentServiceOriginGatingTest, TaskEventsTabCloseSubscriptionLifecycle) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {}, "Tab Close Agent");

  RecordingTaskEventObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  base::RepeatingCallbackList<void(tabs::TabInterface*,
                                   tabs::TabInterface::DetachReason)>
      detach_callbacks;
  tabs::MockTabInterface live_tab;
  ON_CALL(live_tab, RegisterWillDetach(testing::_))
      .WillByDefault([&](tabs::TabInterface::WillDetach cb) {
        return detach_callbacks.Add(std::move(cb));
      });
  ON_CALL(live_tab, RegisterWillDiscardContents(testing::_))
      .WillByDefault([](tabs::TabInterface::WillDiscardContentsCallback) {
        return base::CallbackListSubscription();
      });
  const tabs::TabHandle write_handle = live_tab.GetHandle();

  Agent::Conversation::Task task;
  task.title = u"Work";
  task.permissions.allowed_write_tabs = {write_handle};
  ASSERT_TRUE(service->StartStandaloneTask(id, "t1", task));
  EXPECT_FALSE(detach_callbacks.empty());

  // Moving a tab to another window keeps permission and subscription intact.
  detach_callbacks.Notify(
      &live_tab, tabs::TabInterface::DetachReason::kInsertIntoOtherWindow);
  EXPECT_FALSE(detach_callbacks.empty());
  EXPECT_TRUE(observer.perm_events.empty());

  // Closing a live write tab removes access, reconciles BiDi sessions, fails
  // pending navigation reviews, unsubscribes, and emits kTabClosed.
  AgentPermissionsManager* manager =
      RegisterAndAttachSession(service, id, "sess-1", "t1");
  ASSERT_NE(nullptr, manager);
  navigables_["nav-1"] = {.tab = write_handle};
  ASSERT_TRUE(
      RequestAccess(manager, "sess-1", {{"nav-1", TabAccessLevel::kWrite}})
          .approved);
  std::optional<std::string> access_reason;
  manager->SetOnAccessChanged(
      "sess-1", base::BindLambdaForTesting([&](const NavigableAccessLevels&,
                                               std::optional<std::string> r) {
        access_reason = std::move(r);
      }));

  service->SetChromeNavigationPolicyCallbackForTesting(
      base::BindLambdaForTesting(
          [](const NavigationReviewRequest&,
             base::OnceCallback<void(NavigationReviewDecision)> cb) {
            std::move(cb).Run(NavigationReviewDecision::kAllow);
          }));
  service->SetNavigationReviewDispatchCallback(
      base::BindLambdaForTesting([](const NavigationReviewRequest&) {
        return NavigationReviewDispatchResult::kDispatched;
      }));
  base::test::TestFuture<bool> review_result;
  std::string request_id = service->ReviewWriteableTabNavigation(
      write_handle, GURL("https://a.example"), GURL("https://b.example"),
      /*is_redirect=*/false, /*is_api_initiated=*/true,
      review_result.GetCallback());
  ASSERT_FALSE(request_id.empty());

  detach_callbacks.Notify(&live_tab, tabs::TabInterface::DetachReason::kDelete);
  EXPECT_TRUE(detach_callbacks.empty());
  ASSERT_EQ(1u, observer.perm_events.size());
  EXPECT_EQ(TaskPermissionsChangeReason::kTabClosed,
            observer.perm_events[0].second.reason);
  EXPECT_TRUE(
      observer.perm_events[0].second.permissions.allowed_write_tabs.empty());
  EXPECT_TRUE(observer.perm_events[0].second.paused_write_tabs.empty());
  // ReconcileSessions() and navigation-review callbacks deliver asynchronously.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return access_reason.has_value(); }));
  EXPECT_EQ("The tab was closed.", access_reason);
  EXPECT_FALSE(review_result.Take());

  // Closing a paused write tab also clears `paused_actuation_tabs_`.
  Agent::Conversation::Permissions paused_perms;
  paused_perms.allowed_write_tabs = {write_handle};
  ASSERT_TRUE(service->UpdateTaskPermissions(id, "t1", paused_perms));
  EXPECT_FALSE(detach_callbacks.empty());
  ASSERT_TRUE(service->PauseTabActuation(write_handle));
  observer.perm_events.clear();
  detach_callbacks.Notify(&live_tab, tabs::TabInterface::DetachReason::kDelete);
  EXPECT_TRUE(detach_callbacks.empty());
  EXPECT_FALSE(service->IsTabActuationPaused(write_handle));
  ASSERT_EQ(1u, observer.perm_events.size());
  EXPECT_EQ(TaskPermissionsChangeReason::kTabClosed,
            observer.perm_events[0].second.reason);
  EXPECT_TRUE(observer.perm_events[0].second.paused_write_tabs.empty());

  // Removing the tab via UpdateTaskPermissions() drops the detach subscription.
  ASSERT_TRUE(service->UpdateTaskPermissions(id, "t1", paused_perms));
  EXPECT_FALSE(detach_callbacks.empty());
  ASSERT_TRUE(service->UpdateTaskPermissions(id, "t1", {}));
  EXPECT_TRUE(detach_callbacks.empty());

  // RecordAgentCreatedTab() subscribes to detach and emits kTabClosed on close.
  observer.perm_events.clear();
  service->RecordAgentCreatedTab(id, write_handle, "t1");
  EXPECT_FALSE(detach_callbacks.empty());
  detach_callbacks.Notify(&live_tab, tabs::TabInterface::DetachReason::kDelete);
  ASSERT_EQ(1u, observer.perm_events.size());
  EXPECT_EQ(TaskPermissionsChangeReason::kTabClosed,
            observer.perm_events[0].second.reason);

  // Stopping a task drops its detach subscription so later detach is a no-op.
  ASSERT_TRUE(service->UpdateTaskPermissions(id, "t1", paused_perms));
  EXPECT_FALSE(detach_callbacks.empty());
  ASSERT_TRUE(service->StopTask(id, "t1"));
  EXPECT_TRUE(detach_callbacks.empty());
}

TEST_F(AgentServiceTest, SetAgentTabStatesValidationAndTransitions) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  const extensions::ExtensionId id =
      LoadAgentWithConversations(service, {}, "Tab States Agent");

  RecordingTaskEventObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> observation(
      &observer);
  observation.Observe(service);

  const tabs::TabHandle write_tab(601);
  const tabs::TabHandle read_tab(602);
  const tabs::TabHandle other_tab(603);
  const tabs::TabHandle shared_tab(604);

  Agent::Conversation::Task task;
  task.title = u"Work";
  task.permissions.allowed_write_tabs = {write_tab};
  task.permissions.allowed_read_tabs = {read_tab};
  ASSERT_TRUE(service->StartStandaloneTask(id, "t1", task));
  observer.log.clear();

  // Unknown agent is rejected; empty map is a no-op without notifying.
  EXPECT_FALSE(service->SetAgentTabStates("missing", {}));
  EXPECT_TRUE(service->SetAgentTabStates(id, {}));
  EXPECT_TRUE(observer.log.empty());

  // Null handles and unpermitted active states fail atomically.
  EXPECT_FALSE(service->SetAgentTabStates(
      id, {{read_tab, AgentTabStateRequest::kNeedsAttention},
           {tabs::TabHandle::Null(), AgentTabStateRequest::kDone}}));
  EXPECT_FALSE(service->SetAgentTabStates(
      id, {{read_tab, AgentTabStateRequest::kNeedsAttention},
           {other_tab, AgentTabStateRequest::kReading}}));
  EXPECT_FALSE(service->SetAgentTabStates(
      id, {{write_tab, AgentTabStateRequest::kPaused},
           {read_tab, AgentTabStateRequest::kWorking}}));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(read_tab));
  EXPECT_EQ(TabActivityState::kWorking,
            service->GetTabActivityState(write_tab));
  EXPECT_TRUE(observer.log.empty());

  // Active state transitions and kIdle clearing work as expected.
  ASSERT_TRUE(service->SetAgentTabStates(
      id, {{read_tab, AgentTabStateRequest::kReading},
           {write_tab, AgentTabStateRequest::kPaused}}));
  EXPECT_EQ(TabActivityState::kReading, service->GetTabActivityState(read_tab));
  EXPECT_EQ(TabActivityState::kPausedByAgent,
            service->GetTabActivityState(write_tab));
  ASSERT_TRUE(service->SetAgentTabStates(
      id, {{read_tab, AgentTabStateRequest::kNeedsAttention},
           {write_tab, AgentTabStateRequest::kWorking}}));
  EXPECT_EQ(TabActivityState::kNeedsHumanInput,
            service->GetTabActivityState(read_tab));
  EXPECT_EQ(TabActivityState::kWorking,
            service->GetTabActivityState(write_tab));
  ASSERT_TRUE(service->SetAgentTabStates(
      id, {{read_tab, AgentTabStateRequest::kIdle},
           {write_tab, AgentTabStateRequest::kIdle}}));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(read_tab));
  EXPECT_EQ(TabActivityState::kWorking,
            service->GetTabActivityState(write_tab));

  // Setting kPaused when the same agent also holds a read task with
  // kNeedsAttention on the tab clears the read-task override so kPaused is not
  // shadowed.
  Agent::Conversation::Task t_read;
  t_read.title = u"Read";
  t_read.permissions.allowed_read_tabs = {shared_tab};
  ASSERT_TRUE(service->StartStandaloneTask(id, "t-read", t_read));
  ASSERT_TRUE(service->SetAgentTabStates(
      id, {{shared_tab, AgentTabStateRequest::kNeedsAttention}}));
  Agent::Conversation::Task t_write;
  t_write.title = u"Write";
  t_write.permissions.allowed_write_tabs = {shared_tab};
  ASSERT_TRUE(service->StartStandaloneTask(id, "t-write", t_write));
  ASSERT_TRUE(service->SetAgentTabStates(
      id, {{shared_tab, AgentTabStateRequest::kPaused}}));
  EXPECT_EQ(TabActivityState::kPausedByAgent,
            service->GetTabActivityState(shared_tab));
  ASSERT_TRUE(service->StopTask(id, "t-read"));
  ASSERT_TRUE(service->StopTask(id, "t-write"));

  // kDone/kIdle are allowed on any non-null tab, and active write state retains
  // higher visual priority than kDone until cleared or stopped.
  ASSERT_TRUE(service->SetAgentTabStates(
      id, {{other_tab, AgentTabStateRequest::kDone},
           {write_tab, AgentTabStateRequest::kDone}}));
  EXPECT_EQ(TabActivityState::kDone, service->GetTabActivityState(other_tab));
  EXPECT_EQ(TabActivityState::kWorking,
            service->GetTabActivityState(write_tab));
  ASSERT_TRUE(service->StopTask(id, "t1"));
  EXPECT_EQ(TabActivityState::kDone, service->GetTabActivityState(write_tab));
  ASSERT_TRUE(service->SetAgentTabStates(
      id, {{other_tab, AgentTabStateRequest::kIdle},
           {write_tab, AgentTabStateRequest::kIdle}}));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(other_tab));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(write_tab));
}

TEST_F(AgentServiceTest, AgentDoneTabsCleanupOnCloseUnloadAndReset) {
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Done Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(extension);
  const extensions::ExtensionId id = extension->id();

  base::RepeatingCallbackList<void(tabs::TabInterface*,
                                   tabs::TabInterface::DetachReason)>
      detach_callbacks;
  tabs::MockTabInterface live_tab;
  ON_CALL(live_tab, RegisterWillDetach(testing::_))
      .WillByDefault([&](tabs::TabInterface::WillDetach cb) {
        return detach_callbacks.Add(std::move(cb));
      });
  const tabs::TabHandle handle = live_tab.GetHandle();

  ASSERT_TRUE(
      service->SetAgentTabStates(id, {{handle, AgentTabStateRequest::kDone}}));
  EXPECT_EQ(TabActivityState::kDone, service->GetTabActivityState(handle));
  EXPECT_FALSE(detach_callbacks.empty());
  // Moving across windows keeps kDone; closing prunes it and unsubscribes.
  detach_callbacks.Notify(
      &live_tab, tabs::TabInterface::DetachReason::kInsertIntoOtherWindow);
  EXPECT_EQ(TabActivityState::kDone, service->GetTabActivityState(handle));
  detach_callbacks.Notify(&live_tab, tabs::TabInterface::DetachReason::kDelete);
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(handle));
  EXPECT_TRUE(detach_callbacks.empty());

  // UnloadExtension clears agent_done_tabs_ and drops detach subscriptions.
  ASSERT_TRUE(
      service->SetAgentTabStates(id, {{handle, AgentTabStateRequest::kDone}}));
  EXPECT_FALSE(detach_callbacks.empty());
  UnloadExtension(extension);
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(handle));
  EXPECT_TRUE(detach_callbacks.empty());

  // StartTask() clears stale agent_done_tabs_ for the new task's tabs.
  LoadExtension(extension);
  ASSERT_TRUE(
      service->SetAgentTabStates(id, {{handle, AgentTabStateRequest::kDone}}));
  Agent::Conversation::Task read_task;
  read_task.title = u"Read";
  read_task.permissions.allowed_read_tabs = {handle};
  ASSERT_TRUE(service->StartStandaloneTask(id, "t-read", read_task));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(handle));
  ASSERT_TRUE(service->StopTask(id, "t-read"));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(handle));
  EXPECT_TRUE(detach_callbacks.empty());

  // RevokeTabFromTask() clears agent_done_tabs_ so revoking a write tab marked
  // kDone transitions to kIdle rather than revealing kDone.
  Agent::Conversation::Task write_task;
  write_task.title = u"Write";
  write_task.permissions.allowed_write_tabs = {handle};
  ASSERT_TRUE(service->StartStandaloneTask(id, "t-write", write_task));
  ASSERT_TRUE(
      service->SetAgentTabStates(id, {{handle, AgentTabStateRequest::kDone}}));
  EXPECT_EQ(TabActivityState::kWorking, service->GetTabActivityState(handle));
  ASSERT_TRUE(service->RevokeTabFromTask(id, "t-write", handle));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(handle));
  ASSERT_TRUE(service->StopTask(id, "t-write"));
  EXPECT_TRUE(detach_callbacks.empty());

  // SetAgentsForTesting dropping the agent prunes agent_done_tabs_.
  ASSERT_TRUE(
      service->SetAgentTabStates(id, {{handle, AgentTabStateRequest::kDone}}));
  service->SetAgentsForTesting({});
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(handle));
  EXPECT_TRUE(detach_callbacks.empty());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(AgentServiceTest, HeadlessTabManagerLifecycleOnStopAndUnload) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  AgentHeadlessTabManager* manager = service->GetHeadlessTabManager();
  ASSERT_NE(nullptr, manager);

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Headless Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(extension);
  const extensions::ExtensionId id = extension->id();

  Agent::Conversation c1;
  c1.id = "c1";
  c1.title = u"Task 1";
  Agent::Conversation c2;
  c2.id = "c2";
  c2.title = u"Task 2";
  ASSERT_TRUE(service->SetConversations(id, {c1, c2}));

  // Creating a headless tab requires an active task.
  EXPECT_FALSE(manager->Create(id, "c1").has_value());

  ASSERT_TRUE(service->StartTask(id, "c1", MakeSampleTask()));
  ASSERT_TRUE(service->StartTask(id, "c2", MakeSampleTask()));

  auto h1 = manager->Create(id, "c1");
  ASSERT_TRUE(h1.has_value()) << h1.error();
  auto h2 = manager->Create(id, "c2");
  ASSERT_TRUE(h2.has_value()) << h2.error();
  EXPECT_EQ(2u, manager->Query(id, std::nullopt).size());

  // StopTask closes only headless tabs belonging to that task.
  ASSERT_TRUE(service->StopTask(id, "c1"));
  EXPECT_FALSE(manager->Get(id, h1->id).has_value());
  EXPECT_TRUE(manager->Get(id, h2->id).has_value());

  // Unloading the extension cleans up all remaining headless tabs.
  UnloadExtension(extension);
  EXPECT_FALSE(manager->HasHeadlessTabsForAgent(id));
}

TEST_F(AgentServiceTest, HeadlessTabsCloseAfterSessionTeardown) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  AgentService* service = AgentServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(nullptr, service);
  AgentHeadlessTabManager* manager = service->GetHeadlessTabManager();
  ASSERT_NE(nullptr, manager);

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Headless Order Agent")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  LoadExtension(extension);
  const extensions::ExtensionId id = extension->id();

  navigables_["nav-2"] = {.tab = tabs::TabHandle(2)};
  ASSERT_TRUE(service->StartStandaloneTask(id, "standalone", MakeSampleTask()));
  AgentPermissionsManager* perms =
      RegisterAndAttachSession(service, id, "s-standalone", "standalone");
  ASSERT_NE(nullptr, perms);
  ASSERT_TRUE(
      RequestAccess(perms, "s-standalone", {{"nav-2", TabAccessLevel::kWrite}})
          .approved);
  auto h_standalone = manager->Create(id, "standalone");
  ASSERT_TRUE(h_standalone.has_value()) << h_standalone.error();

  Agent::Conversation c1;
  c1.id = "c1";
  c1.title = u"Task 1";
  ASSERT_TRUE(service->SetConversations(id, {c1}));
  ASSERT_TRUE(service->StartTask(id, "c1", MakeSampleTask()));
  ASSERT_NE(nullptr, RegisterAndAttachSession(service, id, "s-c1", "c1"));
  ASSERT_TRUE(RequestAccess(perms, "s-c1", {{"nav-2", TabAccessLevel::kWrite}})
                  .approved);
  auto h_c1 = manager->Create(id, "c1");
  ASSERT_TRUE(h_c1.has_value()) << h_c1.error();

  class RemovalObserver : public AgentHeadlessTabManager::Observer {
   public:
    RemovalObserver(AgentHeadlessTabManager* manager,
                    AgentPermissionsManager* perms,
                    int standalone_tab_id,
                    int conv_tab_id)
        : perms_(perms),
          standalone_tab_id_(standalone_tab_id),
          conv_tab_id_(conv_tab_id) {
      observation_.Observe(manager);
    }

    void OnHeadlessTabRemoved(const extensions::ExtensionId&,
                              int headless_tab_id,
                              AgentHeadlessTabRemoveReason reason) override {
      EXPECT_EQ(AgentHeadlessTabRemoveReason::kClosed, reason);
      if (headless_tab_id == standalone_tab_id_) {
        auto granted = perms_->GetGrantedAccessForTesting("s-standalone");
        standalone_grants_cleared = granted.has_value() && granted->empty();
      } else if (headless_tab_id == conv_tab_id_) {
        auto granted = perms_->GetGrantedAccessForTesting("s-c1");
        conv_grants_cleared = granted.has_value() && granted->empty();
      }
    }

    bool standalone_grants_cleared = false;
    bool conv_grants_cleared = false;

   private:
    raw_ptr<AgentPermissionsManager> perms_;
    const int standalone_tab_id_;
    const int conv_tab_id_;
    base::ScopedObservation<AgentHeadlessTabManager,
                            AgentHeadlessTabManager::Observer>
        observation_{this};
  };

  RemovalObserver observer(manager, perms, h_standalone->id, h_c1->id);

  // StopTask() detaches standalone sessions before closing headless tabs.
  ASSERT_TRUE(service->StopTask(id, "standalone"));
  EXPECT_TRUE(observer.standalone_grants_cleared);
  EXPECT_FALSE(manager->Get(id, h_standalone->id).has_value());

  // SetConversations() reconciles removed sessions before closing headless
  // tabs.
  ASSERT_TRUE(service->SetConversations(id, {}));
  EXPECT_TRUE(observer.conv_grants_cleared);
  EXPECT_FALSE(manager->Get(id, h_c1->id).has_value());
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace agents
