// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/renderer_startup_helper.h"

#include "base/containers/flat_map.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/types/pass_key.h"
#include "components/crx_file/id_util.h"
#include "components/user_prefs/user_prefs.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/agent_page_data.h"
#include "extensions/browser/extension_mojo_binder_registry.h"
#include "extensions/browser/extension_mojo_binder_registry_factory.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_factory.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/extensions_test.h"
#include "extensions/browser/process_map.h"
#include "extensions/browser/script_injection_tracker.h"
#include "extensions/browser/test_extensions_browser_client.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/mojom/host_id.mojom.h"
#include "extensions/common/mojom/renderer.mojom.h"
#include "extensions/common/permissions/permissions_data.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/constants/chromeos_features.h"
#include "chromeos/constants/pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#endif

namespace extensions {

// Class that implements the binding of a new Renderer mojom interface and
// can receive callbacks on it for testing validation.
class RendererStartupHelperInterceptor : public RendererStartupHelper,
                                         public mojom::Renderer {
 public:
  explicit RendererStartupHelperInterceptor(
      content::BrowserContext* browser_context)
      : RendererStartupHelper(browser_context),
        browser_context_(browser_context) {}

  size_t num_activated_extensions() { return activated_extensions_.size(); }

  size_t num_loaded_extensions() { return num_loaded_extensions_; }

  size_t num_loaded_extensions_in_incognito() {
    return num_loaded_extensions_in_incognito_;
  }

  struct LoadedExtensionInfo {
    ExtensionId id;
    bool is_mojo_js_enabled_for_service_worker;
  };

  size_t num_unloaded_extensions() { return unloaded_extensions_.size(); }

  const std::vector<LoadedExtensionInfo>& loaded_params() const {
    return loaded_params_;
  }

  void clear_extensions() {
    activated_extensions_.clear();
    num_loaded_extensions_ = 0;
    num_loaded_extensions_in_incognito_ = 0;
    unloaded_extensions_.clear();
    loaded_params_.clear();
  }

  const URLPatternSet& default_policy_blocked_hosts() const {
    return default_blocked_hosts_;
  }

  const URLPatternSet& default_policy_allowed_hosts() const {
    return default_allowed_hosts_;
  }

 protected:
  mojo::PendingAssociatedRemote<mojom::Renderer> BindNewRendererRemote(
      content::RenderProcessHost* process) override {
    mojo::AssociatedRemote<mojom::Renderer> remote;
    receivers_.Add(this, remote.BindNewEndpointAndPassDedicatedReceiver());
    return remote.Unbind();
  }

 private:
  // mojom::Renderer implementation:
  void ActivateExtension(const ExtensionId& extension_id) override {
    activated_extensions_.push_back(extension_id);
  }
  void SetActivityLoggingEnabled(bool enabled) override {}
  void SetPolicyActivityLoggingEnabled(bool enabled) override {}

  void LoadExtensions(
      std::vector<mojom::ExtensionLoadedParamsPtr> loaded_extensions) override {
    for (const auto& param : loaded_extensions) {
      loaded_params_.push_back(
          {param->id, param->is_mojo_js_enabled_for_service_worker});
      const std::set<raw_ptr<content::RenderProcessHost>>& process_set =
          extension_process_map_[param->id];
      for (content::RenderProcessHost* process : process_set) {
        // Count the invocation of the LoadExtensions method on the normal
        // renderer or the incognito renderer.
        if (process->GetBrowserContext() == browser_context_) {
          num_loaded_extensions_++;
        } else {
          // If RenderProcessHost's context isn't the same as |browser_context_|
          // , assume that the RenderProcessHost is the incognito renderer.
          num_loaded_extensions_in_incognito_++;
        }
      }
    }
  }

  void UnloadExtension(const ExtensionId& extension_id) override {
    unloaded_extensions_.push_back(extension_id);
  }

  void SuspendExtension(
      const ExtensionId& extension_id,
      mojom::Renderer::SuspendExtensionCallback callback) override {
    std::move(callback).Run();
  }

  void CancelSuspendExtension(const ExtensionId& extension_id) override {}

  void SetDeveloperMode(bool current_developer_mode) override {}

  void SetUserScriptsAllowed(const std::string& extension_id,
                             bool allowed) override {}

  void SetSessionInfo(version_info::Channel channel,
                      mojom::FeatureSessionType session) override {}
  void SetSystemFont(const std::string& font_family,
                     const std::string& font_size) override {}

  void SetWebViewPartitionID(const std::string& partition_id) override {}

  void SetScriptingAllowlist(
      const std::vector<ExtensionId>& extension_ids) override {}

  void UpdateUserScriptWorlds(
      std::vector<mojom::UserScriptWorldInfoPtr> info) override {}

  void ClearUserScriptWorldConfig(
      const ExtensionId& extension_id,
      const std::optional<std::string>& world_id) override {}

  void ShouldSuspend(ShouldSuspendCallback callback) override {
    std::move(callback).Run();
  }

  void TransferBlobs(TransferBlobsCallback callback) override {
    std::move(callback).Run();
  }

  void UpdatePermissions(const ExtensionId& extension_id,
                         PermissionSet active_permissions,
                         PermissionSet withheld_permissions,
                         URLPatternSet policy_blocked_hosts,
                         URLPatternSet policy_allowed_hosts,
                         bool uses_default_policy_host_restrictions) override {}

  void UpdateDefaultPolicyHostRestrictions(
      URLPatternSet default_policy_blocked_hosts,
      URLPatternSet default_policy_allowed_hosts) override {
    default_blocked_hosts_.AddPatterns(default_policy_blocked_hosts);
    default_allowed_hosts_.AddPatterns(default_policy_allowed_hosts);
  }

  void UpdateUserHostRestrictions(URLPatternSet user_blocked_hosts,
                                  URLPatternSet user_allowed_hosts) override {}

  void UpdateTabSpecificPermissions(const ExtensionId& extension_id,
                                    URLPatternSet new_hosts,
                                    int tab_id,
                                    bool update_origin_allowlist) override {}

  void UpdateUserScripts(base::ReadOnlySharedMemoryRegion shared_memory,
                         mojom::HostIDPtr host_id) override {}

  void ClearTabSpecificPermissions(
      const std::vector<ExtensionId>& extension_ids,
      int tab_id,
      bool update_origin_allowlist) override {}

  void WatchPages(const std::vector<std::string>& css_selectors) override {}

  URLPatternSet default_blocked_hosts_;
  URLPatternSet default_allowed_hosts_;
  std::vector<ExtensionId> activated_extensions_;
  size_t num_loaded_extensions_;
  size_t num_loaded_extensions_in_incognito_;
  std::vector<ExtensionId> unloaded_extensions_;
  std::vector<LoadedExtensionInfo> loaded_params_;
  raw_ptr<content::BrowserContext> browser_context_;
  mojo::AssociatedReceiverSet<mojom::Renderer> receivers_;
};

class RendererStartupHelperTest : public ExtensionsTest {
 public:
  RendererStartupHelperTest() {}

