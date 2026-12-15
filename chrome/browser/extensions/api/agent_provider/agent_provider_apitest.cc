// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "base/values.h"
#include "chrome/browser/agent_provider/agent_provider_service.h"
#include "chrome/browser/agent_provider/agent_provider_service_factory.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "content/public/test/browser_test.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {

namespace {

using ::agent_provider::AgentProviderService;
using ::agent_provider::AgentProviderServiceFactory;
using ::agent_provider::SendMessageRequest;
using ::agent_provider::TaskRecord;
using ::agent_provider::TaskStatus;
using ::testing::IsEmpty;
using ::testing::Not;

constexpr char kProviderManifest[] = R"({
  "name": "Agent Provider Test",
  "manifest_version": 3,
  "version": "0.1",
  "permissions": ["agentProvider"],
  "background": {"service_worker": "background.js"}
})";

}  // namespace

// Runs each test with `extensions_features::kApiAgentProvider` enabled and
// disabled.
class AgentProviderAvailabilityApiTest : public base::test::WithFeatureOverride,
                                         public ExtensionApiTest {
 public:
  AgentProviderAvailabilityApiTest()
      : base::test::WithFeatureOverride(
            extensions_features::kApiAgentProvider) {}
};

// Tests that `chrome.agentProvider` is available only to extensions declaring
// `"agentProvider"` when `kApiAgentProvider` is enabled, without requiring
// `"side_panel"`.
IN_PROC_BROWSER_TEST_P(AgentProviderAvailabilityApiTest,
                       NamespaceAvailability) {
  TestExtensionDir test_dir;
  test_dir.WriteManifest(kProviderManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
  const Extension* extension = LoadExtension(
      test_dir.UnpackedPath(), {.ignore_manifest_warnings = true});
  ASSERT_TRUE(extension);

  if (IsParamFeatureEnabled()) {
    EXPECT_THAT(extension->install_warnings(), IsEmpty());
  } else {
    EXPECT_THAT(extension->install_warnings(), Not(IsEmpty()));
  }

  base::Value result = ExecuteScriptInBackgroundPage(
      extension->id(),
      "chrome.test.sendScriptResult(typeof chrome.agentProvider);");
  EXPECT_EQ(IsParamFeatureEnabled() ? "object" : "undefined", result);

  if (IsParamFeatureEnabled()) {
    TestExtensionDir non_provider_dir;
    non_provider_dir.WriteManifest(R"({
      "name": "Non-provider test",
      "manifest_version": 3,
      "version": "0.1",
      "background": {"service_worker": "background.js"}
    })");
    non_provider_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
    const Extension* non_provider =
        LoadExtension(non_provider_dir.UnpackedPath());
    ASSERT_TRUE(non_provider);
    EXPECT_EQ(
        "undefined",
        ExecuteScriptInBackgroundPage(
            non_provider->id(),
            "chrome.test.sendScriptResult(typeof chrome.agentProvider);"));
  }
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(AgentProviderAvailabilityApiTest);

// End-to-end runtime tests for `chrome.agentProvider` with `kApiAgentProvider`
// enabled.
class AgentProviderApiTest : public ExtensionApiTest {
 public:
  AgentProviderApiTest() {
    feature_list_.InitAndEnableFeature(extensions_features::kApiAgentProvider);
  }

 protected:
  const Extension* LoadProviderExtension(TestExtensionDir& dir,
                                         const std::string& name) {
    dir.WriteManifest(base::StringPrintf(R"({
      "name": "%s",
      "manifest_version": 3,
      "version": "0.1",
      "permissions": ["agentProvider"],
      "background": {"service_worker": "background.js"}
    })",
                                         name.c_str()));
    dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
    return LoadExtension(dir.UnpackedPath());
  }

  base::Value CallUpdateTask(const ExtensionId& extension_id,
                             const std::string& arg_js) {
    return ExecuteScriptInBackgroundPage(extension_id,
                                         base::StringPrintf(R"(
          (async () => {
            try {
              await chrome.agentProvider.updateTask(%s);
              chrome.test.sendScriptResult('ok');
            } catch (error) {
              chrome.test.sendScriptResult(error.message);
            }
          })();
        )",
                                                            arg_js.c_str()));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests end-to-end `onSendMessage` dispatch to only the target extension and
