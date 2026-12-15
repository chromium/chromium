// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/test_future.h"
#include "content/browser/background_sync/background_sync_base_browsertest.h"
#include "content/browser/background_sync/background_sync_manager.h"
#include "content/browser/background_sync/background_sync_network_observer.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_host.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/background_sync_test_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/network_change_notifier.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/service_worker/embedded_worker_status.h"
#include "third_party/blink/public/mojom/background_sync/background_sync.mojom.h"

namespace content {

class OneShotBackgroundSyncBrowserTest : public BackgroundSyncBaseBrowserTest {
 public:
  OneShotBackgroundSyncBrowserTest() = default;

  OneShotBackgroundSyncBrowserTest(const OneShotBackgroundSyncBrowserTest&) =
      delete;
  OneShotBackgroundSyncBrowserTest& operator=(
      const OneShotBackgroundSyncBrowserTest&) = delete;

  ~OneShotBackgroundSyncBrowserTest() override = default;

  void Register(const std::string& tag);
  void RegisterFromServiceWorker(const std::string& tag);
  EvalJsResult RegisterFromCrossOriginFrame(const std::string& frame_url);
  void WaitForTagRemoval(const std::string& tag, int64_t pauses_ms = 5);
  bool HasTag(const std::string& tag);
  bool HasTagFromServiceWorker(const std::string& tag);
  bool MatchTags(const std::string& script_result,
                 const std::vector<std::string>& expected_tags);
  bool GetTags(const std::vector<std::string>& expected_tags);
  bool GetTagsFromServiceWorker(const std::vector<std::string>& expected_tags);
  void RejectDelayedSyncEvent();
};

void OneShotBackgroundSyncBrowserTest::Register(const std::string& tag) {
  ASSERT_EQ(
      BuildExpectedResult(tag, "registered"),
      EvalJs(web_contents(), BuildScriptString("registerOneShotSync", tag)));
}

void OneShotBackgroundSyncBrowserTest::RegisterFromServiceWorker(
    const std::string& tag) {
  ASSERT_EQ(
      BuildExpectedResult(tag, "register sent to SW"),
      EvalJs(web_contents(),
             BuildScriptString("registerOneShotSyncFromServiceWorker", tag)));
}

EvalJsResult OneShotBackgroundSyncBrowserTest::RegisterFromCrossOriginFrame(
    const std::string& frame_url) {
  // Start a second https server to use as a second origin.
  net::EmbeddedTestServer alt_server(net::EmbeddedTestServer::TYPE_HTTPS);
  alt_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  EXPECT_TRUE(alt_server.Start());

  GURL url = alt_server.GetURL(frame_url);
  return EvalJs(
      web_contents(),
      BuildScriptString("registerOneShotSyncFromCrossOriginFrame", url.spec()));
}

void OneShotBackgroundSyncBrowserTest::WaitForTagRemoval(const std::string& tag,
                                                         int64_t pauses_ms) {
  while (HasTag(tag)) {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(pauses_ms));
    run_loop.Run();
  }
}

bool OneShotBackgroundSyncBrowserTest::HasTag(const std::string& tag) {
  return EvalJs(web_contents(), BuildScriptString("hasOneShotSyncTag", tag)) ==
         BuildExpectedResult(tag, "found");
}

bool OneShotBackgroundSyncBrowserTest::HasTagFromServiceWorker(
    const std::string& tag) {
  EXPECT_EQ(
      "ok - hasTag sent to SW",
      EvalJs(web_contents(),
             BuildScriptString("hasOneShotSyncTagFromServiceWorker", tag)));

  return PopConsoleString() == BuildExpectedResult(tag, "found");
}

bool OneShotBackgroundSyncBrowserTest::MatchTags(
    const std::string& script_result,
    const std::vector<std::string>& expected_tags) {
  EXPECT_TRUE(base::StartsWith(script_result, kSuccessfulOperationPrefix,
                               base::CompareCase::INSENSITIVE_ASCII));
  std::string tag_string =
      script_result.substr(strlen(kSuccessfulOperationPrefix));
  std::vector<std::string> result_tags = base::SplitString(
      tag_string, ",", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);

  return std::set<std::string>(expected_tags.begin(), expected_tags.end()) ==
         std::set<std::string>(result_tags.begin(), result_tags.end());
}

