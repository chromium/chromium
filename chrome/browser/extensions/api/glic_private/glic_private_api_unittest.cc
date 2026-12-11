// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/glic_private/glic_private_api.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_event_router.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_util.h"
#include "chrome/browser/extensions/extension_api_unittest.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/common/chrome_switches.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_dispatcher.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/mojom/extra_response_data.mojom.h"
#include "extensions/common/mojom/response_wrapper.mojom.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "url/gurl.h"

namespace extensions {
namespace {

class GlicPrivateApiGeminiEnterpriseTest : public ExtensionApiUnittest {
 public:
  explicit GlicPrivateApiGeminiEnterpriseTest(
      std::optional<std::string> tab_picker_mode = std::nullopt) {
    base::FieldTrialParams tab_sharing_params;
    if (tab_picker_mode.has_value()) {
      tab_sharing_params["tab_picker_mode"] = *tab_picker_mode;
    }
    feature_list_.InitWithFeaturesAndParameters(
        {{extensions_features::kApiGlicPrivate, {}},
         {extensions_features::kApiGlicPrivateTabSharing,
          std::move(tab_sharing_params)},
         {extensions_features::kApiGlicAccessFromGoogleWebpage, {}},
         {extensions_features::kApiGlicAccessFromPromotionPage, {}},
         {extensions_features::kApiGlicAccessFromWebContinuity, {}}},
        {});
  }

 protected:
  // Commits a navigation in a new tab and returns its main frame's document
  // ID.
  std::string NavigateAndGetDocumentId(const GURL& url) {
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile(), /*instance=*/nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(url);
    return ExtensionApiFrameIdMap::GetDocumentId(
               web_contents_->GetPrimaryMainFrame())
        .ToString();
  }

  void TearDown() override {
    web_contents_.reset();
    ExtensionApiUnittest::TearDown();
  }

