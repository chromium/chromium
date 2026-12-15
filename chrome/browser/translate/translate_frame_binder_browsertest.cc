// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/translate/translate_frame_binder.h"

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/translate/translate_test_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/translate/content/browser/content_record_page_language.h"
#include "components/translate/content/common/translate.mojom.h"
#include "components/translate/core/browser/language_state.h"
#include "components/translate/core/browser/translate_driver.h"
#include "components/translate/core/common/language_detection_details.h"
#include "components/translate/core/common/translate_errors.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/render_frame_host_test_support.h"
#include "content/public/test/test_utils.h"
#include "mojo/public/cpp/bindings/binder_map.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "pdf/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace translate {

namespace {

class TestTranslateDriverBindingContentBrowserClient
    : public ChromeContentBrowserClient {
 public:
  TestTranslateDriverBindingContentBrowserClient() = default;
  ~TestTranslateDriverBindingContentBrowserClient() override = default;

  void RegisterBrowserInterfaceBindersForFrame(
      content::RenderFrameHost* render_frame_host,
      mojo::BinderMapWithContext<content::RenderFrameHost*>* map) override {
    ChromeContentBrowserClient::RegisterBrowserInterfaceBindersForFrame(
        render_frame_host, map);
    // Override binding for translate::mojom::ContentTranslateDriver.
    map->Add<translate::mojom::ContentTranslateDriver>(base::BindRepeating(
        &TestTranslateDriverBindingContentBrowserClient::BindTest,
        weak_factory_.GetWeakPtr()));
  }

  void BindTest(content::RenderFrameHost* render_frame_host,
                mojo::PendingReceiver<translate::mojom::ContentTranslateDriver>
                    receiver) {
    // It should be called on the active page.
    ASSERT_EQ(render_frame_host->GetLifecycleState(),
              content::RenderFrameHost::LifecycleState::kActive);

    translate::BindContentTranslateDriver(render_frame_host,
                                          std::move(receiver));

    // Check if |render_frame_host| is a primary main frame again here even
    // though BindContentTranslateDriver method already checks it, since it's
    // difficult to know if the method succeeds to bind the given receiver.
    if (render_frame_host->IsInPrimaryMainFrame())
      render_frame_binding_map_[render_frame_host] = true;

    if (quit_on_binding_)
      std::move(quit_on_binding_).Run();
  }

  bool WaitForBinding(content::RenderFrameHost* render_frame_host,
                      base::OnceClosure callback) {
    if (IsBound(render_frame_host))
      return false;
    quit_on_binding_ = std::move(callback);
    return true;
  }

  bool IsBound(content::RenderFrameHost* render_frame_host) {
    return render_frame_binding_map_[render_frame_host];
  }

 private:
  base::OnceClosure quit_on_binding_;
  std::map<raw_ptr<content::RenderFrameHost>, bool> render_frame_binding_map_;
  base::WeakPtrFactory<TestTranslateDriverBindingContentBrowserClient>
      weak_factory_{this};
};

class StubTranslateAgent : public translate::mojom::TranslateAgent {
 public:
  StubTranslateAgent() = default;
  ~StubTranslateAgent() override = default;

  mojo::PendingRemote<translate::mojom::TranslateAgent> BindNewPipe() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }

  void TranslateFrame(const std::string& translate_script,
                      const std::string& source_lang,
                      const std::string& target_lang,
                      TranslateFrameCallback callback) override {
    std::move(callback).Run(/*cancelled=*/false, source_lang, target_lang,
                            translate::TranslateErrors::NONE);
  }

  void RevertTranslation() override {}

#if BUILDFLAG(ENABLE_PDF)
  void PdfPageCaptured(const std::u16string& contents,
                       const std::string& pdf_lang,
                       const GURL& url) override {}
#endif

 private:
  mojo::Receiver<translate::mojom::TranslateAgent> receiver_{this};
};

class TestLanguageDetectionObserver
    : public TranslateDriver::LanguageDetectionObserver {
 public:
  void OnLanguageDetermined(const LanguageDetectionDetails& details) override {
    observed_languages_.push_back(details.adopted_language);
  }

  const std::vector<std::string>& observed_languages() const {
    return observed_languages_;
  }

 private:
  std::vector<std::string> observed_languages_;
};

}  // namespace

class TranslateFrameBinderBrowserTest : public InProcessBrowserTest {
 public:
  TranslateFrameBinderBrowserTest() = default;
  ~TranslateFrameBinderBrowserTest() override = default;

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(test_server_handle_ =
                    embedded_test_server()->StartAndReturnHandle());
  }

  content::WebContents* web_contents() const {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

 private:
  net::test_server::EmbeddedTestServerHandle test_server_handle_;
};