bool OneShotBackgroundSyncBrowserTest::GetTags(
    const std::vector<std::string>& expected_tags) {
  std::string script_result =
      EvalJs(web_contents(), "getOneShotSyncTags()").ExtractString();

  return MatchTags(script_result, expected_tags);
}

bool OneShotBackgroundSyncBrowserTest::GetTagsFromServiceWorker(
    const std::vector<std::string>& expected_tags) {
  EXPECT_EQ("ok - getTags sent to SW",
            EvalJs(web_contents(), "getOneShotSyncTagsFromServiceWorker()"));

  return MatchTags(PopConsoleString().ExtractString(), expected_tags);
}

void OneShotBackgroundSyncBrowserTest::RejectDelayedSyncEvent() {
  ASSERT_EQ(BuildExpectedResult("delay", "rejecting"),
            EvalJs(web_contents(), "rejectDelayedSyncEvent()"));
}

IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       RegisterFromControlledDocument) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  Register("foo");
  EXPECT_EQ("foo fired", PopConsoleString());
  WaitForTagRemoval("foo");
}

IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       RegisterFromUncontrolledDocument) {
  RegisterServiceWorker();

  Register("foo");
  EXPECT_EQ("foo fired", PopConsoleString());
  WaitForTagRemoval("foo");
}

// Verify that Register works in a service worker
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       RegisterFromServiceWorker) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  RegisterFromServiceWorker("foo_sw");
  EXPECT_EQ("ok - foo_sw registered in SW", PopConsoleString());
  EXPECT_EQ("foo_sw fired", PopConsoleString());
  WaitForTagRemoval("foo_sw");
}

IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       RegistrationDelaysForNetwork) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  // Prevent firing by going offline.
  background_sync_test_util::SetOnline(web_contents(), false);
  Register("foo");
  EXPECT_TRUE(HasTag("foo"));
  EXPECT_TRUE(RegistrationPending("foo"));

  // Resume firing by going online.
  background_sync_test_util::SetOnline(web_contents(), true);
  EXPECT_EQ("foo fired", PopConsoleString());
  WaitForTagRemoval("foo");
}

IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest, WaitUntil) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  background_sync_test_util::SetOnline(web_contents(), true);
  Register("delay");

  // Verify that it is firing.
  EXPECT_TRUE(HasTag("delay"));
  EXPECT_FALSE(RegistrationPending("delay"));

  // Complete the task.
  CompleteDelayedSyncEvent();
  EXPECT_EQ("ok - delay completed", PopConsoleString());

  // Verify that it finished firing.
  WaitForTagRemoval("delay");
}

IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest, WaitUntilReject) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  background_sync_test_util::SetOnline(web_contents(), true);
  Register("delay");

  // Verify that it is firing.
  EXPECT_TRUE(HasTag("delay"));
  EXPECT_FALSE(RegistrationPending("delay"));

  // Complete the task.
  RejectDelayedSyncEvent();
  EXPECT_EQ("ok - delay rejected", PopConsoleString());
  WaitForTagRemoval("delay");
}

IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest, Incognito) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  background_sync_test_util::SetOnline(web_contents(), false);
  Register("normal");
  EXPECT_TRUE(RegistrationPending("normal"));

  // Go incognito and verify that incognito doesn't see the registration.
  SetIncognitoMode(true);

  // Tell the new network observer that we're offline (it initializes from
  // NetworkChangeNotifier::GetCurrentConnectionType() which is not mocked out
  // in this test).
  background_sync_test_util::SetOnline(web_contents(), false);

  LoadTestPage(kDefaultTestURL);
  RegisterServiceWorker();

  EXPECT_FALSE(HasTag("normal"));

  Register("incognito");
  EXPECT_TRUE(RegistrationPending("incognito"));

  // Switch back and make sure the registration is still there.
  SetIncognitoMode(false);
  LoadTestPage(kDefaultTestURL);  // Should be controlled.

  EXPECT_TRUE(HasTag("normal"));
  EXPECT_FALSE(HasTag("incognito"));
}

IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest, GetTags) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  std::vector<std::string> registered_tags;
  EXPECT_TRUE(GetTags(registered_tags));

  background_sync_test_util::SetOnline(web_contents(), false);
  registered_tags.push_back("foo");
  registered_tags.push_back("bar");

  for (const std::string& tag : registered_tags)
    Register(tag);

  EXPECT_TRUE(GetTags(registered_tags));
}

