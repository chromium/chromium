// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/callback_list.h"
#include "base/json/json_reader.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/uuid.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_api_test_base.h"
#include "chrome/browser/extensions/component_loader.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/tab_helper.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/service/metrics/glic_instance_helper_metrics.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service_factory.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/profiles/profile_manager.h"
#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#endif

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "components/actor/core/task_source_info.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/guest_view/browser/guest_view_manager.h"
#include "components/guest_view/browser/guest_view_manager_delegate.h"
#include "components/guest_view/browser/test_guest_view_manager.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/prerender_host_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/url_loader_interceptor.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension_features.h"
#include "services/network/test/test_url_loader_factory.h"
#include "url/gurl.h"

namespace extensions {

class GlicMessagingBrowserTest : public GlicPrivateApiTestBase {
 public:
  GlicMessagingBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{contextual_tasks::kContextualTasks, {}},
         {extensions_features::kApiGlicPrivate, {}},
         {extensions_features::kApiGlicAccessFromGoogleWebpage, {}},
         {extensions_features::kApiGlicAccessFromPromotionPage, {}},
         {features::kGlicActor, {}},
         {features::kGlicActorPolicyControlExemption, {}}},
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture});
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

class GlicMessagingAccessDisabledBrowserTest : public GlicPrivateApiTestBase {
 public:
  GlicMessagingAccessDisabledBrowserTest() {
    feature_list_.InitWithFeatures(
        {extensions_features::kApiGlicPrivate},
        {extensions_features::kApiGlicAccessFromGoogleWebpage,
         extensions_features::kApiGlicAccessFromPromotionPage});
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

namespace {

#if !BUILDFLAG(IS_ANDROID)
content::EvalJsResult ExecuteInvoke(
    const content::ToRenderFrameHost& target,
    const std::string& prompt_id,
    const std::string& invocation_source,
    const std::optional<std::string>& conversation_id = std::nullopt,
    const std::optional<std::string>& turn_id = std::nullopt,
    const std::optional<std::string>& target_url = std::nullopt,
    std::optional<bool> in_new_tab = std::nullopt,
    int eval_options = content::EXECUTE_SCRIPT_DEFAULT_OPTIONS) {
  std::string extra_fields;
  if (conversation_id) {
    extra_fields +=
        base::StringPrintf(", conversationId: '%s'", conversation_id->c_str());
  }
  if (turn_id) {
    extra_fields += base::StringPrintf(", turnId: '%s'", turn_id->c_str());
  }
  if (target_url) {
    extra_fields +=
        base::StringPrintf(", targetUrl: '%s'", target_url->c_str());
  }
  if (in_new_tab.has_value()) {
    extra_fields +=
        base::StringPrintf(", inNewTab: %s", *in_new_tab ? "true" : "false");
  }
  std::string script = base::StringPrintf(
      R"(
      (async () => {
        if (!chrome.runtime || !chrome.runtime.sendMessage) {
          return 'no_runtime';
        }
        return new Promise((resolve) => {
          chrome.runtime.sendMessage(
              '%s', {type: 'glicPrivate.invoke', args: {
                promptId: '%s',
                invocationSource: '%s'%s
              }}, (response) => {
                if (chrome.runtime.lastError) {
                  resolve(chrome.runtime.lastError.message);
                } else {
                  resolve('success');
                }
              });
        });
      })()
      )",
      extension_misc::kGlicExtensionId, prompt_id.c_str(),
      invocation_source.c_str(), extra_fields.c_str());

  return content::EvalJs(target, script, eval_options);
}
#endif  // !BUILDFLAG(IS_ANDROID)

content::EvalJsResult ExecuteActivateTabWithConversation(
    content::WebContents* web_contents,
    const std::string& conversation_id) {
  std::string script = base::StringPrintf(
      R"(
      (async () => {
        return new Promise((resolve) => {
          chrome.runtime.sendMessage(
              '%s', {type: 'glicPrivate.activateTabWithConversation', args: {
                conversationId: '%s'
              }}, (response) => {
                if (chrome.runtime.lastError) {
                  resolve('error: ' + chrome.runtime.lastError.message);
                } else {
                  resolve('success');
                }
              });
        });
      })()
      )",
      extension_misc::kGlicExtensionId, conversation_id.c_str());

  return content::EvalJs(web_contents, script);
}

content::EvalJsResult ExecuteGetState(
    const content::ToRenderFrameHost& target,
    const std::optional<std::string>& invocation_source) {
  std::string args_str = "undefined";
  if (invocation_source) {
    args_str = base::StringPrintf(R"({invocationSource: '%s'})",
                                  invocation_source->c_str());
  }

  std::string script = base::StringPrintf(
      R"(
      (async () => {
        if (!chrome.runtime || !chrome.runtime.sendMessage) {
          return 'no_runtime';
        }
        return new Promise((resolve) => {
          chrome.runtime.sendMessage(
              '%s', {type: 'glicPrivate.getState', args: %s}, (response) => {
                if (chrome.runtime.lastError) {
                  resolve(chrome.runtime.lastError.message);
                } else {
                  resolve(JSON.stringify(response));
                }
              });
        });
      })()
      )",
      extension_misc::kGlicExtensionId, args_str.c_str());

  return content::EvalJs(target, script);
}

}  // namespace

// Tests that gemini.google.com can successfully send a getState message to the
// glic component extension over HTTPS, but example.com cannot.
IN_PROC_BROWSER_TEST_F(GlicMessagingBrowserTest, ExternalConnectable) {
  // The glic extension should be loaded as a component extension.
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  struct {
    const std::string_view host;
    bool expected_to_connect;
  } test_cases[] = {
      // example.com is not in the externally_connectable.matches list.
      {"https://example.com/empty.html", false},
      // gemini.google.com is allowed over HTTPS in the manifest.
      {"https://gemini.google.com/empty.html", true},
  };

  for (const auto& test_case : test_cases) {
    ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), GURL(test_case.host)));

    // Try to send a message to the extension.
    std::string script = base::StringPrintf(
        R"(
        (async () => {
          if (!chrome.runtime || !chrome.runtime.sendMessage) {
            return 'no_runtime';
          }
          return new Promise((resolve) => {
            chrome.runtime.sendMessage(
                '%s', {type: 'glicPrivate.getState'}, (response) => {
                  if (chrome.runtime.lastError) {
                    resolve(chrome.runtime.lastError.message);
                  } else {
                    resolve('success');
                  }
                });
          });
        })()
        )",
        extension_misc::kGlicExtensionId);

    content::EvalJsResult result =
        content::EvalJs(GetActiveWebContents(), script);

    std::string result_string = result.ExtractString();
    if (test_case.expected_to_connect) {
      EXPECT_EQ("success", result_string)
          << "Expected success for " << test_case.host
          << " but got: " << result_string;
    } else {
      // It should fail with "Could not establish connection" or no runtime.
      EXPECT_TRUE(
          result_string == "no_runtime" ||
          result_string ==
              "Could not establish connection. Receiving end does not exist.")
          << "Unexpected result for " << test_case.host << ": "
          << result_string;
    }
  }
}

IN_PROC_BROWSER_TEST_F(GlicMessagingBrowserTest, GetStateUniversalCart) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/empty.html")));

  content::EvalJsResult result =
      ExecuteGetState(GetActiveWebContents(), "universal-cart");

  std::string result_string = result.ExtractString();
  std::optional<base::Value> response =
      base::JSONReader::Read(result_string, 0);
  ASSERT_TRUE(response && response->is_dict());
  const auto* state = response->GetDict().FindDict("state");
  ASSERT_TRUE(state);

  std::optional<bool> invocation_source_enabled =
      state->FindBool("invocationSourceEnabled");
  ASSERT_TRUE(invocation_source_enabled.has_value());
  EXPECT_TRUE(*invocation_source_enabled);
}

IN_PROC_BROWSER_TEST_F(GlicMessagingAccessDisabledBrowserTest,
                       GetStateUniversalCart) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/empty.html")));

  content::EvalJsResult result =
      ExecuteGetState(GetActiveWebContents(), "universal-cart");

  std::string result_string = result.ExtractString();
  std::optional<base::Value> response =
      base::JSONReader::Read(result_string, 0);
  ASSERT_TRUE(response && response->is_dict());
  const auto* state = response->GetDict().FindDict("state");
  ASSERT_TRUE(state);

  std::optional<bool> invocation_source_enabled =
      state->FindBool("invocationSourceEnabled");
  ASSERT_TRUE(invocation_source_enabled.has_value());
  EXPECT_FALSE(*invocation_source_enabled);
}

