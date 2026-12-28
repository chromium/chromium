// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/devtools_ui_bindings.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/base64.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/json/values_util.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_file_util.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/devtools/devtools_dispatch_http_request_params.h"
#include "chrome/browser/devtools/devtools_http_service_handler.h"
#include "chrome/browser/devtools/devtools_http_service_registry.h"
#include "chrome/browser/devtools/features.h"
#include "chrome/browser/download/chrome_download_manager_delegate.h"
#include "chrome/browser/download/download_core_service.h"
#include "chrome/browser/download/download_core_service_factory.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/metrics/structured/test/test_structured_metrics_recorder.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/test/test_sync_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/url_loader_interceptor.h"
#include "content/public/test/web_contents_tester.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/dialog_model_host.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/test/test_dialog_model_host.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/native_theme/os_settings_provider.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog_factory.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/render_process_host.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension_builder.h"
#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/flags/android/chrome_feature_list.h"
#endif
#endif

using testing::_;

class DevToolsUIBindingsTest : public testing::Test {};

class DevToolsUIBindingsLoadNetworkResourceTest : public testing::Test {
 public:
  bool GetDevicesUpdatesEnabled() {
    return bindings_->devices_updates_enabled_;
  }
  bool HasPendingRemoteSaveDialog() const {
    return bindings_->pending_remote_save_dialog_;
  }
  bool IsFileSystemAdded(const std::string& file_system_path) const {
    return bindings_->file_helper_.IsFileSystemAdded(file_system_path);
  }
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    bindings_ = std::make_unique<DevToolsUIBindings>(web_contents_);
  }

  content::WebContents* web_contents() { return web_contents_; }
  DevToolsUIBindings* bindings() { return bindings_.get(); }

  void CallLoadNetworkResource(const std::string& url,
                               const std::string& headers,
                               int stream_id,
                               DevToolsUIBindings::DispatchCallback callback) {
    bindings_->LoadNetworkResource(std::move(callback), url, headers,
                                   stream_id);
  }

  base::Value DispatchMessage(const std::string& method,
                              base::ListValue params = {}) {
    base::RunLoop run_loop;
    base::Value result;
    EXPECT_TRUE(bindings_->embedder_message_dispatcher_->Dispatch(
        base::BindLambdaForTesting([&](const base::Value* value) {
          if (value) {
            result = value->Clone();
          }
          run_loop.Quit();
        }),
        method, params));
    run_loop.Run();
    return result;
  }

  bool DispatchMessageAsync(const std::string& method,
                            const base::ListValue& params,
                            DevToolsUIBindings::DispatchCallback callback) {
    return bindings_->embedder_message_dispatcher_->Dispatch(
        std::move(callback), method, params);
  }

  bool DispatchEmbedderMessage(const std::string& method,
                               const base::ListValue& params) {
    return bindings_->embedder_message_dispatcher_->Dispatch(base::DoNothing(),
                                                             method, params);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_;
  std::unique_ptr<DevToolsUIBindings> bindings_;
};

class MockDevToolsUIBindingsDelegate : public DevToolsUIBindings::Delegate {
 public:
  explicit MockDevToolsUIBindingsDelegate(
      content::WebContents* inspected_web_contents)
      : inspected_web_contents_(inspected_web_contents) {}

  content::WebContents* GetInspectedWebContents() override {
    return inspected_web_contents_;
  }
  void ActivateWindow() override {}
  void CloseWindow() override {}
  void Inspect(scoped_refptr<content::DevToolsAgentHost> host) override {}
  void SetInspectedPageBounds(const gfx::Rect& rect) override {}
  void InspectElementCompleted() override {}
  void SetIsDocked(bool is_docked) override {}
  void OpenInNewTab(const std::string& url,
                    const std::optional<std::string>& initiator_id) override {}
  void OpenSearchResultsInNewTab(const std::string& query) override {}
  void SetWhitelistedShortcuts(const std::string& message) override {}
  void SetEyeDropperActive(bool active) override {}
  void OpenNodeFrontend() override {}
  void InspectedContentsClosing() override {}
  void OnLoadCompleted() override {}
  void ReadyForTest() override {}
  void ConnectionReady() override {}
  void SetOpenNewWindowForPopups(bool value) override {}
  infobars::ContentInfoBarManager* GetInfoBarManager() override {
    return nullptr;
  }
  void RenderProcessGone(bool crashed) override {}
  void ShowCertificateViewer(const std::string& cert_chain) override {}
  int GetDockStateForLogging() override { return 0; }
  int GetOpenedByForLogging() override { return 0; }
  int GetClosedByForLogging() override { return 0; }

 private:
  raw_ptr<content::WebContents> inspected_web_contents_;
};

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       RestrictsPrivilegedMethodsFromRemoteFrontend) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("devtools://devtools-remote/remote/serve_file/inspector.html"));

  // Should be blocked by dispatcher without enabling device updates.
  DispatchMessage("setDevicesUpdatesEnabled", base::ListValue().Append(true));

  EXPECT_FALSE(GetDevicesUpdatesEnabled());
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       RemoteFrontendCannotReadPreferences) {
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kDevToolsPreferences);
    update->Set("script-snippets", "secret");
  }

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/"
           "inspector.html"));

  base::Value prefs_result = DispatchMessage("getPreferences");
  ASSERT_TRUE(prefs_result.is_dict());
  EXPECT_TRUE(prefs_result.GetDict().empty());

  base::Value pref_result = DispatchMessage(
      "getPreference", base::ListValue().Append("script-snippets"));
  EXPECT_TRUE(pref_result.is_none());
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       RemoteFrontendCannotWritePreferences) {
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kDevToolsPreferences);
    update->Set("script-snippets", "secret");
  }

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/"
           "inspector.html"));

  DispatchMessage(
      "setPreference",
      base::ListValue().Append("script-snippets").Append("overwritten"));
  DispatchMessage("setPreference",
                  base::ListValue().Append("new-pref").Append("value"));
  DispatchMessage("removePreference",
                  base::ListValue().Append("script-snippets"));
  DispatchMessage("clearPreferences");

  const base::DictValue& dict =
      profile_->GetPrefs()->GetDict(prefs::kDevToolsPreferences);
  EXPECT_EQ(dict.size(), 1u);
  ASSERT_NE(dict.FindString("script-snippets"), nullptr);
  EXPECT_EQ(*dict.FindString("script-snippets"), "secret");
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       RemoteFrontendCannotEnableSync) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/"
           "inspector.html"));

  DispatchMessage("setPreference",
                  base::ListValue().Append("sync-preferences").Append("true"));
  EXPECT_FALSE(
      profile_->GetPrefs()->GetBoolean(prefs::kDevToolsSyncPreferences));

  DispatchMessage("registerPreference",
                  base::ListValue()
                      .Append("synced-pref")
                      .Append(base::DictValue().Set("synced", true)));
  DispatchMessage("setPreference",
                  base::ListValue().Append("synced-pref").Append("value"));

  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(prefs::kDevToolsSyncedPreferencesSyncEnabled)
                  .empty());
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(prefs::kDevToolsSyncedPreferencesSyncDisabled)
                  .empty());
  EXPECT_TRUE(
      profile_->GetPrefs()->GetDict(prefs::kDevToolsPreferences).empty());
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       RemoteFrontendGetSyncInformationIsRedacted) {
  signin::IdentityTestEnvironment identity_test_env;
  SyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext*) {
        return static_cast<std::unique_ptr<KeyedService>>(
            std::make_unique<syncer::TestSyncService>());
      }));
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  AccountInfo account_info = identity_test_env.MakePrimaryAccountAvailable(
      "sync@devtools.dev", signin::ConsentLevel::kSignin);
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin,
                            account_info.GetCoreAccountInfo());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/"
           "inspector.html"));

  base::Value result_val = DispatchMessage("getSyncInformation");
  ASSERT_TRUE(result_val.is_dict());
  const base::DictValue& result = result_val.GetDict();

  EXPECT_EQ(result.FindBool("isSyncActive"), false);
  EXPECT_EQ(result.Find("accountEmail"), nullptr);
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       LocalFrontendPreferencesStillWork) {
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kDevToolsPreferences);
    update->Set("script-snippets", "secret");
  }

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("devtools://devtools/bundled/inspector.html"));

  base::Value prefs_val = DispatchMessage("getPreferences");
  ASSERT_TRUE(prefs_val.is_dict());
  const base::DictValue& prefs_result = prefs_val.GetDict();

  ASSERT_NE(prefs_result.FindString("script-snippets"), nullptr);
  EXPECT_EQ(*prefs_result.FindString("script-snippets"), "secret");

  DispatchMessage(
      "setPreference",
      base::ListValue().Append("new-pref").Append("persisted-value"));
  const base::DictValue& dict =
      profile_->GetPrefs()->GetDict(prefs::kDevToolsPreferences);
  ASSERT_NE(dict.FindString("new-pref"), nullptr);
  EXPECT_EQ(*dict.FindString("new-pref"), "persisted-value");
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       LocalToRemoteNavigationRevokesAccess) {
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kDevToolsPreferences);
    update->Set("script-snippets", "secret");
  }

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("devtools://devtools/bundled/inspector.html"));

  {
    base::Value prefs_val = DispatchMessage("getPreferences");
    ASSERT_TRUE(prefs_val.is_dict());
    const base::DictValue& prefs_result = prefs_val.GetDict();
    ASSERT_NE(prefs_result.FindString("script-snippets"), nullptr);
    EXPECT_EQ(*prefs_result.FindString("script-snippets"), "secret");
  }

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/"
           "inspector.html"));

  {
    base::Value prefs_result = DispatchMessage("getPreferences");
    ASSERT_TRUE(prefs_result.is_dict());
    EXPECT_TRUE(prefs_result.GetDict().empty());
  }

  {
    base::Value pref_result = DispatchMessage(
        "getPreference", base::ListValue().Append("script-snippets"));
    EXPECT_TRUE(pref_result.is_none());
  }
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       AllowsFileSchemeFromRemoteFrontendWithFlag) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kAllowUnsafeDevToolsRemoteFileLoading);

  GURL remote_url(
      "devtools://devtools-remote/remote/serve_rev/@12345/inspector.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             remote_url);

  base::RunLoop run_loop;
  base::DictValue result;

  CallLoadNetworkResource(
      "file:///etc/passwd", "", 0,
      base::BindLambdaForTesting([&](const base::Value* value) {
        result = value->GetDict().Clone();
        run_loop.Quit();
      }));
  run_loop.Run();

  auto* msg = result.FindString("messageOverride");
  EXPECT_EQ(msg, nullptr);
  EXPECT_NE(result.FindInt("statusCode"), 403);
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       AllowsFileSchemeFromLocalFrontends) {
  std::vector<GURL> local_urls = {
      GURL("devtools://devtools/bundled/devtools_app.html"),
      GURL("devtools://devtools/custom/inspector.html"),
      GURL("devtools://devtools/blank")};

  for (const GURL& local_url : local_urls) {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                               local_url);

    base::RunLoop run_loop;
    base::DictValue result;

    CallLoadNetworkResource(
        "file:///etc/passwd", "", 0,
        base::BindLambdaForTesting([&](const base::Value* value) {
          result = value->GetDict().Clone();
          run_loop.Quit();
        }));
    run_loop.Run();

    auto* msg = result.FindString("messageOverride");
    EXPECT_EQ(msg, nullptr);
    EXPECT_NE(result.FindInt("statusCode"), 403);
  }
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       ClearExtensionsAPIOnNavigatingAway) {
  // Navigate to a valid local DevTools URL first.
  GURL devtools_url("devtools://devtools/bundled/devtools_app.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             devtools_url);
  bindings()->RegisterExtensionsAPIForTesting("http://example.test", "script");
  EXPECT_EQ(bindings()->GetExtensionsAPIForTesting().size(), 1u);

  // Navigate away to a non-DevTools URL.
  GURL print_url("https://example.test");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             print_url);
  EXPECT_TRUE(bindings()->GetExtensionsAPIForTesting().empty());
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       RestrictsExtensionsAPIForRemoteFrontend) {
  GURL local_url("devtools://devtools/bundled/devtools_app.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             local_url);
  bindings()->RegisterExtensionsAPIForTesting("chrome-extension://abc", "x");
  EXPECT_EQ(bindings()->GetExtensionsAPIForTesting().size(), 1u);

  // Navigating from a local frontend to a remote frontend clears registered
  // extension APIs, and subsequent registrations on the remote frontend are
  // ignored.
  GURL remote_url(
      "devtools://devtools-remote/remote/serve_rev/@12345/inspector.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             remote_url);
  EXPECT_TRUE(bindings()->GetExtensionsAPIForTesting().empty());

  bindings()->RegisterExtensionsAPIForTesting("chrome-extension://abc", "x");
  EXPECT_TRUE(bindings()->GetExtensionsAPIForTesting().empty());
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       BlocksFileSchemeFromUntrustedFrontends) {
  std::vector<GURL> untrusted_urls = {
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/"
           "inspector.html"),
      GURL("https://chrome-devtools-frontend.appspot.com/serve_rev/@12345/"
           "inspector.html"),
      GURL("https://example.com/index.html")};

  // Set up inspected WebContents to be a local file.
  content::WebContents* inspected_web_contents =
      web_contents_factory_.CreateWebContents(profile_.get());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      inspected_web_contents, GURL("file:///tmp/index.html"));

  auto delegate =
      std::make_unique<MockDevToolsUIBindingsDelegate>(inspected_web_contents);
  bindings()->SetDelegate(delegate.release());

  for (const GURL& untrusted_url : untrusted_urls) {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                               untrusted_url);

    base::RunLoop run_loop;
    base::DictValue result;

    CallLoadNetworkResource(
        "file:///etc/passwd", "", 0,
        base::BindLambdaForTesting([&](const base::Value* value) {
          result = value->GetDict().Clone();
          run_loop.Quit();
        }));
    run_loop.Run();

    EXPECT_EQ(result.FindInt("statusCode"), 403);
    ASSERT_NE(result.FindString("messageOverride"), nullptr);
    EXPECT_EQ(*result.FindString("messageOverride"),
              "Local file loading is restricted for remote DevTools. Use "
              "--allow-unsafe-devtools-remote-file-loading to enable it.");
  }
}

TEST_F(DevToolsUIBindingsLoadNetworkResourceTest,
       UsesInspectedPageAsRequestInitiator) {
  const GURL inspected_url("http://a.test/page.html");
  const GURL resource_url("http://b.test/source.map");

  content::WebContents* inspected_web_contents =
      web_contents_factory_.CreateWebContents(profile_.get());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      inspected_web_contents, inspected_url);
  auto delegate =
      std::make_unique<MockDevToolsUIBindingsDelegate>(inspected_web_contents);
  bindings()->SetDelegate(delegate.release());

  std::optional<network::ResourceRequest> captured_request;
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        captured_request = params->url_request;
        content::URLLoaderInterceptor::WriteResponse(
            "HTTP/1.1 200 OK\n\n", "{}", params->client.get());
        return true;
      }));

  base::RunLoop run_loop;
  CallLoadNetworkResource(
      resource_url.spec(), "", 0,
      base::BindLambdaForTesting(
          [&](const base::Value*) { run_loop.Quit(); }));
  run_loop.Run();

  ASSERT_TRUE(captured_request.has_value());
  EXPECT_EQ(captured_request->url, resource_url);
  const url::Origin inspected_origin = url::Origin::Create(inspected_url);
  EXPECT_EQ(captured_request->request_initiator, inspected_origin);
  EXPECT_TRUE(captured_request->site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromOrigin(inspected_origin)));
  EXPECT_FALSE(captured_request->site_for_cookies.IsFirstParty(resource_url));
}

