// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/common/chrome_features.h"
#include "components/version_info/channel.h"
#include "content/public/test/browser_test.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/install_warning.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {

namespace {

using ::agents::Agent;
using ::agents::AgentService;
using ::agents::AgentServiceFactory;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::IsEmpty;

auto EqualsConversation(std::string id,
                        std::u16string title,
                        std::u16string subtitle,
                        Agent::Conversation::Status status,
                        int64_t last_activity_time_ms) {
  return AllOf(
      Field(&Agent::Conversation::id, std::move(id)),
      Field(&Agent::Conversation::title, std::move(title)),
      Field(&Agent::Conversation::subtitle, std::move(subtitle)),
      Field(&Agent::Conversation::status, status),
      Field(&Agent::Conversation::last_activity_time,
            base::Time::FromMillisecondsSinceUnixEpoch(last_activity_time_ms)));
}

auto EqualsShortcut(std::string id, std::u16string title) {
  return AllOf(Field(&Agent::Shortcut::id, std::move(id)),
               Field(&Agent::Shortcut::title, std::move(title)));
}

}  // namespace

// Runs each test with `extensions_features::kApiAgent` enabled and disabled,
// on the stable channel to verify `kApiAgent` gates availability across
// channels.
class AgentAvailabilityApiTest : public base::test::WithFeatureOverride,
                                 public ExtensionApiTest {
 public:
  AgentAvailabilityApiTest()
      : base::test::WithFeatureOverride(extensions_features::kApiAgent) {}

 private:
  ScopedCurrentChannel current_channel_{version_info::Channel::STABLE};
};

// Tests that `chrome.agent` is available only to extensions declaring the
// `agent` manifest key when `kApiAgent` is enabled.
IN_PROC_BROWSER_TEST_P(AgentAvailabilityApiTest, NamespaceAvailability) {
  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "Agent test",
    "manifest_version": 3,
    "version": "0.1",
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
  const Extension* extension = LoadExtension(
      test_dir.UnpackedPath(), {.ignore_manifest_warnings = true});
  ASSERT_TRUE(extension);

  if (IsParamFeatureEnabled()) {
    EXPECT_THAT(extension->install_warnings(), IsEmpty());
  } else {
    EXPECT_THAT(
        extension->install_warnings(),
        ElementsAre(Field(&InstallWarning::message,
                          "'agent' requires the 'ApiAgent' feature flag to be "
                          "enabled.")));
  }

  base::Value result = ExecuteScriptInBackgroundPage(
      extension->id(), "chrome.test.sendScriptResult(typeof chrome.agent);");
  EXPECT_EQ(IsParamFeatureEnabled() ? "object" : "undefined", result);

  if (IsParamFeatureEnabled()) {
    TestExtensionDir non_agent_dir;
    non_agent_dir.WriteManifest(R"({
      "name": "Non-agent test",
      "manifest_version": 3,
      "version": "0.1",
      "background": {"service_worker": "background.js"}
    })");
    non_agent_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
    const Extension* non_agent = LoadExtension(non_agent_dir.UnpackedPath());
    ASSERT_TRUE(non_agent);
    EXPECT_EQ("undefined",
              ExecuteScriptInBackgroundPage(
                  non_agent->id(),
                  "chrome.test.sendScriptResult(typeof chrome.agent);"));
  }
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(AgentAvailabilityApiTest);

// Runs `chrome.agent` function tests with both `features::kAgents` and
// `extensions_features::kApiAgent` enabled on the stable channel.
class AgentApiTest : public ExtensionApiTest {
 public:
  AgentApiTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, extensions_features::kApiAgent}, {});
  }

 protected:
  // Loads an MV3 extension with the `agent` key and a service worker.
  const Extension* LoadAgentExtension() {
    test_dir_.WriteManifest(R"({
      "name": "Agent test",
      "manifest_version": 3,
      "version": "0.1",
      "background": {"service_worker": "background.js"},
      "agent": {}
    })");
    test_dir_.WriteFile(FILE_PATH_LITERAL("background.js"), "");
    return LoadExtension(test_dir_.UnpackedPath());
  }

  // Calls `chrome.agent.<function>(<args_js>)` and returns `"ok"` on resolution
  // or the error message on rejection or synchronous throw.
  base::Value CallAgentFunction(const ExtensionId& extension_id,
                                const std::string& function,
                                const std::string& args_js) {
    return ExecuteScriptInBackgroundPage(
        extension_id, base::StringPrintf(
                          R"(
              (async () => {
                try {
                  await chrome.agent.%s(%s);
                  chrome.test.sendScriptResult('ok');
                } catch (error) {
                  chrome.test.sendScriptResult(error.message);
                }
              })();
            )",
                          function.c_str(), args_js.c_str()));
  }

 private:
  ScopedCurrentChannel current_channel_{version_info::Channel::STABLE};
  base::test::ScopedFeatureList feature_list_;
  TestExtensionDir test_dir_;
};

