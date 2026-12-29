// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/command_line.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/extension_management_test_util.h"
#include "chrome/browser/extensions/extension_with_management_policy_apitest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_destroyer.h"
#include "components/content_settings/core/common/content_settings.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/network_service_util.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/api/cookies/cookies_api.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/browser/process_manager.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_options.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

using ContextType = extensions::browser_test_util::ContextType;

namespace {

enum class SameSiteCookieSemantics {
  kModern,
  kLegacy,
};

}  // namespace

#if !BUILDFLAG(IS_ANDROID)
// This test cannot be run by a Service Worked-based extension
// because it uses the Document object.
IN_PROC_BROWSER_TEST_F(ExtensionApiTest, ReadFromDocument) {
  ASSERT_TRUE(RunExtensionTest("cookies/read_from_doc")) << message_;
}
#endif

class CookiesApiTest
    : public ExtensionApiTest,
      public testing::WithParamInterface<SameSiteCookieSemantics> {
 public:
  CookiesApiTest() = default;
  ~CookiesApiTest() override = default;
  CookiesApiTest(const CookiesApiTest&) = delete;
  CookiesApiTest& operator=(const CookiesApiTest&) = delete;

  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();

    // If SameSite access semantics is "legacy", add content settings to allow
    // legacy access for all sites.
    if (!AreSameSiteCookieSemanticsModern()) {
      profile()
          ->GetDefaultStoragePartition()
          ->GetNetworkContext()
          ->GetCookieManager(
              cookie_manager_remote_.BindNewPipeAndPassReceiver());
      cookie_manager_remote_->SetContentSettings(
          ContentSettingsType::LEGACY_COOKIE_ACCESS,
          {ContentSettingPatternSource(
              ContentSettingsPattern::Wildcard(),
              ContentSettingsPattern::Wildcard(),
              base::Value(ContentSetting::CONTENT_SETTING_ALLOW),
              content_settings::ProviderType::kNone, false /* incognito */)},
          base::NullCallback());
      cookie_manager_remote_.FlushForTesting();
    }

    net::test_server::RegisterDefaultHandlers(embedded_test_server());
    host_resolver()->AddRule("*", "127.0.0.1");

    ASSERT_TRUE(StartEmbeddedTestServer());
  }

 protected:
  bool RunTest(const char* extension_name,
               bool allow_in_incognito = false,
               const char* custom_arg = nullptr) {
    return RunExtensionTest(extension_name, {.custom_arg = custom_arg},
                            {.allow_in_incognito = allow_in_incognito});
  }

  bool AreSameSiteCookieSemanticsModern() {
    return GetParam() == SameSiteCookieSemantics::kModern;
  }

 private:
  mojo::Remote<network::mojom::CookieManager> cookie_manager_remote_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         CookiesApiTest,
                         ::testing::Values(SameSiteCookieSemantics::kLegacy,
                                           SameSiteCookieSemantics::kModern));

// TODO(crbug.com/40839864): Flaky on Windows.
// TODO(crbug.com/371423073): Flaky on desktop Android.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
#define MAYBE_Cookies DISABLED_Cookies
#else
#define MAYBE_Cookies Cookies
#endif
IN_PROC_BROWSER_TEST_P(CookiesApiTest, MAYBE_Cookies) {
  ASSERT_TRUE(RunTest("cookies/api", /*allow_in_incognito=*/false,
                      AreSameSiteCookieSemanticsModern() ? "true" : "false"))
      << message_;
}

IN_PROC_BROWSER_TEST_P(CookiesApiTest, CookiesEvents) {
  ASSERT_TRUE(RunTest("cookies/events")) << message_;
}

IN_PROC_BROWSER_TEST_P(CookiesApiTest, CookiesNoPermission) {
  ASSERT_TRUE(RunTest("cookies/no_permission")) << message_;
}

