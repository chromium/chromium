// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_permissions_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/tabs.h"
#include "components/tabs/public/tab_interface.h"
#include "components/version_info/channel.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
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
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/agents/agent_headless_tab_manager.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace extensions {

namespace {

using ::agents::Agent;
using ::agents::AgentPermissionsManager;
using ::agents::AgentService;
using ::agents::AgentServiceFactory;
using ::agents::TabActivityState;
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

struct ExpectedTaskPermissions {
  std::vector<int> read_tabs;
  std::vector<int> write_tabs;
  std::vector<std::string> origins;
};

void ExpectTaskPermissionsDict(const base::DictValue* dict,
                               const ExpectedTaskPermissions& expected) {
  ASSERT_NE(nullptr, dict);
  EXPECT_THAT(
      dict->FindList("allowedReadTabs"),
      testing::Pointee(testing::UnorderedElementsAreArray(expected.read_tabs)));
  EXPECT_THAT(dict->FindList("allowedWriteTabs"),
              testing::Pointee(
                  testing::UnorderedElementsAreArray(expected.write_tabs)));
  EXPECT_THAT(
      dict->FindList("allowedOrigins"),
      testing::Pointee(testing::UnorderedElementsAreArray(expected.origins)));
}

void ExpectQueryTaskPermissionsResult(
    const base::Value& result_value,
    const ExpectedTaskPermissions& expected_granted,
    const ExpectedTaskPermissions& expected_not_granted) {
  ASSERT_TRUE(result_value.is_dict()) << result_value;
  {
    SCOPED_TRACE("granted");
    ExpectTaskPermissionsDict(result_value.GetDict().FindDict("granted"),
                              expected_granted);
  }
  {
    SCOPED_TRACE("notGranted");
    ExpectTaskPermissionsDict(result_value.GetDict().FindDict("notGranted"),
                              expected_not_granted);
  }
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
  struct TabInfo {
    int id = api::tabs::TAB_ID_NONE;
    tabs::TabHandle handle;
  };

  TabInfo GetTabInfo(content::WebContents* web_contents) {
    EXPECT_NE(nullptr, web_contents);
    tabs::TabInterface* tab =
        web_contents ? tabs::TabInterface::MaybeGetFromContents(web_contents)
                     : nullptr;
    EXPECT_NE(nullptr, tab);
    return tab ? TabInfo{.id = ExtensionTabUtil::GetTabId(web_contents),
                         .handle = tab->GetHandle()}
               : TabInfo{};
  }

  TabInfo OpenTab() {
    content::RenderFrameHost* rfh = NavigateToURLInNewTab(GURL("about:blank"));
    EXPECT_NE(nullptr, rfh);
    return GetTabInfo(rfh ? content::WebContents::FromRenderFrameHost(rfh)
                          : nullptr);
  }

  // Loads an MV3 extension with the `agent` key and a service worker.
  const Extension* LoadAgentExtension(const LoadOptions& options = {}) {
    test_dir_.WriteManifest(R"({
      "name": "Agent test",
      "manifest_version": 3,
      "version": "0.1",
      "background": {"service_worker": "background.js"},
      "agent": {}
    })");
    test_dir_.WriteFile(FILE_PATH_LITERAL("background.js"), "");
    return LoadExtension(test_dir_.UnpackedPath(), options);
  }

  // Calls `chrome.agent.<function>(<args_js>)` and returns `"ok"` on resolution
  // or the error message on rejection or synchronous throw.
  base::Value CallAgentFunction(const ExtensionId& extension_id,
                                const std::string& function,
                                const std::string& args_js) {
    return CallAgentFunctionImpl(extension_id, function, args_js, "'ok'");
  }

  // Calls `chrome.agent.<function>(<args_js>)` and returns its resolved value
  // or the error message on rejection or synchronous throw.
  base::Value CallAgentFunctionForResult(const ExtensionId& extension_id,
                                         const std::string& function,
                                         const std::string& args_js) {
    return CallAgentFunctionImpl(extension_id, function, args_js, "result");
  }

 private:
  base::Value CallAgentFunctionImpl(const ExtensionId& extension_id,
                                    const std::string& function,
                                    const std::string& args_js,
                                    const char* result_expr) {
    return ExecuteScriptInBackgroundPage(
        extension_id, base::StringPrintf(
                          R"(
              (async () => {
                try {
                  const result = await chrome.agent.%s(%s);
                  chrome.test.sendScriptResult(%s);
                } catch (error) {
                  chrome.test.sendScriptResult(error.message);
                }
              })();
            )",
                          function.c_str(), args_js.c_str(), result_expr));
  }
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

// Tests that `chrome.agent.startTask()`, `setTaskPermissions()`, and
// `stopTask()` manage task lifecycle and permissions on a conversation.
IN_PROC_BROWSER_TEST_F(AgentApiTest, StartSetAndStopTask) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'First', status: 'ongoing', lastActivityTime: 1000},
    {id: 'c2', title: 'Second', status: 'ongoing', lastActivityTime: 2000}
  ])"));

  content::WebContents* tab1_contents = GetActiveWebContents();
  ASSERT_NE(nullptr, tab1_contents);
  const int tab1_id = ExtensionTabUtil::GetTabId(tab1_contents);
  tabs::TabInterface* tab1 =
      tabs::TabInterface::MaybeGetFromContents(tab1_contents);
  ASSERT_NE(nullptr, tab1);
  const tabs::TabHandle tab1_handle = tab1->GetHandle();

  content::RenderFrameHost* tab2_rfh =
      NavigateToURLInNewTab(GURL("about:blank"));
  ASSERT_NE(nullptr, tab2_rfh);
  content::WebContents* tab2_contents =
      content::WebContents::FromRenderFrameHost(tab2_rfh);
  ASSERT_NE(nullptr, tab2_contents);
  const int tab2_id = ExtensionTabUtil::GetTabId(tab2_contents);
  tabs::TabInterface* tab2 =
      tabs::TabInterface::MaybeGetFromContents(tab2_contents);
  ASSERT_NE(nullptr, tab2);
  const tabs::TabHandle tab2_handle = tab2->GetHandle();
  ASSERT_NE(tab1_handle, tab2_handle);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(true);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask",
                                    base::StringPrintf(
                                        R"('c1', {
                            title: '  Book\n  flight  ',
                            description: 'Compare \u202eprices',
                            permissions: {
                              allowedReadTabs: [%d, %d],
                              allowedWriteTabs: [%d],
                              allowedOrigins: [
                                'https://example.com',
                                'https://example.com/',
                                'http://localhost:8080'
                              ]
                            }
                          })",
                                        tab1_id, tab1_id, tab2_id)));

  const Agent* agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  ASSERT_EQ(2u, agent->conversations.size());
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_EQ(u"Book flight", agent->conversations[0].active_task->title);
  EXPECT_EQ(u"Compare \u202eprices\u202c",
            agent->conversations[0].active_task->description);
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_read_tabs,
      ElementsAre(tab1_handle));
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_write_tabs,
      ElementsAre(tab2_handle));
  EXPECT_THAT(agent->conversations[0].active_task->permissions.allowed_origins,
              testing::UnorderedElementsAre(
                  url::Origin::Create(GURL("https://example.com")),
                  url::Origin::Create(GURL("http://localhost:8080"))));
  EXPECT_EQ(std::nullopt, agent->conversations[1].active_task);

  // Replacing permissions updates them (omitted lists default to empty) while
  // preserving title and description.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setTaskPermissions",
                                    base::StringPrintf(R"('c1', {
                          allowedReadTabs: [%d],
                          allowedOrigins: ['https://chromium.org']
                        })",
                                                       tab2_id)));
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_EQ(u"Book flight", agent->conversations[0].active_task->title);
  EXPECT_EQ(u"Compare \u202eprices\u202c",
            agent->conversations[0].active_task->description);
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_read_tabs,
      ElementsAre(tab2_handle));
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_write_tabs,
      IsEmpty());
  EXPECT_THAT(agent->conversations[0].active_task->permissions.allowed_origins,
              ElementsAre(url::Origin::Create(GURL("https://chromium.org"))));

  // Empty permissions object clears all permissions.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setTaskPermissions",
                                    "'c1', {}"));
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_EQ(Agent::Conversation::Permissions{},
            agent->conversations[0].active_task->permissions);

  // Stopping the task clears `active_task`, and a new task can be started
  // without optional fields.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "stopTask", "'c1'"));
  EXPECT_EQ(std::nullopt, agent->conversations[0].active_task);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask",
                                    "'c1', {title: 'Quick check'}"));
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_EQ(u"Quick check", agent->conversations[0].active_task->title);
  EXPECT_EQ(u"", agent->conversations[0].active_task->description);
  EXPECT_EQ(Agent::Conversation::Permissions{},
            agent->conversations[0].active_task->permissions);
}

// Tests that `chrome.agent.startTask()` rejects invalid input, unknown
// conversations, and starting a second task while one is active.
IN_PROC_BROWSER_TEST_F(AgentApiTest, StartTaskRejectsInvalidInput) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'existing', title: 'Existing', status: 'ongoing', lastActivityTime: 0}
  ])"));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(true);
  ASSERT_NE(nullptr, service->GetAgent(extension->id()));

  const struct {
    const char* name;
    const char* args_js;
    const char* expected_error;
  } kCases[] = {
      {"empty conversation ID", "'', {title: 'Ok'}", "ID must not be empty."},
      {"over-limit conversation ID", "'a'.repeat(257), {title: 'Ok'}",
       "ID is limited to 256 characters."},
      {"empty title", "'existing', {title: ''}", "Title must not be empty."},
      {"whitespace-only title", R"('existing', {title: '  \t\n  '})",
       "Title must not be empty."},
      {"over-limit title", "'existing', {title: 'a'.repeat(257)}",
       "Title is limited to 256 characters."},
      {"control character in title", R"('existing', {title: "Bad\u0007title"})",
       "Title must not contain control characters."},
      {"over-limit description",
       "'existing', {title: 'Ok', description: 'a'.repeat(257)}",
       "Description is limited to 256 characters."},
      {"control character in description",
       R"('existing', {title: 'Ok', description: "Bad\u0007desc"})",
       "Description must not contain control characters."},
      {"too many read tabs",
       "'existing', {title: 'Ok', permissions: {allowedReadTabs: "
       "Array.from({length: 101}, (_, i) => i + 1)}}",
       "Too many read tabs: maximum is 100."},
      {"too many write tabs",
       "'existing', {title: 'Ok', permissions: {allowedWriteTabs: "
       "Array.from({length: 101}, (_, i) => i + 1)}}",
       "Too many write tabs: maximum is 100."},
      {"too many origins",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "Array.from({length: 101}, (_, i) => `https://example${i}.com`)}}",
       "Too many origins: maximum is 100."},
      {"unknown read tab ID",
       "'existing', {title: 'Ok', permissions: {allowedReadTabs: [999999]}}",
       "No tab with id: 999999."},
      {"unknown write tab ID",
       "'existing', {title: 'Ok', permissions: {allowedWriteTabs: [999999]}}",
       "No tab with id: 999999."},
      {"empty origin",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: ['']}}",
       "Invalid origin: ."},
      {"malformed origin",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "['not-a-url']}}",
       "Invalid origin: not-a-url."},
      {"chrome scheme origin",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "['chrome://settings']}}",
       "Invalid origin: chrome://settings."},
      {"file scheme origin",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "['file:///tmp/a']}}",
       "Invalid origin: file:///tmp/a."},
      {"origin with username",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "['https://user@example.com']}}",
       "Invalid origin: https://user@example.com."},
      {"origin with password",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "['https://user:pass@example.com']}}",
       "Invalid origin: https://user:pass@example.com."},
      {"origin with path",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "['https://example.com/path']}}",
       "Invalid origin: https://example.com/path."},
      {"origin with query",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "['https://example.com/?a=1']}}",
       "Invalid origin: https://example.com/?a=1."},
      {"origin with empty query",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "['https://example.com/?']}}",
       "Invalid origin: https://example.com/?."},
      {"origin with ref",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "['https://example.com/#section']}}",
       "Invalid origin: https://example.com/#section."},
      {"origin with empty ref",
       "'existing', {title: 'Ok', permissions: {allowedOrigins: "
       "['https://example.com/#']}}",
       "Invalid origin: https://example.com/#."},
      {"unknown conversation ID", "'missing', {title: 'Ok'}",
       "Conversation not found: missing."},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    EXPECT_EQ(
        test_case.expected_error,
        CallAgentFunction(extension->id(), "startTask", test_case.args_js));
    const Agent* agent = service->GetAgent(extension->id());
    ASSERT_NE(nullptr, agent);
    ASSERT_EQ(1u, agent->conversations.size());
    EXPECT_EQ(std::nullopt, agent->conversations[0].active_task);
  }

  // Starting a second task on a conversation with an active task fails without
  // replacing the active task.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask",
                                    "'existing', {title: 'First task'}"));
  EXPECT_EQ("Conversation already has an active task: existing.",
            CallAgentFunction(extension->id(), "startTask",
                              "'existing', {title: 'Second task'}"));
  const Agent* agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_EQ(u"First task", agent->conversations[0].active_task->title);
}

// Tests that `chrome.agent.setTaskPermissions()` and `stopTask()` reject
// invalid input, unknown conversations, and conversations without an active
// task.
IN_PROC_BROWSER_TEST_F(AgentApiTest,
                       SetTaskPermissionsAndStopTaskRejectInvalidInput) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'existing', title: 'Existing', status: 'ongoing', lastActivityTime: 0}
  ])"));

  EXPECT_EQ("ID must not be empty.",
            CallAgentFunction(extension->id(), "setTaskPermissions", "'', {}"));
  EXPECT_EQ("ID is limited to 256 characters.",
            CallAgentFunction(extension->id(), "setTaskPermissions",
                              "'a'.repeat(257), {}"));
  EXPECT_EQ("Conversation not found: missing.",
            CallAgentFunction(extension->id(), "setTaskPermissions",
                              "'missing', {}"));
  EXPECT_EQ("Conversation has no active task: existing.",
            CallAgentFunction(extension->id(), "setTaskPermissions",
                              "'existing', {}"));

  EXPECT_EQ("ID must not be empty.",
            CallAgentFunction(extension->id(), "stopTask", "''"));
  EXPECT_EQ("ID is limited to 256 characters.",
            CallAgentFunction(extension->id(), "stopTask", "'a'.repeat(257)"));
  EXPECT_EQ("Conversation not found: missing.",
            CallAgentFunction(extension->id(), "stopTask", "'missing'"));
  EXPECT_EQ("Conversation has no active task: existing.",
            CallAgentFunction(extension->id(), "stopTask", "'existing'"));

  EXPECT_EQ("ID must not be empty.",
            CallAgentFunction(extension->id(), "getTaskAllowedOrigins", "''"));
  EXPECT_EQ(
      "Conversation not found: missing.",
      CallAgentFunction(extension->id(), "getTaskAllowedOrigins", "'missing'"));
  EXPECT_EQ("Conversation has no active or completed task: existing.",
            CallAgentFunction(extension->id(), "getTaskAllowedOrigins",
                              "'existing'"));

  EXPECT_EQ("ID must not be empty.",
            CallAgentFunction(extension->id(), "respondToNavigationReview",
                              "'', 'allow'"));
  EXPECT_EQ("Navigation review request not found: missing-req.",
            CallAgentFunction(extension->id(), "respondToNavigationReview",
                              "'missing-req', 'deny'"));

  // Start a task and confirm invalid permission updates leave it unchanged.
  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(true);
  EXPECT_EQ("ok",
            CallAgentFunction(extension->id(), "startTask",
                              "'existing', {title: 'Active', permissions: "
                              "{allowedOrigins: ['https://example.com']}}"));

  const struct {
    const char* name;
    const char* args_js;
    const char* expected_error;
  } kUpdateCases[] = {
      {"too many read tabs",
       "'existing', {allowedReadTabs: Array.from({length: 101}, (_, i) => i + "
       "1)}",
       "Too many read tabs: maximum is 100."},
      {"too many write tabs",
       "'existing', {allowedWriteTabs: Array.from({length: 101}, (_, i) => i + "
       "1)}",
       "Too many write tabs: maximum is 100."},
      {"too many origins",
       "'existing', {allowedOrigins: Array.from({length: 101}, (_, i) => "
       "`https://example${i}.com`)}",
       "Too many origins: maximum is 100."},
      {"unknown tab ID", "'existing', {allowedReadTabs: [999999]}",
       "No tab with id: 999999."},
      {"invalid origin",
       "'existing', {allowedOrigins: ['https://example.com/path']}",
       "Invalid origin: https://example.com/path."},
  };

  for (const auto& test_case : kUpdateCases) {
    SCOPED_TRACE(test_case.name);
    EXPECT_EQ(test_case.expected_error,
              CallAgentFunction(extension->id(), "setTaskPermissions",
                                test_case.args_js));
    const Agent* agent = service->GetAgent(extension->id());
    ASSERT_NE(nullptr, agent);
    ASSERT_TRUE(agent->conversations[0].active_task.has_value());
    EXPECT_THAT(
        agent->conversations[0].active_task->permissions.allowed_origins,
        ElementsAre(url::Origin::Create(GURL("https://example.com"))));
  }
}