  RendererStartupHelperTest(const RendererStartupHelperTest&) = delete;
  RendererStartupHelperTest& operator=(const RendererStartupHelperTest&) =
      delete;

  ~RendererStartupHelperTest() override {}

  base::PassKey<RendererStartupHelperTest> CreatePassKey() const {
    return base::PassKey<RendererStartupHelperTest>();
  }

  void SetUp() override {
    ExtensionsTest::SetUp();
    helper_ =
        std::make_unique<RendererStartupHelperInterceptor>(browser_context());
    registry_ =
        ExtensionRegistryFactory::GetForBrowserContext(browser_context());
    render_process_host_ =
        std::make_unique<content::MockRenderProcessHost>(browser_context());
    incognito_render_process_host_ =
        std::make_unique<content::MockRenderProcessHost>(incognito_context());
    extension_ = CreateExtension("ext_1");
    user_prefs::UserPrefs::Set(browser_context(), pref_service());
    user_prefs::UserPrefs::Set(incognito_context(), pref_service());
  }

  void TearDown() override {
    render_process_host_.reset();
    incognito_render_process_host_.reset();
    helper_.reset();
    ExtensionsTest::TearDown();
  }

 protected:
  mojo::AssociatedRemote<mojom::RendererHost> BindRendererHost(
      content::RenderProcessHost& process) {
    mojo::AssociatedRemote<mojom::RendererHost> remote;
    helper_->RendererStartupHelper::receivers_.Add(
        helper_.get(), remote.BindNewEndpointAndPassDedicatedReceiver(),
        process.GetID());
    return remote;
  }

  void SimulateRenderProcessCreated(content::RenderProcessHost* rph) {
    helper_->OnRenderProcessHostCreated(rph);
  }

  void SimulateRenderProcessTerminated(content::RenderProcessHost* rph) {
    helper_->RenderProcessHostDestroyed(rph);
  }

  scoped_refptr<const Extension> CreateExtension(const ExtensionId& id_input) {
    base::DictValue manifest = base::DictValue()
                                   .Set("name", "extension")
                                   .Set("description", "an extension")
                                   .Set("manifest_version", 2)
                                   .Set("version", "0.1");
    return CreateExtension(id_input, std::move(manifest));
  }

  scoped_refptr<const Extension> CreateTheme(const ExtensionId& id_input) {
    base::DictValue manifest = base::DictValue()
                                   .Set("name", "theme")
                                   .Set("description", "a theme")
                                   .Set("theme", base::DictValue())
                                   .Set("manifest_version", 2)
                                   .Set("version", "0.1");
    return CreateExtension(id_input, std::move(manifest));
  }

  scoped_refptr<const Extension> CreatePlatformApp(
      const ExtensionId& id_input) {
    base::DictValue background = base::DictValue().Set(
        "scripts", base::ListValue().Append("background.js"));
    base::DictValue manifest =
        base::DictValue()
            .Set("name", "platform_app")
            .Set("description", "a platform app")
            .Set("app",
                 base::DictValue().Set("background", std::move(background)))
            .Set("manifest_version", 2)
            .Set("version", "0.1");
    return CreateExtension(id_input, std::move(manifest));
  }

  void AddExtensionToRegistry(scoped_refptr<const Extension> extension) {
    registry_->AddEnabled(extension);
  }

  void RemoveExtensionFromRegistry(scoped_refptr<const Extension> extension) {
    registry_->RemoveEnabled(extension->id());
  }

  bool IsProcessInitialized(content::RenderProcessHost* rph) {
    return helper_->process_mojo_map_.contains(rph);
  }

  bool IsExtensionLoaded(const Extension& extension) {
    return helper_->extension_process_map_.contains(extension.id());
  }

  bool IsExtensionLoadedInProcess(const Extension& extension,
                                  content::RenderProcessHost* rph) {
    return IsExtensionLoaded(extension) &&
           helper_->extension_process_map_[extension.id()].contains(rph);
  }

  bool IsExtensionPendingActivationInProcess(const Extension& extension,
                                             content::RenderProcessHost* rph) {
    return helper_->pending_active_extensions_.contains(rph) &&
           helper_->pending_active_extensions_[rph].contains(extension.id());
  }

  std::unique_ptr<RendererStartupHelperInterceptor> helper_;
  raw_ptr<ExtensionRegistry, DanglingUntriaged> registry_;  // Weak.
  std::unique_ptr<content::MockRenderProcessHost> render_process_host_;
  std::unique_ptr<content::MockRenderProcessHost>
      incognito_render_process_host_;
  scoped_refptr<const Extension> extension_;

 private:
  scoped_refptr<const Extension> CreateExtension(const ExtensionId& id_input,
                                                 base::DictValue manifest) {
    return ExtensionBuilder()
        .SetManifest(std::move(manifest))
        .SetID(crx_file::id_util::GenerateId(id_input))
        .Build();
  }
};

// Tests extension loading, unloading and activation and render process creation
// and termination.
TEST_F(RendererStartupHelperTest, NormalExtensionLifecycle) {
  // Initialize render process.
  EXPECT_FALSE(IsProcessInitialized(render_process_host_.get()));
  SimulateRenderProcessCreated(render_process_host_.get());
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(IsProcessInitialized(render_process_host_.get()));

  // Enable extension.
  helper_->clear_extensions();
  EXPECT_FALSE(IsExtensionLoaded(*extension_));
  AddExtensionToRegistry(extension_);
  helper_->OnExtensionLoaded(*extension_);
  EXPECT_TRUE(
      IsExtensionLoadedInProcess(*extension_, render_process_host_.get()));
  EXPECT_FALSE(IsExtensionPendingActivationInProcess(
      *extension_, render_process_host_.get()));
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, helper_->num_loaded_extensions());

  // Activate extension.
  helper_->ActivateExtensionInProcess(*extension_, render_process_host_.get());
  EXPECT_FALSE(IsExtensionPendingActivationInProcess(
      *extension_, render_process_host_.get()));
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, helper_->num_activated_extensions());

  // Disable extension.
  helper_->clear_extensions();
  RemoveExtensionFromRegistry(extension_);
  helper_->OnExtensionUnloaded(*extension_);
  EXPECT_FALSE(IsExtensionLoaded(*extension_));
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, helper_->num_unloaded_extensions());

  // Extension enabled again.
  helper_->clear_extensions();
  AddExtensionToRegistry(extension_);
  helper_->OnExtensionLoaded(*extension_);
  EXPECT_TRUE(
      IsExtensionLoadedInProcess(*extension_, render_process_host_.get()));
  EXPECT_FALSE(IsExtensionPendingActivationInProcess(
      *extension_, render_process_host_.get()));
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, helper_->num_loaded_extensions());

  // Render Process terminated.
  SimulateRenderProcessTerminated(render_process_host_.get());
  EXPECT_FALSE(IsProcessInitialized(render_process_host_.get()));
  EXPECT_TRUE(IsExtensionLoaded(*extension_));
  EXPECT_FALSE(
      IsExtensionLoadedInProcess(*extension_, render_process_host_.get()));
  EXPECT_FALSE(IsExtensionPendingActivationInProcess(
      *extension_, render_process_host_.get()));
}