#if !BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/488468448): On Android, crashes without a stack while waiting
// for the Java layer to asynchronously return the Java window.
IN_PROC_BROWSER_TEST_P(CookiesApiTest, CookiesEventsSpanningAsync) {
  // This version of the test creates the OTR page *after* the JavaScript test
  // code has registered the cookie listener. This tests the cookie API code
  // that listens for the new profile creation.
  //
  // The test sends us message with the string "listening" once it's registered
  // its listener. We force a reply to synchronize with the JS so the test
  // always runs the same way.
  ExtensionTestMessageListener listener("listening", ReplyBehavior::kWillReply);
  listener.SetOnSatisfied(
      base::BindLambdaForTesting([this, &listener](const std::string&) {
        PlatformOpenURLOffTheRecord(profile(), GURL("chrome://version/"));
        listener.Reply("ok");
      }));

  ASSERT_TRUE(RunTest("cookies/events_spanning",
                      /*allow_in_incognito=*/true))
      << message_;
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
// Android only supports a single primary profile and a single OTR profile.
IN_PROC_BROWSER_TEST_P(CookiesApiTest, CookiesEventsObservePrimaryOTROnly) {
  // In addition to above, this test makes sure that CookiesEventRouter
  // does not observe a non-primary OTR profile, which leads to CHECK
  // failure (crbug.com/6527130).
  ExtensionTestMessageListener listener("listening", ReplyBehavior::kWillReply);
  listener.SetOnSatisfied(
      base::BindLambdaForTesting([this, &listener](const std::string&) {
        PlatformOpenURLOffTheRecord(profile(), GURL("chrome://newtab/"));
        listener.Reply("ok");
      }));

  ASSERT_TRUE(RunTest("cookies/events_spanning",
                      /*allow_in_incognito=*/true))
      << message_;
  {
    auto* second_profile = profile()->GetOffTheRecordProfile(
        Profile::OTRProfileID::CreateUniqueForTesting(),
        /*create_if_needed=*/true);
    ProfileDestroyer::DestroyOTRProfileWhenAppropriate(second_profile);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_P(CookiesApiTest, CookiesEventsSpanning) {
  // We need to initialize an incognito mode window in order have an initialized
  // incognito cookie store. Otherwise, the chrome.cookies.set operation is just
  // ignored and we won't be notified about a newly set cookie for which we want
  // to test whether the storeId is set correctly.
  PlatformOpenURLOffTheRecord(profile(), GURL("chrome://newtab/"));
  ASSERT_TRUE(RunTest("cookies/events_spanning",
                      /*allow_in_incognito=*/true))
      << message_;
}

IN_PROC_BROWSER_TEST_P(CookiesApiTest, TestGetPartitionKey) {
  // Before running test, set up a top-level site (a.com) that embeds a
  // cross-site (b.com). To test the cookies.getPartitionKey() api.
  content::WebContents* contents = GetActiveWebContents();
  const std::string default_response = "/defaultresponse";
  ASSERT_TRUE(NavigateToURL(
      contents, embedded_test_server()->GetURL("a.com", default_response)));

  // Inject two iframes and navigate one to a cross-site with host permissions
  // (b.com) and the other to a cross-site (c.com) with no host permissions.
  const GURL cross_site_url =
      embedded_test_server()->GetURL("b.com", default_response);
  const GURL no_host_permissions_url =
      embedded_test_server()->GetURL("c.com", default_response);

  std::string script =
      "var f = document.createElement('iframe');\n"
      "f.src = '" +
      cross_site_url.spec() +
      "';\n"
      "document.body.appendChild(f);\n"
      "var noHostFrame = document.createElement('iframe');\n"
      "noHostFrame.src = '" +
      no_host_permissions_url.spec() +
      "';\n"
      "document.body.appendChild(noHostFrame);\n";

  EXPECT_TRUE(ExecJs(contents, script));
  EXPECT_TRUE(WaitForLoadStop(contents));
  ASSERT_TRUE(RunTest("cookies/get_partition_key")) << message_;
}

IN_PROC_BROWSER_TEST_P(CookiesApiTest, TestGetPartitionKeyContextIsolation) {
  // Set up an off-the-record window with a cross-site subframe.
  const std::string default_response = "/defaultresponse";
  content::WebContents* incognito_contents = PlatformOpenURLOffTheRecord(
      profile(), embedded_test_server()->GetURL("a.com", default_response));
  ASSERT_TRUE(incognito_contents);

  const GURL cross_site_url =
      embedded_test_server()->GetURL("b.com", default_response);
  std::string script =
      "var f = document.createElement('iframe');\n"
      "f.src = '" +
      cross_site_url.spec() +
      "';\n"
      "document.body.appendChild(f);\n";
  EXPECT_TRUE(ExecJs(incognito_contents, script));
  EXPECT_TRUE(WaitForLoadStop(incognito_contents));

  content::RenderFrameHost* incognito_subframe =
      content::ChildFrameAt(incognito_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(incognito_subframe);
  int incognito_frame_id =
      ExtensionApiFrameIdMap::GetFrameId(incognito_subframe);
  std::string incognito_document_id =
      ExtensionApiFrameIdMap::GetDocumentId(incognito_subframe).ToString();

  // Load an extension in the regular profile without off-the-record access.
  static constexpr char kManifest[] = R"({
    "name": "Cookies Partition Key Isolation Test",
    "version": "1.0",
    "manifest_version": 3,
    "permissions": ["cookies"],
    "host_permissions": ["*://*/*"],
    "background": {"service_worker": "background.js"}
  })";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "// background");

  const Extension* extension =
      LoadExtension(test_dir.UnpackedPath(), {.allow_in_incognito = false});
  ASSERT_TRUE(extension);

  // Attempting to query the partition key for the off-the-record frame by
  // frameId from the regular profile extension must be rejected.
  {
    auto function = base::MakeRefCounted<CookiesGetPartitionKeyFunction>();
    function->set_extension(extension);
    std::string error = api_test_utils::RunFunctionAndReturnError(
        function.get(),
        base::StringPrintf(R"([{"frameId": %d}])", incognito_frame_id),
        profile(), api_test_utils::FunctionMode::kNone);
    EXPECT_EQ("Invalid `frameId`.", error);
  }

  // Attempting to query the partition key for the off-the-record frame by
  // documentId from the regular profile extension must be rejected.
  {
    auto function = base::MakeRefCounted<CookiesGetPartitionKeyFunction>();
    function->set_extension(extension);
    std::string error = api_test_utils::RunFunctionAndReturnError(
        function.get(),
        base::StringPrintf(R"([{"documentId": "%s"}])",
                           incognito_document_id.c_str()),
        profile(), api_test_utils::FunctionMode::kNone);
    EXPECT_EQ("Invalid `documentId`.", error);
  }

  // Also verify that an extension without host permissions receives the same
  // rejection error without any URL details.
  static constexpr char kRestrictedManifest[] = R"({
    "name": "Cookies Partition Key Restricted Test",
    "version": "1.0",
    "manifest_version": 3,
    "permissions": ["cookies"],
    "background": {"service_worker": "background.js"}
  })";

  TestExtensionDir restricted_test_dir;
  restricted_test_dir.WriteManifest(kRestrictedManifest);
  restricted_test_dir.WriteFile(FILE_PATH_LITERAL("background.js"),
                                "// background");

  const Extension* restricted_extension = LoadExtension(
      restricted_test_dir.UnpackedPath(), {.allow_in_incognito = false});
  ASSERT_TRUE(restricted_extension);

  {
    auto function = base::MakeRefCounted<CookiesGetPartitionKeyFunction>();
    function->set_extension(restricted_extension);
    std::string error = api_test_utils::RunFunctionAndReturnError(
        function.get(),
        base::StringPrintf(R"([{"frameId": %d}])", incognito_frame_id),
        profile(), api_test_utils::FunctionMode::kNone);
    EXPECT_EQ("Invalid `frameId`.", error);
  }

  {
    auto function = base::MakeRefCounted<CookiesGetPartitionKeyFunction>();
    function->set_extension(restricted_extension);
    std::string error = api_test_utils::RunFunctionAndReturnError(
        function.get(),
        base::StringPrintf(R"([{"documentId": "%s"}])",
                           incognito_document_id.c_str()),
        profile(), api_test_utils::FunctionMode::kNone);
    EXPECT_EQ("Invalid `documentId`.", error);
  }
}

