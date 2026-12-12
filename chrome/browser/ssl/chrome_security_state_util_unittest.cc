// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ssl/chrome_security_state_util.h"

#include <cstdint>
#include <optional>

#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/safe_browsing/content/browser/interstitials/base_ui_manager.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/security_state/core/security_state.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "net/base/net_errors.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace chrome_security_state {
namespace {

constexpr char kSuspiciousUrl[] = "https://suspicious.example/page";
constexpr char kBlobUrl[] = "blob:https://suspicious.example/1234-5678";

class ChromeSecurityStateUtilTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    sb_service_ =
        base::MakeRefCounted<safe_browsing::TestSafeBrowsingService>();
    ui_manager_ =
        base::MakeRefCounted<safe_browsing::TestSafeBrowsingUIManager>();
    sb_service_->SetUIManager(ui_manager_.get());
    TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(
        sb_service_.get());
  }

  void TearDown() override {
    DeleteContents();
    TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(nullptr);
    sb_service_.reset();
    ui_manager_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  void CommitFlaggedPage(safe_browsing::SBThreatType threat_type) {
    const GURL url(kSuspiciousUrl);
    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        url, web_contents());
    navigation->Start();
    const int64_t nav_id = navigation->GetNavigationHandle()->GetNavigationId();
    navigation->Commit();
    ui_manager_->AddToAllowlistUrlSet(url, nav_id, web_contents(),
                                      /*is_pending=*/true, threat_type);
  }

  safe_browsing::TestSafeBrowsingUIManager& ui_manager() {
    return *ui_manager_;
  }

 private:
  scoped_refptr<safe_browsing::TestSafeBrowsingService> sb_service_;
  scoped_refptr<safe_browsing::TestSafeBrowsingUIManager> ui_manager_;
};

TEST_F(ChromeSecurityStateUtilTest,
       HostlessBlobInheritsPendingSuspiciousSiteStatus) {
  CommitFlaggedPage(
      safe_browsing::SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  content::NavigationSimulator::CreateRendererInitiated(GURL(kBlobUrl),
                                                        main_rfh())
      ->Commit();

  EXPECT_EQ(GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
}

TEST_F(ChromeSecurityStateUtilTest,
       HostlessDataInheritsViaOpaquePrecursorTuple) {
  CommitFlaggedPage(
      safe_browsing::SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("data:text/html,hello"), main_rfh())
      ->Commit();

  EXPECT_EQ(GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE);
}

TEST_F(ChromeSecurityStateUtilTest, KillSwitchDisablesHostlessFallback) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      safe_browsing::kSuspiciousSiteWarningPersistOnNonHttpNavigation);

  CommitFlaggedPage(
      safe_browsing::SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  content::NavigationSimulator::CreateRendererInitiated(GURL(kBlobUrl),
                                                        main_rfh())
      ->Commit();

  EXPECT_EQ(GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_NONE);
}

TEST_F(ChromeSecurityStateUtilTest, HostlessFallbackIgnoresOtherThreatTypes) {
  CommitFlaggedPage(safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  content::NavigationSimulator::CreateRendererInitiated(GURL(kBlobUrl),
                                                        main_rfh())
      ->Commit();

  EXPECT_EQ(GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_NONE);
}

TEST_F(ChromeSecurityStateUtilTest, HostlessFallbackSkipsNonHttpOrigin) {
  NavigateAndCommit(GURL("about:blank"));
  ui_manager().AddToAllowlistUrlSet(
      GURL(kSuspiciousUrl), /*navigation_id=*/std::nullopt, web_contents(),
      /*is_pending=*/true,
      safe_browsing::SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);

  EXPECT_EQ(GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_NONE);
}

TEST_F(ChromeSecurityStateUtilTest, HostlessFallbackSkipsPendingVisibleEntry) {
  CommitFlaggedPage(
      safe_browsing::SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  content::NavigationSimulator::CreateRendererInitiated(GURL(kBlobUrl),
                                                        main_rfh())
      ->Commit();

  auto pending_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("about:blank"), web_contents());
  pending_nav->Start();

  EXPECT_EQ(GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_NONE);
}

TEST_F(ChromeSecurityStateUtilTest, HostlessFallbackSkipsViewSourceEntry) {
  CommitFlaggedPage(
      safe_browsing::SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  content::NavigationSimulator::CreateRendererInitiated(GURL("about:blank"),
                                                        main_rfh())
      ->Commit();
  web_contents()->GetController().GetLastCommittedEntry()->SetVirtualURL(
      GURL("view-source:about:blank"));

  EXPECT_EQ(GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_NONE);
}

TEST_F(ChromeSecurityStateUtilTest, HostlessFallbackSkipsErrorPage) {
  CommitFlaggedPage(
      safe_browsing::SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  auto failed_nav = content::NavigationSimulator::CreateRendererInitiated(
      GURL(kBlobUrl), main_rfh());
  failed_nav->Fail(net::ERR_FAILED);
  failed_nav->CommitErrorPage();

  EXPECT_EQ(GetMaliciousContentStatus(web_contents()),
            security_state::MALICIOUS_CONTENT_STATUS_NONE);
}

}  // namespace
}  // namespace chrome_security_state