 private:
  std::unique_ptr<content::WebContents> web_contents_;
  glic::ScopedGlicProviderOverride provider_override_{
      glic::GlicProvider::kGeminiEnterprise};
  base::test::ScopedFeatureList feature_list_;
};

class GlicPrivateApiGeminiEnterpriseWebModeTest
    : public GlicPrivateApiGeminiEnterpriseTest {
 public:
  GlicPrivateApiGeminiEnterpriseWebModeTest()
      : GlicPrivateApiGeminiEnterpriseTest("web") {}
};

// Gemini Enterprise doesn't support Google pages invoking Glic, even when the
// per-source access features are enabled.
TEST_F(GlicPrivateApiGeminiEnterpriseTest,
       InvokeRejectedWithAccessFromPageDisabled) {
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      bypass_enablement_checks;
  EXPECT_EQ(
      RunFunctionAndReturnError(
          base::MakeRefCounted<GlicPrivateInvokeFunction>(),
          R"([{"documentId": "doc-id", "invocationSource": "promotion-page"}])"),
      "local-glic-access-from-page-disabled");
  EXPECT_EQ(
      RunFunctionAndReturnError(
          base::MakeRefCounted<GlicPrivateInvokeFunction>(),
          R"([{"documentId": "doc-id", "invocationSource": "universal-cart", "promptId": "p1"}])"),
      "local-glic-access-from-page-disabled");
  EXPECT_EQ(
      RunFunctionAndReturnError(
          base::MakeRefCounted<GlicPrivateInvokeFunction>(),
          R"([{"documentId": "doc-id", "invocationSource": "web-continuity"}])"),
      "local-glic-access-from-page-disabled");
}

// Gemini Enterprise reports that no Google page invocation source is enabled,
// even when the per-source access features are enabled.
TEST_F(GlicPrivateApiGeminiEnterpriseTest,
       GetStateReportsInvocationSourceDisabled) {
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      bypass_enablement_checks;
  const std::string document_id =
      NavigateAndGetDocumentId(GURL("https://example.com/"));
  for (const char* source :
       {"universal-cart", "promotion-page", "web-continuity"}) {
    SCOPED_TRACE(source);
    std::optional<base::DictValue> state = RunFunctionAndReturnDictionary(
        base::MakeRefCounted<GlicPrivateGetStateFunction>(),
        base::StringPrintf(R"(["%s", {"invocationSource": "%s"}])",
                           document_id.c_str(), source));
    ASSERT_TRUE(state);
    EXPECT_EQ(state->FindBool("invocationSourceEnabled"), false);
    EXPECT_EQ(state->FindBool("tabSharingAllowed"), false);
    EXPECT_EQ(state->FindStr("tabPickerMode"), "modal");
  }
}

TEST_F(GlicPrivateApiGeminiEnterpriseTest,
       GetStateReportsModalEvenWhenIframeModeAndUnboundedEnabled) {
  base::test::ScopedFeatureList iframe_features;
  iframe_features.InitWithFeaturesAndParameters(
      {{extensions_features::kApiGlicPrivateTabSharing,
        {{"tab_picker_mode", "iframe"}}},
       {blink::features::kUnboundedElement, {}}},
      {});
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      bypass_enablement_checks;
  const std::string document_id =
      NavigateAndGetDocumentId(GURL("https://gemini.google.com/app"));
  std::optional<base::DictValue> state = RunFunctionAndReturnDictionary(
      base::MakeRefCounted<GlicPrivateGetStateFunction>(),
      base::StringPrintf(R"(["%s"])", document_id.c_str()));
  ASSERT_TRUE(state);
  EXPECT_EQ(state->FindBool("tabSharingAllowed"), false);
  EXPECT_EQ(state->FindStr("tabPickerMode"), "modal");
}

TEST_F(GlicPrivateApiGeminiEnterpriseTest,
       SwitchConversationRejectedWithAccessFromPageDisabled) {
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      bypass_enablement_checks;
  const std::string document_id =
      NavigateAndGetDocumentId(GURL("https://gemini.google.com/app"));
  EXPECT_EQ(RunFunctionAndReturnError(
                base::MakeRefCounted<GlicPrivateSwitchConversationFunction>(),
                base::StringPrintf(R"(["%s"])", document_id.c_str())),
            "local-glic-access-from-page-disabled");
}

TEST(GlicPrivateContextUploadUrlTest, ValidAndInvalidUploadUrls) {
  EXPECT_TRUE(IsValidContextUploadUrlForTesting(
      GURL("https://geminiweb-pa.googleapis.com/v1/process")));
  EXPECT_TRUE(IsValidContextUploadUrlForTesting(
      GURL("https://push.clients6.google.com/upload/")));
  EXPECT_TRUE(IsValidContextUploadUrlForTesting(
      GURL("https://autopush-geminiweb-pa-googleapis.sandbox.google.com/p")));

  // Reject disallowed hosts, subdomains of allowlisted hosts, non-HTTPS
  // schemes, userinfo, and invalid URLs.
  EXPECT_FALSE(IsValidContextUploadUrlForTesting(GURL()));
  EXPECT_FALSE(IsValidContextUploadUrlForTesting(
      GURL("https://evil.example.com/upload")));
  EXPECT_FALSE(IsValidContextUploadUrlForTesting(
      GURL("https://sub.push.clients6.google.com/upload/")));
  EXPECT_FALSE(IsValidContextUploadUrlForTesting(
      GURL("https://geminiweb-pa.googleapis.com.evil.com/upload")));
  EXPECT_FALSE(IsValidContextUploadUrlForTesting(
      GURL("http://geminiweb-pa.googleapis.com/v1/process")));
  EXPECT_FALSE(IsValidContextUploadUrlForTesting(
      GURL("http://push.clients6.google.com/upload/")));
  EXPECT_FALSE(IsValidContextUploadUrlForTesting(
      GURL("https://user@geminiweb-pa.googleapis.com/v1/process")));
  EXPECT_FALSE(IsValidContextUploadUrlForTesting(
      GURL("https://user:pass@push.clients6.google.com/upload/")));
}

class GlicPrivateGetContextUploadConfigUnitTest : public ExtensionApiUnittest {
 protected:
  GlicPrivateGetContextUploadConfigUnitTest() {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                [](network::TestURLLoaderFactory* factory,
                   content::BrowserContext* context) {
                  ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
                      context,
                      base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                          factory));
                },
                base::Unretained(&test_url_loader_factory_)));
  }

  void TearDown() override {
    web_contents_.reset();
    ExtensionApiUnittest::TearDown();
  }

  network::TestURLLoaderFactory test_url_loader_factory_;
  base::CallbackListSubscription create_services_subscription_;
  std::unique_ptr<content::WebContents> web_contents_;
  base::test::ScopedFeatureList feature_list_{
      {extensions_features::kApiGlicPrivate,
       extensions_features::kApiGlicPrivateTabSharing,
       extensions_features::kApiGlicAccessFromGoogleWebpage}};
};