IN_PROC_BROWSER_TEST_F(ExtensionApiTest, OTRReceiverMojoConnectionError) {
  // This test replays the scenario from crbug.com/472076020: an OTR profile
  // already exists when a mojo connection error triggers
  // MaybeStartListening(). The original bug was that MaybeStartListening()
  // would try to add an observation for the OTR profile again, even though
  // OnOffTheRecordProfileCreated() had already added it.
  //
  // Since the OTR-profile observation moved out of CookiesEventRouter into
  // ChromeBrowserContextLifetimeTracker (reached via
  // ExtensionsBrowserClient::GetBrowserContextLifetimeTracker()),
  // MaybeStartListening() no longer touches that observation at all on
  // reconnect, so this test can't exercise a double-add of it directly.
  // That invariant is instead guarded by the DCHECK in
  // ChromeBrowserContextLifetimeTracker::StartObserving(), which would catch
  // a future regression that reintroduces a call from the reconnect path
  // back into StartObserving(). This test's own assertions below only cover
  // that the mojo receiver itself recovers from the connection error.

  // First, install an extension with cookie permissions to trigger
  // CookiesEventRouter creation.
  static constexpr char kManifest[] = R"({
    "name": "Cookies API Test",
    "version": "1.0",
    "manifest_version": 3,
    "permissions": ["cookies"],
    "host_permissions": ["<all_urls>"],
    "background": {"service_worker": "background.js"}
  })";

  static constexpr char kBackgroundJs[] = R"(
    chrome.cookies.onChanged.addListener((changeInfo) => {
      // Listener to trigger CookiesEventRouter creation
    });
    chrome.test.sendMessage('listener_registered');
  )";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), kBackgroundJs);

  // Load the extension with a listener to ensure CookiesEventRouter is created.
  ExtensionTestMessageListener listener_registered("listener_registered");
  const Extension* extension = LoadExtension(
      test_dir.UnpackedPath(),
      {.allow_in_incognito = true, .wait_for_registration_stored = true});
  ASSERT_TRUE(extension);
  ASSERT_TRUE(listener_registered.WaitUntilSatisfied());

  // Get the CookiesAPI instance which owns the CookiesEventRouter.
  CookiesAPI* cookies_api = CookiesAPI::GetFactoryInstance()->Get(profile());
  ASSERT_TRUE(cookies_api);

  CookiesEventRouter* event_router =
      cookies_api->GetCookiesEventRouterForTesting();
  ASSERT_TRUE(event_router);

  // Create an OTR profile. This should trigger the tracker's
  // OnRelatedOffTheRecordBrowserContextCreated() notification, which starts
  // observing the OTR profile and binds the OTR mojo receiver.
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  mojo::Receiver<network::mojom::CookieChangeListener>& otr_receiver =
      event_router->otr_receiver_;
  ASSERT_TRUE(otr_profile);
  EXPECT_TRUE(otr_receiver.is_bound());

  // Simulate a mojo connection error and verify that the OTR receiver is
  // re-bound.
  event_router->OnConnectionError(&otr_receiver);
  EXPECT_TRUE(otr_receiver.is_bound());
}