// Verify that GetOneShotSyncRegistrations works in a service worker
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       GetRegistrationsFromServiceWorker) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  std::vector<std::string> registered_tags;
  EXPECT_TRUE(GetTags(registered_tags));

  background_sync_test_util::SetOnline(web_contents(), false);
  registered_tags.push_back("foo_sw");
  registered_tags.push_back("bar_sw");

  for (const std::string& tag : registered_tags) {
    RegisterFromServiceWorker(tag);
    EXPECT_EQ(BuildExpectedResult(tag, "registered in SW"), PopConsoleString());
  }

  EXPECT_TRUE(GetTagsFromServiceWorker(registered_tags));
}

// Verify that GetOneShotSyncRegistration works in a service worker
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       HasTagFromServiceWorker) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  std::vector<std::string> registered_tags;
  EXPECT_TRUE(GetTags(registered_tags));

  background_sync_test_util::SetOnline(web_contents(), false);

  RegisterFromServiceWorker("foo_sw");
  EXPECT_EQ("ok - foo_sw registered in SW", PopConsoleString());
  EXPECT_TRUE(HasTagFromServiceWorker("foo_sw"));
}

// Verify that a background sync registration is deleted when site data is
// cleared.
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       SyncRegistrationDeletedWhenClearingSiteData) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  // Prevent firing by going offline.
  background_sync_test_util::SetOnline(web_contents(), false);
  Register("foo");
  EXPECT_TRUE(HasTag("foo"));
  EXPECT_TRUE(RegistrationPending("foo"));

  // Simulate a user clearing site data (including Service Workers, crucially),
  // by clearing data from the storage partition.
  ClearStoragePartitionData();

  EXPECT_FALSE(HasTag("foo"));
}

// Verify that a background sync registration, from a service worker, is deleted
// when site data is cleared.
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       SyncRegistrationFromSWDeletedWhenClearingSiteData) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  std::vector<std::string> registered_tags;
  EXPECT_TRUE(GetTags(registered_tags));

  background_sync_test_util::SetOnline(web_contents(), false);

  RegisterFromServiceWorker("foo_sw");
  EXPECT_EQ("ok - foo_sw registered in SW", PopConsoleString());
  EXPECT_TRUE(HasTagFromServiceWorker("foo_sw"));

  // Simulate a user clearing site data (including Service Workers, crucially),
  // by clearing data from the storage partition.
  ClearStoragePartitionData();

  // Use HasTag() instead of HasTagServiceWorker() because clearing site data
  // immediately terminates the service worker when removing it from the
  // registration.
  EXPECT_FALSE(HasTag("foo"));
}

// Verify that multiple background sync registrations are deleted when site
// data is cleared.
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       SyncRegistrationsDeletedWhenClearingSiteData) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  std::vector<std::string> registered_tags;
  EXPECT_TRUE(GetTags(registered_tags));

  background_sync_test_util::SetOnline(web_contents(), false);
  registered_tags.push_back("foo");
  registered_tags.push_back("bar");

  for (const std::string& tag : registered_tags)
    Register(tag);

  EXPECT_TRUE(GetTags(registered_tags));

  for (const std::string& tag : registered_tags)
    EXPECT_TRUE(RegistrationPending(tag));

  // Simulate a user clearing site data (including Service Workers, crucially),
  // by clearing data from the storage partition.
  ClearStoragePartitionData();

  for (const std::string& tag : registered_tags)
    EXPECT_FALSE(HasTag(tag));
}

// Verify that a sync event that is currently firing is deleted when site
// data is cleared.
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       FiringSyncEventDeletedWhenClearingSiteData) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);  // Control the page.

  background_sync_test_util::SetOnline(web_contents(), true);
  Register("delay");

  // Verify that it is firing.
  EXPECT_TRUE(HasTag("delay"));
  EXPECT_FALSE(RegistrationPending("delay"));

  // Simulate a user clearing site data (including Service Workers, crucially),
  // by clearing data from the storage partition.
  ClearStoragePartitionData();

  // Verify that it was deleted.
  EXPECT_FALSE(HasTag("delay"));
}

IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       RegisterFromIFrameWithMainFrameHost) {
  GURL url = https_server()->GetURL(kEmptyURL);
  EXPECT_EQ(BuildExpectedResult("iframe", "registered sync"),
            EvalJs(web_contents(),
                   BuildScriptString("registerOneShotSyncFromLocalFrame",
                                     url.spec())));
}

IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       RegisterFromIFrameWithoutMainFrameHost) {
  EXPECT_EQ(BuildExpectedResult("frame", "failed to register sync"),
            RegisterFromCrossOriginFrame(kRegisterSyncFromIFrameURL));
}

IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       RegisterFromServiceWorkerWithoutMainFrameHost) {
  EXPECT_EQ(BuildExpectedResult("frame", "failed to register sync"),
            RegisterFromCrossOriginFrame(kRegisterSyncFromSWURL));
}

// Verify that a OneShotBackgroundSyncService bound to a frame is disconnected
// when that document is destroyed.
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       ServiceDisconnectedAfterDocumentDestroyed) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);
  background_sync_test_util::SetOnline(web_contents(), false);
  Register("foo");
  const int64_t sw_reg_id = GetServiceWorkerRegistrationId();

  // Open a second document on the same origin and bind
  // OneShotBackgroundSyncService through its BrowserInterfaceBroker.
  Shell* second_shell = CreateBrowser();
  DisableBackForwardCacheForTesting(second_shell->web_contents(),
                                    BackForwardCache::TEST_REQUIRES_NO_CACHING);
  ASSERT_TRUE(
      NavigateToURL(second_shell, https_server()->GetURL(kDefaultTestURL)));

  auto* rfh = static_cast<RenderFrameHostImpl*>(
      second_shell->web_contents()->GetPrimaryMainFrame());
  RenderFrameHostWrapper rfh_wrapper(rfh);
  mojo::Remote<blink::mojom::OneShotBackgroundSyncService> remote;
  rfh->browser_interface_broker_receiver_for_testing()
      .internal_state()
      ->impl()
      ->GetInterface(remote.BindNewPipeAndPassReceiver());
  ASSERT_TRUE(remote.is_connected());

  // Verify the service works while the document is active.
  {
    base::test::TestFuture<
        blink::mojom::BackgroundSyncError,
        std::vector<blink::mojom::SyncRegistrationOptionsPtr>>
        get_future;
    remote->GetRegistrations(sw_reg_id, get_future.GetCallback());
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, get_future.Get<0>());
    ASSERT_EQ(1u, get_future.Get<1>().size());
    EXPECT_EQ("foo", get_future.Get<1>()[0]->tag);
  }

  // Navigate the second shell away so the originating document is destroyed.
  net::EmbeddedTestServer alt_server(net::EmbeddedTestServer::TYPE_HTTPS);
  alt_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(alt_server.Start());
  ASSERT_TRUE(NavigateToURL(second_shell, alt_server.GetURL(kEmptyURL)));
  ASSERT_TRUE(rfh_wrapper.WaitUntilRenderFrameDeleted());

  remote.FlushForTesting();
  EXPECT_FALSE(remote.is_connected());
}

