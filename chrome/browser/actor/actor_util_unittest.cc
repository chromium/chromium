// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_util.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"

namespace actor {
namespace {

using ActorUtilTest = ChromeRenderViewHostTestHarness;

void SetEnterpriseUrlPolicyLists(TestingProfile& profile,
                                 ActorEnterprisePolicyChecker& policy_checker,
                                 std::vector<const char*> block_patterns,
                                 std::vector<const char*> allow_patterns) {
  base::test::TestFuture<void> on_url_lists_updated;
  base::CallbackListSubscription subscription =
      policy_checker.AddUrlListsUpdateObserver(
          on_url_lists_updated.GetRepeatingCallback());

  base::ListValue blocklist;
  for (const char* p : block_patterns) {
    blocklist.Append(p);
  }
  profile.GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebBlockedForURLs,
                              std::move(blocklist));

  base::ListValue allowlist;
  for (const char* p : allow_patterns) {
    allowlist.Append(p);
  }
  profile.GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebAllowedForURLs,
                              std::move(allowlist));
  ASSERT_TRUE(on_url_lists_updated.Wait());
}

TEST_F(ActorUtilTest, GetEffectiveUrlForGating_PreservesHttpPathAndQuery) {
  const GURL url("https://bar.com/path/to/page?foo=1");
  const url::Origin origin = url::Origin::Create(url);
  EXPECT_EQ(GetEffectiveUrlForGating(url, origin), url);
}

TEST_F(ActorUtilTest, GetEffectiveUrlForGating_PreservesBlobAndFilesystemUrls) {
  const url::Origin origin = url::Origin::Create(GURL("https://bar.com"));

  const GURL blob_url("blob:https://bar.com/1234-5678-abcd");
  EXPECT_EQ(GetEffectiveUrlForGating(blob_url, origin), blob_url);

  const url::Origin opaque_with_precursor = origin.DeriveNewOpaqueOrigin();
  EXPECT_EQ(GetEffectiveUrlForGating(blob_url, opaque_with_precursor),
            blob_url);

  const GURL filesystem_url("filesystem:https://bar.com/temporary/file.html");
  EXPECT_EQ(GetEffectiveUrlForGating(filesystem_url, origin), filesystem_url);
}

TEST_F(ActorUtilTest,
       GetEffectiveUrlForGating_ResolvesOpaqueAboutBlankWithPrecursor) {
  const GURL about_blank("about:blank");
  const url::Origin precursor_origin =
      url::Origin::Create(GURL("https://bar.com")).DeriveNewOpaqueOrigin();
  EXPECT_EQ(GetEffectiveUrlForGating(about_blank, precursor_origin),
            GURL("https://bar.com/"));

  const url::Origin fresh_opaque;
  EXPECT_EQ(GetEffectiveUrlForGating(about_blank, fresh_opaque), about_blank);
}

TEST_F(ActorUtilTest,
       IsWebContentsBlockedByEnterprisePolicy_CoversBlobAndPrecursorUrls) {
  ActorEnterprisePolicyChecker policy_checker(profile());
  base::test::TestFuture<void> on_url_lists_updated;
  base::CallbackListSubscription subscription =
      policy_checker.AddUrlListsUpdateObserver(
          on_url_lists_updated.GetRepeatingCallback());

  base::ListValue blocklist;
  blocklist.Append("bar.com");
  profile()->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebBlockedForURLs,
                                 std::move(blocklist));
  ASSERT_TRUE(on_url_lists_updated.Wait());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/allowed"));
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://bar.com/blocked"));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("blob:https://bar.com/1234-5678-abcd"), main_rfh());
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("filesystem:https://bar.com/temporary/page.html"), main_rfh());
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  // Sandboxed `bar.com` document navigating to `about:blank` gets an opaque
  // origin whose precursor is `bar.com`, so it must still be blocked.
  auto sandboxed_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://bar.com/blocked"), web_contents());
  sandboxed_nav->SetResponseHeaders(net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 200 OK\nContent-Security-Policy: sandbox\n\n"));
  sandboxed_nav->Commit();
  ASSERT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());

  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("about:blank"), main_rfh());
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(), GURL("about:blank"));
  ASSERT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  ASSERT_EQ(
      main_rfh()->GetLastCommittedOrigin().GetTupleOrPrecursorTupleIfOpaque(),
      url::SchemeHostPort(GURL("https://bar.com/")));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  // Fresh browser-initiated `data:` navigation commits with an opaque origin
  // and no precursor, so it is not blocked.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("data:text/html,secret"));
  ASSERT_TRUE(main_rfh()->GetLastCommittedURL().SchemeIs("data"));
  ASSERT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));
}