class CookiesCrashApiTest : public ExtensionApiTest {
 public:
  void RunCrashTest(const char* background_js_format) {
    if (!content::IsOutOfProcessNetworkService()) {
      GTEST_SKIP()
          << "Can't crash the network service if it's running in-process!";
    }

    static constexpr char kManifest[] = R"({
      "name": "Cookies API Test",
      "version": "1.0",
      "manifest_version": 3,
      "permissions": ["cookies"],
      "host_permissions": ["*://example.com/*"],
      "background": {"service_worker": "background.js"}
    })";

    TestExtensionDir test_dir;
    test_dir.WriteManifest(kManifest);
    test_dir.WriteFile(FILE_PATH_LITERAL("background.js"),
                       background_js_format);

    ExtensionTestMessageListener ready_listener("ready",
                                                ReplyBehavior::kWillReply);
    ExtensionTestMessageListener api_called_listener("api_called");

    const Extension* extension = LoadExtension(test_dir.UnpackedPath());
    ASSERT_TRUE(extension);
    ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

    ready_listener.Reply("go");
    ASSERT_TRUE(api_called_listener.WaitUntilSatisfied());

    // Ensure the service worker is running before the crash.
    ASSERT_FALSE(ProcessManager::Get(profile())
                     ->GetServiceWorkersForExtension(extension->id())
                     .empty());

    SimulateNetworkServiceCrash();
    content::FlushNetworkServiceInstanceForTesting();

    // The test passes if no DCHECK is triggered by the call above, resulting in
    // ExtensionFunction destruction due to the mojo connection error. The
    // service worker gets terminated after the crash for some reason, so no
    // need to clean it up here.
    ASSERT_TRUE(ProcessManager::Get(profile())
                    ->GetServiceWorkersForExtension(extension->id())
                    .empty());
  }
};

