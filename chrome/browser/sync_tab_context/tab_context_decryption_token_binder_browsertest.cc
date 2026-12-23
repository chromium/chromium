// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sync_tab_context/tab_context_decryption_token_binder.h"

#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/tab_context_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/fake_tab_context_sync_service.h"
#include "components/sync_tab_context/http_rpc_constants.h"
#include "components/sync_tab_context/tab_context_sync_service.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_mock_cert_verifier.h"
#include "content/public/test/prerender_test_util.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/origin.h"

namespace {

constexpr char kMismatchGaiaId[] = "987654321";

void ExpectBinderDropsReceiver(content::RenderFrameHost* rfh) {
  mojo::AssociatedRemote<chrome::mojom::TabContextDecryptionTokenExtension>
      remote;
  auto receiver = remote.BindNewEndpointAndPassDedicatedReceiver();
  base::test::TestFuture<void> disconnected;
  remote.set_disconnect_handler(disconnected.GetCallback());
  sync_tab_context::BindTabContextDecryptionTokenExtension(std::move(receiver),
                                                           rfh);
  EXPECT_TRUE(disconnected.Wait());
  EXPECT_FALSE(remote.is_connected());
}

class TabContextDecryptionTokenBinderBrowserTest : public InProcessBrowserTest {
 public:
  TabContextDecryptionTokenBinderBrowserTest() = default;