// Invoke is not supported in Android yet.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicMessagingBrowserTest, InvokeAPI) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/empty.html")));

  content::EvalJsResult result =
      ExecuteInvoke(GetActiveWebContents(), "1", "universal-cart");

  std::string result_string = result.ExtractString();
  EXPECT_EQ("local-glic-not-enabled", result_string);
}

// Tests that the extension cannot query the state of a tab if the tab's URL
// indicates a different user account (e.g., authuser=1) than the one the
// extension is bound to. This is a security check to prevent cross-account
// data leakage.
IN_PROC_BROWSER_TEST_F(GlicMessagingBrowserTest, AccountMismatch) {
  Profile* test_profile = profile();
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(test_profile), "test@example.com",
      signin::ConsentLevel::kSignin);

  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(
      NavigateToURL(GetActiveWebContents(),
                    GURL("https://gemini.google.com/empty.html?authuser=1")));

  // Wake up the service worker by sending a message.
  ExecuteInvoke(GetActiveWebContents(), "dummy", "dummy");

  content::RenderFrameHost* rfh = GetActiveWebContents()->GetPrimaryMainFrame();
  std::string document_id =
      ExtensionApiFrameIdMap::GetDocumentId(rfh).ToString();

  std::string script = base::StringPrintf(
      R"(
      (async () => {
        try {
          await chrome.glicPrivate.getState('%s');
          chrome.test.sendScriptResult('unexpected_success');
        } catch (e) {
          chrome.test.sendScriptResult(e.message);
        }
      })()
      )",
      document_id.c_str());

  base::Value result = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension->id(), script,
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);

  EXPECT_TRUE(result.is_string());
  EXPECT_TRUE(result.GetString().find("local-account-mismatch") !=
              std::string::npos)
      << "Expected 'local-account-mismatch' but got: " << result.GetString();
}

class GlicMessagingWebViewGuestTest : public GlicMessagingBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    GlicMessagingBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&GlicMessagingWebViewGuestTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void SetUpOnMainThread() override {
    GlicMessagingBrowserTest::SetUpOnMainThread();
    const AccountInfo account_info = SetupIdentityAndCapabilities();
    IdentityTestEnvironmentProfileAdaptor adaptor(profile());
    adaptor.identity_test_env()->SetTestURLLoaderFactory(
        &test_url_loader_factory_);
    adaptor.identity_test_env()->SetCookieAccounts(
        {{.email = std::string(account_info.GetEmail()),
          .gaia_id = account_info.GetGaiaId()}});
  }

 private:
  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     &test_url_loader_factory_));
  }

  base::CallbackListSubscription create_services_subscription_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  glic::GlicTestEnvironment glic_test_environment_;
};

IN_PROC_BROWSER_TEST_F(GlicMessagingWebViewGuestTest, WebViewGuest) {
  // Ensure Glic component extension is loaded.
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  // Set up the guest view manager factory.
  guest_view::TestGuestViewManagerFactory factory;
  auto* guest_manager = static_cast<guest_view::TestGuestViewManager*>(
      factory.GetOrCreateTestGuestViewManager(
          profile(),
          ExtensionsAPIClient::Get()->CreateGuestViewManagerDelegate()));
  ASSERT_TRUE(guest_manager);

  // Navigate the active tab to chrome://contextual-tasks/.
  GURL embedder_url(chrome::kChromeUIContextualTasksURL);
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), embedder_url));
  content::WebContents* embedder_contents = GetActiveWebContents();
  ASSERT_TRUE(embedder_contents);

  // Clear the Glic DOM and programmatically add a webview guest.
  std::string setup_webview_script = R"(
    (async () => {
      document.body.replaceChildren();
      const webview = document.createElement('webview');
      webview.setAttribute('src', 'https://gemini.google.com/empty.html');
      document.body.appendChild(webview);
      await new Promise((resolve) => {
        webview.addEventListener('loadstop', () => {
          resolve();
        }, {once: true});
      });
      return 'success';
    })()
  )";

  content::EvalJsResult setup_result =
      content::EvalJs(embedder_contents, setup_webview_script);
  ASSERT_EQ("success", setup_result.ExtractString());

  // Get the guest's RenderFrameHost.
  auto* guest_view = guest_manager->WaitForSingleGuestViewCreated();
  ASSERT_TRUE(guest_view);
  guest_manager->WaitUntilAttached(guest_view);
  content::RenderFrameHost* guest_rfh = guest_view->GetGuestMainFrame();
  ASSERT_TRUE(guest_rfh);

  // Try to call the Glic private API by sending a message from the guest.
  std::string script = base::StringPrintf(
      R"(
      (async () => {
        if (!chrome.runtime || !chrome.runtime.sendMessage) {
          return 'no_runtime';
        }
        return new Promise((resolve) => {
          chrome.runtime.sendMessage(
              '%s', {type: 'glicPrivate.getState'}, (response) => {
                if (chrome.runtime.lastError) {
                  resolve(chrome.runtime.lastError.message);
                } else {
                  if (response && response.state) {
                    resolve(response.state.readyState);
                  } else {
                    resolve('invalid response: ' + JSON.stringify(response));
                  }
                }
              });
        });
      })()
      )",
      extension_misc::kGlicExtensionId);

  content::EvalJsResult result = content::EvalJs(guest_rfh, script);
  EXPECT_EQ("ready", result.ExtractString());
}

IN_PROC_BROWSER_TEST_F(GlicMessagingWebViewGuestTest, WebViewGuestInvoke) {
  // Ensure Glic component extension is loaded.
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  auto interceptor = CreateMockPromptResponseInterceptor();

  // Set up the guest view manager factory.
  guest_view::TestGuestViewManagerFactory factory;
  auto* guest_manager = static_cast<guest_view::TestGuestViewManager*>(
      factory.GetOrCreateTestGuestViewManager(
          profile(),
          ExtensionsAPIClient::Get()->CreateGuestViewManagerDelegate()));
  ASSERT_TRUE(guest_manager);

  // Navigate to Contextual Tasks WebUI context.
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL(chrome::kChromeUIContextualTasksURL)));
  content::WebContents* embedder_contents = GlicPrivateApiTestBase::browser()
                                                ->tab_strip_model()
                                                ->GetActiveWebContents();
  ASSERT_TRUE(embedder_contents);

  // Clear the Glic DOM and programmatically add a webview guest.
  std::string setup_webview_script = R"(
    (async () => {
      document.body.replaceChildren();
      const webview = document.createElement('webview');
      webview.src = 'https://gemini.google.com/empty.html';
      document.body.appendChild(webview);
      await new Promise((resolve) => {
        webview.addEventListener('loadstop', () => {
          resolve();
        }, {once: true});
      });
      return 'success';
    })()
  )";

  content::EvalJsResult setup_result =
      content::EvalJs(embedder_contents, setup_webview_script);
  ASSERT_EQ("success", setup_result.ExtractString());

  // Get the guest's RenderFrameHost.
  auto* guest_view = guest_manager->WaitForSingleGuestViewCreated();
  ASSERT_TRUE(guest_view);
  guest_manager->WaitUntilAttached(guest_view);
  content::RenderFrameHost* guest_rfh = guest_view->GetGuestMainFrame();
  ASSERT_TRUE(guest_rfh);

  // Try to call the Glic private API by sending a message from the guest.
  std::string script = base::StringPrintf(
      R"(
      (async () => {
        if (!chrome.runtime || !chrome.runtime.sendMessage) {
          return 'no_runtime';
        }
        return new Promise((resolve) => {
          chrome.runtime.sendMessage(
              '%s', {type: 'glicPrivate.invoke', args: {
                promptId: 'TEST_PROMPT_ID',
                invocationSource: 'universal-cart'
              }}, (response) => {
                if (chrome.runtime.lastError) {
                  resolve(chrome.runtime.lastError.message);
                } else {
                  resolve('success');
                }
              });
        });
      })()
      )",
      extension_misc::kGlicExtensionId);

  content::EvalJsResult result = content::EvalJs(guest_rfh, script);
  EXPECT_EQ("success", result.ExtractString());
}
#endif  // !BUILDFLAG(IS_ANDROID)

class GlicMessagingFullyEnabledBrowserTest
    : public glic::GlicBrowserTestMixin<GlicMessagingBrowserTest> {
 public:
  void SetUpOnMainThread() override {
    glic::GlicBrowserTestMixin<GlicMessagingBrowserTest>::SetUpOnMainThread();
    SetupIdentityAndCapabilities();
  }
};

