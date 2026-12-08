// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <atomic>
#include <memory>
#include <string_view>

#include "base/check_op.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "chrome/browser/background_fetch/background_fetch_delegate_impl.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/download/background_download_service_factory.h"
#include "chrome/browser/download/download_request_limiter.h"
#include "chrome/browser/offline_items_collection/offline_content_aggregator_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_key.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/background_fetch/job_details.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/download/public/background_service/background_download_service.h"
#include "components/download/public/background_service/features.h"
#include "components/download/public/background_service/logger.h"
#include "components/download/public/common/download_features.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/parallel_download_configs.h"
#include "components/download/public/common/simple_download_manager.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/offline_items_collection/core/offline_content_aggregator.h"
#include "components/offline_items_collection/core/offline_content_provider.h"
#include "components/offline_items_collection/core/offline_item.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/network_connection_change_simulator.h"
#include "net/base/network_change_notifier.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/ip_address_space_overrides_test_utils.h"
#include "third_party/blink/public/common/features.h"
#include "url/origin.h"

using offline_items_collection::ContentId;
using offline_items_collection::OfflineContentProvider;
using GetVisualsOptions =
    offline_items_collection::OfflineContentProvider::GetVisualsOptions;
using offline_items_collection::OfflineItem;
using offline_items_collection::OfflineItemFilter;
using offline_items_collection::OfflineItemProgressUnit;
using offline_items_collection::OfflineItemVisuals;

namespace {

using net::test_server::BasicHttpResponse;
using net::test_server::HttpRequest;
using net::test_server::HttpResponse;

// Scripts run by this test are defined in
// chrome/test/data/background_fetch/background_fetch.js.

// URL of the test helper page that helps drive these tests.
const char kHelperPage[] = "/background_fetch/background_fetch.html";

// Name of the Background Fetch client as known by the download service.
const char kBackgroundFetchClient[] = "BackgroundFetch";

// Stringified values of request services made to the download service.
const char kResultAccepted[] = "ACCEPTED";

// Title of a Background Fetch started by StartSingleFileDownload().
const char kSingleFileDownloadTitle[] = "Single-file Background Fetch";

// Size of the downloaded resource, used in BackgroundFetch tests.
const int kDownloadedResourceSizeInBytes = 82;

// Incorrect downloadTotal, when it's set too high in the JavaScript file
// loaded by this test.
const int kDownloadTotalBytesTooHigh = 1000;

// Incorrect downloadTotal, when it's set too low in the JavaScript file
// loaded by this test.
const int kDownloadTotalBytesTooLow = 80;

// Number of requests in the fetch() call from the JavaScript file loaded by
// this test.
const int kNumRequestsInFetch = 1;

// Number of icons in the fetch() call from the JavaScript file loaded by this
// test.
const int kNumIconsInFetch = 1;

// Exponential bucket spacing for UKM event data.
const double kUkmEventDataBucketSpacing = 2.0;

// Implementation of a download system logger that provides the ability to wait
// for certain events to happen, notably added and progressing downloads.
class WaitableDownloadLoggerObserver : public download::Logger::Observer {
 public:
  using DownloadAcceptedCallback =
      base::OnceCallback<void(const std::string& guid)>;

  WaitableDownloadLoggerObserver() = default;

  WaitableDownloadLoggerObserver(const WaitableDownloadLoggerObserver&) =
      delete;
  WaitableDownloadLoggerObserver& operator=(
      const WaitableDownloadLoggerObserver&) = delete;

  ~WaitableDownloadLoggerObserver() override = default;

  // Sets the |callback| to be invoked when a download has been accepted.
  void set_download_accepted_callback(DownloadAcceptedCallback callback) {
    download_accepted_callback_ = std::move(callback);
  }

  // download::Logger::Observer implementation:
  void OnServiceStatusChanged(const base::DictValue& service_status) override {}
  void OnServiceDownloadsAvailable(
      const base::ListValue& service_downloads) override {}
  void OnServiceDownloadChanged(
      const base::DictValue& service_download) override {}
  void OnServiceDownloadFailed(
      const base::DictValue& service_download) override {}
  void OnServiceRequestMade(const base::DictValue& service_request) override {
    const std::string* client = service_request.FindString("client");
    const std::string* guid = service_request.FindString("guid");
    const std::string* result = service_request.FindString("result");

    if (*client != kBackgroundFetchClient)
      return;  // This event is not targeted to us.

    if (*result == kResultAccepted && download_accepted_callback_)
      std::move(download_accepted_callback_).Run(*guid);
  }

 private:
  DownloadAcceptedCallback download_accepted_callback_;
};

// Observes the offline item collection's content provider and then invokes the
// associated test callbacks when one has been provided.
class OfflineContentProviderObserver final
    : public OfflineContentProvider::Observer {
 public:
  using ItemsAddedCallback =
      base::OnceCallback<void(const std::vector<OfflineItem>&)>;
  using ItemUpdatedCallback = base::OnceCallback<void(const OfflineItem&)>;
  using FinishedProcessingItemCallback =
      base::OnceCallback<void(const OfflineItem&)>;

  OfflineContentProviderObserver() = default;

  OfflineContentProviderObserver(const OfflineContentProviderObserver&) =
      delete;
  OfflineContentProviderObserver& operator=(
      const OfflineContentProviderObserver&) = delete;

  ~OfflineContentProviderObserver() final = default;

  void set_items_added_callback(ItemsAddedCallback callback) {
    items_added_callback_ = std::move(callback);
  }

  void set_finished_processing_item_callback(
      FinishedProcessingItemCallback callback) {
    finished_processing_item_callback_ = std::move(callback);
  }

  void set_delegate(BackgroundFetchDelegateImpl* delegate) {
    delegate_ = delegate;
  }

  void PauseOnNextUpdate() {
    DCHECK(!resume_);
    pause_ = true;
  }

  void ResumeOnNextUpdate() {
    DCHECK(!pause_);
    resume_ = true;
  }

  // OfflineContentProvider::Observer implementation:
  void OnItemsAdded(
      const OfflineContentProvider::OfflineItemList& items) override {
    if (items_added_callback_)
      std::move(items_added_callback_).Run(items);
  }

  void OnItemRemoved(const ContentId& id) override {}
  void OnItemUpdated(const OfflineItem& item,
                     const std::optional<offline_items_collection::UpdateDelta>&
                         update_delta) override {
    if (item.state != offline_items_collection::OfflineItemState::IN_PROGRESS &&
        item.state != offline_items_collection::OfflineItemState::PENDING &&
        item.state != offline_items_collection::OfflineItemState::PAUSED &&
        finished_processing_item_callback_) {
      std::move(finished_processing_item_callback_).Run(item);
    }

    if (pause_) {
      if (item.state == offline_items_collection::OfflineItemState::PAUSED) {
        Resume(item.id);
        pause_ = false;
      } else {
        delegate_->PauseDownload(item.id);
      }
    }

    if (resume_ &&
        item.state == offline_items_collection::OfflineItemState::PAUSED) {
      Resume(item.id);
      resume_ = false;
    }

    // Check that the progress is always increasing and never resets.
    DCHECK_GE(item.progress.value, latest_item_.progress.value);
    latest_item_ = item;
  }
  void OnContentProviderGoingDown() override {}

  const OfflineItem& latest_item() const { return latest_item_; }
  void Reset() { latest_item_ = OfflineItem(); }

 private:
  void Resume(const ContentId& id) { delegate_->ResumeDownload(id); }

  ItemsAddedCallback items_added_callback_;
  FinishedProcessingItemCallback finished_processing_item_callback_;
  raw_ptr<BackgroundFetchDelegateImpl> delegate_ =
      nullptr;
  bool pause_ = false;
  bool resume_ = false;

  OfflineItem latest_item_;
};

}  // namespace

class BackgroundFetchBrowserTest : public InProcessBrowserTest {
 public:
  BackgroundFetchBrowserTest()
      : offline_content_provider_observer_(
            std::make_unique<OfflineContentProviderObserver>()) {}

  BackgroundFetchBrowserTest(const BackgroundFetchBrowserTest&) = delete;
  BackgroundFetchBrowserTest& operator=(const BackgroundFetchBrowserTest&) =
      delete;

  ~BackgroundFetchBrowserTest() override = default;

