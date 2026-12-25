// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/agents/agent_capabilities.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "extensions/browser/browsertest_util.h"
#include "extensions/browser/service_worker/service_worker_test_utils.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace agents {
namespace {

// What an extension function call fails with when its API isn't available to
// the caller.
constexpr char kAccessDenied[] = "Access to extension API denied.";

// What opening a message channel to a tab fails with when nothing in the tab
// listens. Getting this error means the browser let the caller open a channel.
constexpr char kNoReceiver[] =
    "Could not establish connection. Receiving end does not exist.";

// Tests that `Capability::kTabs` decides per agent whether it can list and
// manage tabs and windows through the extension APIs.
class AgentTabAccessBrowserTest : public extensions::ExtensionBrowserTest {
 protected:
  AgentTabAccessBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, extensions_features::kApiAgent}, {});
  }

  // Loads an extension with a service worker running `background_js`.
  // `extra_manifest_keys` is spliced into the manifest. The extension has the
  // "tabGroups" permission for chrome.tabGroups; chrome.tabs and chrome.windows
  // need none.
  const extensions::Extension* LoadExtensionWithWorker(
      extensions::TestExtensionDir& dir,
      const std::string& extra_manifest_keys,
      const std::string& background_js = "") {
    dir.WriteManifest(base::StringPrintf(R"({
          "name": "Test",
          "manifest_version": 3,
          "version": "0.1",
          %s
          "permissions": ["tabGroups"],
          "background": {"service_worker": "background.js"}
        })",
                                         extra_manifest_keys.c_str()));
    dir.WriteFile(FILE_PATH_LITERAL("background.js"), background_js);
    return LoadExtension(dir.UnpackedPath());
  }

  void SetTabAccessAllowed(const extensions::ExtensionId& extension_id,
                           bool allowed) {
    SetCapability(profile(), extension_id, Capability::kTabs, allowed);
  }

  // Runs `async_body` as the body of an async function in the extension's
  // service worker, and returns the string that it returns. If the body throws,
  // returns a string that starts with "unexpected error".
  std::string EvalInWorker(const extensions::ExtensionId& extension_id,
                           const std::string& async_body) {
    base::Value result = ExecuteScriptInBackgroundPage(
        extension_id,
        base::StringPrintf(
            "(async () => { %s })().then(chrome.test.sendScriptResult, "
            "e => chrome.test.sendScriptResult('unexpected error: ' + e));",
            async_body.c_str()));
    return result.is_string() ? result.GetString() : "<not a string>";
  }

  // Awaits `js_call` in the extension's service worker. Returns "ok" if it
  // succeeds, and its error message otherwise.
  std::string Call(const extensions::ExtensionId& extension_id,
                   const std::string& js_call) {
    return EvalInWorker(
        extension_id,
        base::StringPrintf(
            "try { await %s; return 'ok'; } catch (e) { return e.message; }",
            js_call.c_str()));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// The calls here go through the tabs, tabGroups and windows namespaces.
IN_PROC_BROWSER_TEST_F(AgentTabAccessBrowserTest, PrefGatesFunctions) {
  static constexpr const char* kCalls[] = {
      "chrome.tabs.query({})",
      "chrome.tabGroups.query({})",
      "chrome.windows.getAll({populate: true})",
  };

  extensions::TestExtensionDir agent_dir;
  const extensions::Extension* agent =
      LoadExtensionWithWorker(agent_dir, R"("agent": {},)");
  ASSERT_TRUE(agent);
  extensions::TestExtensionDir other_agent_dir;
  const extensions::Extension* other_agent =
      LoadExtensionWithWorker(other_agent_dir, R"("agent": {},)");
  ASSERT_TRUE(other_agent);
  ASSERT_NE(agent->id(), other_agent->id());
  extensions::TestExtensionDir regular_dir;
  const extensions::Extension* regular =
      LoadExtensionWithWorker(regular_dir, "");
  ASSERT_TRUE(regular);

  // Agents have access by default.
  ASSERT_TRUE(HasCapability(profile(), agent->id(), Capability::kTabs));
  for (const char* call : kCalls) {
    EXPECT_EQ("ok", Call(agent->id(), call)) << call;
  }

  // Without access, every call is refused for that agent. Other agents and
  // extensions that aren't agents are unaffected.
  SetTabAccessAllowed(agent->id(), false);
  for (const char* call : kCalls) {
    EXPECT_EQ(kAccessDenied, Call(agent->id(), call)) << call;
    EXPECT_EQ("ok", Call(other_agent->id(), call)) << call;
    EXPECT_EQ("ok", Call(regular->id(), call)) << call;
  }

  // Access comes back without reloading the agent.
  SetTabAccessAllowed(agent->id(), true);
  for (const char* call : kCalls) {
    EXPECT_EQ("ok", Call(agent->id(), call)) << call;
  }
}

// The agent's service worker is running here, so its listener is active.
// PrefGatesWorkerWakeUp covers a stopped worker.
IN_PROC_BROWSER_TEST_F(AgentTabAccessBrowserTest, PrefGatesEvents) {
  extensions::TestExtensionDir agent_dir;
  const extensions::Extension* agent =
      LoadExtensionWithWorker(agent_dir, R"("agent": {},)", R"(
        globalThis.createdTabIds = [];
        chrome.tabs.onCreated.addListener(tab => {
          globalThis.createdTabIds.push(tab.id);
          globalThis.onTabCreated?.();
        });
      )");
  ASSERT_TRUE(agent);
  // Make sure the worker registered its listener.
  ASSERT_EQ("", EvalInWorker(agent->id(), "return createdTabIds.join();"));

  SetTabAccessAllowed(agent->id(), false);
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));

  SetTabAccessAllowed(agent->id(), true);
  ASSERT_TRUE(AddTabAtIndex(2, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));
  const int allowed_tab_id = extensions::ExtensionTabUtil::GetTabId(
      browser()->GetTabStripModel()->GetWebContentsAt(2));

  // Events are delivered in order, so once the second tab's event is in, the
  // first tab's would be too.
  const std::string created_tab_ids = EvalInWorker(agent->id(), R"(
      if (!createdTabIds.length) {
        await new Promise(resolve => {
          globalThis.onTabCreated = resolve;
        });
      }
      return createdTabIds.join();
    )");
  EXPECT_EQ(base::NumberToString(allowed_tab_id), created_tab_ids);
}