// Verify that OneShotBackgroundSyncService rejects calls while its owning
// document is in BackForwardCache, and works again once restored.
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       ServiceRejectedWhileInBackForwardCache) {
  if (!BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);
  background_sync_test_util::SetOnline(web_contents(), false);
  Register("foo");
  const int64_t sw_reg_id = GetServiceWorkerRegistrationId();

  Shell* second_shell = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(second_shell, https_server()->GetURL(kEmptyURL)));

  auto* rfh = static_cast<RenderFrameHostImpl*>(
      second_shell->web_contents()->GetPrimaryMainFrame());
  WeakDocumentPtr weak_doc = rfh->GetWeakDocumentPtr();
  mojo::Remote<blink::mojom::OneShotBackgroundSyncService> remote;
  rfh->browser_interface_broker_receiver_for_testing()
      .internal_state()
      ->impl()
      ->GetInterface(remote.BindNewPipeAndPassReceiver());

  // Register a sync while active without resolving it yet, then enter BFCache.
  {
    base::test::TestFuture<blink::mojom::BackgroundSyncError,
                           blink::mojom::SyncRegistrationOptionsPtr>
        reg_future;
    auto options = blink::mojom::SyncRegistrationOptions::New();
    options->tag = "pending_resolve";
    remote->Register(std::move(options), sw_reg_id, reg_future.GetCallback());
    ASSERT_EQ(blink::mojom::BackgroundSyncError::NONE, reg_future.Get<0>());
  }

  net::EmbeddedTestServer alt_server(net::EmbeddedTestServer::TYPE_HTTPS);
  alt_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(alt_server.Start());
  ASSERT_TRUE(NavigateToURL(second_shell, alt_server.GetURL(kEmptyURL)));

  // The document enters BFCache, where new requests are rejected while the
  // document stays cached, and succeed again after navigating back.
  ASSERT_TRUE(weak_doc.AsRenderFrameHostIfValid());
  ASSERT_EQ(RenderFrameHost::LifecycleState::kInBackForwardCache,
            weak_doc.AsRenderFrameHostIfValid()->GetLifecycleState());
  {
    base::test::TestFuture<
        blink::mojom::BackgroundSyncError,
        std::vector<blink::mojom::SyncRegistrationOptionsPtr>>
        get_future;
    remote->GetRegistrations(sw_reg_id, get_future.GetCallback());
    EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, get_future.Get<0>());
    EXPECT_TRUE(get_future.Get<1>().empty());
  }
  ASSERT_TRUE(weak_doc.AsRenderFrameHostIfValid());
  ASSERT_EQ(RenderFrameHost::LifecycleState::kInBackForwardCache,
            weak_doc.AsRenderFrameHostIfValid()->GetLifecycleState());

  // DidResolveRegistration for an already-created registration still completes
  // while the document is cached so the registration does not stay unresolved.
  remote->DidResolveRegistration(
      blink::mojom::BackgroundSyncRegistrationInfo::New(
          sw_reg_id, "pending_resolve",
          blink::mojom::BackgroundSyncType::ONE_SHOT));
  remote.FlushForTesting();
  {
    auto* storage = static_cast<StoragePartitionImpl*>(
        web_contents()->GetBrowserContext()->GetDefaultStoragePartition());
    base::test::TestFuture<
        BackgroundSyncStatus,
        std::vector<std::unique_ptr<BackgroundSyncRegistration>>>
        manager_future;
    storage->GetBackgroundSyncContext()
        ->background_sync_manager()
        ->GetOneShotSyncRegistrations(sw_reg_id, manager_future.GetCallback());
    const auto& [status, registrations] = manager_future.Get();
    ASSERT_EQ(BACKGROUND_SYNC_STATUS_OK, status);
    bool found_resolved = false;
    for (const auto& reg : registrations) {
      if (reg->options()->tag == "pending_resolve") {
        found_resolved = reg->resolved();
      }
    }
    EXPECT_TRUE(found_resolved);
  }

  ASSERT_TRUE(HistoryGoBack(second_shell->web_contents()));
  ASSERT_TRUE(weak_doc.AsRenderFrameHostIfValid());
  ASSERT_TRUE(weak_doc.AsRenderFrameHostIfValid()->IsActive());
  {
    base::test::TestFuture<
        blink::mojom::BackgroundSyncError,
        std::vector<blink::mojom::SyncRegistrationOptionsPtr>>
        get_future;
    remote->GetRegistrations(sw_reg_id, get_future.GetCallback());
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, get_future.Get<0>());
    ASSERT_EQ(2u, get_future.Get<1>().size());
  }
}

// Verify that OneShotBackgroundSyncService and PeriodicBackgroundSyncService
// pipes bound by a ServiceWorkerHost are disconnected when the worker stops.
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       ServiceWorkerPipesDisconnectedWhenWorkerStops) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);
  background_sync_test_util::SetOnline(web_contents(), false);
  Register("foo");

  scoped_refptr<ServiceWorkerRegistration> sw_reg =
      GetServiceWorkerRegistration();
  ServiceWorkerVersion* active_version = sw_reg->active_version();
  ASSERT_TRUE(active_version);
  if (active_version->running_status() !=
      blink::EmbeddedWorkerStatus::kRunning) {
    base::test::TestFuture<blink::ServiceWorkerStatusCode> start_future;
    active_version->StartWorker(ServiceWorkerMetrics::EventType::UNKNOWN,
                                start_future.GetCallback());
    ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, start_future.Get());
  }
  ServiceWorkerHost* worker_host = active_version->worker_host();
  ASSERT_TRUE(worker_host);

  mojo::Remote<blink::mojom::OneShotBackgroundSyncService> one_shot_remote;
  mojo::Remote<blink::mojom::PeriodicBackgroundSyncService> periodic_remote;
  blink::mojom::BrowserInterfaceBroker* broker =
      worker_host->browser_interface_broker_receiver_for_testing()
          .internal_state()
          ->impl();
  broker->GetInterface(one_shot_remote.BindNewPipeAndPassReceiver());
  broker->GetInterface(periodic_remote.BindNewPipeAndPassReceiver());

  // Both pipes work while the service worker is running.
  {
    base::test::TestFuture<
        blink::mojom::BackgroundSyncError,
        std::vector<blink::mojom::SyncRegistrationOptionsPtr>>
        get_future;
    one_shot_remote->GetRegistrations(sw_reg->id(), get_future.GetCallback());
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, get_future.Get<0>());
  }
  {
    base::test::TestFuture<
        blink::mojom::BackgroundSyncError,
        std::vector<blink::mojom::SyncRegistrationOptionsPtr>>
        get_future;
    periodic_remote->GetRegistrations(sw_reg->id(), get_future.GetCallback());
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, get_future.Get<0>());
  }

  // Stop the worker and verify both pipes are disconnected.
  base::test::TestFuture<void> stop_future;
  active_version->StopWorker(stop_future.GetCallback());
  ASSERT_TRUE(stop_future.Wait());

  one_shot_remote.FlushForTesting();
  periodic_remote.FlushForTesting();
  EXPECT_FALSE(one_shot_remote.is_connected());
  EXPECT_FALSE(periodic_remote.is_connected());
}

