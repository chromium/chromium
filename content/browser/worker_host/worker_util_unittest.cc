// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/worker_host/worker_util.h"

#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "content/browser/agent_cluster_key.h"
#include "content/browser/embedder_isolation_info.h"
#include "content/browser/process_lock.h"
#include "content/browser/renderer_host/render_process_host_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/site_info.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/url_info.h"
#include "content/common/features.h"
#include "content/public/browser/cors_origin_pattern_setter.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_utils.h"
#include "net/base/schemeful_site.h"
#include "services/network/public/mojom/cors_origin_pattern.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/frame/agent_cluster_key.mojom.h"
#include "third_party/blink/public/mojom/storage_key/ancestor_chain_bit.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"

namespace content {

TEST(WorkerUtilTest, DeriveOpaqueStorageKey) {
  const url::Origin kOrigin =
      url::Origin::Create(GURL("https://example.com:8443"));
  const blink::StorageKey kFirstPartyKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  const blink::StorageKey opaque_key = DeriveOpaqueStorageKey(kFirstPartyKey);
  EXPECT_TRUE(opaque_key.origin().opaque());
  EXPECT_EQ(opaque_key.origin().GetTupleOrPrecursorTupleIfOpaque(),
            url::SchemeHostPort("https", "example.com", 8443));
  EXPECT_EQ(opaque_key.top_level_site(), net::SchemefulSite(kOrigin));
  EXPECT_EQ(opaque_key.ancestor_chain_bit(),
            blink::mojom::AncestorChainBit::kCrossSite);
  EXPECT_TRUE(opaque_key.IsThirdPartyContext());
  EXPECT_FALSE(opaque_key.nonce().has_value());

  const base::UnguessableToken nonce = base::UnguessableToken::Create();
  const blink::StorageKey kNoncedKey =
      blink::StorageKey::CreateWithNonce(kOrigin, nonce);
  const blink::StorageKey opaque_nonced_key =
      DeriveOpaqueStorageKey(kNoncedKey);
  EXPECT_TRUE(opaque_nonced_key.origin().opaque());
  EXPECT_EQ(opaque_nonced_key.origin().GetTupleOrPrecursorTupleIfOpaque(),
            url::SchemeHostPort("https", "example.com", 8443));
  EXPECT_EQ(opaque_nonced_key.nonce(), nonce);
}

TEST(WorkerUtilTest, DoesCreatorAllowFileUrlSupport) {
  const url::Origin kHttpOrigin =
      url::Origin::Create(GURL("http://example.com"));
  const url::Origin kFileOrigin =
      url::Origin::Create(GURL("file:///path/to/page.html"));

  blink::web_pref::WebPreferences default_prefs;
  blink::web_pref::WebPreferences allow_file_prefs;
  allow_file_prefs.allow_file_access_from_file_urls = true;
  blink::web_pref::WebPreferences allow_universal_prefs;
  allow_universal_prefs.allow_universal_access_from_file_urls = true;

  auto return_null = []() -> const blink::web_pref::WebPreferences* {
    return nullptr;
  };
  auto return_default = [&]() { return &default_prefs; };
  auto return_allow_file = [&]() { return &allow_file_prefs; };
  auto return_allow_universal = [&]() { return &allow_universal_prefs; };

  // 1. Non-file origin should never allow file URL support and should not
  //    invoke the WebPreferences callback.
  bool called = false;
  auto expect_not_called = [&]() -> const blink::web_pref::WebPreferences* {
    called = true;
    return &allow_file_prefs;
  };
  EXPECT_FALSE(DoesCreatorAllowFileUrlSupport(kHttpOrigin, expect_not_called));
  EXPECT_FALSE(called);
  EXPECT_FALSE(DoesCreatorAllowFileUrlSupport(kHttpOrigin, return_default));
  EXPECT_FALSE(DoesCreatorAllowFileUrlSupport(kHttpOrigin, return_allow_file));
  EXPECT_FALSE(DoesCreatorAllowFileUrlSupport(
      kHttpOrigin, return_null,
      /*creator_worker_has_file_url_support=*/true));

  // 2. File origin without flags/preferences or parent support should be false.
  EXPECT_FALSE(DoesCreatorAllowFileUrlSupport(kFileOrigin, return_default));
  EXPECT_FALSE(DoesCreatorAllowFileUrlSupport(
      kFileOrigin, return_null,
      /*creator_worker_has_file_url_support=*/false));

  // 3. File origin with WebPreferences::allow_file_access_from_file_urls.
  EXPECT_TRUE(DoesCreatorAllowFileUrlSupport(kFileOrigin, return_allow_file));

  // 4. File origin with WebPreferences::allow_universal_access_from_file_urls.
  EXPECT_TRUE(
      DoesCreatorAllowFileUrlSupport(kFileOrigin, return_allow_universal));

  // 5. File origin inheriting from creator worker with file URL support.
  EXPECT_TRUE(DoesCreatorAllowFileUrlSupport(
      kFileOrigin, return_null,
      /*creator_worker_has_file_url_support=*/true));

  // 6. File origin with switches::kAllowFileAccessFromFiles.
  {
    base::test::ScopedCommandLine scoped_command_line;
    scoped_command_line.GetProcessCommandLine()->AppendSwitch(
        switches::kAllowFileAccessFromFiles);
    EXPECT_TRUE(DoesCreatorAllowFileUrlSupport(kFileOrigin, expect_not_called));
    EXPECT_FALSE(called);
    EXPECT_TRUE(DoesCreatorAllowFileUrlSupport(kFileOrigin, return_default));
    EXPECT_TRUE(DoesCreatorAllowFileUrlSupport(
        kFileOrigin, return_null,
        /*creator_worker_has_file_url_support=*/false));
    // Even with the switch, non-file origins should still be rejected.
    EXPECT_FALSE(DoesCreatorAllowFileUrlSupport(kHttpOrigin, return_default));
  }
}

TEST(WorkerUtilTest, CalculateWorkerRendererOrigin) {
  const url::Origin kHttpsOrigin =
      url::Origin::Create(GURL("https://example.com"));
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kHttpsOrigin);
  const GURL kDataUrl("data:text/javascript,");
  const GURL kNullBlobUrl("blob:null/49146318-7a89-4041-9bcc-36e6b6eeef86");
  const GURL kSameOriginBlobUrl("blob:https://example.com/1234");