TEST_F(ActorUtilTest,
       IsWebContentsBlockedByEnterprisePolicy_CoversHostlessSchemeFilters) {
  ActorEnterprisePolicyChecker policy_checker(profile());

  // Hostless scheme wildcards (`blob:*`, `filesystem:*`, `about:*`, `data:*`)
  // and `data:` prefix filters still block documents inheriting an allowed
  // origin.
  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker,
      {"blob:*", "filesystem:*", "about:*", "data:text/html,secret"}, {}));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/allowed"));
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("blob:https://example.com/1234-5678-abcd"), main_rfh());
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(),
            GURL("blob:https://example.com/1234-5678-abcd"));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("filesystem:https://example.com/temporary/page.html"));
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(),
            GURL("filesystem:https://example.com/temporary/page.html"));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/allowed"));
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("about:blank"), main_rfh());
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(), GURL("about:blank"));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("data:text/html,secret"));
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(), GURL("data:text/html,secret"));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("data:text/html,public"));
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(), GURL("data:text/html,public"));
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  // A `*` blocklist paired with an `example.com` allowlist keeps inherited
  // `about:blank`, `blob:`, and `filesystem:` from `example.com` allowed, while
  // an explicit `about:*` rule still blocks `about:blank` unless `about:*` is
  // allowlisted.
  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"*"}, {"example.com"}));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/allowed"));
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("about:blank"), main_rfh());
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(), GURL("about:blank"));
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/allowed"));
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("blob:https://example.com/1234-5678-abcd"), main_rfh());
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(),
            GURL("blob:https://example.com/1234-5678-abcd"));
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("filesystem:https://example.com/temporary/page.html"));
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(),
            GURL("filesystem:https://example.com/temporary/page.html"));
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"*", "about:*"}, {"example.com"}));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/allowed"));
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("about:blank"), main_rfh());
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  ASSERT_NO_FATAL_FAILURE(
      SetEnterpriseUrlPolicyLists(*profile(), policy_checker, {"*", "about:*"},
                                  {"example.com", "about:*"}));
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));
}

TEST_F(ActorUtilTest,
       IsWebContentsBlockedByEnterprisePolicy_InheritsFileOrigin) {
  ActorEnterprisePolicyChecker policy_checker(profile());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("file:///tmp/page.html"));
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("about:blank"), main_rfh());
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(), GURL("about:blank"));
  ASSERT_EQ(OriginOrPrecursorIfOpaque(main_rfh()->GetLastCommittedOrigin()),
            url::Origin::Create(GURL("file:///tmp/page.html")));

  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"file://*"}, {}));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"*"}, {"file://*"}));
  EXPECT_FALSE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"*", "about:*"}, {"file://*"}));
  EXPECT_TRUE(
      IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents()));

  // `data:` inheriting a `file://` origin also evaluates against `file://`
  // policies without breaking `file:///path/to/doc.pdf` path filters.
  const url::Origin opaque_file_origin =
      url::Origin::Create(GURL("file:///tmp/page.html"))
          .DeriveNewOpaqueOrigin();
  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"file://*"}, {}));
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("data:text/html,secret"), opaque_file_origin, ""));

  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"*"}, {"file://*"}));
  EXPECT_FALSE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("data:text/html,secret"), opaque_file_origin, ""));

  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"file:///blocked/doc.pdf"}, {}));
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("file:///blocked/doc.pdf"), opaque_file_origin, ""));
  EXPECT_FALSE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("file:///allowed/doc.pdf"), opaque_file_origin, ""));
}