  void SetUpOnMainThread() override {
    Profile* profile = browser()->GetProfile();

    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    https_server_->RegisterRequestHandler(base::BindRepeating(
        &BackgroundFetchBrowserTest::HandleRequest, base::Unretained(this)));
    https_server_->AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(StartServerWithPersistedPort(
        https_server_.get(),
        profile->GetPath().AppendASCII("https_server_port.txt")));

    download_observer_ = std::make_unique<WaitableDownloadLoggerObserver>();

    download_service_ =
        BackgroundDownloadServiceFactory::GetForKey(profile->GetProfileKey());
    download_service_->GetLogger()->AddObserver(download_observer_.get());

    // Register our observer for the offline items collection.
    OfflineContentAggregatorFactory::GetInstance()
        ->GetForKey(profile->GetProfileKey())
        ->AddObserver(offline_content_provider_observer_.get());

    SetUpBrowser(browser());

    delegate_ = static_cast<BackgroundFetchDelegateImpl*>(
        active_browser_->GetProfile()->GetBackgroundFetchDelegate());
    DCHECK(delegate_);

    offline_content_provider_observer_->set_delegate(delegate_);
  }

  virtual void SetUpBrowser(BrowserWindowInterface* browser) {
    set_active_browser(browser);
    // Load the helper page that helps drive these tests.
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser, https_server_->GetURL(kHelperPage)));

    // Register the Service Worker that's required for Background Fetch. The
    // behaviour without an activated worker is covered by layout tests.
    ASSERT_EQ("ok - service worker registered",
              RunScript("RegisterServiceWorker()"));

    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

  void TearDownOnMainThread() override {
    OfflineContentAggregatorFactory::GetInstance()
        ->GetForKey(active_browser_->GetProfile()->GetProfileKey())
        ->RemoveObserver(offline_content_provider_observer_.get());

    download_service_->GetLogger()->RemoveObserver(download_observer_.get());
    download_service_ = nullptr;
    delegate_ = nullptr;
    active_browser_ = nullptr;
    offline_content_provider_observer_->set_delegate(nullptr);
  }

  // ---------------------------------------------------------------------------
  // Test execution functions.

  // Runs the |script| and waits for one or more items to have been added to the
  // offline items collection.
  void RunScriptAndWaitForOfflineItems(const std::string& script,
                                       std::vector<OfflineItem>* items) {
    DCHECK(items);

    base::RunLoop run_loop;
    offline_content_provider_observer_->set_items_added_callback(
        base::BindOnce(&BackgroundFetchBrowserTest::DidAddItems,
                       base::Unretained(this), run_loop.QuitClosure(), items));

    ASSERT_EQ("ok", RunScript(script));

    run_loop.Run();
  }

  // Runs the |script| and checks the result.
  void RunScriptAndCheckResultingMessage(const std::string& script,
                                         const std::string& expected_message) {
    offline_content_provider_observer_->Reset();
    ASSERT_EQ(expected_message, RunScript(script));
  }

  void GetVisualsForOfflineItemSync(
      const ContentId& offline_item_id,
      std::unique_ptr<OfflineItemVisuals>* out_visuals) {
    base::RunLoop run_loop;

    delegate_->GetVisualsForItem(
        offline_item_id, GetVisualsOptions::IconOnly(),
        base::BindOnce(&BackgroundFetchBrowserTest::DidGetVisuals,
                       base::Unretained(this), run_loop.QuitClosure(),
                       out_visuals));
    run_loop.Run();
  }

  // ---------------------------------------------------------------------------
  // Helper functions.

  // Runs the |script| in the current tab and writes the output to |*result|.
  content::EvalJsResult RunScript(const std::string& script) {
    return content::EvalJs(active_browser_->GetTabStripModel()
                               ->GetActiveWebContents()
                               ->GetPrimaryMainFrame(),
                           script);
  }

  // Runs the given |function| and asserts that it responds with "ok".
  // Must be wrapped with ASSERT_NO_FATAL_FAILURE().
  void RunScriptFunction(const std::string& function) {
    ASSERT_EQ("ok", RunScript(function));
  }

  // Intercepts all requests.
  std::unique_ptr<HttpResponse> HandleRequest(const HttpRequest& request) {
    if (request.GetURL().GetPath() == "/background_fetch/upload") {
      DCHECK(!request.content.empty());
      DCHECK(request_body_.empty());
      request_body_ = request.content;

      auto response = std::make_unique<BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      return response;
    }

    if (request.GetURL().GetQuery() == "clickevent") {
      std::move(click_event_closure_).Run();
    }

    // The default handlers will take care of this request.
    return nullptr;
  }

  // Gets the ideal display size.
  gfx::Size GetIconDisplaySize() {
    gfx::Size out_display_size;
    base::RunLoop run_loop;
    browser()->GetProfile()->GetBackgroundFetchDelegate()->GetIconDisplaySize(
        base::BindOnce(&BackgroundFetchBrowserTest::DidGetIconDisplaySize,
                       base::Unretained(this), run_loop.QuitClosure(),
                       &out_display_size));
    run_loop.Run();
    return out_display_size;
  }

  // Called when we've received the ideal icon display size from
  // BackgroundFetchDelegate.
  void DidGetIconDisplaySize(base::OnceClosure quit_closure,
                             gfx::Size* out_display_size,
                             const gfx::Size& display_size) {
    DCHECK(out_display_size);
    *out_display_size = display_size;
    std::move(quit_closure).Run();
  }

  // Callback for WaitableDownloadLoggerObserver::DownloadAcceptedCallback().
  void DidAcceptDownloadCallback(base::OnceClosure quit_closure,
                                 std::string* out_guid,
                                 const std::string& guid) {
    DCHECK(out_guid);
    *out_guid = guid;

    std::move(quit_closure).Run();
  }

  // Called when the an offline item has been processed.
  void DidFinishProcessingItem(base::OnceClosure quit_closure,
                               OfflineItem* out_item,
                               const OfflineItem& processed_item) {
    DCHECK(out_item);
    *out_item = processed_item;
    std::move(quit_closure).Run();
  }

  void RevokeDownloadPermission() {
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    DownloadRequestLimiter::TabDownloadState* tab_download_state =
        g_browser_process->download_request_limiter()->GetOrCreateDownloadState(
            web_contents);
    tab_download_state->set_download_seen();
    tab_download_state->SetDownloadStatusAndNotify(
        url::Origin::Create(web_contents->GetVisibleURL()),
        DownloadRequestLimiter::DOWNLOADS_NOT_ALLOWED);
  }

  void SetPermission(ContentSettingsType content_type, ContentSetting setting) {
    auto* settings_map =
        HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
    DCHECK(settings_map);

    ContentSettingsPattern host_pattern =
        ContentSettingsPattern::FromURL(https_server_->base_url());

    settings_map->SetContentSettingCustomScope(
        host_pattern, ContentSettingsPattern::Wildcard(), content_type,
        setting);
  }

  void DidUpdateItem(base::OnceClosure quit_closure,
                     OfflineItem* out_item,
                     const OfflineItem& item) {
    *out_item = item;
    std::move(quit_closure).Run();
  }

  void set_active_browser(BrowserWindowInterface* browser) {
    active_browser_ = browser;
  }

  net::EmbeddedTestServer* https_server() { return https_server_.get(); }

  bool StartServerWithPersistedPort(net::EmbeddedTestServer* server,
                                    const base::FilePath& port_file) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    uint16_t port = 0;
    std::string port_str;
    if (base::ReadFileToString(port_file, &port_str)) {
      unsigned int parsed_port = 0;
      if (base::StringToUint(
              base::TrimWhitespaceASCII(port_str, base::TRIM_ALL),
              &parsed_port)) {
        port = static_cast<uint16_t>(parsed_port);
      }
    }
    if (!server->Start(port)) {
      return false;
    }
    if (port == 0) {
      base::WriteFile(port_file, base::NumberToString(server->port()));
    }
    return true;
  }

 protected:
  raw_ptr<BackgroundFetchDelegateImpl> delegate_ =
      nullptr;
  raw_ptr<download::BackgroundDownloadService>
      download_service_ = nullptr;
  base::OnceClosure click_event_closure_;

  std::unique_ptr<WaitableDownloadLoggerObserver> download_observer_;
  std::unique_ptr<OfflineContentProviderObserver>
      offline_content_provider_observer_;
  std::unique_ptr<ukm::TestUkmRecorder> test_ukm_recorder_;
  std::string request_body_;

 private:
  // Callback for RunScriptAndWaitForOfflineItems(), called when the |items|
  // have been added to the offline items collection.
  void DidAddItems(base::OnceClosure quit_closure,
                   std::vector<OfflineItem>* out_items,
                   const std::vector<OfflineItem>& items) {
    *out_items = items;
    std::move(quit_closure).Run();
  }

  void DidGetVisuals(base::OnceClosure quit_closure,
                     std::unique_ptr<OfflineItemVisuals>* out_visuals,
                     const ContentId& offline_item_id,
                     std::unique_ptr<OfflineItemVisuals> visuals) {
    *out_visuals = std::move(visuals);
    std::move(quit_closure).Run();
  }

  std::unique_ptr<net::EmbeddedTestServer> https_server_;

  raw_ptr<BrowserWindowInterface> active_browser_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest, DownloadService_Acceptance) {
  // Starts a Background Fetch for a single to-be-downloaded file and waits for
  // that request to be scheduled with the Download Service.

  std::string guid;
  {
    base::RunLoop run_loop;
    download_observer_->set_download_accepted_callback(
        base::BindOnce(&BackgroundFetchBrowserTest::DidAcceptDownloadCallback,
                       base::Unretained(this), run_loop.QuitClosure(), &guid));

    ASSERT_NO_FATAL_FAILURE(RunScriptFunction("StartSingleFileDownload()"));
    run_loop.Run();
  }

  EXPECT_FALSE(guid.empty());
}