IN_PROC_BROWSER_TEST_F(GlicMessagingFullyEnabledBrowserTest, HasConversation) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/empty.html")));

  // Test hasConversation with valid args.
  {
    std::string script = base::StringPrintf(
        R"(
        (async () => {
          return new Promise((resolve) => {
            chrome.runtime.sendMessage(
                '%s', {type: 'glicPrivate.hasConversation', args: {
                  conversationId: 'test-conv-id'
                }}, (response) => {
                  if (chrome.runtime.lastError) {
                    resolve('error: ' + chrome.runtime.lastError.message);
                  } else {
                    resolve('success: ' + response.isPresent);
                  }
                });
          });
        })()
        )",
        extension_misc::kGlicExtensionId);

    content::EvalJsResult result =
        content::EvalJs(GetActiveWebContents(), script);
    EXPECT_EQ("success: false", result.ExtractString());
  }

  // Test hasConversation with conversation found.
  {
    ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
    RegisterConversation(instance, "test-conv-id-found");

    std::string script = base::StringPrintf(
        R"(
        (async () => {
          return new Promise((resolve) => {
            chrome.runtime.sendMessage(
                '%s', {type: 'glicPrivate.hasConversation', args: {
                  conversationId: 'test-conv-id-found'
                }}, (response) => {
                  if (chrome.runtime.lastError) {
                    resolve('error: ' + chrome.runtime.lastError.message);
                  } else {
                    resolve('success: ' + response.isPresent);
                  }
                });
          });
        })()
        )",
        extension_misc::kGlicExtensionId);

    content::EvalJsResult result =
        content::EvalJs(GetActiveWebContents(), script);
    EXPECT_EQ("success: true", result.ExtractString());
  }

  // Test missing arguments for hasConversation.
  {
    std::string script = base::StringPrintf(
        R"(
        (async () => {
          return new Promise((resolve) => {
            chrome.runtime.sendMessage(
                '%s', {type: 'glicPrivate.hasConversation'}, (response) => {
                  if (chrome.runtime.lastError) {
                    resolve('error: ' + chrome.runtime.lastError.message);
                  } else if (response && response.error) {
                    resolve('error: ' + response.error);
                  } else {
                    resolve('success');
                  }
                });
          });
        })()
        )",
        extension_misc::kGlicExtensionId);

    content::EvalJsResult result =
        content::EvalJs(GetActiveWebContents(), script);
    EXPECT_EQ("error: missing conversationId", result.ExtractString());
  }
}

IN_PROC_BROWSER_TEST_F(GlicMessagingFullyEnabledBrowserTest,
                       HasActiveActuationTab) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/empty.html")));

  // Create an active Gemini `ActorTask` on a live tab without opening or
  // registering any `GlicInstance`.
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);

  auto query_has_active_actuation_tab = [&](const char* conversation_id) {
    std::string script = base::StringPrintf(
        R"(
        (async () => {
          return new Promise((resolve) => {
            chrome.runtime.sendMessage(
                '%s', {type: 'glicPrivate.hasActiveActuationTab', args: {
                  conversationId: '%s'
                }}, (response) => {
                  if (chrome.runtime.lastError) {
                    resolve('error: ' + chrome.runtime.lastError.message);
                  } else {
                    resolve('success: ' + response.isPresent);
                  }
                });
          });
        })()
        )",
        extension_misc::kGlicExtensionId, conversation_id);
    return content::EvalJs(GetActiveWebContents(), script).ExtractString();
  };

  // Active Gemini `ActorTask` without a `GlicInstance` reports true for an
  // exact conversation ID match and flips to false once stopped.
  actor::TaskId task_id = actor_service->CreateTask(
      actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "c_actor_only_conv"}),
      actor::NoEnterprisePolicyChecker());
  actor::ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);
  actor::AddTabToTask(*active_tab, *task);

  EXPECT_EQ("success: true",
            query_has_active_actuation_tab("c_actor_only_conv"));

  actor_service->StopTask(task_id,
                          actor::ActorTask::StoppedReason::kTaskComplete);
  EXPECT_EQ("success: false",
            query_has_active_actuation_tab("c_actor_only_conv"));

  // Passive Glic side panel registration without an active `ActorTask` returns
  // false.
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  RegisterConversation(instance, "passive-conv-id");
  EXPECT_EQ("success: false",
            query_has_active_actuation_tab("passive-conv-id"));

  // Missing arguments return an error.
  std::string missing_args_script = base::StringPrintf(
      R"(
      (async () => {
        return new Promise((resolve) => {
          chrome.runtime.sendMessage(
              '%s', {type: 'glicPrivate.hasActiveActuationTab'}, (response) => {
                if (chrome.runtime.lastError) {
                  resolve('error: ' + chrome.runtime.lastError.message);
                } else if (response && response.error) {
                  resolve('error: ' + response.error);
                } else {
                  resolve('success');
                }
              });
        });
      })()
      )",
      extension_misc::kGlicExtensionId);
  EXPECT_EQ("error: missing conversationId",
            content::EvalJs(GetActiveWebContents(), missing_args_script)
                .ExtractString());
}

IN_PROC_BROWSER_TEST_F(GlicMessagingFullyEnabledBrowserTest,
                       ActivateTabWithConversation_ConversationNotFound) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/empty.html")));

  // Test activateTabWithConversation with non-existent conversation.
  {
    content::EvalJsResult result = ExecuteActivateTabWithConversation(
        GetActiveWebContents(), "test-conv-id");
    EXPECT_EQ("error: local-conversation-not-found", result.ExtractString());
  }

  // Test missing arguments for activateTabWithConversation.
  {
    std::string script = base::StringPrintf(
        R"(
        (async () => {
          return new Promise((resolve) => {
            chrome.runtime.sendMessage(
                '%s',
                {type: 'glicPrivate.activateTabWithConversation'},
                (response) => {
                  if (chrome.runtime.lastError) {
                    resolve('error: ' + chrome.runtime.lastError.message);
                  } else if (response && response.error) {
                    resolve('error: ' + response.error);
                  } else {
                    resolve('success');
                  }
                });
          });
        })()
        )",
        extension_misc::kGlicExtensionId);

    content::EvalJsResult result =
        content::EvalJs(GetActiveWebContents(), script);
    EXPECT_EQ("error: missing conversationId", result.ExtractString());
  }
}

IN_PROC_BROWSER_TEST_F(GlicMessagingFullyEnabledBrowserTest,
                       ActivateTabWithConversation_Success) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/empty.html")));

  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  RegisterConversation(instance, "test-conv-id-success");

  // Open a second tab to make the first one inactive.
  tabs::TabInterface* second_tab =
      CreateAndActivateTab(GURL("https://gemini.google.com/empty.html"));
  ASSERT_NE(nullptr, second_tab);

  content::EvalJsResult result = ExecuteActivateTabWithConversation(
      second_tab->GetContents(), "test-conv-id-success");
  EXPECT_EQ("success", result.ExtractString());
}

IN_PROC_BROWSER_TEST_F(
    GlicMessagingFullyEnabledBrowserTest,
    ActivateTabWithConversation_ActiveActorTaskWithoutGlicInstance) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/empty.html")));
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_NE(nullptr, first_tab);

  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  actor::TaskId task_id = actor_service->CreateTask(
      actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "c_actor_only_conv"}),
      actor::NoEnterprisePolicyChecker());
  actor::ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);
  actor::AddTabToTask(*first_tab, *task);

  tabs::TabInterface* second_tab =
      CreateAndActivateTab(GURL("https://gemini.google.com/empty.html"));
  ASSERT_NE(nullptr, second_tab);
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), second_tab);

  content::EvalJsResult result = ExecuteActivateTabWithConversation(
      second_tab->GetContents(), "c_actor_only_conv");
  EXPECT_EQ("success", result.ExtractString());
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), first_tab);
}

// These tests rely on detaching the Glic panel (floaty/detached mode) or
// desktop-only concepts like tabs::TabModel, which are not supported or
// disabled on Android.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicMessagingFullyEnabledBrowserTest,
                       ActivateTabWithConversation_NoBoundTabs) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/empty.html")));

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_NE(nullptr, tab);
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndDetach());
  instance->UnbindTab(tab);
  RegisterConversation(instance, "test-conv-no-bound");

  content::EvalJsResult result = ExecuteActivateTabWithConversation(
      GetActiveWebContents(), "test-conv-no-bound");
  EXPECT_EQ("error: local-no-bound-tabs", result.ExtractString());
}

