// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/internals/browser_actuator_internals_ui.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/browser_actuator/agent_browser_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/browser_actuator/internals/browser_actuator_internals.mojom.h"
#include "components/browser_actuator/public/browser_actuator_task_client.h"
#include "components/browser_actuator/public/features.h"
#include "components/browser_actuator/public/proto/auto_password_change.pb.h"
#include "components/browser_actuator/test_support/fake_browser_actuator_task_client.h"
#include "components/browser_actuator/test_support/mock_agent_browser_service.h"
#include "components/browser_actuator/test_support/scripted_browser_actuator_task_client.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace browser_actuator {
namespace {

using browser_actuator_internals::mojom::TaskIngressExecutionMode;

// Waits for `selector` inside `<browser-actuator-internals-app>`'s shadow root
// to exist (and optionally match `expected_text`) using a `MutationObserver`
// rather than polling/sleeping.
testing::AssertionResult WaitForShadowState(
    content::WebContents* web_contents,
    std::string_view selector,
    std::optional<std::string_view> expected_text = std::nullopt) {
  static constexpr std::string_view kWaitScriptTemplate = R"(
    (async () => {
      await customElements.whenDefined('browser-actuator-internals-app');
      const app = document.querySelector('browser-actuator-internals-app');
      await app.updateComplete;
      const check = () => {
        const el = app.shadowRoot.querySelector($1);
        if (!el) {
          return false;
        }
        if ($2) {
          return el.textContent.trim() === $3;
        }
        return true;
      };
      if (check()) {
        return;
      }
      await new Promise((resolve) => {
        const observer = new MutationObserver(() => {
          if (check()) {
            observer.disconnect();
            resolve();
          }
        });
        observer.observe(app.shadowRoot, {
          childList: true,
          subtree: true,
          characterData: true,
          attributes: true,
        });
      });
    })()
  )";
  return content::ExecJs(web_contents,
                         content::JsReplace(kWaitScriptTemplate, selector,
                                            expected_text.has_value(),
                                            expected_text.value_or("")));
}

testing::AssertionResult WaitForShadowSelector(
    content::WebContents* web_contents,
    std::string_view selector) {
  return WaitForShadowState(web_contents, selector);
}

testing::AssertionResult WaitForStatusBadge(content::WebContents* web_contents,
                                            std::string_view expected_label) {
  return WaitForShadowState(web_contents, "#task-ingress-status-badge",
                            expected_label);
}

testing::AssertionResult FillAndStartTask(
    content::WebContents* web_contents,
    std::string_view change_password_url,
    std::string_view domain,
    TaskIngressExecutionMode execution_mode) {
  static constexpr std::string_view kFillScriptTemplate = R"(
    (async () => {
      const app = document.querySelector('browser-actuator-internals-app');
      const root = app.shadowRoot;
      const urlInput = root.querySelector('#change-password-url-input');
      urlInput.inputElement.value = $1;
      urlInput.inputElement.dispatchEvent(new Event('input'));
      const domainInput = root.querySelector('#domain-input');
      domainInput.inputElement.value = $2;
      domainInput.inputElement.dispatchEvent(new Event('input'));
      const modeSelect = root.querySelector('#execution-mode-select');
      modeSelect.value = String($3);
      modeSelect.dispatchEvent(new Event('change'));
      await Promise.all([urlInput.updateComplete, domainInput.updateComplete]);
      await app.updateComplete;
      root.querySelector('#start-task-btn').click();
    })()
  )";
  return content::ExecJs(
      web_contents,
      content::JsReplace(kFillScriptTemplate, change_password_url, domain,
                         static_cast<int>(execution_mode)));
}

base::ListValue GetWorklogSteps(content::WebContents* web_contents) {
  return content::EvalJs(web_contents,
                         R"(
               Array.from(
                 document.querySelector('browser-actuator-internals-app')
                     .shadowRoot.querySelectorAll('#task-ingress-worklog li'),
                 (li) => li.textContent.trim(),
               )
             )")
      .TakeValue()
      .TakeList();
}

class WeakFakeTaskClient : public FakeBrowserActuatorTaskClient {
 public:
  WeakFakeTaskClient() = default;
  ~WeakFakeTaskClient() override = default;

  base::WeakPtr<WeakFakeTaskClient> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<WeakFakeTaskClient> weak_factory_{this};
};