// Flaky on linux: crbug.com/40751374
#if BUILDFLAG(IS_LINUX)
#define MAYBE_RecordBackgroundFetchUkmEvent \
  DISABLED_RecordBackgroundFetchUkmEvent
#else
#define MAYBE_RecordBackgroundFetchUkmEvent RecordBackgroundFetchUkmEvent
#endif
IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       MAYBE_RecordBackgroundFetchUkmEvent) {
  // Start a Background Fetch for a single to-be-downloaded file and  test that
  // the expected UKM data for the BackgroundFetch UKM event has been recorded.

  ASSERT_NO_FATAL_FAILURE(
      RunScriptFunction("StartSingleFileDownloadWithCorrectDownloadTotal()"));

  auto entries =
      test_ukm_recorder_->GetEntriesByName(
          ukm::builders::BackgroundFetch::kEntryName);
  ASSERT_EQ(1u, entries.size());
  const auto* entry = entries[0].get();
  test_ukm_recorder_->ExpectEntryMetric(
      entry, ukm::builders::BackgroundFetch::kHasTitleName, 1);
  test_ukm_recorder_->ExpectEntryMetric(
      entry, ukm::builders::BackgroundFetch::kNumIconsName, kNumIconsInFetch);
  test_ukm_recorder_->ExpectEntryMetric(
      entry, ukm::builders::BackgroundFetch::kDownloadTotalName,
      ukm::GetExponentialBucketMin(kDownloadedResourceSizeInBytes,
                                   kUkmEventDataBucketSpacing));
  test_ukm_recorder_->ExpectEntryMetric(
      entry, ukm::builders::BackgroundFetch::kNumRequestsInFetchName,
      ukm::GetExponentialBucketMin(kNumRequestsInFetch,
                                   kUkmEventDataBucketSpacing));
  test_ukm_recorder_->ExpectEntryMetric(
      entry, ukm::builders::BackgroundFetch::kDeniedDueToPermissionsName, 0);
  // There is currently no desktop UI for BackgroundFetch, hence the icon
  // display size is set to 0,0. Once that's no longer the case, this ASSERT
  // will start failing and the unit test will have to be updated.
  ASSERT_TRUE(GetIconDisplaySize().IsEmpty());
  test_ukm_recorder_->ExpectEntryMetric(
      entry, ukm::builders::BackgroundFetch::kRatioOfIdealToChosenIconSizeName,
      -1);
}

#if BUILDFLAG(IS_MAC)
// Flaky on Mac: https://crbug.com/40201535
#define MAYBE_OfflineItemCollection_SingleFileMetadata \
  DISABLED_OfflineItemCollection_SingleFileMetadata
#else
#define MAYBE_OfflineItemCollection_SingleFileMetadata \
  OfflineItemCollection_SingleFileMetadata
#endif

IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       MAYBE_OfflineItemCollection_SingleFileMetadata) {
  // Starts a Background Fetch for a single to-be-downloaded file and waits for
  // the fetch to be registered with the offline items collection. We then
  // verify that all the appropriate values have been set.

  std::vector<OfflineItem> items;
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndWaitForOfflineItems("StartSingleFileDownload()", &items));
  ASSERT_EQ(items.size(), 1u);

  const OfflineItem& offline_item = items[0];

  // Verify that the appropriate data is being set.
  EXPECT_EQ(offline_item.title, kSingleFileDownloadTitle);
  EXPECT_EQ(offline_item.filter, OfflineItemFilter::FILTER_OTHER);
  EXPECT_TRUE(offline_item.is_transient);
  EXPECT_TRUE(offline_item.is_resumable);
  EXPECT_FALSE(offline_item.is_suggested);
  EXPECT_FALSE(offline_item.is_off_the_record);

  // When downloadTotal isn't specified, we report progress by parts.
  EXPECT_EQ(offline_item.progress.value, 0);
  EXPECT_EQ(offline_item.progress.max.value(), 1);
  EXPECT_EQ(offline_item.progress.unit, OfflineItemProgressUnit::PERCENTAGE);

  // Change-detector tests for values we might want to provide or change.
  EXPECT_TRUE(offline_item.description.empty());
  EXPECT_TRUE(offline_item.url.is_empty());
  EXPECT_FALSE(offline_item.is_off_the_record);
}

// Flaky on multiple platforms (b/323879025)/
IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       DISABLED_OfflineItemCollection_VerifyIconReceived) {
  // Starts a Background Fetch for a single to-be-downloaded file and waits for
  // the fetch to be registered with the offline items collection. We then
  // verify that the expected icon is associated with the newly added offline
  // item.

  std::vector<OfflineItem> items;
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndWaitForOfflineItems("StartSingleFileDownload()", &items));
  ASSERT_EQ(items.size(), 1u);

  const OfflineItem& offline_item = items[0];

  // Verify that the appropriate data is being set.
  EXPECT_EQ(offline_item.progress.value, 0);
  EXPECT_EQ(offline_item.progress.max.value(), 1);
  EXPECT_EQ(offline_item.progress.unit, OfflineItemProgressUnit::PERCENTAGE);
  EXPECT_FALSE(offline_item.creation_time.is_null());

  // Get visuals associated with the newly added offline item.
  std::unique_ptr<OfflineItemVisuals> out_visuals;
  GetVisualsForOfflineItemSync(offline_item.id, &out_visuals);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(out_visuals->icon.IsEmpty());
  EXPECT_EQ(out_visuals->icon.Size().width(), 100);
  EXPECT_EQ(out_visuals->icon.Size().height(), 100);
#else
  EXPECT_TRUE(out_visuals->icon.IsEmpty());
#endif
}

IN_PROC_BROWSER_TEST_F(
    BackgroundFetchBrowserTest,
    DISABLED_OfflineItemCollection_VerifyResourceDownloadedWhenDownloadTotalLargerThanActualSize) {
  // Starts a Background Fetch for a single to-be-downloaded file and waits for
  // the fetch to be registered with the offline items collection.
  std::vector<OfflineItem> items;
  ASSERT_NO_FATAL_FAILURE(RunScriptAndWaitForOfflineItems(
      "StartSingleFileDownloadWithBiggerThanActualDownloadTotal()", &items));
  ASSERT_EQ(items.size(), 1u);

  OfflineItem offline_item = items[0];

  // Verify that the appropriate data is being set when we start downloading.
  EXPECT_EQ(offline_item.progress.value, 0);
  EXPECT_EQ(offline_item.progress.max.value(), kDownloadTotalBytesTooHigh);
  EXPECT_EQ(offline_item.progress.unit, OfflineItemProgressUnit::PERCENTAGE);

  // Wait for the download to be completed.
  {
    base::RunLoop run_loop;
    offline_content_provider_observer_->set_finished_processing_item_callback(
        base::BindOnce(&BackgroundFetchBrowserTest::DidFinishProcessingItem,
                       base::Unretained(this), run_loop.QuitClosure(),
                       &offline_item));
    run_loop.Run();
  }

  // Download total is too high; check that we're still reporting by size,
  // but have set the max value of the progress bar to the actual download size.
  EXPECT_EQ(offline_item.state,
            offline_items_collection::OfflineItemState::COMPLETE);
  EXPECT_EQ(offline_item.progress.max.value(), offline_item.progress.value);
  EXPECT_EQ(offline_item.progress.max.value(), kDownloadedResourceSizeInBytes);
}

