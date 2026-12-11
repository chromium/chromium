// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/security_state/ios/security_state_utils.h"

#import <memory>
#import <optional>
#import <utility>

#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "components/security_state/core/security_state.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/security/security_style.h"
#import "ios/web/public/security/ssl_status.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "net/cert/cert_status_flags.h"
#import "net/cert/x509_certificate.h"
#import "net/cert/x509_util.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

// This test fixture sets up a FakeWebState with a FakeNavigationManager and an
// initial HTTP NavigationItem.
class SecurityStateUtilsTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    SafeBrowsingUrlAllowList::CreateForWebState(&web_state_);

    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    url_ = GURL("http://chromium.test");
    std::unique_ptr<web::NavigationItem> item = web::NavigationItem::Create();
    item->SetURL(url_);
    item->GetSSL().security_style = web::SECURITY_STYLE_UNAUTHENTICATED;
    navigation_manager->SetVisibleItem(item.get());
    navigation_item_ = std::move(item);
    web_state_.SetNavigationManager(std::move(navigation_manager));
  }

  web::WebState* web_state() { return &web_state_; }

  web::FakeNavigationManager* navigation_manager() {
    return static_cast<web::FakeNavigationManager*>(
        web_state_.GetNavigationManager());
  }

  std::unique_ptr<web::NavigationItem> CreateHttpItem(const GURL& url) {
    auto item = web::NavigationItem::Create();
    item->SetURL(url);
    item->GetSSL().security_style = web::SECURITY_STYLE_UNAUTHENTICATED;
    return item;
  }

  std::unique_ptr<web::NavigationItem> CreateHttpsItem(const GURL& url) {
    auto item = web::NavigationItem::Create();
    item->SetURL(url);
    item->GetSSL().security_style = web::SECURITY_STYLE_AUTHENTICATED;
    item->GetSSL().certificate = net::X509Certificate::CreateFromBytes(
        net::x509_util::CreateUnusableCert("CN=Test"));
    EXPECT_TRUE(item->GetSSL().certificate);
    return item;
  }

  std::unique_ptr<web::NavigationItem> CreateBrokenHttpsItem(const GURL& url) {
    auto item = CreateHttpsItem(url);
    item->GetSSL().security_style = web::SECURITY_STYLE_AUTHENTICATION_BROKEN;
    item->GetSSL().cert_status = net::CERT_STATUS_AUTHORITY_INVALID;
    return item;
  }

  void SetNavigationItems(std::unique_ptr<web::NavigationItem> committed,
                          std::unique_ptr<web::NavigationItem> visible) {
    navigation_manager()->SetLastCommittedItem(committed.get());
    navigation_manager()->SetVisibleItem(visible.get());
    committed_item_ = std::move(committed);
    navigation_item_ = std::move(visible);
  }

  GURL url_;
  std::unique_ptr<web::NavigationItem> committed_item_;
  std::unique_ptr<web::NavigationItem> navigation_item_;
  web::FakeWebState web_state_;
};

// Verifies GetMaliciousContentStatus() return values.
TEST_F(SecurityStateUtilsTest, GetMaliciousContentStatus) {
  using enum safe_browsing::SBThreatType;

  SafeBrowsingUrlAllowList* allow_list =
      SafeBrowsingUrlAllowList::FromWebState(web_state());
  std::map<security_state::MaliciousContentStatus,
           std::vector<safe_browsing::SBThreatType>>
      threats_types_for_content_statuses = {
          {security_state::MALICIOUS_CONTENT_STATUS_SOCIAL_ENGINEERING,
           {SB_THREAT_TYPE_UNUSED, SB_THREAT_TYPE_SAFE,
            SB_THREAT_TYPE_URL_PHISHING,
            SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING}},
          {security_state::MALICIOUS_CONTENT_STATUS_MALWARE,
           {SB_THREAT_TYPE_URL_MALWARE}},
          {security_state::MALICIOUS_CONTENT_STATUS_UNWANTED_SOFTWARE,
           {SB_THREAT_TYPE_URL_UNWANTED}},
          {security_state::MALICIOUS_CONTENT_STATUS_BILLING,
           {SB_THREAT_TYPE_SAVED_PASSWORD_REUSE,
            SB_THREAT_TYPE_SIGNED_IN_SYNC_PASSWORD_REUSE,
            SB_THREAT_TYPE_SIGNED_IN_NON_SYNC_PASSWORD_REUSE,
            SB_THREAT_TYPE_ENTERPRISE_PASSWORD_REUSE, SB_THREAT_TYPE_BILLING}},
          {security_state::MALICIOUS_CONTENT_STATUS_MANAGED_POLICY_BLOCK,
           {SB_THREAT_TYPE_MANAGED_POLICY_BLOCK}},
          {security_state::MALICIOUS_CONTENT_STATUS_MANAGED_POLICY_WARN,
           {SB_THREAT_TYPE_MANAGED_POLICY_WARN}}};

  for (auto& pair : threats_types_for_content_statuses) {
    security_state::MaliciousContentStatus status = pair.first;
    for (auto& threat : pair.second) {
      allow_list->RemovePendingUnsafeNavigationDecisions(url_);
      allow_list->AddPendingUnsafeNavigationDecision(url_, threat);
      EXPECT_EQ(status, security_state::GetMaliciousContentStatus(web_state()))
          << "Unexpected MaliciousContentStatus for SBThreatType: "
          << static_cast<int>(threat);
    }
  }
}