namespace {

enum class ActivityKind { kAPI, kEvent, kDOM };

class ActivityLogBrowserClient : public TestExtensionsBrowserClient {
 public:
  struct Action {
    ActivityKind kind;
    raw_ptr<content::BrowserContext> context;
    ExtensionId extension_id;
    std::string call_name;
  };
  std::vector<Action> actions;

  void AddAPIActionToActivityLog(content::BrowserContext* context,
                                 const ExtensionId& extension_id,
                                 const std::string& call_name,
                                 base::ListValue args,
                                 const std::string& extra) override {
    actions.push_back({ActivityKind::kAPI, context, extension_id, call_name});
  }
  void AddEventToActivityLog(content::BrowserContext* context,
                             const ExtensionId& extension_id,
                             const std::string& call_name,
                             base::ListValue args,
                             const std::string& extra) override {
    actions.push_back({ActivityKind::kEvent, context, extension_id, call_name});
  }
  void AddDOMActionToActivityLog(content::BrowserContext* context,
                                 const ExtensionId& extension_id,
                                 const std::string& call_name,
                                 base::ListValue args,
                                 const GURL& url,
                                 const std::u16string& url_title,
                                 int call_type) override {
    actions.push_back({ActivityKind::kDOM, context, extension_id, call_name});
  }
};

}  // namespace

class RendererActivityLogTest
    : public RendererStartupHelperTest,
      public testing::WithParamInterface<ActivityKind> {
 public:
  void SetUp() override {
    SetExtensionsBrowserClient(std::make_unique<ActivityLogBrowserClient>());
    RendererStartupHelperTest::SetUp();
    AddExtensionToRegistry(extension_);
  }

 protected:
  ActivityLogBrowserClient& client() {
    return *static_cast<ActivityLogBrowserClient*>(extensions_browser_client());
  }

  std::string DefaultCallName() const {
    switch (GetParam()) {
      case ActivityKind::kAPI:
        return "runtime.sendMessage";
      case ActivityKind::kEvent:
        return "runtime.onMessage";
      case ActivityKind::kDOM:
        return "Document.createElement";
    }
  }

  void Send(mojo::AssociatedRemote<mojom::RendererHost>& remote,
            const std::optional<ExtensionId>& id,
            const std::string& call_name = "") {
    const std::string name = call_name.empty() ? DefaultCallName() : call_name;
    switch (GetParam()) {
      case ActivityKind::kAPI:
        remote->AddAPIActionToActivityLog(id, name, base::ListValue(), "");
        break;
      case ActivityKind::kEvent:
        remote->AddEventToActivityLog(id, name, base::ListValue(), "");
        break;
      case ActivityKind::kDOM:
        remote->AddDOMActionToActivityLog(id.value(), name, base::ListValue(),
                                          GURL(), u"", 0);
        break;
    }
  }

  void ExpectAllowed(content::RenderProcessHost& process,
                     const std::optional<ExtensionId>& id,
                     const std::string& call_name = "") {
    client().actions.clear();
    auto remote = BindRendererHost(process);
    Send(remote, id, call_name);
    remote.FlushForTesting();
    ASSERT_EQ(1u, client().actions.size());
    const auto& action = client().actions.front();
    EXPECT_EQ(GetParam(), action.kind);
    EXPECT_EQ(process.GetBrowserContext(), action.context);
    EXPECT_EQ(id.value_or(""), action.extension_id);
    EXPECT_EQ(call_name.empty() ? DefaultCallName() : call_name,
              action.call_name);
  }

  void ExpectDropped(content::RenderProcessHost& process,
                     const ExtensionId& id,
                     const std::string& call_name = "") {
    client().actions.clear();
    auto remote = BindRendererHost(process);
    Send(remote, id, call_name);
    remote.FlushForTesting();
    EXPECT_TRUE(client().actions.empty());
    EXPECT_TRUE(remote.is_connected());
  }

  void ExpectRejected(content::RenderProcessHost& process,
                      const ExtensionId& id) {
    client().actions.clear();
    mojo::test::BadMessageObserver observer;
    auto remote = BindRendererHost(process);
    Send(remote, id);
    EXPECT_EQ("Renderer cannot log activity for an unauthorized extension ID.",
              observer.WaitForBadMessage());
    EXPECT_TRUE(client().actions.empty());
  }
};

TEST_P(RendererActivityLogTest, ExtensionProcess) {
  ProcessMap::Get(browser_context())
      ->Insert(extension_->id(), render_process_host_->GetID());
  ExpectAllowed(*render_process_host_, extension_->id());
}

TEST_P(RendererActivityLogTest, CommittedExtensionOrigin) {
  auto contents = content::WebContentsTester::CreateTestWebContents(
      browser_context(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      contents.get(), extension_->GetResourceURL("page.html"));
  auto& process = *contents->GetPrimaryMainFrame()->GetProcess();
  ASSERT_FALSE(ProcessMap::Get(browser_context())
                   ->Contains(extension_->id(), process.GetID()));
  if (GetParam() == ActivityKind::kDOM) {
    ExpectAllowed(process, extension_->id());
  } else {
    ExpectDropped(process, extension_->id());
  }
  auto other = CreateExtension("other");
  AddExtensionToRegistry(other);
  ExpectRejected(process, other->id());
  client().actions.clear();
}

// Tests that a process with an agent page can log API activity for the
// extension, but not DOM actions, which agent pages never log.
TEST_P(RendererActivityLogTest, AgentPage) {
  auto contents = content::WebContentsTester::CreateTestWebContents(
      browser_context(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      contents.get(), GURL("https://example.com/"));
  content::RenderFrameHost* frame = contents->GetPrimaryMainFrame();
  AgentPageData::CreateForCurrentDocument(frame, extension_->id());
  switch (GetParam()) {
    case ActivityKind::kAPI:
      ExpectAllowed(*frame->GetProcess(), extension_->id());
      break;
    case ActivityKind::kEvent:
      // `runtime.onMessage` isn't available to agent pages.
      ExpectDropped(*frame->GetProcess(), extension_->id());
      break;
    case ActivityKind::kDOM:
      ExpectRejected(*frame->GetProcess(), extension_->id());
      break;
  }
}

TEST_P(RendererActivityLogTest, SandboxedExtensionOrigin) {
  auto contents = content::WebContentsTester::CreateTestWebContents(
      browser_context(), nullptr);
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      extension_->GetResourceURL("sandbox.html"), contents.get());
  navigation->SetResponseHeaders(base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(
          "HTTP/1.1 200 OK\nContent-Security-Policy: sandbox "
          "allow-scripts\n\n")));
  navigation->Commit();
  auto* frame = contents->GetPrimaryMainFrame();
  ASSERT_TRUE(frame->IsSandboxed(network::mojom::WebSandboxFlags::kOrigin));
  ASSERT_TRUE(frame->GetLastCommittedOrigin().opaque());
  auto& process = *frame->GetProcess();
  ASSERT_FALSE(ProcessMap::Get(browser_context())
                   ->Contains(extension_->id(), process.GetID()));
  if (GetParam() == ActivityKind::kDOM) {
    ExpectAllowed(process, extension_->id());
  } else {
    ExpectDropped(process, extension_->id());
  }
  auto other = CreateExtension("other");
  AddExtensionToRegistry(other);
  ExpectRejected(process, other->id());
  client().actions.clear();
}