IN_PROC_BROWSER_TEST_F(GlicMessagingFullyEnabledBrowserTest,
                       ActivateTabWithConversation_TabNotInWindow) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/empty.html")));

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_NE(nullptr, tab);
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndDetach());
  RegisterConversation(instance, "test-conv-tab-not-in-window");

  // Open a second tab to make sure there's another tab in the window.
  tabs::TabInterface* second_tab =
      CreateAndActivateTab(GURL("https://gemini.google.com/empty.html"));
  ASSERT_NE(nullptr, second_tab);

  // Detach the first tab. It's now not in any window.
  std::unique_ptr<tabs::TabModel> detached_tab =
      InProcessBrowserTest::browser()
          ->tab_strip_model()
          ->DetachTabAtForInsertion(0);
  ASSERT_NE(nullptr, detached_tab);

  content::EvalJsResult result = ExecuteActivateTabWithConversation(
      second_tab->GetContents(), "test-conv-tab-not-in-window");
  EXPECT_EQ("error: local-tab-not-in-window", result.ExtractString());

  // Re-insert the detached tab back to the browser's tab strip model so that
  // it is properly destroyed during teardown, notifying observers and
  // preventing dangling pointer warnings.
  InProcessBrowserTest::browser()->tab_strip_model()->InsertDetachedTabAt(
      0, std::move(detached_tab), AddTabTypes::ADD_NONE);
}

// -----------------------------------------------------------------------------
// Verify that glicPrivate only accepts a subframe caller if all of its ancestor
// frames are Gemini Web frames (gemini.google.com or a corp/staging host).
//
// If a connectable origin (e.g. *.google.com) subframe is embedded inside a
// non-connectable top-level frame (e.g. example.com), the subframe can reach
// the Glic component extension via frame-scoped externally_connectable.
// However, calling glicPrivate.invoke from the subframe must be rejected by the
// browser because it is embedded by an untrusted frame.
// -----------------------------------------------------------------------------
class GlicSubframeInvokeBrowserTest : public GlicPrivateApiTestBase {
 public:
  GlicSubframeInvokeBrowserTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{extensions_features::kApiGlicPrivate, {}},
         {extensions_features::kApiGlicAccessFromGoogleWebpage, {}},
         {features::kGlicActor, {}},
         {features::kGlicActorPolicyControlExemption, {}}},
        {});
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    GlicPrivateApiTestBase::SetUpBrowserContextKeyedServices(context);
    // Bind the SigninClient to our TestURLLoaderFactory so that
    // SetCookieAccounts() can intercept the ListAccounts request.
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     &test_url_loader_factory_));
  }

  void SetUpOnMainThread() override {
    GlicPrivateApiTestBase::SetUpOnMainThread();
    // GlicTestEnvironment has already signed in a primary account with the
    // Glic capability. Additionally:
    //   - Put that account in the Gaia cookie jar so that
    //     IsAccountConsistent() passes for *.google.com URLs (this is the
    //     normal state for a signed-in Glic user; it is a precondition, not a
    //     security gate against this bug).
    //   - Enable automatic OAuth token issuance so the prompt EndpointFetcher
    //     completes (production users have a real refresh token).
    auto* identity_manager = IdentityManagerFactory::GetForProfile(profile());
    CoreAccountInfo primary =
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
    ASSERT_FALSE(primary.IsEmpty());
    identity_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    identity_adaptor_->identity_test_env()->SetTestURLLoaderFactory(
        &test_url_loader_factory_);
    identity_adaptor_->identity_test_env()->SetCookieAccounts(
        {{primary.email, primary.gaia}});
    identity_adaptor_->identity_test_env()->SetAutomaticIssueOfAccessTokens(
        true);
  }

  void TearDownOnMainThread() override {
    identity_adaptor_.reset();
    GlicPrivateApiTestBase::TearDownOnMainThread();
  }

 private:
  glic::GlicTestEnvironment glic_test_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
};

IN_PROC_BROWSER_TEST_F(GlicSubframeInvokeBrowserTest,
                       SubframeInNonConnectableOuterTab) {
  // The Glic component extension must be loaded (kApiGlicPrivate enabled).
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  // Intercept the prompt-fetch endpoint so OnPromptRetrieved runs to
  // completion (this is a server response, not a security check; in
  // production a Glic-eligible signed-in user would receive a real prompt).
  auto interceptor = CreateMockPromptResponseInterceptor("test prompt");

  // 1) Top-level navigation to an origin that is not in
  //    externally_connectable.matches (example.com).
  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, GURL("https://example.com/iframe.html")));
  content::RenderFrameHost* main_frame = tab->GetPrimaryMainFrame();
  ASSERT_EQ("example.com", main_frame->GetLastCommittedURL().host());

  // The top-level main frame CANNOT reach the Glic extension.
  EXPECT_EQ("no_runtime",
            content::EvalJs(main_frame,
                            "(chrome.runtime && chrome.runtime.sendMessage) "
                            "? 'has_runtime' : 'no_runtime'"));

  // 2) Embed a *.google.com SUBFRAME inside the top-level tab.
  ASSERT_TRUE(content::NavigateIframeToURL(
      tab, "test", GURL("https://gemini.google.com/empty.html")));
  content::RenderFrameHost* subframe = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(subframe);
  ASSERT_EQ("gemini.google.com", subframe->GetLastCommittedURL().host());
  ASSERT_FALSE(subframe->IsInPrimaryMainFrame());

  // The *.google.com SUBFRAME *can* reach the Glic extension
  // (externally_connectable is frame-scoped, not top-level-scoped).
  ASSERT_EQ("has_runtime",
            content::EvalJs(subframe,
                            "(chrome.runtime && chrome.runtime.sendMessage) "
                            "? 'has_runtime' : 'no_runtime'"));

  // 3) From the SUBFRAME, send glicPrivate.invoke to the component extension.
  //    background.ts forwards sender.documentId (the SUBFRAME's document) to
  //    chrome.glicPrivate.invoke.
  std::string invoke_script = base::StringPrintf(
      R"(
      new Promise((resolve) => {
        chrome.runtime.sendMessage(
            '%s',
            {type: 'glicPrivate.invoke',
             args: {promptId: 'p1', invocationSource: 'universal-cart'}},
            (response) => {
              if (chrome.runtime.lastError) {
                resolve('error: ' + chrome.runtime.lastError.message);
              } else {
                resolve('success');
              }
            });
      })
      )",
      extension_misc::kGlicExtensionId);

  std::string result = content::EvalJs(subframe, invoke_script).ExtractString();

  // The browser rejects the request because the calling document is embedded
  // by a non-Google frame.
  EXPECT_EQ("error: local-invalid-document-id", result);

  // Verify that the top-level frame remains example.com.
  EXPECT_EQ("example.com",
            tab->GetPrimaryMainFrame()->GetLastCommittedURL().host());
}

// A Google subframe embedded in gemini.google.com, e.g. Universal Cart, can
// call glicPrivate.
IN_PROC_BROWSER_TEST_F(GlicSubframeInvokeBrowserTest,
                       SubframeInGeminiOuterTab) {
  auto interceptor = CreateMockPromptResponseInterceptor("test prompt");

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(tab, GURL("https://gemini.google.com/iframe.html")));
  ASSERT_TRUE(content::NavigateIframeToURL(
      tab, "test", GURL("https://www.google.com/empty.html")));
  content::RenderFrameHost* subframe =
      content::ChildFrameAt(tab->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_FALSE(subframe->IsInPrimaryMainFrame());

  std::string state_result =
      ExecuteGetState(subframe, "universal-cart").ExtractString();
  std::optional<base::Value> response = base::JSONReader::Read(state_result, 0);
  ASSERT_TRUE(response && response->is_dict()) << state_result;
  EXPECT_TRUE(response->GetDict().FindDict("state"));

  EXPECT_EQ("success", ExecuteInvoke(subframe, "p1", "universal-cart"));
}

// A Google subframe embedded in a corp/staging Gemini Web host can also call
// glicPrivate.
IN_PROC_BROWSER_TEST_F(GlicSubframeInvokeBrowserTest,
                       SubframeInCorpGeminiOuterTab) {
  auto interceptor = CreateMockPromptResponseInterceptor("test prompt");

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      tab, GURL("https://gemini-staging.corp.google.com/iframe.html")));
  ASSERT_TRUE(content::NavigateIframeToURL(
      tab, "test", GURL("https://www.google.com/empty.html")));
  content::RenderFrameHost* subframe =
      content::ChildFrameAt(tab->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);

  EXPECT_EQ("success", ExecuteInvoke(subframe, "p1", "universal-cart"));
}