class DevToolsUIBindingsAutomaticFileSystemTest
    : public DevToolsUIBindingsLoadNetworkResourceTest {
 public:
  void SetUp() override {
    DevToolsUIBindingsLoadNetworkResourceTest::SetUp();
    // Disable preloading so simulated navigations to localhost do not
    // preconnect a socket on the UI thread, which crashes on Android where
    // the in-process network service shares the UI thread.
    prefetch::SetPreloadPagesState(profile_->GetPrefs(),
                                   prefetch::PreloadPagesState::kNoPreloading);
    ASSERT_TRUE(
        temp_dir_.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
    path_str_ = temp_dir_.GetPath().AsUTF8Unsafe();
    uuid_str_ = base::Uuid::GenerateRandomV4().AsLowercaseString();
    {
      ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                  prefs::kDevToolsFileSystemPaths);
      update->Set(path_str_, uuid_str_);
    }

    const GURL frontend_url("devtools://devtools/bundled/devtools_app.html");
    bindings_.reset();
    content::WebContentsTester::For(web_contents())
        ->NavigateAndCommit(frontend_url);
    bindings_ = std::make_unique<DevToolsUIBindings>(web_contents());
    content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
        ->InitializeRenderFrameIfNeeded();
    content::MockNavigationHandle frontend_handle(
        frontend_url, web_contents()->GetPrimaryMainFrame());
    frontend_handle.set_is_in_primary_main_frame(true);
    frontend_handle.set_is_renderer_initiated(false);
    bindings()->ReadyToCommitNavigationForTesting(&frontend_handle);
    ASSERT_TRUE(bindings()->has_frontend_host_for_testing());
    // Request file systems so DevToolsFileHelper initializes its watcher.
    DispatchMessage("requestFileSystems");
  }

  void TearDown() override {
    // Destroy bindings before temp_dir_ so DevToolsFileWatcher stops watching
    // the directory before ScopedTempDir removes it.
    bindings_.reset();
    inspected_web_contents_ = nullptr;
    DevToolsUIBindingsLoadNetworkResourceTest::TearDown();
  }

 protected:
  void EnsureInspectedWebContents() {
    if (!inspected_web_contents_) {
      inspected_web_contents_ =
          web_contents_factory_.CreateWebContents(profile_.get());
      auto delegate = std::make_unique<MockDevToolsUIBindingsDelegate>(
          inspected_web_contents_);
      bindings()->SetDelegate(delegate.release());
    }
  }

  void NavigateInspectedPage(const GURL& url) {
    EnsureInspectedWebContents();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        inspected_web_contents_, url);
  }

  std::optional<bool> ConnectKnownAutomaticFileSystem() {
    return DispatchConnectAutomaticFileSystem(uuid_str_,
                                              /*add_if_missing=*/false);
  }

  std::optional<bool> ConnectNewAutomaticFileSystem() {
    const std::string new_uuid =
        base::Uuid::GenerateRandomV4().AsLowercaseString();
    return DispatchConnectAutomaticFileSystem(new_uuid,
                                              /*add_if_missing=*/true);
  }

  void DisconnectAutomaticFileSystem() {
    DispatchMessage("disconnectAutomaticFileSystem",
                    base::ListValue().Append(path_str_));
  }

  bool StartConnectKnownAutomaticFileSystem(
      base::OnceCallback<void(std::optional<bool>)> callback) {
    return StartConnectAutomaticFileSystem(uuid_str_, /*add_if_missing=*/false,
                                           std::move(callback));
  }

  base::ScopedTempDir temp_dir_;
  std::string path_str_;
  std::string uuid_str_;
  raw_ptr<content::WebContents> inspected_web_contents_ = nullptr;

 private:
  bool StartConnectAutomaticFileSystem(
      const std::string& uuid,
      bool add_if_missing,
      base::OnceCallback<void(std::optional<bool>)> callback) {
    return DispatchMessageAsync(
        "connectAutomaticFileSystem",
        base::ListValue().Append(path_str_).Append(uuid).Append(add_if_missing),
        base::BindOnce(
            [](base::OnceCallback<void(std::optional<bool>)> callback,
               const base::Value* value) {
              std::optional<bool> success;
              if (value && value->is_dict()) {
                success = value->GetDict().FindBool("success");
              }
              std::move(callback).Run(success);
            },
            std::move(callback)));
  }

  std::optional<bool> DispatchConnectAutomaticFileSystem(
      const std::string& uuid,
      bool add_if_missing) {
    base::test::TestFuture<std::optional<bool>> result;
    EXPECT_TRUE(StartConnectAutomaticFileSystem(uuid, add_if_missing,
                                                result.GetCallback()));
    return result.Get();
  }
};

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsWithoutInspectedWebContents) {
  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest, RejectsNonLocalhostOrigin) {
  NavigateInspectedPage(GURL("https://example.com/index.html"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsAddIfMissingForNonLocalhostOrigin) {
  NavigateInspectedPage(GURL("https://example.com/index.html"));

  EXPECT_EQ(ConnectNewAutomaticFileSystem(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsOpaqueOriginOnLocalhost) {
  EnsureInspectedWebContents();
  auto simulator = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("http://localhost:8080/index.html"), inspected_web_contents_);
  auto headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  headers->AddHeader("Content-Security-Policy", "sandbox");
  simulator->SetResponseHeaders(headers);
  simulator->Commit();
  ASSERT_TRUE(inspected_web_contents_->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .opaque());

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest, RejectsFileUrl) {
  NavigateInspectedPage(GURL("file://localhost/tmp/index.html"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsBundledDevToolsWithoutDebugFrontendFlag) {
  NavigateInspectedPage(GURL("devtools://devtools/bundled/devtools_app.html"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsBundledDevToolsWithFalseDebugFrontendFlag) {
  NavigateInspectedPage(GURL(
      "devtools://devtools/bundled/devtools_app.html?debugFrontend=false"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsCustomDevToolsEvenWithDebugFrontendFlag) {
  NavigateInspectedPage(
      GURL("devtools://devtools/custom/inspector.html?debugFrontend=true"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsBundledPrefixLookalikeDevToolsUrl) {
  NavigateInspectedPage(
      GURL("devtools://devtools/bundled_other/devtools_app.html"
           "?debugFrontend=true"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsRemoteFrontendOnLocalhostOrigin) {
  NavigateInspectedPage(GURL("http://localhost:8080/index.html"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("devtools://devtools-remote/remote/serve_rev/@12345/"
                           "inspector.html"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsIfInspectedPageNavigatesAwayDuringConnect) {
  NavigateInspectedPage(GURL("http://localhost:8080/index.html"));

  base::test::TestFuture<std::optional<bool>> result;
  ASSERT_TRUE(StartConnectKnownAutomaticFileSystem(result.GetCallback()));
  ASSERT_FALSE(result.IsReady());
  NavigateInspectedPage(GURL("https://example.com/index.html"));

  EXPECT_EQ(result.Get(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsIfInspectedPageNavigatesToDifferentLocalhostOriginDuringConnect) {
  NavigateInspectedPage(GURL("http://localhost:8080/index.html"));

  base::test::TestFuture<std::optional<bool>> result;
  ASSERT_TRUE(StartConnectKnownAutomaticFileSystem(result.GetCallback()));
  ASSERT_FALSE(result.IsReady());
  NavigateInspectedPage(GURL("http://localhost:9090/index.html"));

  EXPECT_EQ(result.Get(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       AllowsIfInspectedPageNavigatesSameOriginDuringConnect) {
  NavigateInspectedPage(GURL("http://localhost:8080/index.html"));

  base::test::TestFuture<std::optional<bool>> result;
  ASSERT_TRUE(StartConnectKnownAutomaticFileSystem(result.GetCallback()));
  ASSERT_FALSE(result.IsReady());
  NavigateInspectedPage(GURL("http://localhost:8080/other.html"));

  EXPECT_EQ(result.Get(), true);
  EXPECT_TRUE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsIfFrontendBecomesRemoteDuringConnect) {
  NavigateInspectedPage(GURL("http://localhost:8080/index.html"));

  base::test::TestFuture<std::optional<bool>> result;
  ASSERT_TRUE(StartConnectKnownAutomaticFileSystem(result.GetCallback()));
  ASSERT_FALSE(result.IsReady());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("devtools://devtools-remote/remote/serve_rev/@12345/"
                           "inspector.html"));

  EXPECT_EQ(result.Get(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       RejectsIfDebugFrontendFlagRemovedDuringConnect) {
  NavigateInspectedPage(
      GURL("devtools://devtools/bundled/devtools_app.html?debugFrontend=true"));

  base::test::TestFuture<std::optional<bool>> result;
  ASSERT_TRUE(StartConnectKnownAutomaticFileSystem(result.GetCallback()));
  ASSERT_FALSE(result.IsReady());
  NavigateInspectedPage(GURL("devtools://devtools/bundled/devtools_app.html"));

  EXPECT_EQ(result.Get(), false);
  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest, AllowsLocalhostOrigin) {
  NavigateInspectedPage(GURL("http://localhost:8080/index.html"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), true);
  EXPECT_TRUE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       AllowsLocalhostSubdomainOrigin) {
  NavigateInspectedPage(GURL("http://app.localhost:8080/index.html"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), true);
  EXPECT_TRUE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest, AllowsIpv4LoopbackOrigin) {
  NavigateInspectedPage(GURL("http://127.0.0.1:8080/index.html"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), true);
  EXPECT_TRUE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest, AllowsIpv6LoopbackOrigin) {
  NavigateInspectedPage(GURL("http://[::1]:8080/index.html"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), true);
  EXPECT_TRUE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       AllowsBundledDevToolsWithDebugFrontendFlag) {
  NavigateInspectedPage(
      GURL("devtools://devtools/bundled/devtools_app.html?debugFrontend=true"));

  EXPECT_EQ(ConnectKnownAutomaticFileSystem(), true);
  EXPECT_TRUE(IsFileSystemAdded(path_str_));
}

TEST_F(DevToolsUIBindingsAutomaticFileSystemTest,
       AllowsDisconnectAfterNavigatingAwayFromLocalhost) {
  NavigateInspectedPage(GURL("http://localhost:8080/index.html"));
  ASSERT_EQ(ConnectKnownAutomaticFileSystem(), true);
  ASSERT_TRUE(IsFileSystemAdded(path_str_));

  NavigateInspectedPage(GURL("https://example.com/index.html"));
  DisconnectAutomaticFileSystem();

  EXPECT_FALSE(IsFileSystemAdded(path_str_));
}

class DevToolsUIBindingsFileSaveTest
    : public DevToolsUIBindingsLoadNetworkResourceTest {
 public:
  void SetUp() override {
    DevToolsUIBindingsLoadNetworkResourceTest::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    DownloadCoreServiceFactory::GetForBrowserContext(profile_.get())
        ->SetDownloadManagerDelegateForTesting(
            std::make_unique<ChromeDownloadManagerDelegate>(profile_.get()));
    DownloadPrefs::FromBrowserContext(profile_.get())
        ->SetDownloadPath(temp_dir_.GetPath());
  }

  void TearDown() override {
    DownloadCoreServiceFactory::GetForBrowserContext(profile_.get())
        ->SetDownloadManagerDelegateForTesting(nullptr);
    DevToolsUIBindingsLoadNetworkResourceTest::TearDown();
  }

 protected:
  static base::ListValue MakeSaveParams(const std::string& url,
                                        const std::string& content,
                                        bool save_as) {
    base::ListValue params;
    params.Append(url);
    params.Append(content);
    params.Append(save_as);
    params.Append(false);  // is_base64
    return params;
  }

  static base::ListValue MakeAppendParams(const std::string& url,
                                          const std::string& content) {
    base::ListValue params;
    params.Append(url);
    params.Append(content);
    return params;
  }

  static std::string ReadFile(const base::FilePath& path) {
    std::string content;
    base::ReadFileToString(path, &content);
    return content;
  }

  base::ScopedTempDir temp_dir_;
};

class HoldOpenSelectFileDialog : public ui::SelectFileDialog {
 public:
  HoldOpenSelectFileDialog(int* open_count,
                           Listener* listener,
                           std::unique_ptr<ui::SelectFilePolicy> policy)
      : ui::SelectFileDialog(listener, std::move(policy)),
        open_count_(open_count) {}

  void CompleteWith(const base::FilePath& path) {
    if (listener_) {
      listener_->FileSelected(ui::SelectedFileInfo(path), 0);
    }
  }

 protected:
  void SelectFileImpl(Type,
                      const std::u16string&,
                      const base::FilePath&,
                      const FileTypeInfo*,
                      int,
                      const base::FilePath::StringType&,
                      gfx::NativeWindow,
                      const GURL*) override {
    ++(*open_count_);
  }
  bool IsRunning(gfx::NativeWindow) const override { return false; }
  void ListenerDestroyed() override { listener_ = nullptr; }
  bool HasMultipleFileTypeChoicesImpl() override { return false; }

 private:
  ~HoldOpenSelectFileDialog() override = default;

  raw_ptr<int> open_count_;
};

class HoldOpenSelectFileDialogFactory : public ui::SelectFileDialogFactory {
 public:
  explicit HoldOpenSelectFileDialogFactory(
      int* open_count,
      scoped_refptr<HoldOpenSelectFileDialog>* last_dialog)
      : open_count_(open_count), last_dialog_(last_dialog) {}

  ui::SelectFileDialog* Create(
      ui::SelectFileDialog::Listener* listener,
      std::unique_ptr<ui::SelectFilePolicy> policy) override {
    auto dialog = base::MakeRefCounted<HoldOpenSelectFileDialog>(
        open_count_, listener, std::move(policy));
    *last_dialog_ = dialog;
    return dialog.get();
  }

 private:
  raw_ptr<int> open_count_;
  raw_ptr<scoped_refptr<HoldOpenSelectFileDialog>> last_dialog_;
};

TEST_F(DevToolsUIBindingsFileSaveTest, RemoteFrontendCanSaveAndAppendToFile) {
  const base::FilePath target_path = temp_dir_.GetPath().AppendASCII("out.txt");
  content::ScopedSelectFileDialogFactory dialog_factory(
      std::vector<base::FilePath>{target_path});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("devtools://devtools-remote/remote/serve_file/inspector.html"));

  const std::string file_url = "https://example.com/export.txt";
  EXPECT_TRUE(DispatchEmbedderMessage(
      "save", MakeSaveParams(file_url, "hello ", /*save_as=*/true)));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ReadFile(target_path) == "hello "; }));

  EXPECT_TRUE(
      DispatchEmbedderMessage("append", MakeAppendParams(file_url, "world")));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ReadFile(target_path) == "hello world"; }));
}

TEST_F(DevToolsUIBindingsFileSaveTest,
       RemoteFrontendCannotAppendToLocallySavedFileWithoutRemoteSave) {
  const base::FilePath local_path =
      temp_dir_.GetPath().AppendASCII("local.txt");
  const std::string local_url = "https://example.com/local.txt";

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("devtools://devtools/bundled/inspector.html"));
  {
    ui::ScopedSetSelectFileDialogFactory dialog_factory(
        std::make_unique<content::FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{local_path}));
    EXPECT_TRUE(DispatchEmbedderMessage(
        "save", MakeSaveParams(local_url, "local", /*save_as=*/true)));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return ReadFile(local_path) == "local"; }));
  }

  // Navigating to a remote frontend and calling `append` directly (without any
  // remote `save` first) must not write to the file saved while local.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("devtools://devtools-remote/remote/serve_file/inspector.html"));
  EXPECT_TRUE(
      DispatchEmbedderMessage("append", MakeAppendParams(local_url, " more")));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(ReadFile(local_path), "local");
}

TEST_F(DevToolsUIBindingsFileSaveTest,
       RemoteFrontendCanOnlyWriteToFilesPickedInSaveAsDialog) {
  const base::FilePath local_path =
      temp_dir_.GetPath().AppendASCII("local.txt");
  const base::FilePath remote_path =
      temp_dir_.GetPath().AppendASCII("remote.txt");

  // The local frontend saves a file.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("devtools://devtools/bundled/inspector.html"));
  const std::string local_url = "https://example.com/local.txt";
  {
    ui::ScopedSetSelectFileDialogFactory dialog_factory(
        std::make_unique<content::FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{local_path}));
    EXPECT_TRUE(DispatchEmbedderMessage(
        "save", MakeSaveParams(local_url, "local", /*save_as=*/true)));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return ReadFile(local_path) == "local"; }));
  }

  // The same bindings now host a remote frontend.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("devtools://devtools-remote/remote/serve_file/inspector.html"));

  // A save without `save_as` still shows the Save As dialog.
  const std::string remote_url = "https://example.com/remote.txt";
  content::SelectFileDialogParams dialog_params;
  {
    ui::ScopedSetSelectFileDialogFactory dialog_factory(
        std::make_unique<content::FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{remote_path}, &dialog_params));
    EXPECT_TRUE(DispatchEmbedderMessage(
        "save", MakeSaveParams(remote_url, "remote", /*save_as=*/false)));
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !HasPendingRemoteSaveDialog() && ReadFile(remote_path) == "remote";
    }));
  }
  EXPECT_EQ(dialog_params.type, ui::SelectFileDialog::SELECT_SAVEAS_FILE);

  // Saving the same URL again asks the user again; canceling writes nothing.
  dialog_params = content::SelectFileDialogParams();
  {
    ui::ScopedSetSelectFileDialogFactory dialog_factory(
        std::make_unique<content::CancellingSelectFileDialogFactory>(
            &dialog_params));
    EXPECT_TRUE(DispatchEmbedderMessage(
        "save", MakeSaveParams(remote_url, "overwritten", /*save_as=*/false)));
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return dialog_params.type == ui::SelectFileDialog::SELECT_SAVEAS_FILE;
    }));
  }

  // Appending to the file the local frontend saved is ignored, while
  // appending to the file the user picked for the remote frontend works.
  EXPECT_TRUE(
      DispatchEmbedderMessage("append", MakeAppendParams(local_url, " more")));
  EXPECT_TRUE(
      DispatchEmbedderMessage("append", MakeAppendParams(remote_url, " more")));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ReadFile(remote_path) == "remote more"; }));
  EXPECT_EQ(ReadFile(local_path), "local");

  // Remote saves are not remembered in prefs.
  EXPECT_THAT(profile_->GetPrefs()->GetDict(prefs::kDevToolsEditedFiles),
              testing::SizeIs(1));
}

TEST_F(DevToolsUIBindingsFileSaveTest,
       RemoteFrontendAllowsOnlyOnePendingSaveDialog) {
  const base::FilePath first_path =
      temp_dir_.GetPath().AppendASCII("first.txt");
  const base::FilePath second_path =
      temp_dir_.GetPath().AppendASCII("second.txt");

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("devtools://devtools-remote/remote/serve_file/inspector.html"));

  int open_count = 0;
  scoped_refptr<HoldOpenSelectFileDialog> last_dialog;
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<HoldOpenSelectFileDialogFactory>(&open_count,
                                                        &last_dialog));

  EXPECT_TRUE(DispatchEmbedderMessage(
      "save",
      MakeSaveParams("https://example.com/1.txt", "first", /*save_as=*/true)));
  EXPECT_EQ(open_count, 1);
  ASSERT_TRUE(last_dialog);

  // A second save while the first dialog is still open must be rejected.
  EXPECT_TRUE(DispatchEmbedderMessage(
      "save",
      MakeSaveParams("https://example.com/2.txt", "second", /*save_as=*/true)));
  EXPECT_EQ(open_count, 1);

  last_dialog->CompleteWith(first_path);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !HasPendingRemoteSaveDialog() && ReadFile(first_path) == "first";
  }));

  // Once the first dialog finishes, another save can open a dialog.
  EXPECT_TRUE(DispatchEmbedderMessage(
      "save",
      MakeSaveParams("https://example.com/2.txt", "second", /*save_as=*/true)));
  EXPECT_EQ(open_count, 2);
  last_dialog->CompleteWith(second_path);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !HasPendingRemoteSaveDialog() && ReadFile(second_path) == "second";
  }));
}