TEST_F(ActorUtilTest,
       IsAndroidPdfBlockedByEnterprisePolicy_ResolvesVirtualAndNativeUrls) {
  ActorEnterprisePolicyChecker policy_checker(profile());

  const url::Origin opaque_origin;

  // Without URL policy, unresolved `chrome-native://pdf/...` is not blocked.
  EXPECT_FALSE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("chrome-native://pdf/link"), opaque_origin, ""));

  // `blob:` / `filesystem:` virtual PDF URLs unwrap to their inner origin
  // instead of being overwritten by the backing cache file path.
  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"blocked.example.com"}, {}));
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("blob:https://blocked.example.com/1234-5678"),
      opaque_origin, "/data/user/0/cache/download.pdf"));
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("filesystem:https://blocked.example.com/temp/a.pdf"),
      opaque_origin, "/data/user/0/cache/download.pdf"));
  EXPECT_FALSE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("blob:https://allowed.example.com/1234-5678"),
      opaque_origin, "/data/user/0/cache/download.pdf"));

  // `chrome-native://pdf/link?url=...` decodes the embedded URL even when
  // `canonical_filepath` is empty.
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker,
      GURL("chrome-native://pdf/"
           "link?url=https%3A%2F%2Fblocked.example.com%2Fdoc.pdf"),
      opaque_origin, ""));
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker,
      GURL("chrome-native://pdf/"
           "link?url=blob%3Ahttps%3A%2F%2Fblocked.example.com%2F1234"),
      opaque_origin, ""));
  EXPECT_FALSE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker,
      GURL("chrome-native://pdf/"
           "link?url=https%3A%2F%2Fallowed.example.com%2Fdoc.pdf"),
      opaque_origin, ""));

  // Unresolved `chrome-native://pdf/link` with empty `canonical_filepath` fails
  // closed when any URL policy is configured (including bare `*`, where
  // `chrome-native` is on `kBypassBlocklistWildcardForSchemes`).
  ASSERT_NO_FATAL_FAILURE(
      SetEnterpriseUrlPolicyLists(*profile(), policy_checker, {"*"}, {}));
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("chrome-native://pdf/link"), opaque_origin, ""));
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker,
      GURL("chrome-native://pdf/link?url=chrome-native%3A%2F%2Fpdf%2Flink"),
      opaque_origin, ""));

  // Local PDFs without an embedded `url` param resolve `canonical_filepath`.
  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"file://*"}, {}));
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("chrome-native://pdf/link"), opaque_origin,
      "/sdcard/Download/local.pdf"));
  EXPECT_FALSE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("chrome-native://pdf/link"), opaque_origin,
      "content://org.chromium.chrome.FileProvider/pdfs/local.pdf"));

  // `data:` inline PDFs preserve `data:` rather than losing it to the local
  // cache path, and `blob:*` blocks `blob:` virtual PDFs.
  ASSERT_NO_FATAL_FAILURE(SetEnterpriseUrlPolicyLists(
      *profile(), policy_checker, {"data:*", "blob:*"}, {}));
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("data:application/pdf;base64,JVBERi0="),
      opaque_origin, "/data/user/0/cache/download.pdf"));
  EXPECT_TRUE(IsAndroidPdfBlockedByEnterprisePolicyForTesting(
      policy_checker, GURL("blob:https://allowed.example.com/1234-5678"),
      opaque_origin, "/data/user/0/cache/download.pdf"));
}