// Verifies that shutting down `IdentityManager` while an access token request
// is in flight holds a self-reference across `access_token_fetcher_.reset()`
// and responds cleanly without a use-after-free or `did_respond()` DCHECK.
TEST_F(GlicPrivateGetContextUploadConfigUnitTest,
       IdentityManagerShutdownWithInFlightTokenRequest) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      ::switches::kGlicAutomation);
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      bypass_enablement_checks;

  {
    IdentityTestEnvironmentProfileAdaptor identity_adaptor(profile());
    identity_adaptor.identity_test_env()->SetTestURLLoaderFactory(
        &test_url_loader_factory_);
    identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
        "test@example.com", signin::ConsentLevel::kSignin);
    identity_adaptor.identity_test_env()->SetCookieAccounts(
        {{.email = "test@example.com",
          .gaia_id = signin::GetTestGaiaIdForEmail("test@example.com")}});
  }

  web_contents_ = content::WebContentsTester::CreateTestWebContents(
      profile(), /*instance=*/nullptr);
  tabs::MockTabInterface mock_tab;
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents_.get(),
                                                       &mock_tab);
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL("https://gemini.google.com/app"));
  const std::string document_id = ExtensionApiFrameIdMap::GetDocumentId(
                                      web_contents_->GetPrimaryMainFrame())
                                      .ToString();

  auto dispatcher = std::make_unique<ExtensionFunctionDispatcher>(profile());
  std::optional<ExtensionFunction::ResponseType> response_type;
  std::string response_error;
  signin::IdentityManager::Observer* observer = nullptr;
  {
    auto function =
        base::MakeRefCounted<GlicPrivateGetContextUploadConfigFunction>();
    observer = function.get();
    function->set_extension(extension());
    function->set_has_callback(true);
    function->SetDispatcher(dispatcher->AsWeakPtr());
    function->SetArgs(base::test::ParseJsonList(
        base::StringPrintf(R"(["%s"])", document_id.c_str())));
    function->set_response_callback(base::BindLambdaForTesting(
        [&](ExtensionFunction::ResponseType type,
            mojom::ResponseWrapperPtr /*response_wrapper*/,
            const std::string& error, mojom::ExtraResponseDataPtr /*extra*/) {
          response_type = type;
          response_error = error;
        }));
    function->RunWithValidation().Execute();
    ASSERT_FALSE(function->did_respond());
    // Dropping `function` leaves `access_token_fetcher_`'s callback as the
    // sole remaining strong reference to the `ExtensionFunction`.
  }

  ASSERT_FALSE(profile()->ShutdownStarted());
  // Deliver `OnIdentityManagerShutdown` while `access_token_fetcher_` holds
  // the sole strong reference to the function and
  // `profile()->ShutdownStarted()` is still false.
  observer->OnIdentityManagerShutdown(
      IdentityManagerFactory::GetForProfile(profile()));

  ASSERT_TRUE(response_type.has_value());
  EXPECT_EQ(*response_type, ExtensionFunction::ResponseType::kFailed);
  EXPECT_EQ(response_error, "http-error");
}