TEST_F(DevToolsUIBindingsTest, SanitizeFrontendURL) {
  std::vector<std::pair<std::string, std::string>> tests = {
      {"random-string", "devtools://devtools/"},
      {"http://valid.url/but/wrong", "devtools://devtools/but/wrong"},
      {"devtools://wrong-domain/", "devtools://devtools/"},
      {"devtools://devtools/bundled/devtools.html",
       "devtools://devtools/bundled/devtools.html"},
      {"devtools://devtools:1234/bundled/devtools.html#hash",
       "devtools://devtools/bundled/devtools.html#hash"},
      {"devtools://devtools/some/random/path",
       "devtools://devtools/some/random/path"},
      {"devtools://devtools/bundled/devtools.html?debugFrontend=true",
       "devtools://devtools/bundled/devtools.html?debugFrontend=true"},
      {"devtools://devtools/bundled/devtools.html"
       "?some-flag=flag&v8only=true&debugFrontend=a"
       "&another-flag=another-flag&can_dock=false&isSharedWorker=notreally"
       "&remoteFrontend=sure",
       "devtools://devtools/bundled/devtools.html"
       "?v8only=true&debugFrontend=true"
       "&can_dock=true&isSharedWorker=true&remoteFrontend=true"},
      {"devtools://devtools/?ws=any-value-is-fine",
       "devtools://devtools/?ws=any-value-is-fine"},
      {"devtools://devtools/"
       "?service-backend=ws://localhost:9222/services",
       "devtools://devtools/"
       "?service-backend=ws://localhost:9222/services"},
      {"devtools://devtools/?remoteBase="
       "http://example.com:1234/remote-base#hash",
       "devtools://devtools/?remoteBase="
       "https://chrome-devtools-frontend.appspot.com/"
       "serve_file//#hash"},
      {"devtools://devtools/?ws=1%26evil%3dtrue",
       "devtools://devtools/?ws=1%26evil%3dtrue"},
      {"devtools://devtools/?ws=encoded-ok'",
       "devtools://devtools/?ws=encoded-ok%27"},
      {"devtools://devtools/?remoteBase="
       "https://chrome-devtools-frontend.appspot.com/some/path/"
       "@123719741873/more/path.html",
       "devtools://devtools/?remoteBase="
       "https://chrome-devtools-frontend.appspot.com/serve_file/path/"},
      {"devtools://devtools/?remoteBase="
       "https://chrome-devtools-frontend.appspot.com/serve_file/"
       "@123719741873/inspector.html%3FdebugFrontend%3Dfalse",
       "devtools://devtools/?remoteBase="
       "https://chrome-devtools-frontend.appspot.com/serve_file/"
       "@123719741873/"},
      {"devtools://devtools/bundled/inspector.html?"
       "&remoteBase=https://chrome-devtools-frontend.appspot.com/serve_file/"
       "@b4907cc5d602ff470740b2eb6344b517edecb7b9/&can_dock=true",
       "devtools://devtools/bundled/inspector.html?"
       "remoteBase=https://chrome-devtools-frontend.appspot.com/serve_file/"
       "@b4907cc5d602ff470740b2eb6344b517edecb7b9/&can_dock=true"},
      {"devtools://devtools/?remoteFrontendUrl="
       "https://chrome-devtools-frontend.appspot.com/serve_rev/"
       "@12345/inspector.html%3FdebugFrontend%3Dfalse",
       "devtools://devtools/?remoteFrontendUrl="
       "https%3A%2F%2Fchrome-devtools-frontend.appspot.com%2Fserve_rev"
       "%2F%4012345%2Finspector.html%3FdebugFrontend%3Dtrue"},
      {"devtools://devtools/?remoteFrontendUrl="
       "https://chrome-devtools-frontend.appspot.com/serve_rev/"
       "@12345/inspector.html%22></iframe>something",
       "devtools://devtools/?remoteFrontendUrl="
       "https%3A%2F%2Fchrome-devtools-frontend.appspot.com%2Fserve_rev"
       "%2F%4012345%2Finspector.html"},
      {"devtools://devtools/?remoteFrontendUrl="
       "http://domain:1234/path/rev/a/filename.html%3Fparam%3Dvalue#hash",
       "devtools://devtools/?remoteFrontendUrl="
       "https%3A%2F%2Fchrome-devtools-frontend.appspot.com%2Fserve_rev"
       "%2Frev%2Finspector.html#hash"},
      {"devtools://devtools/?remoteFrontendUrl="
       "https://chrome-devtools-frontend.appspot.com/serve_rev/"
       "@12345/devtools.html%3Fws%3Danyvalue"
       "&unencoded=value&debugFrontend=true",
       "devtools://devtools/?remoteFrontendUrl="
       "https%3A%2F%2Fchrome-devtools-frontend.appspot.com%2Fserve_rev"
       "%2F%4012345%2Fdevtools.html%3Fws%3Danyvalue"
       "&debugFrontend=true"},
      {"devtools://devtools/?remoteFrontendUrl="
       "https://chrome-devtools-frontend.appspot.com/serve_rev/"
       "@12345/inspector.html%23%27",
       "devtools://devtools/?remoteFrontendUrl="
       "https%3A%2F%2Fchrome-devtools-frontend.appspot.com%2Fserve_rev"
       "%2F%4012345%2Finspector.html"},
      {"devtools://devtools/"
       "?enabledExperiments=explosionsWhileTyping;newA11yTool",
       "devtools://devtools/"
       "?enabledExperiments=explosionsWhileTyping;newA11yTool"},
      {"devtools://devtools/?enabledExperiments=invalidExperiment$",
       "devtools://devtools/"},
      {"devtools://devtools/?panel=elements",
       "devtools://devtools/?panel=elements"},
      {"devtools://devtools/?panel=network",
       "devtools://devtools/?panel=network"},
      {"devtools://devtools/?panel=console",
       "devtools://devtools/?panel=console"},
      {"devtools://devtools/?panel=sources",
       "devtools://devtools/?panel=sources"},
      {"devtools://devtools/?panel=resources",
       "devtools://devtools/?panel=resources"},
      {"devtools://devtools/?panel=timeline",
       "devtools://devtools/?panel=timeline"},
      {"devtools://devtools/?panel=heap-profiler",
       "devtools://devtools/?panel=heap-profiler"},
      {"devtools://devtools/?panel=lighthouse",
       "devtools://devtools/?panel=lighthouse"},
      {"devtools://devtools/?panel=security",
       "devtools://devtools/?panel=security"},
      {"devtools://devtools/?panel=chrome-recorder",
       "devtools://devtools/?panel=chrome-recorder"},
      {"devtools://devtools/?panel=unsupported", "devtools://devtools/"},
  };

  for (const auto& pair : tests) {
    GURL url = GURL(pair.first);
    url = DevToolsUIBindings::SanitizeFrontendURL(url);
    EXPECT_EQ(pair.second, url.spec());
  }
}

class DevToolsUIBindingsNavigationTest : public testing::Test {
 public:
  content::WebContents* CreateWebContents() {
    return web_contents_factory_.CreateWebContents(&profile_);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  content::TestWebContentsFactory web_contents_factory_;
};

TEST_F(DevToolsUIBindingsNavigationTest,
       BrowserInitiatedNavigationCreatesFrontendHost) {
  content::WebContents* web_contents = CreateWebContents();
  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);
  EXPECT_FALSE(bindings->has_frontend_host_for_testing());

  content::MockNavigationHandle handle(
      GURL("devtools://devtools/bundled/devtools_app.html"),
      web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);

  bindings->ReadyToCommitNavigationForTesting(&handle);

  EXPECT_TRUE(bindings->has_frontend_host_for_testing());
}

TEST_F(DevToolsUIBindingsNavigationTest,
       TracesRecorderNavigationCreatesFrontendHost) {
  content::WebContents* web_contents = CreateWebContents();
  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);
  EXPECT_FALSE(bindings->has_frontend_host_for_testing());

  content::MockNavigationHandle handle(GURL("chrome://traces/recorder"),
                                       web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);

  bindings->ReadyToCommitNavigationForTesting(&handle);

  EXPECT_TRUE(bindings->has_frontend_host_for_testing());
}

TEST_F(DevToolsUIBindingsNavigationTest,
       OpenerWithoutDevToolsBindingsRejected) {
  content::WebContents* opener_contents = CreateWebContents();
  content::WebContents* web_contents = CreateWebContents();
  content::WebContentsTester::For(web_contents)->SetOpener(opener_contents);
  content::WebContentsTester::For(web_contents)
      ->SetOriginalOpener(opener_contents);

  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);

  content::MockNavigationHandle handle(
      GURL("devtools://devtools/bundled/devtools_app.html"),
      web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);

  bindings->ReadyToCommitNavigationForTesting(&handle);

  EXPECT_FALSE(bindings->has_frontend_host_for_testing());
}

TEST_F(DevToolsUIBindingsNavigationTest,
       OriginalOpenerWithoutDevToolsBindingsRejectedEvenIfOpenerSevered) {
  content::WebContents* original_opener_contents = CreateWebContents();
  content::WebContents* web_contents = CreateWebContents();
  content::WebContentsTester::For(web_contents)
      ->SetOriginalOpener(original_opener_contents);
  // Ensure the live opener is null (simulating `window.opener = null`).
  EXPECT_EQ(nullptr, web_contents->GetOpener());
  EXPECT_TRUE(web_contents->HasLiveOriginalOpenerChain());

  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);

  content::MockNavigationHandle handle(
      GURL("devtools://devtools/bundled/devtools_app.html"),
      web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);

  bindings->ReadyToCommitNavigationForTesting(&handle);

  EXPECT_FALSE(bindings->has_frontend_host_for_testing());
}

TEST_F(DevToolsUIBindingsNavigationTest,
       OpenerWithValidDevToolsBindingsAccepted) {
  content::WebContents* opener_contents = CreateWebContents();
  content::WebContentsTester::For(opener_contents)
      ->NavigateAndCommit(
          GURL("devtools://devtools/bundled/devtools_app.html"));
  auto opener_bindings = std::make_unique<DevToolsUIBindings>(opener_contents);
  content::MockNavigationHandle opener_handle(
      GURL("devtools://devtools/bundled/devtools_app.html"),
      opener_contents->GetPrimaryMainFrame());
  opener_handle.set_is_in_primary_main_frame(true);
  opener_handle.set_is_renderer_initiated(false);
  opener_bindings->ReadyToCommitNavigationForTesting(&opener_handle);
  ASSERT_TRUE(opener_bindings->has_frontend_host_for_testing());

  content::WebContents* web_contents = CreateWebContents();
  content::WebContentsTester::For(web_contents)->SetOpener(opener_contents);
  content::WebContentsTester::For(web_contents)
      ->SetOriginalOpener(opener_contents);

  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);

  content::MockNavigationHandle handle(
      GURL("devtools://devtools/bundled/devtools_app.html"),
      web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);

  bindings->ReadyToCommitNavigationForTesting(&handle);

  EXPECT_TRUE(bindings->has_frontend_host_for_testing());
}

TEST_F(DevToolsUIBindingsNavigationTest,
       RemoteOpenerWithDevToolsBindingsRejected) {
  content::WebContents* opener_contents = CreateWebContents();
  const GURL kRemoteUrl(
      "devtools://devtools-remote/remote/serve_rev/@12345/inspector.html");
  content::WebContentsTester::For(opener_contents)
      ->NavigateAndCommit(kRemoteUrl);
  auto opener_bindings = std::make_unique<DevToolsUIBindings>(opener_contents);
  content::MockNavigationHandle opener_handle(
      kRemoteUrl, opener_contents->GetPrimaryMainFrame());
  opener_handle.set_is_in_primary_main_frame(true);
  opener_handle.set_is_renderer_initiated(false);
  opener_bindings->ReadyToCommitNavigationForTesting(&opener_handle);
  ASSERT_TRUE(opener_bindings->has_frontend_host_for_testing());

  content::WebContents* web_contents = CreateWebContents();
  content::WebContentsTester::For(web_contents)->SetOpener(opener_contents);
  content::WebContentsTester::For(web_contents)
      ->SetOriginalOpener(opener_contents);

  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);

  content::MockNavigationHandle handle(GURL("devtools://devtools/blank"),
                                       web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(true);

  bindings->ReadyToCommitNavigationForTesting(&handle);

  EXPECT_FALSE(bindings->has_frontend_host_for_testing());
}

TEST_F(DevToolsUIBindingsNavigationTest,
       RemoteOriginalOpenerRejectedEvenIfOpenerSevered) {
  content::WebContents* original_opener_contents = CreateWebContents();
  const GURL kRemoteUrl(
      "devtools://devtools-remote/remote/serve_rev/@12345/inspector.html");
  content::WebContentsTester::For(original_opener_contents)
      ->NavigateAndCommit(kRemoteUrl);
  auto opener_bindings =
      std::make_unique<DevToolsUIBindings>(original_opener_contents);
  content::MockNavigationHandle opener_handle(
      kRemoteUrl, original_opener_contents->GetPrimaryMainFrame());
  opener_handle.set_is_in_primary_main_frame(true);
  opener_handle.set_is_renderer_initiated(false);
  opener_bindings->ReadyToCommitNavigationForTesting(&opener_handle);
  ASSERT_TRUE(opener_bindings->has_frontend_host_for_testing());

  content::WebContents* web_contents = CreateWebContents();
  content::WebContentsTester::For(web_contents)
      ->SetOriginalOpener(original_opener_contents);
  EXPECT_EQ(nullptr, web_contents->GetOpener());
  EXPECT_TRUE(web_contents->HasLiveOriginalOpenerChain());

  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);

  content::MockNavigationHandle handle(GURL("devtools://devtools/blank"),
                                       web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(true);

  bindings->ReadyToCommitNavigationForTesting(&handle);

  EXPECT_FALSE(bindings->has_frontend_host_for_testing());
}

TEST_F(DevToolsUIBindingsNavigationTest,
       RendererInitiatedNavigationWithoutOpenerRejected) {
  content::WebContents* web_contents = CreateWebContents();
  EXPECT_FALSE(web_contents->HasLiveOriginalOpenerChain());

  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);

  content::MockNavigationHandle handle(GURL("devtools://devtools/blank"),
                                       web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(true);

  bindings->ReadyToCommitNavigationForTesting(&handle);

  EXPECT_FALSE(bindings->has_frontend_host_for_testing());
}

TEST_F(DevToolsUIBindingsNavigationTest,
       RemoteFrontendRendererNavigationDoesNotBecomeLocal) {
  content::WebContents* opener_contents = CreateWebContents();
  const GURL kRemoteUrl(
      "devtools://devtools-remote/remote/serve_rev/@12345/inspector.html");
  content::WebContentsTester::For(opener_contents)
      ->NavigateAndCommit(kRemoteUrl);
  auto opener_bindings = std::make_unique<DevToolsUIBindings>(opener_contents);
  content::MockNavigationHandle opener_handle(
      kRemoteUrl, opener_contents->GetPrimaryMainFrame());
  opener_handle.set_is_in_primary_main_frame(true);
  opener_handle.set_is_renderer_initiated(false);
  opener_bindings->ReadyToCommitNavigationForTesting(&opener_handle);
  ASSERT_TRUE(opener_bindings->has_frontend_host_for_testing());

  // Renderer-initiated navigation of the remote opener to a local URL
  // (devtools://devtools/blank) must not upgrade the opener to local.
  const GURL kBlankUrl("devtools://devtools/blank");
  content::MockNavigationHandle self_nav_handle(
      kBlankUrl, opener_contents->GetPrimaryMainFrame());
  self_nav_handle.set_is_in_primary_main_frame(true);
  self_nav_handle.set_is_renderer_initiated(true);
  opener_bindings->ReadyToCommitNavigationForTesting(&self_nav_handle);
  content::WebContentsTester::For(opener_contents)
      ->NavigateAndCommit(kBlankUrl);

  content::WebContents* popup_contents = CreateWebContents();
  content::WebContentsTester::For(popup_contents)->SetOpener(opener_contents);
  content::WebContentsTester::For(popup_contents)
      ->SetOriginalOpener(opener_contents);

  auto popup_bindings = std::make_unique<DevToolsUIBindings>(popup_contents);
  content::MockNavigationHandle popup_handle(
      kBlankUrl, popup_contents->GetPrimaryMainFrame());
  popup_handle.set_is_in_primary_main_frame(true);
  popup_handle.set_is_renderer_initiated(true);
  popup_bindings->ReadyToCommitNavigationForTesting(&popup_handle);

  EXPECT_FALSE(popup_bindings->has_frontend_host_for_testing());
}

