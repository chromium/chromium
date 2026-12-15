// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agent_provider/agent_provider_service.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agent_provider/agent_provider_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/unloaded_extension_reason.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agent_provider {

namespace {

scoped_refptr<const extensions::Extension> CreateProviderExtension(
    const std::string& id_seed,
    const std::string& short_name,
    const std::string& full_name,
    const std::string& description) {
  extensions::ExtensionBuilder builder(full_name);
  builder.SetID(id_seed)
      .AddAPIPermission("agentProvider")
      .SetManifestKey("description", description);
  if (!short_name.empty()) {
    builder.SetManifestKey("short_name", short_name);
  }
  return builder.Build();
}

class RecordingObserver : public AgentProviderService::Observer {
 public:
  void OnMessageDispatched(const extensions::ExtensionId& extension_id,
                           const DispatchedMessage& message) override {
    dispatched.emplace_back(extension_id, message);
  }

  std::vector<std::pair<extensions::ExtensionId, DispatchedMessage>> dispatched;
};

}  // namespace

TEST(AgentProviderServiceFactoryTest, ReturnsNullWhenFeatureDisabled) {
  content::BrowserTaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(extensions_features::kApiAgentProvider);
  TestingProfile profile;

  EXPECT_EQ(AgentProviderServiceFactory::GetForProfile(&profile), nullptr);
}

TEST(AgentProviderServiceFactoryTest, ReturnsNullForOffTheRecordProfile) {
  content::BrowserTaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(extensions_features::kApiAgentProvider);
  TestingProfile profile;
  TestingProfile* otr_profile =
      TestingProfile::Builder().BuildIncognito(&profile);

  EXPECT_NE(AgentProviderServiceFactory::GetForProfile(&profile), nullptr);
  EXPECT_EQ(AgentProviderServiceFactory::GetForProfile(otr_profile), nullptr);
}

class AgentProviderServiceTest : public testing::Test {
 protected:
  void SetUp() override {
    feature_list_.InitAndEnableFeature(extensions_features::kApiAgentProvider);
  }

  void AddEnabledExtension(
      scoped_refptr<const extensions::Extension> extension) {
    extensions::ExtensionRegistry::Get(&profile_)->AddEnabled(extension);
    extensions::ExtensionRegistry::Get(&profile_)->TriggerOnLoaded(
        extension.get());
  }

  void UnloadExtension(const extensions::Extension* extension) {
    extensions::ExtensionRegistry::Get(&profile_)->RemoveEnabled(
        extension->id());
    extensions::ExtensionRegistry::Get(&profile_)->TriggerOnUnloaded(
        extension, extensions::UnloadedExtensionReason::DISABLE);
  }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  TestingProfile profile_;
};

TEST_F(AgentProviderServiceTest, EnumeratesProvidersAndLooksUpByExtensionId) {
  auto ext1 = CreateProviderExtension(std::string(32, 'a'), "Alpha",
                                      "Alpha Test Agent", "Test agent");
  auto ext2 = CreateProviderExtension(std::string(32, 'b'), "", "Beta",
                                      "Second test agent");
  auto regular_ext = extensions::ExtensionBuilder("Regular Extension")
                         .SetID(std::string(32, 'f'))
                         .Build();

  AgentProviderService* service =
      AgentProviderServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(service, nullptr);

  AddEnabledExtension(ext1);
  AddEnabledExtension(ext2);
  AddEnabledExtension(regular_ext);

  std::vector<AgentDescriptor> agents = service->GetRegisteredAgents();
  ASSERT_EQ(agents.size(), 2u);
  EXPECT_EQ(agents[0].extension_id, ext1->id());
  EXPECT_EQ(agents[0].name, "Alpha");
  EXPECT_EQ(agents[0].description, "Test agent");
  EXPECT_EQ(agents[1].extension_id, ext2->id());
  EXPECT_EQ(agents[1].name, "Beta");
  EXPECT_EQ(agents[1].description, "Second test agent");

  std::optional<AgentDescriptor> found = service->GetAgent(ext1->id());
  ASSERT_TRUE(found.has_value());
  EXPECT_EQ(found->extension_id, ext1->id());
  EXPECT_EQ(found->name, "Alpha");

  EXPECT_FALSE(service->GetAgent(regular_ext->id()).has_value());
  EXPECT_FALSE(service->GetAgent("missing").has_value());
}

