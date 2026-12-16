// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/content/browser/interstitials/ui_manager.h"

#include <memory>
#include <optional>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/prefs/testing_pref_service.h"
#include "components/safe_browsing/content/browser/interstitials/content_unsafe_resource_util.h"
#include "components/safe_browsing/content/browser/interstitials/safe_browsing_blocking_page.h"
#include "components/safe_browsing/content/browser/interstitials/safe_browsing_blocking_page_factory.h"
#include "components/safe_browsing/content/browser/interstitials/safe_browsing_controller_client.h"
#include "components/safe_browsing/content/browser/triggers/trigger_manager.h"
#include "components/safe_browsing/content/browser/url_checker/async_check_tracker.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"
#include "components/safe_browsing/core/browser/db/util.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/security_interstitials/content/security_interstitial_controller_client.h"
#include "components/security_interstitials/content/security_interstitial_tab_helper.h"
#include "components/security_interstitials/content/settings_page_helper.h"
#include "components/security_interstitials/core/base_safe_browsing_error_ui.h"
#include "components/security_interstitials/core/metrics_helper.h"
#include "components/security_interstitials/core/unsafe_resource.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "services/network/public/cpp/cross_thread_pending_shared_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

using content::BrowserThread;

static const char* kGoodURL = "https://www.good.com";
static const char* kGoodIpAddress = "http://1.2.3.4/";
static const char* kBadURL = "https://www.malware.com";
static const char* kBadURLWithAlternateScheme = "http://www.malware.com";
static const char* kBadURLWithPath = "https://www.malware.com/index.html";
static const char* kIpAddress = "https://195.127.0.11/uploads";
static const char* kIpAddressAlternatePathAndScheme =
    "http://195.127.0.11/otherPath";
static const char* kRedirectURL = "https://www.test1.com";
static const char* kAnotherRedirectURL = "https://www.test2.com";

namespace safe_browsing {

class SafeBrowsingCallbackWaiter {
 public:
  SafeBrowsingCallbackWaiter() = default;

  bool callback_called() const { return callback_called_; }
  bool proceed() const { return proceed_; }
  bool showed_interstitial() const { return showed_interstitial_; }
  bool has_post_commit_interstitial_skipped() const {
    return has_post_commit_interstitial_skipped_;
  }

  void OnBlockingPageDone(
      security_interstitials::UnsafeResource::UrlCheckResult result) {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    callback_called_ = true;
    proceed_ = result.proceed;
    showed_interstitial_ = result.showed_interstitial;
    has_post_commit_interstitial_skipped_ =
        result.has_post_commit_interstitial_skipped;
    loop_.Quit();
  }

  void WaitForCallback() {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    loop_.Run();
  }

 private:
  bool callback_called_ = false;
  bool proceed_ = false;
  bool showed_interstitial_ = false;
  bool has_post_commit_interstitial_skipped_ = false;
  base::RunLoop loop_;
};

// A test blocking page that does not create windows.
class TestSafeBrowsingBlockingPage : public SafeBrowsingBlockingPage {
 public:
  TestSafeBrowsingBlockingPage(BaseUIManager* manager,
                               content::WebContents* web_contents,
                               const GURL& main_frame_url,
                               const UnsafeResourceList& unsafe_resources,
                               bool is_proceed_anyway_disabled = false,
                               TriggerManager* trigger_manager = nullptr)
      : SafeBrowsingBlockingPage(
            manager,
            web_contents,
            main_frame_url,
            unsafe_resources,
            std::make_unique<safe_browsing::SafeBrowsingControllerClient>(
                web_contents,
                std::make_unique<security_interstitials::MetricsHelper>(
                    unsafe_resources[0].url,
                    BaseBlockingPage::GetReportingInfo(
                        unsafe_resources,
                        /*blocked_page_shown_timestamp=*/std::nullopt),
                    /*history_service=*/nullptr),
                /*prefs=*/nullptr,
                manager->app_locale(),
                manager->default_safe_page(),
                /*settings_helper=*/nullptr),
            BaseSafeBrowsingErrorUI::SBErrorDisplayOptions(
                BaseBlockingPage::IsMainPageResourceLoadPending(
                    unsafe_resources),
                false,  // is_extended_reporting_opt_in_allowed
                false,  // is_off_the_record
                false,  // is_extended_reporting_enabled
                false,  // is_extended_reporting_policy_managed
                false,  // is_enhanced_protection_enabled
                is_proceed_anyway_disabled,  // is_proceed_anyway_disabled
                false,                       // should_open_links_in_new_tab
                true,                        // always_show_back_to_safety
                false,                // is_enhanced_protection_message_enabled
                false,                // is_safe_browsing_managed
                "cpn_safe_browsing",  // help_center_article_link
                false),               // use_webview_strings
            /*history_service=*/nullptr,
            /*navigation_observer_manager=*/nullptr,
            /*metrics_collector=*/nullptr,
            trigger_manager,
            is_proceed_anyway_disabled,
            /*is_safe_browsing_surveys_enabled=*/true,
            /*trust_safety_sentiment_service_trigger=*/base::NullCallback(),
            /*ignore_auto_revocation_notifications_trigger=*/
            base::NullCallback()) {
    // Don't delay details at all for the unittest.
    SetThreatDetailsProceedDelayForTesting(0);
    DontCreateViewForTesting();
  }

  using SafeBrowsingBlockingPage::OnInterstitialClosing;
};

// A factory that creates TestSafeBrowsingBlockingPages.
class TestSafeBrowsingBlockingPageFactory
    : public SafeBrowsingBlockingPageFactory {
 public:
  TestSafeBrowsingBlockingPageFactory() = default;
  ~TestSafeBrowsingBlockingPageFactory() override = default;

  SafeBrowsingBlockingPage* CreateSafeBrowsingPage(
      BaseUIManager* delegate,
      content::WebContents* web_contents,
      const GURL& main_frame_url,
      const SafeBrowsingBlockingPage::UnsafeResourceList& unsafe_resources,
      std::optional<base::TimeTicks> blocked_page_shown_timestamp) override {
    return new TestSafeBrowsingBlockingPage(delegate, web_contents,
                                            main_frame_url, unsafe_resources);
  }
  security_interstitials::SecurityInterstitialPage* CreateEnterpriseWarnPage(
      BaseUIManager* ui_manager,
      content::WebContents* web_contents,
      const GURL& main_frame_url,
      const SafeBrowsingBlockingPage::UnsafeResourceList& unsafe_resources)
      override {
    return nullptr;
  }

  security_interstitials::SecurityInterstitialPage* CreateEnterpriseBlockPage(
      BaseUIManager* ui_manager,
      content::WebContents* web_contents,
      const GURL& main_frame_url,
      const SafeBrowsingBlockingPage::UnsafeResourceList& unsafe_resources)
      override {
    return nullptr;
  }
};

class TestSafeBrowsingUIManagerDelegate
    : public SafeBrowsingUIManager::Delegate {
 public:
  struct UrlFilteringEventParams {
    GURL page_url;
    std::string threat_type;
    safe_browsing::RTLookupResponse rt_lookup_response;
    bool is_bypassing_interstitial = false;
  };

  TestSafeBrowsingUIManagerDelegate() {
    safe_browsing::RegisterProfilePrefs(pref_service_.registry());
  }

  ~TestSafeBrowsingUIManagerDelegate() override = default;

  // SafeBrowsingUIManager::Delegate:
  std::string GetApplicationLocale() override { return "en-us"; }
  void TriggerSecurityInterstitialShownExtensionEventIfDesired(
      content::WebContents* web_contents,
      const GURL& page_url,
      const std::string& reason,
      int net_error_code) override {}
  void TriggerSecurityInterstitialProceededExtensionEventIfDesired(
      content::WebContents* web_contents,
      const GURL& page_url,
      const std::string& reason,
      int net_error_code) override {}
  void TriggerUrlFilteringInterstitialExtensionEventIfDesired(
      content::WebContents* web_contents,
      const GURL& page_url,
      const std::string& threat_type,
      safe_browsing::RTLookupResponse rt_lookup_response,
      bool is_bypassing_interstitial) override {
    url_filtering_event_params_.push_back(
        {page_url, threat_type, rt_lookup_response, is_bypassing_interstitial});
  }
  prerender::NoStatePrefetchContents* GetNoStatePrefetchContentsIfExists(
      content::WebContents* web_contents) override {
    return nullptr;
  }
  bool IsHostingExtension(content::WebContents* web_contents) override {
    return is_hosting_extension_;
  }
  PrefService* GetPrefs(content::BrowserContext* browser_context) override {
    return &pref_service_;
  }
  history::HistoryService* GetHistoryService(
      content::BrowserContext* browser_context) override {
    return nullptr;
  }
  PingManager* GetPingManager(
      content::BrowserContext* browser_context) override {
    return nullptr;
  }
  bool IsMetricsAndCrashReportingEnabled() override { return false; }

  void set_is_hosting_extension(bool is_hosting_extension) {
    is_hosting_extension_ = is_hosting_extension;
  }

  const std::vector<UrlFilteringEventParams>& url_filtering_event_params()
      const {
    return url_filtering_event_params_;
  }

 private:
  bool is_hosting_extension_ = false;
  TestingPrefServiceSimple pref_service_;
  std::vector<UrlFilteringEventParams> url_filtering_event_params_;
};

class FakeSafeBrowsingUIManager : public SafeBrowsingUIManager {
 public:
  struct SurveyReportParams {
    ClientSafeBrowsingReportRequest report;
    bool is_tab_closed = false;
  };