// Verifies GetSecurityLevelForWebState() for malicious content.
TEST_F(SecurityStateUtilsTest, GetSecurityLevelForWebStateMaliciousContent) {
  // The test fixture loads an http page, so the initial state is WARNING.
  ASSERT_EQ(security_state::WARNING,
            security_state::GetSecurityLevelForWebState(web_state()));

  SafeBrowsingUrlAllowList* allow_list =
      SafeBrowsingUrlAllowList::FromWebState(web_state());
  allow_list->AddPendingUnsafeNavigationDecision(
      url_, safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  EXPECT_EQ(security_state::DANGEROUS,
            security_state::GetSecurityLevelForWebState(web_state()));
}

// Tests GetSecurityLevelForWebState() when an error page has a virtual URL with
// a certificate error.
TEST_F(SecurityStateUtilsTest,
       GetSecurityLevelForWebStateWithVirtualURLCertError) {
  web::NavigationItem* item =
      web_state()->GetNavigationManager()->GetVisibleItem();
  ASSERT_TRUE(item);
  item->SetURL(GURL("file:///error_page.html"));
  item->SetVirtualURL(GURL("https://example.test"));
  item->GetSSL().security_style = web::SECURITY_STYLE_AUTHENTICATION_BROKEN;
  item->GetSSL().cert_status = net::CERT_STATUS_AUTHORITY_INVALID;
  item->GetSSL().certificate = net::X509Certificate::CreateFromBytes(
      net::x509_util::CreateUnusableCert("CN=Error"));
  ASSERT_TRUE(item->GetSSL().certificate);

  EXPECT_EQ(security_state::DANGEROUS,
            security_state::GetSecurityLevelForWebState(web_state()));
}

// Tests GetMaliciousContentStatus() when an error page has a virtual URL with
// malicious content.
TEST_F(SecurityStateUtilsTest, GetMaliciousContentStatusWithVirtualURL) {
  web::NavigationItem* item =
      web_state()->GetNavigationManager()->GetVisibleItem();
  ASSERT_TRUE(item);
  const GURL virtual_url("https://malware.test");
  item->SetURL(GURL("file:///error_page.html"));
  item->SetVirtualURL(virtual_url);

  SafeBrowsingUrlAllowList* allow_list =
      SafeBrowsingUrlAllowList::FromWebState(web_state());
  allow_list->AddPendingUnsafeNavigationDecision(
      virtual_url, safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_MALWARE);

  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_MALWARE,
            security_state::GetMaliciousContentStatus(web_state()));
  EXPECT_EQ(security_state::DANGEROUS,
            security_state::GetSecurityLevelForWebState(web_state()));
}

// Tests `GetCommittedSecurityLevelForWebState()` and
// `GetCommittedSecurityContextForWebState()` with a null `WebState` and when no
// committed item exists.
TEST_F(SecurityStateUtilsTest,
       GetCommittedSecurityLevelForWebStateNullAndNoCommittedItem) {
  EXPECT_EQ(security_state::NONE,
            security_state::GetCommittedSecurityLevelForWebState(nullptr));
  EXPECT_FALSE(security_state::GetCommittedSecurityContextForWebState(nullptr)
                   .has_value());
  // `SetUp()` only sets the visible item, leaving `LastCommittedItem` null.
  EXPECT_EQ(security_state::NONE,
            security_state::GetCommittedSecurityLevelForWebState(web_state()));
  EXPECT_FALSE(
      security_state::GetCommittedSecurityContextForWebState(web_state())
          .has_value());
}