// settlement via `updateTask({taskId, text})`.
IN_PROC_BROWSER_TEST_F(AgentProviderApiTest, OnSendMessageAndUpdateTask) {
  TestExtensionDir target_dir;
  const Extension* target = LoadProviderExtension(target_dir, "Target agent");
  ASSERT_TRUE(target);

  TestExtensionDir bystander_dir;
  const Extension* bystander =
      LoadProviderExtension(bystander_dir, "Bystander agent");
  ASSERT_TRUE(bystander);
  ASSERT_NE(target->id(), bystander->id());

  ASSERT_EQ("ok", ExecuteScriptInBackgroundPage(target->id(), R"(
    chrome.agentProvider.onSendMessage.addListener(async (details) => {
      chrome.test.assertEq('Summarize docs', details.prompt);
      await chrome.agentProvider.updateTask({
        taskId: details.taskId,
        text: 'Summary ready'
      });
      chrome.test.sendMessage('target_done');
    });
    chrome.test.sendScriptResult('ok');
  )"));

  ASSERT_EQ("ok", ExecuteScriptInBackgroundPage(bystander->id(), R"(
    self.heardMessages = [];
    chrome.agentProvider.onSendMessage.addListener((details) => {
      self.heardMessages.push(details);
    });
    chrome.test.sendScriptResult('ok');
  )"));

  AgentProviderService* service =
      AgentProviderServiceFactory::GetForProfile(profile());
  ASSERT_NE(service, nullptr);

  ExtensionTestMessageListener done_listener("target_done");
  base::test::TestFuture<const TaskRecord&> settled_future;

  SendMessageRequest req;
  req.extension_id = target->id();
  req.prompt = "Summarize docs";
  auto task_id =
      service->SendMessage(std::move(req), settled_future.GetCallback());
  ASSERT_TRUE(task_id.has_value()) << task_id.error();

  EXPECT_TRUE(done_listener.WaitUntilSatisfied());
  TaskRecord settled = settled_future.Take();
  EXPECT_EQ(settled.task_id, *task_id);
  EXPECT_EQ(settled.status, TaskStatus::kCompleted);
  EXPECT_EQ(settled.response_text, "Summary ready");
  EXPECT_EQ(settled.error_message, "");

  EXPECT_EQ(
      "[]",
      ExecuteScriptInBackgroundPage(
          bystander->id(),
          "chrome.test.sendScriptResult(JSON.stringify(self.heardMessages));"));
}

// Tests that `updateTask({taskId, error})` settles the task as failed.
IN_PROC_BROWSER_TEST_F(AgentProviderApiTest, UpdateTaskWithError) {
  TestExtensionDir target_dir;
  const Extension* target = LoadProviderExtension(target_dir, "Error agent");
  ASSERT_TRUE(target);

  ASSERT_EQ("ok", ExecuteScriptInBackgroundPage(target->id(), R"(
    chrome.agentProvider.onSendMessage.addListener(async (details) => {
      await chrome.agentProvider.updateTask({
        taskId: details.taskId,
        error: 'boom'
      });
    });
    chrome.test.sendScriptResult('ok');
  )"));

  AgentProviderService* service =
      AgentProviderServiceFactory::GetForProfile(profile());
  ASSERT_NE(service, nullptr);

  base::test::TestFuture<const TaskRecord&> settled_future;
  SendMessageRequest req;
  req.extension_id = target->id();
  req.prompt = "Trigger failure";
  ASSERT_TRUE(service->SendMessage(std::move(req), settled_future.GetCallback())
                  .has_value());

  TaskRecord settled = settled_future.Take();
  EXPECT_EQ(settled.status, TaskStatus::kFailed);
  EXPECT_EQ(settled.error_message, "boom");
}

// Tests that `updateTask()` validates inputs and rejects updates for missing
// or non-owned tasks.
IN_PROC_BROWSER_TEST_F(AgentProviderApiTest,
                       UpdateTaskRejectsInvalidInputAndWrongOwner) {
  TestExtensionDir owner_dir;
  const Extension* owner = LoadProviderExtension(owner_dir, "Owner agent");
  ASSERT_TRUE(owner);

  TestExtensionDir other_dir;
  const Extension* other = LoadProviderExtension(other_dir, "Other agent");
  ASSERT_TRUE(other);

  AgentProviderService* service =
      AgentProviderServiceFactory::GetForProfile(profile());
  ASSERT_NE(service, nullptr);

  base::test::TestFuture<const TaskRecord&> settled_future;
  SendMessageRequest req;
  req.extension_id = owner->id();
  req.prompt = "Owned task";
  auto task_id =
      service->SendMessage(std::move(req), settled_future.GetCallback());
  ASSERT_TRUE(task_id.has_value());

  EXPECT_EQ("taskId must not be empty.",
            CallUpdateTask(owner->id(), "{taskId: '', text: 'ok'}"));
  EXPECT_EQ(
      "taskId is limited to 256 characters.",
      CallUpdateTask(owner->id(), "{taskId: 'a'.repeat(257), text: 'ok'}"));
  EXPECT_EQ("Task update must provide text or error.",
            CallUpdateTask(owner->id(), base::StringPrintf("{taskId: '%s'}",
                                                           task_id->c_str())));
  EXPECT_EQ("error must not be empty when provided.",
            CallUpdateTask(owner->id(),
                           base::StringPrintf("{taskId: '%s', error: ''}",
                                              task_id->c_str())));
  EXPECT_EQ(
      "text is limited to 65536 characters.",
      CallUpdateTask(owner->id(), base::StringPrintf(
                                      "{taskId: '%s', text: 'a'.repeat(65537)}",
                                      task_id->c_str())));
  EXPECT_EQ(
      "error is limited to 1024 characters.",
      CallUpdateTask(owner->id(), base::StringPrintf(
                                      "{taskId: '%s', error: 'a'.repeat(1025)}",
                                      task_id->c_str())));
  EXPECT_EQ("Task not found.",
            CallUpdateTask(owner->id(), "{taskId: 'missing_id', text: 'ok'}"));
  EXPECT_EQ("Task not found.",
            CallUpdateTask(other->id(),
                           base::StringPrintf("{taskId: '%s', text: 'spoof'}",
                                              task_id->c_str())));

  // Confirm the task was untouched by all rejected calls, then settle it and
  // verify duplicate updates are rejected.
  EXPECT_FALSE(settled_future.IsReady());
  EXPECT_EQ("ok",
            CallUpdateTask(owner->id(),
                           base::StringPrintf("{taskId: '%s', text: 'done'}",
                                              task_id->c_str())));
  TaskRecord settled = settled_future.Take();
  EXPECT_EQ(settled.status, TaskStatus::kCompleted);
  EXPECT_EQ(settled.response_text, "done");
  EXPECT_EQ("Task not found.",
            CallUpdateTask(owner->id(),
                           base::StringPrintf("{taskId: '%s', text: 'again'}",
                                              task_id->c_str())));
}

}  // namespace extensions