// A Google subframe cannot call glicPrivate if it is embedded by a Google
// frame other than Gemini Web.
IN_PROC_BROWSER_TEST_F(GlicSubframeInvokeBrowserTest,
                       SubframeInNonGeminiGoogleOuterTab) {
  auto interceptor = CreateMockPromptResponseInterceptor("test prompt");

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, GURL("https://www.google.com/iframe.html")));
  ASSERT_TRUE(content::NavigateIframeToURL(
      tab, "test", GURL("https://www.google.com/empty.html")));
  content::RenderFrameHost* subframe =
      content::ChildFrameAt(tab->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);

  EXPECT_EQ("local-invalid-document-id",
            ExecuteGetState(subframe, "universal-cart"));
  EXPECT_EQ("local-invalid-document-id",
            ExecuteInvoke(subframe, "p1", "universal-cart"));
}

// A Google subframe cannot call glicPrivate if any of its ancestors is not a
// Gemini Web frame, even if the top-level frame is.
IN_PROC_BROWSER_TEST_F(GlicSubframeInvokeBrowserTest,
                       SubframeWithNonGoogleAncestor) {
  auto interceptor = CreateMockPromptResponseInterceptor("test prompt");

  // Build the frame tree gemini.google.com -> example.com -> www.google.com.
  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(tab, GURL("https://gemini.google.com/iframe.html")));
  ASSERT_TRUE(content::NavigateIframeToURL(
      tab, "test", GURL("https://example.com/iframe.html")));
  content::RenderFrameHost* middle_frame =
      content::ChildFrameAt(tab->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(middle_frame);
  ASSERT_TRUE(content::NavigateToURLFromRenderer(
      content::ChildFrameAt(middle_frame, 0),
      GURL("https://www.google.com/empty.html")));
  content::RenderFrameHost* subframe = content::ChildFrameAt(middle_frame, 0);
  ASSERT_TRUE(subframe);

  EXPECT_EQ("local-invalid-document-id",
            ExecuteGetState(subframe, "universal-cart"));
  EXPECT_EQ("local-invalid-document-id",
            ExecuteInvoke(subframe, "p1", "universal-cart"));
}

// A Google subframe cannot call glicPrivate if it is for an account other than
// the primary account.
IN_PROC_BROWSER_TEST_F(GlicSubframeInvokeBrowserTest,
                       SubframeWithAccountMismatch) {
  auto interceptor = CreateMockPromptResponseInterceptor("test prompt");

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(tab, GURL("https://gemini.google.com/iframe.html")));
  ASSERT_TRUE(content::NavigateIframeToURL(
      tab, "test", GURL("https://www.google.com/empty.html?authuser=1")));
  content::RenderFrameHost* subframe =
      content::ChildFrameAt(tab->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);

  EXPECT_EQ("local-account-mismatch",
            ExecuteGetState(subframe, "universal-cart"));
  EXPECT_EQ("local-account-mismatch",
            ExecuteInvoke(subframe, "p1", "universal-cart"));
}

class GlicMessagingPrerenderBrowserTest : public GlicMessagingBrowserTest {
 public:
  GlicMessagingPrerenderBrowserTest()
      : prerender_helper_(base::BindRepeating(
            &GlicMessagingPrerenderBrowserTest::GetActiveWebContents,
            base::Unretained(this))) {}

 protected:
  // Calls glicPrivate.getState() from the Glic extension's service worker on
  // behalf of the document with `document_id`, like the extension does for
  // messages from web pages. Returns "success" or the error message.
  std::string GetStateForDocument(const std::string& document_id) {
    std::string script = base::StringPrintf(
        R"(
        (async () => {
          try {
            await chrome.glicPrivate.getState('%s');
            chrome.test.sendScriptResult('success');
          } catch (e) {
            chrome.test.sendScriptResult(e.message);
          }
        })()
        )",
        document_id.c_str());
    base::Value result = BackgroundScriptExecutor::ExecuteScript(
        profile(), extension_misc::kGlicExtensionId, script,
        BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
    return result.is_string() ? result.GetString() : result.DebugString();
  }

  content::test::PrerenderTestHelper prerender_helper_;
};

// glicPrivate rejects documents outside the primary page, e.g. a prerendered
// page, even if they would otherwise be allowed.
IN_PROC_BROWSER_TEST_F(GlicMessagingPrerenderBrowserTest, PrerenderedPage) {
  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, GURL("https://gemini.google.com/empty.html")));
  // Wake up the service worker by sending a message, so that
  // GetStateForDocument() can run scripts in it.
  ExecuteGetState(tab, std::nullopt);

  const GURL prerender_url("https://gemini.google.com/empty.html?prerender");
  content::PrerenderHostId host_id =
      prerender_helper_.AddPrerender(prerender_url);
  content::RenderFrameHost* prerendered_frame =
      prerender_helper_.GetPrerenderedMainFrameHost(host_id);
  ASSERT_TRUE(prerendered_frame);
  ASSERT_FALSE(prerendered_frame->IsInPrimaryMainFrame());
  const std::string document_id =
      ExtensionApiFrameIdMap::GetDocumentId(prerendered_frame).ToString();

  EXPECT_EQ("local-invalid-document-id", GetStateForDocument(document_id));

  // The same document is accepted once it is activated as the primary page.
  content::test::PrerenderHostObserver prerender_observer(*tab, host_id);
  prerender_helper_.NavigatePrimaryPage(prerender_url);
  ASSERT_TRUE(prerender_observer.was_activated());
  EXPECT_EQ("success", GetStateForDocument(document_id));
}

namespace {
std::unique_ptr<KeyedService> CreateMockGlicKeyedService(
    content::BrowserContext* context) {
  return std::make_unique<glic::MockGlicKeyedService>(
      context,
      IdentityManagerFactory::GetForProfile(
          Profile::FromBrowserContext(context)),
      g_browser_process->profile_manager(),
      glic::GlicProfileManager::GetInstance(),
      glic::ContextualCueingServiceFactory::GetForProfile(
          Profile::FromBrowserContext(context)),
      actor::ActorKeyedServiceFactory::GetActorKeyedService(context));
}
}  // namespace

class GlicMessagingMockServiceBrowserTest : public GlicPrivateApiTestBase {
 public:
  GlicMessagingMockServiceBrowserTest() {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&GlicMessagingMockServiceBrowserTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    GlicPrivateApiTestBase::SetUpBrowserContextKeyedServices(context);
    // Bind the SigninClient to our TestURLLoaderFactory so that
    // SetCookieAccounts() can intercept the ListAccounts request.
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     &test_url_loader_factory_));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    glic::GlicKeyedServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&CreateMockGlicKeyedService));
  }

  void SetUpOnMainThread() override {
    GlicPrivateApiTestBase::SetUpOnMainThread();
    auto* identity_manager = IdentityManagerFactory::GetForProfile(profile());
    CoreAccountInfo primary =
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
    ASSERT_FALSE(primary.IsEmpty());
    identity_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    identity_adaptor_->identity_test_env()->SetTestURLLoaderFactory(
        &test_url_loader_factory_);
    identity_adaptor_->identity_test_env()->SetCookieAccounts(
        {{primary.email, primary.gaia}});
    identity_adaptor_->identity_test_env()->SetAutomaticIssueOfAccessTokens(
        true);
  }

  void TearDownOnMainThread() override {
    identity_adaptor_.reset();
    GlicPrivateApiTestBase::TearDownOnMainThread();
  }

 protected:
  glic::GlicTestEnvironment glic_test_environment_;
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
};

class GlicMessagingWebContinuityBrowserTest
    : public GlicMessagingMockServiceBrowserTest {
 public:
  GlicMessagingWebContinuityBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{contextual_tasks::kContextualTasks, {}},
         {extensions_features::kApiGlicPrivate, {}},
         {extensions_features::kApiGlicAccessFromWebContinuity, {}},
         {features::kGlicActor, {}},
         {features::kGlicActorPolicyControlExemption, {}}},
        {});
  }
};