// Tests all helpers when `WebState` is null or has no `NavigationManager`.
TEST_F(SecurityStateUtilsTest, NullWebStateAndMissingNavigationManager) {
  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_NONE,
            security_state::GetMaliciousContentStatus(nullptr));
  std::unique_ptr<security_state::VisibleSecurityState> null_state =
      security_state::GetVisibleSecurityStateForWebState(nullptr);
  ASSERT_TRUE(null_state);
  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_NONE,
            null_state->malicious_content_status);
  EXPECT_FALSE(null_state->connection_info_initialized);
  EXPECT_EQ(security_state::NONE,
            security_state::GetSecurityLevelForWebState(nullptr));

  web::FakeWebState web_state_without_nav_manager;
  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_NONE,
            security_state::GetMaliciousContentStatus(
                &web_state_without_nav_manager));
  std::unique_ptr<security_state::VisibleSecurityState> no_nav_state =
      security_state::GetVisibleSecurityStateForWebState(
          &web_state_without_nav_manager);
  ASSERT_TRUE(no_nav_state);
  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_NONE,
            no_nav_state->malicious_content_status);
  EXPECT_FALSE(no_nav_state->connection_info_initialized);
  EXPECT_EQ(security_state::NONE, security_state::GetSecurityLevelForWebState(
                                      &web_state_without_nav_manager));
  EXPECT_EQ(security_state::NONE,
            security_state::GetCommittedSecurityLevelForWebState(
                &web_state_without_nav_manager));
  EXPECT_FALSE(security_state::GetCommittedSecurityContextForWebState(
                   &web_state_without_nav_manager)
                   .has_value());
}

// Tests that `GetCommittedSecurityLevelForWebState()` and
// `GetCommittedSecurityContextForWebState()` use the committed item rather than
// the visible item.
TEST_F(SecurityStateUtilsTest,
       GetCommittedSecurityLevelForWebStateUsesCommittedItem) {
  const GURL http_url("http://example.test");
  const GURL https_url("https://other.test");
  SetNavigationItems(CreateHttpItem(http_url), CreateHttpsItem(https_url));
  EXPECT_EQ(security_state::SECURE,
            security_state::GetSecurityLevelForWebState(web_state()));
  EXPECT_EQ(security_state::WARNING,
            security_state::GetCommittedSecurityLevelForWebState(web_state()));
  std::optional<security_state::CommittedSecurityContext> http_context =
      security_state::GetCommittedSecurityContextForWebState(web_state());
  ASSERT_TRUE(http_context.has_value());
  EXPECT_EQ(security_state::WARNING, http_context->security_level);
  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_NONE,
            http_context->malicious_content_status);
  EXPECT_EQ(http_url, http_context->url);
  EXPECT_FALSE(http_context->ssl_status.certificate);

  const GURL committed_https_url("https://example.test");
  SetNavigationItems(CreateHttpsItem(committed_https_url),
                     CreateHttpItem(GURL("http://other.test")));
  EXPECT_EQ(security_state::WARNING,
            security_state::GetSecurityLevelForWebState(web_state()));
  EXPECT_EQ(security_state::SECURE,
            security_state::GetCommittedSecurityLevelForWebState(web_state()));
  std::optional<security_state::CommittedSecurityContext> https_context =
      security_state::GetCommittedSecurityContextForWebState(web_state());
  ASSERT_TRUE(https_context.has_value());
  EXPECT_EQ(security_state::SECURE, https_context->security_level);
  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_NONE,
            https_context->malicious_content_status);
  EXPECT_EQ(committed_https_url, https_context->url);
  EXPECT_TRUE(https_context->ssl_status.certificate);
}

// Tests `GetCommittedSecurityLevelForWebState()` when the committed item has a
// certificate error.
TEST_F(SecurityStateUtilsTest,
       GetCommittedSecurityLevelForWebStateWithCertError) {
  SetNavigationItems(CreateBrokenHttpsItem(GURL("https://example.test")),
                     CreateHttpsItem(GURL("https://other.test")));

  EXPECT_EQ(security_state::SECURE,
            security_state::GetSecurityLevelForWebState(web_state()));
  EXPECT_EQ(security_state::DANGEROUS,
            security_state::GetCommittedSecurityLevelForWebState(web_state()));
  std::optional<security_state::CommittedSecurityContext> context =
      security_state::GetCommittedSecurityContextForWebState(web_state());
  ASSERT_TRUE(context.has_value());
  EXPECT_EQ(security_state::DANGEROUS, context->security_level);
  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_NONE,
            context->malicious_content_status);
}