// The test is flaky on all platforms. https://crbug.com/40738789.
IN_PROC_BROWSER_TEST_F(
    BackgroundFetchBrowserTest,
    DISABLED_OfflineItemCollection_VerifyResourceDownloadedWhenDownloadTotalSmallerThanActualSize) {
  // Starts a Background Fetch for a single to-be-downloaded file and waits for
  // the fetch to be registered with the offline items collection.
  std::vector<OfflineItem> items;
  ASSERT_NO_FATAL_FAILURE(RunScriptAndWaitForOfflineItems(
      "StartSingleFileDownloadWithSmallerThanActualDownloadTotal()", &items));
  ASSERT_EQ(items.size(), 1u);

  OfflineItem offline_item = items[0];

  // Verify that the appropriate data is being set when we start downloading.
  EXPECT_EQ(offline_item.progress.value, 0);
  EXPECT_EQ(offline_item.progress.max.value(), kDownloadTotalBytesTooLow);
  EXPECT_EQ(offline_item.progress.unit, OfflineItemProgressUnit::PERCENTAGE);

  // Wait for the offline_item to be processed.
  {
    base::RunLoop run_loop;
    offline_content_provider_observer_->set_finished_processing_item_callback(
        base::BindOnce(&BackgroundFetchBrowserTest::DidFinishProcessingItem,
                       base::Unretained(this), run_loop.QuitClosure(),
                       &offline_item));
    run_loop.Run();
  }

  // Download total is too low; check that we cancel the download when the
  // bytes downloaded exceed downloadTotal.
  EXPECT_EQ(offline_item.state,
            offline_items_collection::OfflineItemState::CANCELLED);
}

// TODO(crbug.com/40842751): Fix flaky timeouts and re-enable.
IN_PROC_BROWSER_TEST_F(
    BackgroundFetchBrowserTest,
    DISABLED_OfflineItemCollection_VerifyResourceDownloadedWhenCorrectDownloadTotalSpecified) {
  // Starts a Background Fetch for a single to-be-downloaded file and waits for
  // the fetch to be registered with the offline items collection.

  std::vector<OfflineItem> items;
  ASSERT_NO_FATAL_FAILURE(RunScriptAndWaitForOfflineItems(
      "StartSingleFileDownloadWithCorrectDownloadTotal()", &items));
  ASSERT_EQ(items.size(), 1u);

  const OfflineItem& offline_item = items[0];

  // Verify that the appropriate data is being set when downloadTotal is
  // correctly set.
  EXPECT_EQ(offline_item.progress.value, 0);
  EXPECT_EQ(offline_item.progress.max.value(), kDownloadedResourceSizeInBytes);
  EXPECT_EQ(offline_item.progress.unit, OfflineItemProgressUnit::PERCENTAGE);
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       OfflineItemCollection_IncognitoPropagated) {
  // Starts a fetch from an incognito profile, and makes sure that the
  // OfflineItem has the appropriate fields set.
  SetUpBrowser(CreateIncognitoBrowser());

  std::vector<OfflineItem> items;
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndWaitForOfflineItems("StartSingleFileDownload()", &items));
  ASSERT_EQ(items.size(), 1u);
  ASSERT_TRUE(items[0].is_off_the_record);
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       FetchesRunToCompletionAndUpdateTitle_Fetched) {
  ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
      "RunFetchTillCompletion()", "backgroundfetchsuccess"));
  EXPECT_EQ(offline_content_provider_observer_->latest_item().state,
            offline_items_collection::OfflineItemState::COMPLETE);

  base::RunLoop().RunUntilIdle();  // Give `updateUI` a chance to propagate.
  EXPECT_TRUE(
      base::StartsWith(offline_content_provider_observer_->latest_item().title,
                       "New Fetched Title!", base::CompareCase::SENSITIVE));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       FetchesRunToCompletionAndUpdateTitle_Failed) {
  ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
      "RunFetchTillCompletionWithMissingResource()", "backgroundfetchfail"));
  EXPECT_EQ(offline_content_provider_observer_->latest_item().state,
            offline_items_collection::OfflineItemState::COMPLETE);

  base::RunLoop().RunUntilIdle();  // Give `updateUI` a chance to propagate.
  EXPECT_TRUE(
      base::StartsWith(offline_content_provider_observer_->latest_item().title,
                       "New Failed Title!", base::CompareCase::SENSITIVE));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       FetchesRunToCompletion_Upload) {
  ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
      "RunFetchTillCompletionWithUpload()", "backgroundfetchsuccess"));

  EXPECT_EQ(request_body_, "upload!");
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest, ClickEventIsDispatched) {
  ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
      "RunFetchTillCompletion()", "backgroundfetchsuccess"));
  EXPECT_EQ(offline_content_provider_observer_->latest_item().state,
            offline_items_collection::OfflineItemState::COMPLETE);

  base::RunLoop().RunUntilIdle();  // Give updates a chance to propagate.

  ASSERT_EQ(delegate_->ui_state_map_.size(), 1u);
  auto entry = delegate_->ui_state_map_.begin();
  std::string job_id = entry->first;
  auto& offline_item = entry->second.offline_item;
  EXPECT_EQ(offline_items_collection::OfflineItemState::COMPLETE,
            offline_item.state);
  background_fetch::JobDetails* job_details =
      delegate_->GetJobDetails(job_id, /*allow_null=*/true);
  ASSERT_TRUE(!!job_details);
  EXPECT_EQ(job_details->job_state,
            background_fetch::JobDetails::State::kJobComplete);

  // Simulate notification click.
  delegate_->OpenItem(
      offline_items_collection::OpenParams(
          offline_items_collection::LaunchLocation::NOTIFICATION),
      offline_item.id);

  // The offline item and JobDetails should both be deleted at this point.
  EXPECT_TRUE(delegate_->ui_state_map_.empty());
  EXPECT_FALSE(delegate_->GetJobDetails(job_id, /*allow_null=*/true));

  // Wait for click event.
  {
    base::RunLoop run_loop;
    click_event_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }
}

// TODO(crbug.com/40120187): Re-enable this test.
IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest, DISABLED_AbortFromUI) {
  std::vector<OfflineItem> items;
  // Creates a registration with more than one request.
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndWaitForOfflineItems("StartFetchWithMultipleFiles()", &items));
  ASSERT_EQ(items.size(), 1u);

  // Simulate an abort from the UI.
  delegate_->CancelDownload(items[0].id);

  // Wait for an abort event to be dispatched. This is safe because there are
  // more requests to process than the scheduler will handle, and every request
  // needs to contact the delegate. Since the abort originates from the
  // delegate, this fetch will be aborted before the fetch completes.
  // Pass in a no-op function since we only want to wait for a message at this
  // point.
  ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
      "(() => {})()", "backgroundfetchabort"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest, FetchCanBePausedAndResumed) {
  offline_content_provider_observer_->PauseOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
      "RunFetchTillCompletion()", "backgroundfetchsuccess"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       FetchRejectedWithoutPermission) {
  RevokeDownloadPermission();
  ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
      "RunFetchAnExpectAnException()",
      "This origin does not have permission to start a fetch."));
}

// TODO(crbug.com/40805915): Flaky on many platforms.
IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       DISABLED_FetchFromServiceWorkerWithAsk) {
  auto* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  DCHECK(settings_map);

  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS, CONTENT_SETTING_ASK);

  // The fetch starts in a paused state.
  std::vector<OfflineItem> items;
  ASSERT_NO_FATAL_FAILURE(RunScriptAndWaitForOfflineItems(
      "StartFetchFromServiceWorkerNoWait()", &items));
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].state,
            offline_items_collection::OfflineItemState::PAUSED);
}

// TODO(crbug.com/40805915): Flaky on many platforms.
IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       DISABLED_FetchFromChildFrameWithPermissions) {
  // Give the needed permissions. The fetch should still start in a paused
  // state.
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  // The fetch starts in a paused state.
  std::vector<OfflineItem> items;
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndWaitForOfflineItems("StartFetchFromIframeNoWait()", &items));
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].state,
            offline_items_collection::OfflineItemState::PAUSED);
}

// TODO(crbug.com/40805915): Flaky on many platforms.
IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       DISABLED_FetchFromChildFrameWithAsk) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS, CONTENT_SETTING_ASK);

  // The fetch starts in a paused state.
  std::vector<OfflineItem> items;
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndWaitForOfflineItems("StartFetchFromIframeNoWait()", &items));
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].state,
            offline_items_collection::OfflineItemState::PAUSED);
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchBrowserTest,
                       FetchFromChildFrameWithMissingPermissions) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_BLOCK);
  ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
      "StartFetchFromIframe()", "permissionerror"));
}