// Tests that `chrome.agent.setConversations()` stores and sanitizes the passed
// conversations and that a subsequent call replaces the previous list.
IN_PROC_BROWSER_TEST_F(AgentApiTest, SetConversations) {
  using Status = Agent::Conversation::Status;

  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {
      id: 'draft',
      title: 'Draft\n  reply',
      subtitle: 'Waiting for approval',
      status: 'needs_human_input',
      lastActivityTime: 1700000000000
    },
    {
      id: 'sync',
      title: 'Background sync',
      status: 'ongoing',
      lastActivityTime: 1700000001000
    },
    {
      id: 'broken',
      title: 'Broken \u202etask',
      subtitle: 'Timed out',
      status: 'failed',
      lastActivityTime: 1700000002000
    }
  ])"));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  const Agent* agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(
      agent->conversations,
      ElementsAre(
          EqualsConversation("draft", u"Draft reply", u"Waiting for approval",
                             Status::kNeedsHumanInput, 1700000000000),
          EqualsConversation("sync", u"Background sync", u"", Status::kOngoing,
                             1700000001000),
          EqualsConversation("broken", u"Broken \u202etask\u202c", u"Timed out",
                             Status::kFailed, 1700000002000)));

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {
      id: 'summary',
      title: 'Summary ready',
      status: 'finished',
      lastActivityTime: 1700000003000
    }
  ])"));

  agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(agent->conversations, ElementsAre(EqualsConversation(
                                        "summary", u"Summary ready", u"",
                                        Status::kFinished, 1700000003000)));

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", "[]"));
  agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(agent->conversations, IsEmpty());
}

// Tests that invalid input rejects with an error and leaves the stored
// conversations unchanged.
IN_PROC_BROWSER_TEST_F(AgentApiTest, SetConversationsRejectsInvalidInput) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {
      id: 'existing',
      title: 'Existing',
      status: 'ongoing',
      lastActivityTime: 1700000000000
    }
  ])"));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  ASSERT_NE(nullptr, service->GetAgent(extension->id()));

  const struct {
    const char* name;
    const char* args_js;
    const char* expected_error;
  } kCases[] = {
      {"too many conversations",
       R"(Array.from({length: 101}, (_, i) => ({
            id: `${i}`,
            title: `Item ${i}`,
            status: 'ongoing',
            lastActivityTime: 1700000000000
          })))",
       "Too many conversations: maximum is 100."},
      {"empty ID",
       "[{id: '', title: 'Ok', status: 'ongoing', "
       "lastActivityTime: 1700000000000}]",
       "ID must not be empty."},
      {"over-limit ID",
       "[{id: 'a'.repeat(257), title: 'Ok', status: 'ongoing', "
       "lastActivityTime: 1700000000000}]",
       "ID is limited to 256 characters."},
      {"duplicate ID",
       R"([
            {
              id: 'same',
              title: 'One',
              status: 'ongoing',
              lastActivityTime: 1700000000000
            },
            {
              id: 'same',
              title: 'Two',
              status: 'ongoing',
              lastActivityTime: 1700000000000
            }
          ])",
       "Duplicate ID: same."},
      {"over-limit title",
       "[{id: 'a', title: 'a'.repeat(257), status: 'ongoing', "
       "lastActivityTime: 1700000000000}]",
       "Title is limited to 256 characters."},
      {"over-limit subtitle",
       "[{id: 'a', title: 'Ok', subtitle: 'a'.repeat(257), status: 'ongoing', "
       "lastActivityTime: 1700000000000}]",
       "Subtitle is limited to 256 characters."},
      {"empty title",
       "[{id: 'a', title: '', status: 'ongoing', "
       "lastActivityTime: 1700000000000}]",
       "Title must not be empty."},
      {"whitespace-only title",
       R"([{id: 'a', title: '  \n\t ', status: 'ongoing', )"
       "lastActivityTime: 1700000000000}]",
       "Title must not be empty."},
      {"control character in title",
       R"([{id: 'a', title: 'Bad\u0007title', status: 'ongoing', )"
       "lastActivityTime: 1700000000000}]",
       "Title must not contain control characters."},
      {"control character in subtitle",
       R"([{id: 'a', title: 'Ok', subtitle: 'Bad\u0007subtitle', )"
       "status: 'ongoing', lastActivityTime: 1700000000000}]",
       "Subtitle must not contain control characters."},
      {"negative last activity time",
       "[{id: 'a', title: 'Ok', status: 'ongoing', lastActivityTime: -1}]",
       "lastActivityTime must be between 0 and 8640000000000000 "
       "milliseconds."},
      {"last activity time above max",
       "[{id: 'a', title: 'Ok', status: 'ongoing', "
       "lastActivityTime: 8.64e15 + 1}]",
       "lastActivityTime must be between 0 and 8640000000000000 "
       "milliseconds."},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    EXPECT_EQ(test_case.expected_error,
              CallAgentFunction(extension->id(), "setConversations",
                                test_case.args_js));
    const Agent* agent = service->GetAgent(extension->id());
    ASSERT_NE(nullptr, agent);
    EXPECT_THAT(agent->conversations,
                ElementsAre(Field(&Agent::Conversation::title, u"Existing")));
  }
}