// Tests that `chrome.agent.queryTaskPermissions()` partitions queried
// permissions into `granted` and `notGranted`, accounting for active task
// permissions, implicit tab authorization, auto-approve mode,
// cross-conversation isolation, and non-mutation.
IN_PROC_BROWSER_TEST_F(AgentApiTest, QueryTaskPermissions) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'First', status: 'ongoing', lastActivityTime: 1000},
    {id: 'c2', title: 'Second', status: 'ongoing', lastActivityTime: 2000}
  ])"));

  TabInfo tab1 = GetTabInfo(GetActiveWebContents());
  TabInfo tab2 = OpenTab();
  TabInfo tab3 = OpenTab();

  // Create a tab via the extension so it is implicitly authorized.
  base::Value agent_tab_id_value =
      ExecuteScriptInBackgroundPage(extension->id(), R"(
        (async () => {
          const tab = await chrome.tabs.create({url: 'about:blank'});
          chrome.test.sendScriptResult(tab.id);
        })();
      )");
  ASSERT_TRUE(agent_tab_id_value.is_int());
  const int agent_tab_id = agent_tab_id_value.GetInt();

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(false);

  // Empty permissions object returns empty lists for both `granted` and
  // `notGranted` without creating a task.
  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(extension->id(), "queryTaskPermissions",
                                 "'c1', {}"),
      /*expected_granted=*/{}, /*expected_not_granted=*/{});

  // Before starting a task (with auto-approve disabled), non-implicit tabs and
  // origins are not granted, while the agent-created tab is implicitly granted.
  // Duplicates in the input are removed.
  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(
          extension->id(), "queryTaskPermissions",
          base::StringPrintf(R"('c1', {
            allowedReadTabs: [%d, %d, %d],
            allowedWriteTabs: [%d, %d],
            allowedOrigins: ['https://example.com', 'https://example.com/']
          })",
                             tab1.id, tab1.id, agent_tab_id, tab2.id,
                             agent_tab_id)),
      /*expected_granted=*/
      {.read_tabs = {agent_tab_id}, .write_tabs = {agent_tab_id}},
      /*expected_not_granted=*/
      {.read_tabs = {tab1.id},
       .write_tabs = {tab2.id},
       .origins = {"https://example.com"}});

  // Auto-approve with no active task returns all queried permissions as granted
  // and does not start a task.
  service->SetAutoApprovePermissions(true);
  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(extension->id(), "queryTaskPermissions",
                                 base::StringPrintf(R"('c1', {
            allowedReadTabs: [%d],
            allowedWriteTabs: [%d],
            allowedOrigins: ['https://example.com']
          })",
                                                    tab1.id, tab2.id)),
      /*expected_granted=*/
      {.read_tabs = {tab1.id},
       .write_tabs = {tab2.id},
       .origins = {"https://example.com"}},
      /*expected_not_granted=*/{});
  {
    const Agent* agent = service->GetAgent(extension->id());
    ASSERT_NE(nullptr, agent);
    ASSERT_EQ(2u, agent->conversations.size());
    EXPECT_EQ(std::nullopt, agent->conversations[0].active_task);
  }

  // Start a task with auto-approve temporarily enabled to grant `tab1` (read),
  // `tab2` (write), and `https://example.com`, then turn auto-approve off.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask",
                                    base::StringPrintf(R"('c1', {
                          title: 'Active task',
                          permissions: {
                            allowedReadTabs: [%d],
                            allowedWriteTabs: [%d],
                            allowedOrigins: ['https://example.com']
                          }
                        })",
                                                       tab1.id, tab2.id)));
  service->SetAutoApprovePermissions(false);

  // Active task permissions are reflected in `granted` (write implies read),
  // while ungranted tabs/origins appear in `notGranted`.
  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(extension->id(), "queryTaskPermissions",
                                 base::StringPrintf(R"('c1', {
            allowedReadTabs: [%d, %d, %d],
            allowedWriteTabs: [%d, %d, %d],
            allowedOrigins: ['https://example.com/', 'https://other.example']
          })",
                                                    tab1.id, tab2.id, tab3.id,
                                                    tab1.id, tab2.id, tab3.id)),
      /*expected_granted=*/
      {.read_tabs = {tab1.id, tab2.id},
       .write_tabs = {tab2.id},
       .origins = {"https://example.com"}},
      /*expected_not_granted=*/
      {.read_tabs = {tab3.id},
       .write_tabs = {tab1.id, tab3.id},
       .origins = {"https://other.example"}});

  // Permissions granted to `c1` are not visible when querying `c2`.
  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(extension->id(), "queryTaskPermissions",
                                 base::StringPrintf(R"('c2', {
            allowedReadTabs: [%d],
            allowedWriteTabs: [%d],
            allowedOrigins: ['https://example.com']
          })",
                                                    tab1.id, tab2.id)),
      /*expected_granted=*/{},
      /*expected_not_granted=*/
      {.read_tabs = {tab1.id},
       .write_tabs = {tab2.id},
       .origins = {"https://example.com"}});

  // With auto-approve enabled, all queried permissions are returned as granted
  // without mutating the active task's stored permissions.
  service->SetAutoApprovePermissions(true);
  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(
          extension->id(), "queryTaskPermissions",
          base::StringPrintf(R"('c1', {
            allowedReadTabs: [%d, %d],
            allowedWriteTabs: [%d, %d],
            allowedOrigins: ['https://example.com', 'https://other.example']
          })",
                             tab1.id, tab3.id, tab1.id, tab3.id)),
      /*expected_granted=*/
      {.read_tabs = {tab1.id, tab3.id},
       .write_tabs = {tab1.id, tab3.id},
       .origins = {"https://example.com", "https://other.example"}},
      /*expected_not_granted=*/{});
  {
    const Agent* agent = service->GetAgent(extension->id());
    ASSERT_NE(nullptr, agent);
    ASSERT_EQ(2u, agent->conversations.size());
    ASSERT_TRUE(agent->conversations[0].active_task.has_value());
    EXPECT_THAT(
        agent->conversations[0].active_task->permissions.allowed_read_tabs,
        ElementsAre(tab1.handle));
    EXPECT_THAT(
        agent->conversations[0].active_task->permissions.allowed_write_tabs,
        ElementsAre(tab2.handle));
    EXPECT_THAT(
        agent->conversations[0].active_task->permissions.allowed_origins,
        ElementsAre(url::Origin::Create(GURL("https://example.com"))));
  }

  // Stopping the task clears its grants for subsequent queries.
  service->SetAutoApprovePermissions(false);
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "stopTask", "'c1'"));
  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(extension->id(), "queryTaskPermissions",
                                 base::StringPrintf(R"('c1', {
            allowedReadTabs: [%d],
            allowedWriteTabs: [%d],
            allowedOrigins: ['https://example.com']
          })",
                                                    tab1.id, tab2.id)),
      /*expected_granted=*/{},
      /*expected_not_granted=*/
      {.read_tabs = {tab1.id},
       .write_tabs = {tab2.id},
       .origins = {"https://example.com"}});
}

// Tests that user-granted permissions persisted in memory survive `stopTask()`
// across tasks and conversations for the same agent, and per-tab grants are
// cleared when the tab closes.
IN_PROC_BROWSER_TEST_F(AgentApiTest,
                       PersistedPermissionsSurviveStopTaskUntilTabCloses) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'First', status: 'ongoing', lastActivityTime: 1000},
    {id: 'c2', title: 'Second', status: 'ongoing', lastActivityTime: 2000}
  ])"));

  TabInfo tab1 = GetTabInfo(GetActiveWebContents());
  TabInfo tab2 = OpenTab();

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(false);

  // Record user-granted permissions on tab1 (read), tab2 (write), and an
  // origin.
  Agent::Conversation::Permissions granted;
  granted.allowed_read_tabs.insert(tab1.handle);
  granted.allowed_write_tabs.insert(tab2.handle);
  granted.allowed_origins.insert(
      url::Origin::Create(GURL("https://example.com")));
  service->RecordGrantedPermissions(extension->id(), granted);

  // Starting a task with those permissions succeeds without prompting even when
  // auto-approve is disabled.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask",
                                    base::StringPrintf(R"('c1', {
                                title: 'Turn 1',
                                permissions: {
                                  allowedReadTabs: [%d],
                                  allowedWriteTabs: [%d],
                                  allowedOrigins: ['https://example.com']
                                }
                              })",
                                                       tab1.id, tab2.id)));
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "stopTask", "'c1'"));

  // After stopTask(), queryTaskPermissions() on both c1 and c2 still reports
  // the persisted permissions as granted, while a new origin is notGranted.
  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(extension->id(), "queryTaskPermissions",
                                 base::StringPrintf(R"('c1', {
            allowedReadTabs: [%d],
            allowedWriteTabs: [%d],
            allowedOrigins: ['https://example.com', 'https://example.org']
          })",
                                                    tab1.id, tab2.id)),
      /*expected_granted=*/
      {.read_tabs = {tab1.id},
       .write_tabs = {tab2.id},
       .origins = {"https://example.com"}},
      /*expected_not_granted=*/
      {.origins = {"https://example.org"}});

  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(extension->id(), "queryTaskPermissions",
                                 base::StringPrintf(R"('c2', {
            allowedReadTabs: [%d],
            allowedWriteTabs: [%d],
            allowedOrigins: ['https://example.com']
          })",
                                                    tab1.id, tab2.id)),
      /*expected_granted=*/
      {.read_tabs = {tab1.id},
       .write_tabs = {tab2.id},
       .origins = {"https://example.com"}},
      /*expected_not_granted=*/{});

  // Closing tab2 prunes its persisted grant while keeping tab1 and the origin.
  ASSERT_NE(nullptr, tab2.handle.Get());
  tab2.handle.Get()->Close();
  EXPECT_TRUE(service->HasPersistedTabPermission(extension->id(), tab1.handle,
                                                 /*require_write=*/false));
  EXPECT_FALSE(service->HasPersistedTabPermission(extension->id(), tab2.handle,
                                                  /*require_write=*/true));
  EXPECT_TRUE(service->HasPersistedOriginPermission(
      extension->id(), url::Origin::Create(GURL("https://example.com"))));
}

// Tests that `chrome.agent.queryTaskPermissions()` rejects invalid input and
// unknown conversations.
IN_PROC_BROWSER_TEST_F(AgentApiTest, QueryTaskPermissionsRejectsInvalidInput) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'First', status: 'ongoing', lastActivityTime: 1000}
  ])"));

  EXPECT_EQ(
      "ID must not be empty.",
      CallAgentFunction(extension->id(), "queryTaskPermissions", "'', {}"));
  EXPECT_EQ("ID is limited to 256 characters.",
            CallAgentFunction(extension->id(), "queryTaskPermissions",
                              "'a'.repeat(257), {}"));
  EXPECT_EQ("Conversation not found: missing.",
            CallAgentFunction(extension->id(), "queryTaskPermissions",
                              "'missing', {}"));
  EXPECT_EQ("Too many read tabs: maximum is 100.",
            CallAgentFunction(
                extension->id(), "queryTaskPermissions",
                "'c1', {allowedReadTabs: Array.from({length: 101}, (_, i) => "
                "i + 1)}"));
  EXPECT_EQ("Too many write tabs: maximum is 100.",
            CallAgentFunction(
                extension->id(), "queryTaskPermissions",
                "'c1', {allowedWriteTabs: Array.from({length: 101}, (_, i) => "
                "i + 1)}"));
  EXPECT_EQ("Too many origins: maximum is 100.",
            CallAgentFunction(
                extension->id(), "queryTaskPermissions",
                "'c1', {allowedOrigins: Array.from({length: 101}, (_, i) => "
                "`https://example${i}.com`)}"));
  EXPECT_EQ("No tab with id: 999999.",
            CallAgentFunction(extension->id(), "queryTaskPermissions",
                              "'c1', {allowedReadTabs: [999999]}"));
  EXPECT_EQ("Invalid origin: https://example.com/path.",
            CallAgentFunction(
                extension->id(), "queryTaskPermissions",
                "'c1', {allowedOrigins: ['https://example.com/path']}"));
}

// Tests that `chrome.agent.startTask()`, `setTaskPermissions()`, and
// `queryTaskPermissions()` reject incognito tab IDs even when the agent
// extension is allowed in incognito.
IN_PROC_BROWSER_TEST_F(AgentApiTest, TaskPermissionsRejectIncognitoTabs) {
  TestExtensionDir incognito_dir;
  incognito_dir.WriteManifest(R"({
    "name": "Incognito agent test",
    "manifest_version": 3,
    "version": "0.1",
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  incognito_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
  const Extension* extension =
      LoadExtension(incognito_dir.UnpackedPath(), {.allow_in_incognito = true});
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'First', status: 'ongoing', lastActivityTime: 0}
  ])"));

  content::WebContents* incognito_contents =
      PlatformOpenURLOffTheRecord(profile(), GURL("about:blank"));
  ASSERT_NE(nullptr, incognito_contents);
  const int incognito_tab_id = ExtensionTabUtil::GetTabId(incognito_contents);
  ASSERT_NE(api::tabs::TAB_ID_NONE, incognito_tab_id);

  const std::string expected_error =
      base::StringPrintf("No tab with id: %d.", incognito_tab_id);
  EXPECT_EQ(
      expected_error,
      CallAgentFunction(
          extension->id(), "startTask",
          base::StringPrintf(
              "'c1', {title: 'Task', permissions: {allowedReadTabs: [%d]}}",
              incognito_tab_id)));
  EXPECT_EQ(
      expected_error,
      CallAgentFunction(
          extension->id(), "startTask",
          base::StringPrintf(
              "'c1', {title: 'Task', permissions: {allowedWriteTabs: [%d]}}",
              incognito_tab_id)));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(true);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask",
                                    "'c1', {title: 'Task'}"));
  EXPECT_EQ(
      expected_error,
      CallAgentFunction(extension->id(), "setTaskPermissions",
                        base::StringPrintf("'c1', {allowedReadTabs: [%d]}",
                                           incognito_tab_id)));
  EXPECT_EQ(
      expected_error,
      CallAgentFunction(extension->id(), "setTaskPermissions",
                        base::StringPrintf("'c1', {allowedWriteTabs: [%d]}",
                                           incognito_tab_id)));
  EXPECT_EQ(
      expected_error,
      CallAgentFunction(extension->id(), "queryTaskPermissions",
                        base::StringPrintf("'c1', {allowedReadTabs: [%d]}",
                                           incognito_tab_id)));
  EXPECT_EQ(
      expected_error,
      CallAgentFunction(extension->id(), "queryTaskPermissions",
                        base::StringPrintf("'c1', {allowedWriteTabs: [%d]}",
                                           incognito_tab_id)));
}