class BackgroundFetchKillswitchBrowserTest
    : public BackgroundFetchBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  BackgroundFetchKillswitchBrowserTest() {
    if (IsRestrictBackgroundFetchFromServiceWorkerEnabled()) {
      scoped_feature_list_.InitAndEnableFeature(
          blink::features::kRestrictBackgroundFetchFromServiceWorker);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          blink::features::kRestrictBackgroundFetchFromServiceWorker);
    }
  }

 protected:
  bool IsRestrictBackgroundFetchFromServiceWorkerEnabled() {
    return GetParam();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         BackgroundFetchKillswitchBrowserTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_P(BackgroundFetchKillswitchBrowserTest,
                       FetchFromServiceWorker) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);
  base::HistogramTester histogram_tester;
  if (IsRestrictBackgroundFetchFromServiceWorkerEnabled()) {
    // If killswitch is enabled, the fetch should fail with a permission error.
    ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
        "StartFetchFromServiceWorker()", "permissionerror"));
    content::FetchHistogramsFromChildProcesses();
    metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
    histogram_tester.ExpectUniqueSample(
        "ServiceWorker.BackgroundFetch.FetchStatus", 1 /* kDisallowed */, 1);
  } else {
    // If killswitch is disabled, the fetch should succeed.
    offline_content_provider_observer_->ResumeOnNextUpdate();
    ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
        "StartFetchFromServiceWorker()", "backgroundfetchsuccess"));
    content::FetchHistogramsFromChildProcesses();
    metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
    histogram_tester.ExpectUniqueSample(
        "ServiceWorker.BackgroundFetch.FetchStatus",
        2 /* kAllowedByFeatureFlag */, 1);

    // Revoke Automatic Downloads permission.
    SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                  CONTENT_SETTING_BLOCK);

    // This should fail without the Automatic Downloads permission.
    ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(
        "StartFetchFromServiceWorker()", "permissionerror"));
  }
}

class BackgroundFetchLocalNetworkAccessBrowserTest
    : public BackgroundFetchBrowserTest {
 public:
  BackgroundFetchLocalNetworkAccessBrowserTest() {
    base::FieldTrialParams lna_params;
    lna_params["LocalNetworkAccessChecksWarn"] = "false";

    base::FieldTrialParams download_params;
    // Set the DownloadService retry delay to 0 to prevent a 20-second timeout
    // delay when a background fetch correctly fails due to Local Network Access
    // restrictions.
    download_params["retry_delay_ms"] = "0";

    feature_list_.InitWithFeaturesAndParameters(
        {{network::features::kLocalNetworkAccessChecks, lna_params},
         {download::kDownloadServiceFeature, download_params},
         {features::kBackgroundFetchLocalNetworkAccess, {}}},
        {blink::features::kRestrictBackgroundFetchFromServiceWorker});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    BackgroundFetchBrowserTest::SetUpCommandLine(command_line);

    public_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    public_server_->AddDefaultHandlers(GetChromeTestDataDir());
    public_server_->RegisterRequestHandler(base::BindRepeating(
        &BackgroundFetchBrowserTest::HandleRequest, base::Unretained(this)));
    ASSERT_TRUE(public_server_->Start());

    loopback_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    loopback_server_->AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(loopback_server_->Start());

    network::AddIpAddressSpaceOverridesToCommandLine(
        {network::GenerateIpAddressSpaceOverride(
             *public_server_, network::mojom::IPAddressSpace::kPublic),
         network::GenerateIpAddressSpaceOverride(
             *loopback_server_, network::mojom::IPAddressSpace::kLoopback)},
        *command_line);
  }

  void SetUpBrowser(BrowserWindowInterface* browser) override {
    set_active_browser(browser);
    // Load the helper page that helps drive these tests.
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser, public_server_->GetURL(kHelperPage)));

    // Register the Service Worker that's required for Background Fetch. The
    // behavior without an activated worker is covered by WPTs.
    ASSERT_EQ("ok - service worker registered",
              RunScript("RegisterServiceWorker()"));

    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

  void SetPermissionForOrigin(ContentSettingsType content_type,
                              ContentSetting setting,
                              const GURL& origin) {
    auto* settings_map =
        HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
    DCHECK(settings_map);

    ContentSettingsPattern host_pattern =
        ContentSettingsPattern::FromURL(origin);

    settings_map->SetContentSettingCustomScope(
        host_pattern, ContentSettingsPattern::Wildcard(), content_type,
        setting);
  }

 protected:
  std::unique_ptr<net::EmbeddedTestServer> public_server_;
  std::unique_ptr<net::EmbeddedTestServer> loopback_server_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(BackgroundFetchLocalNetworkAccessBrowserTest, Fetch) {
  SetPermissionForOrigin(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                         CONTENT_SETTING_ALLOW, public_server_->base_url());

  GURL loopback_url =
      loopback_server_->GetURL("/background_fetch/types_of_cheese_cors.txt");
  std::string script =
      "StartFetchFromWindowWithUrl('" + loopback_url.spec() + "');";

  // The fetch should fail because of Local Network Access restrictions.
  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchfail"));

  // Give the needed Local Network Access permission.
  SetPermissionForOrigin(ContentSettingsType::LOOPBACK_NETWORK,
                         CONTENT_SETTING_ALLOW, public_server_->base_url());

  // Now the fetch should succeed.
  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchsuccess"));
}

class BackgroundFetchCorsBrowserTest : public BackgroundFetchBrowserTest {
 public:
  BackgroundFetchCorsBrowserTest() {
    base::FieldTrialParams download_params;
    // Set a minimal DownloadService retry delay to prevent a 20-second timeout
    // delay when a background fetch correctly fails due to CORS
    // restrictions.
    download_params["retry_delay_ms"] = "20";

    feature_list_.InitWithFeaturesAndParameters(
        {{download::kDownloadServiceFeature, download_params}}, {});
  }

  void SetUpOnMainThread() override {
    cross_origin_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    cross_origin_server_->RegisterRequestHandler(base::BindRepeating(
        &BackgroundFetchCorsBrowserTest::HandleCrossOriginRequest,
        base::Unretained(this)));
    cross_origin_server_->AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(StartServerWithPersistedPort(
        cross_origin_server_.get(),
        browser()->GetProfile()->GetPath().AppendASCII(
            "cross_origin_server_port.txt")));

    BackgroundFetchBrowserTest::SetUpOnMainThread();
  }