  FakeSafeBrowsingUIManager(
      std::unique_ptr<Delegate> delegate,
      std::unique_ptr<SafeBrowsingBlockingPageFactory> blocking_page_factory,
      const GURL& default_safe_page)
      : SafeBrowsingUIManager(std::move(delegate),
                              std::move(blocking_page_factory),
                              default_safe_page) {}

  void CreateAndSendClientSafeBrowsingWarningShownReport(
      const security_interstitials::UnsafeResource& resource) override {
    warning_shown_report_count_++;
    SafeBrowsingUIManager::CreateAndSendClientSafeBrowsingWarningShownReport(
        resource);
  }

  void MaybeSendClientSafeBrowsingWarningShownReport(
      std::unique_ptr<ClientSafeBrowsingReportRequest> report,
      content::WebContents* web_contents) override {
    warning_shown_reports_.push_back(*report);
    SafeBrowsingUIManager::MaybeSendClientSafeBrowsingWarningShownReport(
        std::move(report), web_contents);
  }

  void AttachThreatDetailsAndLaunchSurvey(
      content::BrowserContext* browser_context,
      std::unique_ptr<ClientSafeBrowsingReportRequest> report,
      bool is_tab_closed) override {
    survey_reports_.push_back({*report, is_tab_closed});
  }

  const std::vector<SurveyReportParams>& survey_reports() const {
    return survey_reports_;
  }

  int warning_shown_report_count() const { return warning_shown_report_count_; }

  const std::vector<ClientSafeBrowsingReportRequest>& warning_shown_reports()
      const {
    return warning_shown_reports_;
  }

 private:
  ~FakeSafeBrowsingUIManager() override = default;

  std::vector<SurveyReportParams> survey_reports_;
  std::vector<ClientSafeBrowsingReportRequest> warning_shown_reports_;
  int warning_shown_report_count_ = 0;
};

class SafeBrowsingUIManagerTest : public content::RenderViewHostTestHarness {
 public:
  SafeBrowsingUIManagerTest() {
    auto ui_manager_delegate =
        std::make_unique<TestSafeBrowsingUIManagerDelegate>();
    raw_ui_manager_delegate_ = ui_manager_delegate.get();
    ui_manager_ = base::MakeRefCounted<FakeSafeBrowsingUIManager>(
        std::move(ui_manager_delegate),
        std::make_unique<TestSafeBrowsingBlockingPageFactory>(),
        GURL("chrome://new-tab-page/"));
  }

  ~SafeBrowsingUIManagerTest() override = default;

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    SafeBrowsingUIManager::CreateAllowlistForTesting(web_contents());
  }

  bool IsAllowlistedForMalware(const char* url) {
    auto* primary_main_frame = web_contents()->GetPrimaryMainFrame();
    return ui_manager_->IsAllowlisted(
        GURL(url),
        security_interstitials::UnsafeResourceLocator::
            CreateForRenderFrameToken(
                primary_main_frame->GetGlobalId().child_id.value(),
                primary_main_frame->GetFrameToken().value()),
        /*navigation_id=*/std::nullopt,
        SBThreatType::SB_THREAT_TYPE_URL_MALWARE,
        safe_browsing::ThreatSource::UNKNOWN);
  }

  bool IsAllowlisted(security_interstitials::UnsafeResource resource) {
    return ui_manager_->IsAllowlisted(
        resource.url, resource.rfh_locator, resource.navigation_id,
        resource.threat_type, resource.threat_source);
  }

  void AddToAllowlist(security_interstitials::UnsafeResource resource,
                      bool pending) {
    ui_manager_->AddToAllowlistUrlSet(resource.url, resource.navigation_id,
                                      web_contents(), pending,
                                      resource.threat_type);
  }

  void AddToAllowlistForMalware(const char* url, bool pending) {
    ui_manager_->AddToAllowlistUrlSet(GURL(url), /*navigation_id=*/std::nullopt,
                                      web_contents(), pending,
                                      SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  }

  void RemoveAllowlistUrlSetThreatType(const GURL& url,
                                       bool from_pending_only,
                                       SBThreatType threat_type) {
    ui_manager_->RemoveAllowlistUrlSetThreatType(
        url, /*navigation_id=*/std::nullopt, web_contents(), from_pending_only,
        threat_type);
  }

  void RemoveAllowlistUrlSetThreatTypeForNavigation(const GURL& url,
                                                    int64_t navigation_id,
                                                    bool from_pending_only,
                                                    SBThreatType threat_type) {
    ui_manager_->RemoveAllowlistUrlSetThreatType(
        url, navigation_id, web_contents(), from_pending_only, threat_type);
  }

  void RemoveAllowlistUrlSet(const GURL& url,
                             std::optional<int64_t> navigation_id,
                             bool from_pending_only) {
    ui_manager_->RemoveAllowlistUrlSet(url, navigation_id, web_contents(),
                                       from_pending_only);
  }

  std::optional<SBThreatType> GetAllowlistedThreatType(
      const GURL& url,
      content::NavigationEntry* entry,
      bool allowlist_only) {
    SBThreatType threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
    if (!ui_manager_->IsUrlAllowlistedOrPendingForWebContents(
            url, entry, web_contents(), allowlist_only, &threat_type)) {
      return std::nullopt;
    }
    return threat_type;
  }

  security_interstitials::UnsafeResource MakeUnsafeResource(
      const char* url,
      const SBThreatType threat_type =
          SBThreatType::SB_THREAT_TYPE_URL_MALWARE) {
    auto* primary_main_frame = web_contents()->GetPrimaryMainFrame();
    return MakeUnsafeResource(url, primary_main_frame->GetGlobalId(),
                              primary_main_frame->GetFrameToken(), threat_type);
  }

  security_interstitials::UnsafeResource MakeUnsafeResource(
      const char* url,
      content::GlobalRenderFrameHostId frame_id,
      const blink::LocalFrameToken& frame_token,
      const SBThreatType threat_type) {
    security_interstitials::UnsafeResource resource;
    resource.url = GURL(url);
    resource.rfh_locator = security_interstitials::UnsafeResourceLocator::
        CreateForRenderFrameToken(frame_id.child_id.value(),
                                  frame_token.value());
    resource.threat_type = threat_type;
    return resource;
  }

  void StartNavigation(const char* url) {
    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        GURL(url), web_contents());
    navigation->Start();
  }

  security_interstitials::UnsafeResource MakeUnsafeResourceAndStartNavigation(
      const char* url) {
    security_interstitials::UnsafeResource resource = MakeUnsafeResource(url);

    // The WC doesn't have a URL without a navigation. A main-frame malware
    // unsafe resource must be a pending navigation.
    StartNavigation(url);
    return resource;
  }

  void SimulateBlockingPageDone(
      const std::vector<security_interstitials::UnsafeResource>& resources,
      bool proceed) {
    GURL main_frame_url;
    content::NavigationEntry* entry =
        web_contents()->GetController().GetVisibleEntry();
    if (entry) {
      main_frame_url = entry->GetURL();
    }

    ui_manager_->OnBlockingPageDone(resources, proceed, web_contents(),
                                    main_frame_url,
                                    true /* showed_interstitial */);
  }

 protected:
  FakeSafeBrowsingUIManager* ui_manager() { return ui_manager_.get(); }
  TestSafeBrowsingUIManagerDelegate* ui_manager_delegate() {
    return raw_ui_manager_delegate_;
  }

 private:
  scoped_refptr<FakeSafeBrowsingUIManager> ui_manager_;
  raw_ptr<TestSafeBrowsingUIManagerDelegate> raw_ui_manager_delegate_ = nullptr;
};

TEST_F(SafeBrowsingUIManagerTest, Allowlist) {
  StartNavigation(kBadURL);
  AddToAllowlistForMalware(kBadURL, /*pending=*/false);
  EXPECT_TRUE(IsAllowlistedForMalware(kBadURL));
}

TEST_F(SafeBrowsingUIManagerTest, AllowlistIgnoresSitesNotAdded) {
  StartNavigation(kGoodURL);
  EXPECT_FALSE(IsAllowlistedForMalware(kGoodURL));
}