// Gemini Enterprise forces tabPickerMode = "modal" even when
// tab_picker_mode = "web" is configured.
TEST_F(GlicPrivateApiGeminiEnterpriseWebModeTest,
       GetStateForcesModalWhenWebModeConfigured) {
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      bypass_enablement_checks;
  const std::string document_id =
      NavigateAndGetDocumentId(GURL("https://gemini.google.com/app"));
  std::optional<base::DictValue> state = RunFunctionAndReturnDictionary(
      base::MakeRefCounted<GlicPrivateGetStateFunction>(),
      base::StringPrintf(R"(["%s"])", document_id.c_str()));
  ASSERT_TRUE(state);
  EXPECT_EQ(state->FindBool("tabSharingAllowed"), false);
  EXPECT_EQ(state->FindStr("tabPickerMode"), "modal");
}
struct TabPickerModeTestCase {
  std::string test_name;
  bool enable_tab_sharing;
  bool enable_unbounded;
  std::optional<std::string> param_value;
  bool bypass_enablement;
  bool expected_tab_sharing_allowed;
  std::string expected_mode;
};

class GlicPrivateApiTabPickerModeTest
    : public ExtensionApiUnittest,
      public testing::WithParamInterface<TabPickerModeTestCase> {
 public:
  GlicPrivateApiTabPickerModeTest() {
    const TabPickerModeTestCase& tc = GetParam();
    std::vector<base::test::FeatureRefAndParams> enabled = {
        {extensions_features::kApiGlicPrivate, {}},
    };
    std::vector<base::test::FeatureRef> disabled;
    if (tc.enable_tab_sharing) {
      base::FieldTrialParams params;
      if (tc.param_value.has_value()) {
        params["tab_picker_mode"] = *tc.param_value;
      }
      enabled.emplace_back(extensions_features::kApiGlicPrivateTabSharing,
                           std::move(params));
    } else {
      disabled.push_back(extensions_features::kApiGlicPrivateTabSharing);
    }
    if (tc.enable_unbounded) {
      enabled.emplace_back(blink::features::kUnboundedElement,
                           base::FieldTrialParams{});
    } else {
      disabled.push_back(blink::features::kUnboundedElement);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled, disabled);
  }

 protected:
  std::string NavigateAndGetDocumentId(const GURL& url) {
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile(), /*instance=*/nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(url);
    return ExtensionApiFrameIdMap::GetDocumentId(
               web_contents_->GetPrimaryMainFrame())
        .ToString();
  }

  void TearDown() override {
    web_contents_.reset();
    ExtensionApiUnittest::TearDown();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<content::WebContents> web_contents_;
};

TEST_P(GlicPrivateApiTabPickerModeTest,
       GetStatePopulatesTabPickerModeFromFeatureParam) {
  const TabPickerModeTestCase& tc = GetParam();
  std::optional<glic::GlicEnabling::ScopedBypassEnablementChecksForTesting>
      bypass_enablement_checks;
  if (tc.bypass_enablement) {
    bypass_enablement_checks.emplace();
  }
  const std::string document_id =
      NavigateAndGetDocumentId(GURL("https://gemini.google.com/app"));

  std::optional<base::DictValue> state = RunFunctionAndReturnDictionary(
      base::MakeRefCounted<GlicPrivateGetStateFunction>(),
      base::StringPrintf(R"(["%s"])", document_id.c_str()));
  ASSERT_TRUE(state);
  EXPECT_EQ(state->FindBool("tabSharingAllowed"),
            tc.expected_tab_sharing_allowed);
  EXPECT_EQ(state->FindStr("tabPickerMode"), tc.expected_mode);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    GlicPrivateApiTabPickerModeTest,
    testing::Values(
        TabPickerModeTestCase{"DefaultModal", true, true, std::nullopt, true,
                              true, "modal"},
        TabPickerModeTestCase{"IframeMode", true, true, "iframe", true, true,
                              "iframe"},
        TabPickerModeTestCase{"WebMode", true, true, "web", true, true, "web"},
        TabPickerModeTestCase{"WebModeWithoutUnboundedRemainsWeb", true, false,
                              "web", true, true, "web"},
        TabPickerModeTestCase{"IframeWithoutUnboundedDisablesTabSharing", true,
                              false, "iframe", true, false, "modal"},
        TabPickerModeTestCase{"TabSharingFeatureDisabledFallsBackToModal",
                              false, true, std::nullopt, true, false, "modal"},
        TabPickerModeTestCase{"NotEnabledAndConsentedFallsBackToModal", true,
                              true, "iframe", false, false, "modal"},
        TabPickerModeTestCase{"WebModeNotConsentedFallsBackToModal", true, true,
                              "web", false, false, "modal"},
        TabPickerModeTestCase{"InvalidModeFallsBackToModal", true, true,
                              "unknown-mode", true, true, "modal"}),
    [](const testing::TestParamInfo<TabPickerModeTestCase>& info) {
      return info.param.test_name;
    });
}  // namespace