 protected:
  std::unique_ptr<net::test_server::HttpResponse> HandleCrossOriginRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url != "/resumable_cors") {
      return nullptr;
    }
    if (interrupt_resumable_cors_request_.load()) {
      std::string headers =
          "HTTP/1.1 200 OK\r\n"
          "Access-Control-Allow-Origin: *\r\n"
          "ETag: \"12345\"\r\n"
          "Accept-Ranges: bytes\r\n"
          "Content-Length: 82\r\n\r\n";
      return std::make_unique<net::test_server::RawHttpResponse>(headers,
                                                                 "0123456789");
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->AddCustomHeader("Access-Control-Allow-Origin", "*");
    response->AddCustomHeader("ETag", "\"12345\"");
    response->set_content(std::string(82, 'a'));
    return response;
  }

  std::atomic<bool> interrupt_resumable_cors_request_{false};
  std::unique_ptr<net::EmbeddedTestServer> cross_origin_server_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       FailsWithoutCorsHeaders) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  GURL cross_origin_url =
      cross_origin_server_->GetURL("/background_fetch/types_of_cheese.txt");
  std::string script =
      "StartFetchFromWindowWithUrl('" + cross_origin_url.spec() + "')";

  // The fetch should fail because of CORS restrictions.
  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchfail"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       SucceedsWithCorsHeaders) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  GURL cross_origin_url = cross_origin_server_->GetURL(
      "/background_fetch/types_of_cheese_cors.txt");
  std::string script =
      "StartFetchFromWindowWithUrl('" + cross_origin_url.spec() + "')";

  // The fetch should succeed because the response has CORS headers.
  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchsuccess"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       FailsOnCrossOriginRedirectWithoutCorsHeaders) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  GURL cross_origin_url =
      cross_origin_server_->GetURL("/background_fetch/types_of_cheese.txt");
  GURL redirect_url =
      https_server()->GetURL("/server-redirect?" + cross_origin_url.spec());
  std::string script =
      "StartFetchFromWindowWithUrl('" + redirect_url.spec() + "')";

  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchfail"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       SucceedsOnCrossOriginRedirectWithCorsHeaders) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  GURL cross_origin_url = cross_origin_server_->GetURL(
      "/background_fetch/types_of_cheese_cors.txt");
  GURL redirect_url =
      https_server()->GetURL("/server-redirect?" + cross_origin_url.spec());
  std::string script =
      "StartFetchFromWindowWithUrl('" + redirect_url.spec() + "')";

  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchsuccess"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       FailsWithCustomHeaderWithoutPreflight) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  GURL cross_origin_url = cross_origin_server_->GetURL(
      "/background_fetch/types_of_cheese_cors.txt");
  std::string script = "StartFetchFromWindowWithCustomHeader('" +
                       cross_origin_url.spec() +
                       "', 'X-Custom-Header', 'SecretValue')";

  // The preflight OPTIONS request will not authorize X-Custom-Header, so the
  // cross-origin fetch must fail.
  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchfail"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       FailsWithCredentialsIncludeAgainstWildcardOrigin) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  GURL cross_origin_url = cross_origin_server_->GetURL(
      "/background_fetch/types_of_cheese_cors.txt");
  std::string script = "StartFetchFromWindowWithOptions('" +
                       cross_origin_url.spec() + "', {credentials: 'include'})";

  // A cross-origin request with credentials mode 'include' against an endpoint
  // returning Access-Control-Allow-Origin: * must be blocked by CORS rules.
  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchfail"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       SucceedsWithCredentialsOmitAgainstWildcardOrigin) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  GURL cross_origin_url = cross_origin_server_->GetURL(
      "/background_fetch/types_of_cheese_cors.txt");
  std::string script = "StartFetchFromWindowWithOptions('" +
                       cross_origin_url.spec() + "', {credentials: 'omit'})";

  // When credentials mode is explicitly 'omit', the request succeeds against
  // an endpoint returning Access-Control-Allow-Origin: *.
  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchsuccess"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       CrossOriginResponseTypeIsCors) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  GURL cross_origin_url = cross_origin_server_->GetURL(
      "/background_fetch/types_of_cheese_cors.txt");
  std::string script = "StartFetchFromWindowAndCheckResponseType('" +
                       cross_origin_url.spec() + "')";

  // Verify that cross-origin fetched resources have response.type == 'cors',
  // rather than 'default' or 'basic', preventing non-CORS header exposure.
  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(script, "cors"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       NonCorsExposedHeaderNotExposed) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  GURL cross_origin_url = cross_origin_server_->GetURL(
      "/background_fetch/types_of_cheese_cors.txt");
  std::string script = "StartFetchFromWindowAndCheckSecretHeader('" +
                       cross_origin_url.spec() + "')";

  // Verify that X-Secret-Server-Header, which is not in the CORS safelist or
  // Access-Control-Expose-Headers, is filtered out and inaccessible in JS.
  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(RunScriptAndCheckResultingMessage(script, "null"));
}

// Regression test for crbug.com/574059465: Ensure that when a cross-origin
// Background Fetch with a small downloadTotal fails CORS on the initial
// attempt, subsequent retries preserve the CORS request mode and do not
// download the response body or crash when cancelling the job.
IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       FailsWithoutCorsHeadersAndSmallDownloadTotal) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  GURL cross_origin_url =
      cross_origin_server_->GetURL("/background_fetch/types_of_cheese.txt");
  std::string script = "StartFetchFromWindowWithFetchOptions('" +
                       cross_origin_url.spec() + "', {downloadTotal: 4})";

  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchfail"));
}

// Regression test for crbug.com/574059465: Ensure that if an initial download
// attempt fails before receiving response headers and a subsequent retry
// exceeds downloadTotal, cancelling the job with a null response does not
// crash in BackgroundFetchRequestInfo::SetResult.
IN_PROC_BROWSER_TEST_F(
    BackgroundFetchCorsBrowserTest,
    FailsWhenRetryExceedsDownloadTotalAfterInitialFailureWithoutHeaders) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  std::atomic<int> request_count{0};
  net::EmbeddedTestServer retry_server(net::EmbeddedTestServer::TYPE_HTTPS);
  retry_server.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/retry_exceeds_total") {
          return nullptr;
        }
        if (request_count.fetch_add(1) == 0) {
          // Close the socket without sending headers on the first attempt so
          // the download is interrupted with empty response_headers_.
          return std::make_unique<net::test_server::RawHttpResponse>("", "");
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->AddCustomHeader("Access-Control-Allow-Origin", "*");
        response->set_content("Response body larger than downloadTotal");
        return response;
      }));
  ASSERT_TRUE(retry_server.Start());

  GURL url = retry_server.GetURL("/retry_exceeds_total");
  std::string script = "StartFetchFromWindowWithFetchOptions('" + url.spec() +
                       "', {downloadTotal: 4})";

  offline_content_provider_observer_->ResumeOnNextUpdate();
  ASSERT_NO_FATAL_FAILURE(
      RunScriptAndCheckResultingMessage(script, "backgroundfetchfail"));
  EXPECT_GE(request_count.load(), 2);
}

namespace {

class InterruptAndPauseDownloadObserver
    : public content::DownloadManager::Observer,
      public download::DownloadItem::Observer {
 public:
  InterruptAndPauseDownloadObserver(content::DownloadManager* manager,
                                    BackgroundFetchDelegateImpl* delegate)
      : manager_(manager), delegate_(delegate) {
    manager_->AddObserver(this);
  }

  ~InterruptAndPauseDownloadObserver() override {
    if (download_item_) {
      download_item_->RemoveObserver(this);
    }
    if (manager_) {
      manager_->RemoveObserver(this);
    }
  }

  void set_offline_item_id(const ContentId& id) {
    offline_item_id_ = id;
    MaybePauseAndQuit();
  }

  void Wait() { run_loop_.Run(); }

  // content::DownloadManager::Observer:
  void OnDownloadCreated(content::DownloadManager* manager,
                         download::DownloadItem* item) override {
    if (!download_item_) {
      download_item_ = item;
      download_item_->AddObserver(this);
      MaybePauseAndQuit();
    }
  }

  void ManagerGoingDown(content::DownloadManager* manager) override {
    manager_->RemoveObserver(this);
    manager_ = nullptr;
  }

  // download::DownloadItem::Observer:
  void OnDownloadUpdated(download::DownloadItem* item) override {
    MaybePauseAndQuit();
  }

  void OnDownloadDestroyed(download::DownloadItem* item) override {
    download_item_->RemoveObserver(this);
    download_item_ = nullptr;
  }

 private:
  void MaybePauseAndQuit() {
    if (!download_item_ || offline_item_id_.id.empty()) {
      return;
    }
    if (download_item_->GetState() == download::DownloadItem::INTERRUPTED) {
      if (!paused_called_) {
        paused_called_ = true;
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(&BackgroundFetchDelegateImpl::PauseDownload,
                           base::Unretained(delegate_), offline_item_id_));
      }
      if (download_item_->IsPaused()) {
        run_loop_.Quit();
      }
    }
  }

  raw_ptr<content::DownloadManager> manager_ = nullptr;
  raw_ptr<BackgroundFetchDelegateImpl> delegate_ = nullptr;
  raw_ptr<download::DownloadItem> download_item_ = nullptr;
  ContentId offline_item_id_;
  bool paused_called_ = false;
  base::RunLoop run_loop_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       PRE_ResumesAfterRestartWithCorsHeaders) {
  interrupt_resumable_cors_request_.store(true);
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  InterruptAndPauseDownloadObserver observer(
      browser()->GetProfile()->GetDownloadManager(), delegate_);

  GURL cross_origin_url = cross_origin_server_->GetURL("/resumable_cors");
  std::vector<OfflineItem> items;
  std::string script =
      "navigator.serviceWorker.ready.then(reg => "
      "reg.backgroundFetch.fetch('bg-fetch-id', '" +
      cross_origin_url.spec() + "')).then(() => 'ok')";
  ASSERT_NO_FATAL_FAILURE(RunScriptAndWaitForOfflineItems(script, &items));
  ASSERT_EQ(items.size(), 1u);

  observer.set_offline_item_id(items[0].id);
  observer.Wait();

  content::RunAllTasksUntilIdle();
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchCorsBrowserTest,
                       ResumesAfterRestartWithCorsHeaders) {
  SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                CONTENT_SETTING_ALLOW);

  offline_items_collection::OfflineContentAggregator* aggregator =
      OfflineContentAggregatorFactory::GetInstance()->GetForKey(
          browser()->GetProfile()->GetProfileKey());

  ContentId bg_fetch_id;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    std::vector<OfflineItem> items;
    base::RunLoop run_loop;
    aggregator->GetAllItems(base::BindLambdaForTesting(
        [&](const std::vector<OfflineItem>& all_items) {
          items = all_items;
          run_loop.Quit();
        }));
    run_loop.Run();
    for (const auto& item : items) {
      if (item.id.name_space == "background_fetch" &&
          item.state == offline_items_collection::OfflineItemState::PAUSED) {
        bg_fetch_id = item.id;
        return true;
      }
    }
    return false;
  }));

  ASSERT_EQ("ok",
            RunScript("window.resumeResultPromise = new Promise(resolve => {"
                      "  navigator.serviceWorker.addEventListener('message', "
                      "    e => resolve(e.data), {once: true});"
                      "}); 'ok'"));

  delegate_->ResumeDownload(bg_fetch_id);

  EXPECT_EQ("backgroundfetchsuccess", RunScript("window.resumeResultPromise"));
}