TEST_F(DevToolsUIBindingsNavigationTest,
       RemoteOpenerPopupRemainsRejectedAfterOpenerClosed) {
  std::unique_ptr<content::WebContents> opener_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  const GURL kRemoteUrl(
      "devtools://devtools-remote/remote/serve_rev/@12345/inspector.html");
  content::WebContentsTester::For(opener_contents.get())
      ->NavigateAndCommit(kRemoteUrl);
  auto opener_bindings =
      std::make_unique<DevToolsUIBindings>(opener_contents.get());
  content::MockNavigationHandle opener_handle(
      kRemoteUrl, opener_contents->GetPrimaryMainFrame());
  opener_handle.set_is_in_primary_main_frame(true);
  opener_handle.set_is_renderer_initiated(false);
  opener_bindings->ReadyToCommitNavigationForTesting(&opener_handle);
  ASSERT_TRUE(opener_bindings->has_frontend_host_for_testing());
  EXPECT_FALSE(opener_bindings->IsTrustedLocalFrontend());

  content::WebContents* popup_contents = CreateWebContents();
  content::WebContentsTester::For(popup_contents)
      ->SetOpener(opener_contents.get());
  content::WebContentsTester::For(popup_contents)
      ->SetOriginalOpener(opener_contents.get());

  const GURL kBlankUrl("devtools://devtools/blank");
  auto first_popup_bindings =
      std::make_unique<DevToolsUIBindings>(popup_contents);
  content::MockNavigationHandle first_handle(
      kBlankUrl, popup_contents->GetPrimaryMainFrame());
  first_handle.set_is_in_primary_main_frame(true);
  first_handle.set_is_renderer_initiated(true);
  first_popup_bindings->ReadyToCommitNavigationForTesting(&first_handle);
  EXPECT_FALSE(first_popup_bindings->has_frontend_host_for_testing());
  EXPECT_FALSE(first_popup_bindings->IsTrustedLocalFrontend());

  // Close the remote opener so the live original opener chain becomes empty.
  opener_bindings.reset();
  opener_contents.reset();
  ASSERT_FALSE(popup_contents->HasLiveOriginalOpenerChain());

  // Recreate DevToolsUIBindings on a second navigation to devtools://blank.
  // Even if `is_renderer_initiated` were false, the sticky untrusted-opener
  // taint must prevent creating a frontend host.
  auto second_popup_bindings =
      std::make_unique<DevToolsUIBindings>(popup_contents);
  first_popup_bindings.reset();
  content::MockNavigationHandle second_handle(
      kBlankUrl, popup_contents->GetPrimaryMainFrame());
  second_handle.set_is_in_primary_main_frame(true);
  second_handle.set_is_renderer_initiated(false);
  second_popup_bindings->ReadyToCommitNavigationForTesting(&second_handle);

  EXPECT_FALSE(second_popup_bindings->has_frontend_host_for_testing());
  EXPECT_FALSE(second_popup_bindings->IsTrustedLocalFrontend());
}

TEST_F(DevToolsUIBindingsNavigationTest,
       NavigationWithInitiatorOriginWithoutOpenerRejected) {
  content::WebContents* web_contents = CreateWebContents();
  EXPECT_FALSE(web_contents->HasLiveOriginalOpenerChain());

  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);

  content::MockNavigationHandle handle(GURL("devtools://devtools/blank"),
                                       web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);
  handle.set_initiator_origin(
      url::Origin::Create(GURL("devtools://devtools/blank")));

  bindings->ReadyToCommitNavigationForTesting(&handle);

  EXPECT_FALSE(bindings->has_frontend_host_for_testing());
  EXPECT_FALSE(bindings->IsTrustedLocalFrontend());
}

class DevToolsUIBindingsSyncInfoTest : public testing::Test {
 public:
  void SetUp() override {
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        &profile_, base::BindRepeating([](content::BrowserContext*) {
          return static_cast<std::unique_ptr<KeyedService>>(
              std::make_unique<syncer::TestSyncService>());
        }));
    sync_service_ = static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(&profile_));
  }

 protected:
  content::BrowserTaskEnvironment browser_task_environment_;
  signin::IdentityTestEnvironment identity_test_env_;

  TestingProfile profile_;
  raw_ptr<syncer::TestSyncService> sync_service_;
};

TEST_F(DevToolsUIBindingsSyncInfoTest, SignedOut) {
  sync_service_->SetSignedOut();

  base::DictValue info =
      DevToolsUIBindings::GetSyncInformationForProfile(&profile_);

  EXPECT_TRUE(info.FindBool("isSyncActive").value());
  EXPECT_THAT(info.FindBool("arePreferencesSynced"), testing::Optional(false));
  EXPECT_EQ(info.Find("accountEmail"), nullptr);
}

TEST_F(DevToolsUIBindingsSyncInfoTest, PreferencesNotSynced) {
  sync_service_->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false,
      /*types=*/{syncer::UserSelectableType::kBookmarks});

  base::DictValue info =
      DevToolsUIBindings::GetSyncInformationForProfile(&profile_);

  EXPECT_THAT(info.FindBool("isSyncActive"), testing::Optional(true));
  EXPECT_THAT(info.FindBool("arePreferencesSynced"), testing::Optional(false));
}

TEST_F(DevToolsUIBindingsSyncInfoTest, ImageAlwaysProvided) {
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "sync@devtools.dev", signin::ConsentLevel::kSignin);
  sync_service_->SetSignedIn(signin::ConsentLevel::kSignin,
                             account_info.GetCoreAccountInfo());

  EXPECT_FALSE(account_info.GetAvatarImage().has_value());

  base::DictValue info =
      DevToolsUIBindings::GetSyncInformationForProfile(&profile_);

  EXPECT_EQ(*info.FindString("accountEmail"), "sync@devtools.dev");
  EXPECT_NE(info.FindString("accountImage"), nullptr);
}

class MockServiceHandler : public DevToolsHttpServiceHandler {
 public:
  MockServiceHandler() = default;
  ~MockServiceHandler() override = default;

  GURL BaseURL() const override { return GURL("http://localhost:8000"); }
  signin::OAuthConsumerId OAuthConsumerId() const override {
    return signin::OAuthConsumerId::kDevtoolsAiCode;
  }
  net::NetworkTrafficAnnotationTag NetworkTrafficAnnotationTag()
      const override {
    return TRAFFIC_ANNOTATION_FOR_TESTS;
  }

  MOCK_METHOD(void,
              CanMakeRequest,
              (Profile * profile, base::OnceCallback<void(bool)> callback),
              (override));
};

class DevToolsUIBindingsDispatchHttpRequestTest : public testing::Test {
 public:
  DevToolsUIBindingsDispatchHttpRequestTest()
      : task_environment_(content::BrowserTaskEnvironment::IO_MAINLOOP) {}

  void SetUp() override {
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());

    // Initialize the interceptor with a callback to our custom handler.
    interceptor_ =
        std::make_unique<content::URLLoaderInterceptor>(base::BindRepeating(
            &DevToolsUIBindingsDispatchHttpRequestTest::InterceptRequest,
            base::Unretained(this)));

    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents_, GURL("devtools://devtools/bundled/devtools_app.html"));
    bindings_ = std::make_unique<DevToolsUIBindings>(web_contents_);

    auto registry = std::make_unique<DevToolsHttpServiceRegistry>();
    auto mock_handler = std::make_unique<MockServiceHandler>();
    mock_handler_ptr_ = mock_handler.get();
    registry->AddForTesting(DevToolsHttpServiceRegistry::Service(
        "mockService", {{"/getFoo", "GET"}, {"/postBar", "POST"}},
        std::move(mock_handler), {"User-Agent"}));
    bindings_->SetHttpServiceRegistryForTesting(std::move(registry));
  }

 protected:
  // A struct to hold response data for our interception map.
  struct TestResponse {
    std::string headers;
    std::string body;
    net::Error net_error;
  };

  void DispatchHttpRequest(DevToolsUIBindings::DispatchCallback callback,
                           const DevToolsDispatchHttpRequestParams& params) {
    bindings_->DispatchHttpRequest(std::move(callback), params);
  }

  void ExpectCanMakeRequest(bool can_make_request) {
    EXPECT_CALL(*mock_handler_ptr_, CanMakeRequest(_, _))
        .WillOnce([=](Profile*, base::OnceCallback<void(bool)> callback) {
          std::move(callback).Run(can_make_request);
        });
  }

  // Helper to configure a response for a specific URL.
  void SetResponse(const GURL& url,
                   const std::string& headers,
                   const std::string& body,
                   net::Error net_error = net::OK) {
    response_map_[url] = {headers, body, net_error};
  }

  IdentityTestEnvironmentProfileAdaptor* identity_test_env_adaptor() {
    return identity_test_env_adaptor_.get();
  }

  content::URLLoaderInterceptor* interceptor() { return interceptor_.get(); }

  const std::optional<network::ResourceRequest>& last_request() const {
    return last_request_;
  }

 protected:
  bool InterceptRequest(content::URLLoaderInterceptor::RequestParams* params) {
    last_request_ = params->url_request;
    const GURL& url = params->url_request.url;
    auto it = response_map_.find(url);

    // If a specific response is not configured, use the default response.
    if (it == response_map_.end()) {
      content::URLLoaderInterceptor::WriteResponse("HTTP/1.1 200 OK\n", "body",
                                                   params->client.get());
      return true;
    }

    const TestResponse& response = it->second;
    if (response.net_error != net::OK) {
      // Handle network errors.
      params->client->OnComplete(
          network::URLLoaderCompletionStatus(response.net_error));
      return true;
    }

    // Handle HTTP success or error responses.
    content::URLLoaderInterceptor::WriteResponse(
        response.headers, response.body, params->client.get());
    return true;
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  std::unique_ptr<content::URLLoaderInterceptor> interceptor_;
  std::optional<network::ResourceRequest> last_request_;

  std::unique_ptr<TestingProfile> profile_;
  content::TestWebContentsFactory web_contents_factory_;

  raw_ptr<content::WebContents> web_contents_;
  std::unique_ptr<DevToolsUIBindings> bindings_;
  raw_ptr<MockServiceHandler> mock_handler_ptr_;

  std::map<GURL, TestResponse> response_map_;
};

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest,
       DispatchHttpRequestUnknownService) {
  base::DictValue result;
  DevToolsDispatchHttpRequestParams params;
  params.service = "unknownService";
  params.path = "/path";
  params.method = "GET";
  DispatchHttpRequest(base::BindLambdaForTesting([&](const base::Value* value) {
                        result = value->GetDict().Clone();
                      }),
                      params);

  EXPECT_EQ(*result.FindString("error"), "Service not found");
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest,
       DispatchHttpRequestDisallowedPath) {
  base::DictValue result;
  base::RunLoop run_loop;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/disallowedPath";
  params.method = "GET";
  DispatchHttpRequest(base::BindLambdaForTesting([&](const base::Value* value) {
                        result = value->GetDict().Clone();
                        run_loop.Quit();
                      }),
                      params);
  run_loop.Run();
  EXPECT_EQ(*result.FindString("error"), "Disallowed path, method, or header");
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest,
       DispatchHttpRequestDisallowedHeader) {
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/getFoo";
  params.method = "GET";
  params.headers["X-Foo"] = "bar";

  {
    base::DictValue result;
    base::RunLoop run_loop;
    DispatchHttpRequest(
        base::BindLambdaForTesting([&](const base::Value* value) {
          result = value->GetDict().Clone();
          run_loop.Quit();
        }),
        params);
    run_loop.Run();
    EXPECT_EQ(*result.FindString("error"),
              "Disallowed path, method, or header");
  }

  params.headers.clear();
  params.headers["User-Agent"] = "bad\r\nvalue";
  {
    base::DictValue result;
    base::RunLoop run_loop;
    DispatchHttpRequest(
        base::BindLambdaForTesting([&](const base::Value* value) {
          result = value->GetDict().Clone();
          run_loop.Quit();
        }),
        params);
    run_loop.Run();
    EXPECT_EQ(*result.FindString("error"),
              "Disallowed path, method, or header");
  }
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest,
       DispatchHttpRequestValidationFailure) {
  ExpectCanMakeRequest(false);

  base::RunLoop run_loop;
  base::DictValue result;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/getFoo";
  params.method = "GET";
  DispatchHttpRequest(base::BindLambdaForTesting([&](const base::Value* value) {
                        result = value->GetDict().Clone();
                        run_loop.Quit();
                      }),
                      params);
  run_loop.Run();

  EXPECT_EQ(*result.FindString("error"), "Request validation failed");
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest,
       DispatchHttpRequestTokenFetchFailure) {
  ExpectCanMakeRequest(true);
  identity_test_env_adaptor()->identity_test_env()->MakePrimaryAccountAvailable(
      "test@google.com", signin::ConsentLevel::kSignin);
  base::RunLoop run_loop;
  base::DictValue result;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/getFoo";
  params.method = "GET";
  DispatchHttpRequest(base::BindLambdaForTesting([&](const base::Value* value) {
                        result = value->GetDict().Clone();
                        run_loop.Quit();
                      }),
                      params);

  identity_test_env_adaptor()
      ->identity_test_env()
      ->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
          GoogleServiceAuthError::FromServiceUnavailable("test_error"));
  run_loop.Run();

  EXPECT_EQ(*result.FindString("error"), "Token fetch error");
  EXPECT_EQ(*result.FindString("detail"),
            "Service unavailable; try again later (test_error).");
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest,
       DispatchHttpRequestSuccessful) {
  ExpectCanMakeRequest(true);
  identity_test_env_adaptor()->identity_test_env()->MakePrimaryAccountAvailable(
      "test@google.com", signin::ConsentLevel::kSignin);

  base::RunLoop run_loop;
  base::DictValue result;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/getFoo";
  params.method = "GET";
  DispatchHttpRequest(base::BindLambdaForTesting([&](const base::Value* value) {
                        result = value->GetDict().Clone();
                        run_loop.Quit();
                      }),
                      params);

  identity_test_env_adaptor()
      ->identity_test_env()
      ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
          "test_token", base::Time::Max());
  run_loop.Run();

  net::HttpRequestHeaders headers = last_request()->headers;
  EXPECT_EQ(last_request()->url, GURL("http://localhost:8000/getFoo"));
  EXPECT_EQ(headers.GetHeader("Authorization"), "Bearer test_token");
  EXPECT_EQ(*result.FindString("response"), "body");
  EXPECT_EQ(*result.FindInt("statusCode"), net::HTTP_OK);
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest,
       DispatchHttpRequestNetworkError) {
  SetResponse(GURL("http://localhost:8000/postBar"), "", "", net::ERR_FAILED);
  ExpectCanMakeRequest(true);
  identity_test_env_adaptor()->identity_test_env()->MakePrimaryAccountAvailable(
      "test@google.com", signin::ConsentLevel::kSignin);

  base::RunLoop run_loop;
  base::DictValue result;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/postBar";
  params.method = "POST";
  params.body = "{\"foo\": \"bar\"}";
  DispatchHttpRequest(base::BindLambdaForTesting([&](const base::Value* value) {
                        result = value->GetDict().Clone();
                        run_loop.Quit();
                      }),
                      params);

  identity_test_env_adaptor()
      ->identity_test_env()
      ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
          "test_token", base::Time::Max());
  run_loop.Run();

  EXPECT_EQ(*result.FindString("error"), "Request failed");
  EXPECT_EQ(*result.FindInt("netError"), net::ERR_FAILED);
  EXPECT_EQ(*result.FindInt("statusCode"), -1);
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest,
       DispatchHttpRequestHttpError) {
  SetResponse(GURL("http://localhost:8000/postBar"),
              "HTTP/1.1 400 Internal Server Error\n\n", "Bad request detail");

  ExpectCanMakeRequest(true);
  identity_test_env_adaptor()->identity_test_env()->MakePrimaryAccountAvailable(
      "test@google.com", signin::ConsentLevel::kSignin);

  base::RunLoop run_loop;
  base::DictValue result;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/postBar";
  params.method = "POST";
  params.body = "{\"foo\": \"bar\"}";
  DispatchHttpRequest(base::BindLambdaForTesting([&](const base::Value* value) {
                        result = value->GetDict().Clone();
                        run_loop.Quit();
                      }),
                      params);

  identity_test_env_adaptor()
      ->identity_test_env()
      ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
          "test_token", base::Time::Max());
  run_loop.Run();

  EXPECT_EQ(*result.FindString("error"), "Request failed");
  EXPECT_EQ(*result.FindString("detail"), "Bad request detail");
  EXPECT_EQ(*result.FindInt("statusCode"), net::HTTP_BAD_REQUEST);
  EXPECT_EQ(*result.FindInt("netError"), net::OK);
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest, DispatchHttpRequestWithBody) {
  ExpectCanMakeRequest(true);
  identity_test_env_adaptor()->identity_test_env()->MakePrimaryAccountAvailable(
      "test@google.com", signin::ConsentLevel::kSignin);

  base::RunLoop run_loop;
  base::DictValue result;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/postBar";
  params.method = "POST";
  params.body = "{\"foo\": \"bar\"}";
  DispatchHttpRequest(base::BindLambdaForTesting([&](const base::Value* value) {
                        result = value->GetDict().Clone();
                        run_loop.Quit();
                      }),
                      params);

  identity_test_env_adaptor()
      ->identity_test_env()
      ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
          "test_token", base::Time::Max());
  run_loop.Run();

  ASSERT_TRUE(last_request().has_value());
  ASSERT_TRUE(last_request()->request_body);
  ASSERT_EQ(last_request()->request_body->elements()->size(), 1u);
  const network::DataElement& element =
      last_request()->request_body->elements()->at(0);
  ASSERT_EQ(element.type(), network::DataElement::Tag::kBytes);
  EXPECT_EQ(element.As<network::DataElementBytes>().AsStringPiece(),
            "{\"foo\": \"bar\"}");
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest,
       DispatchHttpRequestWithoutBody) {
  ExpectCanMakeRequest(true);
  identity_test_env_adaptor()->identity_test_env()->MakePrimaryAccountAvailable(
      "test@google.com", signin::ConsentLevel::kSignin);

  base::RunLoop run_loop;
  base::DictValue result;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/getFoo";
  params.method = "GET";
  DispatchHttpRequest(base::BindLambdaForTesting([&](const base::Value* value) {
                        result = value->GetDict().Clone();
                        run_loop.Quit();
                      }),
                      params);

  identity_test_env_adaptor()
      ->identity_test_env()
      ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
          "test_token", base::Time::Max());
  run_loop.Run();

  ASSERT_TRUE(last_request().has_value());
  EXPECT_FALSE(last_request()->request_body);
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestTest,
       DispatchHttpRequestWithQueryParamsSuccessful) {
  ExpectCanMakeRequest(true);
  identity_test_env_adaptor()->identity_test_env()->MakePrimaryAccountAvailable(
      "test@google.com", signin::ConsentLevel::kSignin);

  base::RunLoop run_loop;
  base::DictValue result;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/getFoo";
  params.method = "GET";
  params.query_params["q"].push_back("test/toescape");
  params.query_params["q"].push_back("test2");

  DispatchHttpRequest(base::BindLambdaForTesting([&](const base::Value* value) {
                        result = value->GetDict().Clone();
                        run_loop.Quit();
                      }),
                      params);

  identity_test_env_adaptor()
      ->identity_test_env()
      ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
          "test_token", base::Time::Max());
  run_loop.Run();

  EXPECT_EQ(last_request()->url,
            GURL("http://localhost:8000/getFoo?q=test%2Ftoescape&q=test2"));
  EXPECT_EQ(*result.FindString("response"), "body");
  EXPECT_EQ(*result.FindInt("statusCode"), net::HTTP_OK);
}

