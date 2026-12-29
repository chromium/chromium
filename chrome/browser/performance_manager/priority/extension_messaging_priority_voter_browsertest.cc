// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/priority/extension_messaging_priority_voter.h"

#include <optional>

#include "base/files/file_path.h"
#include "base/memory/weak_ptr.h"
#include "base/process/process.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/performance_manager/public/features.h"
#include "components/performance_manager/public/graph/frame_node.h"
#include "components/performance_manager/public/graph/graph.h"
#include "components/performance_manager/public/graph/process_node.h"
#include "components/performance_manager/public/graph/worker_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/browsertest_util.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/origin.h"

namespace performance_manager::priority {

namespace {

using Priority = base::Process::Priority;

bool IsExtensionServiceWorker(const WorkerNode* worker,
                              const extensions::ExtensionId& extension_id) {
  return worker->GetWorkerType() == WorkerNode::WorkerType::kService &&
         worker->GetOrigin().scheme() == extensions::kExtensionScheme &&
         worker->GetOrigin().host() == extension_id;
}

const WorkerNode* FindWorkerNodeFor(
    const extensions::ExtensionId& extension_id) {
  for (const WorkerNode* worker :
       PerformanceManager::GetGraph()->GetAllWorkerNodes()) {
    if (IsExtensionServiceWorker(worker, extension_id)) {
      return worker;
    }
  }
  return nullptr;
}

void WaitForFramePriority(content::RenderFrameHost* rfh, Priority expected) {
  base::WeakPtr<FrameNode> frame =
      PerformanceManager::GetFrameNodeForRenderFrameHost(rfh);
  ASSERT_TRUE(frame);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return frame->GetPriorityAndReason().priority() == expected; }));
}

void WaitForWorkerPriority(const extensions::ExtensionId& extension_id,
                           Priority expected) {
  ASSERT_TRUE(base::test::RunUntil([&] {
    const WorkerNode* worker = FindWorkerNodeFor(extension_id);
    return worker && worker->GetPriorityAndReason().priority() == expected &&
           worker->GetProcessNode()->GetPriority() == expected;
  }));
}

class WorkerAddedObserver : public WorkerNodeObserver {
 public:
  explicit WorkerAddedObserver(const extensions::ExtensionId& extension_id)
      : extension_id_(extension_id) {
    PerformanceManager::GetGraph()->AddWorkerNodeObserver(this);
  }
  ~WorkerAddedObserver() override {
    PerformanceManager::GetGraph()->RemoveWorkerNodeObserver(this);
  }

  void OnWorkerNodeAdded(const WorkerNode* worker) override {
    if (IsExtensionServiceWorker(worker, extension_id_)) {
      added_priority_ = worker->GetPriorityAndReason().priority();
    }
  }

  std::optional<Priority> added_priority() const { return added_priority_; }

 private:
  const extensions::ExtensionId extension_id_;
  std::optional<Priority> added_priority_;
};