// chrome.tabs.sendMessage() and chrome.tabs.connect() open a message channel
// without running an extension function, so the browser checks them on their
// own path.
IN_PROC_BROWSER_TEST_F(AgentTabAccessBrowserTest, PrefGatesTabMessaging) {
  extensions::TestExtensionDir agent_dir;
  const extensions::Extension* agent =
      LoadExtensionWithWorker(agent_dir, R"("agent": {},)");
  ASSERT_TRUE(agent);

  const int tab_id = extensions::ExtensionTabUtil::GetTabId(
      browser()->GetTabStripModel()->GetActiveWebContents());
  const std::string send_message =
      base::StringPrintf("chrome.tabs.sendMessage(%d, 'ping')", tab_id);
  // connect() returns a port, which reports the error when it disconnects.
  auto connect = [&]() {
    return EvalInWorker(agent->id(), base::StringPrintf(R"(
        const port = chrome.tabs.connect(%d);
        return await new Promise(resolve => {
          port.onDisconnect.addListener(
              () => resolve(chrome.runtime.lastError?.message ?? '<none>'));
        });
      )",
                                                        tab_id));
  };

  // Nothing in the tab listens, so with access the agent gets as far as that.
  EXPECT_EQ(kNoReceiver, Call(agent->id(), send_message));
  EXPECT_EQ(kNoReceiver, connect());

  SetTabAccessAllowed(agent->id(), false);
  EXPECT_EQ(kAccessDenied, Call(agent->id(), send_message));
  EXPECT_EQ(kAccessDenied, connect());
  // The error doesn't tell the agent whether a tab exists.
  EXPECT_EQ(kAccessDenied,
            Call(agent->id(), "chrome.tabs.sendMessage(999999, 'ping')"));
}