class TestDevToolsUIBindings : public DevToolsUIBindings {
 public:
  explicit TestDevToolsUIBindings(content::WebContents* web_contents)
      : DevToolsUIBindings(web_contents) {}

  MOCK_METHOD(void,
              CallClientMethodImpl,
              (const std::string& object_name,
               const std::string& method_name,
               base::Value arg1,
               base::Value arg2,
               base::Value arg3,
               base::OnceCallback<void(base::Value)> completion_callback),
              (override));
};

// Override the bindings creation to use TestDevToolsUIBindings.
class DevToolsUIBindingsDispatchHttpRequestStreamingTest
    : public DevToolsUIBindingsDispatchHttpRequestTest {
 public:
  void SetUp() override {
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    interceptor_ = std::make_unique<
        content::URLLoaderInterceptor>(base::BindRepeating(
        &DevToolsUIBindingsDispatchHttpRequestStreamingTest::InterceptRequest,
        base::Unretained(this)));

    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents_, GURL("devtools://devtools/bundled/devtools_app.html"));
    test_bindings_ = std::make_unique<TestDevToolsUIBindings>(web_contents_);

    auto registry = std::make_unique<DevToolsHttpServiceRegistry>();
    auto mock_handler = std::make_unique<MockServiceHandler>();
    mock_handler_ptr_ = mock_handler.get();
    registry->AddForTesting(DevToolsHttpServiceRegistry::Service(
        "mockService", {{"/getFoo", "GET"}}, std::move(mock_handler), {}));
    test_bindings_->SetHttpServiceRegistryForTesting(std::move(registry));
  }

  void DispatchHttpRequest(DevToolsUIBindings::DispatchCallback callback,
                           const DevToolsDispatchHttpRequestParams& params) {
    test_bindings_->DispatchHttpRequest(std::move(callback), params);
  }

  void TearDown() override {
    // Clear dangling pointer before test_bindings_ destroys the handler.
    mock_handler_ptr_ = nullptr;
    test_bindings_.reset();
    DevToolsUIBindingsDispatchHttpRequestTest::TearDown();
  }

  TestDevToolsUIBindings* bindings() { return test_bindings_.get(); }

 protected:
  std::unique_ptr<TestDevToolsUIBindings> test_bindings_;
};

TEST_F(DevToolsUIBindingsDispatchHttpRequestStreamingTest,
       DispatchHttpRequestStreaming) {
  ExpectCanMakeRequest(true);
  identity_test_env_adaptor()->identity_test_env()->MakePrimaryAccountAvailable(
      "test@google.com", signin::ConsentLevel::kSignin);

  const std::string kChunk = "test_chunk";
  SetResponse(GURL("http://localhost:8000/getFoo"), "", kChunk, net::OK);

  base::RunLoop run_loop;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/getFoo";
  params.method = "GET";
  params.stream_id = 99;

  EXPECT_CALL(*bindings(),
              CallClientMethodImpl("DevToolsAPI", "streamWrite", testing::_,
                                   testing::_, testing::_, testing::_))
      .WillOnce([&](const std::string& object_name,
                    const std::string& method_name, base::Value arg1,
                    base::Value arg2, base::Value arg3,
                    base::OnceCallback<void(base::Value)> completion_callback) {
        EXPECT_EQ(arg1.GetInt(), 99);
        EXPECT_EQ(arg2.GetString(), kChunk);
        EXPECT_EQ(arg3.GetBool(), false);  // encoded = false
      });

  DispatchHttpRequest(base::BindLambdaForTesting(
                          [&](const base::Value* value) { run_loop.Quit(); }),
                      params);

  identity_test_env_adaptor()
      ->identity_test_env()
      ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
          "test_token", base::Time::Max());

  run_loop.Run();
}

TEST_F(DevToolsUIBindingsDispatchHttpRequestStreamingTest,
       DispatchHttpRequestStreamingBinary) {
  ExpectCanMakeRequest(true);
  identity_test_env_adaptor()->identity_test_env()->MakePrimaryAccountAvailable(
      "test@google.com", signin::ConsentLevel::kSignin);

  // A chunk that is not valid UTF-8 (e.g., 0xFF 0xFE).
  const std::string kBinaryChunk = "\xFF\xFE\x00\x00";
  SetResponse(GURL("http://localhost:8000/getFoo"), "", kBinaryChunk, net::OK);

  base::RunLoop run_loop;
  DevToolsDispatchHttpRequestParams params;
  params.service = "mockService";
  params.path = "/getFoo";
  params.method = "GET";
  params.stream_id = 99;

  // The chunk should be base64 encoded and the 'encoded' flag set to true.
  EXPECT_CALL(*bindings(),
              CallClientMethodImpl("DevToolsAPI", "streamWrite", testing::_,
                                   testing::_, testing::_, testing::_))
      .WillOnce([&](const std::string& object_name,
                    const std::string& method_name, base::Value arg1,
                    base::Value arg2, base::Value arg3,
                    base::OnceCallback<void(base::Value)> completion_callback) {
        EXPECT_EQ(arg1.GetInt(), 99);
        EXPECT_EQ(arg2.GetString(), base::Base64Encode(kBinaryChunk));
        EXPECT_EQ(arg3.GetBool(), true);  // encoded = true
      });

  DispatchHttpRequest(base::BindLambdaForTesting(
                          [&](const base::Value* value) { run_loop.Quit(); }),
                      params);

  identity_test_env_adaptor()
      ->identity_test_env()
      ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
          "test_token", base::Time::Max());

  run_loop.Run();
}

class DevToolsUIBindingsHostConfigTest : public testing::Test {
 public:
  void SetUp() override { profile_ = std::make_unique<TestingProfile>(); }

  void TearDown() override { profile_.reset(); }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(DevToolsUIBindingsHostConfigTest, GetHostConfigBasic) {
  base::DictValue result =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());

  // Check some basic keys that should always be present.
  EXPECT_TRUE(result.FindDict("aidaAvailability"));
  EXPECT_TRUE(result.FindDict("devToolsConsoleInsights"));
}

TEST_F(DevToolsUIBindingsHostConfigTest, GetHostConfigCaretBlinkInterval) {
  ui::MockOsSettingsProvider os_settings_provider;
  base::ScopedClosureRunner reset_caret_blink(base::BindLambdaForTesting([&]() {
    os_settings_provider.SetCaretBlinkInterval(
        ui::OsSettingsProvider::kDefaultCaretBlinkInterval);
  }));

  os_settings_provider.SetCaretBlinkInterval(base::Milliseconds(500));
  EXPECT_THAT(DevToolsUIBindings::GetHostConfigDictionary(profile_.get())
                  .FindInt("caretBlinkInterval"),
              testing::Optional(500));

  os_settings_provider.SetCaretBlinkInterval(base::Milliseconds(750));
  EXPECT_THAT(DevToolsUIBindings::GetHostConfigDictionary(profile_.get())
                  .FindInt("caretBlinkInterval"),
              testing::Optional(750));

  os_settings_provider.SetCaretBlinkInterval(base::TimeDelta());
  EXPECT_THAT(DevToolsUIBindings::GetHostConfigDictionary(profile_.get())
                  .FindInt("caretBlinkInterval"),
              testing::Optional(0));

  os_settings_provider.SetCaretBlinkInterval(base::Milliseconds(-5));
  EXPECT_THAT(DevToolsUIBindings::GetHostConfigDictionary(profile_.get())
                  .FindInt("caretBlinkInterval"),
              testing::Optional(0));

  os_settings_provider.SetCaretBlinkInterval(base::Microseconds(500));
  EXPECT_THAT(DevToolsUIBindings::GetHostConfigDictionary(profile_.get())
                  .FindInt("caretBlinkInterval"),
              testing::Optional(1));

  os_settings_provider.SetCaretBlinkInterval(base::TimeDelta::Max());
  EXPECT_THAT(DevToolsUIBindings::GetHostConfigDictionary(profile_.get())
                  .FindInt("caretBlinkInterval"),
              testing::Optional(0));
}

TEST_F(DevToolsUIBindingsHostConfigTest, GetHostConfigWithFeatures) {
  // Verify initial state of features.
  base::DictValue initial_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());

  const base::DictValue* initial_protocol_monitor =
      initial_config.FindDict("devToolsProtocolMonitor");
  ASSERT_TRUE(initial_protocol_monitor);
  EXPECT_FALSE(initial_protocol_monitor->FindBool("enabled").value_or(true));

  const base::DictValue* initial_freestyler =
      initial_config.FindDict("devToolsFreestyler");
  ASSERT_TRUE(initial_freestyler);
  EXPECT_TRUE(initial_freestyler->FindBool("enabled").value_or(false));

  const base::DictValue* initial_aiv2_arch =
      initial_config.FindDict("devToolsAiV2Architecture");
  ASSERT_TRUE(initial_aiv2_arch);
  EXPECT_TRUE(initial_aiv2_arch->FindBool("enabled").value_or(false));

  const base::DictValue* initial_instrumentation_breakpoints =
      initial_config.FindDict("devToolsInstrumentationBreakpoints");
  ASSERT_TRUE(initial_instrumentation_breakpoints);
  EXPECT_FALSE(
      initial_instrumentation_breakpoints->FindBool("enabled").value_or(true));

  const base::DictValue* initial_source_map_scopes =
      initial_config.FindDict("devToolsSourceMapScopesInSourcesPanel");
  ASSERT_TRUE(initial_source_map_scopes);
  EXPECT_TRUE(initial_source_map_scopes->FindBool("enabled").value_or(false));

  const base::DictValue* initial_nli =
      initial_config.FindDict("devToolsAiNaturalLanguageInterface");
  ASSERT_TRUE(initial_nli);
  EXPECT_FALSE(initial_nli->FindBool("enabled").value_or(true));

  const base::DictValue* initial_first_prompt_consent =
      initial_config.FindDict("devToolsAiAssistanceFirstPromptConsent");
  ASSERT_TRUE(initial_first_prompt_consent);
  EXPECT_FALSE(
      initial_first_prompt_consent->FindBool("enabled").value_or(true));

  const base::DictValue* initial_web_mcp =
      initial_config.FindDict("devToolsAiAssistanceWebMcp");
  ASSERT_TRUE(initial_web_mcp);
  EXPECT_FALSE(initial_web_mcp->FindBool("enabled").value_or(true));

  // Enable features.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {::features::kDevToolsProtocolMonitor, ::features::kDevToolsFreestyler,
       ::features::kDevToolsAiV2Architecture,
       ::features::kDevToolsInstrumentationBreakpoints,
       ::features::kDevToolsSourceMapScopesInSourcesPanel,
       ::features::kDevToolsAiNaturalLanguageInterface,
       ::features::kDevToolsAiAssistanceFirstPromptConsent,
       ::features::kDevToolsAiAssistanceWebMcp},
      {});

  // Verify state of features after enabling them.
  base::DictValue result =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());

  const base::DictValue* protocol_monitor =
      result.FindDict("devToolsProtocolMonitor");
  ASSERT_TRUE(protocol_monitor);
  EXPECT_TRUE(protocol_monitor->FindBool("enabled").value_or(false));

  const base::DictValue* freestyler = result.FindDict("devToolsFreestyler");
  ASSERT_TRUE(freestyler);
  EXPECT_TRUE(freestyler->FindBool("enabled").value_or(false));

  const base::DictValue* aiv2_arch =
      result.FindDict("devToolsAiV2Architecture");
  ASSERT_TRUE(aiv2_arch);
  EXPECT_TRUE(aiv2_arch->FindBool("enabled").value_or(false));
  EXPECT_EQ("PUBLIC", *aiv2_arch->FindString("userTier"));

  const base::DictValue* instrumentation_breakpoints =
      result.FindDict("devToolsInstrumentationBreakpoints");
  ASSERT_TRUE(instrumentation_breakpoints);
  EXPECT_TRUE(
      instrumentation_breakpoints->FindBool("enabled").value_or(false));

  const base::DictValue* source_map_scopes =
      result.FindDict("devToolsSourceMapScopesInSourcesPanel");
  ASSERT_TRUE(source_map_scopes);
  EXPECT_TRUE(source_map_scopes->FindBool("enabled").value_or(false));

  const base::DictValue* nli =
      result.FindDict("devToolsAiNaturalLanguageInterface");
  ASSERT_TRUE(nli);
  EXPECT_TRUE(nli->FindBool("enabled").value_or(false));

  const base::DictValue* first_prompt_consent =
      result.FindDict("devToolsAiAssistanceFirstPromptConsent");
  ASSERT_TRUE(first_prompt_consent);
  EXPECT_TRUE(first_prompt_consent->FindBool("enabled").value_or(false));

  const base::DictValue* web_mcp =
      result.FindDict("devToolsAiAssistanceWebMcp");
  ASSERT_TRUE(web_mcp);
  EXPECT_TRUE(web_mcp->FindBool("enabled").value_or(false));
}

TEST_F(DevToolsUIBindingsHostConfigTest, GetHostConfigGdpProfiles) {
  base::DictValue config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());

  const base::DictValue* gdp_profiles = config.FindDict("devToolsGdpProfiles");
  ASSERT_TRUE(gdp_profiles);
  std::optional<bool> gdp_enabled = gdp_profiles->FindBool("enabled");
  ASSERT_TRUE(gdp_enabled.has_value());
#if BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(*gdp_enabled);
#else
  EXPECT_TRUE(*gdp_enabled);
#endif

  const base::DictValue* gdp_profiles_availability =
      config.FindDict("devToolsGdpProfilesAvailability");
  ASSERT_TRUE(gdp_profiles_availability);
  std::optional<bool> availability_enabled =
      gdp_profiles_availability->FindBool("enabled");
  ASSERT_TRUE(availability_enabled.has_value());
#if BUILDFLAG(GOOGLE_CHROME_BRANDING) && !BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(*availability_enabled);
#else
  EXPECT_FALSE(*availability_enabled);
#endif
}

TEST_F(DevToolsUIBindingsHostConfigTest, SetChromeFlag) {
  base::DictValue initial_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const base::DictValue* protocol_monitor =
      initial_config.FindDict("devToolsProtocolMonitor");
  ASSERT_TRUE(protocol_monitor);
  EXPECT_FALSE(protocol_monitor->FindBool("enabled").value_or(true));

  DevToolsUIBindings::SetChromeFlagInternal(profile_.get(),
                                            "devtools-protocol-monitor", true);
  base::DictValue new_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const base::DictValue* new_protocol_monitor =
      new_config.FindDict("devToolsProtocolMonitor");
  ASSERT_TRUE(new_protocol_monitor);
  EXPECT_TRUE(new_protocol_monitor->FindBool("enabled").value_or(false));

  DevToolsUIBindings::SetChromeFlagInternal(profile_.get(),
                                            "devtools-protocol-monitor", false);
  base::DictValue final_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const base::DictValue* final_protocol_monitor =
      final_config.FindDict("devToolsProtocolMonitor");
  ASSERT_TRUE(final_protocol_monitor);
  EXPECT_FALSE(final_protocol_monitor->FindBool("enabled").value_or(true));
}

TEST_F(DevToolsUIBindingsHostConfigTest, GetHostConfigUserColorSourceDefault) {
#if !BUILDFLAG(IS_ANDROID)
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(theme_service, nullptr);
  EXPECT_FALSE(theme_service->GetIsGrayscale());
  EXPECT_TRUE(theme_service->GetIsBaseline());
#endif

  base::DictValue config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const std::string* user_color_source = config.FindString("userColorSource");
  ASSERT_NE(user_color_source, nullptr);
  EXPECT_EQ(*user_color_source, "baseline-default");
}