// Tests that `chrome.agent.attachSession()` attaches registered BiDi sessions
// to existing conversations and rejects invalid, missing, or already-attached
// sessions.
IN_PROC_BROWSER_TEST_F(AgentApiTest, AttachSession) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'First', status: 'ongoing', lastActivityTime: 0},
    {id: 'c2', title: 'Second', status: 'ongoing', lastActivityTime: 0}
  ])"));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  AgentPermissionsManager* permissions_manager =
      service->GetPermissionsManager(extension->id());
  ASSERT_NE(nullptr, permissions_manager);
  ASSERT_TRUE(permissions_manager->RegisterSession("session-1"));
  ASSERT_TRUE(permissions_manager->RegisterSession("session-2"));

  EXPECT_EQ("ID must not be empty.",
            CallAgentFunction(extension->id(), "attachSession", "'', 'c1'"));
  EXPECT_EQ("ID is limited to 256 characters.",
            CallAgentFunction(extension->id(), "attachSession",
                              "'a'.repeat(257), 'c1'"));
  EXPECT_EQ(
      "ID must not be empty.",
      CallAgentFunction(extension->id(), "attachSession", "'session-1', ''"));
  EXPECT_EQ("ID is limited to 256 characters.",
            CallAgentFunction(extension->id(), "attachSession",
                              "'session-1', 'a'.repeat(257)"));
  EXPECT_EQ("Conversation not found: missing.",
            CallAgentFunction(extension->id(), "attachSession",
                              "'session-1', 'missing'"));
  EXPECT_EQ("Session not found or already attached: missing-session.",
            CallAgentFunction(extension->id(), "attachSession",
                              "'missing-session', 'c1'"));

  // Attaching succeeds once; subsequent attempts on the same session reject.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "attachSession",
                                    "'session-1', 'c1'"));
  EXPECT_EQ(
      "Session not found or already attached: session-1.",
      CallAgentFunction(extension->id(), "attachSession", "'session-1', 'c1'"));
  EXPECT_EQ(
      "Session not found or already attached: session-1.",
      CallAgentFunction(extension->id(), "attachSession", "'session-1', 'c2'"));
  EXPECT_FALSE(permissions_manager->AttachSession("session-1", "c2"));

  // Multiple distinct sessions can attach to the same conversation.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "attachSession",
                                    "'session-2', 'c1'"));

  // Unregistering and re-registering a session ID allows attaching again.
  permissions_manager->UnregisterSession("session-1");
  ASSERT_TRUE(permissions_manager->RegisterSession("session-1"));
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "attachSession",
                                    "'session-1', 'c2'"));
}

// Tests that `chrome.agent.setTabStates()` updates per-tab activity overrides
// on an active task across all enum values and resets overrides on `[]`.
IN_PROC_BROWSER_TEST_F(AgentApiTest, SetTabStates) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  ASSERT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'First', status: 'ongoing', lastActivityTime: 1000}
  ])"));

  const TabInfo tab1 = GetTabInfo(GetActiveWebContents());
  const TabInfo tab3 = OpenTab();
  const TabInfo tab2 = OpenTab();
  ASSERT_NE(tab1.handle, tab2.handle);
  ASSERT_NE(tab2.handle, tab3.handle);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(true);

  auto set_tab_states = [&](const std::string& args_js) {
    return CallAgentFunction(extension->id(), "setTabStates", args_js);
  };

  // Start a task granting write access to tab1 and read access to tab2.
  // Write tabs default to kWorking; read-only tabs stay kIdle.
  ASSERT_EQ(
      "ok",
      CallAgentFunction(
          extension->id(), "startTask",
          base::StringPrintf(
              "'c1', {title: 'Actuate', permissions: {allowedWriteTabs: [%d], "
              "allowedReadTabs: [%d]}}",
              tab1.id, tab2.id)));
  EXPECT_EQ(TabActivityState::kWorking,
            service->GetTabActivityState(tab1.handle));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(tab2.handle));

  // Explicit `'paused'` and `'reading'` overrides apply per tab.
  EXPECT_EQ("ok", set_tab_states(base::StringPrintf(
                      "'c1', [{tabId: %d, state: 'paused'}, {tabId: %d, state: "
                      "'reading'}]",
                      tab1.id, tab2.id)));
  EXPECT_EQ(TabActivityState::kPausedByAgent,
            service->GetTabActivityState(tab1.handle));
  EXPECT_EQ(TabActivityState::kReading,
            service->GetTabActivityState(tab2.handle));

  // Explicit `'working'` transitions tab1 back from paused and omitting tab2
  // clears its read override.
  EXPECT_EQ("ok", set_tab_states(base::StringPrintf(
                      "'c1', [{tabId: %d, state: 'working'}]", tab1.id)));
  EXPECT_EQ(TabActivityState::kWorking,
            service->GetTabActivityState(tab1.handle));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(tab2.handle));

  // Write-permitted tabs may also report `'reading'`, and passing `[]` resets
  // overrides back to defaults (tab1 -> kWorking, tab2 -> kIdle).
  EXPECT_EQ("ok", set_tab_states(base::StringPrintf(
                      "'c1', [{tabId: %d, state: 'reading'}]", tab1.id)));
  EXPECT_EQ(TabActivityState::kReading,
            service->GetTabActivityState(tab1.handle));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(tab2.handle));

  EXPECT_EQ("ok", set_tab_states("'c1', []"));
  EXPECT_EQ(TabActivityState::kWorking,
            service->GetTabActivityState(tab1.handle));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(tab2.handle));

  // `'needs_human_input'` is permitted on both write and read-only tabs.
  EXPECT_EQ("ok", set_tab_states(base::StringPrintf(
                      "'c1', [{tabId: %d, state: 'needs_human_input'}, "
                      "{tabId: %d, state: 'needs_human_input'}]",
                      tab1.id, tab2.id)));
  EXPECT_EQ(TabActivityState::kNeedsHumanInput,
            service->GetTabActivityState(tab1.handle));
  EXPECT_EQ(TabActivityState::kNeedsHumanInput,
            service->GetTabActivityState(tab2.handle));

  // `stopTask()` rejects unpermitted `doneTabs` without stopping the task,
  // marks inactive permitted tabs (`tab1`) as `kDone`, skips the currently
  // active tab (`tab2`), and leaves `setTabStates()` unavailable once stopped.
  EXPECT_EQ(
      base::StringPrintf("Tab does not have read permission: %d.", tab3.id),
      CallAgentFunction(extension->id(), "stopTask",
                        base::StringPrintf("'c1', {doneTabs: [%d]}", tab3.id)));
  EXPECT_EQ(TabActivityState::kNeedsHumanInput,
            service->GetTabActivityState(tab1.handle));

  ASSERT_EQ("ok",
            CallAgentFunction(extension->id(), "stopTask",
                              base::StringPrintf("'c1', {doneTabs: [%d, %d]}",
                                                 tab1.id, tab2.id)));
  EXPECT_EQ(TabActivityState::kDone, service->GetTabActivityState(tab1.handle));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(tab2.handle));
  EXPECT_EQ("Conversation has no active task: c1.",
            set_tab_states(base::StringPrintf(
                "'c1', [{tabId: %d, state: 'needs_human_input'}]", tab1.id)));
}

// Tests that `chrome.agent.setTabStates()` rejects invalid inputs, missing
// tasks or permissions, and duplicate/unknown/incognito/DevTools tab IDs.
IN_PROC_BROWSER_TEST_F(AgentApiTest, SetTabStatesRejectsInvalidInput) {
  const Extension* extension = LoadAgentExtension({.allow_in_incognito = true});
  ASSERT_TRUE(extension);

  ASSERT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'active', title: 'Active', status: 'ongoing', lastActivityTime: 0},
    {id: 'with_task', title: 'With Task', status: 'ongoing', lastActivityTime: 0}
  ])"));

  content::WebContents* tab_contents = GetActiveWebContents();
  const TabInfo tab = GetTabInfo(tab_contents);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(true);
  ASSERT_EQ("ok", CallAgentFunction(
                      extension->id(), "startTask",
                      base::StringPrintf(
                          "'with_task', {title: 'Stop check', permissions: "
                          "{allowedReadTabs: [%d]}}",
                          tab.id)));

  content::WebContents* incognito_contents =
      PlatformOpenURLOffTheRecord(profile(), GURL("about:blank"));
  ASSERT_NE(nullptr, incognito_contents);
  const int incognito_tab_id = ExtensionTabUtil::GetTabId(incognito_contents);
  ASSERT_NE(api::tabs::TAB_ID_NONE, incognito_tab_id);

  auto set_tab_states = [&](const std::string& args_js) {
    return CallAgentFunction(extension->id(), "setTabStates", args_js);
  };

  const struct {
    const char* name;
    std::string args_js;
    std::string expected_error;
  } cases[] = {
      {"empty conversation ID", "'', []", "ID must not be empty."},
      {"over-limit conversation ID", "'a'.repeat(257), []",
       "ID is limited to 256 characters."},
      {"unknown conversation ID", "'missing', []",
       "Conversation not found: missing."},
      {"too many tab states",
       base::StringPrintf(
           "'active', Array.from({length: 101}, () => ({tabId: %d, state: "
           "'reading'}))",
           tab.id),
       "Too many tab states: maximum is 100."},
      {"unknown tab ID", "'active', [{tabId: 999999, state: 'reading'}]",
       "No tab with id: 999999."},
      {"incognito tab ID",
       base::StringPrintf("'active', [{tabId: %d, state: 'reading'}]",
                          incognito_tab_id),
       base::StringPrintf("No tab with id: %d.", incognito_tab_id)},
      {"duplicate tab ID",
       base::StringPrintf(
           "'active', [{tabId: %d, state: 'reading'}, {tabId: %d, state: "
           "'working'}]",
           tab.id, tab.id),
       base::StringPrintf("Duplicate tab ID: %d.", tab.id)},
      {"empty list without active task", "'active', []",
       "Conversation has no active task: active."},
  };

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    EXPECT_EQ(test_case.expected_error, set_tab_states(test_case.args_js));
  }

#if !BUILDFLAG(IS_ANDROID)
  // An undocked DevTools window has a TabInterface in the regular profile, but
  // is not visible to the tabs API and must be rejected. Guarded off Android
  // where `OpenDevToolsWindowSync()` attaches `DevToolsActivity` asynchronously
  // via Intent.
  {
    DevToolsWindow* devtools_window =
        DevToolsWindowTesting::OpenDevToolsWindowSync(tab_contents,
                                                      /*is_docked=*/false);
    ASSERT_NE(nullptr, devtools_window);
    base::ScopedClosureRunner close_devtools(base::BindOnce(
        &DevToolsWindowTesting::CloseDevToolsWindowSync, devtools_window));
    content::WebContents* devtools_contents =
        DevToolsWindowTesting::Get(devtools_window)->main_web_contents();
    ASSERT_NE(nullptr, devtools_contents);
    const int devtools_tab_id = ExtensionTabUtil::GetTabId(devtools_contents);
    ASSERT_NE(api::tabs::TAB_ID_NONE, devtools_tab_id);

    const std::string expected_devtools_error =
        base::StringPrintf("No tab with id: %d.", devtools_tab_id);
    EXPECT_EQ(
        expected_devtools_error,
        set_tab_states(base::StringPrintf(
            "'active', [{tabId: %d, state: 'reading'}]", devtools_tab_id)));
    EXPECT_EQ(
        expected_devtools_error,
        CallAgentFunction(
            extension->id(), "startTask",
            base::StringPrintf("'active', {title: 'DevTools', permissions: "
                               "{allowedReadTabs: [%d]}}",
                               devtools_tab_id)));
    EXPECT_EQ(
        expected_devtools_error,
        CallAgentFunction(extension->id(), "stopTask",
                          base::StringPrintf("'with_task', {doneTabs: [%d]}",
                                             devtools_tab_id)));
    EXPECT_TRUE(service->GetAgent(extension->id())
                    ->conversations[1]
                    .active_task.has_value());
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  // Reading and needs_human_input require read or write permission,
  // working/paused require write permission, errors report the first offending
  // tab ID in caller-supplied order, and failures are atomic without mutating
  // state.
  const TabInfo tab2 = OpenTab();
  ASSERT_LT(tab.handle, tab2.handle);

  ASSERT_EQ(
      "ok",
      CallAgentFunction(
          extension->id(), "startTask",
          base::StringPrintf(
              "'active', {title: 'Read only', permissions: {allowedReadTabs: "
              "[%d]}}",
              tab.id)));
  EXPECT_EQ(
      base::StringPrintf("Tab does not have write permission: %d.", tab.id),
      set_tab_states(base::StringPrintf(
          "'active', [{tabId: %d, state: 'working'}]", tab.id)));
  EXPECT_EQ(
      base::StringPrintf("Tab does not have read permission: %d.", tab2.id),
      set_tab_states(base::StringPrintf(
          "'active', [{tabId: %d, state: 'needs_human_input'}]", tab2.id)));
  // Multi-tab batch in reverse handle order reports the first offending tab in
  // caller order, and a valid `'reading'` entry before an unauthorized entry
  // fails atomically without mutating state.
  EXPECT_EQ(
      base::StringPrintf("Tab does not have read permission: %d.", tab2.id),
      set_tab_states(base::StringPrintf(
          "'active', [{tabId: %d, state: 'reading'}, {tabId: %d, state: "
          "'paused'}]",
          tab2.id, tab.id)));
  EXPECT_EQ(
      base::StringPrintf("Tab does not have write permission: %d.", tab2.id),
      set_tab_states(base::StringPrintf(
          "'active', [{tabId: %d, state: 'reading'}, {tabId: %d, state: "
          "'paused'}]",
          tab.id, tab2.id)));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(tab.handle));
  EXPECT_EQ(TabActivityState::kIdle, service->GetTabActivityState(tab2.handle));

  // `stopTask()` validates `doneTabs` length and tab IDs without stopping the
  // active task on failure.
  EXPECT_EQ("Too many done tabs: maximum is 100.",
            CallAgentFunction(
                extension->id(), "stopTask",
                base::StringPrintf(
                    "'active', {doneTabs: Array.from({length: 101}, () => %d)}",
                    tab.id)));
  EXPECT_EQ("No tab with id: 999999.",
            CallAgentFunction(extension->id(), "stopTask",
                              "'active', {doneTabs: [999999]}"));
  EXPECT_EQ(base::StringPrintf("No tab with id: %d.", incognito_tab_id),
            CallAgentFunction(extension->id(), "stopTask",
                              base::StringPrintf("'active', {doneTabs: [%d]}",
                                                 incognito_tab_id)));
  EXPECT_TRUE(service->GetAgent(extension->id())
                  ->conversations[0]
                  .active_task.has_value());
}