IN_PROC_BROWSER_TEST_F(GlicMessagingWebContinuityBrowserTest,
                       InvokeWebContinuity) {
  content::WebContents* tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(
      tab, GURL("https://gemini.google.com/empty.html")));

  glic::MockGlicKeyedService* mock_service =
      static_cast<glic::MockGlicKeyedService*>(
          glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                             /*create=*/true));
  ASSERT_TRUE(mock_service);

  std::string cid = "c_123";
  std::string turn_id = "t_456";
  auto conversation_matcher = testing::VariantWith<glic::ConversationId>(
      testing::AllOf(testing::Field(&glic::ConversationId::conversation_id,
                                    testing::Eq(cid)),
                     testing::Field(&glic::ConversationId::turn_id,
                                    testing::Eq(std::make_optional(turn_id)))));

  // Promptless web-continuity calls `Invoke` (never `InvokeWithAutoSubmit`),
  // leaves `feature_mode` unset, skips waiting on FRE, supersedes in-progress
  // invocations, and keeps `pin_on_bind = true`.
  EXPECT_CALL(*mock_service, InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(
      *mock_service,
      Invoke(testing::AllOf(
          testing::Property(
              &glic::GlicInvokeOptions::GetInvocationSource,
              testing::Eq(glic::mojom::InvocationSource::kWebContinuity)),
          testing::Field(&glic::GlicInvokeOptions::feature_mode,
                         testing::Eq(std::nullopt)),
          testing::Field(&glic::GlicInvokeOptions::fre_completion_wait_mode,
                         testing::Eq(glic::FreCompletionWaitMode::kNever)),
          testing::Field(&glic::GlicInvokeOptions::supersede_if_in_progress,
                         testing::Eq(true)),
          testing::Field(&glic::GlicInvokeOptions::pin_on_bind,
                         testing::Eq(true)),
          testing::Field(&glic::GlicInvokeOptions::target,
                         testing::Field(&glic::Target::conversation,
                                        conversation_matcher)))))
      .Times(1);

  content::EvalJsResult result =
      ExecuteInvoke(tab, "", "web-continuity", cid, turn_id);
  EXPECT_EQ("success", result);
}

IN_PROC_BROWSER_TEST_F(GlicMessagingWebContinuityBrowserTest,
                       InvokeWebContinuityWithTargetUrlInNewTab) {
  content::WebContents* origin_tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(
      origin_tab, GURL("https://gemini.google.com/empty.html")));

  const std::string capabilities_script = base::StringPrintf(
      R"(
      new Promise((resolve) => {
        chrome.runtime.sendMessage(
            '%s', {type: 'glicPrivate.getCapabilities', args: {}},
            (response) => {
              if (chrome.runtime.lastError) {
                resolve(chrome.runtime.lastError.message);
              } else {
                resolve(JSON.stringify(response));
              }
            });
      })
      )",
      extension_misc::kGlicExtensionId);
  EXPECT_EQ(R"({"supportsInvokeTargetUrl":true})",
            content::EvalJs(origin_tab, capabilities_script));

  glic::MockGlicKeyedService* mock_service =
      static_cast<glic::MockGlicKeyedService*>(
          glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                             /*create=*/true));
  ASSERT_TRUE(mock_service);

  const GURL target_url("https://example.com/empty.html");
  tabs::TabHandle invoked_tab_handle;

  EXPECT_CALL(*mock_service, InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(
      *mock_service,
      Invoke(testing::AllOf(
          testing::Property(
              &glic::GlicInvokeOptions::GetInvocationSource,
              testing::Eq(glic::mojom::InvocationSource::kWebContinuity)),
          testing::Field(&glic::GlicInvokeOptions::feature_mode,
                         testing::Eq(std::nullopt)),
          testing::Field(&glic::GlicInvokeOptions::fre_completion_wait_mode,
                         testing::Eq(glic::FreCompletionWaitMode::kNever)),
          testing::Field(&glic::GlicInvokeOptions::supersede_if_in_progress,
                         testing::Eq(true)),
          testing::Field(&glic::GlicInvokeOptions::pin_on_bind,
                         testing::Eq(true)),
          testing::Field(
              &glic::GlicInvokeOptions::target,
              testing::Field(&glic::Target::conversation,
                             testing::VariantWith<glic::DefaultConversation>(
                                 testing::_))))))
      .WillOnce([&](glic::GlicInvokeOptions options) {
        const auto* existing_tab =
            std::get_if<glic::ExistingTab>(&options.target.surface);
        EXPECT_TRUE(existing_tab);
        if (existing_tab) {
          invoked_tab_handle = existing_tab->tab;
        }
        return nullptr;
      });

  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();

  EXPECT_EQ("success", ExecuteInvoke(origin_tab, "", "web-continuity",
                                     std::nullopt, std::nullopt,
                                     target_url.spec(), /*in_new_tab=*/true));
  nav_observer.Wait();

  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  content::WebContents* active_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_NE(origin_tab, active_contents);
  EXPECT_EQ(target_url, active_contents->GetLastCommittedURL());

  tabs::TabInterface* new_tab =
      tabs::TabInterface::MaybeGetFromContents(active_contents);
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(new_tab->GetHandle(), invoked_tab_handle);
}

IN_PROC_BROWSER_TEST_F(GlicMessagingWebContinuityBrowserTest,
                       InvokeWebContinuityWithTargetUrlCurrentTab) {
  content::WebContents* tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(
      tab, GURL("https://gemini.google.com/empty.html")));

  glic::MockGlicKeyedService* mock_service =
      static_cast<glic::MockGlicKeyedService*>(
          glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                             /*create=*/true));
  ASSERT_TRUE(mock_service);

  const GURL target_url("https://example.com/empty.html");
  const tabs::TabHandle expected_handle =
      tabs::TabInterface::MaybeGetFromContents(tab)->GetHandle();

  class NavInitiatorObserver : public content::WebContentsObserver {
   public:
    NavInitiatorObserver(content::WebContents* contents, const GURL& expected)
        : content::WebContentsObserver(contents), expected_(expected) {}
    void DidStartNavigation(content::NavigationHandle* handle) override {
      if (handle->GetURL() == expected_) {
        initiator_origin_ = handle->GetInitiatorOrigin();
        is_renderer_initiated_ = handle->IsRendererInitiated();
        has_user_gesture_ = handle->HasUserGesture();
      }
    }

    const std::optional<url::Origin>& initiator_origin() const {
      return initiator_origin_;
    }
    std::optional<bool> is_renderer_initiated() const {
      return is_renderer_initiated_;
    }
    std::optional<bool> has_user_gesture() const { return has_user_gesture_; }

   private:
    const GURL expected_;
    std::optional<url::Origin> initiator_origin_;
    std::optional<bool> is_renderer_initiated_;
    std::optional<bool> has_user_gesture_;
  } initiator_observer(tab, target_url);

  EXPECT_CALL(
      *mock_service,
      Invoke(testing::Field(
          &glic::GlicInvokeOptions::target,
          testing::Field(
              &glic::Target::surface,
              testing::VariantWith<glic::ExistingTab>(testing::Field(
                  &glic::ExistingTab::tab, testing::Eq(expected_handle)))))))
      .Times(1);

  content::TestNavigationObserver nav_observer(tab);
  EXPECT_EQ("success",
            ExecuteInvoke(tab, "", "web-continuity", "c_123", "t_456",
                          target_url.spec(), /*in_new_tab=*/false));
  nav_observer.Wait();

  EXPECT_EQ(1, browser()->tab_strip_model()->count());
  EXPECT_EQ(target_url, tab->GetLastCommittedURL());
  EXPECT_EQ(url::Origin::Create(GURL("https://gemini.google.com")),
            initiator_observer.initiator_origin());
  EXPECT_EQ(true, initiator_observer.is_renderer_initiated());
  EXPECT_EQ(true, initiator_observer.has_user_gesture());
}

IN_PROC_BROWSER_TEST_F(GlicMessagingWebContinuityBrowserTest,
                       InvokeWebContinuityWithPromptAutoSubmits) {
  auto interceptor = CreateMockPromptResponseInterceptor("continuity prompt");

  content::WebContents* tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(
      tab, GURL("https://gemini.google.com/empty.html")));

  glic::MockGlicKeyedService* mock_service =
      static_cast<glic::MockGlicKeyedService*>(
          glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                             /*create=*/true));
  ASSERT_TRUE(mock_service);

  EXPECT_CALL(*mock_service, Invoke(testing::_)).Times(0);
  EXPECT_CALL(
      *mock_service,
      InvokeWithAutoSubmit(
          testing::_,
          testing::AllOf(
              testing::Property(
                  &glic::GlicInvokeOptions::GetInvocationSource,
                  testing::Eq(glic::mojom::InvocationSource::kWebContinuity)),
              testing::Field(
                  &glic::GlicInvokeOptions::feature_mode,
                  testing::Eq(glic::mojom::FeatureMode::kWebContinuity)),
              testing::Field(
                  &glic::GlicInvokeOptions::fre_completion_wait_mode,
                  testing::Eq(glic::FreCompletionWaitMode::kDefault)),
              testing::Field(&glic::GlicInvokeOptions::prompts,
                             testing::ElementsAre("continuity prompt")))))
      .Times(1);

  EXPECT_EQ("success", ExecuteInvoke(tab, "p1", "web-continuity", "c_123"));
}