TEST_P(RendererActivityLogTest, HostedAppProcess) {
  auto app =
      ExtensionBuilder()
          .SetManifest(
              base::DictValue()
                  .Set("name", "Hosted app")
                  .Set("version", "1")
                  .Set("manifest_version", 2)
                  .Set("app",
                       base::DictValue().Set(
                           "launch", base::DictValue().Set(
                                         "web_url", "https://example.com/"))))
          .Build();
  ASSERT_TRUE(app->is_hosted_app());
  AddExtensionToRegistry(app);
  ProcessMap::Get(browser_context())
      ->Insert(app->id(), render_process_host_->GetID());
  if (GetParam() == ActivityKind::kDOM) {
    ExpectAllowed(*render_process_host_, app->id());
  } else {
    // The runtime API's default extension types exclude hosted apps, including
    // runtime.sendMessage and runtime.onMessage.
    ExpectDropped(*render_process_host_, app->id());
    if (GetParam() == ActivityKind::kAPI) {
      // lastError explicitly permits all extension types and contexts. Keep a
      // positive policy check for an API name available to a hosted app.
      ExpectAllowed(*render_process_host_, app->id(), "runtime.lastError");
    }
  }
  ExpectRejected(*render_process_host_, extension_->id());
}

TEST_P(RendererActivityLogTest, ContentScript) {
  ScriptInjectionTracker::AddExtensionThatRanContentScriptsInProcessForTesting(
      *render_process_host_, extension_->id());
  ExpectAllowed(*render_process_host_, extension_->id());
  auto other = CreateExtension("other");
  AddExtensionToRegistry(other);
  ExpectRejected(*render_process_host_, other->id());
}

TEST_P(RendererActivityLogTest, UserScript) {
  ScriptInjectionTracker::AddExtensionThatRanUserScriptsInProcessForTesting(
      *render_process_host_, extension_->id());
  ExpectAllowed(*render_process_host_, extension_->id());
  auto other = CreateExtension("other");
  AddExtensionToRegistry(other);
  ExpectRejected(*render_process_host_, other->id());
}

TEST_P(RendererActivityLogTest, ScriptCannotLogPrivilegedActivity) {
  auto extension = ExtensionBuilder("privileged")
                       .SetManifestVersion(3)
                       .AddAPIPermission("scripting")
                       .Build();
  AddExtensionToRegistry(extension);
  ScriptInjectionTracker::AddExtensionThatRanContentScriptsInProcessForTesting(
      *render_process_host_, extension->id());
  const std::string name = GetParam() == ActivityKind::kEvent
                               ? "runtime.onConnectExternal"
                               : "scripting.executeScript";
  if (GetParam() == ActivityKind::kDOM) {
    // DOM names aren't API feature names.
    ExpectAllowed(*render_process_host_, extension->id());
  } else {
    ExpectDropped(*render_process_host_, extension->id(), name);
    ProcessMap::Get(browser_context())
        ->Insert(extension->id(), render_process_host_->GetID());
    ExpectAllowed(*render_process_host_, extension->id(), name);
  }
}

TEST_P(RendererActivityLogTest, UserScriptCannotBorrowContentScriptAPIs) {
  if (GetParam() == ActivityKind::kDOM) {
    GTEST_SKIP() << "DOM names are not API feature names.";
  }
  auto extension = ExtensionBuilder("storage")
                       .SetManifestVersion(3)
                       .AddAPIPermission("storage")
                       .Build();
  AddExtensionToRegistry(extension);
  ScriptInjectionTracker::AddExtensionThatRanUserScriptsInProcessForTesting(
      *render_process_host_, extension->id());
  const std::string name = GetParam() == ActivityKind::kAPI
                               ? "storage.local.get"
                               : "storage.onChanged";
  ExpectDropped(*render_process_host_, extension->id(), name);
  ScriptInjectionTracker::AddExtensionThatRanContentScriptsInProcessForTesting(
      *render_process_host_, extension->id());
  ExpectAllowed(*render_process_host_, extension->id(), name);
}

TEST_P(RendererActivityLogTest, ScriptCannotLogUnknownAPI) {
  if (GetParam() == ActivityKind::kDOM) {
    GTEST_SKIP() << "DOM names are not API feature names.";
  }
  ScriptInjectionTracker::AddExtensionThatRanContentScriptsInProcessForTesting(
      *render_process_host_, extension_->id());
  ExpectDropped(*render_process_host_, extension_->id(),
                "unknownNamespace.call");
}

TEST_P(RendererActivityLogTest, UnrelatedExtension) {
  ProcessMap::Get(browser_context())
      ->Insert(extension_->id(), render_process_host_->GetID());
  auto other = CreateExtension("other");
  AddExtensionToRegistry(other);
  ExpectRejected(*render_process_host_, other->id());
}

TEST_P(RendererActivityLogTest, UnassociatedProcess) {
  ExpectRejected(*render_process_host_, extension_->id());
}

TEST_P(RendererActivityLogTest, MissingOptionalID) {
  if (GetParam() == ActivityKind::kDOM) {
    GTEST_SKIP() << "DOM activity requires an extension ID.";
  }
  auto remote = BindRendererHost(*render_process_host_);
  Send(remote, std::nullopt);
  remote.FlushForTesting();
  EXPECT_TRUE(client().actions.empty());
  EXPECT_TRUE(remote.is_connected());
}

// Queue a legitimate message before the registry changes, then dispatch it
// afterwards. Process membership alone must not keep logging enabled.
TEST_P(RendererActivityLogTest, DisabledBeforeDispatch) {
  ProcessMap::Get(browser_context())
      ->Insert(extension_->id(), render_process_host_->GetID());
  auto remote = BindRendererHost(*render_process_host_);
  Send(remote, extension_->id());
  registry_->AddDisabled(extension_);
  RemoveExtensionFromRegistry(extension_);
  remote.FlushForTesting();
  EXPECT_TRUE(client().actions.empty());
  EXPECT_TRUE(remote.is_connected());
}

TEST_P(RendererActivityLogTest, UnloadedBeforeDispatch) {
  auto remote = BindRendererHost(*render_process_host_);
  Send(remote, extension_->id());
  RemoveExtensionFromRegistry(extension_);
  remote.FlushForTesting();
  EXPECT_TRUE(client().actions.empty());
  EXPECT_TRUE(remote.is_connected());
}