  EXPECT_EQ(kHttpsOrigin, CalculateWorkerRendererOrigin(
                              GURL("https://example.com/w.js"), kStorageKey,
                              /*is_opaque_origin_enabled=*/true));
  EXPECT_TRUE(CalculateWorkerRendererOrigin(kDataUrl, kStorageKey,
                                            /*is_opaque_origin_enabled=*/false)
                  .opaque());
  EXPECT_TRUE(
      CalculateWorkerRendererOrigin(kNullBlobUrl, kStorageKey,
                                    /*is_opaque_origin_enabled=*/false,
                                    /*creator_renderer_origin_is_opaque=*/true)
          .opaque());
  EXPECT_EQ(kHttpsOrigin,
            CalculateWorkerRendererOrigin(
                kNullBlobUrl, kStorageKey, /*is_opaque_origin_enabled=*/false,
                /*creator_renderer_origin_is_opaque=*/false));
  EXPECT_EQ(kHttpsOrigin, CalculateWorkerRendererOrigin(
                              kSameOriginBlobUrl, kStorageKey,
                              /*is_opaque_origin_enabled=*/false,
                              /*creator_renderer_origin_is_opaque=*/true));
}

TEST(WorkerUtilTest, DoesWebPreferencesAllowCrossOriginWorkerScript) {
  const url::Origin kHttpsOrigin =
      url::Origin::Create(GURL("https://example.com"));
  const url::Origin kFileOrigin =
      url::Origin::Create(GURL("file:///path/to/index.html"));

  blink::web_pref::WebPreferences default_prefs;
  EXPECT_FALSE(DoesWebPreferencesAllowCrossOriginWorkerScript(kHttpsOrigin,
                                                              default_prefs));
  EXPECT_FALSE(DoesWebPreferencesAllowCrossOriginWorkerScript(kFileOrigin,
                                                              default_prefs));

  blink::web_pref::WebPreferences universal_file_prefs;
  universal_file_prefs.allow_universal_access_from_file_urls = true;
  EXPECT_TRUE(DoesWebPreferencesAllowCrossOriginWorkerScript(
      kFileOrigin, universal_file_prefs));
  EXPECT_FALSE(DoesWebPreferencesAllowCrossOriginWorkerScript(
      kHttpsOrigin, universal_file_prefs));

  blink::web_pref::WebPreferences workers_disabled_universal_file_prefs;
  workers_disabled_universal_file_prefs.allow_file_access_from_workers = false;
  workers_disabled_universal_file_prefs.allow_universal_access_from_file_urls =
      true;
  EXPECT_FALSE(DoesWebPreferencesAllowCrossOriginWorkerScript(
      kFileOrigin, workers_disabled_universal_file_prefs));

  blink::web_pref::WebPreferences web_security_disabled_prefs;
  web_security_disabled_prefs.web_security_enabled = false;
  EXPECT_TRUE(DoesWebPreferencesAllowCrossOriginWorkerScript(
      kHttpsOrigin, web_security_disabled_prefs));
}

class CrossOriginWorkerUtilTest : public testing::Test {
 protected:
  CrossOriginWorkerUtilTest() {
    feature_list_.InitAndEnableFeature(
        features::kEnforceWorkerScriptSameOriginCheck);
  }

  base::test::ScopedFeatureList feature_list_;
  const url::Origin kOriginA =
      url::Origin::Create(GURL("https://a.example.com"));
  const url::Origin kOpaqueFromA = kOriginA.DeriveNewOpaqueOrigin();
  const url::Origin kFileOrigin =
      url::Origin::Create(GURL("file:///path/to/index.html"));
  const GURL kScriptA{"https://a.example.com/worker.js"};
  const GURL kScriptB{"https://b.example.com/worker.js"};
  const GURL kDataUrl{"data:text/javascript,"};
  const GURL kNullBlobUrl{"blob:null/49146318-7a89-4041-9bcc-36e6b6eeef86"};
  const GURL kBlobA{"blob:https://a.example.com/1234"};
  const GURL kBlobB{"blob:https://b.example.com/1234"};

  BrowserTaskEnvironment task_environment_;
  TestBrowserContext browser_context_;
};