class GlicPrivateTabSharingEventRouterTest : public ExtensionApiUnittest {};

TEST_F(GlicPrivateTabSharingEventRouterTest,
       FaviconSubscriberSkipsInitialEmptyAndSendsClear) {
  auto router = std::make_unique<GlicPrivateTabSharingEventRouter>(profile());
  struct ReceivedUpdate {
    std::string document_id;
    tabs::TabHandle tab_handle;
    bool is_empty = false;
  };
  std::vector<ReceivedUpdate> updates;
  router->on_favicon_updated_for_testing_ = base::BindLambdaForTesting(
      [&](const std::string& doc_id, tabs::TabHandle tab_handle,
          const SkBitmap& bitmap) {
        updates.push_back(
            {doc_id, tab_handle, bitmap.empty() || bitmap.drawsNothing()});
      });

  const tabs::TabHandle kTabHandle(42);
  mojo::Remote<glic::mojom::TabFaviconHandler> remote;
  router->AddFaviconSubscriberForTesting("doc_1", kTabHandle,
                                         remote.BindNewPipeAndPassReceiver());

  // 1. Initial empty favicon is suppressed.
  remote->OnTabFaviconChanged(SkBitmap());
  remote.FlushForTesting();
  EXPECT_TRUE(updates.empty());

  // 2. Subsequent non-empty favicon is forwarded.
  SkBitmap non_empty;
  non_empty.allocN32Pixels(1, 1);
  non_empty.eraseColor(SK_ColorRED);
  remote->OnTabFaviconChanged(non_empty);
  remote.FlushForTesting();
  ASSERT_EQ(updates.size(), 1u);
  EXPECT_EQ(updates[0].document_id, "doc_1");
  EXPECT_EQ(updates[0].tab_handle, kTabHandle);
  EXPECT_FALSE(updates[0].is_empty);

  // 3. Subsequent empty favicon (later clear) IS forwarded.
  remote->OnTabFaviconChanged(SkBitmap());
  remote.FlushForTesting();
  ASSERT_EQ(updates.size(), 2u);
  EXPECT_EQ(updates[1].document_id, "doc_1");
  EXPECT_EQ(updates[1].tab_handle, kTabHandle);
  EXPECT_TRUE(updates[1].is_empty);
}

TEST_F(GlicPrivateTabSharingEventRouterTest,
       FaviconSubscriberDisconnectRemovesEntry) {
  auto router = std::make_unique<GlicPrivateTabSharingEventRouter>(profile());
  const tabs::TabHandle kTabHandle(77);
  mojo::Remote<glic::mojom::TabFaviconHandler> remote;
  router->AddFaviconSubscriberForTesting("doc_disconnect", kTabHandle,
                                         remote.BindNewPipeAndPassReceiver());
  ASSERT_TRUE(router->sessions_["doc_disconnect"]->favicon_subscribers.contains(
      kTabHandle));

  remote.reset();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return router->sessions_.contains("doc_disconnect") &&
           router->sessions_["doc_disconnect"]->favicon_subscribers.empty();
  }));
}

TEST_F(GlicPrivateTabSharingEventRouterTest,
       FaviconSubscriberEvictionDuringCallbackIsSafe) {
  auto router = std::make_unique<GlicPrivateTabSharingEventRouter>(profile());
  const tabs::TabHandle kTabHandle(88);
  mojo::Remote<glic::mojom::TabFaviconHandler> remote;

  // Insert an `ObservedSession` with a null `session` WeakPtr so
  // `ValidateOrEvictObservedSession()` erases the session (destroying
  // `PinnedTabFaviconSubscriber`) synchronously during `OnTabFaviconChanged`.
  router->AddFaviconSubscriberForTesting("doc_evict", kTabHandle,
                                         remote.BindNewPipeAndPassReceiver());

  SkBitmap non_empty;
  non_empty.allocN32Pixels(1, 1);
  non_empty.eraseColor(SK_ColorBLUE);
  remote->OnTabFaviconChanged(non_empty);
  remote.FlushForTesting();

  EXPECT_FALSE(router->sessions_.contains("doc_evict"));
}