TEST_F(DevToolsUIBindingsHostConfigTest,
       GetHostConfigUserColorSourceOffTheRecordDefault) {
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_NE(otr_profile, nullptr);

  base::DictValue config =
      DevToolsUIBindings::GetHostConfigDictionary(otr_profile);
  EXPECT_THAT(config.FindBool("isOffTheRecord"), testing::Optional(true));
  const std::string* user_color_source = config.FindString("userColorSource");
  ASSERT_NE(user_color_source, nullptr);
  EXPECT_EQ(*user_color_source, "baseline-default");
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(DevToolsUIBindingsHostConfigTest,
       GetHostConfigUserColorSourceGrayscaleAndReset) {
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(theme_service, nullptr);

  theme_service->SetIsGrayscale(true);
  EXPECT_TRUE(theme_service->GetIsGrayscale());
  base::DictValue grayscale_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const std::string* grayscale_source =
      grayscale_config.FindString("userColorSource");
  ASSERT_NE(grayscale_source, nullptr);
  EXPECT_EQ(*grayscale_source, "baseline-grayscale");

  theme_service->SetIsGrayscale(false);
  EXPECT_FALSE(theme_service->GetIsGrayscale());
  EXPECT_TRUE(theme_service->GetIsBaseline());
  base::DictValue ungrayscale_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const std::string* ungrayscale_source =
      ungrayscale_config.FindString("userColorSource");
  ASSERT_NE(ungrayscale_source, nullptr);
  EXPECT_EQ(*ungrayscale_source, "baseline-default");

  theme_service->SetIsGrayscale(true);
  theme_service->UseDefaultTheme();
  EXPECT_FALSE(theme_service->GetIsGrayscale());
  EXPECT_TRUE(theme_service->GetIsBaseline());
  base::DictValue reset_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const std::string* reset_source = reset_config.FindString("userColorSource");
  ASSERT_NE(reset_source, nullptr);
  EXPECT_EQ(*reset_source, "baseline-default");
}

TEST_F(DevToolsUIBindingsHostConfigTest,
       GetHostConfigUserColorSourceDynamicUserColor) {
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(theme_service, nullptr);

  theme_service->SetUserColor(SK_ColorBLUE);
  EXPECT_FALSE(theme_service->GetIsGrayscale());
  EXPECT_FALSE(theme_service->GetIsBaseline());
  base::DictValue user_color_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const std::string* user_color_source =
      user_color_config.FindString("userColorSource");
  ASSERT_NE(user_color_source, nullptr);
  EXPECT_EQ(*user_color_source, "dynamic");

  theme_service->SetUserColor(std::nullopt);
  EXPECT_TRUE(theme_service->GetIsBaseline());
  base::DictValue cleared_color_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const std::string* cleared_color_source =
      cleared_color_config.FindString("userColorSource");
  ASSERT_NE(cleared_color_source, nullptr);
  EXPECT_EQ(*cleared_color_source, "baseline-default");

  theme_service->SetUserColorAndBrowserColorVariant(
      SK_ColorGREEN, ui::mojom::BrowserColorVariant::kTonalSpot);
  EXPECT_FALSE(theme_service->GetIsBaseline());
  base::DictValue variant_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const std::string* variant_source =
      variant_config.FindString("userColorSource");
  ASSERT_NE(variant_source, nullptr);
  EXPECT_EQ(*variant_source, "dynamic");

  theme_service->UseDefaultTheme();
  base::DictValue reset_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const std::string* reset_source = reset_config.FindString("userColorSource");
  ASSERT_NE(reset_source, nullptr);
  EXPECT_EQ(*reset_source, "baseline-default");
}

TEST_F(DevToolsUIBindingsHostConfigTest,
       GetHostConfigUserColorSourceAutogeneratedTheme) {
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(theme_service, nullptr);

  theme_service->BuildAutogeneratedThemeFromColor(SK_ColorRED);
  EXPECT_FALSE(theme_service->GetIsGrayscale());
  EXPECT_FALSE(theme_service->GetIsBaseline());
  base::DictValue autogen_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const std::string* autogen_source =
      autogen_config.FindString("userColorSource");
  ASSERT_NE(autogen_source, nullptr);
  EXPECT_EQ(*autogen_source, "dynamic");

  theme_service->UseDefaultTheme();
  base::DictValue reset_config =
      DevToolsUIBindings::GetHostConfigDictionary(profile_.get());
  const std::string* reset_source = reset_config.FindString("userColorSource");
  ASSERT_NE(reset_source, nullptr);
  EXPECT_EQ(*reset_source, "baseline-default");
}

TEST_F(DevToolsUIBindingsHostConfigTest,
       GetHostConfigUserColorSourceOffTheRecordInheritsOriginalProfileTheme) {
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_NE(otr_profile, nullptr);
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(theme_service, nullptr);

  theme_service->SetIsGrayscale(true);
  base::DictValue grayscale_config =
      DevToolsUIBindings::GetHostConfigDictionary(otr_profile);
  EXPECT_THAT(grayscale_config.FindBool("isOffTheRecord"),
              testing::Optional(true));
  const std::string* grayscale_source =
      grayscale_config.FindString("userColorSource");
  ASSERT_NE(grayscale_source, nullptr);
  EXPECT_EQ(*grayscale_source, "baseline-grayscale");

  theme_service->SetUserColor(SK_ColorBLUE);
  base::DictValue dynamic_config =
      DevToolsUIBindings::GetHostConfigDictionary(otr_profile);
  EXPECT_THAT(dynamic_config.FindBool("isOffTheRecord"),
              testing::Optional(true));
  const std::string* dynamic_source =
      dynamic_config.FindString("userColorSource");
  ASSERT_NE(dynamic_source, nullptr);
  EXPECT_EQ(*dynamic_source, "dynamic");

  theme_service->BuildAutogeneratedThemeFromColor(SK_ColorRED);
  base::DictValue autogen_config =
      DevToolsUIBindings::GetHostConfigDictionary(otr_profile);
  EXPECT_THAT(autogen_config.FindBool("isOffTheRecord"),
              testing::Optional(true));
  const std::string* autogen_source =
      autogen_config.FindString("userColorSource");
  ASSERT_NE(autogen_source, nullptr);
  EXPECT_EQ(*autogen_source, "dynamic");

  theme_service->UseDefaultTheme();
  base::DictValue default_config =
      DevToolsUIBindings::GetHostConfigDictionary(otr_profile);
  EXPECT_THAT(default_config.FindBool("isOffTheRecord"),
              testing::Optional(true));
  const std::string* default_source =
      default_config.FindString("userColorSource");
  ASSERT_NE(default_source, nullptr);
  EXPECT_EQ(*default_source, "baseline-default");
}

TEST_F(DevToolsUIBindingsHostConfigTest,
       GetHostConfigUserColorSourceNullThemeServiceFallback) {
  TestingProfile::Builder profile_builder;
  profile_builder.AddTestingFactory(
      ThemeServiceFactory::GetInstance(),
      BrowserContextKeyedServiceFactory::TestingFactory());
  std::unique_ptr<TestingProfile> profile_without_theme_service =
      profile_builder.Build();
  ASSERT_EQ(ThemeServiceFactory::GetForProfile(
                profile_without_theme_service->GetOriginalProfile()),
            nullptr);

  base::DictValue config = DevToolsUIBindings::GetHostConfigDictionary(
      profile_without_theme_service.get());
  const std::string* user_color_source = config.FindString("userColorSource");
  ASSERT_NE(user_color_source, nullptr);
  EXPECT_EQ(*user_color_source, "baseline-default");
}

class DevToolsUIBindingsThemeTest : public testing::Test {
 public:
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents_, GURL("devtools://devtools/bundled/devtools_app.html"));
    bindings_ = std::make_unique<testing::NiceMock<TestDevToolsUIBindings>>(
        web_contents_);
  }

  ThemeService* theme_service() {
    return ThemeServiceFactory::GetForProfile(profile_.get());
  }

  void ExpectColorThemeChanged(TestDevToolsUIBindings& bindings,
                               const std::string& expected_source) {
    EXPECT_CALL(bindings, CallClientMethodImpl("DevToolsAPI",
                                               "colorThemeChanged", _, _, _, _))
        .Times(testing::AtLeast(1))
        .WillRepeatedly(
            [expected_source](
                const std::string& object_name, const std::string& method_name,
                base::Value arg1, base::Value arg2, base::Value arg3,
                base::OnceCallback<void(base::Value)> completion_callback) {
              ASSERT_TRUE(arg1.is_string());
              EXPECT_EQ(arg1.GetString(), expected_source);
              EXPECT_TRUE(arg2.is_none());
              EXPECT_TRUE(arg3.is_none());
            });
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
  std::unique_ptr<testing::NiceMock<TestDevToolsUIBindings>> bindings_;
};

TEST_F(DevToolsUIBindingsThemeTest, OnThemeChangedDirectCallSendsSource) {
  ASSERT_NE(theme_service(), nullptr);

  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "colorThemeChanged", _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_string());
        EXPECT_EQ(arg1.GetString(), "baseline-default");
        EXPECT_TRUE(arg2.is_none());
        EXPECT_TRUE(arg3.is_none());
      });
  bindings_->OnThemeChanged();
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  theme_service()->SetIsGrayscale(true);
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "colorThemeChanged", _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_string());
        EXPECT_EQ(arg1.GetString(), "baseline-grayscale");
        EXPECT_TRUE(arg2.is_none());
        EXPECT_TRUE(arg3.is_none());
      });
  bindings_->OnThemeChanged();
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  theme_service()->SetUserColor(SK_ColorGREEN);
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "colorThemeChanged", _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_string());
        EXPECT_EQ(arg1.GetString(), "dynamic");
        EXPECT_TRUE(arg2.is_none());
        EXPECT_TRUE(arg3.is_none());
      });
  bindings_->OnThemeChanged();
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}

TEST_F(DevToolsUIBindingsThemeTest,
       ThemeServiceTransitionsNotifyColorThemeChanged) {
  ASSERT_NE(theme_service(), nullptr);

  ExpectColorThemeChanged(*bindings_, "baseline-grayscale");
  theme_service()->SetIsGrayscale(true);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  ExpectColorThemeChanged(*bindings_, "dynamic");
  theme_service()->SetUserColor(SK_ColorGREEN);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  ExpectColorThemeChanged(*bindings_, "baseline-default");
  theme_service()->UseDefaultTheme();
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}

TEST_F(DevToolsUIBindingsThemeTest,
       AutogeneratedAndVariantThemesNotifyColorThemeChanged) {
  ASSERT_NE(theme_service(), nullptr);

  ExpectColorThemeChanged(*bindings_, "dynamic");
  theme_service()->BuildAutogeneratedThemeFromColor(SK_ColorRED);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  ExpectColorThemeChanged(*bindings_, "baseline-default");
  theme_service()->UseDefaultTheme();
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  ExpectColorThemeChanged(*bindings_, "dynamic");
  theme_service()->SetUserColorAndBrowserColorVariant(
      SK_ColorBLUE, ui::mojom::BrowserColorVariant::kVibrant);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}

TEST_F(DevToolsUIBindingsThemeTest,
       OffTheRecordBindingsNotifyOriginalProfileThemeChanges) {
  ASSERT_NE(theme_service(), nullptr);
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_NE(otr_profile, nullptr);
  content::WebContents* otr_web_contents =
      web_contents_factory_.CreateWebContents(otr_profile);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      otr_web_contents, GURL("devtools://devtools/bundled/devtools_app.html"));
  auto otr_bindings =
      std::make_unique<testing::NiceMock<TestDevToolsUIBindings>>(
          otr_web_contents);

  ExpectColorThemeChanged(*otr_bindings, "baseline-grayscale");
  theme_service()->SetIsGrayscale(true);
  testing::Mock::VerifyAndClearExpectations(otr_bindings.get());

  ExpectColorThemeChanged(*otr_bindings, "dynamic");
  theme_service()->SetUserColor(SK_ColorGREEN);
  testing::Mock::VerifyAndClearExpectations(otr_bindings.get());

  ExpectColorThemeChanged(*otr_bindings, "baseline-default");
  theme_service()->UseDefaultTheme();
  testing::Mock::VerifyAndClearExpectations(otr_bindings.get());
}

TEST_F(DevToolsUIBindingsThemeTest,
       DestroyingBindingsUnregistersThemeServiceObserver) {
  ASSERT_NE(theme_service(), nullptr);

  bindings_.reset();

  theme_service()->SetIsGrayscale(true);
  theme_service()->SetUserColor(SK_ColorGREEN);
  theme_service()->UseDefaultTheme();
}
#else
class DevToolsUIBindingsAndroidThemeTest : public testing::Test {
 public:
  void SetUp() override {
    os_settings_provider_.SetPreferredColorScheme(
        ui::NativeTheme::PreferredColorScheme::kLight);
    profile_ = std::make_unique<TestingProfile>();
    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents_, GURL("devtools://devtools/bundled/devtools_app.html"));
    bindings_ = std::make_unique<testing::NiceMock<TestDevToolsUIBindings>>(
        web_contents_);
  }

  void TearDown() override {
    bindings_.reset();
    os_settings_provider_.SetPreferredColorScheme(
        ui::NativeTheme::PreferredColorScheme::kLight);
  }

  void ExpectColorThemeChanged(TestDevToolsUIBindings& bindings) {
    EXPECT_CALL(bindings, CallClientMethodImpl("DevToolsAPI",
                                               "colorThemeChanged", _, _, _, _))
        .WillOnce(
            [](const std::string& object_name, const std::string& method_name,
               base::Value arg1, base::Value arg2, base::Value arg3,
               base::OnceCallback<void(base::Value)> completion_callback) {
              ASSERT_TRUE(arg1.is_string());
              EXPECT_EQ(arg1.GetString(), "baseline-default");
              EXPECT_TRUE(arg2.is_none());
              EXPECT_TRUE(arg3.is_none());
            });
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  ui::MockOsSettingsProvider os_settings_provider_;
  std::unique_ptr<TestingProfile> profile_;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
  std::unique_ptr<testing::NiceMock<TestDevToolsUIBindings>> bindings_;
};

TEST_F(DevToolsUIBindingsAndroidThemeTest,
       ColorProviderChangesNotifyColorThemeChanged) {
  ExpectColorThemeChanged(*bindings_);
  os_settings_provider_.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  ExpectColorThemeChanged(*bindings_);
  os_settings_provider_.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}
#endif  // !BUILDFLAG(IS_ANDROID)

class DevToolsUIBindingsCaretBlinkTest : public testing::Test {
 public:
  void SetUp() override {
    os_settings_provider_.SetCaretBlinkInterval(
        ui::OsSettingsProvider::kDefaultCaretBlinkInterval);
    profile_ = std::make_unique<TestingProfile>();
    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents_, GURL("devtools://devtools/bundled/devtools_app.html"));
    bindings_ = std::make_unique<testing::NiceMock<TestDevToolsUIBindings>>(
        web_contents_);
    CommitLocalFrontendNavigation(*bindings_, web_contents_);
  }

  void TearDown() override {
    bindings_.reset();
    os_settings_provider_.SetPreferredColorScheme(
        ui::NativeTheme::PreferredColorScheme::kLight);
    os_settings_provider_.SetPrefersReducedTransparency(false);
    os_settings_provider_.SetCaretBlinkInterval(
        ui::OsSettingsProvider::kDefaultCaretBlinkInterval);
  }

  void CommitLocalFrontendNavigation(DevToolsUIBindings& bindings,
                                     content::WebContents* web_contents) {
    content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame())
        ->InitializeRenderFrameIfNeeded();
    content::MockNavigationHandle handle(
        GURL("devtools://devtools/bundled/devtools_app.html"),
        web_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(false);
    bindings.ReadyToCommitNavigationForTesting(&handle);
    ASSERT_TRUE(bindings.has_frontend_host_for_testing());
    ASSERT_TRUE(web_contents->GetPrimaryMainFrame()->IsRenderFrameLive());
  }

  base::DictValue CallGetHostConfig(TestDevToolsUIBindings& bindings) {
    base::DictValue config;
    static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(&bindings)
        ->GetHostConfig(
            base::BindLambdaForTesting([&](const base::Value* value) {
              ASSERT_TRUE(value);
              ASSERT_TRUE(value->is_dict());
              config = value->GetDict().Clone();
            }));
    return config;
  }

  void AllowAndroidColorThemeChanged(TestDevToolsUIBindings& bindings) {
#if BUILDFLAG(IS_ANDROID)
    // On Android without a WindowAndroid ColorProviderSource, NativeTheme
    // updates also fire WebContentsObserver::OnColorProviderChanged().
    EXPECT_CALL(bindings, CallClientMethodImpl("DevToolsAPI",
                                               "colorThemeChanged", _, _, _, _))
        .Times(testing::AnyNumber());
#endif
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  ui::MockOsSettingsProvider os_settings_provider_;
  std::unique_ptr<TestingProfile> profile_;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
  std::unique_ptr<testing::NiceMock<TestDevToolsUIBindings>> bindings_;
};

TEST_F(DevToolsUIBindingsCaretBlinkTest,
       LiveCaretBlinkIntervalChangesNotifyAndDeduplicate) {
  AllowAndroidColorThemeChanged(*bindings_);
  EXPECT_CALL(*bindings_,
              CallClientMethodImpl("DevToolsAPI", "caretBlinkIntervalChanged",
                                   _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_int());
        EXPECT_EQ(arg1.GetInt(), 0);
        EXPECT_TRUE(arg2.is_none());
        EXPECT_TRUE(arg3.is_none());
      });
  os_settings_provider_.SetCaretBlinkInterval(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  // Unrelated NativeTheme updates do not re-emit caretBlinkIntervalChanged.
  AllowAndroidColorThemeChanged(*bindings_);
  EXPECT_CALL(*bindings_,
              CallClientMethodImpl("DevToolsAPI", "caretBlinkIntervalChanged",
                                   _, _, _, _))
      .Times(0);
  os_settings_provider_.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  os_settings_provider_.SetPrefersReducedTransparency(true);
  os_settings_provider_.SetCaretBlinkInterval(base::Milliseconds(-10));
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  AllowAndroidColorThemeChanged(*bindings_);
  EXPECT_CALL(*bindings_,
              CallClientMethodImpl("DevToolsAPI", "caretBlinkIntervalChanged",
                                   _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_int());
        EXPECT_EQ(arg1.GetInt(), 600);
        EXPECT_TRUE(arg2.is_none());
        EXPECT_TRUE(arg3.is_none());
      });
  os_settings_provider_.SetCaretBlinkInterval(base::Milliseconds(600));
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}