// Verifies that a late RegisterPage IPC arriving over a receiver bound to a
// pending-deletion RenderFrameHost is ignored without terminating the renderer
// or overwriting the active page's LanguageState, NavigationEntry language, or
// LanguageDetectionObservers.
IN_PROC_BROWSER_TEST_F(TranslateFrameBinderBrowserTest,
                       PendingDeletionFrameRegisterPageIgnored) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);

  const GURL kUrlA = embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL kUrlB = embedded_test_server()->GetURL("b.test", "/title2.html");

  std::unique_ptr<TranslateWaiter> initial_language_waiter =
      CreateTranslateWaiter(web_contents(),
                            TranslateWaiter::WaitEvent::kLanguageDetermined);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kUrlA));
  initial_language_waiter->Wait();

  content::RenderFrameHostWrapper rfh_a(web_contents()->GetPrimaryMainFrame());
  mojo::Remote<translate::mojom::ContentTranslateDriver> stale_driver_remote;
  translate::BindContentTranslateDriver(
      rfh_a.get(), stale_driver_remote.BindNewPipeAndPassReceiver());

  content::LeaveInPendingDeletionState(rfh_a.get());

  std::unique_ptr<TranslateWaiter> next_language_waiter = CreateTranslateWaiter(
      web_contents(), TranslateWaiter::WaitEvent::kLanguageDetermined);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kUrlB));
  next_language_waiter->Wait();

  ASSERT_FALSE(rfh_a.IsDestroyed());
  ASSERT_EQ(rfh_a->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kPendingDeletion);
  ASSERT_FALSE(rfh_a->IsActive());
  ASSERT_NE(rfh_a.get(), web_contents()->GetPrimaryMainFrame());

  ChromeTranslateClient* const translate_client =
      ChromeTranslateClient::FromWebContents(web_contents());
  ASSERT_NE(translate_client, nullptr);

  TestLanguageDetectionObserver language_observer;
  base::ScopedObservation<TranslateDriver,
                          TranslateDriver::LanguageDetectionObserver>
      observation(&language_observer);
  observation.Observe(translate_client->GetTranslateDriver());

  // 1. Registering from the active primary main frame updates state normally.
  mojo::Remote<translate::mojom::ContentTranslateDriver> active_driver_remote;
  translate::BindContentTranslateDriver(
      web_contents()->GetPrimaryMainFrame(),
      active_driver_remote.BindNewPipeAndPassReceiver());

  StubTranslateAgent active_agent;
  LanguageDetectionDetails active_details;
  active_details.url = kUrlB;
  active_details.adopted_language = "de";
  active_details.is_model_reliable = true;
  active_driver_remote->RegisterPage(
      active_agent.BindNewPipe(), active_details,
      /*translation_critiera_met=*/true);
  active_driver_remote.FlushForTesting();

  content::NavigationEntry* const committed_entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(committed_entry, nullptr);
  EXPECT_EQ(translate_client->GetLanguageState().source_language(), "de");
  EXPECT_EQ(GetPageLanguageFromNavigation(committed_entry), "de");
  ASSERT_EQ(language_observer.observed_languages().size(), 1u);
  EXPECT_EQ(language_observer.observed_languages()[0], "de");

  // 2. Late RegisterPage calls from the pending-deletion frame's pipe (whether
  // reporting the old URL or active URL) are ignored without killing the
  // renderer process.
  StubTranslateAgent stale_agent_old_url;
  LanguageDetectionDetails stale_details;
  stale_details.url = kUrlA;
  stale_details.adopted_language = "fr";
  stale_details.is_model_reliable = true;
  stale_driver_remote->RegisterPage(
      stale_agent_old_url.BindNewPipe(), stale_details,
      /*translation_critiera_met=*/true);
  stale_driver_remote.FlushForTesting();

  StubTranslateAgent stale_agent_spoofed_url;
  stale_details.url = kUrlB;
  stale_details.adopted_language = "es";
  stale_driver_remote->RegisterPage(
      stale_agent_spoofed_url.BindNewPipe(), stale_details,
      /*translation_critiera_met=*/true);
  stale_driver_remote.FlushForTesting();

  EXPECT_TRUE(rfh_a->GetProcess()->IsInitializedAndNotDead());
  EXPECT_EQ(translate_client->GetLanguageState().source_language(), "de");
  EXPECT_EQ(GetPageLanguageFromNavigation(committed_entry), "de");
  EXPECT_EQ(language_observer.observed_languages().size(), 1u);
}

class TranslateFrameBinderPrerenderBrowserTest
    : public TranslateFrameBinderBrowserTest {
 public:
  TranslateFrameBinderPrerenderBrowserTest()
      : prerender_helper_(base::BindRepeating(
            &TranslateFrameBinderPrerenderBrowserTest::web_contents,
            base::Unretained(this))) {}
  ~TranslateFrameBinderPrerenderBrowserTest() override = default;

  void SetUp() override {
    prerender_helper_.RegisterServerRequestMonitor(embedded_test_server());
    TranslateFrameBinderBrowserTest::SetUp();
  }

  content::test::PrerenderTestHelper* prerender_helper() {
    return &prerender_helper_;
  }

 private:
  content::test::PrerenderTestHelper prerender_helper_;
};

// Tests that mojom::ContentTranslateDriver binding is deferred in prerendering
// and it's safe to access WebContents in the binding function since it's
// executed after prerendering activation.
IN_PROC_BROWSER_TEST_F(TranslateFrameBinderPrerenderBrowserTest,
                       NotBindingInPrerendering) {
  TestTranslateDriverBindingContentBrowserClient test_browser_client;
  auto* old_browser_client = SetBrowserClientForTesting(&test_browser_client);

  const GURL kInitialUrl = embedded_test_server()->GetURL("/empty.html");
  const GURL kPrerenderingUrl = embedded_test_server()->GetURL("/title1.html");

  // Navigate to an initial page.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kInitialUrl));

  content::PrerenderHostId host_id =
      prerender_helper()->AddPrerender(kPrerenderingUrl);
  content::RenderFrameHost* prerendered_frame_host =
      prerender_helper()->GetPrerenderedMainFrameHost(host_id);
  content::test::PrerenderHostObserver host_observer(*web_contents(), host_id);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(test_browser_client.IsBound(prerendered_frame_host));

  // Activate the prerendered page.
  prerender_helper()->NavigatePrimaryPage(kPrerenderingUrl);
  EXPECT_TRUE(host_observer.was_activated());

  base::RunLoop run_loop;
  if (test_browser_client.WaitForBinding(prerendered_frame_host,
                                         run_loop.QuitClosure())) {
    run_loop.Run();
  }
  EXPECT_TRUE(test_browser_client.IsBound(prerendered_frame_host));

  content::SetBrowserClientForTesting(old_browser_client);
}

}  // namespace translate