#if !BUILDFLAG(IS_ANDROID)
// Tests end-to-end `chrome.agent` pane transitions (`cobrowse` -> `tab` ->
// `cobrowse` -> `hidden` -> `closed`), `setPaneConversation()`, conversation
// pruning, and verifying that the exact same live document and JS state survive
// every transition.
IN_PROC_BROWSER_TEST_F(AgentApiTest, PaneLifecyclePreservesLiveDocumentState) {
  const TabInfo base_tab = OpenTab();

  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "Pane Lifecycle Agent",
    "manifest_version": 3,
    "version": "0.1",
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.html"),
                     "<!doctype html><script src=\"panel.js\"></script>");
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.js"), R"(
    const instanceToken = crypto.randomUUID();
    chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
      if (msg && msg.type === 'ping') {
        chrome.agent.getCurrentPane().then((pane) => {
          sendResponse({instanceToken, pane});
        });
        return true;
      }
    });
    chrome.runtime.sendMessage({type: 'panel_ready', instanceToken});
  )");
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), R"(
    const readyResolvers = [];
    const queuedChanges = [];
    const changeWaiters = [];
    chrome.runtime.onMessage.addListener((msg) => {
      if (msg && msg.type === 'panel_ready' && readyResolvers.length > 0) {
        readyResolvers.shift()(msg.instanceToken);
      }
    });
    chrome.agent.onPanePresentationChanged.addListener((change) => {
      if (changeWaiters.length > 0) {
        changeWaiters.shift()(change);
      } else {
        queuedChanges.push(change);
      }
    });
    globalThis.waitForPanelReady = () =>
      new Promise((resolve) => readyResolvers.push(resolve));
    globalThis.nextChange = () => {
      if (queuedChanges.length > 0) {
        return Promise.resolve(queuedChanges.shift());
      }
      return new Promise((resolve) => changeWaiters.push(resolve));
    };
  )");

  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  const std::string script = base::StringPrintf(
      R"(
        (async () => {
          try {
            // Service worker is not a pane.
            const swPane = await chrome.agent.getCurrentPane();
            if (swPane !== null) {
              throw new Error('Expected null from service worker');
            }

            await chrome.agent.setConversations([
              {
                id: 'conv-1',
                title: 'Conv 1',
                status: 'ongoing',
                lastActivityTime: 1000,
              },
              {
                id: 'conv-2',
                title: 'Conv 2',
                status: 'ongoing',
                lastActivityTime: 2000,
              },
            ]);

            // Unregistered conversation IDs are rejected on createPane().
            let rejectedUnknown = false;
            try {
              await chrome.agent.createPane({
                url: 'panel.html',
                mode: 'hidden',
                conversationId: 'missing',
              });
            } catch (e) {
              rejectedUnknown = true;
            }
            if (!rejectedUnknown) {
              throw new Error('Expected unknown conversationId to fail');
            }

            const readyPromise = waitForPanelReady();
            const created = await chrome.agent.createPane({
              url: 'panel.html',
              mode: 'cobrowse',
              targetTabs: [%d],
              conversationId: 'conv-1',
            });
            if (created.mode !== 'cobrowse' ||
                created.targetTabs.length !== 1 ||
                created.targetTabs[0] !== %d ||
                created.conversationId !== 'conv-1') {
              throw new Error('Unexpected created pane: ' +
                              JSON.stringify(created));
            }
            const token = await readyPromise;

            // Inside the pane document, getCurrentPane() resolves to itself.
            const ping1 = await chrome.runtime.sendMessage({type: 'ping'});
            if (ping1.instanceToken !== token ||
                !ping1.pane || ping1.pane.paneId !== created.paneId ||
                ping1.pane.mode !== 'cobrowse' ||
                ping1.pane.conversationId !== 'conv-1') {
              throw new Error('Unexpected ping1: ' + JSON.stringify(ping1));
            }

            // Switch conversation via setPaneConversation(), reject unknown
            // conversation, clear it, and verify pruning on setConversations().
            const switched = await chrome.agent.setPaneConversation(
                created.paneId, 'conv-2');
            if (switched.conversationId !== 'conv-2') {
              throw new Error('Unexpected switched: ' +
                              JSON.stringify(switched));
            }
            let rejectedSetUnknown = false;
            try {
              await chrome.agent.setPaneConversation(created.paneId, 'missing');
            } catch (e) {
              rejectedSetUnknown = true;
            }
            if (!rejectedSetUnknown) {
              throw new Error('Expected setPaneConversation(missing) to fail');
            }
            const cleared =
                await chrome.agent.setPaneConversation(created.paneId);
            if (cleared.conversationId !== undefined) {
              throw new Error('Expected cleared conversationId: ' +
                              JSON.stringify(cleared));
            }
            await chrome.agent.setPaneConversation(created.paneId, 'conv-1');
            await chrome.agent.setConversations([
              {
                id: 'conv-2',
                title: 'Conv 2',
                status: 'ongoing',
                lastActivityTime: 2000,
              },
            ]);
            const afterPrune = await chrome.agent.getPanes();
            if (afterPrune.length !== 1 ||
                afterPrune[0].conversationId !== undefined) {
              throw new Error('Expected pruned conversationId: ' +
                              JSON.stringify(afterPrune));
            }

            // Promote to full tab without reload.
            const tabChangePromise = nextChange();
            const asTab = await chrome.agent.showAsTab(created.paneId,
                                                       {active: true});
            if (asTab.paneId !== created.paneId || asTab.mode !== 'tab' ||
                typeof asTab.tabId !== 'number' ||
                asTab.targetTabs.length !== 0) {
              throw new Error('Unexpected asTab: ' + JSON.stringify(asTab));
            }
            const ping2 = await chrome.runtime.sendMessage({type: 'ping'});
            if (ping2.instanceToken !== token ||
                !ping2.pane || ping2.pane.mode !== 'tab') {
              throw new Error('Document reloaded on showAsTab: ' +
                              JSON.stringify(ping2));
            }
            const tabChange = await tabChangePromise;
            if (tabChange.previousMode !== 'cobrowse' ||
                tabChange.newMode !== 'tab' ||
                tabChange.reason !== 'api') {
              throw new Error('Unexpected tabChange: ' +
                              JSON.stringify(tabChange));
            }

            // Dock back to cobrowse without reload.
            const dockChangePromise = nextChange();
            const docked = await chrome.agent.bindToTabs(created.paneId, [%d]);
            if (docked.mode !== 'cobrowse' || docked.tabId !== undefined ||
                docked.targetTabs[0] !== %d) {
              throw new Error('Unexpected docked: ' + JSON.stringify(docked));
            }
            const dockChange = await dockChangePromise;
            if (dockChange.previousMode !== 'tab' ||
                dockChange.newMode !== 'cobrowse') {
              throw new Error('Unexpected dockChange: ' +
                              JSON.stringify(dockChange));
            }
            const ping3 = await chrome.runtime.sendMessage({type: 'ping'});
            if (ping3.instanceToken !== token ||
                !ping3.pane || ping3.pane.mode !== 'cobrowse') {
              throw new Error('Document reloaded on dock: ' +
                              JSON.stringify(ping3));
            }

            // Hide without destroying the live document.
            const hideChangePromise = nextChange();
            const hidden = await chrome.agent.bindToTabs(created.paneId, []);
            if (hidden.mode !== 'hidden' || hidden.windowId !== undefined) {
              throw new Error('Unexpected hidden: ' + JSON.stringify(hidden));
            }
            await hideChangePromise;
            const hiddenList = await chrome.agent.getPanes({mode: 'hidden'});
            if (hiddenList.length !== 1 ||
                hiddenList[0].paneId !== created.paneId) {
              throw new Error('Unexpected hiddenList: ' +
                              JSON.stringify(hiddenList));
            }
            const ping4 = await chrome.runtime.sendMessage({type: 'ping'});
            if (ping4.instanceToken !== token ||
                !ping4.pane || ping4.pane.mode !== 'hidden') {
              throw new Error('Document lost while hidden: ' +
                              JSON.stringify(ping4));
            }

            // Close the pane.
            const closeChangePromise = nextChange();
            await chrome.agent.closePane(created.paneId);
            const afterClose = await chrome.agent.getPanes();
            if (afterClose.length !== 0) {
              throw new Error('Expected no panes after close');
            }
            const closeChange = await closeChangePromise;
            if (closeChange.newMode !== 'closed' ||
                closeChange.reason !== 'api') {
              throw new Error('Unexpected closeChange: ' +
                              JSON.stringify(closeChange));
            }

            chrome.test.sendScriptResult('ok');
          } catch (error) {
            chrome.test.sendScriptResult(error.message || String(error));
          }
        })();
      )",
      base_tab.id, base_tab.id, base_tab.id, base_tab.id);

  EXPECT_EQ("ok", ExecuteScriptInBackgroundPage(extension->id(), script));
}

// Tests claiming an existing extension tab via `chrome.agent.createPaneFromTab`
// and displacing its binding when another pane binds to the same target tab.
IN_PROC_BROWSER_TEST_F(AgentApiTest,
                       PaneCreatePaneFromTabAndBindingDisplacement) {
  const TabInfo base_tab = OpenTab();

  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "Claim Pane Agent",
    "manifest_version": 3,
    "version": "0.1",
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.html"),
                     "<!doctype html><script src=\"panel.js\"></script>");
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.js"), R"(
    const instanceToken = crypto.randomUUID();
    chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
      if (msg && msg.type === 'ping') {
        chrome.agent.getCurrentPane().then((pane) => {
          sendResponse({instanceToken, pane});
        });
        return true;
      }
    });
    chrome.runtime.sendMessage({type: 'panel_ready', instanceToken});
  )");
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), R"(
    const readyResolvers = [];
    const queuedChanges = [];
    const changeWaiters = [];
    chrome.runtime.onMessage.addListener((msg) => {
      if (msg && msg.type === 'panel_ready' && readyResolvers.length > 0) {
        readyResolvers.shift()(msg.instanceToken);
      }
    });
    chrome.agent.onPanePresentationChanged.addListener((change) => {
      if (changeWaiters.length > 0) {
        changeWaiters.shift()(change);
      } else {
        queuedChanges.push(change);
      }
    });
    globalThis.waitForPanelReady = () =>
      new Promise((resolve) => readyResolvers.push(resolve));
    globalThis.nextChange = () => {
      if (queuedChanges.length > 0) {
        return Promise.resolve(queuedChanges.shift());
      }
      return new Promise((resolve) => changeWaiters.push(resolve));
    };
  )");

  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  const std::string script = base::StringPrintf(
      R"(
        (async () => {
          try {
            await chrome.agent.setConversations([
              {
                id: 'conv-claimed',
                title: 'Claimed Conv',
                status: 'ongoing',
                lastActivityTime: 1000,
              },
            ]);

            const readyPromise = waitForPanelReady();
            const tab = await chrome.tabs.create({
              url: chrome.runtime.getURL('panel.html'),
              active: false,
            });
            const token = await readyPromise;

            const claimed = await chrome.agent.createPaneFromTab(tab.id, {
              targetTabs: [%d],
              conversationId: 'conv-claimed',
            });
            if (claimed.mode !== 'cobrowse' ||
                claimed.conversationId !== 'conv-claimed' ||
                claimed.targetTabs[0] !== %d) {
              throw new Error('Unexpected claimed: ' + JSON.stringify(claimed));
            }
            const ping = await chrome.runtime.sendMessage({type: 'ping'});
            if (ping.instanceToken !== token ||
                !ping.pane || ping.pane.paneId !== claimed.paneId ||
                ping.pane.conversationId !== 'conv-claimed') {
              throw new Error('Document reloaded on createPaneFromTab: ' +
                              JSON.stringify(ping));
            }

            // Creating a second pane bound to the same tab displaces the first.
            const displacedPromise = nextChange();
            const replacement = await chrome.agent.createPane({
              url: 'panel.html',
              mode: 'cobrowse',
              targetTabs: [%d],
            });
            const displaced = await displacedPromise;
            if (displaced.paneId !== claimed.paneId ||
                displaced.reason !== 'binding_replaced' ||
                displaced.newMode !== 'hidden') {
              throw new Error('Unexpected displacement: ' +
                              JSON.stringify(displaced));
            }

            await chrome.agent.closePane(claimed.paneId);
            await chrome.agent.closePane(replacement.paneId);
            chrome.test.sendScriptResult('ok');
          } catch (error) {
            chrome.test.sendScriptResult(error.message || String(error));
          }
        })();
      )",
      base_tab.id, base_tab.id, base_tab.id);

  EXPECT_EQ("ok", ExecuteScriptInBackgroundPage(extension->id(), script));
}

// Tests floating `pip` pane creation with `pipBounds`, `chrome.agent.showAsPip`
// transitions without reloading, refocus/resize no-op events, and bounds
// validation.
IN_PROC_BROWSER_TEST_F(AgentApiTest, PaneShowAsPipAndBounds) {
  const TabInfo base_tab = OpenTab();

  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "PiP Pane Agent",
    "manifest_version": 3,
    "version": "0.1",
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.html"),
                     "<!doctype html><script src=\"panel.js\"></script>");
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.js"), R"(
    const instanceToken = crypto.randomUUID();
    chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
      if (msg && msg.type === 'ping') {
        chrome.agent.getCurrentPane().then((pane) => {
          sendResponse({instanceToken, pane});
        });
        return true;
      }
    });
    chrome.runtime.sendMessage({type: 'panel_ready', instanceToken});
  )");
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), R"(
    const readyResolvers = [];
    const queuedChanges = [];
    const changeWaiters = [];
    chrome.runtime.onMessage.addListener((msg) => {
      if (msg && msg.type === 'panel_ready' && readyResolvers.length > 0) {
        readyResolvers.shift()(msg.instanceToken);
      }
    });
    chrome.agent.onPanePresentationChanged.addListener((change) => {
      if (changeWaiters.length > 0) {
        changeWaiters.shift()(change);
      } else {
        queuedChanges.push(change);
      }
    });
    globalThis.waitForPanelReady = () =>
      new Promise((resolve) => readyResolvers.push(resolve));
    globalThis.nextChange = () => {
      if (queuedChanges.length > 0) {
        return Promise.resolve(queuedChanges.shift());
      }
      return new Promise((resolve) => changeWaiters.push(resolve));
    };
  )");

  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  const std::string script = base::StringPrintf(
      R"(
        (async () => {
          const expectRejects = async (promise, expectedSubstring) => {
            try {
              await promise;
            } catch (e) {
              const msg = e.message || String(e);
              if (!msg.includes(expectedSubstring)) {
                throw new Error('Unexpected error: ' + msg);
              }
              return;
            }
            throw new Error('Expected rejection containing: ' +
                            expectedSubstring);
          };

          try {
            // Invalid bounds on createPane and unknown pane on showAsPip.
            await expectRejects(
                chrome.agent.createPane({
                  url: 'panel.html',
                  mode: 'pip',
                  pipBounds: {width: 0, height: 300},
                }),
                'positive');
            await expectRejects(
                chrome.agent.createPane({
                  url: 'panel.html',
                  mode: 'pip',
                  pipBounds: {left: 100, width: 300, height: 300},
                }),
                'together');
            await expectRejects(
                chrome.agent.createPane({
                  url: 'panel.html',
                  mode: 'pip',
                  pipBounds: {
                    left: 2147483647,
                    top: 100,
                    width: 320,
                    height: 360,
                  },
                }),
                'range');
            await expectRejects(chrome.agent.showAsPip('missing'), 'not found');

            // Create directly in `pip` mode with explicit `pipBounds` strictly
            // smaller than default 400x640 so we can verify bounds wiring.
            const readyPromise = waitForPanelReady();
            const created = await chrome.agent.createPane({
              url: 'panel.html',
              mode: 'pip',
              pipBounds: {left: 120, top: 120, width: 280, height: 300},
            });
            if (created.mode !== 'pip' ||
                typeof created.windowId !== 'number' ||
                created.tabId !== undefined ||
                created.targetTabs.length !== 0) {
              throw new Error('Unexpected created: ' + JSON.stringify(created));
            }
            const initialWin = await chrome.windows.get(created.windowId);
            if (initialWin.width < 280 || initialWin.width >= 400 ||
                initialWin.height <= 300 || initialWin.height >= 480) {
              throw new Error('pipBounds not applied: ' +
                              JSON.stringify(initialWin));
            }
            const token = await readyPromise;
            const ping1 = await chrome.runtime.sendMessage({type: 'ping'});
            if (ping1.instanceToken !== token || !ping1.pane ||
                ping1.pane.paneId !== created.paneId ||
                ping1.pane.mode !== 'pip') {
              throw new Error('Unexpected ping1: ' + JSON.stringify(ping1));
            }
            const pipList = await chrome.agent.getPanes({mode: 'pip'});
            if (pipList.length !== 1 || pipList[0].paneId !== created.paneId) {
              throw new Error('Unexpected pipList: ' + JSON.stringify(pipList));
            }

            // Invalid bounds on showAsPip are rejected.
            await expectRejects(
                chrome.agent.showAsPip(created.paneId, {
                  bounds: {width: 300, height: -10},
                }),
                'positive');
            await expectRejects(
                chrome.agent.showAsPip(created.paneId, {
                  bounds: {top: 100, width: 300, height: 300},
                }),
                'together');

            // Calling showAsPip on an already-`pip` pane resizes/focuses
            // without reloading or creating a new window.
            const resized = await chrome.agent.showAsPip(created.paneId, {
              bounds: {width: 340, height: 380},
            });
            if (resized.mode !== 'pip' ||
                resized.windowId !== created.windowId) {
              throw new Error('Unexpected resized: ' + JSON.stringify(resized));
            }
            const resizedWin = await chrome.windows.get(created.windowId);
            if (resizedWin.width <= initialWin.width ||
                resizedWin.height <= initialWin.height) {
              throw new Error('showAsPip bounds did not resize window: ' +
                              JSON.stringify({initialWin, resizedWin}));
            }

            // Dock `pip` -> `cobrowse`, then pop back out via `showAsPip()`.
            const dockPromise = nextChange();
            const docked = await chrome.agent.bindToTabs(created.paneId, [%d]);
            if (docked.mode !== 'cobrowse' || docked.targetTabs[0] !== %d) {
              throw new Error('Unexpected docked: ' + JSON.stringify(docked));
            }
            const dockChange = await dockPromise;
            if (dockChange.previousMode !== 'pip' ||
                dockChange.newMode !== 'cobrowse') {
              throw new Error('Unexpected dockChange: ' +
                              JSON.stringify(dockChange));
            }

            const repopPromise = nextChange();
            const repopped = await chrome.agent.showAsPip(created.paneId, {
              bounds: {left: 140, top: 140, width: 320, height: 360},
            });
            if (repopped.mode !== 'pip' ||
                typeof repopped.windowId !== 'number') {
              throw new Error('Unexpected repopped: ' +
                              JSON.stringify(repopped));
            }
            const repopChange = await repopPromise;
            if (repopChange.previousMode !== 'cobrowse' ||
                repopChange.newMode !== 'pip' ||
                repopChange.reason !== 'api') {
              throw new Error('Unexpected repopChange: ' +
                              JSON.stringify(repopChange));
            }

            // Promote `pip` -> `tab`, then pop back `tab` -> `pip`.
            const tabPromise = nextChange();
            const asTab = await chrome.agent.showAsTab(created.paneId,
                                                       {active: true});
            if (asTab.mode !== 'tab' || typeof asTab.tabId !== 'number') {
              throw new Error('Unexpected asTab: ' + JSON.stringify(asTab));
            }
            const tabChange = await tabPromise;
            if (tabChange.previousMode !== 'pip' ||
                tabChange.newMode !== 'tab') {
              throw new Error('Unexpected tabChange: ' +
                              JSON.stringify(tabChange));
            }

            const fromTabPromise = nextChange();
            const fromTab = await chrome.agent.showAsPip(created.paneId);
            if (fromTab.mode !== 'pip' || fromTab.tabId !== undefined) {
              throw new Error('Unexpected fromTab: ' + JSON.stringify(fromTab));
            }
            const fromTabChange = await fromTabPromise;
            if (fromTabChange.previousMode !== 'tab' ||
                fromTabChange.newMode !== 'pip') {
              throw new Error('Unexpected fromTabChange: ' +
                              JSON.stringify(fromTabChange));
            }

            // Confirm the live document never reloaded across all transitions.
            const ping2 = await chrome.runtime.sendMessage({type: 'ping'});
            if (ping2.instanceToken !== token || !ping2.pane ||
                ping2.pane.mode !== 'pip') {
              throw new Error('Document reloaded across PiP transitions: ' +
                              JSON.stringify(ping2));
            }

            const closePromise = nextChange();
            await chrome.agent.closePane(created.paneId);
            const closeChange = await closePromise;
            if (closeChange.previousMode !== 'pip' ||
                closeChange.newMode !== 'closed') {
              throw new Error('Unexpected closeChange: ' +
                              JSON.stringify(closeChange));
            }
            if (queuedChanges.length !== 0) {
              throw new Error('Unexpected extra changes: ' +
                              JSON.stringify(queuedChanges));
            }

            chrome.test.sendScriptResult('ok');
          } catch (error) {
            chrome.test.sendScriptResult(error.message || String(error));
          }
        })();
      )",
      base_tab.id, base_tab.id);

  EXPECT_EQ("ok", ExecuteScriptInBackgroundPage(extension->id(), script));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Tests that `chrome.agent.getTaskAllowedOrigins()` returns allowed origins
