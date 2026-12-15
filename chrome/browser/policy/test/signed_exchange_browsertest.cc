// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <map>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "build/build_config.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/download/public/common/download_item.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/download_manager.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/navigation_handle_observer.h"
#include "content/public/test/signed_exchange_browser_test_helper.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/scoped_observation.h"
#include "base/test/test_future.h"
#endif

namespace policy {

#if BUILDFLAG(IS_ANDROID)
namespace {

// Waits for the navigation-intercepted download to reach `DownloadManager`
// while the tab's `WebContents` is still alive: Automotive drops unsupported
// MIME types via `OnDownloadDropped()`, while non-Automotive Android creates
// a `DownloadItem` via `OnDownloadCreated()` which is immediately canceled to
// avoid interactive filename-conflict dialogs on repeated runs.
class DownloadOutcomeWaiter : public content::DownloadManager::Observer {
 public:
  enum class Outcome {
    kCreated,
    kDropped,
    kManagerGoingDown,
  };

  explicit DownloadOutcomeWaiter(content::DownloadManager* download_manager) {
    observation_.Observe(download_manager);
  }
  DownloadOutcomeWaiter(const DownloadOutcomeWaiter&) = delete;
  DownloadOutcomeWaiter& operator=(const DownloadOutcomeWaiter&) = delete;
  ~DownloadOutcomeWaiter() override = default;

  Outcome Wait() { return outcome_future_.Get(); }

  const GURL& created_url() const { return created_url_; }

  // content::DownloadManager::Observer:
  void OnDownloadCreated(content::DownloadManager* manager,
                         download::DownloadItem* item) override {
    if (item->GetState() != download::DownloadItem::IN_PROGRESS) {
      return;
    }
    if (!outcome_future_.IsReady()) {
      observation_.Reset();
      created_url_ = item->GetURL();
      item->Cancel(/*user_cancel=*/false);
      outcome_future_.SetValue(Outcome::kCreated);
    }
  }

  void OnDownloadDropped(content::DownloadManager* manager) override {
    if (!outcome_future_.IsReady()) {
      observation_.Reset();
      outcome_future_.SetValue(Outcome::kDropped);
    }
  }

  void ManagerGoingDown(content::DownloadManager* manager) override {
    observation_.Reset();
    if (!outcome_future_.IsReady()) {
      outcome_future_.SetValue(Outcome::kManagerGoingDown);
    }
  }

 private:
  GURL created_url_;
  base::test::TestFuture<Outcome> outcome_future_;
  base::ScopedObservation<content::DownloadManager,
                          content::DownloadManager::Observer>
      observation_{this};
};

}  // namespace
#endif  // BUILDFLAG(IS_ANDROID)

// Exercises `SignedHTTPExchangeEnabled` by monitoring request `Accept` headers
// on the `EmbeddedTestServer` IO thread while tests run on the main thread;
// `url_accept_header_map_lock_` synchronizes cross-thread map access.
class SignedExchangePolicyTest : public PolicyTest {
 public:
  SignedExchangePolicyTest() = default;
  ~SignedExchangePolicyTest() override = default;