// An event that the agent isn't allowed to receive must not start its service
// worker.
IN_PROC_BROWSER_TEST_F(AgentTabAccessBrowserTest, PrefGatesWorkerWakeUp) {
  extensions::TestExtensionDir agent_dir;
  const extensions::Extension* agent =
      LoadExtensionWithWorker(agent_dir, R"("agent": {},)",
                              "chrome.tabs.onCreated.addListener(() => {});");
  ASSERT_TRUE(agent);
  // Make sure the worker registered its listener.
  ASSERT_EQ("ready", EvalInWorker(agent->id(), "return 'ready';"));

  extensions::browsertest_util::StopServiceWorkerForExtensionGlobalScope(
      profile(), agent->id());
  extensions::service_worker_test_utils::TestServiceWorkerTaskQueueObserver
      worker_observer;

  SetTabAccessAllowed(agent->id(), false);
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));
  EXPECT_EQ(0, worker_observer.GetRequestedWorkerStartedCount(agent->id()));

  // With access, the same event starts the worker.
  SetTabAccessAllowed(agent->id(), true);
  ASSERT_TRUE(AddTabAtIndex(2, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));
  EXPECT_EQ(1, worker_observer.GetRequestedWorkerStartedCount(agent->id()));
}

// Creating a new tab group via `chrome.tabs.group()` associates it with the
// calling agent in `AgentService`, while adding tabs to a pre-existing user
// group or grouping from a non-agent extension does not.
IN_PROC_BROWSER_TEST_F(AgentTabAccessBrowserTest,
                       TabsGroupRegistersNewAgentTabGroupOnly) {
  extensions::TestExtensionDir agent_dir;
  const extensions::Extension* agent =
      LoadExtensionWithWorker(agent_dir, R"("agent": {},)");
  ASSERT_TRUE(agent);
  extensions::TestExtensionDir regular_dir;
  const extensions::Extension* regular =
      LoadExtensionWithWorker(regular_dir, "");
  ASSERT_TRUE(regular);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));
  ASSERT_TRUE(AddTabAtIndex(2, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));
  ASSERT_TRUE(AddTabAtIndex(3, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tabs::TabInterface* tab0 = tab_strip->GetTabAtIndex(0);
  tabs::TabInterface* tab3 = tab_strip->GetTabAtIndex(3);
  const int tab0_id =
      extensions::ExtensionTabUtil::GetTabId(tab0->GetContents());
  const int tab2_id =
      extensions::ExtensionTabUtil::GetTabId(tab_strip->GetWebContentsAt(2));
  const int tab3_id =
      extensions::ExtensionTabUtil::GetTabId(tab3->GetContents());

  // 1. Agent creating a new group via `chrome.tabs.group()` registers it.
  EXPECT_EQ("ok", Call(agent->id(),
                       base::StringPrintf("chrome.tabs.group({tabIds: [%d]})",
                                          tab0_id)));
  std::optional<tab_groups::TabGroupId> agent_group_id = tab0->GetGroup();
  ASSERT_TRUE(agent_group_id.has_value());
  TabGroup* agent_group =
      tab_strip->group_model()->GetTabGroup(*agent_group_id);
  ASSERT_NE(nullptr, agent_group);
  EXPECT_EQ(service->GetAgent(agent->id()),
            service->GetAgentForTabGroup(agent_group->GetCollectionHandle()));

  // 2. Agent adding a tab to an existing user-created group does not claim it.
  const tab_groups::TabGroupId user_group_id = tab_strip->AddToNewGroup({1});
  TabGroup* user_group = tab_strip->group_model()->GetTabGroup(user_group_id);
  ASSERT_NE(nullptr, user_group);
  const int user_ext_group_id =
      extensions::ExtensionTabUtil::GetGroupId(user_group_id);
  EXPECT_EQ("ok", Call(agent->id(),
                       base::StringPrintf(
                           "chrome.tabs.group({groupId: %d, tabIds: [%d]})",
                           user_ext_group_id, tab2_id)));
  EXPECT_EQ(nullptr,
            service->GetAgentForTabGroup(user_group->GetCollectionHandle()));

  // 3. Regular (non-agent) extension creating a group does not register it.
  EXPECT_EQ("ok", Call(regular->id(),
                       base::StringPrintf("chrome.tabs.group({tabIds: [%d]})",
                                          tab3_id)));
  std::optional<tab_groups::TabGroupId> regular_group_id = tab3->GetGroup();
  ASSERT_TRUE(regular_group_id.has_value());
  TabGroup* regular_group =
      tab_strip->group_model()->GetTabGroup(*regular_group_id);
  ASSERT_NE(nullptr, regular_group);
  EXPECT_EQ(nullptr,
            service->GetAgentForTabGroup(regular_group->GetCollectionHandle()));
}

}  // namespace
}  // namespace agents