TEST_F(AgentProviderServiceTest, DispatchesUpdatesAndRejectsWrongOwner) {
  auto alpha_ext = CreateProviderExtension(std::string(32, 'a'), "Alpha",
                                           "Alpha Agent", "Alpha");
  auto other_ext = CreateProviderExtension(std::string(32, 'b'), "Other",
                                           "Other Agent", "Other");
  AddEnabledExtension(alpha_ext);
  AddEnabledExtension(other_ext);

  AgentProviderService* service =
      AgentProviderServiceFactory::GetForProfile(&profile_);
  RecordingObserver observer;
  service->AddObserver(&observer);

  std::optional<TaskRecord> settled_record;
  SendMessageRequest req;
  req.extension_id = alpha_ext->id();
  req.prompt = "Summarize page";

  auto task_id_or_err = service->SendMessage(
      std::move(req), base::BindLambdaForTesting([&](const TaskRecord& rec) {
        settled_record = rec;
      }));
  ASSERT_TRUE(task_id_or_err.has_value());
  const std::string task_id = *task_id_or_err;

  ASSERT_EQ(observer.dispatched.size(), 1u);
  EXPECT_EQ(observer.dispatched[0].first, alpha_ext->id());
  EXPECT_EQ(observer.dispatched[0].second.task_id, task_id);
  EXPECT_EQ(observer.dispatched[0].second.prompt, "Summarize page");

  // Missing and wrong-owner updates return the same error so extensions cannot
  // probe task IDs belonging to other extensions.
  TaskUpdateInput missing;
  missing.task_id = "missing_task";
  missing.text = "nope";
  auto missing_res =
      service->OnTaskUpdated(alpha_ext->id(), std::move(missing));
  ASSERT_FALSE(missing_res.has_value());

  TaskUpdateInput spoofed;
  spoofed.task_id = task_id;
  spoofed.text = "hijacked";
  auto spoofed_res =
      service->OnTaskUpdated(other_ext->id(), std::move(spoofed));
  ASSERT_FALSE(spoofed_res.has_value());
  EXPECT_EQ(spoofed_res.error(), missing_res.error());
  EXPECT_FALSE(settled_record.has_value());

  // Completion update from owning extension settles waiter and removes task.
  TaskUpdateInput update;
  update.task_id = task_id;
  update.text = "Done!";
  ASSERT_TRUE(
      service->OnTaskUpdated(alpha_ext->id(), std::move(update)).has_value());

  ASSERT_TRUE(settled_record.has_value());
  EXPECT_EQ(settled_record->status, TaskStatus::kCompleted);
  EXPECT_EQ(settled_record->response_text, "Done!");

  // Duplicate updates after settlement must be rejected.
  TaskUpdateInput duplicate;
  duplicate.task_id = task_id;
  duplicate.text = "Again";
  EXPECT_FALSE(service->OnTaskUpdated(alpha_ext->id(), std::move(duplicate))
                   .has_value());

  service->RemoveObserver(&observer);
}

TEST_F(AgentProviderServiceTest, UnloadFailsPendingTasks) {
  auto alpha_ext = CreateProviderExtension(std::string(32, 'a'), "Alpha",
                                           "Alpha Agent", "Alpha");
  AddEnabledExtension(alpha_ext);

  AgentProviderService* service =
      AgentProviderServiceFactory::GetForProfile(&profile_);
  std::optional<TaskRecord> settled_record;
  SendMessageRequest req;
  req.extension_id = alpha_ext->id();
  req.prompt = "Long task";

  auto task_id_or_err = service->SendMessage(
      std::move(req), base::BindLambdaForTesting([&](const TaskRecord& rec) {
        settled_record = rec;
      }));
  ASSERT_TRUE(task_id_or_err.has_value());

  UnloadExtension(alpha_ext.get());

  ASSERT_TRUE(settled_record.has_value());
  EXPECT_EQ(settled_record->status, TaskStatus::kFailed);
  EXPECT_EQ(settled_record->error_message,
            "Agent provider extension was unloaded.");
}

TEST_F(AgentProviderServiceTest, EnforcesConcurrencyCapAndReleasesSlot) {
  auto alpha_ext = CreateProviderExtension(std::string(32, 'a'), "Alpha",
                                           "Alpha Agent", "Alpha");
  AddEnabledExtension(alpha_ext);
  AgentProviderService* service =
      AgentProviderServiceFactory::GetForProfile(&profile_);

  std::vector<std::string> active_ids;
  for (size_t i = 0; i < AgentProviderService::kMaxActiveTasksPerExtension;
       ++i) {
    SendMessageRequest req;
    req.extension_id = alpha_ext->id();
    req.prompt = "Active " + base::NumberToString(i);
    auto res = service->SendMessage(std::move(req), base::DoNothing());
    ASSERT_TRUE(res.has_value());
    active_ids.push_back(*res);
  }

  // Exceeding the active task cap is rejected.
  SendMessageRequest over_cap;
  over_cap.extension_id = alpha_ext->id();
  over_cap.prompt = "Too many";
  EXPECT_FALSE(
      service->SendMessage(std::move(over_cap), base::DoNothing()).has_value());

  // Completing a task frees an active slot for new requests.
  TaskUpdateInput done;
  done.task_id = active_ids.front();
  done.text = "ok";
  ASSERT_TRUE(
      service->OnTaskUpdated(alpha_ext->id(), std::move(done)).has_value());

  SendMessageRequest next_req;
  next_req.extension_id = alpha_ext->id();
  next_req.prompt = "Next";
  EXPECT_TRUE(
      service->SendMessage(std::move(next_req), base::DoNothing()).has_value());
}

}  // namespace agent_provider