TEST_F(ActorUtilTest, PrimaryMainFrameUrlChangeObserver_LatchesABARoundTrip) {
  const GURL allowed_url("https://example.com/allowed");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             allowed_url);

  PrimaryMainFrameUrlChangeObserver observer(*web_contents());
  EXPECT_FALSE(observer.HasUrlChanged());

  auto commit_same_document = [&](const GURL& url) {
    auto simulator =
        content::NavigationSimulator::CreateRendererInitiated(url, main_rfh());
    simulator->CommitSameDocument();
  };

  // Fragment-only navigation leaves the URL without ref unchanged.
  commit_same_document(GURL("https://example.com/allowed#section"));
  EXPECT_FALSE(observer.HasUrlChanged());

  // Same-document transition to another path latches even after returning to
  // the original URL (A -> B -> A).
  commit_same_document(GURL("https://example.com/blocked"));
  EXPECT_TRUE(observer.HasUrlChanged());

  commit_same_document(allowed_url);
  EXPECT_TRUE(observer.HasUrlChanged());
}

TEST_F(ActorUtilTest,
       PrimaryMainFrameUrlChangeObserver_LatchesCrossDocumentSameUrl) {
  const GURL allowed_url("https://example.com/allowed");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             allowed_url);

  PrimaryMainFrameUrlChangeObserver observer(*web_contents());
  EXPECT_FALSE(observer.HasUrlChanged());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             allowed_url);
  EXPECT_TRUE(observer.HasUrlChanged());
}

class ActorUtilHeadlessTest : public ActorUtilTest {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{features::kGlicActor};
};

TEST_F(ActorUtilHeadlessTest, IsRunningBackgroundActorTask_HeadlessSurface) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  content::WebContents* contents =
      headless.actor_surface_handle().Get()->GetWebContents();
  ASSERT_TRUE(contents);

  EXPECT_FALSE(IsRunningBackgroundActorTask(*contents));

  TaskId task_id = actor_service->CreateTask(TestTaskSourceInfo(),
                                             NoEnterprisePolicyChecker());
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);
  task->AddActorSurface(headless.actor_surface_handle(),
                        /*stop_task_on_detach=*/true, base::DoNothing());
  EXPECT_TRUE(IsRunningBackgroundActorTask(*contents));

  actor_service->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
  EXPECT_FALSE(IsRunningBackgroundActorTask(*contents));
}