class BackgroundFetchIncognitoCorsBrowserTest
    : public BackgroundFetchBrowserTest {
 public:
  BackgroundFetchIncognitoCorsBrowserTest() {
    base::FieldTrialParams download_params;
    download_params["start_up_delay_ms"] = "0";
    feature_list_.InitWithFeaturesAndParameters(
        {{download::kDownloadServiceFeature, download_params}}, {});
  }

  void SetUpOnMainThread() override {
    content::NetworkConnectionChangeSimulator().SetConnectionType(
        net::NetworkChangeNotifier::CONNECTION_ETHERNET);
    host_resolver()->AddRule("*", "127.0.0.1");

    origin_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    origin_server_->SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    origin_server_->RegisterRequestMonitor(base::BindRepeating(
        &BackgroundFetchIncognitoCorsBrowserTest::MonitorRequest,
        base::Unretained(this)));
    origin_server_->AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(origin_server_->Start());

    BackgroundFetchBrowserTest::SetUpOnMainThread();
  }

  void SetUpBrowser(BrowserWindowInterface* browser) override {
    // Defer Incognito window creation until the test body: host_resolver()
    // rules are not synced to the out-of-process Network Service until after
    // SetUpOnMainThread() returns.
    set_active_browser(browser);
  }

  void TearDownOnMainThread() override {
    if (origin_server_) {
      ASSERT_TRUE(origin_server_->ShutdownAndWaitUntilComplete());
    }
    BackgroundFetchBrowserTest::TearDownOnMainThread();
  }

 protected:
  void SetUpIncognitoBrowser() {
    BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
    set_active_browser(incognito_browser);
    delegate_ = static_cast<BackgroundFetchDelegateImpl*>(
        incognito_browser->GetProfile()->GetBackgroundFetchDelegate());
    ASSERT_TRUE(delegate_);
    offline_content_provider_observer_->set_delegate(delegate_);

    ASSERT_TRUE(content::SetCookie(
        incognito_browser->GetProfile(),
        origin_server_->GetURL("account.a.test", "/"),
        "account_session=sample-token; HttpOnly; SameSite=Strict; Path=/; "
        "Secure"));
    ASSERT_TRUE(content::SetCookie(
        incognito_browser->GetProfile(),
        origin_server_->GetURL("site.a.test", "/"),
        "site_session=site-token; HttpOnly; SameSite=Strict; Path=/; Secure"));

    auto* settings_map = HostContentSettingsMapFactory::GetForProfile(
        incognito_browser->GetProfile());
    ASSERT_TRUE(settings_map);
    settings_map->SetContentSettingCustomScope(
        ContentSettingsPattern::FromURL(
            origin_server_->GetURL("site.a.test", "/")),
        ContentSettingsPattern::Wildcard(),
        ContentSettingsType::AUTOMATIC_DOWNLOADS, CONTENT_SETTING_ALLOW);

    content::WebContents* web_contents =
        incognito_browser->GetTabStripModel()->GetActiveWebContents();
    ASSERT_TRUE(content::NavigateToURL(
        web_contents, origin_server_->GetURL("site.a.test", kHelperPage)));
    ASSERT_EQ("ok - service worker registered",
              RunScript("RegisterServiceWorker()"));

    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

  content::EvalJsResult RunFetchAndGetMessage(const std::string& fetch_id,
                                              const GURL& url,
                                              const std::string& options_js) {
    offline_content_provider_observer_->Reset();
    offline_content_provider_observer_->ResumeOnNextUpdate();
    const std::string script = content::JsReplace(
        "navigator.serviceWorker.ready.then(reg => {"
        "  const msgPromise = new Promise(resolve => {"
        "    navigator.serviceWorker.addEventListener("
        "      'message', e => resolve(e.data), {once: true});"
        "  });"
        "  const req = new Request($1, " +
            options_js +
            ");"
            "  return reg.backgroundFetch.fetch($2, req).then(() => "
            "msgPromise);"
            "})",
        url.spec(), fetch_id);
    return RunScript(script);
  }

  void MonitorRequest(const net::test_server::HttpRequest& request) {
    const GURL& url = request.GetURL();
    if (url.GetPath() == "/defaultresponse" &&
        request.method != net::test_server::METHOD_OPTIONS) {
      preflight_target_requests_received_.fetch_add(1);
    }
    if (url.GetPath() == "/set-header") {
      auto cookie_it = request.headers.find("Cookie");
      if (cookie_it != request.headers.end() &&
          cookie_it->second.find("account_session=sample-token") !=
              std::string::npos) {
        credentialed_endpoint_saw_cookie_.store(true);
      }
    }
  }

  base::test::ScopedFeatureList feature_list_;
  std::atomic<int> preflight_target_requests_received_{0};
  std::atomic<bool> credentialed_endpoint_saw_cookie_{false};
  std::unique_ptr<net::EmbeddedTestServer> origin_server_;
};

IN_PROC_BROWSER_TEST_F(BackgroundFetchIncognitoCorsBrowserTest,
                       CredentialsOmitDoesNotSendCookies) {
  ASSERT_NO_FATAL_FAILURE(SetUpIncognitoBrowser());
  GURL target = origin_server_->GetURL(
      "account.a.test", "/echoheader?Cookie&Sec-Fetch-Mode&Sec-Fetch-Site");
  EXPECT_EQ("None\ncors\nsame-site",
            RunFetchAndGetMessage("check-response-body-omit", target,
                                  "{mode: 'cors', credentials: 'omit'}"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchIncognitoCorsBrowserTest,
                       CredentialsSameOriginDoesNotSendCrossOriginCookies) {
  ASSERT_NO_FATAL_FAILURE(SetUpIncognitoBrowser());
  GURL target = origin_server_->GetURL(
      "account.a.test", "/echoheader?Cookie&Sec-Fetch-Mode&Sec-Fetch-Site");
  EXPECT_EQ(
      "None\ncors\nsame-site",
      RunFetchAndGetMessage("check-response-body-same-origin", target,
                            "{mode: 'cors', credentials: 'same-origin'}"));
}

IN_PROC_BROWSER_TEST_F(BackgroundFetchIncognitoCorsBrowserTest,
                       CorsEnforcementAndRedirects) {
  ASSERT_NO_FATAL_FAILURE(SetUpIncognitoBrowser());
  GURL wildcard_url = origin_server_->GetURL(
      "account.a.test", "/echoheader?Cookie&Sec-Fetch-Mode&Sec-Fetch-Site");
  EXPECT_EQ("backgroundfetchfail",
            RunFetchAndGetMessage("include-wildcard", wildcard_url,
                                  "{mode: 'cors', credentials: 'include'}"));

  GURL no_cors_url = origin_server_->GetURL(
      "account.a.test", "/background_fetch/types_of_cheese.txt");
  EXPECT_EQ("backgroundfetchfail",
            RunFetchAndGetMessage("no-cors", no_cors_url,
                                  "{mode: 'cors', credentials: 'omit'}"));

  GURL preflight_url =
      origin_server_->GetURL("account.a.test", "/defaultresponse");
  EXPECT_EQ("backgroundfetchfail",
            RunFetchAndGetMessage("custom-header-preflight", preflight_url,
                                  "{mode: 'cors', credentials: 'omit', "
                                  "headers: {'X-Custom-Header': '1'}}"));
  EXPECT_EQ(0, preflight_target_requests_received_.load());

  GURL redirect_put_url = origin_server_->GetURL(
      "site.a.test", "/no-cors-server-redirect-307?" + preflight_url.spec());
  EXPECT_EQ("backgroundfetchfail",
            RunFetchAndGetMessage(
                "redirect-307-put", redirect_put_url,
                "{method: 'PUT', mode: 'cors', credentials: 'omit', "
                "headers: {'Content-Type': 'application/json', "
                "'X-Custom-Header': '1'}, body: '{}'}"));
  EXPECT_EQ(0, preflight_target_requests_received_.load());

  GURL cross_origin_redirect_url = origin_server_->GetURL(
      "b.test", "/no-cors-server-redirect-302?" + wildcard_url.spec());
  EXPECT_EQ("backgroundfetchfail",
            RunFetchAndGetMessage("redirect-no-cors", cross_origin_redirect_url,
                                  "{mode: 'cors', credentials: 'omit'}"));

  GURL same_origin_redirect_url = origin_server_->GetURL(
      "site.a.test", "/no-cors-server-redirect-302?" + wildcard_url.spec());
  EXPECT_EQ("None\ncors\nsame-site",
            RunFetchAndGetMessage(
                "check-response-body-redirect", same_origin_redirect_url,
                "{mode: 'cors', credentials: 'same-origin'}"));
}

IN_PROC_BROWSER_TEST_F(
    BackgroundFetchIncognitoCorsBrowserTest,
    SameOriginAndCredentialedCrossOriginRequestsIncludeCookies) {
  ASSERT_NO_FATAL_FAILURE(SetUpIncognitoBrowser());
  GURL same_origin_url =
      origin_server_->GetURL("site.a.test", "/echoheader?Cookie");
  EXPECT_EQ("site_session=site-token",
            RunFetchAndGetMessage("check-response-body-self", same_origin_url,
                                  "{credentials: 'same-origin'}"));

  GURL credentialed_url = origin_server_->GetURL(
      "account.a.test",
      "/set-header?Access-Control-Allow-Origin: " +
          origin_server_->GetOrigin("site.a.test").Serialize() +
          "&Access-Control-Allow-Credentials: true");
  EXPECT_EQ("backgroundfetchsuccess",
            RunFetchAndGetMessage("credentialed", credentialed_url,
                                  "{mode: 'cors', credentials: 'include'}"));
  EXPECT_TRUE(credentialed_endpoint_saw_cookie_.load());
}

class BackgroundFetchParallelDownloadCorsBrowserTest
    : public BackgroundFetchBrowserTest {
 public:
  static constexpr size_t kResourceBytes = 4096;
  static constexpr size_t kInitialChunkBytes = 1024;
  static constexpr char kResourcePath[] = "/parallel_resource";

  BackgroundFetchParallelDownloadCorsBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{download::kDownloadServiceFeature,
          {{"retry_delay_ms", "20"},
           {"start_up_delay_ms", "0"},
           {"network_change_delay_ms", "0"}}},
         {download::features::kParallelDownloading,
          {{download::kMinSliceSizeFinchKey, "1"},
           {download::kParallelRequestCountFinchKey, "3"},
           {download::kParallelRequestDelayFinchKey, "0"},
           {download::kParallelRequestRemainingTimeFinchKey, "0"}}}},
        {});
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    content::NetworkConnectionChangeSimulator().SetConnectionType(
        net::NetworkChangeNotifier::ConnectionType::CONNECTION_ETHERNET);

    cross_origin_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    cross_origin_server_->SetSSLConfig(
        net::EmbeddedTestServer::CERT_TEST_NAMES);
    cross_origin_server_->RegisterRequestMonitor(base::BindRepeating(
        &BackgroundFetchParallelDownloadCorsBrowserTest::MonitorRequest,
        base::Unretained(this)));
    initial_response_ =
        std::make_unique<net::test_server::ControllableHttpResponse>(
            cross_origin_server_.get(), kResourcePath);
    ASSERT_TRUE(cross_origin_server_->Start());

    BackgroundFetchBrowserTest::SetUpOnMainThread();
  }

  void TearDownOnMainThread() override {
    if (cross_origin_server_ && cross_origin_server_->Started()) {
      EXPECT_TRUE(cross_origin_server_->ShutdownAndWaitUntilComplete());
    }
    initial_response_.reset();
    BackgroundFetchBrowserTest::TearDownOnMainThread();
  }

 protected:
  void RunCrossSiteBackgroundFetchWithoutParallelization(
      std::string_view credentials_mode) {
    SetPermission(ContentSettingsType::AUTOMATIC_DOWNLOADS,
                  CONTENT_SETTING_ALLOW);
    ASSERT_TRUE(content::SetCookie(
        browser()->GetProfile(), cross_origin_server_->GetURL("b.test", "/"),
        "session_id=authenticated; Path=/; SameSite=Strict; HttpOnly; Secure"));

    const GURL cross_site_url =
        cross_origin_server_->GetURL("b.test", kResourcePath);
    const std::string script = content::JsReplace(
        "window.parallelBodyPromise = new Promise(resolve => {"
        "  navigator.serviceWorker.addEventListener("
        "      'message', e => resolve(e.data), {once: true});"
        "});"
        "navigator.serviceWorker.startMessages();"
        "navigator.serviceWorker.ready.then(reg =>"
        "  reg.backgroundFetch.fetch('check-parallel-response-body',"
        "      new Request($1, {mode: 'cors', credentials: $2}))"
        ").then(() => 'ok');",
        cross_site_url, credentials_mode);

    offline_content_provider_observer_->ResumeOnNextUpdate();
    ASSERT_EQ("ok", RunScript(script));

    initial_response_->WaitForRequest();
    ASSERT_FALSE(initial_response_->http_request()->headers.contains("Cookie"));
    initial_response_->Send(
        "HTTP/1.1 200 OK\r\n"
        "Connection: close\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Accept-Ranges: bytes\r\n"
        "ETag: \"parallel-bgfetch-etag\"\r\n"
        "Last-Modified: Tue, 15 Nov 1994 12:45:26 GMT\r\n"
        "Cache-Control: no-store\r\n"
        "Content-Length: " +
        base::NumberToString(kResourceBytes) + "\r\n\r\n" +
        std::string(kInitialChunkBytes, 'P'));

    // Wait until the initial chunk is written and the download file is
    // initialized, which is when ParallelDownloadJob would spawn slices.
    content::DownloadManager* download_manager =
        browser()->GetProfile()->GetDownloadManager();
    download::DownloadItem* download_item = nullptr;
    ASSERT_TRUE(base::test::RunUntil([&]() {
      download::SimpleDownloadManager::DownloadVector downloads;
      download_manager->GetAllDownloads(&downloads);
      for (download::DownloadItem* item : downloads) {
        if (item->GetURL() == cross_site_url &&
            item->GetReceivedBytes() >=
                static_cast<int64_t>(kInitialChunkBytes)) {
          download_item = item;
          return true;
        }
      }
      return false;
    }));
    EXPECT_FALSE(download_item->IsParallelDownload());
    content::RunAllTasksUntilIdle();

    initial_response_->Send(
        std::string(kResourceBytes - kInitialChunkBytes, 'P'));
    initial_response_->Done();

    EXPECT_EQ("cors:len=4096:auth=false:pub=true",
              RunScript("window.parallelBodyPromise"));
    EXPECT_EQ(1, request_count_.load());
    EXPECT_EQ(0, range_request_count_.load());
    EXPECT_EQ(0, cookie_request_count_.load());
    EXPECT_EQ(0, navigate_mode_request_count_.load());
  }

 private:
  void MonitorRequest(const net::test_server::HttpRequest& request) {
    if (request.relative_url != kResourcePath) {
      return;
    }
    request_count_.fetch_add(1);
    if (request.headers.contains("Range")) {
      range_request_count_.fetch_add(1);
    }
    if (request.headers.contains("Cookie")) {
      cookie_request_count_.fetch_add(1);
    }
    if (auto it = request.headers.find("Sec-Fetch-Mode");
        it != request.headers.end() && it->second == "navigate") {
      navigate_mode_request_count_.fetch_add(1);
    }
  }

  base::test::ScopedFeatureList feature_list_;
  std::atomic<int> request_count_{0};
  std::atomic<int> range_request_count_{0};
  std::atomic<int> cookie_request_count_{0};
  std::atomic<int> navigate_mode_request_count_{0};
  std::unique_ptr<net::test_server::ControllableHttpResponse> initial_response_;
  std::unique_ptr<net::EmbeddedTestServer> cross_origin_server_;
};

IN_PROC_BROWSER_TEST_F(BackgroundFetchParallelDownloadCorsBrowserTest,
                       PreservesCredentialsOmitWhenParallelDownloadEnabled) {
  RunCrossSiteBackgroundFetchWithoutParallelization("omit");
}

IN_PROC_BROWSER_TEST_F(
    BackgroundFetchParallelDownloadCorsBrowserTest,
    PreservesCredentialsSameOriginWhenParallelDownloadEnabled) {
  RunCrossSiteBackgroundFetchWithoutParallelization("same-origin");
}