  void SetUp() override {
    embedded_test_server()->ServeFilesFromSourceDirectory("content/test/data");
    embedded_test_server()->RegisterRequestMonitor(base::BindRepeating(
        &SignedExchangePolicyTest::MonitorRequest, base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());

    sxg_test_helper_.SetUp();
    PolicyTest::SetUp();
  }

  void TearDownOnMainThread() override {
    PolicyTest::TearDownOnMainThread();
    sxg_test_helper_.TearDownOnMainThread();
  }

 protected:
  void SetSignedExchangePolicy(bool enabled) {
    PolicyMap policies;
    policies.Set(key::kSignedHTTPExchangeEnabled, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD, base::Value(enabled),
                 nullptr);
    UpdateProviderPolicy(policies);
  }

  void InstallUrlInterceptor(const GURL& url, const std::string& data_path) {
    sxg_test_helper_.InstallUrlInterceptor(url, data_path);
  }

  bool HadSignedExchangeInAcceptHeader(const GURL& url) const {
    base::AutoLock lock(url_accept_header_map_lock_);
    const auto it = url_accept_header_map_.find(url);
    if (it == url_accept_header_map_.end())
      return false;
    return it->second.find("application/signed-exchange") != std::string::npos;
  }

 private:
  void MonitorRequest(const net::test_server::HttpRequest& request) {
    const auto it = request.headers.find("Accept");
    if (it == request.headers.end())
      return;
    // Called on the `EmbeddedTestServer`'s IO thread.
    base::AutoLock lock(url_accept_header_map_lock_);
    url_accept_header_map_[request.base_url.Resolve(request.relative_url)] =
        it->second;
  }

  content::SignedExchangeBrowserTestHelper sxg_test_helper_;
  // Accessed on the main thread and on the `EmbeddedTestServer`'s IO thread.
  mutable base::Lock url_accept_header_map_lock_;
  std::map<GURL, std::string> url_accept_header_map_
      GUARDED_BY(url_accept_header_map_lock_);
};

IN_PROC_BROWSER_TEST_F(SignedExchangePolicyTest, SignedExchangeDisabled) {
  SetSignedExchangePolicy(false);

#if BUILDFLAG(IS_ANDROID)
  content::DownloadManager* download_manager =
      chrome_test_utils::GetProfile(this)->GetDownloadManager();
  DownloadOutcomeWaiter download_waiter(download_manager);
#else
  content::DownloadTestObserverTerminal download_observer(
      chrome_test_utils::GetProfile(this)->GetDownloadManager(), 1,
      content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_DENY);
#endif

  GURL url = embedded_test_server()->GetURL("/sxg/test.example.org_test.sxg");
  content::NavigationHandleObserver navigation_observer(
      chrome_test_utils::GetActiveWebContents(this), url);
  ASSERT_TRUE(NavigateToUrl(url, this));

  // Check that the SXG file was not loaded as a page, but turned into a
  // download.
  ASSERT_TRUE(navigation_observer.is_download());

#if BUILDFLAG(IS_ANDROID)
  // Wait for async download interception while `WebContents` is still alive so
  // Automotive's `DownloadMessageBridge` receives a live `WebContents` and
  // background download/IO tasks finish before teardown.
  const DownloadOutcomeWaiter::Outcome outcome = download_waiter.Wait();
  ASSERT_NE(outcome, DownloadOutcomeWaiter::Outcome::kManagerGoingDown);

  content::DownloadTestFlushObserver flush_observer(download_manager);
  flush_observer.WaitForFlush();

  if (base::android::device_info::is_automotive()) {
    EXPECT_EQ(outcome, DownloadOutcomeWaiter::Outcome::kDropped);
  } else {
    ASSERT_EQ(outcome, DownloadOutcomeWaiter::Outcome::kCreated);
    EXPECT_EQ(download_waiter.created_url(), url);
  }
#else
  download_observer.WaitForFinished();

  std::vector<raw_ptr<download::DownloadItem, DanglingUntriaged>> downloads;
  chrome_test_utils::GetProfile(this)->GetDownloadManager()->GetAllDownloads(
      &downloads);
  ASSERT_EQ(1u, downloads.size());
  EXPECT_EQ(downloads[0]->GetURL(), url);
#endif

  ASSERT_FALSE(HadSignedExchangeInAcceptHeader(url));
}

IN_PROC_BROWSER_TEST_F(SignedExchangePolicyTest, SignedExchangeEnabled) {
  SetSignedExchangePolicy(true);

  InstallUrlInterceptor(GURL("https://test.example.org/test/"),
                        "content/test/data/sxg/fallback.html");

  GURL url = embedded_test_server()->GetURL("/sxg/test.example.org_test.sxg");
  std::u16string title = u"Fallback URL response";
  content::TitleWatcher title_watcher(
      chrome_test_utils::GetActiveWebContents(this), title);
  ASSERT_TRUE(NavigateToUrl(url, this));

  // Check that the SXG file was handled as a Signed Exchange, and the
  // navigation was redirected to the SXG's fallback URL.
  EXPECT_EQ(title, title_watcher.WaitAndGetTitle());

  ASSERT_TRUE(HadSignedExchangeInAcceptHeader(url));
}

}  // namespace policy