TEST_F(ActorUtilHeadlessTest,
       NewWebContentsActions_DispositionsAndRendererInitiated) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  content::WebContents* contents =
      headless.actor_surface_handle().Get()->GetWebContents();
  ASSERT_TRUE(contents);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      contents, GURL("https://example.com"));
  content::RenderFrameHost* rfh = contents->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  auto make_params = [](content::RenderFrameHost* initiator,
                        ::ui::mojom::WindowOpenDisposition disposition,
                        bool is_renderer_initiated, bool use_frame_token) {
    content::OpenURLParams params(
        GURL("https://target.example.com"), content::Referrer(), disposition,
        ::ui::PAGE_TRANSITION_LINK, is_renderer_initiated);
    if (initiator) {
      if (use_frame_token) {
        params.initiator_frame_token = initiator->GetFrameToken();
        params.initiator_process_id =
            initiator->GetProcess()->GetID().GetUnsafeValue();
      } else {
        params.source_render_process_id =
            initiator->GetProcess()->GetID().GetUnsafeValue();
        params.source_render_frame_id = initiator->GetRoutingID();
      }
    }
    return params;
  };

  // Without an active actor task, all dispositions are allowed.
  EXPECT_FALSE(ShouldForceSameTabForActor(nullptr));
  EXPECT_FALSE(ShouldForceSameTabForActor(rfh));
  EXPECT_EQ(GetActorNewWebContentsAction(
                rfh, ::ui::mojom::WindowOpenDisposition::kNewForegroundTab),
            ActorNewWebContentsAction::kAllow);
  EXPECT_EQ(GetActorOpenURLAction(
                contents,
                make_params(
                    rfh, ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                    /*is_renderer_initiated=*/true,
                    /*use_frame_token=*/true)),
            ActorNewWebContentsAction::kAllow);

  TaskId task_id = actor_service->CreateTask(TestTaskSourceInfo(),
                                             NoEnterprisePolicyChecker());
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);
  task->AddActorSurface(headless.actor_surface_handle(),
                        /*stop_task_on_detach=*/true, base::DoNothing());
  ASSERT_TRUE(HasActorTaskPreventingNewWebContents(rfh));
  EXPECT_TRUE(ShouldForceSameTabForActor(rfh));

  struct DispositionExpectation {
    ::ui::mojom::WindowOpenDisposition disposition;
    ActorNewWebContentsAction expected;
  };
  const DispositionExpectation kCases[] = {
      {::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
       ActorNewWebContentsAction::kForceCurrentTab},
      {::ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
       ActorNewWebContentsAction::kForceCurrentTab},
      {::ui::mojom::WindowOpenDisposition::kNewPopup,
       ActorNewWebContentsAction::kForceCurrentTab},
      {::ui::mojom::WindowOpenDisposition::kNewWindow,
       ActorNewWebContentsAction::kForceCurrentTab},
      {::ui::mojom::WindowOpenDisposition::kOffTheRecord,
       ActorNewWebContentsAction::kSuppress},
      {::ui::mojom::WindowOpenDisposition::kNewPictureInPicture,
       ActorNewWebContentsAction::kSuppress},
      {::ui::mojom::WindowOpenDisposition::kNewSplitView,
       ActorNewWebContentsAction::kSuppress},
      {::ui::mojom::WindowOpenDisposition::kUnknown,
       ActorNewWebContentsAction::kAllow},
      {::ui::mojom::WindowOpenDisposition::kCurrentTab,
       ActorNewWebContentsAction::kAllow},
      {::ui::mojom::WindowOpenDisposition::kSingletonTab,
       ActorNewWebContentsAction::kAllow},
      {::ui::mojom::WindowOpenDisposition::kSaveToDisk,
       ActorNewWebContentsAction::kAllow},
      {::ui::mojom::WindowOpenDisposition::kIgnoreAction,
       ActorNewWebContentsAction::kAllow},
      {::ui::mojom::WindowOpenDisposition::kSwitchToTab,
       ActorNewWebContentsAction::kAllow},
  };

  for (const auto& test_case : kCases) {
    EXPECT_EQ(GetActorNewWebContentsAction(rfh, test_case.disposition),
              test_case.expected);
    EXPECT_EQ(GetActorOpenURLAction(contents,
                                    make_params(rfh, test_case.disposition,
                                                /*is_renderer_initiated=*/true,
                                                /*use_frame_token=*/true)),
              test_case.expected);
    EXPECT_EQ(GetActorOpenURLAction(contents,
                                    make_params(rfh, test_case.disposition,
                                                /*is_renderer_initiated=*/true,
                                                /*use_frame_token=*/false)),
              test_case.expected);
    // Browser-initiated OpenURLFromTab requests are never overridden.
    EXPECT_EQ(GetActorOpenURLAction(contents,
                                    make_params(rfh, test_case.disposition,
                                                /*is_renderer_initiated=*/false,
                                                /*use_frame_token=*/true)),
              ActorNewWebContentsAction::kAllow);
  }

  actor_service->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
}