TEST_F(SafeBrowsingUIManagerTest,
       PendingAllowlistOnlyAddedOnceForSameNavigation) {
  security_interstitials::UnsafeResource resource =
      MakeUnsafeResourceAndStartNavigation(kBadURL);
  resource.navigation_id = 1;
  // AddToAllowlist is called twice with the same navigation id.
  AddToAllowlist(resource, /*pending=*/true);
  AddToAllowlist(resource, /*pending=*/true);
  EXPECT_FALSE(IsAllowlisted(resource));

  SBThreatType threat_type;
  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();
  ASSERT_TRUE(entry);
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      resource.url, entry,
      unsafe_resource_util::GetWebContentsForResource(resource),
      /*allowlist_only=*/false, &threat_type));

  std::vector<security_interstitials::UnsafeResource> resources;
  resources.push_back(resource);
  // Calling OnBlockingPageDone once should be sufficient to remove the
  // URL from the pending allowlist.
  SimulateBlockingPageDone(resources, /*proceed=*/false);

  EXPECT_FALSE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      resource.url, entry,
      unsafe_resource_util::GetWebContentsForResource(resource),
      /*allowlist_only=*/false, &threat_type));
}

TEST_F(SafeBrowsingUIManagerTest, AllowlistRemembersThreatType) {
  StartNavigation(kBadURL);
  AddToAllowlistForMalware(kBadURL, /*pending=*/false);
  EXPECT_TRUE(IsAllowlistedForMalware(kBadURL));
  SBThreatType threat_type;
  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();
  ASSERT_TRUE(entry);
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      GURL(kBadURL), entry, web_contents(), true, &threat_type));
  EXPECT_EQ(SBThreatType::SB_THREAT_TYPE_URL_MALWARE, threat_type);
}

TEST_F(SafeBrowsingUIManagerTest, Allowlisted_RedirectChain) {
  security_interstitials::UnsafeResource resource = MakeUnsafeResource(
      kBadURL, SBThreatType::SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING);
  AddToAllowlist(resource, /*pending=*/false);

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kGoodURL), web_contents());
  navigation->Start();
  navigation->Redirect(GURL(kBadURL));
  navigation->Redirect(GURL(kAnotherRedirectURL));
  navigation->Commit();

  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();

  ASSERT_TRUE(entry);
  EXPECT_EQ(entry->GetRedirectChain().size(), 3u);
  resource.url = GURL(kAnotherRedirectURL);
  // Although kAnotherRedirectURL is not directly allowlisted, IsAllowlisted
  // should return true because one of the URLs on its redirect chain is
  // allowlisted.
  EXPECT_TRUE(IsAllowlisted(resource));
}

TEST_F(SafeBrowsingUIManagerTest, AllowlistIgnoresPath) {
  StartNavigation(kBadURL);
  AddToAllowlistForMalware(kBadURL, /*pending=*/false);
  EXPECT_TRUE(IsAllowlistedForMalware(kBadURL));

  content::WebContentsTester::For(web_contents())->CommitPendingNavigation();
  EXPECT_TRUE(IsAllowlistedForMalware(kBadURLWithPath));
}

TEST_F(SafeBrowsingUIManagerTest, AllowlistIgnoresScheme) {
  StartNavigation(kBadURL);
  AddToAllowlistForMalware(kBadURL, /*pending=*/false);
  EXPECT_TRUE(IsAllowlistedForMalware(kBadURL));

  content::WebContentsTester::For(web_contents())->CommitPendingNavigation();
  EXPECT_TRUE(IsAllowlistedForMalware(kBadURLWithAlternateScheme));
  EXPECT_FALSE(IsAllowlistedForMalware(kGoodURL));
}

TEST_F(SafeBrowsingUIManagerTest, AllowlistIPAddress) {
  StartNavigation(kIpAddress);
  AddToAllowlistForMalware(kIpAddress, /*pending=*/false);
  EXPECT_TRUE(IsAllowlistedForMalware(kIpAddress));

  content::WebContentsTester::For(web_contents())->CommitPendingNavigation();
  EXPECT_TRUE(IsAllowlistedForMalware(kIpAddressAlternatePathAndScheme));
  EXPECT_FALSE(IsAllowlistedForMalware(kGoodIpAddress));
}

TEST_F(SafeBrowsingUIManagerTest, AllowlistIgnoresThreatType) {
  security_interstitials::UnsafeResource resource =
      MakeUnsafeResourceAndStartNavigation(kBadURL);
  AddToAllowlist(resource, /*pending=*/false);
  EXPECT_TRUE(IsAllowlisted(resource));

  security_interstitials::UnsafeResource resource_phishing =
      MakeUnsafeResource(kBadURL);
  resource_phishing.threat_type = SBThreatType::SB_THREAT_TYPE_URL_PHISHING;
  EXPECT_TRUE(IsAllowlisted(resource_phishing));
}

// Regression test for crbug.com/502520875.
TEST_F(SafeBrowsingUIManagerTest, AllowlistIgnoredForNonBypassableThreatType) {
  security_interstitials::UnsafeResource resource =
      MakeUnsafeResourceAndStartNavigation(kBadURL);
  AddToAllowlist(resource, /*pending=*/false);
  EXPECT_TRUE(IsAllowlisted(resource));

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kBadURL), web_contents());
  navigation->Start();

  security_interstitials::UnsafeResource resource_policy_block =
      MakeUnsafeResource(kBadURL);
  resource_policy_block.threat_type =
      SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_BLOCK;
  resource_policy_block.navigation_id =
      navigation->GetNavigationHandle()->GetNavigationId();
  EXPECT_FALSE(IsAllowlisted(resource_policy_block));
}

TEST_F(SafeBrowsingUIManagerTest, CallbackProceed) {
  security_interstitials::UnsafeResource resource =
      MakeUnsafeResourceAndStartNavigation(kBadURL);
  SafeBrowsingCallbackWaiter waiter;
  resource.callback =
      base::BindRepeating(&SafeBrowsingCallbackWaiter::OnBlockingPageDone,
                          base::Unretained(&waiter));
  resource.callback_sequence = content::GetUIThreadTaskRunner({});
  std::vector<security_interstitials::UnsafeResource> resources;
  resources.push_back(resource);
  SimulateBlockingPageDone(resources, true);
  EXPECT_TRUE(IsAllowlisted(resource));
  waiter.WaitForCallback();
  EXPECT_TRUE(waiter.callback_called());
  EXPECT_TRUE(waiter.proceed());
}

TEST_F(SafeBrowsingUIManagerTest, UICallbackDontProceed) {
  security_interstitials::UnsafeResource resource =
      MakeUnsafeResourceAndStartNavigation(kBadURL);
  SafeBrowsingCallbackWaiter waiter;
  resource.callback =
      base::BindRepeating(&SafeBrowsingCallbackWaiter::OnBlockingPageDone,
                          base::Unretained(&waiter));
  resource.callback_sequence = content::GetUIThreadTaskRunner({});
  std::vector<security_interstitials::UnsafeResource> resources;
  resources.push_back(resource);
  SimulateBlockingPageDone(resources, false);
  EXPECT_FALSE(IsAllowlisted(resource));
  waiter.WaitForCallback();
  EXPECT_TRUE(waiter.callback_called());
  EXPECT_FALSE(waiter.proceed());
}

namespace {

// A WebContentsDelegate that records whether
// VisibleSecurityStateChanged() was called.
class SecurityStateWebContentsDelegate : public content::WebContentsDelegate {
 public:
  SecurityStateWebContentsDelegate() = default;

  SecurityStateWebContentsDelegate(const SecurityStateWebContentsDelegate&) =
      delete;
  SecurityStateWebContentsDelegate& operator=(
      const SecurityStateWebContentsDelegate&) = delete;

  ~SecurityStateWebContentsDelegate() override = default;

  bool visible_security_state_changed() const {
    return visible_security_state_changed_;
  }

  void ClearVisibleSecurityStateChanged() {
    visible_security_state_changed_ = false;
  }

  // WebContentsDelegate:
  void VisibleSecurityStateChanged(content::WebContents* source) override {
    visible_security_state_changed_ = true;
  }

 private:
  bool visible_security_state_changed_ = false;
};

}  // namespace

// Tests that the WebContentsDelegate is notified of a visible security
// state change when a blocking page is shown.
TEST_F(SafeBrowsingUIManagerTest, VisibleSecurityStateChanged) {
  SecurityStateWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  // Simulate a blocking page.
  security_interstitials::UnsafeResource resource = MakeUnsafeResource(kBadURL);
  // Needed for showing the blocking page.
  resource.threat_source = safe_browsing::ThreatSource::ANDROID_SAFEBROWSING;

  NavigateAndCommit(GURL(kBadURL));

  delegate.ClearVisibleSecurityStateChanged();
  EXPECT_FALSE(delegate.visible_security_state_changed());
  ui_manager()->DisplayBlockingPage(resource);
  EXPECT_TRUE(delegate.visible_security_state_changed());

  // Simulate proceeding through the blocking page.
  SafeBrowsingCallbackWaiter waiter;
  resource.callback =
      base::BindRepeating(&SafeBrowsingCallbackWaiter::OnBlockingPageDone,
                          base::Unretained(&waiter));
  resource.callback_sequence = content::GetUIThreadTaskRunner({});
  std::vector<security_interstitials::UnsafeResource> resources;
  resources.push_back(resource);

  delegate.ClearVisibleSecurityStateChanged();
  EXPECT_FALSE(delegate.visible_security_state_changed());
  SimulateBlockingPageDone(resources, true);
  EXPECT_TRUE(delegate.visible_security_state_changed());

  waiter.WaitForCallback();
  EXPECT_TRUE(waiter.callback_called());
  EXPECT_TRUE(waiter.proceed());
  EXPECT_TRUE(IsAllowlisted(resource));
}