class BrowserActuatorInternalsUIBrowserTest : public InProcessBrowserTest {
 public:
  BrowserActuatorInternalsUIBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{kBrowserActuator, kBrowserActuatorInternals},
        /*disabled_features=*/{features::kActorTaskUi,
                               kBrowserActuatorTaskIngress});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(
        chrome_urls::kInternalOnlyUisEnabled, true);
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(BrowserActuatorInternalsUIBrowserTest, PageRenders) {
  GURL url(content::GetWebUIURL(kChromeUIBrowserActuatorInternalsHost));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(web_contents);
  EXPECT_EQ(url, web_contents->GetLastCommittedURL());
  EXPECT_FALSE(web_contents->IsCrashed());
  EXPECT_TRUE(web_contents->GetWebUI());

  // Verify the custom LitElement component is stamped into the DOM.
  EXPECT_TRUE(content::EvalJs(
                  web_contents,
                  "!!document.querySelector('browser-actuator-internals-app')")
                  .ExtractBool());
  // `kActorTaskUi` is off, so the actor task UI buttons are not shown. The
  // export button proves the header has rendered.
  EXPECT_TRUE(
      content::EvalJs(web_contents,
                      "(() => { const sr = document.querySelector("
                      "'browser-actuator-internals-app').shadowRoot;"
                      " return !!sr.querySelector('#export-btn') &&"
                      " !sr.querySelector('#show-actor-task-ui-btn') &&"
                      " !sr.querySelector('#hide-actor-task-ui-btn'); })()")
          .ExtractBool());
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorInternalsUIBrowserTest,
                       BindsFactoryAndCreatesUI) {
  GURL url(content::GetWebUIURL(kChromeUIBrowserActuatorInternalsHost));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(web_contents->GetWebUI());

  auto* controller = web_contents->GetWebUI()
                         ->GetController()
                         ->GetAs<BrowserActuatorInternalsUI>();
  ASSERT_TRUE(controller);

  mojo::Remote<
      browser_actuator_internals::mojom::BrowserActuatorInternalsUIFactory>
      factory;
  controller->BindInterface(factory.BindNewPipeAndPassReceiver());

  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      ui;
  mojo::PendingRemote<
      browser_actuator_internals::mojom::BrowserActuatorInternalsPage>
      page;
  mojo::PendingReceiver<
      browser_actuator_internals::mojom::BrowserActuatorInternalsPage>
      page_receiver = page.InitWithNewPipeAndPassReceiver();

  factory->CreateUI(std::move(page), ui.BindNewPipeAndPassReceiver());
  factory.FlushForTesting();
  EXPECT_TRUE(ui.is_bound());
  EXPECT_TRUE(ui.is_connected());
}

class BrowserActuatorInternalsUIActorTaskUiBrowserTest
    : public BrowserActuatorInternalsUIBrowserTest {
 private:
  base::test::ScopedFeatureList actor_task_ui_feature_list_{
      features::kActorTaskUi};
};

IN_PROC_BROWSER_TEST_F(BrowserActuatorInternalsUIActorTaskUiBrowserTest,
                       ShowsAndHidesActorTaskUi) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), content::GetWebUIURL(kChromeUIBrowserActuatorInternalsHost)));
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(side_panel_ui);
  const SidePanelEntryKey actor_task_key(SidePanelEntryId::kActorTask);
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  ASSERT_TRUE(content::ExecJs(
      web_contents,
      "document.querySelector('browser-actuator-internals-app').shadowRoot"
      ".querySelector('#show-actor-task-ui-btn').click();"));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(actor_task_key);
  }));

  ASSERT_TRUE(content::ExecJs(
      web_contents,
      "document.querySelector('browser-actuator-internals-app').shadowRoot"
      ".querySelector('#hide-actor-task-ui-btn').click();"));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !side_panel_ui->IsSidePanelEntryShowing(actor_task_key);
  }));
}

class BrowserActuatorInternalsUIBrowserTestDisabled
    : public InProcessBrowserTest {
 public:
  BrowserActuatorInternalsUIBrowserTestDisabled() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{kBrowserActuator, kBrowserActuatorInternals});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(
        chrome_urls::kInternalOnlyUisEnabled, true);
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(BrowserActuatorInternalsUIBrowserTestDisabled,
                       PageDisabledWhenFeatureDisabled) {
  GURL url(content::GetWebUIURL(kChromeUIBrowserActuatorInternalsHost));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(web_contents);
  EXPECT_FALSE(web_contents->GetWebUI());
  EXPECT_EQ(
      content::PAGE_TYPE_ERROR,
      web_contents->GetController().GetLastCommittedEntry()->GetPageType());
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorInternalsUIBrowserTest,
                       TaskIngressUnavailableWhenFeatureDisabled) {
  GURL url(content::GetWebUIURL(kChromeUIBrowserActuatorInternalsHost));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForShadowSelector(web_contents, "#task-ingress-unavailable"));

  EXPECT_TRUE(WaitForStatusBadge(web_contents, "Unavailable"));
  EXPECT_EQ(
      "Task ingress is unavailable for this profile.",
      content::EvalJs(web_contents,
                      "document.querySelector('browser-actuator-internals-app')"
                      ".shadowRoot.querySelector('#task-ingress-unavailable')"
                      ".textContent.trim()"));
  EXPECT_EQ(true, content::EvalJs(
                      web_contents,
                      "document.querySelector('browser-actuator-internals-app')"
                      ".shadowRoot.querySelector('#task-ingress-form') === "
                      "null"));
}