// Test that crashing the network service while a cookies.get call is in
// progress does not trigger a DCHECK failure in the ExtensionFunction
// destructor. This is a regression test for crbug.com/391122178.
IN_PROC_BROWSER_TEST_F(CookiesCrashApiTest, CookiesGetNetworkServiceCrash) {
  RunCrashTest(R"(
    chrome.test.sendMessage('ready', () => {
      function callApi() {
        chrome.cookies.get({url: 'http://example.com', name: 'foo'}, (c) => {});
        setTimeout(callApi, 0);
      }
      callApi();
      chrome.test.sendMessage('api_called');
    });
  )");
}

// Test that crashing the network service while a cookies.getAll call is in
// progress does not trigger a DCHECK failure in the ExtensionFunction
// destructor. This is a regression test for crbug.com/391122178.
IN_PROC_BROWSER_TEST_F(CookiesCrashApiTest, CookiesGetAllNetworkServiceCrash) {
  RunCrashTest(R"(
    chrome.test.sendMessage('ready', () => {
      function callApi() {
        chrome.cookies.getAll({url: 'http://example.com'}, (c) => {});
        setTimeout(callApi, 0);
      }
      callApi();
      chrome.test.sendMessage('api_called');
    });
  )");
}

// Test that crashing the network service while a cookies.set call is in
// progress does not trigger a DCHECK failure in the ExtensionFunction
// destructor. This is a regression test for crbug.com/391122178.
IN_PROC_BROWSER_TEST_F(CookiesCrashApiTest, CookiesSetNetworkServiceCrash) {
  RunCrashTest(R"(
    chrome.test.sendMessage('ready', () => {
      function callApi() {
        chrome.cookies.set({url: 'http://example.com', name: 'f', value: 'v'}, (c) => {});
        setTimeout(callApi, 0);
      }
      callApi();
      chrome.test.sendMessage('api_called');
    });
  )");
}

// Test that crashing the network service while a cookies.remove call is in
// progress does not trigger a DCHECK failure in the ExtensionFunction
// destructor. This is a regression test for crbug.com/391122178.
IN_PROC_BROWSER_TEST_F(CookiesCrashApiTest, CookiesRemoveNetworkServiceCrash) {
  RunCrashTest(R"(
    chrome.test.sendMessage('ready', () => {
      function callApi() {
        chrome.cookies.remove({url: 'http://example.com', name: 'f'}, (c) => {});
        setTimeout(callApi, 0);
      }
      callApi();
      chrome.test.sendMessage('api_called');
    });
  )");
}