TEST_F(DevToolsUIBindingsCaretBlinkTest,
       SkipsNotificationWhenFrontendNotReadyAndSyncsOnGetHostConfig) {
  content::WebContents* unnavigated_web_contents =
      web_contents_factory_.CreateWebContents(profile_.get());
  auto unready_bindings =
      std::make_unique<testing::NiceMock<TestDevToolsUIBindings>>(
          unnavigated_web_contents);
  ASSERT_FALSE(unready_bindings->has_frontend_host_for_testing());

  // Notifications while frontend_host_ is null are dropped without updating
  // last_sent_caret_blink_interval_ms_.
  AllowAndroidColorThemeChanged(*unready_bindings);
  EXPECT_CALL(*unready_bindings,
              CallClientMethodImpl("DevToolsAPI", "caretBlinkIntervalChanged",
                                   _, _, _, _))
      .Times(0);
  os_settings_provider_.SetCaretBlinkInterval(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(unready_bindings.get());

  // Once the frontend commits and fetches host config, the synced value
  // reflects 0 and returning to 500ms emits the change.
  CommitLocalFrontendNavigation(*unready_bindings, unnavigated_web_contents);
  base::DictValue config = CallGetHostConfig(*unready_bindings);
  EXPECT_THAT(config.FindInt("caretBlinkInterval"), testing::Optional(0));

  AllowAndroidColorThemeChanged(*unready_bindings);
  EXPECT_CALL(*unready_bindings,
              CallClientMethodImpl("DevToolsAPI", "caretBlinkIntervalChanged",
                                   _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_int());
        EXPECT_EQ(arg1.GetInt(), 500);
        EXPECT_TRUE(arg2.is_none());
        EXPECT_TRUE(arg3.is_none());
      });
  os_settings_provider_.SetCaretBlinkInterval(base::Milliseconds(500));
  testing::Mock::VerifyAndClearExpectations(unready_bindings.get());

  // Notifications while primary main frame renderer is not live are also
  // skipped.
  static_cast<content::MockRenderProcessHost*>(
      unnavigated_web_contents->GetPrimaryMainFrame()->GetProcess())
      ->SimulateCrash();
  ASSERT_FALSE(
      unnavigated_web_contents->GetPrimaryMainFrame()->IsRenderFrameLive());
  AllowAndroidColorThemeChanged(*unready_bindings);
  EXPECT_CALL(*unready_bindings,
              CallClientMethodImpl("DevToolsAPI", "caretBlinkIntervalChanged",
                                   _, _, _, _))
      .Times(0);
  os_settings_provider_.SetCaretBlinkInterval(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(unready_bindings.get());
}

TEST_F(DevToolsUIBindingsCaretBlinkTest,
       DestroyingBindingsUnregistersNativeThemeObserver) {
  bindings_.reset();

  os_settings_provider_.SetCaretBlinkInterval(base::TimeDelta());
  os_settings_provider_.SetCaretBlinkInterval(base::Milliseconds(600));
}

class DevToolsUIBindingsHostConfigNotificationTest : public testing::Test {
 public:
  void SetUp() override {
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    identity_test_env_ = identity_test_env_adaptor_->identity_test_env();
    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents_, GURL("devtools://devtools/bundled/devtools_app.html"));
    bindings_ = std::make_unique<testing::NiceMock<TestDevToolsUIBindings>>(
        web_contents_);
    CommitLocalFrontendNavigation(*bindings_, web_contents_);
  }

  void TearDown() override {
    bindings_.reset();
    identity_test_env_ = nullptr;
    identity_test_env_adaptor_.reset();
    os_settings_provider_.SetCaretBlinkInterval(
        ui::OsSettingsProvider::kDefaultCaretBlinkInterval);
  }

  void CommitLocalFrontendNavigation(DevToolsUIBindings& bindings,
                                     content::WebContents* web_contents) {
    content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame())
        ->InitializeRenderFrameIfNeeded();
    content::MockNavigationHandle handle(
        GURL("devtools://devtools/bundled/devtools_app.html"),
        web_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(false);
    bindings.ReadyToCommitNavigationForTesting(&handle);
    ASSERT_TRUE(bindings.has_frontend_host_for_testing());
    ASSERT_TRUE(web_contents->GetPrimaryMainFrame()->IsRenderFrameLive());
  }

  base::DictValue CallGetHostConfig(TestDevToolsUIBindings& bindings) {
    base::DictValue config;
    static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(&bindings)
        ->GetHostConfig(
            base::BindLambdaForTesting([&](const base::Value* value) {
              ASSERT_TRUE(value);
              ASSERT_TRUE(value->is_dict());
              config = value->GetDict().Clone();
            }));
    return config;
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  ui::MockOsSettingsProvider os_settings_provider_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  raw_ptr<signin::IdentityTestEnvironment> identity_test_env_ = nullptr;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
  std::unique_ptr<testing::NiceMock<TestDevToolsUIBindings>> bindings_;
};

TEST_F(DevToolsUIBindingsHostConfigNotificationTest,
       SkipsNotificationBeforeGetHostConfigAndNotifiesOnPrefChange) {
  // Pref changes before the frontend fetches the initial host config do not
  // emit hostConfigChanged.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .Times(0);
  profile_->GetPrefs()->SetInteger(
      prefs::kDevToolsGoogleDeveloperProgramProfileAvailability, 1);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  // Initial GetHostConfig() returns the current value and enables live updates.
  base::DictValue initial = CallGetHostConfig(*bindings_);
  EXPECT_THAT(initial.FindIntByDottedPath(
                  "devToolsGdpProfilesAvailability.enterprisePolicyValue"),
              testing::Optional(1));

  // Changing the pref now emits hostConfigChanged with the updated dictionary.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_dict());
        EXPECT_THAT(
            arg1.GetDict().FindIntByDottedPath(
                "devToolsGdpProfilesAvailability.enterprisePolicyValue"),
            testing::Optional(2));
        EXPECT_TRUE(arg2.is_none());
        EXPECT_TRUE(arg3.is_none());
      });
  profile_->GetPrefs()->SetInteger(
      prefs::kDevToolsGoogleDeveloperProgramProfileAvailability, 2);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  // Setting the pref to the same value does not re-emit hostConfigChanged.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .Times(0);
  profile_->GetPrefs()->SetInteger(
      prefs::kDevToolsGoogleDeveloperProgramProfileAvailability, 2);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}

TEST_F(DevToolsUIBindingsHostConfigNotificationTest,
       SkipsNotificationWhenRendererNotLiveOrUnready) {
  content::WebContents* unnavigated_web_contents =
      web_contents_factory_.CreateWebContents(profile_.get());
  auto unready_bindings =
      std::make_unique<testing::NiceMock<TestDevToolsUIBindings>>(
          unnavigated_web_contents);
  ASSERT_FALSE(unready_bindings->has_frontend_host_for_testing());

  CallGetHostConfig(*unready_bindings);
  EXPECT_CALL(
      *unready_bindings,
      CallClientMethodImpl("DevToolsAPI", "hostConfigChanged", _, _, _, _))
      .Times(0);
  profile_->GetPrefs()->SetInteger(
      prefs::kDevToolsGoogleDeveloperProgramProfileAvailability, 1);
  testing::Mock::VerifyAndClearExpectations(unready_bindings.get());

  // Notifications while the primary main frame renderer is not live are also
  // skipped.
  CallGetHostConfig(*bindings_);
  static_cast<content::MockRenderProcessHost*>(
      web_contents_->GetPrimaryMainFrame()->GetProcess())
      ->SimulateCrash();
  ASSERT_FALSE(web_contents_->GetPrimaryMainFrame()->IsRenderFrameLive());
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .Times(0);
  profile_->GetPrefs()->SetInteger(
      prefs::kDevToolsGoogleDeveloperProgramProfileAvailability, 2);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}

TEST_F(DevToolsUIBindingsHostConfigNotificationTest,
       DestroyingBindingsUnregistersObservers) {
  CallGetHostConfig(*bindings_);
  bindings_.reset();

  profile_->GetPrefs()->SetInteger(
      prefs::kDevToolsGoogleDeveloperProgramProfileAvailability, 2);
  profile_->GetPrefs()->SetInteger(prefs::kDevToolsGenAiSettings, 2);
  identity_test_env_->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);
}

TEST_F(DevToolsUIBindingsHostConfigNotificationTest,
       ResetsCachedHostConfigOnPrimaryPageChanged) {
  profile_->GetPrefs()->SetInteger(
      prefs::kDevToolsGoogleDeveloperProgramProfileAvailability, 1);
  base::DictValue initial = CallGetHostConfig(*bindings_);
  EXPECT_THAT(initial.FindIntByDottedPath(
                  "devToolsGdpProfilesAvailability.enterprisePolicyValue"),
              testing::Optional(1));

  // Reloading the frontend triggers PrimaryPageChanged(), resetting
  // last_sent_host_config_ while keeping the frontend host and renderer live.
  content::NavigationSimulator::Reload(web_contents_);
  ASSERT_TRUE(bindings_->has_frontend_host_for_testing());
  ASSERT_TRUE(web_contents_->GetPrimaryMainFrame()->IsRenderFrameLive());

  // Pref changes are suppressed until GetHostConfig() is called again.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .Times(0);
  profile_->GetPrefs()->SetInteger(
      prefs::kDevToolsGoogleDeveloperProgramProfileAvailability, 2);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  // Fetching host config again returns the updated value and re-enables live
  // notifications.
  base::DictValue reloaded = CallGetHostConfig(*bindings_);
  EXPECT_THAT(reloaded.FindIntByDottedPath(
                  "devToolsGdpProfilesAvailability.enterprisePolicyValue"),
              testing::Optional(2));

  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_dict());
        EXPECT_THAT(
            arg1.GetDict().FindIntByDottedPath(
                "devToolsGdpProfilesAvailability.enterprisePolicyValue"),
            testing::Optional(1));
        EXPECT_TRUE(arg2.is_none());
        EXPECT_TRUE(arg3.is_none());
      });
  profile_->GetPrefs()->SetInteger(
      prefs::kDevToolsGoogleDeveloperProgramProfileAvailability, 1);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}

TEST_F(DevToolsUIBindingsHostConfigNotificationTest,
       CaretBlinkUpdateSyncsHostConfigCache) {
  AccountInfo account_info = identity_test_env_->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);
  CallGetHostConfig(*bindings_);

  // A caret-blink update emits caretBlinkIntervalChanged and syncs
  // last_sent_host_config_ without emitting hostConfigChanged.
#if BUILDFLAG(IS_ANDROID)
  // On Android without a WindowAndroid ColorProviderSource, NativeTheme
  // updates also fire WebContentsObserver::OnColorProviderChanged().
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "colorThemeChanged", _, _, _, _))
      .Times(testing::AnyNumber());
#endif
  EXPECT_CALL(*bindings_,
              CallClientMethodImpl("DevToolsAPI", "caretBlinkIntervalChanged",
                                   _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_int());
        EXPECT_EQ(arg1.GetInt(), 600);
      });
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .Times(0);
  os_settings_provider_.SetCaretBlinkInterval(base::Milliseconds(600));
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  // A subsequent unrelated IdentityManager update must not emit a spurious
  // hostConfigChanged due to a stale caretBlinkInterval in the cache.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .Times(0);
  account_info =
      AccountInfo::Builder(account_info).SetFullName("Alice Example").Build();
  signin::UpdateAccountInfoForAccount(identity_test_env_->identity_manager(),
                                      account_info);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(DevToolsUIBindingsHostConfigNotificationTest,
       ThemeUpdateSyncsHostConfigCache) {
  AccountInfo account_info = identity_test_env_->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);
  base::DictValue initial = CallGetHostConfig(*bindings_);
  EXPECT_THAT(initial.FindStr("userColorSource"),
              testing::Optional(testing::Eq("baseline-default")));

  // A theme update emits colorThemeChanged and syncs last_sent_host_config_
  // without emitting hostConfigChanged.
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(theme_service, nullptr);
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "colorThemeChanged", _, _, _, _))
      .Times(testing::AtLeast(1))
      .WillRepeatedly(
          [](const std::string& object_name, const std::string& method_name,
             base::Value arg1, base::Value arg2, base::Value arg3,
             base::OnceCallback<void(base::Value)> completion_callback) {
            ASSERT_TRUE(arg1.is_string());
            EXPECT_EQ(arg1.GetString(), "baseline-grayscale");
          });
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .Times(0);
  theme_service->SetIsGrayscale(true);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  // A subsequent unrelated IdentityManager update must not emit a spurious
  // hostConfigChanged due to a stale userColorSource in the cache.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .Times(0);
  account_info =
      AccountInfo::Builder(account_info).SetFullName("Alice Example").Build();
  signin::UpdateAccountInfoForAccount(identity_test_env_->identity_manager(),
                                      account_info);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(GOOGLE_CHROME_BRANDING) && !BUILDFLAG(IS_ANDROID)