TEST_F(CrossOriginWorkerUtilTest, CrossOriginWorkerScriptRejectedByDefault) {
  EXPECT_FALSE(IsDedicatedWorkerScriptRequestAllowed(
      kOriginA, /*creator_renderer_origin_is_opaque=*/false, kScriptB,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));
  EXPECT_FALSE(IsServiceWorkerScriptRedirectAllowed(
      kOriginA, kScriptB, /*is_shared_worker=*/false));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(kOriginA, kScriptA, kScriptB,
                                                  {}, &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest,
       PrecursorlessOpaqueOriginRejectsCrossOriginScript) {
  const url::Origin kPrecursorlessOpaque;
  EXPECT_FALSE(IsDedicatedWorkerScriptRequestAllowed(
      kPrecursorlessOpaque, /*creator_renderer_origin_is_opaque=*/false,
      kScriptA, /*file_url_support=*/false,
      /*allows_cross_origin_by_web_prefs=*/false, &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kPrecursorlessOpaque, kDataUrl, kScriptA, {}, &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest,
       OpaqueCreatorAllowsNullBlobAndRejectsNonOpaqueBlob) {
  EXPECT_FALSE(IsDedicatedWorkerScriptRequestAllowed(
      kOpaqueFromA, /*creator_renderer_origin_is_opaque=*/false, kBlobA,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));
  EXPECT_FALSE(IsDedicatedWorkerScriptRequestAllowed(
      kOpaqueFromA, /*creator_renderer_origin_is_opaque=*/false, kBlobB,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));
  EXPECT_TRUE(IsDedicatedWorkerScriptRequestAllowed(
      kOpaqueFromA, /*creator_renderer_origin_is_opaque=*/false, kNullBlobUrl,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));

  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(kOpaqueFromA, kBlobA, kBlobA,
                                                  {}, &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(kOpaqueFromA, kBlobB, kBlobB,
                                                  {}, &browser_context_));
  EXPECT_TRUE(IsCrossOriginWorkerResponseAllowed(
      kOpaqueFromA, kNullBlobUrl, kNullBlobUrl, {}, &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest,
       OpaqueOriginWithPrecursorAllowsMatchingPrecursorScript) {
  EXPECT_TRUE(IsDedicatedWorkerScriptRequestAllowed(
      kOpaqueFromA, /*creator_renderer_origin_is_opaque=*/false, kScriptA,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));
  EXPECT_FALSE(IsDedicatedWorkerScriptRequestAllowed(
      kOpaqueFromA, /*creator_renderer_origin_is_opaque=*/false, kScriptB,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));

  EXPECT_TRUE(IsCrossOriginWorkerResponseAllowed(
      kOpaqueFromA, kScriptA, kScriptA, {}, &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kOpaqueFromA, kScriptA, kScriptB, {}, &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest, LocalSchemeBlobWorkersAllowed) {
  const GURL kFileBlobUrl("blob:file:///1234");
  EXPECT_TRUE(IsDedicatedWorkerScriptRequestAllowed(
      kFileOrigin, /*creator_renderer_origin_is_opaque=*/false, kFileBlobUrl,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));
  EXPECT_TRUE(IsDedicatedWorkerScriptRequestAllowed(
      kFileOrigin, /*creator_renderer_origin_is_opaque=*/false, kNullBlobUrl,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));
  EXPECT_FALSE(IsDedicatedWorkerScriptRequestAllowed(
      kOriginA, /*creator_renderer_origin_is_opaque=*/false, kFileBlobUrl,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));

  EXPECT_TRUE(IsCrossOriginWorkerResponseAllowed(
      kFileOrigin, kFileBlobUrl, kFileBlobUrl, {}, &browser_context_));
  EXPECT_TRUE(IsCrossOriginWorkerResponseAllowed(
      kFileOrigin, kNullBlobUrl, kNullBlobUrl, {}, &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kFileBlobUrl, kFileBlobUrl, {}, &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kFileOrigin, kFileBlobUrl, kFileBlobUrl,
      {.was_fetched_via_service_worker = true}, &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest, FileUrlSupportOnlyAllowsFileTargets) {
  EXPECT_FALSE(IsDedicatedWorkerScriptRequestAllowed(
      kFileOrigin, /*creator_renderer_origin_is_opaque=*/false, kScriptB,
      /*file_url_support=*/true, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kFileOrigin, GURL("file:///path/to/worker.js"), kScriptB,
      {.file_url_support = true}, &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest, DataUrlResponseRequiresDataUrlRequest) {
  EXPECT_TRUE(IsCrossOriginWorkerResponseAllowed(kOriginA, kDataUrl, kDataUrl,
                                                 {}, &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kScriptA, kDataUrl, {.was_fetched_via_service_worker = true},
      &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest, AboutBlankRequestAndResponseAllowed) {
  const GURL kAboutBlankUrl(url::kAboutBlankURL);
  EXPECT_TRUE(IsDedicatedWorkerScriptRequestAllowed(
      kOriginA, /*creator_renderer_origin_is_opaque=*/false, kAboutBlankUrl,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));
  EXPECT_TRUE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kAboutBlankUrl, kAboutBlankUrl, {}, &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kScriptA, kAboutBlankUrl, {}, &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kAboutBlankUrl, kAboutBlankUrl,
      {.was_fetched_via_service_worker = true}, &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest,
       WebPreferencesAllowsNetworkButNotServiceWorkerCrossOrigin) {
  EXPECT_TRUE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kScriptA, kScriptB, {.allows_cross_origin_by_web_prefs = true},
      &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kScriptA, kScriptB,
      {.was_fetched_via_service_worker = true,
       .allows_cross_origin_by_web_prefs = true},
      &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest, OpaqueRendererOriginAllowsNullBlobResponse) {
  EXPECT_TRUE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kNullBlobUrl, kNullBlobUrl, {.renderer_origin_is_opaque = true},
      &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kNullBlobUrl, kNullBlobUrl, {}, &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest,
       CorsAccessListAllowsNetworkButNotServiceWorkerCrossOrigin) {
  std::vector<network::mojom::CorsOriginPatternPtr> allowlist;
  allowlist.push_back(network::mojom::CorsOriginPattern::New(
      "https", "b.example.com", /*port=*/0,
      network::mojom::CorsDomainMatchMode::kDisallowSubdomains,
      network::mojom::CorsPortMatchMode::kAllowAnyPort,
      network::mojom::CorsOriginAccessMatchPriority::kDefaultPriority));
  base::RunLoop loop;
  CorsOriginPatternSetter::Set(&browser_context_, kOriginA,
                               std::move(allowlist), {}, loop.QuitClosure());
  loop.Run();

  EXPECT_TRUE(IsDedicatedWorkerScriptRequestAllowed(
      kOriginA, /*creator_renderer_origin_is_opaque=*/false, kScriptB,
      /*file_url_support=*/false, /*allows_cross_origin_by_web_prefs=*/false,
      &browser_context_));
  EXPECT_TRUE(IsCrossOriginWorkerResponseAllowed(kOriginA, kScriptA, kScriptB,
                                                 {}, &browser_context_));
  EXPECT_FALSE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kScriptA, kScriptB, {.was_fetched_via_service_worker = true},
      &browser_context_));
}

TEST_F(CrossOriginWorkerUtilTest,
       DisabledSameOriginFeatureRestoresCrossOriginAllowance) {
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(
      features::kEnforceWorkerScriptSameOriginCheck);
  EXPECT_TRUE(IsCrossOriginWorkerResponseAllowed(
      kOriginA, kScriptA, kScriptB, {.was_fetched_via_service_worker = true},
      &browser_context_));
}

TEST(WorkerUtilTest, GetNonOpaqueOrPrecursorOrigin) {
  const url::Origin kHttpsOrigin =
      url::Origin::Create(GURL("https://example.com:8443/app"));
  EXPECT_EQ(GetNonOpaqueOrPrecursorOrigin(kHttpsOrigin), kHttpsOrigin);

  // An opaque origin derived from an HTTPS origin resolves to its precursor.
  const url::Origin kOpaqueWithPrecursor = kHttpsOrigin.DeriveNewOpaqueOrigin();
  EXPECT_EQ(GetNonOpaqueOrPrecursorOrigin(kOpaqueWithPrecursor), kHttpsOrigin);

  // A precursorless opaque origin (and a data: origin) has no hostable tuple.
  const url::Origin kPrecursorlessOpaque;
  EXPECT_FALSE(GetNonOpaqueOrPrecursorOrigin(kPrecursorlessOpaque).has_value());
  const url::Origin kDataOrigin =
      url::Origin::Create(GURL("data:text/javascript,"));
  EXPECT_FALSE(GetNonOpaqueOrPrecursorOrigin(kDataOrigin).has_value());
}

TEST(WorkerUtilTest, CanWorkerProcessHostOrigin) {
  BrowserTaskEnvironment task_environment;
  TestBrowserContext browser_context;
  MockRenderProcessHostFactory mock_rph_factory;
  RenderProcessHostImpl::set_render_process_host_factory_for_testing(
      &mock_rph_factory);
  base::ScopedClosureRunner reset_rph_factory(base::BindOnce([]() {
    RenderProcessHostImpl::set_render_process_host_factory_for_testing(nullptr);
  }));
  const GURL kTargetUrl("https://target.example.com/");
  const url::Origin kTargetOrigin = url::Origin::Create(kTargetUrl);
  const url::Origin kOtherOrigin =
      url::Origin::Create(GURL("https://other.example.org/"));

  // 1. A process locked to `kTargetOrigin` can host `kTargetOrigin` and its
  // opaque precursor, as well as precursorless opaque origins, but not
  // `kOtherOrigin`.
  scoped_refptr<SiteInstanceImpl> locked_si =
      SiteInstanceImpl::CreateForUrlInfo(
          &browser_context, UrlInfo::CreateForTesting(kTargetUrl),
          /*is_guest=*/false, /*is_fenced=*/false,
          /*is_fixed_storage_partition=*/false);
  RenderProcessHost* locked_rph = locked_si->GetOrCreateProcessForTesting();
  ASSERT_TRUE(locked_rph->Init());
  if (locked_rph->GetProcessLock().IsLockedToSite()) {
    EXPECT_TRUE(CanWorkerProcessHostOrigin(locked_rph, kTargetOrigin));
    EXPECT_TRUE(CanWorkerProcessHostOrigin(
        locked_rph, kTargetOrigin.DeriveNewOpaqueOrigin()));
    EXPECT_FALSE(CanWorkerProcessHostOrigin(locked_rph, kOtherOrigin));
  }
  EXPECT_TRUE(CanWorkerProcessHostOrigin(locked_rph, url::Origin()));

  // 2. Sandboxed processes cannot host non-opaque origins or their precursors.
  scoped_refptr<SiteInstanceImpl> sandboxed_si =
      SiteInstanceImpl::CreateForUrlInfo(
          &browser_context, UrlInfo(UrlInfoInit(kTargetUrl).WithSandbox(true)),
          /*is_guest=*/false, /*is_fenced=*/false,
          /*is_fixed_storage_partition=*/false);
  RenderProcessHost* sandboxed_rph =
      sandboxed_si->GetOrCreateProcessForTesting();
  ASSERT_TRUE(sandboxed_rph->Init());
  ASSERT_TRUE(sandboxed_rph->GetProcessLock().is_sandboxed());
  EXPECT_FALSE(CanWorkerProcessHostOrigin(sandboxed_rph, kTargetOrigin));
  EXPECT_FALSE(CanWorkerProcessHostOrigin(
      sandboxed_rph, kTargetOrigin.DeriveNewOpaqueOrigin()));
  EXPECT_TRUE(CanWorkerProcessHostOrigin(sandboxed_rph, url::Origin()));

  // 3. PDF processes cannot host non-opaque origins or their precursors.
  scoped_refptr<SiteInstanceImpl> pdf_si = SiteInstanceImpl::CreateForUrlInfo(
      &browser_context,
      UrlInfo(UrlInfoInit(kTargetUrl)
                  .WithEmbedderIsolationInfo(
                      EmbedderIsolationInfo::CreateForPdf())),
      /*is_guest=*/false, /*is_fenced=*/false,
      /*is_fixed_storage_partition=*/false);
  RenderProcessHost* pdf_rph = pdf_si->GetOrCreateProcessForTesting();
  ASSERT_TRUE(pdf_rph->Init());
  ASSERT_TRUE(pdf_rph->GetProcessLock().is_pdf());
  EXPECT_FALSE(CanWorkerProcessHostOrigin(pdf_rph, kTargetOrigin));
  EXPECT_TRUE(CanWorkerProcessHostOrigin(pdf_rph, url::Origin()));

  // 4. Processes locked to data:, blob:null/, error-page, or opaque
  // Document-Isolation-Policy contexts cannot host non-opaque origins or
  // opaque origins carrying a non-data precursor, while non-opaque DIP locks
  // continue to host their own origin.
  {
    base::test::ScopedCommandLine strict_cmd;
    strict_cmd.GetProcessCommandLine()->RemoveSwitch(
        switches::kDisableSiteIsolation);
#if BUILDFLAG(IS_ANDROID)
    strict_cmd.GetProcessCommandLine()->RemoveSwitch(
        switches::kDisableSiteIsolationForPolicy);
#endif
    strict_cmd.GetProcessCommandLine()->AppendSwitch(switches::kSitePerProcess);
    SiteIsolationPolicy::DisableFlagCachingForTesting();

    auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
    std::vector<scoped_refptr<SiteInstanceImpl>> site_instances;
    auto create_process = [&](const UrlInfo& url_info) -> RenderProcessHost* {
      scoped_refptr<SiteInstanceImpl> si = SiteInstanceImpl::CreateForUrlInfo(
          &browser_context, url_info, /*is_guest=*/false, /*is_fenced=*/false,
          /*is_fixed_storage_partition=*/false);
      RenderProcessHost* rph = si->GetOrCreateProcessForTesting();
      EXPECT_TRUE(rph->Init());
      site_instances.push_back(std::move(si));
      return rph;
    };

    const url::Origin kOpaqueWithTargetPrecursor =
        kTargetOrigin.DeriveNewOpaqueOrigin();
    RenderProcessHost* data_rph =
        create_process(UrlInfo(UrlInfoInit(GURL("data:text/html,"))
                                   .WithOrigin(kOpaqueWithTargetPrecursor)));
    ASSERT_TRUE(data_rph->GetProcessLock().MatchesScheme(url::kDataScheme));
    EXPECT_FALSE(CanWorkerProcessHostOrigin(data_rph, kTargetOrigin));
    EXPECT_FALSE(
        CanWorkerProcessHostOrigin(data_rph, kOpaqueWithTargetPrecursor));
    EXPECT_TRUE(CanWorkerProcessHostOrigin(data_rph, url::Origin()));

    RenderProcessHost* blob_null_rph = create_process(UrlInfo(
        UrlInfoInit(GURL("blob:null/12345678-1234-1234-1234-123456789abc"))
            .WithOrigin(kOpaqueWithTargetPrecursor)));
    ASSERT_TRUE(
        blob_null_rph->GetProcessLock().GetProcessLockURL().SchemeIsBlob());
    EXPECT_FALSE(CanWorkerProcessHostOrigin(blob_null_rph, kTargetOrigin));
    EXPECT_FALSE(
        CanWorkerProcessHostOrigin(blob_null_rph, kOpaqueWithTargetPrecursor));
    EXPECT_TRUE(CanWorkerProcessHostOrigin(blob_null_rph, url::Origin()));

    RenderProcessHost* dip_opaque_data_rph = create_process(
        UrlInfo(UrlInfoInit(GURL("data:text/html,"))
                    .WithOrigin(kOpaqueWithTargetPrecursor)
                    .WithCrossOriginIsolationKey(
                        AgentClusterKey::CrossOriginIsolationKey(
                            kOpaqueWithTargetPrecursor,
                            blink::mojom::CrossOriginIsolationMode::kConcrete,
                            /*cross_origin_isolated_through_dip=*/true))));
    const AgentClusterKey dip_opaque_ack =
        dip_opaque_data_rph->GetProcessLock().agent_cluster_key();
    ASSERT_TRUE(dip_opaque_ack.GetCrossOriginIsolationKey().has_value());
    ASSERT_TRUE(dip_opaque_ack.GetCrossOriginIsolationKey()
                    ->cross_origin_isolated_through_dip);
    ASSERT_TRUE(dip_opaque_ack.GetCrossOriginIsolationKey()
                    ->common_coi_origin.opaque());
    ASSERT_TRUE(policy->CanCommitNewOrigin(dip_opaque_data_rph->GetID(),
                                           kTargetOrigin));
    EXPECT_FALSE(
        CanWorkerProcessHostOrigin(dip_opaque_data_rph, kTargetOrigin));
    EXPECT_FALSE(CanWorkerProcessHostOrigin(dip_opaque_data_rph,
                                            kOpaqueWithTargetPrecursor));
    EXPECT_TRUE(CanWorkerProcessHostOrigin(dip_opaque_data_rph, url::Origin()));

    // Positive control: a non-opaque Document-Isolation-Policy process can
    // host its own origin (and its opaque precursor) but not `kOtherOrigin`.
    RenderProcessHost* dip_non_opaque_rph = create_process(
        UrlInfo(UrlInfoInit(kTargetUrl)
                    .WithCrossOriginIsolationKey(
                        AgentClusterKey::CrossOriginIsolationKey(
                            kTargetOrigin,
                            blink::mojom::CrossOriginIsolationMode::kConcrete,
                            /*cross_origin_isolated_through_dip=*/true))));
    const AgentClusterKey dip_non_opaque_ack =
        dip_non_opaque_rph->GetProcessLock().agent_cluster_key();
    ASSERT_TRUE(dip_non_opaque_ack.GetCrossOriginIsolationKey().has_value());
    ASSERT_FALSE(dip_non_opaque_ack.GetCrossOriginIsolationKey()
                     ->common_coi_origin.opaque());
    EXPECT_TRUE(CanWorkerProcessHostOrigin(dip_non_opaque_rph, kTargetOrigin));
    EXPECT_TRUE(CanWorkerProcessHostOrigin(dip_non_opaque_rph,
                                           kOpaqueWithTargetPrecursor));
    EXPECT_FALSE(CanWorkerProcessHostOrigin(dip_non_opaque_rph, kOtherOrigin));

    RenderProcessHost* error_rph =
        create_process(UrlInfo(UrlInfoInit(GURL(kUnreachableWebDataURL))));
    ASSERT_TRUE(error_rph->GetProcessLock().is_error_page());
    EXPECT_FALSE(CanWorkerProcessHostOrigin(error_rph, kTargetOrigin));
    EXPECT_TRUE(CanWorkerProcessHostOrigin(error_rph, url::Origin()));

    MockRenderProcessHost invalid_lock_rph(&browser_context);
    ASSERT_TRUE(invalid_lock_rph.GetProcessLock().is_invalid());
    EXPECT_FALSE(CanWorkerProcessHostOrigin(&invalid_lock_rph, kTargetOrigin));
    EXPECT_FALSE(CanWorkerProcessHostOrigin(&invalid_lock_rph, url::Origin()));
  }

  // 5. Under partial Site Isolation, an unused allows-any-site process must
  // not be treated as eligible to host a creator origin, whereas a used
  // allows-any-site process can host an unisolated origin.
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kDisableSiteIsolation);
#if BUILDFLAG(IS_ANDROID)
  scoped_command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kDisableSiteIsolationForPolicy);
#endif
  scoped_command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kSitePerProcess);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kDefaultSiteInstanceGroups},
      /*disabled_features=*/{features::kStrictOriginIsolation,
                             features::kOriginKeyedProcessesByDefault});
  class NoStrictSiteIsolationClient : public TestContentBrowserClient {
   public:
    bool ShouldEnableStrictSiteIsolation() override { return false; }
  } no_strict_client;
  ScopedContentBrowserClientSetting scoped_client(&no_strict_client);
  SiteIsolationPolicy::DisableFlagCachingForTesting();

  scoped_refptr<SiteInstanceImpl> unused_si =
      SiteInstanceImpl::Create(&browser_context);
  RenderProcessHost* unused_rph = unused_si->GetOrCreateProcessForTesting();
  ASSERT_TRUE(unused_rph->Init());
  EXPECT_TRUE(unused_rph->GetProcessLock().AllowsAnySite());
  EXPECT_TRUE(unused_rph->GetProcessLock().is_unused());
  EXPECT_FALSE(CanWorkerProcessHostOrigin(unused_rph, kTargetOrigin));

  scoped_refptr<SiteInstanceImpl> used_si = SiteInstanceImpl::CreateForUrlInfo(
      &browser_context, UrlInfo::CreateForTesting(kTargetUrl),
      /*is_guest=*/false, /*is_fenced=*/false,
      /*is_fixed_storage_partition=*/false);
  RenderProcessHost* used_rph = used_si->GetOrCreateProcessForTesting();
  ASSERT_TRUE(used_rph->Init());
  ASSERT_TRUE(used_rph->GetProcessLock().AllowsAnySite());
  ASSERT_FALSE(used_rph->GetProcessLock().is_unused());
  EXPECT_TRUE(CanWorkerProcessHostOrigin(used_rph, kTargetOrigin));
}

TEST(WorkerUtilTest, CanCreatorProcessCreateSharedWorker) {
  BrowserTaskEnvironment task_environment;
  TestBrowserContext browser_context;
  MockRenderProcessHostFactory mock_rph_factory;
  RenderProcessHostImpl::set_render_process_host_factory_for_testing(
      &mock_rph_factory);
  base::ScopedClosureRunner reset_rph_factory(base::BindOnce([]() {
    RenderProcessHostImpl::set_render_process_host_factory_for_testing(nullptr);
  }));

  base::test::ScopedCommandLine strict_cmd;
  strict_cmd.GetProcessCommandLine()->RemoveSwitch(
      switches::kDisableSiteIsolation);
#if BUILDFLAG(IS_ANDROID)
  strict_cmd.GetProcessCommandLine()->RemoveSwitch(
      switches::kDisableSiteIsolationForPolicy);
#endif
  strict_cmd.GetProcessCommandLine()->AppendSwitch(switches::kSitePerProcess);
  SiteIsolationPolicy::DisableFlagCachingForTesting();

  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  const GURL kTargetUrl("https://target.example.com/");
  const url::Origin kTargetOrigin = url::Origin::Create(kTargetUrl);
  const url::Origin kOtherOrigin =
      url::Origin::Create(GURL("https://other.example.org/"));
  const url::Origin kOpaqueWithTargetPrecursor =
      kTargetOrigin.DeriveNewOpaqueOrigin();
  const url::Origin kPrecursorlessOpaque;

  std::vector<scoped_refptr<SiteInstanceImpl>> site_instances;
  auto create_site_instance = [&](const UrlInfo& url_info)
      -> std::pair<SiteInstanceImpl*, RenderProcessHost*> {
    scoped_refptr<SiteInstanceImpl> si = SiteInstanceImpl::CreateForUrlInfo(
        &browser_context, url_info, /*is_guest=*/false, /*is_fenced=*/false,
        /*is_fixed_storage_partition=*/false);
    RenderProcessHost* rph = si->GetOrCreateProcessForTesting();
    EXPECT_TRUE(rph->Init());
    SiteInstanceImpl* raw_si = si.get();
    site_instances.push_back(std::move(si));
    return {raw_si, rph};
  };

  // 1. Normal locked process allows its non-opaque origin and an opaque origin
  // whose non-opaque precursor was committed, while rejecting precursorless
  // opaque origins, uncommitted opaque precursors, and cross-site origins.
  auto [target_si, target_rph] =
      create_site_instance(UrlInfo::CreateForTesting(kTargetUrl));
  ASSERT_TRUE(policy->CanCommitNewOrigin(target_rph->GetID(), kTargetOrigin));
  ASSERT_FALSE(policy->CanAccessDataForOrigin(target_rph->GetID().value(),
                                              kTargetOrigin));
  EXPECT_TRUE(CanCreatorProcessCreateSharedWorker(
      target_rph, target_si->GetSiteInfo(), kTargetOrigin));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      target_rph, target_si->GetSiteInfo(), kPrecursorlessOpaque));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      target_rph, target_si->GetSiteInfo(), kOtherOrigin));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      target_rph, target_si->GetSiteInfo(),
      kOtherOrigin.DeriveNewOpaqueOrigin()));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      target_rph, target_si->GetSiteInfo(), kOpaqueWithTargetPrecursor));
  policy->AddCommittedOrigin(target_rph->GetID().value(), kTargetOrigin);
  EXPECT_TRUE(CanCreatorProcessCreateSharedWorker(
      target_rph, target_si->GetSiteInfo(), kOpaqueWithTargetPrecursor));

  // 2. Real invalid-lock process is rejected for all origins.
  MockRenderProcessHost invalid_lock_rph(&browser_context);
  ASSERT_TRUE(invalid_lock_rph.GetProcessLock().is_invalid());
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      &invalid_lock_rph, target_si->GetSiteInfo(), kPrecursorlessOpaque));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      &invalid_lock_rph, target_si->GetSiteInfo(), kTargetOrigin));

  // 3. Opaque-locked (`data:` / `blob:null/`) and opaque-DIP processes reject
  // all origins, while a non-opaque DIP process allows its own origin (and a
  // committed opaque precursor).
  auto [data_si, data_rph] = create_site_instance(
      UrlInfo(UrlInfoInit(GURL("data:text/html,"))
                  .WithOrigin(kOpaqueWithTargetPrecursor)));
  ASSERT_TRUE(data_rph->GetProcessLock().IsLockedToSite());
  ASSERT_TRUE(data_rph->GetProcessLock().HasOpaqueOrigin());
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      data_rph, data_si->GetSiteInfo(), kPrecursorlessOpaque));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      data_rph, data_si->GetSiteInfo(), kTargetOrigin));

  auto [blob_si, blob_rph] = create_site_instance(UrlInfo(
      UrlInfoInit(GURL("blob:null/12345678-1234-1234-1234-123456789abc"))
          .WithOrigin(kOpaqueWithTargetPrecursor)));
  ASSERT_TRUE(blob_rph->GetProcessLock().IsLockedToSite());
  ASSERT_TRUE(blob_rph->GetProcessLock().HasOpaqueOrigin());
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      blob_rph, blob_si->GetSiteInfo(), kPrecursorlessOpaque));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      blob_rph, blob_si->GetSiteInfo(), kTargetOrigin));

  auto [dip_opaque_si, dip_opaque_rph] = create_site_instance(UrlInfo(
      UrlInfoInit(GURL("data:text/html,"))
          .WithOrigin(kOpaqueWithTargetPrecursor)
          .WithCrossOriginIsolationKey(AgentClusterKey::CrossOriginIsolationKey(
              kOpaqueWithTargetPrecursor,
              blink::mojom::CrossOriginIsolationMode::kConcrete,
              /*cross_origin_isolated_through_dip=*/true))));
  const AgentClusterKey dip_opaque_ack =
      dip_opaque_rph->GetProcessLock().agent_cluster_key();
  ASSERT_TRUE(dip_opaque_ack.GetCrossOriginIsolationKey().has_value());
  ASSERT_TRUE(
      dip_opaque_ack.GetCrossOriginIsolationKey()->common_coi_origin.opaque());
  ASSERT_FALSE(dip_opaque_rph->GetProcessLock().HasOpaqueOrigin());
  ASSERT_TRUE(
      policy->CanCommitNewOrigin(dip_opaque_rph->GetID(), kTargetOrigin));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      dip_opaque_rph, dip_opaque_si->GetSiteInfo(), kPrecursorlessOpaque));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      dip_opaque_rph, dip_opaque_si->GetSiteInfo(), kTargetOrigin));

  auto [dip_non_opaque_si, dip_non_opaque_rph] = create_site_instance(UrlInfo(
      UrlInfoInit(kTargetUrl)
          .WithCrossOriginIsolationKey(AgentClusterKey::CrossOriginIsolationKey(
              kTargetOrigin, blink::mojom::CrossOriginIsolationMode::kConcrete,
              /*cross_origin_isolated_through_dip=*/true))));
  const AgentClusterKey dip_non_opaque_ack =
      dip_non_opaque_rph->GetProcessLock().agent_cluster_key();
  ASSERT_TRUE(dip_non_opaque_ack.GetCrossOriginIsolationKey().has_value());
  ASSERT_FALSE(dip_non_opaque_ack.GetCrossOriginIsolationKey()
                   ->common_coi_origin.opaque());
  EXPECT_TRUE(CanCreatorProcessCreateSharedWorker(
      dip_non_opaque_rph, dip_non_opaque_si->GetSiteInfo(), kTargetOrigin));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      dip_non_opaque_rph, dip_non_opaque_si->GetSiteInfo(),
      kPrecursorlessOpaque));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      dip_non_opaque_rph, dip_non_opaque_si->GetSiteInfo(), kOtherOrigin));
  policy->AddCommittedOrigin(dip_non_opaque_rph->GetID().value(),
                             kTargetOrigin);
  EXPECT_TRUE(CanCreatorProcessCreateSharedWorker(
      dip_non_opaque_rph, dip_non_opaque_si->GetSiteInfo(),
      kOpaqueWithTargetPrecursor));

  // 4. Restricted ProcessLocks (paired with a normal SiteInfo) and restricted
  // SiteInfos (paired with a normal ProcessLock, as in `--single-process`) are
  // each independently rejected.
  auto [sandboxed_si, sandboxed_rph] =
      create_site_instance(UrlInfo(UrlInfoInit(kTargetUrl).WithSandbox(true)));
  ASSERT_TRUE(sandboxed_si->GetSiteInfo().IsSandboxed());
  ASSERT_TRUE(sandboxed_rph->GetProcessLock().is_sandboxed());
  auto [pdf_si, pdf_rph] = create_site_instance(UrlInfo(
      UrlInfoInit(kTargetUrl)
          .WithEmbedderIsolationInfo(EmbedderIsolationInfo::CreateForPdf())));
  ASSERT_TRUE(pdf_si->GetSiteInfo().is_pdf());
  ASSERT_TRUE(pdf_rph->GetProcessLock().is_pdf());
  auto [error_si, error_rph] =
      create_site_instance(UrlInfo(UrlInfoInit(GURL(kUnreachableWebDataURL))));
  ASSERT_TRUE(error_si->GetSiteInfo().IsErrorPage());
  ASSERT_TRUE(error_rph->GetProcessLock().is_error_page());

  // ProcessLock-only discrimination (normal `target_si->GetSiteInfo()`).
  for (RenderProcessHost* restricted_rph :
       {sandboxed_rph, pdf_rph, error_rph, dip_opaque_rph}) {
    SCOPED_TRACE(restricted_rph->GetProcessLock().ToString());
    EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
        restricted_rph, target_si->GetSiteInfo(), kTargetOrigin));
    EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
        restricted_rph, target_si->GetSiteInfo(), kPrecursorlessOpaque));
  }

  // SiteInfo-only discrimination (normal `target_rph`).
  for (SiteInstanceImpl* restricted_si :
       {sandboxed_si, pdf_si, error_si, dip_opaque_si}) {
    SCOPED_TRACE(restricted_si->GetSiteInfo().GetDebugString());
    EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
        target_rph, restricted_si->GetSiteInfo(), kTargetOrigin));
    EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
        target_rph, restricted_si->GetSiteInfo(), kPrecursorlessOpaque));
  }

  // 5. Under partial Site Isolation, an unused allows-any-site process is
  // rejected, and a used allows-any-site process allows unisolated non-opaque
  // origins while rejecting precursorless opaque origins.
  base::test::ScopedCommandLine partial_cmd;
  partial_cmd.GetProcessCommandLine()->RemoveSwitch(switches::kSitePerProcess);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kDefaultSiteInstanceGroups},
      /*disabled_features=*/{features::kStrictOriginIsolation,
                             features::kOriginKeyedProcessesByDefault});
  class NoStrictSiteIsolationClient : public TestContentBrowserClient {
   public:
    bool ShouldEnableStrictSiteIsolation() override { return false; }
  } no_strict_client;
  ScopedContentBrowserClientSetting scoped_client(&no_strict_client);
  SiteIsolationPolicy::DisableFlagCachingForTesting();

  scoped_refptr<SiteInstanceImpl> unused_si =
      SiteInstanceImpl::Create(&browser_context);
  RenderProcessHost* unused_rph = unused_si->GetOrCreateProcessForTesting();
  ASSERT_TRUE(unused_rph->Init());
  ASSERT_TRUE(unused_rph->GetProcessLock().AllowsAnySite());
  ASSERT_TRUE(unused_rph->GetProcessLock().is_unused());
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      unused_rph, unused_si->GetSiteInfo(), kTargetOrigin));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      unused_rph, unused_si->GetSiteInfo(), kPrecursorlessOpaque));

  scoped_refptr<SiteInstanceImpl> used_si = SiteInstanceImpl::CreateForUrlInfo(
      &browser_context, UrlInfo::CreateForTesting(kTargetUrl),
      /*is_guest=*/false, /*is_fenced=*/false,
      /*is_fixed_storage_partition=*/false);
  RenderProcessHost* used_rph = used_si->GetOrCreateProcessForTesting();
  ASSERT_TRUE(used_rph->Init());
  ASSERT_TRUE(used_rph->GetProcessLock().AllowsAnySite());
  ASSERT_FALSE(used_rph->GetProcessLock().is_unused());
  EXPECT_TRUE(CanCreatorProcessCreateSharedWorker(
      used_rph, used_si->GetSiteInfo(), kTargetOrigin));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      used_rph, used_si->GetSiteInfo(), kPrecursorlessOpaque));
  EXPECT_FALSE(CanCreatorProcessCreateSharedWorker(
      used_rph, used_si->GetSiteInfo(), kOpaqueWithTargetPrecursor));
  policy->AddCommittedOrigin(used_rph->GetID().value(), kTargetOrigin);
  EXPECT_TRUE(CanCreatorProcessCreateSharedWorker(
      used_rph, used_si->GetSiteInfo(), kOpaqueWithTargetPrecursor));
}

}  // namespace content