class BrowserActuatorInternalsUIBrowserTestTaskIngress
    : public InProcessBrowserTest {
 public:
  BrowserActuatorInternalsUIBrowserTestTaskIngress() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{kBrowserActuator, kBrowserActuatorInternals,
                              kBrowserActuatorTaskIngress},
        /*disabled_features=*/{});
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &BrowserActuatorInternalsUIBrowserTestTaskIngress::
                    SetTestingFactory,
                base::Unretained(this)));
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(
        chrome_urls::kInternalOnlyUisEnabled, true);
  }

 protected:
  void SetTestingFactory(content::BrowserContext* context) {
    AgentBrowserServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(&BrowserActuatorInternalsUIBrowserTestTaskIngress::
                                CreateMockService,
                            base::Unretained(this)));
  }

  std::unique_ptr<KeyedService> CreateMockService(
      content::BrowserContext* context) {
    auto service =
        std::make_unique<testing::NiceMock<MockAgentBrowserService>>();
    ON_CALL(*service, IsInitialized()).WillByDefault(testing::Return(true));
    ON_CALL(*service, CreateTaskClient()).WillByDefault([this]() {
      if (scripted_scenario_.has_value()) {
        return std::unique_ptr<BrowserActuatorTaskClient>(
            std::make_unique<ScriptedBrowserActuatorTaskClient>(
                *scripted_scenario_));
      }
      auto client = std::make_unique<WeakFakeTaskClient>();
      active_fake_client_ = client->GetWeakPtr();
      return std::unique_ptr<BrowserActuatorTaskClient>(std::move(client));
    });
    return service;
  }

  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
  base::WeakPtr<WeakFakeTaskClient> active_fake_client_;
  std::optional<ScriptedBrowserActuatorTaskClient::Scenario> scripted_scenario_;
};