// across task, settings, agent, and enterprise sources while excluding
// always-disallowed origins.
IN_PROC_BROWSER_TEST_F(AgentApiTest, GetTaskAllowedOriginsReportsSources) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  PrefService* prefs = profile()->GetPrefs();
  ASSERT_NE(nullptr, prefs);

  service->SetAutoApprovePermissions(true);
  ASSERT_TRUE(agents::prefs::AddAlwaysAllowedOrigin(
      prefs, url::Origin::Create(GURL("https://settings-user.example"))));
  ASSERT_TRUE(agents::prefs::AddAlwaysDisallowedOrigin(
      prefs, url::Origin::Create(GURL("https://blocked.example"))));
  service->SetEnterprisePolicyAllowedOriginsForTesting(
      {url::Origin::Create(GURL("https://policy.example"))});

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Task conv', status: 'ongoing', lastActivityTime: 0}
  ])"));
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask", R"(
    'c1', {
      title: 'Browse',
      permissions: {
        allowedOrigins: [
          'https://auto-chrome.example',
          'https://blocked.example'
        ]
      }
    }
  )"));
  // Turn off auto-approve so profile always-disallowed filtering applies.
  service->SetAutoApprovePermissions(false);
  ASSERT_TRUE(service->GrantTaskOriginPermission(
      extension->id(), "c1",
      url::Origin::Create(GURL("https://self-critic.example")),
      agents::OriginPermissionSource::kAgent));

  const base::Value result = ExecuteScriptInBackgroundPage(extension->id(), R"(
    (async () => {
      try {
        const origins = await chrome.agent.getTaskAllowedOrigins('c1');
        chrome.test.sendScriptResult(
            origins.map(entry => `${entry.origin}=${entry.grantedBy}`)
                .join(','));
      } catch (error) {
        chrome.test.sendScriptResult('error:' + (error.message || error));
      }
    })();
  )");

  EXPECT_EQ(
      "https://auto-chrome.example=chrome,"
      "https://policy.example=enterprise_policy,"
      "https://self-critic.example=agent,"
      "https://settings-user.example=user",
      result);
}

// Tests that `chrome.agent.getTaskAllowedOrigins()` rejects before any task
// runs, returns the snapshotted origins and sources after `stopTask()` (even
// after conversation metadata updates and subsequent settings changes), and
// switches back to live origins when a new task starts.
IN_PROC_BROWSER_TEST_F(AgentApiTest,
                       GetTaskAllowedOriginsSnapshotsFinishedTask) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  PrefService* prefs = profile()->GetPrefs();
  ASSERT_NE(nullptr, prefs);

  ASSERT_TRUE(agents::prefs::AddAlwaysAllowedOrigin(
      prefs, url::Origin::Create(GURL("https://settings-user.example"))));
  service->SetAutoApprovePermissions(true);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Conv', status: 'ongoing', lastActivityTime: 0}
  ])"));

  // Before any task runs, getTaskAllowedOrigins rejects.
  EXPECT_EQ(
      "Conversation has no active or completed task: c1.",
      CallAgentFunction(extension->id(), "getTaskAllowedOrigins", "'c1'"));

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask", R"(
    'c1', {
      title: 'Browse',
      permissions: {allowedOrigins: ['https://auto-chrome.example']}
    }
  )"));
  service->SetAutoApprovePermissions(false);
  ASSERT_TRUE(service->GrantTaskOriginPermission(
      extension->id(), "c1",
      url::Origin::Create(GURL("https://self-critic.example")),
      agents::OriginPermissionSource::kAgent));

  // Stop the task, then update conversation status and mutate global settings.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "stopTask", "'c1'"));
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Conv', status: 'finished', lastActivityTime: 1000}
  ])"));
  agents::prefs::RemoveAlwaysAllowedOrigin(
      prefs, url::Origin::Create(GURL("https://settings-user.example")));
  ASSERT_TRUE(agents::prefs::AddAlwaysAllowedOrigin(
      prefs, url::Origin::Create(GURL("https://later-settings.example"))));

  // Finished task still returns the snapshot captured at stopTask().
  const base::Value snapshot =
      ExecuteScriptInBackgroundPage(extension->id(), R"(
    (async () => {
      try {
        const origins = await chrome.agent.getTaskAllowedOrigins('c1');
        chrome.test.sendScriptResult(
            origins.map(entry => `${entry.origin}=${entry.grantedBy}`)
                .join(','));
      } catch (error) {
        chrome.test.sendScriptResult('error:' + (error.message || error));
      }
    })();
  )");
  EXPECT_EQ(
      "https://auto-chrome.example=chrome,"
      "https://self-critic.example=agent,"
      "https://settings-user.example=user",
      snapshot);

  // Starting a new task replaces the snapshot with the new task's live origins.
  service->SetAutoApprovePermissions(true);
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask", R"(
    'c1', {title: 'Second run', permissions: {}}
  )"));
  const base::Value next_live =
      ExecuteScriptInBackgroundPage(extension->id(), R"(
    (async () => {
      try {
        const origins = await chrome.agent.getTaskAllowedOrigins('c1');
        chrome.test.sendScriptResult(
            origins.map(entry => `${entry.origin}=${entry.grantedBy}`)
                .join(','));
      } catch (error) {
        chrome.test.sendScriptResult('error:' + (error.message || error));
      }
    })();
  )");
  EXPECT_EQ("https://later-settings.example=user", next_live);
}

// Tests that `chrome.agent.getOriginSettings()` and
// `chrome.agent.setOriginSettings()` manage strictly per-agent origin settings,
// never modify global user settings, enforce validation/disallow precedence,
// and flow into `chrome.agent.getTaskAllowedOrigins()`.
IN_PROC_BROWSER_TEST_F(AgentApiTest, PerAgentOriginSettingsApiAndIsolation) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  PrefService* prefs = profile()->GetPrefs();
  ASSERT_NE(nullptr, prefs);

  ASSERT_TRUE(agents::prefs::AddAlwaysDisallowedOrigin(
      prefs, url::Origin::Create(GURL("https://user-blocked.example"))));

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Task conv', status: 'ongoing', lastActivityTime: 0}
  ])"));
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask", R"(
    'c1', {title: 'Browse'}
  )"));

  const base::Value result = ExecuteScriptInBackgroundPage(extension->id(), R"(
    (async () => {
      try {
        const initial = await chrome.agent.getOriginSettings();
        if (initial.alwaysAllowedOrigins.length !== 0 ||
            initial.alwaysDisallowedOrigins.length !== 0) {
          chrome.test.sendScriptResult(
              'unexpected-initial:' + JSON.stringify(initial));
          return;
        }

        // Invalid non-HTTP(S) and port-0 origins are rejected with an invalid
        // origin error.
        for (const badOrigin of ['chrome://settings',
                                 'https://example.com:0']) {
          let rejected = false;
          try {
            await chrome.agent.setOriginSettings({
              alwaysAllowedOrigins: [badOrigin],
            });
          } catch (e) {
            rejected = String(e.message || e).includes('Invalid origin');
          }
          if (!rejected) {
            chrome.test.sendScriptResult(
                'expected-invalid-rejection:' + badOrigin);
            return;
          }
        }

        // Setting per-agent lists canonicalizes and enforces disallow over
        // allow.
        const updated = await chrome.agent.setOriginSettings({
          alwaysAllowedOrigins: [
            'https://agent-ok.example/',
            'https://overlap.example',
            'https://user-blocked.example',
          ],
          alwaysDisallowedOrigins: ['https://overlap.example'],
        });
        if (JSON.stringify(updated) !== JSON.stringify({
              alwaysAllowedOrigins: [
                'https://agent-ok.example',
                'https://user-blocked.example',
              ],
              alwaysDisallowedOrigins: ['https://overlap.example'],
            })) {
          chrome.test.sendScriptResult(
              'unexpected-updated:' + JSON.stringify(updated));
          return;
        }

        // Partial update preserves the omitted list.
        const partial = await chrome.agent.setOriginSettings({
          alwaysDisallowedOrigins: ['https://agent-no.example'],
        });
        if (JSON.stringify(partial) !== JSON.stringify({
              alwaysAllowedOrigins: [
                'https://agent-ok.example',
                'https://user-blocked.example',
              ],
              alwaysDisallowedOrigins: ['https://agent-no.example'],
            })) {
          chrome.test.sendScriptResult(
              'unexpected-partial:' + JSON.stringify(partial));
          return;
        }

        // Task allowed origins reflects per-agent allow with `agent` source,
        // while global user disallow still blocks `user-blocked.example`.
        const taskOrigins = await chrome.agent.getTaskAllowedOrigins('c1');
        chrome.test.sendScriptResult(
            taskOrigins.map(entry => `${entry.origin}=${entry.grantedBy}`)
                .join(','));
      } catch (error) {
        chrome.test.sendScriptResult('error:' + (error.message || error));
      }
    })();
  )");

  EXPECT_EQ("https://agent-ok.example=agent", result);
  // Global user prefs were never mutated by the agent API.
  EXPECT_TRUE(agents::prefs::GetAlwaysAllowedOrigins(prefs).empty());
  EXPECT_THAT(agents::prefs::GetAlwaysDisallowedOrigins(prefs),
              testing::ElementsAre(
                  url::Origin::Create(GURL("https://user-blocked.example"))));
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
  EXPECT_EQ(
      "Agents are not available.",
      CallAgentFunction(extension->id(), "startTask", "'c1', {title: 'Task'}"));
  EXPECT_EQ(
      "Agents are not available.",
      CallAgentFunction(extension->id(), "setTaskPermissions", "'c1', {}"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "getOriginSettings", ""));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "setOriginSettings", "{}"));
  EXPECT_EQ(
      "Agents are not available.",
      CallAgentFunction(extension->id(), "getTaskAllowedOrigins", "'c1'"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "respondToNavigationReview",
                              "'req-1', 'allow'"));
  EXPECT_EQ(
      "Agents are not available.",
      CallAgentFunction(extension->id(), "queryTaskPermissions", "'c1', {}"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "stopTask", "'c1'"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "setTabStates", "'c1', []"));
  EXPECT_EQ(
      "Agents are not available.",
      CallAgentFunction(extension->id(), "attachSession", "'session-1', 'c1'"));
  EXPECT_EQ(
      "Agents are not available.",
      CallAgentFunction(extension->id(), "action.setFlyout", "'flyout.html'"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "action.setBadge",
                              "{type: 'working'}"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "action.clearBadge", ""));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "notifications.deliver",
                              "{title: 'Done'}"));
  EXPECT_EQ(
      "Agents are not available.",
      CallAgentFunction(extension->id(), "notifications.getDelivered", ""));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "notifications.removeDelivered",
                              "['n1']"));
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "createPane",
                              "{url: 'panel.html', mode: 'hidden'}"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "createPaneFromTab",
                              "1, {targetTabs: [2]}"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "bindToTabs", "'p1', []"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "showAsTab", "'p1'"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "showAsPip", "'p1'"));
  EXPECT_EQ(
      "Agents are not available.",
      CallAgentFunction(extension->id(), "setPaneConversation", "'p1', 'c1'"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "getPanes", ""));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "getCurrentPane", ""));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "closePane", "'p1'"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "panes.createPane",
                              "{url: 'panel.html', mode: 'hidden'}"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "panes.createPaneFromTab",
                              "1, {targetTabs: [2]}"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "panes.bindToTabs", "'p1', []"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "panes.showAsTab", "'p1'"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "panes.showAsPip", "'p1'"));
  EXPECT_EQ(
      "Agents are not available.",
      CallAgentFunction(extension->id(), "panes.setPaneTask", "'p1', 'c1'"));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "panes.getPanes", ""));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "panes.getCurrentPane", ""));
  EXPECT_EQ("Agents are not available.",
            CallAgentFunction(extension->id(), "panes.closePane", "'p1'"));
#endif  // !BUILDFLAG(IS_ANDROID)
}

// Tests `chrome.agent.action` end to end: `setFlyout`, `setBadge`,
// `clearBadge`, validation, and `onEntryPointAction` delivery with user
// gesture.
IN_PROC_BROWSER_TEST_F(AgentApiTest, AgentActionSubNamespaceBehavior) {
  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "Agent Action Test",
    "manifest_version": 3,
    "version": "0.1",
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.html"), "<!doctype html>");
  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  // Coexistence with legacy flat methods.
  EXPECT_EQ(
      true,
      ExecuteScriptInBackgroundPage(
          extension->id(),
          "chrome.test.sendScriptResult("
          "typeof chrome.agent.setConversations === 'function' && "
          "typeof chrome.agent.action === 'object' && "
          "typeof chrome.agent.action.onEntryPointAction?.addListener === "
          "'function');"));

  // setFlyout sets a resolved extension URL, rejects external URLs, and clears
  // on empty string.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "action.setFlyout",
                                    "'flyout.html'"));
  EXPECT_EQ(extension->GetResourceURL("flyout.html"),
            service->GetAgent(extension->id())->flyout_url);
  EXPECT_EQ("Flyout path must be an extension-relative resource path.",
            CallAgentFunction(extension->id(), "action.setFlyout",
                              "'https://evil.example/flyout.html'"));
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "action.setFlyout", "''"));
  EXPECT_TRUE(service->GetAgent(extension->id())->flyout_url.is_empty());

  // setBadge validates count and tooltip, ignores count on "working", and
  // clearBadge resets badge state.
  EXPECT_EQ("Badge count must be positive.",
            CallAgentFunction(extension->id(), "action.setBadge",
                              "{type: 'done', count: 0}"));
  EXPECT_EQ("ok", CallAgentFunction(
                      extension->id(), "action.setBadge",
                      "{type: 'needs_attention', count: 2, tooltip: 'Ready'}"));
  ASSERT_TRUE(service->GetAgent(extension->id())->badge.has_value());
  EXPECT_EQ(Agent::Badge::Type::kNeedsAttention,
            service->GetAgent(extension->id())->badge->type);
  EXPECT_EQ(2, service->GetAgent(extension->id())->badge->count);
  EXPECT_EQ(u"Ready", service->GetAgent(extension->id())->badge->tooltip);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "action.setBadge",
                                    "{type: 'working', count: 5}"));
  EXPECT_FALSE(service->GetAgent(extension->id())->badge->count.has_value());

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "action.clearBadge", ""));
  EXPECT_FALSE(service->GetAgent(extension->id())->badge.has_value());

  // onEntryPointAction dispatches windowId, type, and optional tabId with a
  // user gesture, and `chat_about_tab` grants pending co-browse authorization
  // for a real HTTP(S) tab on desktop.
