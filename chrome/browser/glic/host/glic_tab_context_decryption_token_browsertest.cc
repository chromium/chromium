// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/tab_context_sync_service_factory.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/fake_tab_context_sync_service.h"
#include "components/sync_tab_context/http_rpc_constants.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace glic {
namespace {

constexpr char kMismatchGaiaId[] = "987654321";

class GlicTabContextDecryptionTokenBrowserTest : public GlicBrowserTest {
 public:
  GlicTabContextDecryptionTokenBrowserTest() {
    embedded_https_test_server().SetCertHostnames(
        {"127.0.0.1", "localhost", "chromestorage.goog", "example.com"});
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    GlicBrowserTest::SetUpBrowserContextKeyedServices(context);
    TabContextSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              sync_tab_context::FakeTabContextSyncService>();
        }));
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBrowserTest::SetUpCommandLine(command_line);
    const std::string allowed_origin =
        embedded_https_test_server().GetURL("chromestorage.goog", "/").spec();
    command_line->AppendSwitchASCII(
        sync_tab_context::kTabContextAllowedOriginSwitch, allowed_origin);
    command_line->AppendSwitchASCII(switches::kIsolateOrigins,
                                    "https://chromestorage.goog");
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
  }

 protected:
  sync_tab_context::FakeTabContextSyncService* GetSyncService() {
    return static_cast<sync_tab_context::FakeTabContextSyncService*>(
        TabContextSyncServiceFactory::GetForProfile(GetProfile()));
  }

  std::string GetPrimaryGaiaId() {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(GetProfile());
    CHECK(identity_manager);
    return identity_manager
        ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
        .gaia.ToString();
  }

  content::RenderFrameHost* AppendIframeAndWait(
      content::WebContents* guest_contents,
      const GURL& iframe_url) {
    EXPECT_TRUE(
        content::ExecJs(guest_contents, content::JsReplace(R"(
      new Promise((resolve) => {
        const f = document.createElement('iframe');
        f.src = $1;
        f.onload = () => resolve(true);
        document.body.appendChild(f);
      })
    )",
                                                           iframe_url)));
    return content::ChildFrameAt(guest_contents->GetPrimaryMainFrame(), 0);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      syncer::kSyncEncryptedTabContext};
};

IN_PROC_BROWSER_TEST_F(GlicTabContextDecryptionTokenBrowserTest,
                       AllowedOriginSubframeReceivesToken) {
  ASSERT_TRUE(GlicKeyedService::IsNoWebviewEnabled(GetProfile()));
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);

  const GURL iframe_url =
      embedded_https_test_server().GetURL("chromestorage.goog", "/empty.html");
  content::RenderFrameHost* subframe =
      AppendIframeAndWait(guest_contents, iframe_url);
  ASSERT_TRUE(subframe);
  ASSERT_EQ(url::Origin::Create(iframe_url),
            subframe->GetLastCommittedOrigin());
  ASSERT_FALSE(subframe->GetSiteInstance()->GetSecurityPrincipal().IsGuest());

  EXPECT_TRUE(content::EvalJs(
                  subframe, "chrome.getContainerDecryptionToken !== undefined")
                  .ExtractBool());

  const std::string primary_gaia_id = GetPrimaryGaiaId();
  ASSERT_FALSE(primary_gaia_id.empty());

  const sync_tab_context::ContainerId container_id =
      CHECK_DEREF(GetSyncService()->CreateContainer());
  const std::string script = base::StringPrintf(
      R"(
      new Promise((resolve) => {
        chrome.getContainerDecryptionToken((buffer) => {
          if (!buffer) {
            resolve('');
            return;
          }
          resolve(new TextDecoder().decode(new Uint8Array(buffer)));
        }, "%s", "%s");
      });
  )",
      primary_gaia_id.c_str(),
      container_id.value().AsLowercaseString().c_str());

  const std::string token = content::EvalJs(subframe, script).ExtractString();
  EXPECT_TRUE(GetSyncService()->IsValidToken(container_id, token));
}

IN_PROC_BROWSER_TEST_F(GlicTabContextDecryptionTokenBrowserTest,
                       DisallowedOriginSubframeDoesNotExposeApi) {
  ASSERT_TRUE(GlicKeyedService::IsNoWebviewEnabled(GetProfile()));
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);

  EXPECT_FALSE(
      content::EvalJs(guest_contents,
                      "!!(window.chrome && chrome.getContainerDecryptionToken)")
          .ExtractBool());

  const GURL iframe_url =
      embedded_https_test_server().GetURL("example.com", "/empty.html");
  content::RenderFrameHost* subframe =
      AppendIframeAndWait(guest_contents, iframe_url);
  ASSERT_TRUE(subframe);
  ASSERT_EQ(url::Origin::Create(iframe_url),
            subframe->GetLastCommittedOrigin());

  EXPECT_FALSE(content::EvalJs(
                   subframe, "chrome.getContainerDecryptionToken !== undefined")
                   .ExtractBool());
}

IN_PROC_BROWSER_TEST_F(GlicTabContextDecryptionTokenBrowserTest,
                       GaiaIdMismatchReturnsNull) {
  ASSERT_TRUE(GlicKeyedService::IsNoWebviewEnabled(GetProfile()));
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);

  const GURL iframe_url =
      embedded_https_test_server().GetURL("chromestorage.goog", "/empty.html");
  content::RenderFrameHost* subframe =
      AppendIframeAndWait(guest_contents, iframe_url);
  ASSERT_TRUE(subframe);
  ASSERT_EQ(url::Origin::Create(iframe_url),
            subframe->GetLastCommittedOrigin());

  const sync_tab_context::ContainerId container_id =
      CHECK_DEREF(GetSyncService()->CreateContainer());
  const std::string script = base::StringPrintf(
      R"(
      new Promise((resolve) => {
        chrome.getContainerDecryptionToken((buffer) => {
          resolve(buffer ? buffer.byteLength : -1);
        }, "%s", "%s");
      });
  )",
      kMismatchGaiaId, container_id.value().AsLowercaseString().c_str());

  EXPECT_EQ(-1, content::EvalJs(subframe, script).ExtractInt());
}

}  // namespace
}  // namespace glic