// Tests that `chrome.agent.updateConversation()` updates and sanitizes the
// specified fields of an existing conversation while preserving omitted fields
// and sibling conversations.
IN_PROC_BROWSER_TEST_F(AgentApiTest, UpdateConversation) {
  using Status = Agent::Conversation::Status;

  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {
      id: 'first',
      title: 'Original',
      subtitle: 'Details',
      status: 'needs_human_input',
      lastActivityTime: 1000
    },
    {
      id: 'second',
      title: 'Other',
      status: 'finished',
      lastActivityTime: 2000
    }
  ])"));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  // Update title with whitespace collapsing.
  EXPECT_EQ("ok",
            CallAgentFunction(extension->id(), "updateConversation",
                              R"('first', {title: "  Updated\t\ntitle  "})"));
  const Agent* agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(
      agent->conversations,
      ElementsAre(EqualsConversation("first", u"Updated title", u"Details",
                                     Status::kNeedsHumanInput, 1000),
                  EqualsConversation("second", u"Other", u"", Status::kFinished,
                                     2000)));

  // Update subtitle, then clear it to empty.
  EXPECT_EQ("ok",
            CallAgentFunction(extension->id(), "updateConversation",
                              R"('first', {subtitle: "  New\n  subtitle  "})"));
  EXPECT_THAT(
      agent->conversations,
      ElementsAre(EqualsConversation("first", u"Updated title", u"New subtitle",
                                     Status::kNeedsHumanInput, 1000),
                  EqualsConversation("second", u"Other", u"", Status::kFinished,
                                     2000)));

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "updateConversation",
                                    "'first', {subtitle: ''}"));
  EXPECT_THAT(agent->conversations,
              ElementsAre(EqualsConversation("first", u"Updated title", u"",
                                             Status::kNeedsHumanInput, 1000),
                          EqualsConversation("second", u"Other", u"",
                                             Status::kFinished, 2000)));

  // Update status and lastActivityTime.
  EXPECT_EQ("ok", CallAgentFunction(
                      extension->id(), "updateConversation",
                      "'first', {status: 'ongoing', lastActivityTime: 3000}"));
  EXPECT_THAT(agent->conversations,
              ElementsAre(EqualsConversation("first", u"Updated title", u"",
                                             Status::kOngoing, 3000),
                          EqualsConversation("second", u"Other", u"",
                                             Status::kFinished, 2000)));

  // Empty update is a no-op.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "updateConversation",
                                    "'first', {}"));
  EXPECT_THAT(agent->conversations,
              ElementsAre(EqualsConversation("first", u"Updated title", u"",
                                             Status::kOngoing, 3000),
                          EqualsConversation("second", u"Other", u"",
                                             Status::kFinished, 2000)));
}