  void SetUp() override {
    https_server_.SetCertHostnames({"chromestorage.goog", "example.com"});
    net::test_server::RegisterDefaultHandlers(&https_server_);
    ASSERT_TRUE(https_server_.InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    mock_cert_verifier_.SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(
        sync_tab_context::kTabContextAllowedOriginSwitch,
        https_server_.GetURL("chromestorage.goog", "/").spec());
    if (IsolateAllowedOrigin()) {
      command_line->AppendSwitchASCII(
          switches::kIsolateOrigins,
          https_server_.GetURL("chromestorage.goog", "/").spec());
    } else {
      command_line->RemoveSwitch(switches::kSitePerProcess);
      command_line->AppendSwitch(switches::kDisableSiteIsolation);
    }
  }

  virtual bool IsolateAllowedOrigin() const { return true; }

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    mock_cert_verifier_.SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &TabContextDecryptionTokenBinderBrowserTest::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    TabContextSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              sync_tab_context::FakeTabContextSyncService>();
        }));
  }

  void TearDownInProcessBrowserTestFixture() override {
    mock_cert_verifier_.TearDownInProcessBrowserTestFixture();
    InProcessBrowserTest::TearDownInProcessBrowserTestFixture();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    mock_cert_verifier_.mock_cert_verifier()->set_default_result(net::OK);
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_.ServeFilesFromSourceDirectory("chrome/test/data");
    https_server_.StartAcceptingConnections();

    // Sign in primary account with fake GAIA ID.
    signin::IdentityManager* const identity_manager =
        IdentityManagerFactory::GetForProfile(GetProfile());
    const AccountInfo account_info = signin::MakePrimaryAccountAvailable(
        identity_manager, "user@gmail.com", signin::ConsentLevel::kSignin);
    primary_gaia_id_ = account_info.GetGaiaId().ToString();
  }

 protected:
  sync_tab_context::FakeTabContextSyncService* GetService() {
    return static_cast<sync_tab_context::FakeTabContextSyncService*>(
        TabContextSyncServiceFactory::GetForProfile(GetProfile()));
  }

  content::WebContents* GetActiveWebContents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  void ExpectRemoteServesValidToken(
      mojo::AssociatedRemote<chrome::mojom::TabContextDecryptionTokenExtension>&
          remote,
      const sync_tab_context::ContainerId& container_id) {
    base::test::TestFuture<const std::optional<std::vector<uint8_t>>&> future;
    remote->GetContainerDecryptionToken(primary_gaia_id_, container_id.value(),
                                        future.GetCallback());
    ASSERT_TRUE(future.Get().has_value());
    const std::string token(future.Get()->begin(), future.Get()->end());
    EXPECT_TRUE(GetService()->IsValidToken(container_id, token));
  }

  bool IsApiDefined(content::WebContents* web_contents) {
    return content::EvalJs(web_contents,
                           "chrome.getContainerDecryptionToken !== undefined")
        .ExtractBool();
  }

  int GetContainerDecryptionTokenByteLength(content::WebContents* web_contents,
                                            const std::string& gaia_id,
                                            const std::string& container_id) {
    const std::string script = base::StringPrintf(
        R"(
        new Promise((resolve) => {
          chrome.getContainerDecryptionToken((buffer) => {
            resolve(buffer ? buffer.byteLength : -1);
          }, "%s", "%s");
        });
    )",
        gaia_id.c_str(), container_id.c_str());
    return content::EvalJs(web_contents, script).ExtractInt();
  }

  std::string GetContainerDecryptionTokenString(
      content::WebContents* web_contents,
      const std::string& gaia_id,
      const std::string& container_id) {
    const std::string script = base::StringPrintf(
        R"(
        new Promise((resolve) => {
          chrome.getContainerDecryptionToken((buffer) => {
            if (!buffer) {
              resolve(null);
              return;
            }
            const bytes = new Uint8Array(buffer);
            const decoder = new TextDecoder();
            resolve(decoder.decode(bytes));
          }, "%s", "%s");
        });
    )",
        gaia_id.c_str(), container_id.c_str());
    return content::EvalJs(web_contents, script).ExtractString();
  }

  base::test::ScopedFeatureList feature_list_{syncer::kSyncEncryptedTabContext};
  base::CallbackListSubscription create_services_subscription_;
  std::string primary_gaia_id_;
  content::ContentMockCertVerifier mock_cert_verifier_;
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       ShouldNotExposeApiOnDisallowedOrigin) {
  const GURL url = https_server_.GetURL("example.com", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  EXPECT_FALSE(IsApiDefined(GetActiveWebContents()));
}

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       ShouldExposeApiOnAllowedOrigin) {
  const GURL url = https_server_.GetURL("chromestorage.goog", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  EXPECT_TRUE(IsApiDefined(GetActiveWebContents()));
}

// Regression test for crbug.com/597111853: verify that installing
// `chrome.getContainerDecryptionToken` during
// `TabContextDecryptionTokenExtension::Install()` does not resolve or mutate a
// child frame named `chrome`, which could synchronously run page script, detach
// the frame, and destroy the extension while on the stack.
IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       ShouldNotRunScriptDuringInstall) {
  const GURL url = https_server_.GetURL("chromestorage.goog", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  ASSERT_TRUE(IsApiDefined(GetActiveWebContents()));

  constexpr char kScript[] = R"(
    (async () => {
      let callbackCalls = 0;

      const target = document.createElement('iframe');
      target.setAttribute('sandbox', 'allow-same-origin');
      target.srcdoc =
          '<iframe srcdoc="<iframe name=below></iframe>"></iframe>';
      await new Promise(r => {
        target.onload = r;
        document.body.appendChild(target);
      });

      const child = window.open('', 'below').parent;
      child.name = 'chrome';
      Object.defineProperty(child, 'getContainerDecryptionToken', {
        configurable: true,
        set() {
          callbackCalls++;
          target.remove();
        },
      });

      // Trigger lazy main-world initialization of `target`.
      const win = target.contentWindow;
      const installed =
          Boolean(Object.getOwnPropertyDescriptor(win, 'chrome')) &&
          win.chrome !== child &&
          typeof win.chrome.getContainerDecryptionToken === 'function';
      target.remove();

      if (!installed) {
        throw new Error(
            'chrome.getContainerDecryptionToken was not installed on own ' +
            'window.chrome property');
      }

      return callbackCalls;
    })()
  )";

  EXPECT_EQ(0, content::EvalJs(GetActiveWebContents(), kScript));
}

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       ShouldReturnNullOnGaiaIdMismatch) {
  const GURL url = https_server_.GetURL("chromestorage.goog", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  const sync_tab_context::ContainerId container_id =
      CHECK_DEREF(GetService()->CreateContainer());

  EXPECT_EQ(-1, GetContainerDecryptionTokenByteLength(
                    GetActiveWebContents(), kMismatchGaiaId,
                    container_id.value().AsLowercaseString()));
}

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       ShouldReturnTokenWhenAvailable) {
  const GURL url = https_server_.GetURL("chromestorage.goog", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  const sync_tab_context::ContainerId container_id =
      CHECK_DEREF(GetService()->CreateContainer());

  EXPECT_TRUE(GetService()->IsValidToken(
      container_id, GetContainerDecryptionTokenString(
                        GetActiveWebContents(), primary_gaia_id_,
                        container_id.value().AsLowercaseString())));
}

#if !BUILDFLAG(IS_CHROMEOS)
// Clearing the primary account is not supported on ChromeOS.
IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       ShouldReturnNullOnEmptyGaiaIdWhenSignedOut) {
  signin::IdentityManager* const identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile());
  signin::ClearPrimaryAccount(identity_manager);
  ASSERT_TRUE(
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .gaia.empty());

  const GURL url = https_server_.GetURL("chromestorage.goog", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  const sync_tab_context::ContainerId container_id =
      CHECK_DEREF(GetService()->CreateContainer());

  EXPECT_EQ(-1, GetContainerDecryptionTokenByteLength(
                    GetActiveWebContents(), /*gaia_id=*/"",
                    container_id.value().AsLowercaseString()));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       BinderDropsReceiverOnDisallowedOrigin) {
  const GURL url = https_server_.GetURL("example.com", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  ExpectBinderDropsReceiver(GetActiveWebContents()->GetPrimaryMainFrame());
}

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       BinderDropsReceiverOnErrorDocument) {
  const GURL url = https_server_.GetURL("chromestorage.goog", "/close-socket");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::RenderFrameHost* const rfh =
      GetActiveWebContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh->IsErrorDocument());

  ExpectBinderDropsReceiver(rfh);
}

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       BinderBindsAndServesTokenOnAllowedOrigin) {
  const GURL url = https_server_.GetURL("chromestorage.goog", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  const sync_tab_context::ContainerId container_id =
      CHECK_DEREF(GetService()->CreateContainer());

  mojo::AssociatedRemote<chrome::mojom::TabContextDecryptionTokenExtension>
      remote;
  sync_tab_context::BindTabContextDecryptionTokenExtension(
      remote.BindNewEndpointAndPassDedicatedReceiver(),
      GetActiveWebContents()->GetPrimaryMainFrame());

  ExpectRemoteServesValidToken(remote, container_id);
}

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       BinderReplacesExistingReceiverOnRebind) {
  const GURL url = https_server_.GetURL("chromestorage.goog", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::RenderFrameHost* const rfh =
      GetActiveWebContents()->GetPrimaryMainFrame();
  const sync_tab_context::ContainerId container_id =
      CHECK_DEREF(GetService()->CreateContainer());

  mojo::AssociatedRemote<chrome::mojom::TabContextDecryptionTokenExtension>
      first_remote;
  auto first_receiver = first_remote.BindNewEndpointAndPassDedicatedReceiver();
  base::test::TestFuture<void> first_disconnected;
  first_remote.set_disconnect_handler(first_disconnected.GetCallback());
  sync_tab_context::BindTabContextDecryptionTokenExtension(
      std::move(first_receiver), rfh);

  // Verify the initial receiver is actively bound before replacing it.
  ExpectRemoteServesValidToken(first_remote, container_id);

  mojo::AssociatedRemote<chrome::mojom::TabContextDecryptionTokenExtension>
      second_remote;
  sync_tab_context::BindTabContextDecryptionTokenExtension(
      second_remote.BindNewEndpointAndPassDedicatedReceiver(), rfh);

  EXPECT_TRUE(first_disconnected.Wait());
  EXPECT_FALSE(first_remote.is_connected());

  ExpectRemoteServesValidToken(second_remote, container_id);
}

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       BinderDropsReceiverOnGuest) {
  const GURL url = https_server_.GetURL("chromestorage.goog", "/empty.html");
  const content::StoragePartitionConfig guest_config =
      content::StoragePartitionConfig::Create(GetProfile(), "test_partition",
                                              "guest_partition",
                                              /*in_memory=*/true);
  scoped_refptr<content::SiteInstance> guest_instance =
      content::SiteInstance::CreateForGuest(GetProfile(), guest_config);
  std::unique_ptr<content::WebContents> guest_contents =
      content::WebContents::Create(content::WebContents::CreateParams(
          GetProfile(), std::move(guest_instance)));
  ASSERT_TRUE(content::NavigateToURL(guest_contents.get(), url));

  content::RenderFrameHost* const rfh = guest_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh->IsActive());
  ASSERT_TRUE(rfh->IsRenderFrameLive());
  ASSERT_FALSE(rfh->IsErrorDocument());
  ASSERT_EQ(rfh->GetLastCommittedOrigin(), url::Origin::Create(url));
  ASSERT_TRUE(rfh->GetSiteInstance()->RequiresDedicatedProcess());
  ASSERT_EQ(rfh->GetSiteInstance()->GetSecurityPrincipal().GetHost(),
            "chromestorage.goog");
  ASSERT_TRUE(rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());

  ExpectBinderDropsReceiver(rfh);
}

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderBrowserTest,
                       BinderDropsReceiverOnCrashedRenderFrame) {
  const GURL url = https_server_.GetURL("chromestorage.goog", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::RenderFrameHost* const rfh =
      GetActiveWebContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh->IsActive());
  ASSERT_TRUE(rfh->IsRenderFrameLive());
  ASSERT_EQ(rfh->GetLastCommittedOrigin(), url::Origin::Create(url));

  content::RenderProcessHostWatcher crash_observer(
      rfh->GetProcess(),
      content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  ASSERT_TRUE(rfh->GetProcess()->Shutdown(content::RESULT_CODE_KILLED));
  crash_observer.Wait();

  ASSERT_TRUE(rfh->IsActive());
  ASSERT_FALSE(rfh->IsRenderFrameLive());

  ExpectBinderDropsReceiver(rfh);
}

class TabContextDecryptionTokenBinderUnisolatedBrowserTest
    : public TabContextDecryptionTokenBinderBrowserTest {
 protected:
  bool IsolateAllowedOrigin() const override { return false; }
};

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderUnisolatedBrowserTest,
                       BinderDropsReceiverWithoutDedicatedProcess) {
  const GURL url = https_server_.GetURL("chromestorage.goog", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::RenderFrameHost* const rfh =
      GetActiveWebContents()->GetPrimaryMainFrame();
  ASSERT_FALSE(rfh->GetSiteInstance()->RequiresDedicatedProcess());

  ExpectBinderDropsReceiver(rfh);
}

class TabContextDecryptionTokenBinderPrerenderBrowserTest
    : public TabContextDecryptionTokenBinderBrowserTest {
 public:
  TabContextDecryptionTokenBinderPrerenderBrowserTest()
      : prerender_helper_(base::BindRepeating(
            &TabContextDecryptionTokenBinderPrerenderBrowserTest::
                GetActiveWebContents,
            base::Unretained(this))) {}

  void SetUp() override {
    prerender_helper_.RegisterServerRequestMonitor(&https_server_);
    TabContextDecryptionTokenBinderBrowserTest::SetUp();
  }

 protected:
  content::test::PrerenderTestHelper prerender_helper_;
};

IN_PROC_BROWSER_TEST_F(TabContextDecryptionTokenBinderPrerenderBrowserTest,
                       BinderDropsReceiverOnNonPrimaryPrerenderPage) {
  const GURL initial_url =
      https_server_.GetURL("chromestorage.goog", "/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initial_url));

  const GURL prerender_url =
      https_server_.GetURL("chromestorage.goog", "/empty.html?prerender");
  const content::PrerenderHostId host_id =
      prerender_helper_.AddPrerender(prerender_url);
  content::RenderFrameHost* const prerender_rfh =
      prerender_helper_.GetPrerenderedMainFrameHost(host_id);
  ASSERT_TRUE(prerender_rfh);
  ASSERT_TRUE(prerender_rfh->IsRenderFrameLive());
  ASSERT_FALSE(prerender_rfh->IsErrorDocument());
  ASSERT_EQ(prerender_rfh->GetLastCommittedOrigin(),
            url::Origin::Create(prerender_url));
  ASSERT_TRUE(prerender_rfh->GetSiteInstance()->RequiresDedicatedProcess());
  ASSERT_FALSE(prerender_rfh->GetPage().IsPrimary());

  ExpectBinderDropsReceiver(prerender_rfh);

  // Activating the prerendered page promotes it to primary and allows binding.
  prerender_helper_.NavigatePrimaryPage(prerender_url);
  ASSERT_EQ(GetActiveWebContents()->GetPrimaryMainFrame(), prerender_rfh);
  ASSERT_TRUE(prerender_rfh->GetPage().IsPrimary());

  const sync_tab_context::ContainerId container_id =
      CHECK_DEREF(GetService()->CreateContainer());
  mojo::AssociatedRemote<chrome::mojom::TabContextDecryptionTokenExtension>
      remote;
  sync_tab_context::BindTabContextDecryptionTokenExtension(
      remote.BindNewEndpointAndPassDedicatedReceiver(), prerender_rfh);
  ExpectRemoteServesValidToken(remote, container_id);
}

}  // namespace