// Verify that SyncManager rejects a pending promise cleanly when its service
// pipe disconnects and rebinds to a new receiver on subsequent calls.
IN_PROC_BROWSER_TEST_F(OneShotBackgroundSyncBrowserTest,
                       SyncManagerReconnectsAfterPipeDisconnect) {
  RegisterServiceWorker();
  LoadTestPage(kDefaultTestURL);
  background_sync_test_util::SetOnline(web_contents(), false);
  Register("foo");

  Shell* second_shell = CreateBrowser();
  ASSERT_TRUE(
      NavigateToURL(second_shell, https_server()->GetURL(kDefaultTestURL)));
  auto* rfh = static_cast<RenderFrameHostImpl*>(
      second_shell->web_contents()->GetPrimaryMainFrame());

  class DropFirstBroker : public blink::mojom::BrowserInterfaceBroker {
   public:
    explicit DropFirstBroker(blink::mojom::BrowserInterfaceBroker* fallback)
        : fallback_(fallback) {}

    void GetInterface(mojo::GenericPendingReceiver receiver) override {
      if (!dropped_first_ &&
          receiver.interface_name() ==
              blink::mojom::OneShotBackgroundSyncService::Name_) {
        dropped_first_ = true;
        return;
      }
      fallback_->GetInterface(std::move(receiver));
    }

    bool dropped_first() const { return dropped_first_; }

   private:
    raw_ptr<blink::mojom::BrowserInterfaceBroker> fallback_;
    bool dropped_first_ = false;
  };

  auto& broker_receiver = rfh->browser_interface_broker_receiver_for_testing();
  DropFirstBroker intercepting_broker(broker_receiver.internal_state()->impl());
  mojo::test::ScopedSwapImplForTesting<blink::mojom::BrowserInterfaceBroker>
      swap(broker_receiver, &intercepting_broker);

  EXPECT_EQ("ok", EvalJs(second_shell, R"(
    (async () => {
      const reg = await navigator.serviceWorker.ready;
      let firstRejected = false;
      try {
        await reg.sync.getTags();
      } catch (e) {
        firstRejected = (e.name === 'UnknownError');
      }
      if (!firstRejected) {
        return 'expected first getTags() to reject on disconnect';
      }

      const tags = await reg.sync.getTags();
      if (tags.length !== 1 || tags[0] !== 'foo') {
        return 'unexpected tags after reconnect: ' + tags.join(',');
      }

      // Calling getTags() on a detached frame's registration must reject
      // cleanly when ExecutionContext is null.
      const iframe = document.createElement('iframe');
      const loaded = new Promise(
          resolve => iframe.addEventListener('load', resolve, {once: true}));
      iframe.src = '/background_sync/empty.html';
      document.body.appendChild(iframe);
      await loaded;
      const iframeReg =
          await iframe.contentWindow.navigator.serviceWorker.getRegistration();
      iframe.remove();
      let detachedRejected = false;
      try {
        await iframeReg.sync.getTags();
      } catch (e) {
        detachedRejected = (e.name === 'InvalidStateError');
      }
      if (!detachedRejected) {
        return 'expected detached iframe getTags() to reject with ' +
               'InvalidStateError';
      }
      return 'ok';
    })()
  )"));
  EXPECT_TRUE(intercepting_broker.dropped_first());
}

}  // namespace content