// Tests that invalid input or an unknown conversation ID rejects with an error
// and leaves the stored conversations unchanged.
IN_PROC_BROWSER_TEST_F(AgentApiTest, UpdateConversationRejectsInvalidInput) {
  using Status = Agent::Conversation::Status;

  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {
      id: 'existing',
      title: 'Existing',
      subtitle: 'Sub',
      status: 'ongoing',
      lastActivityTime: 1000
    }
  ])"));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  ASSERT_NE(nullptr, service->GetAgent(extension->id()));

  const struct {
    const char* name;
    const char* args_js;
    const char* expected_error;
  } kCases[] = {
      {"empty ID", "'', {title: 'Updated'}", "ID must not be empty."},
      {"over-limit ID", "'a'.repeat(257), {title: 'Updated'}",
       "ID is limited to 256 characters."},
      {"empty title", "'existing', {title: ''}", "Title must not be empty."},
      {"whitespace-only title", "'existing', {title: '   \\t\\n  '}",
       "Title must not be empty."},
      {"over-limit title", "'existing', {title: 'a'.repeat(257)}",
       "Title is limited to 256 characters."},
      {"control char in title", R"('existing', {title: "Bad\u0007title"})",
       "Title must not contain control characters."},
      {"over-limit subtitle", "'existing', {subtitle: 'a'.repeat(257)}",
       "Subtitle is limited to 256 characters."},
      {"control char in subtitle",
       R"('existing', {subtitle: "Bad\u0007subtitle"})",
       "Subtitle must not contain control characters."},
      {"negative lastActivityTime", "'existing', {lastActivityTime: -1}",
       "lastActivityTime must be between 0 and 8640000000000000 "
       "milliseconds."},
      {"lastActivityTime above max",
       "'existing', {lastActivityTime: 8.64e15 + 1}",
       "lastActivityTime must be between 0 and 8640000000000000 "
       "milliseconds."},
      {"mixed valid and invalid fields",
       "'existing', {title: 'Changed', lastActivityTime: -1}",
       "lastActivityTime must be between 0 and 8640000000000000 "
       "milliseconds."},
      {"unknown conversation ID", "'missing', {title: 'Updated'}",
       "Conversation not found: missing."},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    EXPECT_EQ(test_case.expected_error,
              CallAgentFunction(extension->id(), "updateConversation",
                                test_case.args_js));
    const Agent* agent = service->GetAgent(extension->id());
    ASSERT_NE(nullptr, agent);
    EXPECT_THAT(agent->conversations,
                ElementsAre(EqualsConversation("existing", u"Existing", u"Sub",
                                               Status::kOngoing, 1000)));
  }

  // Non-finite numbers are rejected by the extension bindings layer.
  for (const char* non_finite : {"NaN", "Infinity"}) {
    SCOPED_TRACE(non_finite);
    base::Value result = CallAgentFunction(
        extension->id(), "updateConversation",
        base::StringPrintf("'existing', {lastActivityTime: %s}", non_finite));
    ASSERT_TRUE(result.is_string());
    EXPECT_THAT(result.GetString(),
                testing::HasSubstr("Value must not be NaN or Infinity."));
    const Agent* agent = service->GetAgent(extension->id());
    ASSERT_NE(nullptr, agent);
    EXPECT_THAT(agent->conversations,
                ElementsAre(EqualsConversation("existing", u"Existing", u"Sub",
                                               Status::kOngoing, 1000)));
  }
}

// Tests that `chrome.agent.setShortcuts()` stores the passed shortcuts and that
// a subsequent call replaces the previous list.
IN_PROC_BROWSER_TEST_F(AgentApiTest, SetShortcuts) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setShortcuts", R"([
    {id: 'new', title: 'New chat'},
    {id: 'summarize', title: 'Summarize page'}
  ])"));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  const Agent* agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(agent->shortcuts,
              ElementsAre(EqualsShortcut("new", u"New chat"),
                          EqualsShortcut("summarize", u"Summarize page")));

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setShortcuts", R"([
    {id: 'explain', title: 'Explain selection'}
  ])"));

  agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_THAT(agent->shortcuts,
              ElementsAre(EqualsShortcut("explain", u"Explain selection")));
}

// Tests that invalid input rejects with an error and leaves the stored
// shortcuts unchanged.
IN_PROC_BROWSER_TEST_F(AgentApiTest, SetShortcutsRejectsInvalidInput) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setShortcuts", R"([
    {id: 'existing', title: 'Existing'}
  ])"));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  ASSERT_NE(nullptr, service->GetAgent(extension->id()));

  const struct {
    const char* name;
    const char* args_js;
    const char* expected_error;
  } kCases[] = {
      {"too many shortcuts",
       "Array.from({length: 11}, (_, i) => ({id: `${i}`, title: `Item ${i}`}))",
       "Too many shortcuts: maximum is 10."},
      {"empty ID", "[{id: '', title: 'Ok'}]", "ID must not be empty."},
      {"over-limit ID", "[{id: 'a'.repeat(257), title: 'Ok'}]",
       "ID is limited to 256 characters."},
      {"duplicate ID",
       "[{id: 'same', title: 'One'}, {id: 'same', title: 'Two'}]",
       "Duplicate ID: same."},
      {"over-limit title", "[{id: 'a', title: 'a'.repeat(257)}]",
       "Title is limited to 256 characters."},
      {"empty title", "[{id: 'a', title: ''}]", "Title must not be empty."},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    EXPECT_EQ(
        test_case.expected_error,
        CallAgentFunction(extension->id(), "setShortcuts", test_case.args_js));
    const Agent* agent = service->GetAgent(extension->id());
    ASSERT_NE(nullptr, agent);
    EXPECT_THAT(agent->shortcuts,
                ElementsAre(Field(&Agent::Shortcut::title, u"Existing")));
  }
}