TEST_F(SafeBrowsingUIManagerTest, ShowBlockPageNoCallback) {
  SecurityStateWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  // Simulate a blocking page.
  security_interstitials::UnsafeResource resource = MakeUnsafeResource(kBadURL);
  // Needed for showing the blocking page.
  resource.threat_source = safe_browsing::ThreatSource::ANDROID_SAFEBROWSING;

  // This call caused a crash in https://crbug.com/1058094. Just verify that we
  // don't crash anymore.
  ui_manager()->DisplayBlockingPage(resource);
}

TEST_F(SafeBrowsingUIManagerTest, NoInterstitialInExtensions) {
  // Pretend the current web contents is in an extension.
  ui_manager_delegate()->set_is_hosting_extension(true);

  security_interstitials::UnsafeResource resource = MakeUnsafeResource(kBadURL);

  SafeBrowsingCallbackWaiter waiter;
  resource.callback =
      base::BindRepeating(&SafeBrowsingCallbackWaiter::OnBlockingPageDone,
                          base::Unretained(&waiter));
  resource.callback_sequence = content::GetUIThreadTaskRunner({});
  ui_manager()->StartDisplayingBlockingPage(resource);
  waiter.WaitForCallback();
  EXPECT_FALSE(waiter.proceed());
  EXPECT_FALSE(waiter.showed_interstitial());
}

TEST_F(SafeBrowsingUIManagerTest, DisplayInterstitial) {
  security_interstitials::UnsafeResource resource = MakeUnsafeResource(kBadURL);

  SafeBrowsingCallbackWaiter waiter;
  resource.callback =
      base::BindRepeating(&SafeBrowsingCallbackWaiter::OnBlockingPageDone,
                          base::Unretained(&waiter));
  resource.callback_sequence = content::GetUIThreadTaskRunner({});
  ui_manager()->StartDisplayingBlockingPage(resource);
  waiter.WaitForCallback();
  EXPECT_FALSE(waiter.proceed());
  EXPECT_TRUE(waiter.showed_interstitial());
  EXPECT_TRUE(waiter.has_post_commit_interstitial_skipped());
}

TEST_F(SafeBrowsingUIManagerTest, DisplayInterstitial_PostCommitInterstitial) {
  security_interstitials::UnsafeResource resource = MakeUnsafeResource(kBadURL);
  resource.threat_source = safe_browsing::ThreatSource::ANDROID_SAFEBROWSING;
  // Make it a post commit interstitial.
  resource.threat_type = SBThreatType::SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING;

  SafeBrowsingCallbackWaiter waiter;
  resource.callback =
      base::BindRepeating(&SafeBrowsingCallbackWaiter::OnBlockingPageDone,
                          base::Unretained(&waiter));
  resource.callback_sequence = content::GetUIThreadTaskRunner({});
  ui_manager()->StartDisplayingBlockingPage(resource);
  waiter.WaitForCallback();
  EXPECT_FALSE(waiter.proceed());
  EXPECT_FALSE(waiter.showed_interstitial());
  EXPECT_FALSE(waiter.has_post_commit_interstitial_skipped());
}

TEST_F(SafeBrowsingUIManagerTest, InvalidRenderFrameHostId) {
  security_interstitials::UnsafeResource resource =
      MakeUnsafeResourceAndStartNavigation(kBadURL);

  // Clobber the resource's RenderFrameHost id so that subsequent WebContents
  // lookups return null. This simulates the destruction of a RenderFrameHost
  // (for the purposes of a WebContents lookup) which SafeBrowsing needs to
  // handle.
  content::GlobalRenderFrameHostId invalid_rfh_id;
  resource.rfh_locator =
      security_interstitials::UnsafeResourceLocator::CreateForRenderFrameToken(
          invalid_rfh_id.child_id.value(), base::UnguessableToken::Create());
  ASSERT_FALSE(unsafe_resource_util::GetWebContentsForResource(resource));

  EXPECT_FALSE(IsAllowlisted(resource));
}

// Regression test for https://g-issues.chromium.org/issues/327838835
TEST_F(SafeBrowsingUIManagerTest,
       DontSendClientSafeBrowsingWarningShownReportNullWebContents) {
  ASSERT_FALSE(
      ui_manager()->ShouldSendClientSafeBrowsingWarningShownReport(nullptr));
}

TEST_F(SafeBrowsingUIManagerTest,
       AllowlistSetSeverestThreatTypeInRedirectChain) {
  security_interstitials::UnsafeResource resource =
      MakeUnsafeResource(kGoodURL, SBThreatType::SB_THREAT_TYPE_API_ABUSE);
  AddToAllowlist(resource, true);

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kGoodURL), web_contents());
  navigation->Start();
  navigation->Redirect(GURL(kRedirectURL));
  navigation->Redirect(GURL(kAnotherRedirectURL));
  navigation->Commit();

  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();

  ASSERT_TRUE(entry);
  EXPECT_EQ(entry->GetRedirectChain().size(), 3u);

  // The threat type for the final redirected url should be set to the first url
  // in the chain.
  SBThreatType threat_type;
  security_interstitials::UnsafeResource final_resource =
      MakeUnsafeResource(kAnotherRedirectURL);
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      final_resource.url, entry,
      unsafe_resource_util::GetWebContentsForResource(final_resource), false,
      &threat_type));
  EXPECT_EQ(threat_type, resource.threat_type);

  security_interstitials::UnsafeResource redirect_resource =
      MakeUnsafeResource(kRedirectURL, SBThreatType::SB_THREAT_TYPE_BILLING);
  AddToAllowlist(redirect_resource, true);

  // The second redirect url has a less severe threat type, the final
  // url's threat type should still be the first one in the chain.
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      final_resource.url, entry,
      unsafe_resource_util::GetWebContentsForResource(final_resource), false,
      &threat_type));
  EXPECT_EQ(threat_type, resource.threat_type);

  redirect_resource = MakeUnsafeResource(
      kRedirectURL, SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_BLOCK);
  AddToAllowlist(redirect_resource, true);

  // Now that the second redirect url has a  more severe threat type, the final
  // url's threat type should be set to that one.
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      final_resource.url, entry,
      unsafe_resource_util::GetWebContentsForResource(final_resource), false,
      &threat_type));
  EXPECT_EQ(threat_type, redirect_resource.threat_type);
}

TEST_F(SafeBrowsingUIManagerTest, AllowlistViewSource) {
  const char* view_source_url = "view-source:https://www.malware.com";
  StartNavigation(view_source_url);
  AddToAllowlistForMalware(view_source_url, /*pending=*/false);
  EXPECT_TRUE(IsAllowlistedForMalware(view_source_url));
  EXPECT_FALSE(IsAllowlistedForMalware(kBadURL));

  content::WebContentsTester::For(web_contents())->CommitPendingNavigation();
  EXPECT_TRUE(IsAllowlistedForMalware(view_source_url));
  EXPECT_FALSE(IsAllowlistedForMalware(kBadURL));
}

TEST_F(SafeBrowsingUIManagerTest, RemoveAllowlistUrlSetThreatType_Pending) {
  const GURL url("https://suspicious.com");
  ui_manager()->AddToAllowlistUrlSet(
      url, /*navigation_id=*/std::nullopt, web_contents(), /*is_pending=*/true,
      SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  SBThreatType threat_type;
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      url, /*entry=*/nullptr, web_contents(), /*allowlist_only=*/false,
      &threat_type));
  EXPECT_EQ(threat_type, SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  // Calling RemoveAllowlistUrlSetThreatType with a non-matching threat type
  // (e.g. SB_THREAT_TYPE_URL_MALWARE) does not remove the entry.
  RemoveAllowlistUrlSetThreatType(url, /*from_pending_only=*/true,
                                  SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      url, /*entry=*/nullptr, web_contents(), /*allowlist_only=*/false,
      &threat_type));

  // Calling RemoveAllowlistUrlSetThreatType with the matching threat type
  // removes it.
  RemoveAllowlistUrlSetThreatType(
      url, /*from_pending_only=*/true,
      SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  EXPECT_FALSE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      url, /*entry=*/nullptr, web_contents(), /*allowlist_only=*/false,
      &threat_type));
}

TEST_F(SafeBrowsingUIManagerTest, RemoveAllowlistUrlSetThreatType_NonPending) {
  const GURL url("https://suspicious.com");
  ui_manager()->AddToAllowlistUrlSet(
      url, /*navigation_id=*/std::nullopt, web_contents(), /*is_pending=*/false,
      SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  SBThreatType threat_type;
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      url, /*entry=*/nullptr, web_contents(), /*allowlist_only=*/true,
      &threat_type));
  EXPECT_EQ(threat_type, SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  // Calling with from_pending_only=true does not remove a non-pending entry.
  RemoveAllowlistUrlSetThreatType(
      url, /*from_pending_only=*/true,
      SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      url, /*entry=*/nullptr, web_contents(), /*allowlist_only=*/true,
      &threat_type));

  // Non-matching threat type does not remove the non-pending entry.
  RemoveAllowlistUrlSetThreatType(url, /*from_pending_only=*/false,
                                  SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      url, /*entry=*/nullptr, web_contents(), /*allowlist_only=*/true,
      &threat_type));

  // Matching threat type with from_pending_only=false removes it.
  RemoveAllowlistUrlSetThreatType(
      url, /*from_pending_only=*/false,
      SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  EXPECT_FALSE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      url, /*entry=*/nullptr, web_contents(), /*allowlist_only=*/true,
      &threat_type));
}