TEST_F(ActorUtilHeadlessTest,
       NewWebContentsActions_TopNavigationSandboxAndMissingInitiator) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  content::WebContents* contents =
      headless.actor_surface_handle().Get()->GetWebContents();
  ASSERT_TRUE(contents);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      contents, GURL("https://example.com"));
  content::RenderFrameHost* main_frame = contents->GetPrimaryMainFrame();
  ASSERT_FALSE(
      main_frame->IsSandboxed(network::mojom::WebSandboxFlags::kTopNavigation));

  content::RenderFrameHost* sandboxed_child =
      content::RenderFrameHostTester::For(main_frame)->AppendChild("child");
  auto child_simulator = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://sandboxed.example.com"), sandboxed_child);
  auto headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  headers->AddHeader("Content-Security-Policy", "sandbox allow-popups");
  child_simulator->SetResponseHeaders(headers);
  child_simulator->Commit();
  sandboxed_child = child_simulator->GetFinalRenderFrameHost();
  ASSERT_TRUE(sandboxed_child->IsSandboxed(
      network::mojom::WebSandboxFlags::kTopNavigation));

  TaskId task_id = actor_service->CreateTask(TestTaskSourceInfo(),
                                             NoEnterprisePolicyChecker());
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);
  task->AddActorSurface(headless.actor_surface_handle(),
                        /*stop_task_on_detach=*/true, base::DoNothing());
  ASSERT_TRUE(HasActorTaskPreventingNewWebContents(sandboxed_child));

  // Sandboxed frames restricted from top-level navigation must not be forced
  // into the current tab, while suppress-only dispositions stay suppressed.
  EXPECT_FALSE(ShouldForceSameTabForActor(sandboxed_child));
  EXPECT_EQ(GetActorNewWebContentsAction(
                sandboxed_child,
                ::ui::mojom::WindowOpenDisposition::kNewForegroundTab),
            ActorNewWebContentsAction::kAllow);
  EXPECT_EQ(GetActorNewWebContentsAction(
                sandboxed_child,
                ::ui::mojom::WindowOpenDisposition::kNewPictureInPicture),
            ActorNewWebContentsAction::kSuppress);

  content::OpenURLParams sandboxed_tab_params(
      GURL("https://target.example.com"), content::Referrer(),
      ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ::ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  sandboxed_tab_params.initiator_frame_token = sandboxed_child->GetFrameToken();
  sandboxed_tab_params.initiator_process_id =
      sandboxed_child->GetProcess()->GetID().GetUnsafeValue();
  EXPECT_EQ(GetActorOpenURLAction(contents, sandboxed_tab_params),
            ActorNewWebContentsAction::kAllow);

  content::OpenURLParams sandboxed_split_params = sandboxed_tab_params;
  sandboxed_split_params.disposition =
      ::ui::mojom::WindowOpenDisposition::kNewSplitView;
  EXPECT_EQ(GetActorOpenURLAction(contents, sandboxed_split_params),
            ActorNewWebContentsAction::kSuppress);

  // Detached or invalid initiators must not fall back to the primary main frame
  // for same-tab redirection (preserving sandbox guarantees), but suppress-only
  // dispositions are still safely suppressed.
  content::OpenURLParams invalid_id_params(
      GURL("https://target.example.com"), content::Referrer(),
      ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ::ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  invalid_id_params.source_render_process_id =
      main_frame->GetProcess()->GetID().GetUnsafeValue();
  invalid_id_params.source_render_frame_id = 0;
  EXPECT_EQ(GetActorOpenURLAction(contents, invalid_id_params),
            ActorNewWebContentsAction::kAllow);

  content::OpenURLParams invalid_id_split_params = invalid_id_params;
  invalid_id_split_params.disposition =
      ::ui::mojom::WindowOpenDisposition::kNewSplitView;
  EXPECT_EQ(GetActorOpenURLAction(contents, invalid_id_split_params),
            ActorNewWebContentsAction::kSuppress);

  content::OpenURLParams detached_token_params(
      GURL("https://target.example.com"), content::Referrer(),
      ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ::ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  detached_token_params.initiator_frame_token = blink::LocalFrameToken();
  detached_token_params.initiator_process_id =
      main_frame->GetProcess()->GetID().GetUnsafeValue();
  detached_token_params.source_render_process_id =
      main_frame->GetProcess()->GetID().GetUnsafeValue();
  detached_token_params.source_render_frame_id = main_frame->GetRoutingID();
  EXPECT_EQ(GetActorOpenURLAction(contents, detached_token_params),
            ActorNewWebContentsAction::kAllow);

  actor_service->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
}

}  // namespace
}  // namespace actor