// Tests that flyout actions are dispatched to the agent's extension as
// `chrome.agent.onFlyoutAction` events that carry a user gesture, and that
// other agents never receive them.
IN_PROC_BROWSER_TEST_F(AgentApiTest, OnFlyoutAction) {
  using FlyoutAction = AgentService::FlyoutAction;

  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);
  ASSERT_EQ("ok", ExecuteScriptInBackgroundPage(extension->id(), R"(
    chrome.agent.onFlyoutAction.addListener(action => {
      chrome.test.assertTrue(chrome.test.isProcessingUserGesture());
      chrome.test.sendMessage(JSON.stringify(action));
    });
    chrome.test.sendScriptResult('ok');
  )"));
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Conversation', status: 'ongoing', lastActivityTime: 0}
  ])"));
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setShortcuts", R"([
    {id: 's1', title: 'Shortcut'}
  ])"));

  // A second agent that records every action it hears about.
  TestExtensionDir other_dir;
  other_dir.WriteManifest(R"({
    "name": "Other agent",
    "manifest_version": 3,
    "version": "0.1",
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  other_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
  const Extension* other = LoadExtension(other_dir.UnpackedPath());
  ASSERT_TRUE(other);
  ASSERT_NE(extension->id(), other->id());
  ASSERT_EQ("ok", ExecuteScriptInBackgroundPage(other->id(), R"(
    self.heardActions = [];
    chrome.agent.onFlyoutAction.addListener(action => {
      self.heardActions.push(action);
      chrome.test.sendMessage('other: ' + JSON.stringify(action));
    });
    chrome.test.sendScriptResult('ok');
  )"));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  const struct {
    FlyoutAction action;
    const char* expected_json;
  } kCases[] = {
      {{.type = FlyoutAction::Type::kNewConversation},
       R"({"type":"new_conversation"})"},
      {{.type = FlyoutAction::Type::kChatAboutTab, .tab_id = 7},
       R"({"tabId":7,"type":"chat_about_tab"})"},
      {{.type = FlyoutAction::Type::kOpenConversation, .id = "c1"},
       R"({"id":"c1","type":"open_conversation"})"},
      {{.type = FlyoutAction::Type::kOpenShortcut, .id = "s1"},
       R"({"id":"s1","type":"open_shortcut"})"},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.expected_json);
    ExtensionTestMessageListener listener(test_case.expected_json);
    ASSERT_TRUE(service->NotifyFlyoutAction(extension->id(), test_case.action));
    EXPECT_TRUE(listener.WaitUntilSatisfied());
  }

  // The other agent's listener works, but it only ever heard its own action.
  ExtensionTestMessageListener other_listener(
      R"(other: {"type":"new_conversation"})");
  ASSERT_TRUE(service->NotifyFlyoutAction(
      other->id(), {.type = FlyoutAction::Type::kNewConversation}));
  EXPECT_TRUE(other_listener.WaitUntilSatisfied());
  EXPECT_EQ(
      R"([{"type":"new_conversation"}])",
      ExecuteScriptInBackgroundPage(other->id(),
                                    "chrome.test.sendScriptResult("
                                    "JSON.stringify(self.heardActions));"));
}

// Runs `chrome.agent` function tests with `features::kAgents` disabled while
// `extensions_features::kApiAgent` remains enabled.
class AgentApiWithoutAgentsFeatureTest : public AgentApiTest {
 public:
  AgentApiWithoutAgentsFeatureTest() {
    disabled_feature_.InitAndDisableFeature(features::kAgents);
  }

 private:
  base::test::ScopedFeatureList disabled_feature_;
};

// Tests that `chrome.agent` functions reject when `features::kAgents` is
// disabled.
IN_PROC_BROWSER_TEST_F(AgentApiWithoutAgentsFeatureTest,
                       FunctionsFailWhenAgentsDisabled) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "setConversations", "[]"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "updateConversation",
                              "'c1', {title: 'Title'}"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "setShortcuts", "[]"));
}

}  // namespace extensions