TEST_F(SafeBrowsingUIManagerTest,
       ProceedAnywayDisabled_CommandReceivedDoesNotAllowlist) {
  security_interstitials::UnsafeResource resource =
      MakeUnsafeResourceAndStartNavigation(kBadURL);
  resource.threat_source = ThreatSource::LOCAL_PVER4;
  std::vector<security_interstitials::UnsafeResource> resources = {resource};
  TestSafeBrowsingBlockingPage blocking_page(
      ui_manager(), web_contents(), GURL(kBadURL), resources,
      /*is_proceed_anyway_disabled=*/true);

  // 1. Verify frontend string population: disableKeyboardOverride must be true.
  base::DictValue load_time_data;
  blocking_page.sb_error_ui()->PopulateStringsForHtml(load_time_data);
  std::optional<bool> disable_keyboard =
      load_time_data.FindBool("disableKeyboardOverride");
  ASSERT_TRUE(disable_keyboard.has_value());
  EXPECT_TRUE(disable_keyboard.value());

  // 2. Verify backend command handling: CMD_PROCEED (1) must not allowlist URL.
  blocking_page.CommandReceived("1");
  EXPECT_FALSE(IsAllowlisted(resource));
}

// Tests that is_bypassing_interstitial is threaded correctly to the delegate
// for each of the 3 URL filtering interstitial extension event call sites:
// 1. OnBlockingPageDone after warning bypass (is_bypassing_interstitial=true)
// 2. CreateBlockingPage for warning seen (is_bypassing_interstitial=false)
// 3. CreateBlockingPage for block seen (is_bypassing_interstitial=false)
TEST_F(SafeBrowsingUIManagerTest,
       UrlFilteringInterstitialEventBypassingInterstitial) {
  // Case 1: OnBlockingPageDone with MANAGED_POLICY_WARN and proceed=true ->
  // ENTERPRISE_WARNED_BYPASS with is_bypassing_interstitial=true.
  StartNavigation(kBadURL);
  security_interstitials::UnsafeResource warn_resource = MakeUnsafeResource(
      kBadURL, SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_WARN);
  SimulateBlockingPageDone({warn_resource}, /*proceed=*/true);

  ASSERT_EQ(1u, ui_manager_delegate()->url_filtering_event_params().size());
  EXPECT_EQ("ENTERPRISE_WARNED_BYPASS",
            ui_manager_delegate()->url_filtering_event_params()[0].threat_type);
  EXPECT_TRUE(ui_manager_delegate()
                  ->url_filtering_event_params()[0]
                  .is_bypassing_interstitial);

  // Case 2: CreateBlockingPage with MANAGED_POLICY_WARN ->
  // ENTERPRISE_WARNED_SEEN with is_bypassing_interstitial=false.
  ui_manager()->CreateBlockingPage(
      web_contents(), GURL(kBadURL), warn_resource,
      /*forward_extension_event=*/true,
      /*blocked_page_shown_timestamp=*/std::nullopt);
  ASSERT_EQ(2u, ui_manager_delegate()->url_filtering_event_params().size());
  EXPECT_EQ("ENTERPRISE_WARNED_SEEN",
            ui_manager_delegate()->url_filtering_event_params()[1].threat_type);
  EXPECT_FALSE(ui_manager_delegate()
                   ->url_filtering_event_params()[1]
                   .is_bypassing_interstitial);

  // Case 3: CreateBlockingPage with MANAGED_POLICY_BLOCK ->
  // ENTERPRISE_BLOCKED_SEEN with is_bypassing_interstitial=false.
  security_interstitials::UnsafeResource block_resource = MakeUnsafeResource(
      kBadURL, SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_BLOCK);
  ui_manager()->CreateBlockingPage(
      web_contents(), GURL(kBadURL), block_resource,
      /*forward_extension_event=*/true,
      /*blocked_page_shown_timestamp=*/std::nullopt);
  ASSERT_EQ(3u, ui_manager_delegate()->url_filtering_event_params().size());
  EXPECT_EQ("ENTERPRISE_BLOCKED_SEEN",
            ui_manager_delegate()->url_filtering_event_params()[2].threat_type);
  EXPECT_FALSE(ui_manager_delegate()
                   ->url_filtering_event_params()[2]
                   .is_bypassing_interstitial);
}

TEST_F(SafeBrowsingUIManagerTest,
       OnBlockingPageDoneDontProceed_RedirectClearsOnlyFlaggedSource) {
  // Simulate `DisplayBlockingPage()` adding the flagged redirect source
  // (`kRedirectURL`) to the pending allowlist while `main_frame_url` is the
  // final URL in the chain (`kAnotherRedirectURL`). Also place an unrelated
  // pending entry on `kAnotherRedirectURL` to ensure dismissing `kRedirectURL`
  // does not remove it.
  // Use `std::nullopt` for `navigation_id` so that a cross-key
  // `RemoveAllowlistUrlSet(main_frame_url, ...)` call would fall back to
  // URL-based removal and remove `unrelated_target_resource`.
  security_interstitials::UnsafeResource redirect_resource = MakeUnsafeResource(
      kRedirectURL, SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_BLOCK);
  redirect_resource.navigation_id = std::nullopt;
  AddToAllowlist(redirect_resource, /*pending=*/true);

  security_interstitials::UnsafeResource unrelated_target_resource =
      MakeUnsafeResource(kAnotherRedirectURL,
                         SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  unrelated_target_resource.navigation_id = 12;
  AddToAllowlist(unrelated_target_resource, /*pending=*/true);

  ASSERT_EQ(GetAllowlistedThreatType(GURL(kRedirectURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_BLOCK);
  ASSERT_EQ(GetAllowlistedThreatType(GURL(kAnotherRedirectURL),
                                     /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  ui_manager()->OnBlockingPageDone({redirect_resource}, /*proceed=*/false,
                                   web_contents(), GURL(kAnotherRedirectURL),
                                   /*showed_interstitial=*/true);

  EXPECT_EQ(GetAllowlistedThreatType(GURL(kRedirectURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            std::nullopt);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kAnotherRedirectURL),
                                     /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
}

TEST_F(SafeBrowsingUIManagerTest,
       OnBlockingPageDoneProceed_RedirectAllowlistsFlaggedSource) {
  // Simulate a pre-commit redirect where `DisplayBlockingPage()` inserted the
  // flagged source (`kBadURL`) as pending, and the throttle passed the redirect
  // target (`kGoodURL`) as `main_frame_url`.
  {
    std::unique_ptr<content::NavigationSimulator> navigation =
        content::NavigationSimulator::CreateBrowserInitiated(GURL(kBadURL),
                                                             web_contents());
    navigation->Start();
    security_interstitials::UnsafeResource resource = MakeUnsafeResource(
        kBadURL, SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_WARN);
    resource.navigation_id =
        navigation->GetNavigationHandle()->GetNavigationId();
    AddToAllowlist(resource, /*pending=*/true);
    ASSERT_EQ(GetAllowlistedThreatType(GURL(kBadURL), /*entry=*/nullptr,
                                       /*allowlist_only=*/false),
              SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_WARN);

    navigation->Redirect(GURL(kGoodURL));
    const GURL main_frame_url = navigation->GetNavigationHandle()->GetURL();
    ASSERT_EQ(main_frame_url, GURL(kGoodURL));

    ui_manager()->OnBlockingPageDone({resource}, /*proceed=*/true,
                                     web_contents(), main_frame_url,
                                     /*showed_interstitial=*/true);
  }

  // Only `kBadURL` is permanently allowlisted; `kGoodURL` is neither
  // allowlisted nor pending.
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kBadURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/true),
            SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_WARN);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kGoodURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            std::nullopt);

  // Direct visits to `kGoodURL` (both pending and committed) are not treated
  // as allowlisted.
  {
    std::unique_ptr<content::NavigationSimulator> direct_navigation =
        content::NavigationSimulator::CreateBrowserInitiated(GURL(kGoodURL),
                                                             web_contents());
    direct_navigation->Start();
    EXPECT_FALSE(IsAllowlisted(MakeUnsafeResource(
        kGoodURL, SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_WARN)));
    direct_navigation->Commit();
  }
  content::NavigationEntry* direct_entry =
      web_contents()->GetController().GetVisibleEntry();
  ASSERT_TRUE(direct_entry);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kGoodURL), direct_entry,
                                     /*allowlist_only=*/false),
            std::nullopt);

  // Revisiting the bypassed redirect chain still matches `kBadURL` via the
  // committed entry's redirect chain.
  {
    std::unique_ptr<content::NavigationSimulator> revisit_navigation =
        content::NavigationSimulator::CreateBrowserInitiated(GURL(kBadURL),
                                                             web_contents());
    revisit_navigation->Start();
    revisit_navigation->Redirect(GURL(kGoodURL));
    revisit_navigation->Commit();
  }
  content::NavigationEntry* revisit_entry =
      web_contents()->GetController().GetVisibleEntry();
  ASSERT_TRUE(revisit_entry);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kGoodURL), revisit_entry,
                                     /*allowlist_only=*/true),
            SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_WARN);
}

