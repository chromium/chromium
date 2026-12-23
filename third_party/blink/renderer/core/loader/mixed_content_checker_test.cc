// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/loader/mixed_content_checker.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "build/chromecast_buildflags.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/mojom/referrer_policy.mojom-blink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/policy_container.mojom-blink.h"
#include "third_party/blink/public/mojom/loader/mixed_content.mojom-blink.h"
#include "third_party/blink/public/mojom/loader/request_context_frame_type.mojom-blink.h"
#include "third_party/blink/public/mojom/security_context/insecure_request_policy.mojom-shared.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/loader/mock_content_security_notifier.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/blob/blob_url.h"
#include "third_party/blink/renderer/platform/blob/blob_url_null_origin_map.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_client_settings_object.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_client_settings_object_snapshot.h"
#include "third_party/blink/renderer/platform/loader/fetch/https_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/https_state_features.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher_properties.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/loader/mixed_content.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"

namespace blink {

// Tests that `blink::MixedContentChecker::IsMixedContent` correctly detects or
// ignores many cases where there is or there is not mixed content respectively.
// Note: Renderer side version of
// `content::MixedContentCheckerTest::IsMixedContent`.
// Must be kept in sync manually!
// LINT.IfChange
TEST(MixedContentCheckerTest, IsMixedContent) {
  test::TaskEnvironment task_environment;
  struct TestCase {
    const char* origin;
    const char* target;
    bool expectation;
  } cases[] = {
      {"http://example.com/foo", "http://example.com/foo", false},
      {"http://example.com/foo", "https://example.com/foo", false},
      {"http://example.com/foo", "data:text/html,<p>Hi!</p>", false},
      {"http://example.com/foo", "about:blank", false},
      {"https://example.com/foo", "https://example.com/foo", false},
      {"https://example.com/foo", "wss://example.com/foo", false},
      {"https://example.com/foo", "data:text/html,<p>Hi!</p>", false},
      {"https://example.com/foo", "blob:https://example.com/foo", false},
      {"https://example.com/foo", "filesystem:https://example.com/foo", false},
      {"https://example.com/foo", "http://127.0.0.1/", false},
      {"https://example.com/foo", "http://[::1]/", false},
      {"https://example.com/foo", "http://a.localhost/", false},
      {"https://example.com/foo", "http://localhost/", false},

      {"https://example.com/foo", "http://example.com/foo", true},
      {"https://example.com/foo", "http://google.com/foo", true},
      {"https://example.com/foo", "ws://example.com/foo", true},
      {"https://example.com/foo", "ws://google.com/foo", true},
      {"https://example.com/foo", "http://192.168.1.1/", true},
      {"https://example.com/foo", "http://8.8.8.8/", true},
      {"https://example.com/foo", "blob:http://example.com/foo", true},
      {"https://example.com/foo", "blob:null/foo", true},
      {"https://example.com/foo", "filesystem:http://example.com/foo", true},
      {"https://example.com/foo", "filesystem:null/foo", true},
  };

  for (const auto& test : cases) {
    SCOPED_TRACE(testing::Message()
                 << "Origin: " << test.origin << ", Target: " << test.target
                 << ", Expectation: " << test.expectation);
    KURL origin_url(NullUrl(), test.origin);
    scoped_refptr<const SecurityOrigin> security_origin(
        SecurityOrigin::Create(origin_url));
    KURL target_url(NullUrl(), test.target);
    EXPECT_EQ(test.expectation, MixedContentChecker::IsMixedContent(
                                    security_origin.get(), target_url));
  }
}
// LINT.ThenChange(content/browser/renderer_host/mixed_content_checker_unittest.cc)

TEST(MixedContentCheckerTest, ContextTypeForInspector) {
  test::TaskEnvironment task_environment;
  auto dummy_page_holder = std::make_unique<DummyPageHolder>(gfx::Size(1, 1));
  dummy_page_holder->GetFrame().Loader().CommitNavigation(
      WebNavigationParams::CreateWithEmptyHTMLForTesting(
          KURL("http://example.test")),
      nullptr /* extra_data */);
  blink::test::RunPendingTasks();

  ResourceRequest not_mixed_content("https://example.test/foo.jpg");
  not_mixed_content.SetRequestContext(mojom::blink::RequestContextType::SCRIPT);
  EXPECT_EQ(mojom::blink::MixedContentContextType::kNotMixedContent,
            MixedContentChecker::ContextTypeForInspector(
                &dummy_page_holder->GetFrame(), not_mixed_content));

  dummy_page_holder->GetFrame().Loader().CommitNavigation(
      WebNavigationParams::CreateWithEmptyHTMLForTesting(
          KURL("https://example.test")),
      nullptr /* extra_data */);
  blink::test::RunPendingTasks();

  EXPECT_EQ(mojom::blink::MixedContentContextType::kNotMixedContent,
            MixedContentChecker::ContextTypeForInspector(
                &dummy_page_holder->GetFrame(), not_mixed_content));

  ResourceRequest blockable_mixed_content("http://example.test/foo.jpg");
  blockable_mixed_content.SetRequestContext(
      mojom::blink::RequestContextType::SCRIPT);
  EXPECT_EQ(mojom::blink::MixedContentContextType::kBlockable,
            MixedContentChecker::ContextTypeForInspector(
                &dummy_page_holder->GetFrame(), blockable_mixed_content));

  ResourceRequest optionally_blockable_mixed_content(
      "http://example.test/foo.jpg");
  blockable_mixed_content.SetRequestContext(
      mojom::blink::RequestContextType::IMAGE);
  EXPECT_EQ(mojom::blink::MixedContentContextType::kOptionallyBlockable,
            MixedContentChecker::ContextTypeForInspector(
                &dummy_page_holder->GetFrame(), blockable_mixed_content));
}

TEST(MixedContentCheckerTest, HandleCertificateError) {
  test::TaskEnvironment task_environment;
  auto dummy_page_holder = std::make_unique<DummyPageHolder>(
      gfx::Size(1, 1), nullptr, MakeGarbageCollected<EmptyLocalFrameClient>());

  KURL main_resource_url(NullUrl(), "https://example.test");
  KURL displayed_url(NullUrl(), "https://example-displayed.test");
  KURL ran_url(NullUrl(), "https://example-ran.test");

  // Set up the mock content security notifier.
  testing::StrictMock<MockContentSecurityNotifier> mock_notifier;
  mojo::Remote<mojom::blink::ContentSecurityNotifier> notifier_remote;
  notifier_remote.Bind(mock_notifier.BindNewPipeAndPassRemote());

  dummy_page_holder->GetFrame().GetDocument()->SetURL(main_resource_url);
  ResourceResponse response1(ran_url);
  EXPECT_CALL(mock_notifier, NotifyContentWithCertificateErrorsRan()).Times(1);
  MixedContentChecker::HandleCertificateError(
      response1, mojom::blink::RequestContextType::SCRIPT,
      MixedContent::CheckModeForPlugin::kLax, *notifier_remote);

  ResourceResponse response2(displayed_url);
  mojom::blink::RequestContextType request_context =
      mojom::blink::RequestContextType::IMAGE;
  ASSERT_EQ(
      mojom::blink::MixedContentContextType::kOptionallyBlockable,
      MixedContent::ContextTypeFromRequestContext(
          request_context, MixedContentChecker::DecideCheckModeForPlugin(
                               dummy_page_holder->GetFrame().GetSettings())));
  EXPECT_CALL(mock_notifier, NotifyContentWithCertificateErrorsDisplayed())
      .Times(1);
  MixedContentChecker::HandleCertificateError(
      response2, request_context, MixedContent::CheckModeForPlugin::kLax,
      *notifier_remote);

  notifier_remote.FlushForTesting();
}

TEST(MixedContentCheckerTest, DetectMixedForm) {
  test::TaskEnvironment task_environment;
  KURL main_resource_url(NullUrl(), "https://example.test/");
  auto dummy_page_holder = std::make_unique<DummyPageHolder>(
      gfx::Size(1, 1), nullptr, MakeGarbageCollected<EmptyLocalFrameClient>());
  dummy_page_holder->GetFrame().Loader().CommitNavigation(
      WebNavigationParams::CreateWithEmptyHTMLForTesting(main_resource_url),
      nullptr /* extra_data */);
  blink::test::RunPendingTasks();

  KURL http_form_action_url(NullUrl(), "http://example-action.test/");
  KURL https_form_action_url(NullUrl(), "https://example-action.test/");
  KURL javascript_form_action_url(NullUrl(), "javascript:void(0);");
  KURL mailto_form_action_url(NullUrl(), "mailto:action@example-action.test");

  // mailto and http are non-secure form targets.
  EXPECT_TRUE(MixedContentChecker::IsMixedFormAction(
      &dummy_page_holder->GetFrame(), http_form_action_url,
      ReportingDisposition::kSuppressReporting));
  EXPECT_FALSE(MixedContentChecker::IsMixedFormAction(
      &dummy_page_holder->GetFrame(), https_form_action_url,
      ReportingDisposition::kSuppressReporting));
  EXPECT_FALSE(MixedContentChecker::IsMixedFormAction(
      &dummy_page_holder->GetFrame(), javascript_form_action_url,
      ReportingDisposition::kSuppressReporting));
  EXPECT_TRUE(MixedContentChecker::IsMixedFormAction(
      &dummy_page_holder->GetFrame(), mailto_form_action_url,
      ReportingDisposition::kSuppressReporting));
}

TEST(MixedContentCheckerTest, DetectMixedFavicon) {
  test::TaskEnvironment task_environment;
  KURL main_resource_url("https://example.test/");
  auto dummy_page_holder = std::make_unique<DummyPageHolder>(
      gfx::Size(1, 1), nullptr, MakeGarbageCollected<EmptyLocalFrameClient>());
  dummy_page_holder->GetFrame().Loader().CommitNavigation(
      WebNavigationParams::CreateWithEmptyHTMLForTesting(main_resource_url),
      nullptr /* extra_data */);
  blink::test::RunPendingTasks();
  dummy_page_holder->GetFrame().GetSettings()->SetAllowRunningOfInsecureContent(
      false);

  KURL http_favicon_url("http://example.test/favicon.png");
  KURL https_favicon_url("https://example.test/favicon.png");
  KURL http_ip_address_favicon_url("http://8.8.8.8/favicon.png");
  KURL http_local_ip_address_favicon_url("http://127.0.0.1/favicon.png");
  KURL http_ip_address_audio_url("http://8.8.8.8/test.mp3");

  // Set up the mock content security notifier.
  testing::StrictMock<MockContentSecurityNotifier> mock_notifier;
  mojo::Remote<mojom::blink::ContentSecurityNotifier> notifier_remote;
  notifier_remote.Bind(mock_notifier.BindNewPipeAndPassRemote());

  // Test that a mixed content favicon is correctly blocked.
  EXPECT_TRUE(MixedContentChecker::ShouldBlockFetch(
      &dummy_page_holder->GetFrame(), mojom::blink::RequestContextType::FAVICON,
      network::mojom::blink::IPAddressSpace::kPublic, http_favicon_url,
      ResourceRequest::RedirectStatus::kNoRedirect, http_favicon_url, String(),
      ReportingDisposition::kSuppressReporting, *notifier_remote));

  // Test that a secure favicon is not blocked.
  EXPECT_FALSE(MixedContentChecker::ShouldBlockFetch(
      &dummy_page_holder->GetFrame(), mojom::blink::RequestContextType::FAVICON,
      network::mojom::blink::IPAddressSpace::kPublic, https_favicon_url,
      ResourceRequest::RedirectStatus::kNoRedirect, https_favicon_url, String(),
      ReportingDisposition::kSuppressReporting, *notifier_remote));

  EXPECT_TRUE(MixedContentChecker::ShouldBlockFetch(
      &dummy_page_holder->GetFrame(), mojom::blink::RequestContextType::FAVICON,
      network::mojom::blink::IPAddressSpace::kPublic,
      http_ip_address_favicon_url, ResourceRequest::RedirectStatus::kNoRedirect,
      http_ip_address_favicon_url, String(),
      ReportingDisposition::kSuppressReporting, *notifier_remote));

  EXPECT_FALSE(MixedContentChecker::ShouldBlockFetch(
      &dummy_page_holder->GetFrame(), mojom::blink::RequestContextType::FAVICON,
      network::mojom::blink::IPAddressSpace::kPublic,
      http_local_ip_address_favicon_url,
      ResourceRequest::RedirectStatus::kNoRedirect,
      http_local_ip_address_favicon_url, String(),
      ReportingDisposition::kSuppressReporting, *notifier_remote));
}

TEST(MixedContentCheckerTest, DetectUpgradeableMixedContent) {
  test::TaskEnvironment task_environment;
  KURL main_resource_url("https://example.test/");
  auto dummy_page_holder = std::make_unique<DummyPageHolder>(
      gfx::Size(1, 1), nullptr, MakeGarbageCollected<EmptyLocalFrameClient>());
  dummy_page_holder->GetFrame().Loader().CommitNavigation(
      WebNavigationParams::CreateWithEmptyHTMLForTesting(main_resource_url),
      nullptr /* extra_data */);
  blink::test::RunPendingTasks();
  dummy_page_holder->GetFrame().GetSettings()->SetAllowRunningOfInsecureContent(
      false);

  KURL http_ip_address_audio_url("http://8.8.8.8/test.mp3");

  // Set up the mock content security notifier.
  testing::StrictMock<MockContentSecurityNotifier> mock_notifier;
  mojo::Remote<mojom::blink::ContentSecurityNotifier> notifier_remote;
  notifier_remote.Bind(mock_notifier.BindNewPipeAndPassRemote());

  const bool blocked = MixedContentChecker::ShouldBlockFetch(
      &dummy_page_holder->GetFrame(), mojom::blink::RequestContextType::AUDIO,
      network::mojom::blink::IPAddressSpace::kPublic, http_ip_address_audio_url,
      ResourceRequest::RedirectStatus::kNoRedirect, http_ip_address_audio_url,
      String(), ReportingDisposition::kSuppressReporting, *notifier_remote);

#if BUILDFLAG(ENABLE_CAST_RECEIVER)
  // Mixed Content from an insecure IP address is not blocked for Fuchsia Cast
  // Receivers.
  EXPECT_FALSE(blocked);
#else
  EXPECT_TRUE(blocked);
#endif  // BUILDFLAG(ENABLE_CAST_RECEIVER)
}

TEST(MixedContentCheckerTest, LNABypassTest) {
  base::test::ScopedFeatureList feature_list(
      network::features::kLocalNetworkAccessChecks);
  test::TaskEnvironment task_environment;
  KURL main_resource_url("https://example.test/");
  auto dummy_page_holder = std::make_unique<DummyPageHolder>(
      gfx::Size(1, 1), nullptr, MakeGarbageCollected<EmptyLocalFrameClient>());
  dummy_page_holder->GetFrame().Loader().CommitNavigation(
      WebNavigationParams::CreateWithEmptyHTMLForTesting(main_resource_url),
      nullptr /* extra_data */);
  blink::test::RunPendingTasks();
  dummy_page_holder->GetFrame().GetSettings()->SetAllowRunningOfInsecureContent(
      false);

  KURL local_favicon_url("http://mine.local/favicon.png");
  KURL http_favicon_url("http://example.test/favicon.png");
  KURL private_ip_favicon_url("http://192.168.1.1/favicon.png");

  // Set up the mock content security notifier.
  testing::StrictMock<MockContentSecurityNotifier> mock_notifier;
  mojo::Remote<mojom::blink::ContentSecurityNotifier> notifier_remote;
  notifier_remote.Bind(mock_notifier.BindNewPipeAndPassRemote());

  // Test that a mixed content favicon that is a LNA request (because of .local
  // domain) is not blocked
  EXPECT_FALSE(MixedContentChecker::ShouldBlockFetch(
      &dummy_page_holder->GetFrame(), mojom::blink::RequestContextType::FAVICON,
      network::mojom::blink::IPAddressSpace::kUnknown, local_favicon_url,
      ResourceRequest::RedirectStatus::kNoRedirect, local_favicon_url, String(),
      ReportingDisposition::kSuppressReporting, *notifier_remote));

  // Test that a mixed content favicon that is a LNA request (because of private
  // IP host) is not blocked
  EXPECT_FALSE(MixedContentChecker::ShouldBlockFetch(
      &dummy_page_holder->GetFrame(), mojom::blink::RequestContextType::FAVICON,
      network::mojom::blink::IPAddressSpace::kUnknown, private_ip_favicon_url,
      ResourceRequest::RedirectStatus::kNoRedirect, private_ip_favicon_url,
      String(), ReportingDisposition::kSuppressReporting, *notifier_remote));

  // Test that a mixed content favicon that is not a LNA request is blocked
  EXPECT_TRUE(MixedContentChecker::ShouldBlockFetch(
      &dummy_page_holder->GetFrame(), mojom::blink::RequestContextType::FAVICON,
      network::mojom::blink::IPAddressSpace::kUnknown, http_favicon_url,
      ResourceRequest::RedirectStatus::kNoRedirect, http_favicon_url, String(),
      ReportingDisposition::kSuppressReporting, *notifier_remote));

  // Test that a mixed content favicon that has a target_address_space argument
  // forcing it to be a LNA request is not blocked
  EXPECT_FALSE(MixedContentChecker::ShouldBlockFetch(
      &dummy_page_holder->GetFrame(), mojom::blink::RequestContextType::FAVICON,
      network::mojom::blink::IPAddressSpace::kLocal, http_favicon_url,
      ResourceRequest::RedirectStatus::kNoRedirect, http_favicon_url, String(),
      ReportingDisposition::kSuppressReporting, *notifier_remote));
}

class TestFetchClientSettingsObject : public FetchClientSettingsObject {
 public:
  TestFetchClientSettingsObject()
      : policies_(mojom::blink::PolicyContainerPolicies::New()) {
    policies_->referrer_policy = network::mojom::ReferrerPolicy::kAlways;
  }