IN_PROC_BROWSER_TEST_F(GlicMessagingWebContinuityBrowserTest,
                       RejectsMissingUserGesture) {
  base::HistogramTester histogram_tester;
  content::WebContents* tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(
      tab, GURL("https://gemini.google.com/empty.html")));

  glic::MockGlicKeyedService* mock_service =
      static_cast<glic::MockGlicKeyedService*>(
          glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                             /*create=*/true));
  ASSERT_TRUE(mock_service);
  EXPECT_CALL(*mock_service, Invoke(testing::_)).Times(0);
  EXPECT_CALL(*mock_service, InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);

  EXPECT_EQ("local-missing-user-gesture",
            ExecuteInvoke(tab, "", "web-continuity", "c_123", "t_456",
                          "https://example.com/empty.html", /*in_new_tab=*/true,
                          content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
  histogram_tester.ExpectUniqueSample(
      "Glic.PrivateApi.PromptRetrievalResult",
      /*sample=*/17,  // kLocalMissingUserGesture
      1);
}

IN_PROC_BROWSER_TEST_F(GlicMessagingWebContinuityBrowserTest,
                       InvokeWebContinuityConsumesUserGestureOnReplay) {
  content::WebContents* tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(
      tab, GURL("https://gemini.google.com/empty.html")));

  glic::MockGlicKeyedService* mock_service =
      static_cast<glic::MockGlicKeyedService*>(
          glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                             /*create=*/true));
  ASSERT_TRUE(mock_service);
  EXPECT_CALL(*mock_service, Invoke(testing::_)).Times(1);
  EXPECT_CALL(*mock_service, InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);

  // Fire two `web-continuity` invoke messages inside a single user gesture.
  // Synchronous consumption of transient user activation in
  // `GlicPrivateInvokeFunction::Run()` ensures only the first succeeds and the
  // replayed second call is rejected with `local-missing-user-gesture`.
  std::string script = base::StringPrintf(
      R"(
      (async () => {
        const sendInvoke = (targetUrl) => new Promise((resolve) => {
          chrome.runtime.sendMessage(
              '%s', {type: 'glicPrivate.invoke', args: {
                promptId: '',
                invocationSource: 'web-continuity',
                conversationId: 'c_123',
                turnId: 't_456',
                targetUrl,
                inNewTab: true,
              }}, () => {
                if (chrome.runtime.lastError) {
                  resolve(chrome.runtime.lastError.message);
                } else {
                  resolve('success');
                }
              });
        });
        const results = await Promise.all([
          sendInvoke('https://example.com/empty.html?first'),
          sendInvoke('https://example.com/empty.html?second'),
        ]);
        return results.join(',');
      })()
      )",
      extension_misc::kGlicExtensionId);

  EXPECT_EQ("success,local-missing-user-gesture", content::EvalJs(tab, script));
  EXPECT_EQ(2, browser()->tab_strip_model()->count());
}

IN_PROC_BROWSER_TEST_F(GlicMessagingWebContinuityBrowserTest,
                       RejectsNonGeminiOriginAndSubframes) {
  glic::MockGlicKeyedService* mock_service =
      static_cast<glic::MockGlicKeyedService*>(
          glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                             /*create=*/true));
  ASSERT_TRUE(mock_service);
  EXPECT_CALL(*mock_service, Invoke(testing::_)).Times(0);
  EXPECT_CALL(*mock_service, InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);

  content::WebContents* tab =
      browser()->tab_strip_model()->GetActiveWebContents();

  // 1. A non-Gemini `externally_connectable` origin (www.google.com) can
  // connect to the extension, but must be rejected for `web-continuity`.
  ASSERT_TRUE(
      content::NavigateToURL(tab, GURL("https://www.google.com/empty.html")));
  EXPECT_EQ("local-invalid-document-id",
            ExecuteInvoke(tab, "", "web-continuity", "c_123", "t_456",
                          "https://example.com/empty.html",
                          /*in_new_tab=*/true));

  // 2. A subframe embedded inside gemini.google.com must also be rejected for
  // `web-continuity` (top-level main frame required).
  ASSERT_TRUE(content::NavigateToURL(
      tab, GURL("https://gemini.google.com/iframe.html")));
  ASSERT_TRUE(content::NavigateIframeToURL(
      tab, "test", GURL("https://gemini.google.com/empty.html")));
  content::RenderFrameHost* subframe =
      content::ChildFrameAt(tab->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  EXPECT_EQ("local-invalid-document-id",
            ExecuteInvoke(subframe, "", "web-continuity", "c_123", "t_456",
                          "https://example.com/empty.html",
                          /*in_new_tab=*/true));
  EXPECT_EQ(1, browser()->tab_strip_model()->count());

  // 3. Configuring `prefs::kGlicWebContinuityOriginatingHostUrlPreset` allows
  // a custom HTTPS development origin.
  g_browser_process->local_state()->SetString(
      glic::prefs::kGlicWebContinuityOriginatingHostUrlPreset,
      "https://www.google.com/");
  ASSERT_TRUE(
      content::NavigateToURL(tab, GURL("https://www.google.com/empty.html")));
  EXPECT_CALL(*mock_service, Invoke(testing::_)).Times(1);
  EXPECT_EQ("success", ExecuteInvoke(tab, "", "web-continuity", "c_123"));
  g_browser_process->local_state()->ClearPref(
      glic::prefs::kGlicWebContinuityOriginatingHostUrlPreset);
}

IN_PROC_BROWSER_TEST_F(GlicMessagingWebContinuityBrowserTest,
                       RejectsInvalidTargetUrl) {
  base::HistogramTester histogram_tester;
  content::WebContents* tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(
      tab, GURL("https://gemini.google.com/empty.html")));

  glic::MockGlicKeyedService* mock_service =
      static_cast<glic::MockGlicKeyedService*>(
          glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                             /*create=*/true));
  ASSERT_TRUE(mock_service);
  EXPECT_CALL(*mock_service, Invoke(testing::_)).Times(0);
  EXPECT_CALL(*mock_service, InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);

  // Non-HTTPS scheme.
  EXPECT_EQ("local-invalid-target-url",
            ExecuteInvoke(tab, "", "web-continuity", "c_123", std::nullopt,
                          "http://example.com/empty.html",
                          /*in_new_tab=*/true));
  // Empty string.
  EXPECT_EQ("local-invalid-target-url",
            ExecuteInvoke(tab, "", "web-continuity", "c_123", std::nullopt, "",
                          /*in_new_tab=*/true));
  // Unparsable URL.
  EXPECT_EQ("local-invalid-target-url",
            ExecuteInvoke(tab, "", "web-continuity", "c_123", std::nullopt,
                          "not a valid url", /*in_new_tab=*/true));
  // Exceeds 1024-character raw limit.
  const std::string long_url = "https://example.com/" + std::string(1010, 'a');
  EXPECT_EQ("local-invalid-target-url",
            ExecuteInvoke(tab, "", "web-continuity", "c_123", std::nullopt,
                          long_url, /*in_new_tab=*/true));
  // Within raw 1024-character limit, but exceeds 1024 characters after GURL
  // percent-encoding canonicalization (` ` -> `%20`, with a trailing non-space
  // character so `url::TrimURL` does not strip trailing ASCII spaces).
  const std::string canonicalized_long_url =
      "https://example.com/" + std::string(350, ' ') + "x";
  ASSERT_LE(canonicalized_long_url.size(), 1024u);
  EXPECT_EQ("local-invalid-target-url",
            ExecuteInvoke(tab, "", "web-continuity", "c_123", std::nullopt,
                          canonicalized_long_url, /*in_new_tab=*/true));
  // Combining `targetUrl` with `promptId` is disallowed.
  EXPECT_EQ("local-invalid-target-url",
            ExecuteInvoke(tab, "p1", "web-continuity", "c_123", std::nullopt,
                          "https://example.com/empty.html",
                          /*in_new_tab=*/true));
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
  histogram_tester.ExpectUniqueSample("Glic.PrivateApi.PromptRetrievalResult",
                                      /*sample=*/18,  // kLocalInvalidTargetUrl
                                      6);
}