#if !BUILDFLAG(IS_ANDROID)
  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* target_rfh =
      NavigateToURLInNewTab(embedded_test_server()->GetURL("/empty.html"));
  ASSERT_NE(nullptr, target_rfh);
  const TabInfo target_tab =
      GetTabInfo(content::WebContents::FromRenderFrameHost(target_rfh));
  ASSERT_NE(api::tabs::TAB_ID_NONE, target_tab.id);
  service->SetAutoApprovePermissions(false);
  ASSERT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Chat', status: 'ongoing', lastActivityTime: 1000}
  ])"));
  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(
          extension->id(), "queryTaskPermissions",
          base::StringPrintf("'c1', {allowedReadTabs: [%d]}", target_tab.id)),
      /*expected_granted=*/{},
      /*expected_not_granted=*/{.read_tabs = {target_tab.id}});
#else
  const TabInfo target_tab = OpenTab();
  ASSERT_NE(api::tabs::TAB_ID_NONE, target_tab.id);
#endif  // !BUILDFLAG(IS_ANDROID)

  EXPECT_EQ("registered", ExecuteScriptInBackgroundPage(extension->id(), R"(
    globalThis.entryPointActionPromise = new Promise((resolve) => {
      chrome.agent.action.onEntryPointAction.addListener((action) => {
        const gesture = chrome.test.isProcessingUserGesture();
        resolve(`${action.type}:${action.windowId}:${action.tabId}:${gesture}`);
      });
    });
    chrome.test.sendScriptResult('registered');
  )"));
  ASSERT_TRUE(service->NotifyEntryPointAction(
      extension->id(),
      {.type = AgentService::EntryPointAction::Type::kChatAboutTab,
       .window_id = 7,
       .tab_id = target_tab.id}));
  EXPECT_EQ(base::StringPrintf("chat_about_tab:7:%d:true", target_tab.id),
            ExecuteScriptInBackgroundPage(
                extension->id(),
                "globalThis.entryPointActionPromise.then("
                "  (v) => chrome.test.sendScriptResult(v));"));

#if !BUILDFLAG(IS_ANDROID)
  // Opening a co-browse pane without a user gesture consumes the pending
  // authorization recorded by `OnEntryPointAction()`.
  EXPECT_EQ("ok", ExecuteScriptInBackgroundPage(
                      extension->id(), base::StringPrintf(R"(
                  setTimeout(async () => {
                    try {
                      if (chrome.test.isProcessingUserGesture()) {
                        throw new Error('Unexpected user gesture');
                      }
                      await chrome.agent.createPane({
                        url: 'panel.html',
                        mode: 'cobrowse',
                        targetTabs: [%d],
                        conversationId: 'c1',
                      });
                      chrome.test.sendScriptResult('ok');
                    } catch (e) {
                      chrome.test.sendScriptResult('error:' + (e.message || e));
                    }
                  }, 0);
                )",
                                                          target_tab.id)));
  ExpectQueryTaskPermissionsResult(
      CallAgentFunctionForResult(
          extension->id(), "queryTaskPermissions",
          base::StringPrintf("'c1', {allowedReadTabs: [%d]}", target_tab.id)),
      /*expected_granted=*/{.read_tabs = {target_tab.id}},
      /*expected_not_granted=*/{});
#endif  // !BUILDFLAG(IS_ANDROID)
}

// Tests `chrome.agent.notifications` end to end: `deliver` (minted ID and
// explicit ID upsert), `getDelivered`, `removeDelivered` (with IDs and omitted
// IDs), `onClicked`, and `onDismissed` (including user gesture state).
IN_PROC_BROWSER_TEST_F(AgentApiTest, AgentNotificationsSubNamespaceBehavior) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  ASSERT_NE(nullptr, service->GetNotificationManager());

  const base::Value delivery_result =
      ExecuteScriptInBackgroundPage(extension->id(), R"(
            (async () => {
              try {
                // Coexistence with legacy flat APIs.
                if (typeof chrome.agent.setConversations !== 'function' ||
                    typeof chrome.agent.notifications.deliver !== 'function') {
                  throw new Error('Expected coexistence');
                }

                // Deliver with minted ID and with explicit ID + upsert.
                const mintedId = await chrome.agent.notifications.deliver({
                  title: 'Minted',
                  body: 'First body',
                  type: 'needs_attention',
                });
                if (!mintedId) {
                  throw new Error('Expected minted ID');
                }
                const explicitId = await chrome.agent.notifications.deliver({
                  id: 'n-fixed',
                  title: 'Initial',
                  type: 'done',
                });
                if (explicitId !== 'n-fixed') {
                  throw new Error('Unexpected explicitId: ' + explicitId);
                }
                await chrome.agent.notifications.deliver({
                  id: 'n-fixed',
                  title: 'Updated',
                  type: 'error',
                });

                const list = await chrome.agent.notifications.getDelivered();
                if (list.length !== 2 || list[0].id !== mintedId ||
                    list[1].id !== 'n-fixed' ||
                    list[1].content.title !== 'Updated' ||
                    list[1].content.type !== 'error') {
                  throw new Error('Unexpected list: ' + JSON.stringify(list));
                }

                await chrome.agent.notifications.removeDelivered([mintedId]);
                const afterOne =
                    await chrome.agent.notifications.getDelivered();
                if (afterOne.length !== 1 || afterOne[0].id !== 'n-fixed') {
                  throw new Error('Unexpected afterOne: ' +
                                  JSON.stringify(afterOne));
                }

                // Omitting `ids` removes all delivered notifications.
                await chrome.agent.notifications.deliver({
                  id: 'n-extra',
                  title: 'Extra',
                });
                await chrome.agent.notifications.removeDelivered();
                const afterAll =
                    await chrome.agent.notifications.getDelivered();
                if (afterAll.length !== 0) {
                  throw new Error('Expected empty after removeDelivered(): ' +
                                  JSON.stringify(afterAll));
                }

                // Re-deliver for click/dismiss event verification below.
                await chrome.agent.notifications.deliver({
                  id: 'n-fixed',
                  title: 'Updated',
                  type: 'error',
                });

                chrome.test.sendScriptResult('ok');
              } catch (error) {
                chrome.test.sendScriptResult('error:' + (error.message || error));
              }
            })();
          )");
  EXPECT_EQ("ok", delivery_result);

  // Verify onClicked and onDismissed event dispatch and user gesture state.
  EXPECT_EQ("registered", ExecuteScriptInBackgroundPage(extension->id(), R"(
    globalThis.notifEvents = new Promise((resolve) => {
      const seen = [];
      chrome.agent.notifications.onClicked.addListener((id) => {
        seen.push(`click:${id}:${chrome.test.isProcessingUserGesture()}`);
        if (seen.length === 2) resolve(seen.join(','));
      });
      chrome.agent.notifications.onDismissed.addListener((id) => {
        seen.push(`dismiss:${id}:${chrome.test.isProcessingUserGesture()}`);
        if (seen.length === 2) resolve(seen.join(','));
      });
    });
    chrome.test.sendScriptResult('registered');
  )"));
  ASSERT_TRUE(service->GetNotificationManager()->ClickNotification(
      extension->id(), "n-fixed"));
  ASSERT_TRUE(service->GetNotificationManager()->DismissNotification(
      extension->id(), "n-fixed"));
  EXPECT_EQ("click:n-fixed:true,dismiss:n-fixed:false",
            ExecuteScriptInBackgroundPage(
                extension->id(),
                "globalThis.notifEvents.then("
                "  (v) => chrome.test.sendScriptResult(v));"));
  EXPECT_TRUE(
      service->GetNotificationManager()->GetDelivered(extension->id()).empty());
}