  const KURL& GlobalObjectUrl() const override { return url; }
  HttpsState GetHttpsState() const override { return HttpsState::kModern; }
  mojom::blink::InsecureRequestPolicy GetInsecureRequestsPolicy()
      const override {
    return mojom::blink::InsecureRequestPolicy::kLeaveInsecureRequestsAlone;
  }

  // These are not used in test, but need to be implemented since they are pure
  // virtual.
  const KURL& BaseUrl() const override { return url; }
  const SecurityOrigin* GetSecurityOrigin() const override {
    return origin_.get();
  }
  const mojom::blink::PolicyContainerPolicies& GetPolicyContainerPolicies()
      const override {
    return *policies_;
  }
  KURL GetOutgoingReferrerUrl() const override { return KURL(); }
  AllowedByNosniff::MimeTypeCheck MimeTypeCheckForClassicWorkerScript()
      const override {
    return AllowedByNosniff::MimeTypeCheck::kStrict;
  }
  const InsecureNavigationsSet& GetUpgradeInsecureNavigationsSet()
      const override {
    return set;
  }
  void SetSecurityOrigin(String origin_url, String reference_origin) {
    KURL origin_kurl(origin_url);
    scoped_refptr<SecurityOrigin> reference =
        SecurityOrigin::CreateFromString(reference_origin);
    origin_ = SecurityOrigin::CreateWithReferenceOrigin(KURL(origin_url),
                                                        reference.get());
  }
  scoped_refptr<SecurityOrigin> GetSecurityOrigin() { return origin_; }