IN_PROC_BROWSER_TEST_F(BrowserActuatorInternalsUIBrowserTestTaskIngress,
                       EndToEndScriptedClientSuccess) {
  using Step = ScriptedBrowserActuatorTaskClient::Step;
  // Use zero-delay steps to avoid multi-second wall-clock sleeps on CQ; the
  // `--browser-actuator-fake-task-client` switch wiring is covered by
  // `AgentBrowserServiceFactoryTest.FakeTaskClientSwitchCreatesTaskClient`.
  scripted_scenario_ = ScriptedBrowserActuatorTaskClient::Scenario{
      Step::TaskStarted(),
      Step::WorklogUpdate("Opening the website"),
      Step::WorklogUpdate("Finding the change password form"),
      Step::WorklogUpdate("Entering the new password"),
      Step::TaskCompleted(
          BrowserActuatorTaskClient::CompletionStatus::kSucceeded),
  };

  GURL url(content::GetWebUIURL(kChromeUIBrowserActuatorInternalsHost));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForShadowSelector(web_contents, "#task-ingress-form"));
  ASSERT_TRUE(WaitForStatusBadge(web_contents, "Idle"));

  ASSERT_TRUE(
      FillAndStartTask(web_contents, "https://example.com/change-password",
                       "example.com", TaskIngressExecutionMode::kHeadless));

  ASSERT_TRUE(WaitForStatusBadge(web_contents, "Succeeded"));

  base::ListValue worklog_steps = GetWorklogSteps(web_contents);
  ASSERT_EQ(3u, worklog_steps.size());
  EXPECT_EQ("Opening the website", worklog_steps[0].GetString());
  EXPECT_EQ("Finding the change password form", worklog_steps[1].GetString());
  EXPECT_EQ("Entering the new password", worklog_steps[2].GetString());

  EXPECT_EQ(true, content::EvalJs(
                      web_contents,
                      "document.querySelector('browser-actuator-internals-app')"
                      ".shadowRoot.querySelector('#task-ingress-error') === "
                      "null"));
  EXPECT_EQ(
      false,
      content::EvalJs(web_contents,
                      "document.querySelector('browser-actuator-internals-app')"
                      ".shadowRoot.querySelector('#start-task-btn').disabled"));
  EXPECT_EQ(true,
            content::EvalJs(
                web_contents,
                "document.querySelector('browser-actuator-internals-app')"
                ".shadowRoot.querySelector('#cancel-task-btn').disabled"));
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorInternalsUIBrowserTestTaskIngress,
                       ValidationErrorDoesNotStartTask) {
  GURL url(content::GetWebUIURL(kChromeUIBrowserActuatorInternalsHost));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForShadowSelector(web_contents, "#task-ingress-form"));
  ASSERT_TRUE(WaitForStatusBadge(web_contents, "Idle"));

  // Client-side validation rejects non-HTTPS URLs.
  ASSERT_TRUE(FillAndStartTask(web_contents, "http://insecure.example.com/pw",
                               "example.com",
                               TaskIngressExecutionMode::kUnspecified));
  ASSERT_TRUE(WaitForShadowSelector(web_contents, "#task-ingress-error"));
  EXPECT_EQ(
      "Change password URL must be a valid HTTPS URL.",
      content::EvalJs(web_contents,
                      "document.querySelector('browser-actuator-internals-app')"
                      ".shadowRoot.querySelector('#task-ingress-error')"
                      ".textContent.trim()"));
  EXPECT_TRUE(WaitForStatusBadge(web_contents, "Idle"));
  EXPECT_FALSE(active_fake_client_);

  // Backend Mojo validation rejects empty domain for a valid HTTPS URL.
  ASSERT_TRUE(FillAndStartTask(web_contents, "https://example.com/pw", "",
                               TaskIngressExecutionMode::kUnspecified));
  ASSERT_TRUE(WaitForShadowState(web_contents, "#task-ingress-error",
                                 "Domain must not be empty."));
  EXPECT_TRUE(WaitForStatusBadge(web_contents, "Idle"));
  EXPECT_FALSE(active_fake_client_);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorInternalsUIBrowserTestTaskIngress,
                       StartObserveWorklogAndCancelTask) {
  GURL url(content::GetWebUIURL(kChromeUIBrowserActuatorInternalsHost));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForShadowSelector(web_contents, "#task-ingress-form"));
  ASSERT_TRUE(WaitForStatusBadge(web_contents, "Idle"));

  ASSERT_TRUE(FillAndStartTask(
      web_contents, "https://accounts.example.com/password",
      "accounts.example.com", TaskIngressExecutionMode::kHeaded));

  ASSERT_TRUE(WaitForStatusBadge(web_contents, "Starting"));
  ASSERT_TRUE(active_fake_client_);
  ASSERT_TRUE(active_fake_client_->start_task_called());
  EXPECT_EQ(BrowserActuatorTaskClient::UseCase::kAutoPasswordChange,
            active_fake_client_->use_case());
  ASSERT_TRUE(active_fake_client_->start_options().has_value());
  EXPECT_EQ(BrowserActuatorTaskClient::ExecutionMode::kHeaded,
            active_fake_client_->start_options()->execution_mode);

  AutoPasswordChangeTaskPayload payload;
  ASSERT_TRUE(payload.ParseFromString(
      active_fake_client_->serialized_feature_payload()));
  EXPECT_EQ("https://accounts.example.com/password",
            payload.change_password_url());
  EXPECT_EQ("accounts.example.com", payload.domain());

  active_fake_client_->SimulateTaskStarted();
  active_fake_client_->SimulateWorklogUpdate(
      "Navigated to change password page");

  ASSERT_TRUE(WaitForStatusBadge(web_contents, "Running"));
  ASSERT_TRUE(WaitForShadowSelector(web_contents, "#task-ingress-worklog li"));
  base::ListValue worklog_steps = GetWorklogSteps(web_contents);
  ASSERT_EQ(1u, worklog_steps.size());
  EXPECT_EQ("Navigated to change password page", worklog_steps[0].GetString());
  EXPECT_EQ(true, content::EvalJs(
                      web_contents,
                      "document.querySelector('browser-actuator-internals-app')"
                      ".shadowRoot.querySelector('#start-task-btn').disabled"));
  EXPECT_EQ(false,
            content::EvalJs(
                web_contents,
                "document.querySelector('browser-actuator-internals-app')"
                ".shadowRoot.querySelector('#cancel-task-btn').disabled"));

  ASSERT_TRUE(
      content::ExecJs(web_contents,
                      "document.querySelector('browser-actuator-internals-app')"
                      ".shadowRoot.querySelector('#cancel-task-btn').click()"));

  ASSERT_TRUE(WaitForStatusBadge(web_contents, "Cancelled"));
  EXPECT_FALSE(active_fake_client_);
  EXPECT_EQ(
      false,
      content::EvalJs(web_contents,
                      "document.querySelector('browser-actuator-internals-app')"
                      ".shadowRoot.querySelector('#start-task-btn').disabled"));
  EXPECT_EQ(true,
            content::EvalJs(
                web_contents,
                "document.querySelector('browser-actuator-internals-app')"
                ".shadowRoot.querySelector('#cancel-task-btn').disabled"));
  base::ListValue post_cancel_worklog = GetWorklogSteps(web_contents);
  ASSERT_EQ(1u, post_cancel_worklog.size());
  EXPECT_EQ("Navigated to change password page",
            post_cancel_worklog[0].GetString());
}

}  // namespace
}  // namespace browser_actuator