#if !BUILDFLAG(IS_ANDROID)
// Tests that `chrome.agent.panes` coexists with legacy flat `chrome.agent`
// methods, drives `AgentPaneManager` end to end (create, getCurrentPane,
// setPaneTask, bindToTabs, showAsTab, showAsPip, getPanes, createPaneFromTab,
// closePane), and dispatches `chrome.agent.panes.onPanePresentationChanged`.
IN_PROC_BROWSER_TEST_F(AgentApiTest, AgentPanesSubNamespaceLifecycle) {
  const TabInfo base_tab = OpenTab();
  const TabInfo second_tab = OpenTab();

  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "Agent Panes SubNamespace Test",
    "manifest_version": 3,
    "version": "0.1",
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.html"),
                     "<!doctype html><script src=\"panel.js\"></script>");
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.js"), R"(
    chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
      if (msg && msg.type === 'get_current_pane') {
        chrome.agent.panes.getCurrentPane().then((pane) => {
          sendResponse({pane});
        });
        return true;
      }
    });
    chrome.runtime.sendMessage({type: 'panel_ready'});
  )");
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), R"(
    const readyResolvers = [];
    const queuedChanges = [];
    const changeWaiters = [];
    const queuedLegacyChanges = [];
    const legacyChangeWaiters = [];
    chrome.runtime.onMessage.addListener((msg) => {
      if (msg && msg.type === 'panel_ready' && readyResolvers.length > 0) {
        readyResolvers.shift()();
      }
    });
    chrome.agent.panes.onPanePresentationChanged.addListener((change) => {
      if (changeWaiters.length > 0) {
        changeWaiters.shift()(change);
      } else {
        queuedChanges.push(change);
      }
    });
    chrome.agent.onPanePresentationChanged.addListener((change) => {
      if (legacyChangeWaiters.length > 0) {
        legacyChangeWaiters.shift()(change);
      } else {
        queuedLegacyChanges.push(change);
      }
    });
    globalThis.waitForPanelReady = () =>
      new Promise((resolve) => readyResolvers.push(resolve));
    globalThis.nextChange = () => {
      if (queuedChanges.length > 0) {
        return Promise.resolve(queuedChanges.shift());
      }
      return new Promise((resolve) => changeWaiters.push(resolve));
    };
    globalThis.nextLegacyChange = () => {
      if (queuedLegacyChanges.length > 0) {
        return Promise.resolve(queuedLegacyChanges.shift());
      }
      return new Promise((resolve) => legacyChangeWaiters.push(resolve));
    };
  )");

  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  const std::string script = base::StringPrintf(
      R"(
        (async () => {
          try {
            if (typeof chrome.agent.createPane !== 'function' ||
                typeof chrome.agent.panes.createPane !== 'function') {
              throw new Error('Expected legacy and namespaced APIs to coexist');
            }

            if ((await chrome.agent.panes.getCurrentPane()) !== null) {
              throw new Error('Expected null from service worker');
            }

            await chrome.agent.setConversations([
              {
                id: 'task-1',
                title: 'Task 1',
                status: 'ongoing',
                lastActivityTime: 1000,
              },
              {
                id: 'task-2',
                title: 'Task 2',
                status: 'ongoing',
                lastActivityTime: 2000,
              },
            ]);

            const readyPromise = waitForPanelReady();
            const created = await chrome.agent.panes.createPane({
              url: 'panel.html',
              mode: 'cobrowse',
              targetTabs: [%d],
              taskId: 'task-1',
            });
            if (created.mode !== 'cobrowse' ||
                created.targetTabs.length !== 1 ||
                created.targetTabs[0] !== %d ||
                created.taskId !== 'task-1') {
              throw new Error('Unexpected created pane: ' +
                              JSON.stringify(created));
            }
            await readyPromise;

            // Inside the pane document, getCurrentPane() resolves to itself.
            const reply = await chrome.runtime.sendMessage(
                {type: 'get_current_pane'});
            if (!reply.pane || reply.pane.paneId !== created.paneId ||
                reply.pane.taskId !== 'task-1') {
              throw new Error('Unexpected getCurrentPane: ' +
                              JSON.stringify(reply));
            }

            // setPaneTask updates and clears taskId.
            const relinked =
                await chrome.agent.panes.setPaneTask(created.paneId, 'task-2');
            if (relinked.taskId !== 'task-2') {
              throw new Error('Expected task-2: ' + JSON.stringify(relinked));
            }
            const filtered =
                await chrome.agent.panes.getPanes({taskId: 'task-2'});
            if (filtered.length !== 1 ||
                filtered[0].paneId !== created.paneId) {
              throw new Error('Unexpected getPanes(taskId): ' +
                              JSON.stringify(filtered));
            }
            const cleared =
                await chrome.agent.panes.setPaneTask(created.paneId);
            if (cleared.taskId !== undefined) {
              throw new Error('Expected cleared taskId: ' +
                              JSON.stringify(cleared));
            }

            // bindToTabs([]) transitions cobrowse -> hidden and fires both the
            // namespaced and legacy presentation-changed events.
            const hiddenChangePromise = nextChange();
            const hiddenLegacyChangePromise = nextLegacyChange();
            const hidden =
                await chrome.agent.panes.bindToTabs(created.paneId, []);
            const hiddenChange = await hiddenChangePromise;
            const hiddenLegacyChange = await hiddenLegacyChangePromise;
            if (hidden.mode !== 'hidden' ||
                hiddenChange.paneId !== created.paneId ||
                hiddenChange.previousMode !== 'cobrowse' ||
                hiddenChange.newMode !== 'hidden' ||
                hiddenChange.reason !== 'api' ||
                hiddenLegacyChange.paneId !== created.paneId ||
                hiddenLegacyChange.newMode !== 'hidden') {
              throw new Error('Unexpected hidden transition: ' +
                              JSON.stringify({
                                hidden,
                                hiddenChange,
                                hiddenLegacyChange,
                              }));
            }

            // showAsTab promotes hidden -> tab, then showAsPip pops out.
            const tabChangePromise = nextChange();
            const asTab = await chrome.agent.panes.showAsTab(created.paneId);
            const tabChange = await tabChangePromise;
            if (asTab.mode !== 'tab' || typeof asTab.tabId !== 'number' ||
                tabChange.newMode !== 'tab') {
              throw new Error('Unexpected showAsTab: ' +
                              JSON.stringify({asTab, tabChange}));
            }

            const pipChangePromise = nextChange();
            const asPip = await chrome.agent.panes.showAsPip(
                created.paneId, {bounds: {width: 420, height: 600}});
            const pipChange = await pipChangePromise;
            if (asPip.mode !== 'pip' || pipChange.newMode !== 'pip') {
              throw new Error('Unexpected showAsPip: ' +
                              JSON.stringify({asPip, pipChange}));
            }

            // closePane closes and emits closed change event.
            const closeChangePromise = nextChange();
            await chrome.agent.panes.closePane(created.paneId);
            const closeChange = await closeChangePromise;
            if (closeChange.paneId !== created.paneId ||
                closeChange.newMode !== 'closed') {
              throw new Error('Unexpected closeChange: ' +
                              JSON.stringify(closeChange));
            }

            // createPaneFromTab claims an existing same-origin tab.
            const claimReadyPromise = waitForPanelReady();
            const extTab = await chrome.tabs.create({
              url: chrome.runtime.getURL('panel.html'),
              active: false,
            });
            await claimReadyPromise;
            const claimed = await chrome.agent.panes.createPaneFromTab(
                extTab.id, {targetTabs: [%d], taskId: 'task-1'});
            if (claimed.mode !== 'cobrowse' ||
                claimed.targetTabs.length !== 1 ||
                claimed.targetTabs[0] !== %d ||
                claimed.taskId !== 'task-1') {
              throw new Error('Unexpected claimed pane: ' +
                              JSON.stringify(claimed));
            }
            await chrome.agent.panes.closePane(claimed.paneId);

            // Validation paths and tab-mode creation.
            const expectReject = async (fn, label) => {
              let rejected = false;
              try {
                await fn();
              } catch (e) {
                rejected = true;
              }
              if (!rejected) {
                throw new Error('Expected rejection for: ' + label);
              }
            };
            await expectReject(
                () => chrome.agent.panes.createPane({
                  url: 'panel.html',
                  mode: 'pip',
                  pipBounds: {width: 0, height: 100},
                }),
                'non-positive pipBounds');
            await expectReject(
                () => chrome.agent.panes.createPane({
                  url: 'panel.html',
                  mode: 'pip',
                  pipBounds: {width: 200, height: 200, left: 10},
                }),
                'incomplete pipBounds origin');
            await expectReject(
                () => chrome.agent.panes.createPane({
                  url: 'panel.html',
                  mode: 'hidden',
                  taskId: '',
                }),
                'empty taskId');
            await expectReject(
                () => chrome.agent.panes.createPane({
                  url: 'panel.html',
                  mode: 'hidden',
                  taskId: 'unknown-task',
                }),
                'unknown taskId');

            const unknownTabPanes =
                await chrome.agent.panes.getPanes({targetTab: 999999});
            if (unknownTabPanes.length !== 0) {
              throw new Error('Expected [] for unknown targetTab: ' +
                              JSON.stringify(unknownTabPanes));
            }

            const tabReadyPromise = waitForPanelReady();
            const tabPane = await chrome.agent.panes.createPane({
              url: 'panel.html',
              mode: 'tab',
              active: false,
            });
            await tabReadyPromise;
            if (tabPane.mode !== 'tab' || typeof tabPane.tabId !== 'number') {
              throw new Error('Unexpected tab-mode pane: ' +
                              JSON.stringify(tabPane));
            }
            await expectReject(
                () => chrome.agent.panes.setPaneTask(tabPane.paneId, ''),
                'setPaneTask empty taskId');
            await expectReject(
                () => chrome.agent.panes.setPaneTask(
                    tabPane.paneId, 'unknown-task'),
                'setPaneTask unknown taskId');
            await expectReject(
                () => chrome.agent.panes.showAsPip(
                    tabPane.paneId, {bounds: {width: -1, height: 100}}),
                'showAsPip invalid bounds');
            await chrome.agent.panes.closePane(tabPane.paneId);

            chrome.test.sendScriptResult('ok');
          } catch (error) {
            chrome.test.sendScriptResult('error:' + (error.message || error));
          }
        })();
      )",
      base_tab.id, base_tab.id, second_tab.id, second_tab.id);

  EXPECT_EQ("ok", ExecuteScriptInBackgroundPage(extension->id(), script));
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
// Tests `chrome.agent.headlessTabs` end-to-end: create, get, query,
// invisibility from `chrome.tabs`, cross-agent isolation, `toTab` (defaults,
// explicit `windowId`, invalid windows, and user gesture), `adoptFromTab`,
// `close`, `tasks.stopTask` auto-cleanup, and lifecycle events (`onCreated`,
// `onUpdated`, and `onRemoved`).
IN_PROC_BROWSER_TEST_F(AgentApiTest, AgentHeadlessTabsLifecycleAndIsolation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL updated_url = embedded_test_server()->GetURL("/title2.html");

  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  // Load a second agent to verify strict cross-agent isolation.
  TestExtensionDir other_dir;
  other_dir.WriteManifest(R"({
    "name": "Other Headless Agent",
    "version": "1.0",
    "manifest_version": 3,
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  other_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
  const Extension* other = LoadExtension(other_dir.UnpackedPath());
  ASSERT_TRUE(other);

  // Start a standalone task on `extension` via `chrome.agent.tasks`.
  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(true);
  base::Value started = CallAgentFunctionForResult(
      extension->id(), "tasks.startTask", "'t1', {title: 'Task 1'}");
  ASSERT_TRUE(started.is_dict()) << started;
  const std::string* start_status = started.GetDict().FindString("status");
  ASSERT_TRUE(start_status);
  EXPECT_EQ("started", *start_status);

  // Listen for headless tab lifecycle events and a user-gestured entry-point
  // action used to verify `toTab()` with `active: true` / `unmute: true`.
  ASSERT_EQ(
      "listening",
      ExecuteScriptInBackgroundPage(
          extension->id(),
          "chrome.agent.headlessTabs.onCreated.addListener(tab => {"
          "  chrome.test.sendMessage('created:' + tab.taskId + ':' + tab.id);"
          "});"
          "chrome.agent.headlessTabs.onUpdated.addListener((id, tab) => {"
          "  if (tab.title === 'Title Of Awesomeness') {"
          "    chrome.test.sendMessage("
          "        'updated:' + id + ':' + tab.url + ':' + tab.title);"
          "  }"
          "});"
          "chrome.agent.headlessTabs.onRemoved.addListener((id, reason) => {"
          "  chrome.test.sendMessage('removed:' + reason + ':' + id);"
          "});"
          "self.pendingGesturePromote = null;"
          "chrome.agent.action.onEntryPointAction.addListener(async () => {"
          "  if (!self.pendingGesturePromote) {"
          "    return;"
          "  }"
          "  const {id, windowId} = self.pendingGesturePromote;"
          "  self.pendingGesturePromote = null;"
          "  try {"
          "    const res = await chrome.agent.headlessTabs.toTab("
          "        id, {windowId, active: true, unmute: true});"
          "    chrome.test.sendMessage("
          "        'promoted_gesture:' + res.tabId + ':' + res.windowId);"
          "  } catch (e) {"
          "    chrome.test.sendMessage('promoted_gesture_err:' + e.message);"
          "  }"
          "});"
          "chrome.test.sendScriptResult('listening');"));

  // Creating a headless tab requires an active task.
  EXPECT_EQ("Active task not found.",
            CallAgentFunction(extension->id(), "headlessTabs.create",
                              "'missing-task'"));

  // Create a headless tab owned by 't1' and verify onCreated fires.
  int htab_id = -1;
  std::string navigable_id;
  {
    ExtensionTestMessageListener created_listener;
    base::Value created = CallAgentFunctionForResult(
        extension->id(), "headlessTabs.create", "'t1'");
    ASSERT_TRUE(created.is_dict()) << created;
    ASSERT_TRUE(created.GetDict().FindInt("id").has_value());
    htab_id = *created.GetDict().FindInt("id");
    EXPECT_GT(htab_id, 0);
    const std::string* nav = created.GetDict().FindString("navigableId");
    ASSERT_TRUE(nav && !nav->empty());
    navigable_id = *nav;
    EXPECT_EQ("t1", *created.GetDict().FindString("taskId"));
    EXPECT_EQ("about:blank", *created.GetDict().FindString("url"));
    ASSERT_TRUE(created_listener.WaitUntilSatisfied());
    EXPECT_EQ(base::StringPrintf("created:t1:%d", htab_id),
              created_listener.message());
  }

  // Navigating the headless tab delivers `onUpdated` to the extension.
  {
    ExtensionTestMessageListener updated_listener(
        base::StringPrintf("updated:%d:%s:Title Of Awesomeness", htab_id,
                           updated_url.spec().c_str()));
    agents::AgentHeadlessTabManager* manager = service->GetHeadlessTabManager();
    ASSERT_NE(nullptr, manager);
    content::WebContents* hwc = manager->GetWebContents(htab_id);
    ASSERT_NE(nullptr, hwc);
    ASSERT_TRUE(content::NavigateToURL(hwc, updated_url));
    EXPECT_TRUE(updated_listener.WaitUntilSatisfied());
  }

  // get() and query() return the headless tab for the owning agent only.
  base::Value fetched = CallAgentFunctionForResult(
      extension->id(), "headlessTabs.get", base::NumberToString(htab_id));
  ASSERT_TRUE(fetched.is_dict()) << fetched;
  EXPECT_EQ(htab_id, *fetched.GetDict().FindInt("id"));

  base::Value queried =
      CallAgentFunctionForResult(extension->id(), "headlessTabs.query", "'t1'");
  ASSERT_TRUE(queried.is_list()) << queried;
  ASSERT_EQ(1u, queried.GetList().size());
  EXPECT_EQ(htab_id, *queried.GetList()[0].GetDict().FindInt("id"));

  // Other agents cannot see, fetch, close, or promote it.
  EXPECT_EQ("Headless tab not found.",
            CallAgentFunction(other->id(), "headlessTabs.get",
                              base::NumberToString(htab_id)));
  EXPECT_EQ("Headless tab not found.",
            CallAgentFunction(other->id(), "headlessTabs.close",
                              base::NumberToString(htab_id)));
  EXPECT_EQ("Headless tab not found.",
            CallAgentFunction(other->id(), "headlessTabs.toTab",
                              base::NumberToString(htab_id)));
  base::Value other_query =
      CallAgentFunctionForResult(other->id(), "headlessTabs.query", "");
  ASSERT_TRUE(other_query.is_list()) << other_query;
  EXPECT_TRUE(other_query.GetList().empty());

  // Headless tabs are invisible to `chrome.tabs.get()`.
  EXPECT_EQ(
      "not_found",
      ExecuteScriptInBackgroundPage(
          extension->id(),
          base::StringPrintf("(async () => {"
                             "  try {"
                             "    await chrome.tabs.get(%d);"
                             "    chrome.test.sendScriptResult('found');"
                             "  } catch (e) {"
                             "    chrome.test.sendScriptResult('not_found');"
                             "  }"
                             "})();",
                             htab_id)));

  // toTab() rejects active:true without a user gesture, and rejects popup and
  // incognito target windows.
  const int first_window_id = ExtensionTabUtil::GetWindowId(browser());
  BrowserWindowInterface* second_window =
      CreateBrowserWindowWithType(BrowserWindowInterface::TYPE_NORMAL);
  const int second_window_id = ExtensionTabUtil::GetWindowId(second_window);
  BrowserWindowInterface* popup_window =
      CreateBrowserWindowWithType(BrowserWindowInterface::TYPE_POPUP);
  const int popup_window_id = ExtensionTabUtil::GetWindowId(popup_window);
  BrowserWindowInterface* incognito_window = CreateIncognitoBrowserWindow();
  const int incognito_window_id =
      ExtensionTabUtil::GetWindowId(incognito_window);

  EXPECT_EQ(
      "Setting active or unmute requires a user gesture.",
      CallAgentFunction(extension->id(), "headlessTabs.toTab",
                        base::StringPrintf("%d, {active: true}", htab_id)));
  EXPECT_EQ(base::StringPrintf("Window not found: %d.", popup_window_id),
            CallAgentFunction(extension->id(), "headlessTabs.toTab",
                              base::StringPrintf("%d, {windowId: %d}", htab_id,
                                                 popup_window_id)));
  EXPECT_EQ(base::StringPrintf("Window not found: %d.", incognito_window_id),
            CallAgentFunction(extension->id(), "headlessTabs.toTab",
                              base::StringPrintf("%d, {windowId: %d}", htab_id,
                                                 incognito_window_id)));

  // toTab() succeeds with defaults (active:false, unmute:false), preserving
  // tabId and firing onRemoved('promoted').
  int default_window_id = -1;
  {
    ExtensionTestMessageListener removed_listener(
        base::StringPrintf("removed:promoted:%d", htab_id));
    base::Value promoted = CallAgentFunctionForResult(
        extension->id(), "headlessTabs.toTab", base::NumberToString(htab_id));
    ASSERT_TRUE(promoted.is_dict()) << promoted;
    EXPECT_EQ(htab_id, *promoted.GetDict().FindInt("tabId"));
    ASSERT_TRUE(promoted.GetDict().FindInt("windowId").has_value());
    default_window_id = *promoted.GetDict().FindInt("windowId");
    EXPECT_GT(default_window_id, 0);
    EXPECT_TRUE(removed_listener.WaitUntilSatisfied());
  }

  // Promoted tab is now visible to `chrome.tabs.get()`, inactive, and muted.
  EXPECT_EQ("found",
            ExecuteScriptInBackgroundPage(
                extension->id(),
                base::StringPrintf(
                    "(async () => {"
                    "  try {"
                    "    const t = await chrome.tabs.get(%d);"
                    "    chrome.test.sendScriptResult("
                    "        t.id === %d && !t.active && t.mutedInfo.muted"
                    "            ? 'found' : 'bad');"
                    "  } catch (e) {"
                    "    chrome.test.sendScriptResult('not_found');"
                    "  }"
                    "})();",
                    htab_id, htab_id)));

  // adoptFromTab() moves the promoted tab back into headless ownership while
  // preserving id and navigableId.
  {
    ExtensionTestMessageListener adopted_listener(
        base::StringPrintf("created:t1:%d", htab_id));
    base::Value adopted =
        CallAgentFunctionForResult(extension->id(), "headlessTabs.adoptFromTab",
                                   base::StringPrintf("'t1', %d", htab_id));
    ASSERT_TRUE(adopted.is_dict()) << adopted;
    EXPECT_EQ(htab_id, *adopted.GetDict().FindInt("id"));
    EXPECT_EQ(navigable_id, *adopted.GetDict().FindString("navigableId"));
    EXPECT_TRUE(adopted_listener.WaitUntilSatisfied());
  }

  // With a user gesture and an explicit normal `windowId` (the other normal
  // window), toTab() activates and unmutes the promoted tab in that window.
  const int target_window_id =
      default_window_id == first_window_id ? second_window_id : first_window_id;
  {
    ASSERT_EQ("armed",
              ExecuteScriptInBackgroundPage(
                  extension->id(),
                  base::StringPrintf(
                      "self.pendingGesturePromote = {id: %d, windowId: %d};"
                      "chrome.test.sendScriptResult('armed');",
                      htab_id, target_window_id)));
    ExtensionTestMessageListener promoted_listener(base::StringPrintf(
        "promoted_gesture:%d:%d", htab_id, target_window_id));
    ExtensionTestMessageListener removed_listener(
        base::StringPrintf("removed:promoted:%d", htab_id));
    ASSERT_TRUE(service->NotifyEntryPointAction(
        extension->id(), {.type = AgentService::EntryPointAction::Type::kClick,
                          .window_id = target_window_id}));
    EXPECT_TRUE(promoted_listener.WaitUntilSatisfied());
    EXPECT_TRUE(removed_listener.WaitUntilSatisfied());
  }
  EXPECT_EQ("ok",
            ExecuteScriptInBackgroundPage(
                extension->id(),
                base::StringPrintf(
                    "(async () => {"
                    "  const t = await chrome.tabs.get(%d);"
                    "  chrome.test.sendScriptResult("
                    "      t.windowId === %d && t.active && !t.mutedInfo.muted"
                    "          ? 'ok' : JSON.stringify(t));"
                    "})();",
                    htab_id, target_window_id)));

  // close() destroys a headless tab and fires onRemoved('closed').
  base::Value to_close = CallAgentFunctionForResult(
      extension->id(), "headlessTabs.create", "'t1'");
  ASSERT_TRUE(to_close.is_dict()) << to_close;
  const int to_close_id = *to_close.GetDict().FindInt("id");
  {
    ExtensionTestMessageListener closed_listener(
        base::StringPrintf("removed:closed:%d", to_close_id));
    EXPECT_EQ("ok", CallAgentFunction(extension->id(), "headlessTabs.close",
                                      base::NumberToString(to_close_id)));
    EXPECT_TRUE(closed_listener.WaitUntilSatisfied());
  }

  // Creating another headless tab and calling tasks.stopTask() erases the
  // standalone task conversation and auto-closes the headless tab.
  base::Value second = CallAgentFunctionForResult(
      extension->id(), "headlessTabs.create", "'t1'");
  ASSERT_TRUE(second.is_dict()) << second;
  const int second_id = *second.GetDict().FindInt("id");
  {
    ExtensionTestMessageListener stop_removed_listener(
        base::StringPrintf("removed:closed:%d", second_id));
    ASSERT_EQ("ok",
              CallAgentFunction(extension->id(), "tasks.stopTask", "'t1'"));
    EXPECT_TRUE(stop_removed_listener.WaitUntilSatisfied());
  }
  const Agent* agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_TRUE(agent->conversations.empty());
  EXPECT_EQ("Headless tab not found.",
            CallAgentFunction(extension->id(), "headlessTabs.get",
                              base::NumberToString(second_id)));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Tests that `chrome.agent.tasks` is exposed alongside legacy flat
// `chrome.agent` methods and core lifecycle/permissions APIs work end to end
// without requiring `setConversations()`.
IN_PROC_BROWSER_TEST_F(AgentApiTest, AgentTasksSubNamespaceAvailable) {
  const Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ(
      true,
      ExecuteScriptInBackgroundPage(
          extension->id(),
          "chrome.test.sendScriptResult("
          "typeof chrome.agent.startTask === 'function' && "
          "typeof chrome.agent.tasks === 'object' && "
          "typeof chrome.agent.tasks.onTaskStopped?.addListener === "
          "'function' && "
          "typeof chrome.agent.tasks.onTaskPermissionsChanged?.addListener === "
          "'function' && "
          "typeof chrome.agent.tasks.onNavigationReviewRequested?.addListener "
          "=== 'function');"));

  const int tab_id = ExtensionTabUtil::GetTabId(GetActiveWebContents());
  ASSERT_GT(tab_id, 0);

  // Preflight query works before startTask() and matches startTask()'s
  // granted-origin model (enterprise/trusted origins -> "granted", unlisted
  // non-disallowed origins -> "needs_chrome_grant", uppercase/default-port
  // canonicalized; unknown tabs & disallowed origins -> "blocked").
  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetEnterprisePolicyAllowedOriginsForTesting(
      {url::Origin::Create(GURL("https://corp.example"))});
  agents::prefs::AddAlwaysAllowedOrigin(
      profile()->GetPrefs(),
      url::Origin::Create(GURL("https://unrequested.example")));
  agents::prefs::AddAlwaysDisallowedOrigin(
      profile()->GetPrefs(),
      url::Origin::Create(GURL("https://blocked.example")));
  base::Value preflight = CallAgentFunctionForResult(
      extension->id(), "tasks.queryTaskPermissions",
      base::StringPrintf(
          "'t1', {allowedReadTabs: [%d, 999999], allowedWriteTabs: [%d], "
          "allowedOrigins: ['https://Allowed.Example:443', "
          "'https://corp.example', 'https://blocked.example']}",
          tab_id, tab_id));
  ASSERT_TRUE(preflight.is_dict()) << preflight;
  auto expect_string = [](const base::DictValue& dict, std::string_view key,
                          std::string_view expected) {
    const std::string* value = dict.FindString(key);
    ASSERT_NE(nullptr, value) << "missing key " << key;
    EXPECT_EQ(expected, *value);
  };
  const base::ListValue* read_tabs = preflight.GetDict().FindList("readTabs");
  ASSERT_TRUE(read_tabs);
  ASSERT_EQ(2u, read_tabs->size());
  ASSERT_TRUE((*read_tabs)[0].is_dict());
  ASSERT_TRUE((*read_tabs)[1].is_dict());
  ASSERT_NO_FATAL_FAILURE(
      expect_string((*read_tabs)[0].GetDict(), "state", "needs_chrome_grant"));
  ASSERT_NO_FATAL_FAILURE(
      expect_string((*read_tabs)[1].GetDict(), "state", "blocked"));
  const base::ListValue* origins = preflight.GetDict().FindList("origins");
  ASSERT_TRUE(origins);
  ASSERT_EQ(3u, origins->size());
  ASSERT_TRUE((*origins)[0].is_dict());
  ASSERT_TRUE((*origins)[1].is_dict());
  ASSERT_TRUE((*origins)[2].is_dict());
  ASSERT_NO_FATAL_FAILURE(
      expect_string((*origins)[0].GetDict(), "state", "needs_chrome_grant"));
  ASSERT_NO_FATAL_FAILURE(
      expect_string((*origins)[1].GetDict(), "state", "granted"));
  ASSERT_NO_FATAL_FAILURE(
      expect_string((*origins)[2].GetDict(), "state", "blocked"));

  // With auto-approve still OFF, an allowedOrigins-only startTask() succeeds
  // without prompting, omits unrequested allowlisted origins and agent-only
  // origins from `granted.allowedOrigins` (returning only plain origins allowed
  // by both the task and user/enterprise policy), and lists ungranted origins
  // in `notGranted.allowedOrigins`.
  {
    base::Value origins_only = CallAgentFunctionForResult(
        extension->id(), "tasks.startTask",
        "'t0', {title: 'Origins Only', "
        "permissions: {allowedOrigins: ['https://corp.example', "
        "'https://fast.example', 'https://blocked.example']}}");
    ASSERT_TRUE(origins_only.is_dict()) << origins_only;
    ASSERT_NO_FATAL_FAILURE(
        expect_string(origins_only.GetDict(), "status", "started"));
    const base::ListValue* fast_granted =
        origins_only.GetDict().FindListByDottedPath(
            "permissions.granted.allowedOrigins");
    ASSERT_TRUE(fast_granted);
    ASSERT_EQ(1u, fast_granted->size());
    ASSERT_TRUE((*fast_granted)[0].is_string());
    EXPECT_EQ("https://corp.example", (*fast_granted)[0].GetString());
    const base::ListValue* not_granted_origins =
        origins_only.GetDict().FindListByDottedPath(
            "permissions.notGranted.allowedOrigins");
    ASSERT_TRUE(not_granted_origins);
    ASSERT_EQ(2u, not_granted_origins->size());
    EXPECT_EQ("https://blocked.example", (*not_granted_origins)[0].GetString());
    EXPECT_EQ("https://fast.example", (*not_granted_origins)[1].GetString());
    EXPECT_EQ("ok",
              CallAgentFunction(extension->id(), "tasks.stopTask", "'t0'"));
  }

  // Start a task with a tab using auto-approve, without calling
  // setConversations().
  service->SetAutoApprovePermissions(true);
  base::Value started = CallAgentFunctionForResult(
      extension->id(), "tasks.startTask",
      base::StringPrintf(
          "'t1', {title: 'Test Task', description: 'Run checks', "
          "permissions: {allowedWriteTabs: [%d], "
          "allowedOrigins: ['https://Allowed.Example:443', "
          "'https://keep.example']}}",
          tab_id));
  ASSERT_TRUE(started.is_dict()) << started;
  ASSERT_NO_FATAL_FAILURE(
      expect_string(started.GetDict(), "status", "started"));
  const base::ListValue* granted_write = started.GetDict().FindListByDottedPath(
      "permissions.granted.allowedWriteTabs");
  ASSERT_TRUE(granted_write);
  ASSERT_EQ(1u, granted_write->size());
  EXPECT_EQ(tab_id, (*granted_write)[0].GetInt());

  // Duplicate taskId resolves with status "already_active".
  base::Value dup = CallAgentFunctionForResult(
      extension->id(), "tasks.startTask", "'t1', {title: 'Duplicate'}");
  ASSERT_TRUE(dup.is_dict()) << dup;
  ASSERT_NO_FATAL_FAILURE(
      expect_string(dup.GetDict(), "status", "already_active"));

  // attachSession() attaches a registered BiDi session to the active task,
  // and respondToNavigationReview() rejects unknown review IDs cleanly.
  AgentPermissionsManager* permissions_manager =
      service->GetPermissionsManager(extension->id());
  ASSERT_NE(nullptr, permissions_manager);
  ASSERT_TRUE(permissions_manager->RegisterSession("v4-session-1"));
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "tasks.attachSession",
                                    "'v4-session-1', 't1'"));
  EXPECT_EQ("Failed to attach session: v4-session-1.",
            CallAgentFunction(extension->id(), "tasks.attachSession",
                              "'v4-session-1', 't1'"));
  EXPECT_EQ(
      "No pending navigation review with id: missing-req.",
      CallAgentFunction(extension->id(), "tasks.respondToNavigationReview",
                        "'missing-req', 'allow'"));

  // getTasks() and getTaskPermissions() reflect the active task.
  base::Value tasks =
      CallAgentFunctionForResult(extension->id(), "tasks.getTasks", "");
  ASSERT_TRUE(tasks.is_list()) << tasks;
  ASSERT_EQ(1u, tasks.GetList().size());
  ASSERT_TRUE(tasks.GetList()[0].is_dict());
  ASSERT_NO_FATAL_FAILURE(
      expect_string(tasks.GetList()[0].GetDict(), "taskId", "t1"));
  ASSERT_NO_FATAL_FAILURE(
      expect_string(tasks.GetList()[0].GetDict(), "title", "Test Task"));

  base::Value live_perms = CallAgentFunctionForResult(
      extension->id(), "tasks.getTaskPermissions", "'t1'");
  ASSERT_TRUE(live_perms.is_dict()) << live_perms;
  const base::ListValue* live_write =
      live_perms.GetDict().FindList("allowedWriteTabs");
  ASSERT_TRUE(live_write);
  ASSERT_EQ(1u, live_write->size());
  EXPECT_EQ(tab_id, (*live_write)[0].GetInt());

  // setTaskPermissions() applies additive/subtractive deltas (removing
  // `allowed.example`, adding `extra.example`, and preserving `keep.example`
  // which appears in both add and remove).
  base::Value updated = CallAgentFunctionForResult(
      extension->id(), "tasks.setTaskPermissions",
      "'t1', {add: {allowedOrigins: ['https://extra.example', "
      "'https://keep.example']}, "
      "remove: {allowedOrigins: ['https://allowed.example', "
      "'https://keep.example']}}");
  ASSERT_TRUE(updated.is_dict()) << updated;
  const base::ListValue* updated_origins =
      updated.GetDict().FindListByDottedPath("granted.allowedOrigins");
  ASSERT_TRUE(updated_origins);
  ASSERT_EQ(2u, updated_origins->size());
  EXPECT_EQ("https://extra.example", (*updated_origins)[0].GetString());
  EXPECT_EQ("https://keep.example", (*updated_origins)[1].GetString());

  // setTabInputLocked() toggles scrim lock on the writeable tab.
  EXPECT_EQ("ok",
            CallAgentFunction(extension->id(), "tasks.setTabInputLocked",
                              base::StringPrintf("'t1', %d, false", tab_id)));
  EXPECT_EQ("ok",
            CallAgentFunction(extension->id(), "tasks.setTabInputLocked",
                              base::StringPrintf("'t1', %d, true", tab_id)));

  tabs::TabInterface* active_tab =
      tabs::TabInterface::MaybeGetFromContents(GetActiveWebContents());
  ASSERT_NE(nullptr, active_tab);
  const tabs::TabHandle active_handle = active_tab->GetHandle();

  // setTabStates() updates indicators atomically on active permitted tabs and
  // rejects unknown tab IDs, duplicates, and over-limit batches.
  EXPECT_EQ("ok",
            CallAgentFunction(extension->id(), "tasks.setTabStates", "[]"));
  EXPECT_EQ("ok",
            CallAgentFunction(
                extension->id(), "tasks.setTabStates",
                base::StringPrintf("[{tabId: %d, state: 'paused'}]", tab_id)));
  EXPECT_EQ(TabActivityState::kPausedByAgent,
            service->GetTabActivityState(active_handle));
  EXPECT_EQ("ok",
            CallAgentFunction(
                extension->id(), "tasks.setTabStates",
                base::StringPrintf("[{tabId: %d, state: 'working'}]", tab_id)));
  EXPECT_EQ(TabActivityState::kWorking,
            service->GetTabActivityState(active_handle));
  EXPECT_EQ(
      "No tab with id: 999999.",
      CallAgentFunction(extension->id(), "tasks.setTabStates",
                        base::StringPrintf("[{tabId: %d, state: 'paused'}, "
                                           "{tabId: 999999, state: 'reading'}]",
                                           tab_id)));
  EXPECT_EQ(TabActivityState::kWorking,
            service->GetTabActivityState(active_handle));
  EXPECT_EQ(
      base::StringPrintf("Duplicate tab ID: %d.", tab_id),
      CallAgentFunction(extension->id(), "tasks.setTabStates",
                        base::StringPrintf("[{tabId: %d, state: 'paused'}, "
                                           "{tabId: %d, state: 'working'}]",
                                           tab_id, tab_id)));
  EXPECT_EQ("tabStates is limited to 100 entries.",
            CallAgentFunction(
                extension->id(), "tasks.setTabStates",
                base::StringPrintf(
                    "Array.from({length: 101}, () => ({tabId: %d, state: "
                    "'reading'}))",
                    tab_id)));

  // Register listeners for onTaskPermissionsChanged and onTaskStopped and
  // verify user-initiated pause/resume/stop events dispatch to the extension.
  ASSERT_EQ(
      "listening",
      ExecuteScriptInBackgroundPage(
          extension->id(),
          "chrome.agent.tasks.onTaskPermissionsChanged.addListener(e => {"
          "  chrome.test.sendMessage("
          "      'perm:' + e.taskId + ':' + e.reason + ':' +"
          "      e.pausedWriteTabs.length);"
          "});"
          "chrome.agent.tasks.onTaskStopped.addListener(e => {"
          "  chrome.test.sendMessage('stop:' + e.taskId + ':' + e.reason);"
          "});"
          "chrome.test.sendScriptResult('listening');"));
  {
    ExtensionTestMessageListener paused_listener("perm:t1:user_paused:1");
    ASSERT_TRUE(service->PauseTabActuation(active_tab->GetHandle()));
    ASSERT_TRUE(paused_listener.WaitUntilSatisfied());
  }
  {
    ExtensionTestMessageListener resumed_listener("perm:t1:user_resumed:0");
    ASSERT_TRUE(service->ResumeTabActuation(active_tab->GetHandle()));
    ASSERT_TRUE(resumed_listener.WaitUntilSatisfied());
  }
  {
    ExtensionTestMessageListener stopped_listener("stop:t1:user_stopped");
    ASSERT_TRUE(service->StopTaskWithReason(
        extension->id(), "t1", agents::TaskStopReason::kUserStopped));
    ASSERT_TRUE(stopped_listener.WaitUntilSatisfied());
  }

  // Stopping standalone task removes the implicit entry so agent status
  // returns to kIdle and detaches BiDi sessions permanently.
  const Agent* agent = service->GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  EXPECT_EQ(Agent::Status::kIdle, agent->GetStatus());
  EXPECT_TRUE(agent->conversations.empty());
  EXPECT_FALSE(permissions_manager->AttachSession("v4-session-1", "t1"));

  // Extension-initiated stopTask() also works and ends a task cleanly.
  base::Value started_t2 = CallAgentFunctionForResult(
      extension->id(), "tasks.startTask", "'t2', {title: 'Second Task'}");
  ASSERT_TRUE(started_t2.is_dict()) << started_t2;
  EXPECT_EQ("started", *started_t2.GetDict().FindString("status"));
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "tasks.stopTask", "'t2'"));

  // After stopping, 'working' is rejected, while 'done' and 'idle' apply to any
  // normal tab so the agent owns setting and clearing 'done'.
  base::Value after_stop_tasks =
      CallAgentFunctionForResult(extension->id(), "tasks.getTasks", "");
  ASSERT_TRUE(after_stop_tasks.is_list()) << after_stop_tasks;
  EXPECT_TRUE(after_stop_tasks.GetList().empty());

  EXPECT_EQ(
      "No active task for task: t1.",
      CallAgentFunction(extension->id(), "tasks.getTaskPermissions", "'t1'"));

  EXPECT_EQ("Tab does not have permission for the requested state.",
            CallAgentFunction(
                extension->id(), "tasks.setTabStates",
                base::StringPrintf("[{tabId: %d, state: 'working'}]", tab_id)));
  // Marking a background tab `done` persists across tab activation until the
  // extension explicitly clears it with `idle`.
  const TabInfo fg_tab = OpenTab();
  ASSERT_NE(tab_id, fg_tab.id);
  ASSERT_NE(nullptr, active_handle.Get());
  ASSERT_FALSE(active_handle.Get()->IsActivated());
  EXPECT_EQ("ok",
            CallAgentFunction(
                extension->id(), "tasks.setTabStates",
                base::StringPrintf("[{tabId: %d, state: 'done'}]", tab_id)));
  EXPECT_EQ(TabActivityState::kDone,
            service->GetTabActivityState(active_handle));
  EXPECT_EQ("ok",
            ExecuteScriptInBackgroundPage(
                extension->id(),
                base::StringPrintf(
                    "chrome.tabs.update(%d, {active: true})"
                    ".then(() => chrome.test.sendScriptResult('ok'))"
                    ".catch(e => chrome.test.sendScriptResult(String(e)));",
                    tab_id)));
  EXPECT_TRUE(active_handle.Get()->IsActivated());
  EXPECT_EQ(TabActivityState::kDone,
            service->GetTabActivityState(active_handle));
  EXPECT_EQ("ok",
            CallAgentFunction(
                extension->id(), "tasks.setTabStates",
                base::StringPrintf("[{tabId: %d, state: 'idle'}]", tab_id)));
  EXPECT_EQ(TabActivityState::kIdle,
            service->GetTabActivityState(active_handle));
}

}  // namespace extensions