 private:
  const KURL url = KURL("https://example.test");
  const InsecureNavigationsSet set;
  scoped_refptr<SecurityOrigin> origin_;
  mojom::blink::PolicyContainerPoliciesPtr policies_;
};

TEST(MixedContentCheckerTest,
     NotAutoupgradedMixedContentHasUpgradeIfInsecureSet) {
  test::TaskEnvironment task_environment;
  ResourceRequest request;
  request.SetUrl(KURL("https://example.test"));
  request.SetRequestContext(mojom::blink::RequestContextType::AUDIO);
  TestFetchClientSettingsObject* settings =
      MakeGarbageCollected<TestFetchClientSettingsObject>();
  settings->SetSecurityOrigin("https://example.test", "");
  // Used to get a non-null document.
  DummyPageHolder holder;
  holder.GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(settings->GetSecurityOrigin());

  MixedContentChecker::UpgradeInsecureRequest(
      request, settings, holder.GetDocument().GetExecutionContext(),
      mojom::RequestContextFrameType::kTopLevel, nullptr, &holder.GetFrame());

  EXPECT_FALSE(request.IsAutomaticUpgrade());
  EXPECT_TRUE(request.UpgradeIfInsecure());
}

TEST(MixedContentCheckerTest, AutoupgradedMixedContentHasUpgradeIfInsecureSet) {
  test::TaskEnvironment task_environment;
  ResourceRequest request;
  request.SetUrl(KURL("http://example.test"));
  request.SetRequestContext(mojom::blink::RequestContextType::AUDIO);
  TestFetchClientSettingsObject* settings =
      MakeGarbageCollected<TestFetchClientSettingsObject>();
  settings->SetSecurityOrigin("https://example.test", "");

  // Used to get a non-null document.
  DummyPageHolder holder;
  holder.GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(settings->GetSecurityOrigin());

  MixedContentChecker::UpgradeInsecureRequest(
      request, settings, holder.GetDocument().GetExecutionContext(),
      mojom::RequestContextFrameType::kTopLevel, nullptr, &holder.GetFrame());

  EXPECT_TRUE(request.IsAutomaticUpgrade());
  EXPECT_TRUE(request.UpgradeIfInsecure());
}

TEST(MixedContentCheckerTest,
     AutoupgradeMixedContentWithLiteralLocalIpAddress) {
  test::TaskEnvironment task_environment;
  ResourceRequest request;
  request.SetUrl(KURL("http://127.0.0.1/"));
  request.SetRequestContext(mojom::blink::RequestContextType::AUDIO);
  TestFetchClientSettingsObject* settings =
      MakeGarbageCollected<TestFetchClientSettingsObject>();
  settings->SetSecurityOrigin("https://example.test", "");

  // Used to get a non-null document.
  DummyPageHolder holder;
  holder.GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(settings->GetSecurityOrigin());

  MixedContentChecker::UpgradeInsecureRequest(
      request, settings, holder.GetDocument().GetExecutionContext(),
      mojom::RequestContextFrameType::kTopLevel, nullptr, &holder.GetFrame());

  EXPECT_FALSE(request.IsAutomaticUpgrade());
  EXPECT_FALSE(request.UpgradeIfInsecure());
}

// Tests that requests are not autoupgraded if they are a priori known to be
// local network request because they are to a .local domain are not
// auto-upgraded.
TEST(MixedContentCheckerTest,
     LocalNetworkAccessNotAutoupgradeMixedContentIfLocalDomain) {
  base::test::ScopedFeatureList feature_list(
      network::features::kLocalNetworkAccessChecks);

  test::TaskEnvironment task_environment;
  ResourceRequest request;
  request.SetUrl(KURL("http://example.local/"));
  request.SetRequestContext(mojom::blink::RequestContextType::AUDIO);
  TestFetchClientSettingsObject* settings =
      MakeGarbageCollected<TestFetchClientSettingsObject>();
  settings->SetSecurityOrigin("https://example.test", "");

  // Used to get a non-null document.
  DummyPageHolder holder;
  holder.GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(settings->GetSecurityOrigin());

  MixedContentChecker::UpgradeInsecureRequest(
      request, settings, holder.GetDocument().GetExecutionContext(),
      mojom::RequestContextFrameType::kTopLevel, nullptr, &holder.GetFrame());

  EXPECT_FALSE(request.IsAutomaticUpgrade());
  EXPECT_FALSE(request.UpgradeIfInsecure());
}

// Tests that requests are not autoupgraded if they are a priori known to be
// local network request because the request's targetAddressSpace was set to
// kLocal.
TEST(MixedContentCheckerTest,
     LocalNetworkAccessNotAutoupgradeMixedContentIfTargetAddressSpacePrivate) {
  base::test::ScopedFeatureList feature_list(
      network::features::kLocalNetworkAccessChecks);

  test::TaskEnvironment task_environment;
  ResourceRequest request;
  request.SetUrl(KURL("http://example2.test/"));
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  request.SetTargetAddressSpace(network::mojom::blink::IPAddressSpace::kLocal);
  TestFetchClientSettingsObject* settings =
      MakeGarbageCollected<TestFetchClientSettingsObject>();
  settings->SetSecurityOrigin("https://example.test", "");

  // Used to get a non-null document.
  DummyPageHolder holder;
  holder.GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(settings->GetSecurityOrigin());

  MixedContentChecker::UpgradeInsecureRequest(
      request, settings, holder.GetDocument().GetExecutionContext(),
      mojom::RequestContextFrameType::kTopLevel, nullptr, &holder.GetFrame());

  EXPECT_FALSE(request.IsAutomaticUpgrade());
  EXPECT_FALSE(request.UpgradeIfInsecure());
}

// Tests that requests are not autoupgraded if they are a priori known to be
// local network request because the request's targetAddressSpace was set to
// kLoopback.
TEST(MixedContentCheckerTest,
     LocalNetworkAccessNotAutoupgradeMixedContentIfTargetAddressSpaceLocal) {
  base::test::ScopedFeatureList feature_list(
      network::features::kLocalNetworkAccessChecks);

  test::TaskEnvironment task_environment;
  ResourceRequest request;
  request.SetUrl(KURL("http://example2.test/"));
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  request.SetTargetAddressSpace(
      network::mojom::blink::IPAddressSpace::kLoopback);
  TestFetchClientSettingsObject* settings =
      MakeGarbageCollected<TestFetchClientSettingsObject>();
  settings->SetSecurityOrigin("https://example.test", "");

  // Used to get a non-null document.
  DummyPageHolder holder;
  holder.GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(settings->GetSecurityOrigin());

  MixedContentChecker::UpgradeInsecureRequest(
      request, settings, holder.GetDocument().GetExecutionContext(),
      mojom::RequestContextFrameType::kTopLevel, nullptr, &holder.GetFrame());

  EXPECT_FALSE(request.IsAutomaticUpgrade());
  EXPECT_FALSE(request.UpgradeIfInsecure());
}

TEST(MixedContentCheckerTest,
     NotAutoupgradeMixedContentWithLiteralNonLocalIpAddress) {
  test::TaskEnvironment task_environment;
  ResourceRequest request;
  request.SetUrl(KURL("http://8.8.8.8/"));
  request.SetRequestContext(mojom::blink::RequestContextType::AUDIO);
  TestFetchClientSettingsObject* settings =
      MakeGarbageCollected<TestFetchClientSettingsObject>();
  settings->SetSecurityOrigin("https://example.test", "");

  // Used to get a non-null document.
  DummyPageHolder holder;
  holder.GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(settings->GetSecurityOrigin());

  MixedContentChecker::UpgradeInsecureRequest(
      request, settings, holder.GetDocument().GetExecutionContext(),
      mojom::RequestContextFrameType::kTopLevel, nullptr, &holder.GetFrame());

  EXPECT_FALSE(request.IsAutomaticUpgrade());
  EXPECT_FALSE(request.UpgradeIfInsecure());
}

TEST(MixedContentCheckerTest,
     AutoupgradeMixedContentInOpaqueOriginIfPrecursorIsSecure) {
  test::TaskEnvironment task_environment;
  ResourceRequest request;
  request.SetUrl(KURL("http://example.test"));
  request.SetRequestContext(mojom::blink::RequestContextType::IMAGE);
  TestFetchClientSettingsObject* settings =
      MakeGarbageCollected<TestFetchClientSettingsObject>();
  // Set the security origin to an opaque one, with a secure precursor.
  settings->SetSecurityOrigin(
      "data:text/html,<img src=http://example.test/insecureimage.jpg>",
      "https://example.test");

  // Used to get a non-null document.
  DummyPageHolder holder;
  holder.GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(settings->GetSecurityOrigin());

  MixedContentChecker::UpgradeInsecureRequest(
      request, settings, holder.GetDocument().GetExecutionContext(),
      mojom::RequestContextFrameType::kTopLevel, nullptr, &holder.GetFrame());

  EXPECT_TRUE(request.IsAutomaticUpgrade());
  EXPECT_TRUE(request.UpgradeIfInsecure());
}

TEST(MixedContentCheckerTest,
     DontAutoupgradeMixedContentInOpaqueOriginIfPrecursorIsNotSecure) {
  test::TaskEnvironment task_environment;
  ResourceRequest request;
  request.SetUrl(KURL("http://example.test"));
  request.SetRequestContext(mojom::blink::RequestContextType::IMAGE);
  TestFetchClientSettingsObject* settings =
      MakeGarbageCollected<TestFetchClientSettingsObject>();
  // Set the security origin to an opaque one, with a not secure precursor.
  settings->SetSecurityOrigin(
      "data:text/html,<img src=http://example.test/insecureimage.jpg>",
      "http://example.test");

  // Used to get a non-null document.
  DummyPageHolder holder;
  holder.GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetSecurityOriginForTesting(settings->GetSecurityOrigin());

  MixedContentChecker::UpgradeInsecureRequest(
      request, settings, holder.GetDocument().GetExecutionContext(),
      mojom::RequestContextFrameType::kTopLevel, nullptr, &holder.GetFrame());

  EXPECT_FALSE(request.IsAutomaticUpgrade());
}

namespace {

std::unique_ptr<DummyPageHolder> CreateDummyPageWithOrigin(
    const KURL& url,
    scoped_refptr<SecurityOrigin> origin) {
  auto holder = std::make_unique<DummyPageHolder>(
      gfx::Size(1, 1), nullptr, MakeGarbageCollected<EmptyLocalFrameClient>());
  auto params = WebNavigationParams::CreateWithEmptyHTMLForTesting(url);
  params->origin_to_commit = std::move(origin);
  holder->GetFrame().Loader().CommitNavigation(std::move(params), nullptr);
  blink::test::RunPendingTasks();
  return holder;
}

}  // namespace

TEST(MixedContentCheckerTest, IsMixedContentForOpaqueHttpsPrecursorSettings) {
  test::TaskEnvironment task_environment;

  scoped_refptr<const SecurityOrigin> https_origin =
      SecurityOrigin::Create(KURL("https://example.test/"));
  scoped_refptr<SecurityOrigin> opaque_https_origin =
      https_origin->DeriveNewOpaqueOrigin();
  opaque_https_origin->SetOpaqueOriginIsPotentiallyTrustworthy(true);

  auto https_holder = CreateDummyPageWithOrigin(KURL("https://example.test/"),
                                                opaque_https_origin);
  LocalDOMWindow* window = https_holder->GetFrame().DomWindow();
  ASSERT_TRUE(window);
  ASSERT_TRUE(window->GetSecurityOrigin()->IsOpaque());
  EXPECT_EQ(HttpsState::kModern, window->GetHttpsState());

  auto* snapshot = MakeGarbageCollected<FetchClientSettingsObjectSnapshot>(
      window->Fetcher()->GetProperties().GetFetchClientSettingsObject());
  EXPECT_EQ(HttpsState::kModern, snapshot->GetHttpsState());

  EXPECT_TRUE(MixedContentChecker::IsMixedContent(
      *snapshot, KURL("http://example.test/worklet.js")));
  EXPECT_TRUE(MixedContentChecker::IsMixedContent(
      *snapshot, KURL("ws://example.test/socket")));
  EXPECT_TRUE(MixedContentChecker::IsMixedContent(
      *snapshot,
      KURL("blob:http://example.test/550e8400-e29b-41d4-a716-446655440000")));
  EXPECT_TRUE(MixedContentChecker::IsMixedContent(
      *snapshot, KURL("blob:null/550e8400-e29b-41d4-a716-446655440000")));

  EXPECT_FALSE(MixedContentChecker::IsMixedContent(
      *snapshot, KURL("https://example.test/worklet.js")));
  EXPECT_FALSE(MixedContentChecker::IsMixedContent(
      *snapshot, KURL("http://127.0.0.1/worklet.js")));
  EXPECT_FALSE(MixedContentChecker::IsMixedContent(
      *snapshot, KURL("data:text/javascript,export const x = 1;")));

  // Conversely, a sandboxed HTTP frame retains HttpsState::kNone.
  scoped_refptr<SecurityOrigin> opaque_http_origin =
      SecurityOrigin::Create(KURL("http://example.test/"))
          ->DeriveNewOpaqueOrigin();
  window->GetSecurityContext().SetSecurityOriginForTesting(opaque_http_origin);
  EXPECT_EQ(HttpsState::kNone, window->GetHttpsState());
  auto* http_snapshot = MakeGarbageCollected<FetchClientSettingsObjectSnapshot>(
      window->Fetcher()->GetProperties().GetFetchClientSettingsObject());
  EXPECT_FALSE(MixedContentChecker::IsMixedContent(
      *http_snapshot, KURL("http://example.test/worklet.js")));
}

TEST(MixedContentCheckerTest, UpgradeInsecureRequestInOpaqueHttpsSettings) {
  test::TaskEnvironment task_environment;

  scoped_refptr<SecurityOrigin> opaque_https_origin =
      SecurityOrigin::Create(KURL("https://example.test/"))
          ->DeriveNewOpaqueOrigin();
  opaque_https_origin->SetOpaqueOriginIsPotentiallyTrustworthy(true);

  auto https_holder = CreateDummyPageWithOrigin(KURL("https://example.test/"),
                                                opaque_https_origin);
  LocalDOMWindow* window = https_holder->GetFrame().DomWindow();
  ASSERT_TRUE(window);
  auto* snapshot = MakeGarbageCollected<FetchClientSettingsObjectSnapshot>(
      window->Fetcher()->GetProperties().GetFetchClientSettingsObject());

  // Frameless worker autoupgrade path (frame == nullptr) should also treat the
  // sandboxed HTTPS settings snapshot as restricting mixed content.
  ResourceRequest worker_image_request(KURL("http://example.test/image.png"));
  worker_image_request.SetRequestContext(
      mojom::blink::RequestContextType::IMAGE);
  MixedContentChecker::UpgradeInsecureRequest(
      worker_image_request, snapshot, window,
      mojom::RequestContextFrameType::kNone, nullptr, nullptr);
  EXPECT_TRUE(worker_image_request.IsAutomaticUpgrade());
  EXPECT_TRUE(worker_image_request.UpgradeIfInsecure());
}

TEST(MixedContentCheckerTest, IsMixedContentForBlobUrlsInOpaqueHttpsSettings) {
  test::TaskEnvironment task_environment;

  scoped_refptr<const SecurityOrigin> https_origin =
      SecurityOrigin::Create(KURL("https://example.test/"));
  scoped_refptr<SecurityOrigin> opaque_https_origin =
      https_origin->DeriveNewOpaqueOrigin();
  opaque_https_origin->SetOpaqueOriginIsPotentiallyTrustworthy(true);

  auto https_holder = CreateDummyPageWithOrigin(KURL("https://example.test/"),
                                                opaque_https_origin);
  LocalDOMWindow* window = https_holder->GetFrame().DomWindow();
  ASSERT_TRUE(window);
  auto* snapshot = MakeGarbageCollected<FetchClientSettingsObjectSnapshot>(
      window->Fetcher()->GetProperties().GetFetchClientSettingsObject());

  const KURL own_blob_url =
      BlobURL::CreatePublicURL(window->GetSecurityOrigin());
  BlobURLNullOriginMap::GetInstance()->Add(own_blob_url,
                                           window->GetMutableSecurityOrigin());

  scoped_refptr<SecurityOrigin> other_opaque_https_origin =
      https_origin->DeriveNewOpaqueOrigin();
  const KURL other_blob_url =
      BlobURL::CreatePublicURL(other_opaque_https_origin.get());
  BlobURLNullOriginMap::GetInstance()->Add(other_blob_url,
                                           other_opaque_https_origin.get());
  base::ScopedClosureRunner cleanup_blobs(base::BindOnce(
      [](const KURL& url1, const KURL& url2) {
        BlobURLNullOriginMap::GetInstance()->Remove(url1);
        BlobURLNullOriginMap::GetInstance()->Remove(url2);
      },
      own_blob_url, other_blob_url));

  EXPECT_FALSE(MixedContentChecker::IsMixedContent(*snapshot, own_blob_url));
  EXPECT_TRUE(MixedContentChecker::IsMixedContent(*snapshot, other_blob_url));

  auto* cross_thread_snapshot =
      MakeGarbageCollected<FetchClientSettingsObjectSnapshot>(
          snapshot->CopyData());
  EXPECT_FALSE(MixedContentChecker::IsMixedContent(*cross_thread_snapshot,
                                                   own_blob_url));
  EXPECT_TRUE(MixedContentChecker::IsMixedContent(*cross_thread_snapshot,
                                                  other_blob_url));

  // Universal access must not cause insecure blob:http:// or foreign blob:null
  // URLs to bypass mixed-content classification.
  scoped_refptr<SecurityOrigin> universal_opaque_https_origin =
      https_origin->DeriveNewOpaqueOrigin();
  universal_opaque_https_origin->GrantUniversalAccess();
  window->GetSecurityContext().SetSecurityOriginForTesting(
      universal_opaque_https_origin);
  auto* universal_snapshot =
      MakeGarbageCollected<FetchClientSettingsObjectSnapshot>(
          window->Fetcher()->GetProperties().GetFetchClientSettingsObject());
  EXPECT_TRUE(MixedContentChecker::IsMixedContent(
      *universal_snapshot,
      KURL("blob:http://example.test/550e8400-e29b-41d4-a716-446655440000")));
  EXPECT_TRUE(
      MixedContentChecker::IsMixedContent(*universal_snapshot, other_blob_url));
}

TEST(MixedContentCheckerTest,
     IsMixedContentForOpaqueHttpsPrecursorFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(kHttpsStateFromPrecursorOrigin);
  test::TaskEnvironment task_environment;

  scoped_refptr<SecurityOrigin> opaque_https_origin =
      SecurityOrigin::Create(KURL("https://example.test/"))
          ->DeriveNewOpaqueOrigin();
  opaque_https_origin->SetOpaqueOriginIsPotentiallyTrustworthy(true);

  auto https_holder = CreateDummyPageWithOrigin(KURL("https://example.test/"),
                                                opaque_https_origin);
  LocalDOMWindow* window = https_holder->GetFrame().DomWindow();
  ASSERT_TRUE(window);
  EXPECT_EQ(HttpsState::kNone, window->GetHttpsState());

  const KURL own_blob_url =
      BlobURL::CreatePublicURL(window->GetSecurityOrigin());
  BlobURLNullOriginMap::GetInstance()->Add(own_blob_url,
                                           window->GetMutableSecurityOrigin());
  base::ScopedClosureRunner cleanup_blob(base::BindOnce(
      [](const KURL& url) { BlobURLNullOriginMap::GetInstance()->Remove(url); },
      own_blob_url));

  auto* modern_snapshot =
      MakeGarbageCollected<FetchClientSettingsObjectSnapshot>(
          KURL("https://example.test/"), KURL("https://example.test/"),
          window->GetSecurityOrigin(),
          window->GetPolicyContainer()->GetPolicies().Clone(),
          /*outgoing_referrer=*/String(), HttpsState::kModern,
          AllowedByNosniff::MimeTypeCheck::kStrict,
          mojom::blink::InsecureRequestPolicy::kLeaveInsecureRequestsAlone,
          FetchClientSettingsObject::InsecureNavigationsSet());
  EXPECT_TRUE(
      MixedContentChecker::IsMixedContent(*modern_snapshot, own_blob_url));
}

}  // namespace blink