TEST_F(DevToolsUIBindingsHostConfigNotificationTest,
       NotifiesOnAidaEnterprisePolicyAndIdentityChanges) {
  profile_->GetPrefs()->SetInteger(prefs::kDevToolsGenAiSettings, 0);
  base::DictValue initial = CallGetHostConfig(*bindings_);
  EXPECT_THAT(initial.FindBoolByDottedPath("aidaAvailability.blockedByAge"),
              testing::Optional(true));
  EXPECT_THAT(initial.FindBoolByDottedPath(
                  "aidaAvailability.blockedByEnterprisePolicy"),
              testing::Optional(false));

  // Changing the GenAI enterprise policy pref emits hostConfigChanged.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_dict());
        EXPECT_THAT(arg1.GetDict().FindBoolByDottedPath(
                        "aidaAvailability.blockedByEnterprisePolicy"),
                    testing::Optional(true));
        EXPECT_THAT(arg1.GetDict().FindIntByDottedPath(
                        "aidaAvailability.enterprisePolicyValue"),
                    testing::Optional(2));
      });
  profile_->GetPrefs()->SetInteger(prefs::kDevToolsGenAiSettings, 2);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  // Signing in without the capability keeps blockedByAge=true, so no update is
  // emitted yet.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .Times(0);
  AccountInfo account_info = identity_test_env_->MakePrimaryAccountAvailable(
      "alice@example.com", signin::ConsentLevel::kSignin);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  // Updating the capability to true flips blockedByAge to false and emits
  // hostConfigChanged.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_dict());
        EXPECT_THAT(arg1.GetDict().FindBoolByDottedPath(
                        "aidaAvailability.blockedByAge"),
                    testing::Optional(false));
      });
  {
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_devtools_generative_ai_features(true);
    signin::UpdateAccountInfoForAccount(identity_test_env_->identity_manager(),
                                        account_info);
  }
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  // Unrelated account info updates do not re-emit hostConfigChanged.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .Times(0);
  account_info =
      AccountInfo::Builder(account_info).SetFullName("Alice Example").Build();
  signin::UpdateAccountInfoForAccount(identity_test_env_->identity_manager(),
                                      account_info);
  testing::Mock::VerifyAndClearExpectations(bindings_.get());

  // Signing out flips blockedByAge back to true and emits hostConfigChanged.
  EXPECT_CALL(*bindings_, CallClientMethodImpl("DevToolsAPI",
                                               "hostConfigChanged", _, _, _, _))
      .WillOnce([](const std::string& object_name,
                   const std::string& method_name, base::Value arg1,
                   base::Value arg2, base::Value arg3,
                   base::OnceCallback<void(base::Value)> completion_callback) {
        ASSERT_TRUE(arg1.is_dict());
        EXPECT_THAT(arg1.GetDict().FindBoolByDottedPath(
                        "aidaAvailability.blockedByAge"),
                    testing::Optional(true));
      });
  identity_test_env_->ClearPrimaryAccount();
  testing::Mock::VerifyAndClearExpectations(bindings_.get());
}
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING) && !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
class DevToolsUIBindingsExtensionsTest : public testing::Test {
 public:
  void SetUp() override {
    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        TemplateURLServiceFactory::GetInstance(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    profile_ = profile_builder.Build();
    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    bindings_ = std::make_unique<testing::NiceMock<TestDevToolsUIBindings>>(
        web_contents_);
    EXPECT_CALL(*bindings_, CallClientMethodImpl(_, _, _, _, _, _))
        .Times(testing::AnyNumber());

    scoped_refptr<const extensions::Extension> extension =
        extensions::ExtensionBuilder("Test DevTools Extension")
            .SetManifestKey("devtools_page", "devtools.html")
            .Build();
    ASSERT_TRUE(extension);
    extension_ = extension;
    extensions::ExtensionRegistry::Get(profile_.get())->AddEnabled(extension);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_;
  std::unique_ptr<testing::NiceMock<TestDevToolsUIBindings>> bindings_;
  scoped_refptr<const extensions::Extension> extension_;
};

TEST_F(DevToolsUIBindingsExtensionsTest, DoesNotAddExtensionsToRemoteFrontend) {
  EXPECT_CALL(*bindings_, CallClientMethodImpl(
                              "DevToolsAPI", "setOriginsForbiddenForExtensions",
                              _, _, _, _))
      .Times(0);
  EXPECT_CALL(*bindings_,
              CallClientMethodImpl("DevToolsAPI", "addExtensions", _, _, _, _))
      .Times(0);

  GURL remote_url(
      "devtools://devtools-remote/remote/serve_rev/@12345/inspector.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents_,
                                                             remote_url);

  static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(bindings_.get())
      ->LoadCompleted();

  EXPECT_FALSE(
      content::ChildProcessSecurityPolicy::GetInstance()->CanRequestURL(
          web_contents_->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
          extension_->url()));
}

TEST_F(DevToolsUIBindingsExtensionsTest,
       DoesNotAddExtensionsForPrivilegedWebContents) {
  content::WebContents::CreateParams params(profile_.get());
  params.privileged_params.emplace();
  std::unique_ptr<content::WebContents> privileged_contents(
      content::WebContentsTester::CreateTestWebContents(params));
  ASSERT_TRUE(privileged_contents->IsPrivileged());

  bindings_->SetDelegate(
      new MockDevToolsUIBindingsDelegate(privileged_contents.get()));

  EXPECT_CALL(*bindings_, CallClientMethodImpl(
                              "DevToolsAPI", "setOriginsForbiddenForExtensions",
                              _, _, _, _))
      .Times(0);
  EXPECT_CALL(*bindings_,
              CallClientMethodImpl("DevToolsAPI", "addExtensions", _, _, _, _))
      .Times(0);

  content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  content::MockNavigationHandle handle(
      GURL("devtools://devtools/bundled/devtools_app.html"),
      web_contents_->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);
  bindings_->ReadyToCommitNavigationForTesting(&handle);
  ASSERT_TRUE(bindings_->IsTrustedLocalFrontend());

  static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(bindings_.get())
      ->LoadCompleted();

  EXPECT_FALSE(
      content::ChildProcessSecurityPolicy::GetInstance()->CanRequestURL(
          web_contents_->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
          extension_->url()));

  // The privileged gate stays latched even if the inspected WebContents
  // pointer later becomes null.
  bindings_->SetDelegate(new MockDevToolsUIBindingsDelegate(nullptr));
  bindings_->RegisterExtensionsAPIForTesting("chrome-extension://abcdef",
                                             "extensionAPI");
  EXPECT_TRUE(bindings_->GetExtensionsAPIForTesting().empty());
}

TEST_F(DevToolsUIBindingsExtensionsTest,
       DoesNotAddExtensionsWhenAttachedToPrivilegedAgentHost) {
  content::WebContents::CreateParams params(profile_.get());
  params.privileged_params.emplace();
  std::unique_ptr<content::WebContents> privileged_contents(
      content::WebContentsTester::CreateTestWebContents(params));
  ASSERT_TRUE(privileged_contents->IsPrivileged());

  // Simulate frame/worker inspection where the delegate has no inspected
  // WebContents and the privileged target is only known via the agent host.
  bindings_->SetDelegate(new MockDevToolsUIBindingsDelegate(nullptr));
  scoped_refptr<content::DevToolsAgentHost> agent_host =
      content::DevToolsAgentHost::GetOrCreateFor(privileged_contents.get());
  bindings_->AttachTo(agent_host);

  EXPECT_CALL(*bindings_, CallClientMethodImpl(
                              "DevToolsAPI", "setOriginsForbiddenForExtensions",
                              _, _, _, _))
      .Times(0);
  EXPECT_CALL(*bindings_,
              CallClientMethodImpl("DevToolsAPI", "addExtensions", _, _, _, _))
      .Times(0);

  content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  content::MockNavigationHandle handle(
      GURL("devtools://devtools/bundled/devtools_app.html"),
      web_contents_->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);
  bindings_->ReadyToCommitNavigationForTesting(&handle);
  ASSERT_TRUE(bindings_->IsTrustedLocalFrontend());

  static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(bindings_.get())
      ->LoadCompleted();

  EXPECT_FALSE(
      content::ChildProcessSecurityPolicy::GetInstance()->CanRequestURL(
          web_contents_->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
          extension_->url()));
  bindings_->Detach();
}

namespace {

class FakeWorkerDevToolsAgentHost : public content::DevToolsAgentHost {
 public:
  explicit FakeWorkerDevToolsAgentHost(content::RenderProcessHost* process_host)
      : process_host_(process_host) {}

  std::string CreateIOStreamFromData(
      scoped_refptr<base::RefCountedMemory>) override {
    return "";
  }
  bool AttachClient(content::DevToolsAgentHostClient* client) override {
    return true;
  }
  bool DetachClient(content::DevToolsAgentHostClient* client) override {
    return true;
  }
  bool IsAttached() override { return false; }
  void DispatchProtocolMessage(content::DevToolsAgentHostClient* client,
                               base::span<const uint8_t> message) override {}
  void InspectElement(content::RenderFrameHost* frame_host,
                      int x,
                      int y) override {}
  std::string GetId() override { return "fake-worker-id"; }
  std::string GetParentId() override { return ""; }
  std::string GetOpenerId() override { return ""; }
  bool CanAccessOpener() override { return false; }
  std::string GetOpenerFrameId() override { return ""; }
  std::string GetParentFrameId() override { return ""; }
  content::WebContents* GetWebContents() override { return nullptr; }
  content::BrowserContext* GetBrowserContext() override {
    return process_host_ ? process_host_->GetBrowserContext() : nullptr;
  }
  void DisconnectWebContents() override {}
  void ConnectWebContents(content::WebContents* web_contents) override {}
  std::string GetType() override { return kTypeServiceWorker; }
  std::string GetTitle() override { return ""; }
  std::string GetDescription() override { return ""; }
  GURL GetURL() override { return GURL(); }
  GURL GetFaviconURL() override { return GURL(); }
  std::string GetFrontendURL() override { return ""; }
  bool Activate() override { return false; }
  void Reload() override {}
  bool Close() override { return false; }
  base::TimeTicks GetLastActivityTime() override { return base::TimeTicks(); }
  void ForceDetachAllSessions() override {}
  content::RenderProcessHost* GetProcessHost() override {
    return process_host_;
  }
  content::StoragePartition* GetStoragePartition() override { return nullptr; }

 protected:
  ~FakeWorkerDevToolsAgentHost() override = default;

 private:
  raw_ptr<content::RenderProcessHost> process_host_;
};

}  // namespace

TEST_F(DevToolsUIBindingsExtensionsTest,
       DoesNotAddExtensionsWhenAttachedViaBrowserTargetToPrivilegedProcess) {
  content::WebContents::CreateParams params(profile_.get());
  params.privileged_params.emplace();
  std::unique_ptr<content::WebContents> privileged_contents(
      content::WebContentsTester::CreateTestWebContents(params));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      privileged_contents.get(), GURL("https://example.com"));
  content::RenderProcessHost* privileged_process =
      privileged_contents->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(privileged_process->IsPrivileged());

  // Simulate worker inspection via AttachViaBrowserTarget() where
  // GetWebContents() is null and only GetProcessHost()->IsPrivileged() is true.
  bindings_->SetDelegate(new MockDevToolsUIBindingsDelegate(nullptr));
  auto worker_host =
      base::MakeRefCounted<FakeWorkerDevToolsAgentHost>(privileged_process);
  bindings_->AttachViaBrowserTarget(worker_host);

  EXPECT_CALL(*bindings_, CallClientMethodImpl(
                              "DevToolsAPI", "setOriginsForbiddenForExtensions",
                              _, _, _, _))
      .Times(0);
  EXPECT_CALL(*bindings_,
              CallClientMethodImpl("DevToolsAPI", "addExtensions", _, _, _, _))
      .Times(0);

  content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  content::MockNavigationHandle handle(
      GURL("devtools://devtools/bundled/devtools_app.html"),
      web_contents_->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);
  bindings_->ReadyToCommitNavigationForTesting(&handle);
  ASSERT_TRUE(bindings_->IsTrustedLocalFrontend());

  static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(bindings_.get())
      ->LoadCompleted();

  EXPECT_FALSE(
      content::ChildProcessSecurityPolicy::GetInstance()->CanRequestURL(
          web_contents_->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
          extension_->url()));
  bindings_->Detach();
}

TEST_F(DevToolsUIBindingsExtensionsTest,
       PreservesPrivilegedLatchAcrossConstructorAndTransferDelegate) {
  content::WebContents::CreateParams params(profile_.get());
  params.privileged_params.emplace();
  std::unique_ptr<content::WebContents> privileged_contents(
      content::WebContentsTester::CreateTestWebContents(params));
  ASSERT_TRUE(privileged_contents->IsPrivileged());

  bindings_->SetDelegate(
      new MockDevToolsUIBindingsDelegate(privileged_contents.get()));
  // Clear the delegate's WebContents pointer so only the latch remains set.
  bindings_->SetDelegate(new MockDevToolsUIBindingsDelegate(nullptr));

  // A new DevToolsUIBindings constructed for the same WebContents inherits the
  // privileged latch.
  auto replacement_bindings =
      std::make_unique<testing::NiceMock<TestDevToolsUIBindings>>(
          web_contents_);
  replacement_bindings->RegisterExtensionsAPIForTesting(
      "chrome-extension://abcdef", "extensionAPI");
  EXPECT_TRUE(replacement_bindings->GetExtensionsAPIForTesting().empty());

  // TransferDelegate() also propagates the privileged latch to a bindings
  // instance created on a separate WebContents.
  content::WebContents* other_web_contents =
      web_contents_factory_.CreateWebContents(profile_.get());
  auto transferred_bindings =
      std::make_unique<testing::NiceMock<TestDevToolsUIBindings>>(
          other_web_contents);
  bindings_->TransferDelegate(*transferred_bindings);
  transferred_bindings->RegisterExtensionsAPIForTesting(
      "chrome-extension://abcdef", "extensionAPI");
  EXPECT_TRUE(transferred_bindings->GetExtensionsAPIForTesting().empty());
}

TEST_F(DevToolsUIBindingsExtensionsTest, AddsExtensionsToLocalFrontend) {
  EXPECT_CALL(*bindings_, CallClientMethodImpl(
                              "DevToolsAPI", "setOriginsForbiddenForExtensions",
                              _, _, _, _))
      .Times(1);
  base::Value captured_extensions;
  EXPECT_CALL(*bindings_,
              CallClientMethodImpl("DevToolsAPI", "addExtensions", _, _, _, _))
      .WillOnce([&](const std::string& object_name,
                    const std::string& method_name, base::Value arg1,
                    base::Value arg2, base::Value arg3,
                    base::OnceCallback<void(base::Value)> completion_callback) {
        captured_extensions = std::move(arg1);
      });

  GURL local_url("devtools://devtools/bundled/devtools_app.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents_,
                                                             local_url);

  static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(bindings_.get())
      ->LoadCompleted();

  ASSERT_TRUE(captured_extensions.is_list());
  ASSERT_EQ(captured_extensions.GetList().size(), 1u);
  const base::DictValue* ext_info =
      captured_extensions.GetList()[0].GetIfDict();
  ASSERT_TRUE(ext_info);
  EXPECT_EQ(*ext_info->FindString("name"), "Test DevTools Extension");
  EXPECT_TRUE(content::ChildProcessSecurityPolicy::GetInstance()->CanRequestURL(
      web_contents_->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
      extension_->url()));
}

TEST_F(DevToolsUIBindingsExtensionsTest,
       UpdatesForbiddenOriginsOnSearchEngineChange) {
#if BUILDFLAG(IS_ANDROID)
  // On Desktop Android, non-Google search engines fall back to the native
  // Java NTP unless `kUseWebUiNtp3PDSE` is enabled.
  base::test::ScopedFeatureList feature_list(
      chrome::android::kUseWebUiNtp3PDSE);
#endif
  GURL local_url("devtools://devtools/bundled/devtools_app.html");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents_,
                                                             local_url);

  static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(bindings_.get())
      ->LoadCompleted();

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(template_url_service);
  template_url_service->Load();

  base::Value captured_forbidden_origins;
  EXPECT_CALL(*bindings_, CallClientMethodImpl(
                              "DevToolsAPI", "setOriginsForbiddenForExtensions",
                              _, _, _, _))
      .WillRepeatedly(
          [&](const std::string& object_name, const std::string& method_name,
              base::Value arg1, base::Value arg2, base::Value arg3,
              base::OnceCallback<void(base::Value)> completion_callback) {
            captured_forbidden_origins = std::move(arg1);
          });

  TemplateURLData data;
  data.SetShortName(u"example.com");
  data.SetURL("https://example.com/url?bar={searchTerms}");
  data.new_tab_url = "https://ntp.example.com/newtab";
  TemplateURL* template_url =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(template_url);

  ASSERT_TRUE(captured_forbidden_origins.is_list());
  EXPECT_TRUE(
      captured_forbidden_origins.GetList().contains("https://ntp.example.com"));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

class DevToolsUIBindingsDirectoryPermissionDialogTest : public testing::Test {
 protected:
  class DialogModelHostForTesting : public ui::DialogModelHost {
   public:
    using DialogModelHost::GetPassKey;
  };

  std::unique_ptr<ui::DialogModel> CreateDialogModel() {
    return DevToolsUIBindings::CreateDirectoryPermissionDialogForTesting(
        "/tmp/example-project",
        base::BindLambdaForTesting([&](bool allowed) { result_ = allowed; }));
  }

  std::unique_ptr<ui::TestDialogModelHost> CreateDialogModelHost() {
    return std::make_unique<ui::TestDialogModelHost>(CreateDialogModel());
  }

  bool CallbackWasCalled() const { return result_.has_value(); }
  bool Result() const {
    CHECK(result_.has_value());
    return *result_;
  }

 private:
  std::optional<bool> result_;
};

TEST_F(DevToolsUIBindingsDirectoryPermissionDialogTest, Accept) {
  auto host = CreateDialogModelHost();

  ui::TestDialogModelHost::Accept(std::move(host));

  ASSERT_TRUE(CallbackWasCalled());
  EXPECT_TRUE(Result());
}

TEST_F(DevToolsUIBindingsDirectoryPermissionDialogTest, Cancel) {
  auto host = CreateDialogModelHost();

  ui::TestDialogModelHost::Cancel(std::move(host));

  ASSERT_TRUE(CallbackWasCalled());
  EXPECT_FALSE(Result());
}

TEST_F(DevToolsUIBindingsDirectoryPermissionDialogTest, Close) {
  auto host = CreateDialogModelHost();

  ui::TestDialogModelHost::Close(std::move(host));

  ASSERT_TRUE(CallbackWasCalled());
  EXPECT_FALSE(Result());
}

TEST_F(DevToolsUIBindingsDirectoryPermissionDialogTest, DestroyWithoutAction) {
  auto host = CreateDialogModelHost();

  ui::TestDialogModelHost::DestroyWithoutAction(std::move(host));

  EXPECT_FALSE(CallbackWasCalled());
}

TEST_F(DevToolsUIBindingsDirectoryPermissionDialogTest,
       CancelButtonInitiallyFocused) {
  auto host = CreateDialogModelHost();

  ui::ElementIdentifier cancel_id =
      host->GetId(ui::TestDialogModelHost::ButtonId::kCancel);
  EXPECT_TRUE(cancel_id);
  EXPECT_EQ(host->GetInitiallyFocusedField(), cancel_id);
}

TEST_F(DevToolsUIBindingsDirectoryPermissionDialogTest,
       DefaultButtonOverriddenToNone) {
  auto dialog = CreateDialogModel();

  EXPECT_EQ(
      dialog->override_default_button(DialogModelHostForTesting::GetPassKey()),
      ui::mojom::DialogButton::kNone);
}

TEST_F(DevToolsUIBindingsDirectoryPermissionDialogTest, EnableInputProtection) {
  auto host = CreateDialogModelHost();

  EXPECT_TRUE(host->GetEnableInputProtection());
}

class DevToolsUIBindingsVisualLoggingTest : public testing::Test {
 public:
  void SetUp() override {
    metrics_recorder_.Initialize();
    profile_ = std::make_unique<TestingProfile>();
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(), base::BindRepeating([](content::BrowserContext*) {
          return static_cast<std::unique_ptr<KeyedService>>(
              std::make_unique<syncer::TestSyncService>());
        }));
    sync_service_ = static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile_.get()));
  }

  void TearDown() override {
    sync_service_ = nullptr;
    metrics_recorder_.Destroy();
  }

 protected:
  static std::optional<int64_t> GetIntMetric(
      const metrics::structured::Event& event,
      const std::string& metric_name) {
    auto it = event.metric_values().find(metric_name);
    if (it == event.metric_values().end()) {
      return std::nullopt;
    }
    if (it->second.value.is_int()) {
      return it->second.value.GetInt();
    }
    return base::ValueToInt64(it->second.value);
  }

  content::BrowserTaskEnvironment task_environment_;
  signin::IdentityTestEnvironment identity_test_env_;
  metrics::structured::TestStructuredMetricsRecorder metrics_recorder_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<syncer::TestSyncService> sync_service_;
  content::TestWebContentsFactory web_contents_factory_;
};

TEST_F(DevToolsUIBindingsVisualLoggingTest,
       RecordsSignedOutStateInSessionStart) {
  sync_service_->SetSignedOut();
  content::WebContents* web_contents =
      web_contents_factory_.CreateWebContents(profile_.get());
  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);
  static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(bindings.get())
      ->RecordClick(ClickEvent{.veid = 42});

  const auto& events = metrics_recorder_.GetEvents();
  ASSERT_GE(events.size(), 1u);
  EXPECT_EQ(events[0].event_name(), "SessionStart");
  EXPECT_THAT(GetIntMetric(events[0], "IsSignedIn"), testing::Optional(0));
  ASSERT_TRUE(GetIntMetric(events[0], "Tags").has_value());
  EXPECT_EQ(*GetIntMetric(events[0], "Tags") & SessionTags::kUserSignedIn, 0);
}

TEST_F(DevToolsUIBindingsVisualLoggingTest,
       RecordsSignedInStateInSessionStart) {
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "sync@devtools.dev", signin::ConsentLevel::kSignin);
  sync_service_->SetSignedIn(signin::ConsentLevel::kSignin,
                             account_info.GetCoreAccountInfo());

  content::WebContents* web_contents =
      web_contents_factory_.CreateWebContents(profile_.get());
  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);
  static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(bindings.get())
      ->RecordClick(ClickEvent{.veid = 42});

  const auto& events = metrics_recorder_.GetEvents();
  ASSERT_GE(events.size(), 1u);
  EXPECT_EQ(events[0].event_name(), "SessionStart");
  EXPECT_THAT(GetIntMetric(events[0], "IsSignedIn"), testing::Optional(1));
  ASSERT_TRUE(GetIntMetric(events[0], "Tags").has_value());
  EXPECT_NE(*GetIntMetric(events[0], "Tags") & SessionTags::kUserSignedIn, 0);
}

TEST_F(DevToolsUIBindingsVisualLoggingTest,
       DoesNotMarkSyncPausedUserAsSignedIn) {
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "sync@devtools.dev", signin::ConsentLevel::kSignin);
  sync_service_->SetSignedIn(signin::ConsentLevel::kSignin,
                             account_info.GetCoreAccountInfo());
  sync_service_->SetPersistentAuthError();

  content::WebContents* web_contents =
      web_contents_factory_.CreateWebContents(profile_.get());
  auto bindings = std::make_unique<DevToolsUIBindings>(web_contents);
  static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(bindings.get())
      ->RecordClick(ClickEvent{.veid = 42});

  const auto& events = metrics_recorder_.GetEvents();
  ASSERT_GE(events.size(), 1u);
  EXPECT_EQ(events[0].event_name(), "SessionStart");
  EXPECT_THAT(GetIntMetric(events[0], "IsSignedIn"), testing::Optional(0));
  ASSERT_TRUE(GetIntMetric(events[0], "Tags").has_value());
  EXPECT_EQ(*GetIntMetric(events[0], "Tags") & SessionTags::kUserSignedIn, 0);
}