TEST_F(SafeBrowsingUIManagerTest,
       OnBlockingPageDoneClearsViewSourceUrlFromPendingAllowlist) {
  const GURL view_source_url("view-source:https://www.malware.com/");
  const GURL inner_url("https://www.malware.com/");

  security_interstitials::UnsafeResource resource =
      MakeUnsafeResource(view_source_url.spec().c_str(),
                         SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_BLOCK);
  resource.navigation_id = 20;
  AddToAllowlist(resource, /*pending=*/true);

  SBThreatType threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
  ASSERT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      view_source_url, /*entry=*/nullptr, web_contents(),
      /*allowlist_only=*/false, &threat_type));

  // `NavigationEntry::GetURL()` strips the `view-source:` scheme, passing
  // `inner_url` as `main_frame_url`. Verify `view_source_url` is still cleared
  // from pending.
  ui_manager()->OnBlockingPageDone({resource}, /*proceed=*/false,
                                   web_contents(), inner_url,
                                   /*showed_interstitial=*/true);
  EXPECT_FALSE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      view_source_url, /*entry=*/nullptr, web_contents(),
      /*allowlist_only=*/false, &threat_type));
}

TEST_F(SafeBrowsingUIManagerTest, OnBlockingPageDoneHandlesEmptyMainFrameUrl) {
  // Embedders such as Android WebView pass an empty `GURL()` as
  // `main_frame_url` when `GetNavigationEntryForResource()` returns null prior
  // to commit. Verify neither `proceed` branch crashes, non-proceed clears
  // pending state, and proceed permanently allowlists `resource.url`.
  security_interstitials::UnsafeResource block_resource =
      MakeUnsafeResource(kBadURL, SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  block_resource.navigation_id = 30;
  AddToAllowlist(block_resource, /*pending=*/true);

  SBThreatType threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
  ui_manager()->OnBlockingPageDone({block_resource}, /*proceed=*/false,
                                   web_contents(), GURL(),
                                   /*showed_interstitial=*/false);
  EXPECT_FALSE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      GURL(kBadURL), /*entry=*/nullptr, web_contents(),
      /*allowlist_only=*/false, &threat_type));

  security_interstitials::UnsafeResource proceed_resource =
      MakeUnsafeResource(kBadURL, SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  proceed_resource.navigation_id = 31;
  AddToAllowlist(proceed_resource, /*pending=*/true);

  ui_manager()->OnBlockingPageDone({proceed_resource}, /*proceed=*/true,
                                   web_contents(), GURL(),
                                   /*showed_interstitial=*/false);
  EXPECT_TRUE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      GURL(kBadURL), /*entry=*/nullptr, web_contents(),
      /*allowlist_only=*/true, &threat_type));
  EXPECT_EQ(threat_type, SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
}

TEST_F(SafeBrowsingUIManagerTest,
       OnBlockingPageDoneProceed_ClearsPendingWhenAlreadyAllowlisted) {
  AddToAllowlistForMalware(kBadURL, /*pending=*/false);

  security_interstitials::UnsafeResource pending_resource =
      MakeUnsafeResource(kBadURL, SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  pending_resource.navigation_id = 40;
  AddToAllowlist(pending_resource, /*pending=*/true);

  // Proceeding on a host that is already permanently allowlisted preserves
  // the original permanent threat type while still clearing the pending entry.
  ui_manager()->OnBlockingPageDone({pending_resource}, /*proceed=*/true,
                                   web_contents(), GURL(kBadURL),
                                   /*showed_interstitial=*/true);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kBadURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/true),
            SBThreatType::SB_THREAT_TYPE_URL_MALWARE);

  // Removing the permanent entry leaves no leaked pending entry behind.
  RemoveAllowlistUrlSetThreatType(GURL(kBadURL), /*from_pending_only=*/false,
                                  SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kBadURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            std::nullopt);
}