TEST_P(RendererActivityLogTest, UnloadedContentScript) {
  ScriptInjectionTracker::AddExtensionThatRanContentScriptsInProcessForTesting(
      *render_process_host_, extension_->id());
  auto remote = BindRendererHost(*render_process_host_);
  Send(remote, extension_->id());
  RemoveExtensionFromRegistry(extension_);
  ASSERT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *render_process_host_, extension_->id()));
  remote.FlushForTesting();
  EXPECT_TRUE(client().actions.empty());
  EXPECT_TRUE(remote.is_connected());
}

TEST_P(RendererActivityLogTest, UnloadedUserScript) {
  ScriptInjectionTracker::AddExtensionThatRanUserScriptsInProcessForTesting(
      *render_process_host_, extension_->id());
  auto remote = BindRendererHost(*render_process_host_);
  Send(remote, extension_->id());
  RemoveExtensionFromRegistry(extension_);
  ASSERT_TRUE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *render_process_host_, extension_->id()));
  remote.FlushForTesting();
  EXPECT_TRUE(client().actions.empty());
  EXPECT_TRUE(remote.is_connected());
}

TEST_P(RendererActivityLogTest, UnknownExtension) {
  auto remote = BindRendererHost(*render_process_host_);
  Send(remote, CreateExtension("not_installed")->id());
  remote.FlushForTesting();
  EXPECT_TRUE(client().actions.empty());
  EXPECT_TRUE(remote.is_connected());
}

TEST_P(RendererActivityLogTest, IncognitoSender) {
  // Hidden and unknown IDs must have the same non-disconnecting response.
  ExpectDropped(*incognito_render_process_host_, extension_->id());
  ExpectDropped(*incognito_render_process_host_,
                CreateExtension("not_installed")->id());
  ProcessMap::Get(incognito_context())
      ->Insert(extension_->id(), incognito_render_process_host_->GetID());
  ExpectDropped(*incognito_render_process_host_, extension_->id());

  ExtensionPrefs::Get(browser_context())
      ->SetIsIncognitoEnabled(extension_->id(), true);
  ExpectAllowed(*incognito_render_process_host_, extension_->id());
  ExtensionPrefs::Get(browser_context())
      ->SetIsIncognitoEnabled(extension_->id(), false);
  // A stale process association must not survive revocation of visibility.
  ExpectDropped(*incognito_render_process_host_, extension_->id());
}

INSTANTIATE_TEST_SUITE_P(All,
                         RendererActivityLogTest,
                         testing::Values(ActivityKind::kAPI,
                                         ActivityKind::kEvent,
                                         ActivityKind::kDOM));

class RendererMessageBundleTest : public RendererStartupHelperTest {
 protected:
  using Messages = base::flat_map<std::string, std::string>;

  void ExpectBundle(content::RenderProcessHost& process,
                    const ExtensionId& id,
                    const std::optional<GURL>& resource = std::nullopt) {
    auto remote = BindRendererHost(process);
    base::test::TestFuture<Messages> future;
    remote->GetMessageBundle(id, resource,
                             future.GetCallback<const Messages&>());
    ASSERT_TRUE(future.Wait());
    EXPECT_FALSE(future.Get().empty());
    EXPECT_TRUE(remote.is_connected());
  }

  void ExpectRejected(content::RenderProcessHost& process,
                      const ExtensionId& id,
                      const std::optional<GURL>& resource = std::nullopt) {
    auto remote = BindRendererHost(process);
    base::test::TestFuture<Messages> future;
    remote->GetMessageBundle(id, resource,
                             future.GetCallback<const Messages&>());
    ASSERT_TRUE(future.Wait());
    EXPECT_TRUE(future.Get().empty());
    remote.FlushForTesting();
    EXPECT_TRUE(remote.is_connected());
  }
};

TEST_F(RendererMessageBundleTest, ExtensionAndContentScript) {
  AddExtensionToRegistry(extension_);
  ProcessMap::Get(browser_context())
      ->Insert(extension_->id(), render_process_host_->GetID());
  ExpectBundle(*render_process_host_, extension_->id());
  auto other = CreateExtension("other");
  AddExtensionToRegistry(other);
  ExpectRejected(*render_process_host_, other->id());
  ScriptInjectionTracker::AddExtensionThatRanContentScriptsInProcessForTesting(
      *render_process_host_, other->id());
  ExpectBundle(*render_process_host_, other->id());
}