class ExtensionMessagingPriorityVoterBrowserTest
    : public extensions::ExtensionBrowserTest {
 public:
  ExtensionMessagingPriorityVoterBrowserTest() {
    // Disable the unscoped `kExtensionServiceWorkerVoter` (still enabled in
    // fieldtrial_testing_config.json) so it does not mask this voter's votes.
    feature_list_.InitWithFeaturesAndParameters(
        {{::features::kExtensionMessagingPriorityVoter,
          {{::features::kExtensionMessagingPriorityBoostDuration.name,
            "60s"}}}},
        {performance_manager::features::kExtensionServiceWorkerVoter});
  }

  void SetUpOnMainThread() override {
    extensions::ExtensionBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  const extensions::Extension* LoadMessagingExtension() {
    test_dir_.WriteManifest(R"({
      "name": "Messaging priority test",
      "version": "1.0",
      "manifest_version": 3,
      "background": {"service_worker": "sw.js"},
      "content_scripts": [{
        "matches": ["http://example.com/*"],
        "js": ["content.js"]
      }]
    })");
    test_dir_.WriteFile(FILE_PATH_LITERAL("sw.js"), R"(
      chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
        sendResponse('worker_ack');
      });
      chrome.runtime.onConnect.addListener(() => {
        chrome.test.sendMessage('worker_connected');
      });
      chrome.test.sendMessage('worker_ready');
    )");
    test_dir_.WriteFile(FILE_PATH_LITERAL("content.js"), R"(
      window.addEventListener('message', (e) => {
        if (e.data === 'send_to_worker') {
          chrome.runtime.sendMessage(
              'ping_worker', (r) => chrome.test.sendMessage(r));
        } else if (e.data === 'connect_to_worker') {
          window.port = chrome.runtime.connect();
        }
      });
      chrome.test.sendMessage('content_script_ready');
    )");

    ExtensionTestMessageListener ready("worker_ready");
    const extensions::Extension* extension =
        LoadExtension(test_dir_.UnpackedPath());
    EXPECT_TRUE(extension && ready.WaitUntilSatisfied());
    return extension;
  }

  content::RenderFrameHost* OpenContentScriptTestTab(
      ui::mojom::WindowOpenDisposition disposition) {
    ExtensionTestMessageListener ready("content_script_ready");
    content::RenderFrameHost* rfh = ui_test_utils::NavigateToURLWithDisposition(
        browser(),
        embedded_test_server()->GetURL("example.com", "/title1.html"),
        disposition, ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
    EXPECT_TRUE(rfh && ready.WaitUntilSatisfied());
    return rfh;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  extensions::TestExtensionDir test_dir_;
};

// The worker is boosted only while a tab that messaged it is visible. Hiding
// the tab drops the boost right away, without waiting for the lease to expire.
IN_PROC_BROWSER_TEST_F(ExtensionMessagingPriorityVoterBrowserTest,
                       FollowsMessagingTabVisibility) {
  const extensions::Extension* extension = LoadMessagingExtension();
  ASSERT_TRUE(extension);

  // A visible page that does not message the worker does not boost it.
  content::RenderFrameHost* non_messaging_rfh = ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("other.com", "/title1.html"));
  ASSERT_TRUE(non_messaging_rfh);
  ASSERT_NO_FATAL_FAILURE(
      WaitForFramePriority(non_messaging_rfh, Priority::kUserBlocking));
  ASSERT_NO_FATAL_FAILURE(
      WaitForWorkerPriority(extension->id(), Priority::kBestEffort));

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  content::WebContents* initial_tab = tab_strip->GetActiveWebContents();

  content::RenderFrameHost* tab_messaging_worker_rfh = OpenContentScriptTestTab(
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab);
  ASSERT_TRUE(tab_messaging_worker_rfh);
  // Wait for `LoadingPageVoter`'s brief background-load boost to clear.
  ASSERT_NO_FATAL_FAILURE(
      WaitForFramePriority(tab_messaging_worker_rfh, Priority::kBestEffort));

  ExtensionTestMessageListener reply("worker_ack");
  ASSERT_TRUE(content::ExecJs(tab_messaging_worker_rfh,
                              "window.postMessage('send_to_worker', '*');",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(reply.WaitUntilSatisfied());
  const WorkerNode* worker = FindWorkerNodeFor(extension->id());
  ASSERT_TRUE(worker);
  EXPECT_EQ(worker->GetPriorityAndReason().priority(), Priority::kBestEffort);

  // Activating the tab boosts the worker; hiding it again drops the boost.
  tab_strip->ActivateTabAt(tab_strip->GetIndexOfWebContents(
      content::WebContents::FromRenderFrameHost(tab_messaging_worker_rfh)));
  ASSERT_NO_FATAL_FAILURE(
      WaitForWorkerPriority(extension->id(), Priority::kUserBlocking));

  tab_strip->ActivateTabAt(tab_strip->GetIndexOfWebContents(initial_tab));
  ASSERT_NO_FATAL_FAILURE(
      WaitForWorkerPriority(extension->id(), Priority::kBestEffort));
}

// When a visible tab messages a stopped worker, the new worker has the tab's
// priority from the moment its node is added to the graph.
IN_PROC_BROWSER_TEST_F(ExtensionMessagingPriorityVoterBrowserTest,
                       ColdStartBoostsOnWorkerCreation) {
  const extensions::Extension* extension = LoadMessagingExtension();
  ASSERT_TRUE(extension);
  ASSERT_NO_FATAL_FAILURE(
      WaitForWorkerPriority(extension->id(), Priority::kBestEffort));

  content::RenderFrameHost* tab_messaging_worker_rfh = OpenContentScriptTestTab(
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  ASSERT_TRUE(tab_messaging_worker_rfh);
  ASSERT_NO_FATAL_FAILURE(
      WaitForFramePriority(tab_messaging_worker_rfh, Priority::kUserBlocking));

  // Stop the worker so that connecting to it triggers a cold start.
  extensions::browsertest_util::StopServiceWorkerForExtensionGlobalScope(
      profile(), extension->id());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !FindWorkerNodeFor(extension->id()); }));

  // Record the priority at creation. `MessageService` notifies the voter again
  // once the worker has started, so the final priority alone would not catch a
  // late boost.
  WorkerAddedObserver observer(extension->id());
  ExtensionTestMessageListener connected("worker_connected");
  ASSERT_TRUE(content::ExecJs(tab_messaging_worker_rfh,
                              "window.postMessage('connect_to_worker', '*');",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(connected.WaitUntilSatisfied());

  ASSERT_NO_FATAL_FAILURE(
      WaitForWorkerPriority(extension->id(), Priority::kUserBlocking));
  EXPECT_EQ(observer.added_priority(), Priority::kUserBlocking);
}

}  // namespace

}  // namespace performance_manager::priority