TEST_F(SafeBrowsingUIManagerTest,
       OnBlockingPageDoneDontProceed_RedirectPendingRaceCleansUpInsertedUrl) {
  // Simulate a sync+async race on a cross-host redirect (`kRedirectURL` ->
  // `kAnotherRedirectURL`) sharing a `navigation_id`: `kAnotherRedirectURL`
  // reaches `DisplayBlockingPage()` first and records the pending entry, then
  // `kRedirectURL` wins `GetSeverestThreatForNavigation()`.
  security_interstitials::UnsafeResource target_resource = MakeUnsafeResource(
      kAnotherRedirectURL, SBThreatType::SB_THREAT_TYPE_URL_UNWANTED);
  target_resource.navigation_id = 50;
  AddToAllowlist(target_resource, /*pending=*/true);

  security_interstitials::UnsafeResource source_resource = MakeUnsafeResource(
      kRedirectURL, SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  source_resource.navigation_id = 50;
  AddToAllowlist(source_resource, /*pending=*/true);

  // Place an unrelated pending entry on `kRedirectURL` (different
  // `navigation_id`) to ensure dismissing navigation 50 does not remove it.
  security_interstitials::UnsafeResource unrelated_source_resource =
      MakeUnsafeResource(kRedirectURL,
                         SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  unrelated_source_resource.navigation_id = 51;
  AddToAllowlist(unrelated_source_resource, /*pending=*/true);

  ASSERT_EQ(GetAllowlistedThreatType(GURL(kAnotherRedirectURL),
                                     /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            SBThreatType::SB_THREAT_TYPE_URL_UNWANTED);
  ASSERT_EQ(GetAllowlistedThreatType(GURL(kRedirectURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  // Non-proceed clears the pending entry inserted for navigation 50
  // (`kAnotherRedirectURL`) without removing navigation 51's entry on
  // `kRedirectURL`.
  ui_manager()->OnBlockingPageDone({source_resource}, /*proceed=*/false,
                                   web_contents(), GURL(kAnotherRedirectURL),
                                   /*showed_interstitial=*/true);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kAnotherRedirectURL),
                                     /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            std::nullopt);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kRedirectURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
}

TEST_F(SafeBrowsingUIManagerTest,
       OnBlockingPageDoneProceed_RedirectPendingRaceCleansUpInsertedUrl) {
  security_interstitials::UnsafeResource target_resource = MakeUnsafeResource(
      kAnotherRedirectURL, SBThreatType::SB_THREAT_TYPE_URL_UNWANTED);
  target_resource.navigation_id = 52;
  AddToAllowlist(target_resource, /*pending=*/true);

  security_interstitials::UnsafeResource source_resource = MakeUnsafeResource(
      kRedirectURL, SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  source_resource.navigation_id = 52;
  AddToAllowlist(source_resource, /*pending=*/true);

  ASSERT_EQ(GetAllowlistedThreatType(GURL(kAnotherRedirectURL),
                                     /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            SBThreatType::SB_THREAT_TYPE_URL_UNWANTED);

  // Proceeding permanently allowlists `kRedirectURL` and removes the pending
  // entry on `kAnotherRedirectURL` inserted for navigation 52.
  ui_manager()->OnBlockingPageDone({source_resource}, /*proceed=*/true,
                                   web_contents(), GURL(kAnotherRedirectURL),
                                   /*showed_interstitial=*/true);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kRedirectURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/true),
            SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kAnotherRedirectURL),
                                     /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            std::nullopt);
}

TEST_F(
    SafeBrowsingUIManagerTest,
    OnBlockingPageDoneDontProceed_DuplicateNavigationIdPreservesOtherNavigation) {
  security_interstitials::UnsafeResource first_resource =
      MakeUnsafeResource(kBadURL, SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  first_resource.navigation_id = 70;
  AddToAllowlist(first_resource, /*pending=*/true);

  security_interstitials::UnsafeResource second_resource =
      MakeUnsafeResource(kBadURL, SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  second_resource.navigation_id = 71;
  AddToAllowlist(second_resource, /*pending=*/true);

  // Dismissing navigation 70 twice does not fall through to URL-based removal
  // or remove navigation 71's active pending entry on `kBadURL`.
  ui_manager()->OnBlockingPageDone({first_resource}, /*proceed=*/false,
                                   web_contents(), GURL(kBadURL),
                                   /*showed_interstitial=*/true);
  ui_manager()->OnBlockingPageDone({first_resource}, /*proceed=*/false,
                                   web_contents(), GURL(kBadURL),
                                   /*showed_interstitial=*/true);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kBadURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            SBThreatType::SB_THREAT_TYPE_URL_MALWARE);

  // Dismissing navigation 71 now clears the remaining pending entry.
  ui_manager()->OnBlockingPageDone({second_resource}, /*proceed=*/false,
                                   web_contents(), GURL(kBadURL),
                                   /*showed_interstitial=*/true);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kBadURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            std::nullopt);
}

TEST_F(
    SafeBrowsingUIManagerTest,
    OnBlockingPageDoneDontProceed_NulloptNavigationIdDoesNotStealTrackedNavigation) {
  // Insert a pending entry without a `navigation_id` (e.g., Glic or password
  // protection) followed by a navigation-tracked pending entry on the same
  // host.
  security_interstitials::UnsafeResource untracked_resource =
      MakeUnsafeResource(kBadURL, SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  untracked_resource.navigation_id = std::nullopt;
  AddToAllowlist(untracked_resource, /*pending=*/true);

  security_interstitials::UnsafeResource tracked_resource =
      MakeUnsafeResource(kBadURL, SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  tracked_resource.navigation_id = 80;
  AddToAllowlist(tracked_resource, /*pending=*/true);

  // Dismissing the `std::nullopt` entry removes that entry rather than
  // stealing navigation 80's entry; otherwise dismissing navigation 80 next
  // would leave the `std::nullopt` entry permanently leaked.
  ui_manager()->OnBlockingPageDone({untracked_resource}, /*proceed=*/false,
                                   web_contents(), GURL(kBadURL),
                                   /*showed_interstitial=*/true);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kBadURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            SBThreatType::SB_THREAT_TYPE_URL_MALWARE);

  ui_manager()->OnBlockingPageDone({tracked_resource}, /*proceed=*/false,
                                   web_contents(), GURL(kBadURL),
                                   /*showed_interstitial=*/true);
  EXPECT_EQ(GetAllowlistedThreatType(GURL(kBadURL), /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            std::nullopt);
}

TEST_F(SafeBrowsingUIManagerTest,
       RemoveAllowlistUrlSetThreatType_PendingWithNavigationId) {
  const GURL url(kBadURL);
  ui_manager()->AddToAllowlistUrlSet(
      url, /*navigation_id=*/90, web_contents(), /*is_pending=*/true,
      SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  // Non-matching threat type preserves the navigation-tracked pending entry.
  RemoveAllowlistUrlSetThreatTypeForNavigation(
      url, /*navigation_id=*/90, /*from_pending_only=*/true,
      SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  EXPECT_EQ(GetAllowlistedThreatType(url, /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  // Matching threat type removes it.
  RemoveAllowlistUrlSetThreatTypeForNavigation(
      url, /*navigation_id=*/90, /*from_pending_only=*/true,
      SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  EXPECT_EQ(GetAllowlistedThreatType(url, /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            std::nullopt);
}

TEST_F(SafeBrowsingUIManagerTest,
       RemoveAllowlistUrlSet_NulloptNavigationIdFallsBackToTrackedNavigation) {
  const GURL url(kBadURL);
  ui_manager()->AddToAllowlistUrlSet(url, /*navigation_id=*/95, web_contents(),
                                     /*is_pending=*/true,
                                     SBThreatType::SB_THREAT_TYPE_URL_PHISHING);

  RemoveAllowlistUrlSet(url, /*navigation_id=*/std::nullopt,
                        /*from_pending_only=*/true);
  EXPECT_EQ(GetAllowlistedThreatType(url, /*entry=*/nullptr,
                                     /*allowlist_only=*/false),
            std::nullopt);
}

TEST_F(
    SafeBrowsingUIManagerTest,
    DisplayBlockingPage_PostCommitInterstitialAlreadyPendingDoesNotLeakAllowlistOrReport) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kCreateWarningShownClientSafeBrowsingReports);

  AsyncCheckTracker::GetOrCreateForWebContents(web_contents(), ui_manager());

  const GURL first_url("https://www.malware.com/first");
  auto nav_1 = content::NavigationSimulator::CreateBrowserInitiated(
      first_url, web_contents());
  nav_1->Start();
  const int64_t nav_id_1 = nav_1->GetNavigationHandle()->GetNavigationId();
  nav_1->Commit();

  const GURL second_url("https://www.malware.com/second");
  auto nav_2 = content::NavigationSimulator::CreateRendererInitiated(
      second_url, main_rfh());
  nav_2->Start();
  const int64_t nav_id_2 = nav_2->GetNavigationHandle()->GetNavigationId();
  nav_2->Commit();

  security_interstitials::UnsafeResource resource_1 =
      MakeUnsafeResource(first_url.spec().c_str());
  resource_1.navigation_id = nav_id_1;
  resource_1.threat_source = ThreatSource::URL_REAL_TIME_CHECK;
  SafeBrowsingCallbackWaiter waiter_1;
  resource_1.callback =
      base::BindRepeating(&SafeBrowsingCallbackWaiter::OnBlockingPageDone,
                          base::Unretained(&waiter_1));
  resource_1.callback_sequence = content::GetUIThreadTaskRunner({});

  ui_manager()->DisplayBlockingPage(resource_1);
  waiter_1.WaitForCallback();
  EXPECT_TRUE(waiter_1.callback_called());
  EXPECT_FALSE(waiter_1.proceed());
  EXPECT_FALSE(waiter_1.showed_interstitial());
  EXPECT_FALSE(waiter_1.has_post_commit_interstitial_skipped());
  EXPECT_EQ(ui_manager()->warning_shown_report_count(), 1);

  auto* interstitial_helper =
      security_interstitials::SecurityInterstitialTabHelper::FromWebContents(
          web_contents());
  ASSERT_TRUE(interstitial_helper);
  ASSERT_TRUE(interstitial_helper->HasPendingOrActiveInterstitial());

  // A second post-commit failure on the same host while the first interstitial
  // is pending must still run its callback, without logging a second report or
  // adding a leaked pending allowlist entry.
  security_interstitials::UnsafeResource resource_2 =
      MakeUnsafeResource(second_url.spec().c_str());
  resource_2.navigation_id = nav_id_2;
  resource_2.threat_source = ThreatSource::URL_REAL_TIME_CHECK;
  SafeBrowsingCallbackWaiter waiter_2;
  resource_2.callback =
      base::BindRepeating(&SafeBrowsingCallbackWaiter::OnBlockingPageDone,
                          base::Unretained(&waiter_2));
  resource_2.callback_sequence = content::GetUIThreadTaskRunner({});

  ui_manager()->DisplayBlockingPage(resource_2);
  waiter_2.WaitForCallback();
  EXPECT_TRUE(waiter_2.callback_called());
  EXPECT_FALSE(waiter_2.proceed());
  EXPECT_FALSE(waiter_2.showed_interstitial());
  EXPECT_FALSE(waiter_2.has_post_commit_interstitial_skipped());
  EXPECT_EQ(ui_manager()->warning_shown_report_count(), 1);

  // A single "Back to safety" (proceed = false) for the first interstitial
  // must completely clear the host from the pending allowlist.
  ui_manager()->OnBlockingPageDone({resource_1}, /*proceed=*/false,
                                   web_contents(), first_url,
                                   /*showed_interstitial=*/true);
  SBThreatType threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
  EXPECT_FALSE(ui_manager()->IsUrlAllowlistedOrPendingForWebContents(
      first_url, /*entry=*/nullptr, web_contents(), /*allowlist_only=*/false,
      &threat_type));
}

TEST_F(SafeBrowsingUIManagerTest,
       IsAllowlisted_BypassedCrossHostRedirectSourceAfterSameOriginNav) {
  AsyncCheckTracker::GetOrCreateForWebContents(web_contents(), ui_manager());

  // User already bypassed `kRedirectURL` in this tab.
  AddToAllowlistForMalware(kRedirectURL, /*pending=*/false);

  // Navigation 1 redirects from `kRedirectURL` to `https://www.good.com/a`.
  const GURL good_a("https://www.good.com/a");
  auto nav_1 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kRedirectURL), web_contents());
  nav_1->Start();
  const int64_t nav_id_1 = nav_1->GetNavigationHandle()->GetNavigationId();
  nav_1->Redirect(good_a);
  nav_1->Commit();

  // Navigation 2 commits `https://www.good.com/b`, replacing the last
  // committed NavigationEntry's redirect chain.
  const GURL good_b("https://www.good.com/b");
  auto nav_2 =
      content::NavigationSimulator::CreateRendererInitiated(good_b, main_rfh());
  nav_2->Start();
  nav_2->Commit();

  security_interstitials::UnsafeResource resource =
      MakeUnsafeResource(kRedirectURL);
  resource.navigation_id = nav_id_1;
  resource.threat_source = ThreatSource::URL_REAL_TIME_CHECK;
  EXPECT_TRUE(IsAllowlisted(resource));
}

TEST_F(SafeBrowsingUIManagerTest,
       WarningShownReport_SupersededNavigationDoesNotAttributeNewerPage) {
  AsyncCheckTracker::GetOrCreateForWebContents(web_contents(), ui_manager());

  const GURL first_url("https://www.malware.com/first");
  auto nav_1 = content::NavigationSimulator::CreateBrowserInitiated(
      first_url, web_contents());
  nav_1->Start();
  const int64_t nav_id_1 = nav_1->GetNavigationHandle()->GetNavigationId();
  nav_1->Commit();

  const GURL second_url("https://www.malware.com/second");
  auto nav_2 = content::NavigationSimulator::CreateRendererInitiated(
      second_url, main_rfh());
  nav_2->Start();
  const int64_t nav_id_2 = nav_2->GetNavigationHandle()->GetNavigationId();
  nav_2->Commit();
  web_contents()->GetController().GetLastCommittedEntry()->SetReferrer(
      content::Referrer(first_url, network::mojom::ReferrerPolicy::kDefault));

  // A retained resource for the superseded navigation must not fall back to
  // `nav_2`'s NavigationEntry or attribute `nav_2`'s URL/referrer in the
  // WARNING_SHOWN report.
  security_interstitials::UnsafeResource resource_1 =
      MakeUnsafeResource(first_url.spec().c_str());
  resource_1.navigation_id = nav_id_1;
  resource_1.threat_source = ThreatSource::URL_REAL_TIME_CHECK;
  resource_1.is_async_check = true;
  EXPECT_EQ(unsafe_resource_util::GetNavigationEntryForResource(resource_1),
            nullptr);
  ui_manager()->CreateAndSendClientSafeBrowsingWarningShownReport(resource_1);
  ASSERT_EQ(ui_manager()->warning_shown_reports().size(), 1u);
  EXPECT_EQ(ui_manager()->warning_shown_reports()[0].url(), first_url.spec());
  EXPECT_FALSE(ui_manager()->warning_shown_reports()[0].has_page_url());
  EXPECT_FALSE(ui_manager()->warning_shown_reports()[0].has_referrer_url());

  // The currently committed navigation still resolves its NavigationEntry and
  // populates page_url and referrer_url.
  security_interstitials::UnsafeResource resource_2 =
      MakeUnsafeResource(second_url.spec().c_str());
  resource_2.navigation_id = nav_id_2;
  resource_2.threat_source = ThreatSource::URL_REAL_TIME_CHECK;
  resource_2.is_async_check = true;
  EXPECT_NE(unsafe_resource_util::GetNavigationEntryForResource(resource_2),
            nullptr);
  ui_manager()->CreateAndSendClientSafeBrowsingWarningShownReport(resource_2);
  ASSERT_EQ(ui_manager()->warning_shown_reports().size(), 2u);
  EXPECT_EQ(ui_manager()->warning_shown_reports()[1].url(), second_url.spec());
  EXPECT_EQ(ui_manager()->warning_shown_reports()[1].page_url(),
            second_url.spec());
  EXPECT_EQ(ui_manager()->warning_shown_reports()[1].referrer_url(),
            first_url.spec());
}

TEST(BaseBlockingPageReportingInfoTest, ClientSideDetectionBillingScamVerdict) {
  security_interstitials::UnsafeResource resource;
  resource.url = GURL("https://example.test/");
  resource.threat_type = SBThreatType::SB_THREAT_TYPE_BILLING;
  resource.threat_source = ThreatSource::CLIENT_SIDE_DETECTION;
  resource.threat_subtype = ThreatSubtype::SCAM_EXPERIMENT_VERDICT_BILLING;
  resource.is_from_notification_permission_prompt = false;

  security_interstitials::MetricsHelper::ReportDetails reporting_info =
      BaseBlockingPage::GetReportingInfo(
          {resource}, /*blocked_page_shown_timestamp=*/std::nullopt);

  // These values form the interstitial.billing.*.from_client_side_detection
  // histogram names.
  EXPECT_EQ(reporting_info.metric_prefix, "billing");
  EXPECT_EQ(reporting_info.extra_suffix, "from_client_side_detection");
  EXPECT_THAT(reporting_info.extra_extra_suffixes,
              ::testing::ElementsAre("scam_experiment_verdict_billing"));
}

TEST(BaseBlockingPageReportingInfoTest,
     ClientSideDetectionPhishingNotificationBreakdown) {
  security_interstitials::UnsafeResource notification_resource;
  notification_resource.url = GURL("https://example.test/");
  notification_resource.threat_type =
      SBThreatType::SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING;
  notification_resource.threat_source = ThreatSource::CLIENT_SIDE_DETECTION;
  notification_resource.is_from_notification_permission_prompt = true;

  security_interstitials::MetricsHelper::ReportDetails notification_info =
      BaseBlockingPage::GetReportingInfo(
          {notification_resource},
          /*blocked_page_shown_timestamp=*/std::nullopt);
  EXPECT_EQ(notification_info.metric_prefix, "phishing");
  EXPECT_EQ(notification_info.extra_suffix, "from_client_side_detection");
  EXPECT_THAT(notification_info.extra_extra_suffixes,
              ::testing::ElementsAre("notification_permission_prompt"));

  security_interstitials::UnsafeResource scam_resource;
  scam_resource.url = GURL("https://example.test/");
  scam_resource.threat_type =
      SBThreatType::SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING;
  scam_resource.threat_source = ThreatSource::CLIENT_SIDE_DETECTION;
  scam_resource.threat_subtype = ThreatSubtype::SCAM_EXPERIMENT_VERDICT_1;
  scam_resource.is_from_notification_permission_prompt = false;

  security_interstitials::MetricsHelper::ReportDetails scam_info =
      BaseBlockingPage::GetReportingInfo(
          {scam_resource}, /*blocked_page_shown_timestamp=*/std::nullopt);
  EXPECT_EQ(scam_info.metric_prefix, "phishing");
  EXPECT_EQ(scam_info.extra_suffix, "from_client_side_detection");
  EXPECT_THAT(scam_info.extra_extra_suffixes,
              ::testing::ElementsAre("scam_experiment_verdict_1",
                                     "non_notification_permission_prompt"));
}

#if BUILDFLAG(IS_ANDROID)
class SafeBrowsingUIManagerAndroidHatsTest : public SafeBrowsingUIManagerTest {
 protected:
  SafeBrowsingUIManagerAndroidHatsTest()
      : trigger_manager_(ui_manager(), /*local_state_prefs=*/nullptr) {
    feature_list_.InitAndEnableFeature(kRedWarningSurveyAndroid);
  }

  TriggerManager* trigger_manager() { return &trigger_manager_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  TriggerManager trigger_manager_;
};

TEST_F(SafeBrowsingUIManagerAndroidHatsTest, FinishThreatDetails_Proceed) {
  StartNavigation(kBadURL);
  security_interstitials::UnsafeResource resource =
      MakeUnsafeResource(kBadURL, SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  resource.threat_source = ThreatSource::ANDROID_SAFEBROWSING;
  TestSafeBrowsingBlockingPage blocking_page(
      ui_manager(), web_contents(), GURL(kBadURL), {resource},
      /*is_proceed_anyway_disabled=*/false, trigger_manager());

  // Simulate the user clicking Proceed ("1" == CMD_PROCEED).
  blocking_page.CommandReceived("1");
  blocking_page.OnInterstitialClosing();

  ASSERT_EQ(1u, ui_manager()->survey_reports().size());
  const auto& [report, is_tab_closed] = ui_manager()->survey_reports()[0];
  EXPECT_FALSE(is_tab_closed);
  EXPECT_TRUE(report.did_proceed());
  EXPECT_EQ(ClientSafeBrowsingReportRequest::URL_PHISHING, report.type());
  EXPECT_EQ(GURL(kBadURL), GURL(report.url()));
  ASSERT_EQ(1, report.interstitial_interactions_size());
  EXPECT_EQ(
      ClientSafeBrowsingReportRequest::InterstitialInteraction::CMD_PROCEED,
      report.interstitial_interactions(0).security_interstitial_interaction());
}

TEST_F(SafeBrowsingUIManagerAndroidHatsTest, FinishThreatDetails_DontProceed) {
  StartNavigation(kBadURL);
  security_interstitials::UnsafeResource resource =
      MakeUnsafeResource(kBadURL, SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  resource.threat_source = ThreatSource::ANDROID_SAFEBROWSING;
  TestSafeBrowsingBlockingPage blocking_page(
      ui_manager(), web_contents(), GURL(kBadURL), {resource},
      /*is_proceed_anyway_disabled=*/false, trigger_manager());

  // Simulate the user clicking Back to safety ("0" == CMD_DONT_PROCEED).
  blocking_page.CommandReceived("0");
  blocking_page.OnInterstitialClosing();

  ASSERT_EQ(1u, ui_manager()->survey_reports().size());
  const auto& [report, is_tab_closed] = ui_manager()->survey_reports()[0];
  EXPECT_FALSE(is_tab_closed);
  EXPECT_FALSE(report.did_proceed());
  EXPECT_EQ(ClientSafeBrowsingReportRequest::URL_PHISHING, report.type());
  EXPECT_EQ(GURL(kBadURL), GURL(report.url()));
  ASSERT_EQ(1, report.interstitial_interactions_size());
  EXPECT_EQ(
      ClientSafeBrowsingReportRequest::InterstitialInteraction::
          CMD_DONT_PROCEED,
      report.interstitial_interactions(0).security_interstitial_interaction());
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace safe_browsing