TEST_F(RendererMessageBundleTest, AgentPage) {
  AddExtensionToRegistry(extension_);
  auto contents = content::WebContentsTester::CreateTestWebContents(
      browser_context(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      contents.get(), GURL("https://example.com/"));
  content::RenderFrameHost* frame = contents->GetPrimaryMainFrame();
  AgentPageData::CreateForCurrentDocument(frame, extension_->id());
  ExpectRejected(*frame->GetProcess(), extension_->id());
}

TEST_F(RendererMessageBundleTest, UnassociatedAndUnloadedExtension) {
  AddExtensionToRegistry(extension_);
  ExpectRejected(*render_process_host_, extension_->id());
  registry_->RemoveEnabled(extension_->id());
  auto remote = BindRendererHost(*render_process_host_);
  base::test::TestFuture<Messages> future;
  remote->GetMessageBundle(extension_->id(), std::nullopt,
                           future.GetCallback<const Messages&>());
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_TRUE(remote.is_connected());
}

TEST_F(RendererMessageBundleTest, RetryAfterAssociationIsRecorded) {
  AddExtensionToRegistry(extension_);
  auto remote = BindRendererHost(*render_process_host_);
  base::test::TestFuture<Messages> denied;
  remote->GetMessageBundle(extension_->id(), std::nullopt,
                           denied.GetCallback<const Messages&>());
  ASSERT_TRUE(denied.Wait());
  EXPECT_TRUE(denied.Get().empty());
  remote.FlushForTesting();
  ASSERT_TRUE(remote.is_connected());

  ScriptInjectionTracker::AddExtensionThatRanContentScriptsInProcessForTesting(
      *render_process_host_, extension_->id());
  base::test::TestFuture<Messages> allowed;
  remote->GetMessageBundle(extension_->id(), std::nullopt,
                           allowed.GetCallback<const Messages&>());
  ASSERT_TRUE(allowed.Wait());
  EXPECT_FALSE(allowed.Get().empty());
  EXPECT_TRUE(remote.is_connected());
}

TEST_F(RendererMessageBundleTest, IncognitoVisibility) {
  AddExtensionToRegistry(extension_);
  auto expect_hidden = [&](const ExtensionId& id) {
    auto remote = BindRendererHost(*incognito_render_process_host_);
    base::test::TestFuture<Messages> future;
    remote->GetMessageBundle(id, std::nullopt,
                             future.GetCallback<const Messages&>());
    ASSERT_TRUE(future.Wait());
    EXPECT_TRUE(future.Get().empty());
    remote.FlushForTesting();
    EXPECT_TRUE(remote.is_connected());
  };
  expect_hidden(extension_->id());
  expect_hidden(CreateExtension("not_installed")->id());
  ProcessMap::Get(incognito_context())
      ->Insert(extension_->id(), incognito_render_process_host_->GetID());
  expect_hidden(extension_->id());
  ExtensionPrefs::Get(browser_context())
      ->SetIsIncognitoEnabled(extension_->id(), true);
  ExpectBundle(*incognito_render_process_host_, extension_->id());
  ExtensionPrefs::Get(browser_context())
      ->SetIsIncognitoEnabled(extension_->id(), false);
  expect_hidden(extension_->id());
}

TEST_F(RendererMessageBundleTest, WebAccessibleLocalization) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  ASSERT_TRUE(
      base::WriteFile(dir.GetPath().AppendASCII("style.css"), "body {}"));
  ASSERT_TRUE(
      base::WriteFile(dir.GetPath().AppendASCII("dynamic.css"), "body {}"));
  ASSERT_TRUE(
      base::CreateDirectory(dir.GetPath().AppendASCII("missing-dir.css")));
  auto extension =
      ExtensionBuilder("localized")
          .SetPath(dir.GetPath())
          .SetManifestVersion(3)
          .SetManifestKey(
              "web_accessible_resources",
              base::ListValue()
                  .Append(base::DictValue()
                              .Set("resources", base::ListValue()
                                                    .Append("style.css")
                                                    .Append("missing*.css")
                                                    .Append("image.png"))
                              .Set("matches", base::ListValue().Append(
                                                  "https://allowed.test/*")))
                  .Append(base::DictValue()
                              .Set("resources",
                                   base::ListValue().Append("dynamic.css"))
                              .Set("matches", base::ListValue().Append(
                                                  "https://allowed.test/*"))
                              .Set("use_dynamic_url", true)))
          .Build();
  AddExtensionToRegistry(extension);
  auto contents = content::WebContentsTester::CreateTestWebContents(
      browser_context(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      contents.get(), GURL("https://allowed.test/"));
  auto& process = *contents->GetPrimaryMainFrame()->GetProcess();
  {
    SCOPED_TRACE("static public CSS");
    ExpectBundle(process, extension->id(),
                 extension->GetResourceURL("style.css"));
  }
  {
    SCOPED_TRACE("dynamic public CSS");
    ExpectBundle(
        process, extension->id(),
        GURL("chrome-extension://" + extension->guid() + "/dynamic.css"));
  }
  {
    SCOPED_TRACE("dynamic CSS through static URL");
    ExpectRejected(process, extension->id(),
                   extension->GetResourceURL("dynamic.css"));
  }
  {
    SCOPED_TRACE("non-CSS resource");
    ExpectRejected(process, extension->id(),
                   extension->GetResourceURL("image.png"));
  }
  {
    SCOPED_TRACE("missing CSS file");
    ExpectRejected(process, extension->id(),
                   extension->GetResourceURL("missing-file.css"));
  }
  {
    SCOPED_TRACE("CSS directory");
    ExpectRejected(process, extension->id(),
                   extension->GetResourceURL("missing-dir.css"));
  }
  {
    SCOPED_TRACE("no resource URL");
    ExpectRejected(process, extension->id());
  }
  {
    SCOPED_TRACE("private CSS");
    ExpectRejected(process, extension->id(),
                   extension->GetResourceURL("private.css"));
  }
  {
    SCOPED_TRACE("non-extension URL");
    ExpectRejected(process, extension->id(),
                   GURL("https://allowed.test/style.css"));
  }
  auto sandboxed_contents = content::WebContentsTester::CreateTestWebContents(
      browser_context(), nullptr);
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://allowed.test/sandbox"), sandboxed_contents.get());
  navigation->SetResponseHeaders(base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(
          "HTTP/1.1 200 OK\nContent-Security-Policy: sandbox "
          "allow-scripts\n\n")));
  navigation->Commit();
  auto* frame = sandboxed_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(frame->GetLastCommittedOrigin().opaque());
  {
    SCOPED_TRACE("sandboxed frame");
    ExpectBundle(*frame->GetProcess(), extension->id(),
                 extension->GetResourceURL("style.css"));
  }
  {
    SCOPED_TRACE("pdf content process");
    auto* pdf_rph =
        static_cast<content::MockRenderProcessHost*>(frame->GetProcess());
    pdf_rph->SetIsPdf(true);
    ExpectRejected(*pdf_rph, extension->id(),
                   extension->GetResourceURL("style.css"));
    pdf_rph->SetIsPdf(false);
  }
  auto incognito_contents = content::WebContentsTester::CreateTestWebContents(
      incognito_context(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      incognito_contents.get(), GURL("https://allowed.test/"));
  auto& incognito_process =
      *incognito_contents->GetPrimaryMainFrame()->GetProcess();
  const GURL css_url = extension->GetResourceURL("style.css");
  {
    SCOPED_TRACE("incognito disabled");
    ExpectRejected(incognito_process, extension->id(), css_url);
  }
  ExtensionPrefs::Get(browser_context())
      ->SetIsIncognitoEnabled(extension->id(), true);
  {
    SCOPED_TRACE("incognito enabled");
    ExpectBundle(incognito_process, extension->id(), css_url);
  }
  ExtensionPrefs::Get(browser_context())
      ->SetIsIncognitoEnabled(extension->id(), false);
  {
    SCOPED_TRACE("incognito revoked");
    ExpectRejected(incognito_process, extension->id(), css_url);
  }
  auto other_contents = content::WebContentsTester::CreateTestWebContents(
      browser_context(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      other_contents.get(), GURL("https://denied.test/"));
  {
    SCOPED_TRACE("disallowed origin");
    ExpectRejected(*other_contents->GetPrimaryMainFrame()->GetProcess(),
                   extension->id(), extension->GetResourceURL("style.css"));
  }
}

// Tests that activating an extension in an uninitialized render process works
// fine.
TEST_F(RendererStartupHelperTest, EnabledBeforeProcessInitialized) {
  EXPECT_FALSE(IsProcessInitialized(render_process_host_.get()));

  // Enable extension. The render process isn't initialized yet, so the
  // extension should be added to the list of extensions awaiting activation.
  helper_->clear_extensions();
  AddExtensionToRegistry(extension_);
  helper_->OnExtensionLoaded(*extension_);
  helper_->ActivateExtensionInProcess(*extension_, render_process_host_.get());
  ASSERT_EQ(0u, helper_->num_loaded_extensions());
  EXPECT_TRUE(IsExtensionLoaded(*extension_));
  EXPECT_FALSE(
      IsExtensionLoadedInProcess(*extension_, render_process_host_.get()));
  EXPECT_TRUE(IsExtensionPendingActivationInProcess(
      *extension_, render_process_host_.get()));

  // Initialize PermissionsData default policy hosts restrictions.
  // During the process initialization, UpdateDefaultPolicyHostRestrictions
  // will be called with the default policy values returned by PermissionsData.
  URLPatternSet default_blocked_hosts;
  URLPatternSet default_allowed_hosts;
  default_blocked_hosts.AddPattern(
      URLPattern(URLPattern::SCHEME_ALL, "*://*.example.com/*"));
  default_allowed_hosts.AddPattern(
      URLPattern(URLPattern::SCHEME_ALL, "*://test.example2.com/*"));
  PermissionsData::SetDefaultPolicyHostRestrictions(
      util::GetBrowserContextId(browser_context()), default_blocked_hosts,
      default_allowed_hosts);

  // Initialize the render process.
  SimulateRenderProcessCreated(render_process_host_.get());
  // The renderer would have been sent multiple initialization messages
  // including the loading and activation messages for the extension.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, helper_->num_loaded_extensions());

  // Method UpdateDefaultPolicyHostRestrictions() from mojom::Renderer should
  // have been called with the default policy for blocked/allowed hosts given by
  // PermissionsData, which was initialized above.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(default_blocked_hosts, helper_->default_policy_blocked_hosts());
  EXPECT_EQ(default_allowed_hosts, helper_->default_policy_allowed_hosts());

  EXPECT_TRUE(IsProcessInitialized(render_process_host_.get()));
  EXPECT_TRUE(
      IsExtensionLoadedInProcess(*extension_, render_process_host_.get()));
  EXPECT_FALSE(IsExtensionPendingActivationInProcess(
      *extension_, render_process_host_.get()));
}

// Tests that themes aren't loaded in a renderer process.
TEST_F(RendererStartupHelperTest, LoadTheme) {
  // Initialize render process.
  EXPECT_FALSE(IsProcessInitialized(render_process_host_.get()));
  SimulateRenderProcessCreated(render_process_host_.get());
  EXPECT_TRUE(IsProcessInitialized(render_process_host_.get()));

  scoped_refptr<const Extension> extension(CreateTheme("theme"));
  ASSERT_TRUE(extension->is_theme());

  // Enable the theme. Verify it isn't loaded and activated in the renderer.
  EXPECT_FALSE(IsExtensionLoaded(*extension));
  AddExtensionToRegistry(extension_);
  helper_->OnExtensionLoaded(*extension);
  EXPECT_TRUE(IsExtensionLoaded(*extension));
  EXPECT_FALSE(
      IsExtensionLoadedInProcess(*extension, render_process_host_.get()));

  helper_->ActivateExtensionInProcess(*extension, render_process_host_.get());
  EXPECT_FALSE(IsExtensionPendingActivationInProcess(
      *extension, render_process_host_.get()));

  helper_->OnExtensionUnloaded(*extension);
  EXPECT_FALSE(IsExtensionLoaded(*extension));
}

// Tests that only incognito-enabled extensions are loaded in an incognito
// context.
TEST_F(RendererStartupHelperTest, ExtensionInIncognitoRenderer) {
  // Initialize the incognito renderer.
  EXPECT_FALSE(IsProcessInitialized(incognito_render_process_host_.get()));
  SimulateRenderProcessCreated(incognito_render_process_host_.get());
  EXPECT_TRUE(IsProcessInitialized(incognito_render_process_host_.get()));

  // Enable the extension. It should not be loaded in the initialized incognito
  // renderer.
  helper_->clear_extensions();
  EXPECT_FALSE(util::IsIncognitoEnabled(extension_->id(), browser_context()));
  EXPECT_FALSE(IsExtensionLoaded(*extension_));
  AddExtensionToRegistry(extension_);
  helper_->OnExtensionLoaded(*extension_);
  EXPECT_EQ(0u, helper_->num_loaded_extensions());
  EXPECT_EQ(0u, helper_->num_loaded_extensions_in_incognito());
  EXPECT_TRUE(IsExtensionLoaded(*extension_));
  EXPECT_FALSE(IsExtensionLoadedInProcess(
      *extension_, incognito_render_process_host_.get()));
  EXPECT_FALSE(
      IsExtensionLoadedInProcess(*extension_, render_process_host_.get()));

  // Initialize the normal renderer. The extension should get loaded in it.
  helper_->clear_extensions();
  EXPECT_FALSE(IsProcessInitialized(render_process_host_.get()));
  SimulateRenderProcessCreated(render_process_host_.get());
  EXPECT_TRUE(IsProcessInitialized(render_process_host_.get()));
  EXPECT_TRUE(
      IsExtensionLoadedInProcess(*extension_, render_process_host_.get()));
  EXPECT_FALSE(IsExtensionLoadedInProcess(
      *extension_, incognito_render_process_host_.get()));
  // Multiple initialization messages including the extension load message
  // should be dispatched to the non-incognito renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, helper_->num_loaded_extensions());
  ASSERT_EQ(0u, helper_->num_loaded_extensions_in_incognito());

  // Enable the extension in incognito mode. This will reload the extension.
  helper_->clear_extensions();
  ExtensionPrefs::Get(browser_context())
      ->SetIsIncognitoEnabled(extension_->id(), true);
  helper_->OnExtensionUnloaded(*extension_);
  helper_->OnExtensionLoaded(*extension_);
  EXPECT_TRUE(IsExtensionLoadedInProcess(*extension_,
                                         incognito_render_process_host_.get()));
  EXPECT_TRUE(
      IsExtensionLoadedInProcess(*extension_, render_process_host_.get()));
  // The extension would not have been unloaded from the incognito renderer
  // since it wasn't loaded.
  base::RunLoop().RunUntilIdle();
  // LoadExtensions are called twice because it's also called by
  // RendererStartupHelper::InitializeProcess as soon as a RenderProcessHost
  // instance is created.
  ASSERT_EQ(2u, helper_->num_loaded_extensions_in_incognito());

  // The extension would be first unloaded and then loaded from the normal
  // renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, helper_->num_unloaded_extensions());
  ASSERT_EQ(2u, helper_->num_loaded_extensions());
}

// Tests that platform apps are always loaded in an incognito renderer.
TEST_F(RendererStartupHelperTest, PlatformAppInIncognitoRenderer) {
  // Initialize the incognito renderer.
  EXPECT_FALSE(IsProcessInitialized(incognito_render_process_host_.get()));
  SimulateRenderProcessCreated(incognito_render_process_host_.get());
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(IsProcessInitialized(incognito_render_process_host_.get()));

  scoped_refptr<const Extension> platform_app(
      CreatePlatformApp("platform_app"));
  ASSERT_TRUE(platform_app->is_platform_app());
  EXPECT_FALSE(util::IsIncognitoEnabled(platform_app->id(), browser_context()));
  EXPECT_FALSE(util::CanBeIncognitoEnabled(platform_app.get()));

  // Enable the app. It should get loaded in the incognito renderer even though
  // IsIncognitoEnabled returns false for it, since it can't be enabled for
  // incognito.
  helper_->clear_extensions();
  AddExtensionToRegistry(platform_app);
  helper_->OnExtensionLoaded(*platform_app);
  EXPECT_TRUE(IsExtensionLoadedInProcess(*platform_app,
                                         incognito_render_process_host_.get()));
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, helper_->num_loaded_extensions_in_incognito());
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
// Tests the process re-registration workflow when OnRenderProcessLaunched() is
// called after the process has exited. This simulates:
// 1. OnRenderProcessHostCreated() initializes process
// 2. Process exits (e.g., OOM termination), clearing process_mojo_map_
// 3. OnRenderProcessLaunched() is called later due to delayed callbacks
// The process should be re-registered without crashing, and extensions should
// not be re-loaded to avoid duplicate loading.
TEST_F(RendererStartupHelperTest, ProcessReregistrationAfterExit) {
  // Initialize render process via OnRenderProcessHostCreated.
  EXPECT_FALSE(IsProcessInitialized(render_process_host_.get()));
  SimulateRenderProcessCreated(render_process_host_.get());
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(IsProcessInitialized(render_process_host_.get()));

  // Enable extension.
  helper_->clear_extensions();
  EXPECT_FALSE(IsExtensionLoaded(*extension_));
  AddExtensionToRegistry(extension_);
  helper_->OnExtensionLoaded(*extension_);
  EXPECT_TRUE(
      IsExtensionLoadedInProcess(*extension_, render_process_host_.get()));
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, helper_->num_loaded_extensions());

  // Simulate process exiting.
  // This clears the process from process_mojo_map_ via UntrackProcess().
  SimulateRenderProcessTerminated(render_process_host_.get());

  // Process should no longer be initialized.
  EXPECT_FALSE(IsProcessInitialized(render_process_host_.get()));

  // Simulate OnRenderProcessLaunched being called after process exit
  // due to delayed callbacks. This should re-register the process
  // without crashing.
  helper_->clear_extensions();
  helper_->OnRenderProcessLaunched(render_process_host_.get());
  base::RunLoop().RunUntilIdle();

  // Process should be initialized again via RegisterProcess().
  EXPECT_TRUE(IsProcessInitialized(render_process_host_.get()));

  // Verify that RegisterProcess() only re-registers the Mojo communication
  // and does NOT re-load extensions (to avoid duplicate loading).
  ASSERT_EQ(0u, helper_->num_loaded_extensions());
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
class RendererStartupHelperTestCaptivePortalPopupWindow
    : public RendererStartupHelperTest {
 public:
  RendererStartupHelperTestCaptivePortalPopupWindow() = default;
  ~RendererStartupHelperTestCaptivePortalPopupWindow() override = default;
  void SetUp() override {
    RendererStartupHelperTest::SetUp();
    static_cast<TestingPrefServiceSimple*>(pref_service())
        ->registry()
        ->RegisterBooleanPref(chromeos::prefs::kCaptivePortalSignin, false);
  }
};

// Tests that only incognito-enabled extensions are loaded in an incognito
// context.
TEST_F(RendererStartupHelperTestCaptivePortalPopupWindow,
       ExtensionInCaptivePortalSigninRenderer) {
  // Set prefs::kCaptivePortalSignin to true in the shared PerfService instance.
  ASSERT_TRUE(pref_service());
  pref_service()->SetBoolean(chromeos::prefs::kCaptivePortalSignin, true);

  // Initialize the incognito renderer.
  EXPECT_FALSE(IsProcessInitialized(incognito_render_process_host_.get()));
  SimulateRenderProcessCreated(incognito_render_process_host_.get());
  EXPECT_TRUE(IsProcessInitialized(incognito_render_process_host_.get()));

  // Enable the extension. With the pref set it *should* be loaded in the
  // initialized incognito renderer.
  helper_->clear_extensions();
  AddExtensionToRegistry(extension_);
  helper_->OnExtensionLoaded(*extension_);
  EXPECT_TRUE(util::IsIncognitoEnabled(extension_->id(), incognito_context()));
  EXPECT_TRUE(IsExtensionLoaded(*extension_));
}
#endif

TEST_F(RendererStartupHelperTest, InitializeProcessIdempotency) {
  // 1. First call should initialize the process.
  // render_process_host_ is already created in SetUp().
  helper_->InitializeProcess(render_process_host_.get());
  EXPECT_TRUE(IsProcessInitialized(render_process_host_.get()));

  // 2. Second call should return early without creating duplicate state.
  // This is now safe because of your "contains" check in InitializeProcess.
  helper_->InitializeProcess(render_process_host_.get());
  EXPECT_TRUE(IsProcessInitialized(render_process_host_.get()));
}

TEST_F(RendererStartupHelperTest, SkipInitializationOnLaunchWithFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      extensions_features::kInitialWebUIWithoutExtensions);

  // Use a new mock process to simulate a fresh launch.
  auto new_process =
      std::make_unique<content::MockRenderProcessHost>(browser_context());

  new_process->SetIsForTopChromeWebUI(true);

  // 1. Simulate process launch.
  helper_->OnRenderProcessLaunched(new_process.get());

  // VERIFY: The process should NOT be initialized yet.
  EXPECT_FALSE(IsProcessInitialized(new_process.get()));

  // 2. Manually calling InitializeProcess (as ReadyToCommitNavigation would)
  // should still work.
  helper_->InitializeProcess(new_process.get());
  EXPECT_TRUE(IsProcessInitialized(new_process.get()));
}

TEST_F(RendererStartupHelperTest,
       ExtensionLoadedParams_ServiceWorkerMojoEnabled) {
  SimulateRenderProcessCreated(render_process_host_.get());

  scoped_refptr<const Extension> standard_extension =
      ExtensionBuilder("Standard Extension")
          .SetLocation(mojom::ManifestLocation::kComponent)
          .Build();
  scoped_refptr<const Extension> sw_mojo_extension =
      ExtensionBuilder("SW Mojo Extension")
          .SetLocation(mojom::ManifestLocation::kComponent)
          .Build();

  class TestProvider : public ExtensionMojoBinderProvider {
   public:
    explicit TestProvider(ExtensionId id)
        : ExtensionMojoBinderProvider(std::move(id)) {}
    bool IsMojoJsEnabledForServiceWorker() const override { return true; }
  };

  ExtensionMojoBinderRegistryFactory::GetOrCreateForBrowserContext(
      browser_context())
      ->RegisterProvider(CreatePassKey(), std::make_unique<TestProvider>(
                                              sw_mojo_extension->id()));

  helper_->OnExtensionLoaded(*standard_extension);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return helper_->loaded_params().size() == 1u; }));

  ASSERT_EQ(1u, helper_->loaded_params().size());
  EXPECT_EQ(standard_extension->id(), helper_->loaded_params().back().id);
  EXPECT_FALSE(
      helper_->loaded_params().back().is_mojo_js_enabled_for_service_worker);

  helper_->OnExtensionLoaded(*sw_mojo_extension);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return helper_->loaded_params().size() == 2u; }));

  ASSERT_EQ(2u, helper_->loaded_params().size());
  EXPECT_EQ(sw_mojo_extension->id(), helper_->loaded_params().back().id);
  EXPECT_TRUE(
      helper_->loaded_params().back().is_mojo_js_enabled_for_service_worker);
}

}  // namespace extensions