namespace {

[[nodiscard]] testing::AssertionResult SetCookie(Profile* profile,
                                                 const GURL& url) {
  const char* cookie_line = url.SchemeIsCryptographic()
                                ? "sid=secret; Path=/; Secure; HttpOnly"
                                : "http_sid=secret; Path=/; HttpOnly";
  std::unique_ptr<net::CanonicalCookie> cookie = net::CanonicalCookie::Create(
      url, cookie_line, base::Time::Now(),
      /*server_time=*/std::nullopt, /*cookie_partition_key=*/std::nullopt,
      net::CookieSourceType::kOther, /*status=*/nullptr);
  if (!cookie) {
    return testing::AssertionFailure() << "Failed to create cookie for " << url;
  }
  base::test::TestFuture<net::CookieAccessResult> future;
  profile->GetDefaultStoragePartition()
      ->GetCookieManagerForBrowserProcess()
      ->SetCanonicalCookie(*cookie, url, net::CookieOptions::MakeAllInclusive(),
                           future.GetCallback());
  net::CookieAccessResult result = future.Take();
  if (!result.status.IsInclude()) {
    return testing::AssertionFailure()
           << "Failed to set cookie for " << url << ": "
           << result.status.GetDebugString();
  }
  return testing::AssertionSuccess();
}

void WriteCookiesListenerExtension(TestExtensionDir& dir,
                                   std::string_view key = {}) {
  static constexpr char kBackgroundJs[] = R"(
    chrome.cookies.onChanged.addListener((changeInfo) => {
      chrome.test.sendMessage('changed:' + changeInfo.cookie.domain);
    });
    chrome.test.sendMessage('ready');
  )";

  base::DictValue manifest =
      base::DictValue()
          .Set("name", "Cookies listener test")
          .Set("version", "1.0")
          .Set("manifest_version", 3)
          .Set("permissions", base::ListValue().Append("cookies"))
          .Set("host_permissions", base::ListValue().Append("<all_urls>"))
          .Set("background",
               base::DictValue().Set("service_worker", "background.js"));
  if (!key.empty()) {
    manifest.Set("key", key);
  }

  dir.WriteManifest(manifest);
  dir.WriteFile(FILE_PATH_LITERAL("background.js"), kBackgroundJs);
}

}  // namespace

using CookiesPolicyApiTest = ExtensionApiTestWithManagementPolicy;

// Tests that cookies.onChanged is not dispatched for hosts blocked by the
// ExtensionSettings `runtime_blocked_hosts` policy. The cookies API functions
// already reject such hosts. Regression test for https://crbug.com/517094892.
IN_PROC_BROWSER_TEST_F(CookiesPolicyApiTest,
                       OnChangedRespectsPolicyBlockedHosts) {
  {
    ExtensionManagementPolicyUpdater pref(&policy_provider_);
    pref.AddPolicyBlockedHost("*", "*://blocked.example");
  }

  TestExtensionDir test_dir;
  WriteCookiesListenerExtension(test_dir);

  ExtensionTestMessageListener ready_listener("ready");
  ASSERT_TRUE(LoadExtension(test_dir.UnpackedPath()));
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  ExtensionTestMessageListener blocked_listener("changed:blocked.example");
  ExtensionTestMessageListener allowed_listener("changed:allowed.example");

  // Cookie changes reach the extension in the order they happen, so once the
  // event for the allowed host has arrived, the event for the blocked host
  // would have arrived too if it had leaked.
  ASSERT_TRUE(SetCookie(profile(), GURL("http://blocked.example/")));
  ASSERT_TRUE(SetCookie(profile(), GURL("http://allowed.example/")));

  EXPECT_TRUE(allowed_listener.WaitUntilSatisfied());
  EXPECT_FALSE(blocked_listener.was_satisfied());
}

class CookiesRestrictedUrlApiTest : public ExtensionApiTest {
 protected:
  [[nodiscard]] testing::AssertionResult SetCookie(const GURL& url) {
    return extensions::SetCookie(profile(), url);
  }
};