class GlicWebContinuityEndToEndBrowserTest
    : public glic::GlicBrowserTestMixin<GlicPrivateApiTestBase> {
 public:
  GlicWebContinuityEndToEndBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{extensions_features::kApiGlicPrivate, {}},
         {extensions_features::kApiGlicAccessFromWebContinuity, {}},
         {extensions_features::kApiGlicAccessFromPromotionPage, {}}},
        {});
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    glic::GlicBrowserTestMixin<
        GlicPrivateApiTestBase>::SetUpBrowserContextKeyedServices(context);
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     &test_url_loader_factory_));
  }

  void SetUpOnMainThread() override {
    glic::GlicBrowserTestMixin<GlicPrivateApiTestBase>::SetUpOnMainThread();
    auto* identity_manager = IdentityManagerFactory::GetForProfile(profile());
    CoreAccountInfo primary =
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
    ASSERT_FALSE(primary.IsEmpty());
    identity_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    identity_adaptor_->identity_test_env()->SetTestURLLoaderFactory(
        &test_url_loader_factory_);
    identity_adaptor_->identity_test_env()->SetCookieAccounts(
        {{primary.email, primary.gaia}});
    identity_adaptor_->identity_test_env()->SetAutomaticIssueOfAccessTokens(
        true);
  }

  void TearDownOnMainThread() override {
    identity_adaptor_.reset();
    glic::GlicBrowserTestMixin<GlicPrivateApiTestBase>::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
};

IN_PROC_BROWSER_TEST_F(
    GlicWebContinuityEndToEndBrowserTest,
    UnconsentedNewTabAttachesAutoPinsAndRecordsWebHandoffMetric) {
  base::HistogramTester histogram_tester;

  // Mark the profile as unconsented (`kNotStarted`) to verify `kWebContinuity`
  // opens the panel without stalling on FRE completion (`kNever`).
  glic::SetFRECompletion(profile(), glic::prefs::FreStatus::kNotStarted);
  ASSERT_FALSE(glic::GlicEnabling::HasConsentedForProfile(profile()));

  ASSERT_TRUE(content::NavigateToURL(
      GetActiveWebContents(), GURL("https://gemini.google.com/empty.html")));

  // Rejects `targetUrl` on non-`web-continuity` invocation sources.
  EXPECT_EQ(
      "local-invalid-target-url",
      ExecuteInvoke(GetActiveWebContents(), "", "promotion-page", std::nullopt,
                    std::nullopt, "https://example.com/empty.html",
                    /*in_new_tab=*/true));

  const GURL target_url("https://example.com/empty.html");
  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();

  EXPECT_EQ("success",
            ExecuteInvoke(GetActiveWebContents(), "", "web-continuity", "c_123",
                          "t_456", target_url.spec(), /*in_new_tab=*/true));
  nav_observer.Wait();

  ASSERT_EQ(2, GetTabListInterface()->GetTabCount());
  tabs::TabInterface* new_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(target_url, new_tab->GetContents()->GetLastCommittedURL());

  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen(new_tab));
  EXPECT_EQ("c_123", instance->conversation_id());
  EXPECT_TRUE(instance->GetSharingManager()->IsTabPinned(new_tab->GetHandle()));

  SimulateUserInputSubmitted(instance);
  histogram_tester.ExpectUniqueSample(
      "Glic.Instance.AutoOpenedPanel.FirstAction.WebHandoff",
      glic::DaisyChainFirstAction::kInputSubmitted, 1);
}

class GlicMessagingContextualTasksSidePanelBrowserTest
    : public GlicMessagingMockServiceBrowserTest {
 public:
  GlicMessagingContextualTasksSidePanelBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{contextual_tasks::kContextualTasks, {}},
         {contextual_tasks::kContextualTasksRearchitecture, {}},
         {contextual_tasks::kContextualTasksSidePanelRearchitecture, {}},
         {extensions_features::kApiGlicPrivate, {}},
         {extensions_features::kApiGlicAccessFromGoogleWebpage, {}},
         {features::kGlicActor, {}},
         {features::kGlicActorPolicyControlExemption, {}}},
        {});
  }

 protected:
  content::WebContents* OpenSidePanelAndWaitForGooglePage() {
    auto panel_contents_owned = content::WebContents::Create(
        content::WebContents::CreateParams(profile()));
    content::WebContents* panel_contents = panel_contents_owned.get();
    extensions::TabHelper::CreateForWebContents(panel_contents);
    EXPECT_TRUE(content::NavigateToURL(
        panel_contents, GURL("https://www.google.com/empty.html")));

    auto* tasks_service =
        contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
            profile());
    EXPECT_TRUE(tasks_service);
    if (!tasks_service) {
      return nullptr;
    }
    base::Uuid task_id = tasks_service->CreateTask().GetTaskId();
    auto* panel_controller =
        contextual_tasks::ContextualTasksPanelController::From(browser());
    EXPECT_TRUE(panel_controller);
    if (!panel_controller) {
      return nullptr;
    }
    panel_controller->TransferWebContentsFromTab(
        task_id, std::move(panel_contents_owned));
    EXPECT_EQ(nullptr,
              tabs::TabInterface::MaybeGetFromContents(panel_contents));
    EXPECT_TRUE(
        contextual_tasks::ContextualTasksPanelController::IsWebContentsInPanel(
            panel_contents));
    return panel_contents;
  }
};

IN_PROC_BROWSER_TEST_F(GlicMessagingContextualTasksSidePanelBrowserTest,
                       InvokeFromSidePanelInNewTab) {
  content::WebContents* panel_contents = OpenSidePanelAndWaitForGooglePage();
  ASSERT_TRUE(panel_contents);
  auto interceptor = CreateMockPromptResponseInterceptor("test prompt");

  auto* mock_service = static_cast<glic::MockGlicKeyedService*>(
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                         /*create=*/true));
  ASSERT_TRUE(mock_service);

  BrowserWindowInterface* expected_window = browser();
  EXPECT_CALL(
      *mock_service,
      InvokeWithAutoSubmit(
          testing::_,
          testing::AllOf(
              testing::Property(
                  &glic::GlicInvokeOptions::GetInvocationSource,
                  testing::Eq(glic::mojom::InvocationSource::kUniversalCart)),
              testing::Field(
                  &glic::GlicInvokeOptions::target,
                  testing::Field(
                      &glic::Target::surface,
                      testing::VariantWith<glic::NewTab>(
                          testing::Field(&glic::NewTab::window,
                                         testing::Eq(expected_window))))))))
      .Times(1);

  EXPECT_EQ("success",
            ExecuteInvoke(panel_contents, "TEST_PROMPT_ID", "universal-cart",
                          std::nullopt, std::nullopt, std::nullopt,
                          /*in_new_tab=*/true));
}

IN_PROC_BROWSER_TEST_F(GlicMessagingContextualTasksSidePanelBrowserTest,
                       InvokeFromSidePanelWithoutNewTabFails) {
  content::WebContents* panel_contents = OpenSidePanelAndWaitForGooglePage();
  ASSERT_TRUE(panel_contents);
  auto interceptor = CreateMockPromptResponseInterceptor("test prompt");

  auto* mock_service = static_cast<glic::MockGlicKeyedService*>(
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                         /*create=*/true));
  ASSERT_TRUE(mock_service);

  EXPECT_CALL(*mock_service, InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);

  EXPECT_EQ("local-no-active-tab",
            ExecuteInvoke(panel_contents, "TEST_PROMPT_ID", "universal-cart"));
}

IN_PROC_BROWSER_TEST_F(GlicMessagingContextualTasksSidePanelBrowserTest,
                       InvokeFromNonPanelWebContentsInNewTabFails) {
  auto non_panel_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  extensions::TabHelper::CreateForWebContents(non_panel_contents.get());
  ASSERT_TRUE(content::NavigateToURL(
      non_panel_contents.get(), GURL("https://www.google.com/empty.html")));
  webui::SetBrowserWindowInterface(non_panel_contents.get(), browser());
  ASSERT_EQ(nullptr,
            tabs::TabInterface::MaybeGetFromContents(non_panel_contents.get()));
  ASSERT_FALSE(
      contextual_tasks::ContextualTasksPanelController::IsWebContentsInPanel(
          non_panel_contents.get()));

  auto interceptor = CreateMockPromptResponseInterceptor("test prompt");

  auto* mock_service = static_cast<glic::MockGlicKeyedService*>(
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                         /*create=*/true));
  ASSERT_TRUE(mock_service);

  EXPECT_CALL(*mock_service, InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);

  EXPECT_EQ("local-no-active-tab",
            ExecuteInvoke(non_panel_contents.get(), "TEST_PROMPT_ID",
                          "universal-cart", std::nullopt, std::nullopt,
                          std::nullopt, /*in_new_tab=*/true));
}

#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace extensions
