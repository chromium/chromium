// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/site_isolation/aw_password_site_isolation_observer.h"

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "android_webview/common/aw_features.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "components/android_autofill/browser/android_autofill_manager.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_manager_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_manager.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/site_isolation/features.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace android_webview {
namespace {

using ::autofill::AndroidAutofillManager;
using ::autofill::AutofillManagerTestApi;
using ::autofill::FormControlType;
using ::autofill::FormData;
using ::autofill::LocalFrameToken;
using ::autofill::TestAutofillClientInjector;
using ::autofill::TestAutofillManagerInjector;
using ::autofill::TestAutofillManagerTemplate;
using ::autofill::TestContentAutofillClient;
using ::autofill::test::CreateFormDataForFrame;
using ::autofill::test::CreateTestFormField;
using ::content::ChildProcessSecurityPolicy;
using IsolatedOriginSource = ChildProcessSecurityPolicy::IsolatedOriginSource;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

using TestAndroidAutofillManager =
    TestAutofillManagerTemplate<AndroidAutofillManager>;

FormData CreateLoginForm(content::RenderFrameHost* rfh,
                         const GURL& form_url,
                         std::string_view username_value,
                         std::string_view password_value) {
  FormData form;
  form.set_renderer_id(autofill::test::MakeFormRendererId());
  form.set_url(form_url);
  form.set_action(form_url.Resolve("/submit"));
  form.set_main_frame_origin(rfh->GetMainFrame()->GetLastCommittedOrigin());
  form.set_fields({CreateTestFormField("Username", "username", username_value,
                                       FormControlType::kInputText, "username"),
                   CreateTestFormField("Password", "password", password_value,
                                       FormControlType::kInputPassword,
                                       "current-password")});
  form = CreateFormDataForFrame(std::move(form),
                                LocalFrameToken(rfh->GetFrameToken().value()));
  const url::Origin frame_origin = rfh->GetLastCommittedOrigin();
  for (size_t i = 0; i < form.fields().size(); ++i) {
    autofill::test_api(form).field(i).set_origin(frame_origin);
  }
  return form;
}

class AwPasswordSiteIsolationObserverTest : public testing::Test {
 public:
  AwPasswordSiteIsolationObserverTest() {
    feature_list_.InitWithFeatures(
        {features::kWebViewSiteIsolationForPasswordSites,
         site_isolation::features::kSiteIsolationForPasswordSites},
        /*disabled_features=*/{});
  }

  void SetUp() override {
    test_content_client_initializer_ =
        std::make_unique<content::TestContentClientInitializer>();
    browser_context_ = std::make_unique<content::TestBrowserContext>();
    // Keep storage partitions in memory so `NetworkContext` uses
    // `SharedDictionaryManagerInMemory` instead of posting `BLOCK_SHUTDOWN`
    // SQLite cleanup tasks from the persistent `NetworkService` thread.
    browser_context_->set_is_off_the_record(true);
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        browser_context_.get(), nullptr);
    if (!content::SiteIsolationPolicy::AreDynamicIsolatedOriginsEnabled(
            *browser_context())) {
      GTEST_SKIP() << "Dynamic isolated origins are disabled in this test "
                      "configuration.";
    }
    ChildProcessSecurityPolicy::GetInstance()->ClearIsolatedOriginsForTesting();
    NavigateAndCommit(GURL("https://sub.foo.test/login.html"));
    AwPasswordSiteIsolationObserver::MaybeCreateForWebContents(web_contents());
    ASSERT_TRUE(
        AwPasswordSiteIsolationObserver::FromWebContents(web_contents()));
  }

  void TearDown() override {
    ChildProcessSecurityPolicy::GetInstance()->ClearIsolatedOriginsForTesting();
    web_contents_.reset();
    if (browser_context_) {
      FlushUiAndThreadPool();
      browser_context_->ForEachLoadedStoragePartition(
          [](content::StoragePartition* partition) {
            if (partition->IsNetworkContextInitialized()) {
              partition->FlushNetworkInterfaceForTesting();
            }
          });
      browser_context_.reset();
      FlushNetworkTaskRunner();
      FlushNetworkTaskRunner();
      FlushUiAndThreadPool();
    }
    test_content_client_initializer_.reset();
  }

  content::WebContents* web_contents() { return web_contents_.get(); }
  content::RenderFrameHost* main_rfh() {
    return web_contents_->GetPrimaryMainFrame();
  }
  content::BrowserContext* browser_context() { return browser_context_.get(); }

  void NavigateAndCommit(const GURL& url) {
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(url);
  }

  TestAndroidAutofillManager& manager() {
    return *autofill_manager_injector_[main_rfh()];
  }

  std::vector<url::Origin> GetUserTriggeredIsolatedOrigins() {
    return ChildProcessSecurityPolicy::GetInstance()->GetIsolatedOrigins(
        IsolatedOriginSource::USER_TRIGGERED, browser_context());
  }

 private:
  static void FlushUiAndThreadPool() {
    if (auto* thread_pool = base::ThreadPoolInstance::Get()) {
      thread_pool->FlushForTesting();
    }
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  static void FlushNetworkTaskRunner() {
    if (content::GetNetworkTaskRunner()) {
      base::RunLoop run_loop;
      content::GetNetworkTaskRunner()->PostTaskAndReply(
          FROM_HERE, base::DoNothing(), run_loop.QuitClosure());
      run_loop.Run();
    }
  }

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<content::TestContentClientInitializer>
      test_content_client_initializer_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;
  std::unique_ptr<content::WebContents> web_contents_;
  autofill::test::AutofillUnitTestEnvironment autofill_environment_;
  TestAutofillClientInjector<TestContentAutofillClient>
      autofill_client_injector_;
  TestAutofillManagerInjector<TestAndroidAutofillManager>
      autofill_manager_injector_;
};

// Tests that typing into a password field isolates the site, while editing a
// non-password field does not.
TEST_F(AwPasswordSiteIsolationObserverTest,
       IsolatesSiteOnTypingIntoPasswordField) {
  FormData form = CreateLoginForm(
      main_rfh(), GURL("https://sub.foo.test/login.html"), "user", "");
  manager().OnFormsSeen({form}, {}, AutofillManagerTestApi::pass_key());

  manager().OnTextFieldValueChanged(form, form.fields()[0].global_id(),
                                    base::TimeTicks::Now(),
                                    AutofillManagerTestApi::pass_key());
  EXPECT_THAT(GetUserTriggeredIsolatedOrigins(), IsEmpty());

  autofill::test_api(form).field(1).set_value(u"s");
  manager().OnTextFieldValueChanged(form, form.fields()[1].global_id(),
                                    base::TimeTicks::Now(),
                                    AutofillManagerTestApi::pass_key());
  EXPECT_THAT(GetUserTriggeredIsolatedOrigins(),
              ElementsAre(url::Origin::Create(GURL("https://foo.test"))));
}

// Tests that autofilling a form with a password field isolates the site.
TEST_F(AwPasswordSiteIsolationObserverTest, IsolatesSiteOnDidAutofillForm) {
  FormData form = CreateLoginForm(
      main_rfh(), GURL("https://sub.foo.test/login.html"), "jane", "secret");
  manager().OnDidAutofillForm(form, AutofillManagerTestApi::pass_key());
  EXPECT_THAT(GetUserTriggeredIsolatedOrigins(),
              ElementsAre(url::Origin::Create(GURL("https://foo.test"))));
}

// Tests that submitting a login form isolates the site and records the
// dedicated-process histogram.
TEST_F(AwPasswordSiteIsolationObserverTest,
       IsolatesSiteAndRecordsHistogramOnFormSubmitted) {
  static constexpr char kSubmittedInDedicatedProcessHistogram[] =
      "SiteIsolation.IsPasswordFormSubmittedInDedicatedProcess";
  base::HistogramTester histogram_tester;
  const bool requires_dedicated_process =
      main_rfh()->GetSiteInstance()->RequiresDedicatedProcess();

  FormData form = CreateLoginForm(
      main_rfh(), GURL("https://sub.foo.test/login.html"), "jane", "secret");
  manager().OnFormSubmitted(form,
                            autofill::mojom::SubmissionSource::FORM_SUBMISSION,
                            AutofillManagerTestApi::pass_key());

  EXPECT_THAT(GetUserTriggeredIsolatedOrigins(),
              ElementsAre(url::Origin::Create(GURL("https://foo.test"))));
  histogram_tester.ExpectUniqueSample(kSubmittedInDedicatedProcessHistogram,
                                      requires_dedicated_process, 1);
}

// Tests that typing into a password field inside a flattened cross-origin
// iframe isolates only the iframe's site.
TEST_F(AwPasswordSiteIsolationObserverTest,
       IsolatesCrossOriginIframePasswordField) {
  NavigateAndCommit(GURL("https://merchant.test/checkout.html"));
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("login");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://sub.auth.test/embed.html"), subframe);

  FormData form =
      CreateLoginForm(main_rfh(), GURL("https://merchant.test/checkout.html"),
                      "username", "password");
  autofill::test_api(form).field(1).set_host_frame(
      LocalFrameToken(subframe->GetFrameToken().value()));
  autofill::test_api(form).field(1).set_origin(
      subframe->GetLastCommittedOrigin());

  manager().OnTextFieldValueChanged(form, form.fields()[1].global_id(),
                                    base::TimeTicks::Now(),
                                    AutofillManagerTestApi::pass_key());

  EXPECT_THAT(GetUserTriggeredIsolatedOrigins(),
              ElementsAre(url::Origin::Create(GURL("https://auth.test"))));
}

}  // namespace
}  // namespace android_webview