// Tests that items with a `view-source:` virtual URL report `NONE` when clean
// and still evaluate Safe Browsing and certificate errors using the actual
// loaded URL.
TEST_F(SecurityStateUtilsTest, RewrittenViewSourceURLUsesActualURL) {
  const GURL actual_url("https://example.test");
  const GURL view_source_url("view-source:https://example.test");
  auto committed = CreateHttpsItem(actual_url);
  committed->SetVirtualURL(view_source_url);
  auto visible = CreateHttpsItem(actual_url);
  visible->SetVirtualURL(view_source_url);
  SetNavigationItems(std::move(committed), std::move(visible));

  EXPECT_TRUE(security_state::GetVisibleSecurityStateForWebState(web_state())
                  ->is_view_source);
  EXPECT_EQ(security_state::NONE,
            security_state::GetSecurityLevelForWebState(web_state()));
  EXPECT_EQ(security_state::NONE,
            security_state::GetCommittedSecurityLevelForWebState(web_state()));

  SafeBrowsingUrlAllowList::FromWebState(web_state())
      ->AllowUnsafeNavigations(
          actual_url, safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_UNWANTED);
  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_UNWANTED_SOFTWARE,
            security_state::GetMaliciousContentStatus(web_state()));
  EXPECT_EQ(security_state::DANGEROUS,
            security_state::GetSecurityLevelForWebState(web_state()));
  EXPECT_EQ(security_state::DANGEROUS,
            security_state::GetCommittedSecurityLevelForWebState(web_state()));
  std::optional<security_state::CommittedSecurityContext> unwanted_context =
      security_state::GetCommittedSecurityContextForWebState(web_state());
  ASSERT_TRUE(unwanted_context.has_value());
  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_UNWANTED_SOFTWARE,
            unwanted_context->malicious_content_status);

  const GURL cert_error_url("https://other.test");
  const GURL cert_error_virtual_url("view-source:https://other.test");
  auto cert_committed = CreateBrokenHttpsItem(cert_error_url);
  cert_committed->SetVirtualURL(cert_error_virtual_url);
  auto cert_visible = CreateBrokenHttpsItem(cert_error_url);
  cert_visible->SetVirtualURL(cert_error_virtual_url);
  SetNavigationItems(std::move(cert_committed), std::move(cert_visible));

  EXPECT_EQ(security_state::DANGEROUS,
            security_state::GetSecurityLevelForWebState(web_state()));
  EXPECT_EQ(security_state::DANGEROUS,
            security_state::GetCommittedSecurityLevelForWebState(web_state()));
}

// Tests that items with an empty actual URL fall back to the virtual URL when
// evaluating security state.
TEST_F(SecurityStateUtilsTest, EmptyURLFallsBackToVirtualURL) {
  const GURL virtual_url("https://malware.test");
  auto committed = web::NavigationItem::Create();
  committed->SetVirtualURL(virtual_url);
  auto visible = web::NavigationItem::Create();
  visible->SetVirtualURL(virtual_url);
  SetNavigationItems(std::move(committed), std::move(visible));

  SafeBrowsingUrlAllowList::FromWebState(web_state())
      ->AddPendingUnsafeNavigationDecision(
          virtual_url, safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_MALWARE);

  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_MALWARE,
            security_state::GetMaliciousContentStatus(web_state()));
  EXPECT_EQ(security_state::DANGEROUS,
            security_state::GetSecurityLevelForWebState(web_state()));
  EXPECT_EQ(security_state::DANGEROUS,
            security_state::GetCommittedSecurityLevelForWebState(web_state()));
  std::optional<security_state::CommittedSecurityContext> context =
      security_state::GetCommittedSecurityContextForWebState(web_state());
  ASSERT_TRUE(context.has_value());
  EXPECT_EQ(security_state::DANGEROUS, context->security_level);
  EXPECT_EQ(security_state::MALICIOUS_CONTENT_STATUS_MALWARE,
            context->malicious_content_status);
  EXPECT_TRUE(context->url.is_empty());
}