// Tests that cookies.onChanged is not dispatched to ordinary extensions for
// restricted URLs such as Chrome Web Store domains. Regression test for
// https://crbug.com/594993770.
IN_PROC_BROWSER_TEST_F(CookiesRestrictedUrlApiTest,
                       OnChangedBlockedForRestrictedUrls) {
  TestExtensionDir test_dir;
  WriteCookiesListenerExtension(test_dir);

  ExtensionTestMessageListener ready_listener("ready");
  ASSERT_TRUE(LoadExtension(test_dir.UnpackedPath()));
  {
    SCOPED_TRACE("Waiting for extension to become ready");
    ASSERT_TRUE(ready_listener.WaitUntilSatisfied());
  }

  ExtensionTestMessageListener webstore_listener(
      "changed:chromewebstore.google.com");
  ExtensionTestMessageListener legacy_webstore_listener(
      "changed:chrome.google.com");
  ExtensionTestMessageListener subdomain_listener(
      "changed:sub.chrome.google.com");
  ExtensionTestMessageListener http_webstore_listener(
      "changed:sub.chromewebstore.google.com");
  ExtensionTestMessageListener allowed_listener("changed:allowed.example");

  // Cookie changes reach the extension in the order they happen, so once the
  // event for the allowed host has arrived, any leaked restricted-URL event
  // would have arrived too.
  ASSERT_TRUE(SetCookie(GURL("https://chromewebstore.google.com/")));
  ASSERT_TRUE(SetCookie(GURL("https://chrome.google.com/")));
  ASSERT_TRUE(SetCookie(GURL("https://sub.chrome.google.com/")));
  ASSERT_TRUE(SetCookie(GURL("http://sub.chromewebstore.google.com/")));
  ASSERT_TRUE(SetCookie(GURL("https://allowed.example/")));

  // Wait for the allowed host event first so any earlier leaked events have had
  // a chance to arrive before asserting they were not received.
  {
    SCOPED_TRACE("Waiting for allowed.example cookie change event");
    EXPECT_TRUE(allowed_listener.WaitUntilSatisfied());
  }
  EXPECT_FALSE(webstore_listener.was_satisfied());
  EXPECT_FALSE(legacy_webstore_listener.was_satisfied());
  EXPECT_FALSE(subdomain_listener.was_satisfied());
  EXPECT_FALSE(http_webstore_listener.was_satisfied());
}

// Tests that component extensions continue to receive cookies.onChanged for
// restricted webstore domains.
IN_PROC_BROWSER_TEST_F(CookiesRestrictedUrlApiTest,
                       OnChangedAllowedForComponentExtension) {
  // ComponentLoader::Add() requires a non-empty extension ID derived from a
  // manifest "key".
  std::string key;
  ASSERT_TRUE(Extension::ProducePEM("cookies_component_extension", &key));

  TestExtensionDir test_dir;
  WriteCookiesListenerExtension(test_dir, key);

  ExtensionTestMessageListener ready_listener("ready");
  const Extension* extension =
      LoadExtensionAsComponent(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  EXPECT_EQ(mojom::ManifestLocation::kComponent, extension->location());
  {
    SCOPED_TRACE("Waiting for component extension to become ready");
    ASSERT_TRUE(ready_listener.WaitUntilSatisfied());
  }

  ExtensionTestMessageListener webstore_listener(
      "changed:chromewebstore.google.com");
  ExtensionTestMessageListener legacy_webstore_listener(
      "changed:chrome.google.com");

  ASSERT_TRUE(SetCookie(GURL("https://chromewebstore.google.com/")));
  ASSERT_TRUE(SetCookie(GURL("https://chrome.google.com/")));

  {
    SCOPED_TRACE("Waiting for chromewebstore.google.com cookie change event");
    EXPECT_TRUE(webstore_listener.WaitUntilSatisfied());
  }
  {
    SCOPED_TRACE("Waiting for chrome.google.com cookie change event");
    EXPECT_TRUE(legacy_webstore_listener.WaitUntilSatisfied());
  }
}

}  // namespace extensions