TEST(GlicPrivateTabSharingUtilTest,
     NormalizePinCandidatesQueryCapsRawUtf8AndPreservesSurrogatePairs) {
  EXPECT_EQ(NormalizePinCandidatesQuery("", 256), u"");
  EXPECT_EQ(NormalizePinCandidatesQuery("   \t\n  ", 256), u"");
  EXPECT_EQ(NormalizePinCandidatesQuery("  Alpha Spec  ", 256), u"Alpha Spec");

  // A 4-byte UTF-8 emoji (2 UTF-16 code units, surrogate pair) straddling the
  // 256-code-unit boundary must back off to 255 rather than leaving an unpaired
  // high surrogate.
  const std::string surrogate_boundary =
      std::string(255, 'a') + "\xF0\x9F\x98\x80" + "tail";
  const std::u16string truncated_surrogate =
      NormalizePinCandidatesQuery(surrogate_boundary, 256);
  EXPECT_EQ(truncated_surrogate.size(), 255u);
  EXPECT_EQ(truncated_surrogate, std::u16string(255, u'a'));

  // A surrogate pair fitting cleanly at indices [254, 255] is preserved intact.
  const std::string surrogate_fits =
      std::string(254, 'b') + "\xF0\x9F\x98\x80" + "tail";
  const std::u16string kept_surrogate =
      NormalizePinCandidatesQuery(surrogate_fits, 256);
  EXPECT_EQ(kept_surrogate.size(), 256u);
  EXPECT_EQ(kept_surrogate.substr(0, 254), std::u16string(254, u'b'));
  EXPECT_EQ(kept_surrogate[254], 0xD83D);
  EXPECT_EQ(kept_surrogate[255], 0xDE00);

  // Oversized multi-byte UTF-8 payloads (well beyond raw byte cap) are safely
  // bounded before UTF-16 conversion and trimmed of trailing whitespace.
  std::string huge_query(10000, 'x');
  huge_query[250] = ' ';
  huge_query[251] = ' ';
  huge_query[252] = ' ';
  huge_query[253] = ' ';
  huge_query[254] = ' ';
  huge_query[255] = ' ';
  const std::u16string truncated_huge =
      NormalizePinCandidatesQuery("   " + huge_query, 256);
  EXPECT_EQ(truncated_huge, std::u16string(250, u'x'));
}

TEST(GlicPrivateTabSharingUtilTest, ClampPinCandidateLimitEnforcesModeCaps) {
  // Iframe mode caps at 50 (default and requested > 50).
  EXPECT_EQ(ClampPinCandidateLimit(std::nullopt, /*is_web_mode=*/false), 50u);
  EXPECT_EQ(ClampPinCandidateLimit(256, /*is_web_mode=*/false), 50u);
  EXPECT_EQ(ClampPinCandidateLimit(100, /*is_web_mode=*/false), 50u);
  EXPECT_EQ(ClampPinCandidateLimit(0, /*is_web_mode=*/false), 1u);
  EXPECT_EQ(ClampPinCandidateLimit(25, /*is_web_mode=*/false), 25u);

  // Web mode caps uniformly at 5 for both empty and search queries.
  EXPECT_EQ(ClampPinCandidateLimit(std::nullopt, /*is_web_mode=*/true), 5u);
  EXPECT_EQ(ClampPinCandidateLimit(100, /*is_web_mode=*/true), 5u);
  EXPECT_EQ(ClampPinCandidateLimit(999, /*is_web_mode=*/true), 5u);
  EXPECT_EQ(ClampPinCandidateLimit(3, /*is_web_mode=*/true), 3u);
  EXPECT_EQ(ClampPinCandidateLimit(-5, /*is_web_mode=*/true), 1u);
}

}  // namespace extensions
