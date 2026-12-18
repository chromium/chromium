// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/json/string_escape.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/debugger/debugger_api.h"
#include "chrome/browser/extensions/api/driver/driver_api.h"
#include "chrome/browser/extensions/api/driver/driver_api_test_base.h"
#include "chrome/browser/extensions/api/driver/driver_connection_manager.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "components/bidi_mapper/features.h"
#include "components/policy/core/browser/developer_tools_availability.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "extensions/browser/api/messaging/channel_endpoint.h"
#include "extensions/browser/api/messaging/message_service.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/bad_message.h"
#include "extensions/browser/browsertest_util.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/service_worker/worker_id.h"
#include "extensions/common/api/messaging/message.h"
#include "extensions/common/api/messaging/messaging_endpoint.h"
#include "extensions/common/api/messaging/port_context.h"
#include "extensions/common/api/messaging/port_id.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/manifest_constants.h"
#include "extensions/common/mojom/message_port.mojom.h"
#include "extensions/test/test_extension_dir.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)

namespace extensions {

namespace {

// Same as `DriverApiTestBase::kDriverManifest`, with a process of its own in
// incognito.
constexpr char kSplitModeDriverManifest[] =
    R"({
         "name": "chrome.driver test",
         "version": "0.1",
         "manifest_version": 3,
         "background": {"service_worker": "script.js"},
         "permissions": ["driver"],
         "incognito": "split"
       })";

constexpr char kNoPermissionManifest[] =
    R"({
         "name": "chrome.driver test without the permission",
         "version": "0.1",
         "manifest_version": 3,
         "background": {"service_worker": "script.js"}
       })";

constexpr char kDebuggerManifest[] =
    R"({
         "name": "chrome.debugger test",
         "version": "0.1",
         "manifest_version": 3,
         "background": {"service_worker": "script.js"},
         "permissions": ["debugger"]
       })";

std::vector<scoped_refptr<content::DevToolsAgentHost>> GetMapperTargets(
    std::string_view mapper_url) {
  std::vector<scoped_refptr<content::DevToolsAgentHost>> targets;
  const GURL url(mapper_url);
  for (const auto& host : content::DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetURL() == url) {
      targets.push_back(host);
    }
  }
  return targets;
}

// An origin-sandboxed extension frame (e.g. `<iframe sandbox="allow-scripts">`)
// cannot open a chrome.driver connection, and attempting to do so does not kill
// the extension process.
IN_PROC_BROWSER_TEST_F(DriverApiTest, SandboxedFrameCannotConnect) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, extension->GetResourceURL("page.html")));

  constexpr char kAddSandboxedFrame[] =
      R"(new Promise(resolve => {
           const frame = document.createElement('iframe');
           frame.sandbox = 'allow-scripts';
           frame.onload = () => resolve('loaded');
           frame.src = $1;
           document.body.appendChild(frame);
         }))";
  ASSERT_EQ(content::EvalJs(tab, content::JsReplace(
                                     kAddSandboxedFrame,
                                     extension->GetResourceURL("page.html"))),
            "loaded");
  content::RenderFrameHost* sandboxed_frame = content::ChildFrameAt(tab, 0);
  ASSERT_TRUE(sandboxed_frame);
  ASSERT_TRUE(sandboxed_frame->GetLastCommittedOrigin().opaque());

  // HTML-sandboxed extension frames share the extension process and still have
  // `chrome.driver` injected by `ScriptContextSet`. `MessageService` rejects
  // the connection cleanly without killing the extension renderer.
  ASSERT_EQ(content::EvalJs(sandboxed_frame, "openAndListen()"), "connected");
  EXPECT_EQ(content::EvalJs(sandboxed_frame, "takeNext(0)"),
            "disconnected:Not available in sandboxed contexts.");
  EXPECT_EQ(GetConnectionCount(), 0u);
  EXPECT_EQ(GetMapperCount(), 0u);
  EXPECT_TRUE(tab->GetPrimaryMainFrame()->IsRenderFrameLive());
  EXPECT_TRUE(sandboxed_frame->IsRenderFrameLive());

  // The non-sandboxed parent extension document can still connect.
  ASSERT_EQ(content::EvalJs(tab, "openAndListen()"), "connected");
  EXPECT_TRUE(WaitForConnectionCount(1));
}

// connect(), getNavigableId(), and getTabId() reject with an error if DevTools
// are disallowed by policy, without creating DriverConnectionManager.
IN_PROC_BROWSER_TEST_F(DriverApiTest, NotAllowedByPolicy) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  const int tab_id = ExtensionTabUtil::GetTabId(tab);
  ASSERT_GE(tab_id, 0);
  const std::string navigable_id =
      tab->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();

  profile()->GetPrefs()->SetInteger(
      prefs::kDevToolsAvailability,
      std::to_underlying(policy::DeveloperToolsAvailability::kDisallowed));

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  EXPECT_EQ(TakeNext(*extension, 0),
            "disconnected:Developer tools are not allowed.");
  EXPECT_EQ(
      Evaluate(*extension, base::StringPrintf("getNavigableId(%d)", tab_id)),
      "error:Developer tools are not allowed.");
  EXPECT_EQ(
      Evaluate(*extension,
               base::StrCat({"getTabId(",
                             base::GetQuotedJSONString(navigable_id), ")"})),
      "error:Developer tools are not allowed.");
  EXPECT_EQ(DriverConnectionManager::GetIfExists(profile()), nullptr);
  EXPECT_EQ(GetConnectionCount(), 0u);
}

// A session has no access to CDP commands.
IN_PROC_BROWSER_TEST_F(DriverApiTest, RefusesCdp) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");

  constexpr char kCdpCommand[] =
      R"({"method":"Target.getTargets","params":{}})";
  EXPECT_EQ(GetErrorCode(SendCommand(*extension, 0, "goog:cdp.sendCommand",
                                     kCdpCommand)),
            "unknown command");

  // Start a restricted session without ACL grants; the filter still rejects
  // CDP.
  ASSERT_TRUE(Succeeded(
      SendCommand(*extension, 0, "session.new", kRestrictedCapabilities)));
  EXPECT_EQ(GetErrorCode(SendCommand(*extension, 0, "goog:cdp.sendCommand",
                                     kCdpCommand)),
            "unknown command");
}

// A context in incognito cannot connect or call getNavigableId/getTabId.
IN_PROC_BROWSER_TEST_F(DriverApiTest, Incognito) {
  const Extension* extension =
      LoadTestExtension(kSplitModeDriverManifest, {.allow_in_incognito = true});
  ASSERT_TRUE(extension);

  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(WakeUpServiceWorker(*extension, *incognito_profile));

  ASSERT_EQ(Evaluate(*extension, "openAndListen()", incognito_profile),
            "connected");
  EXPECT_EQ(Evaluate(*extension, "takeNext(0)", incognito_profile),
            "disconnected:Not available in incognito.");
  EXPECT_EQ(Evaluate(*extension, "getNavigableId(0)", incognito_profile),
            "error:Not available in incognito.");
  EXPECT_EQ(Evaluate(*extension, "getTabId('abc')", incognito_profile),
            "error:Not available in incognito.");
  EXPECT_EQ(GetConnectionCount(), 0u);
  EXPECT_EQ(GetMapperCount(), 0u);

  content::WebContents* otr_tab = PlatformOpenURLOffTheRecord(
      profile(), extension->GetResourceURL("page.html"));
  ASSERT_TRUE(otr_tab);
  ASSERT_EQ(content::EvalJs(otr_tab, "openAndListen()"), "connected");
  EXPECT_EQ(content::EvalJs(otr_tab, "takeNext(0)"),
            "disconnected:Not available in incognito.");
  EXPECT_EQ(content::EvalJs(otr_tab, "getNavigableId(0)"),
            "error:Not available in incognito.");
  EXPECT_EQ(content::EvalJs(otr_tab, "getTabId('abc')"),
            "error:Not available in incognito.");
  EXPECT_EQ(GetConnectionCount(), 0u);
  EXPECT_EQ(GetMapperCount(), 0u);

  // The original profile context can connect.
  EXPECT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  EXPECT_TRUE(WaitForConnectionCount(1));
}

// The API requires the "driver" permission.
IN_PROC_BROWSER_TEST_F(DriverApiTest, NoPermission) {
  const Extension* extension = LoadTestExtension(kNoPermissionManifest);
  ASSERT_TRUE(extension);
  EXPECT_EQ(Evaluate(*extension, "typeof chrome.driver"), "undefined");

  const Extension* driver_extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(driver_extension);
  EXPECT_EQ(Evaluate(*driver_extension, "typeof chrome.driver.connect"),
            "function");
  EXPECT_EQ(Evaluate(*driver_extension, "typeof chrome.driver.getNavigableId"),
            "function");
  EXPECT_EQ(Evaluate(*driver_extension, "typeof chrome.driver.getTabId"),
            "function");
}

// Browser-side MessageService enforces the "driver" permission and JSON
// serialization format even against a compromised renderer.
IN_PROC_BROWSER_TEST_F(DriverApiTest, OpenChannelToDriverValidation) {
  const Extension* no_perm_extension = LoadTestExtension(kNoPermissionManifest);
  ASSERT_TRUE(no_perm_extension);
  const std::vector<WorkerId> no_perm_workers =
      ProcessManager::Get(profile())->GetServiceWorkersForExtension(
          no_perm_extension->id());
  ASSERT_EQ(no_perm_workers.size(), 1u);

  {
    FakeMessagePort fake_port;
    mojo::AssociatedRemote<mojom::MessagePortHost> port_host_remote;
    PortId port_id(base::UnguessableToken::Create(), 0, /*is_opener=*/true,
                   mojom::SerializationFormat::kJson);
    ChannelEndpoint source(
        profile(), no_perm_workers[0].render_process_id,
        PortContext::ForWorker(
            no_perm_workers[0].thread_id, no_perm_workers[0].version_id,
            no_perm_workers[0].render_process_id.GetUnsafeValue(),
            no_perm_extension->id()));
    MessageService::Get(profile())->OpenChannelToDriver(
        source, port_id, fake_port.BindNewRemote(),
        port_host_remote.BindNewEndpointAndPassDedicatedReceiver());
    EXPECT_EQ(fake_port.WaitForDisconnect(),
              "Access to driver API requires driver permission.");
    EXPECT_EQ(GetConnectionCount(), 0u);
  }

  const Extension* driver_extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(driver_extension);
  const std::vector<WorkerId> driver_workers =
      ProcessManager::Get(profile())->GetServiceWorkersForExtension(
          driver_extension->id());
  ASSERT_EQ(driver_workers.size(), 1u);
  const ChannelEndpoint driver_source(
      profile(), driver_workers[0].render_process_id,
      PortContext::ForWorker(
          driver_workers[0].thread_id, driver_workers[0].version_id,
          driver_workers[0].render_process_id.GetUnsafeValue(),
          driver_extension->id()));

  {
    FakeMessagePort fake_port;
    mojo::AssociatedRemote<mojom::MessagePortHost> port_host_remote;
    PortId port_id(base::UnguessableToken::Create(), 0, /*is_opener=*/true,
                   mojom::SerializationFormat::kStructuredClone);
    MessageService::Get(profile())->OpenChannelToDriver(
        driver_source, port_id, fake_port.BindNewRemote(),
        port_host_remote.BindNewEndpointAndPassDedicatedReceiver());
    EXPECT_EQ(fake_port.WaitForDisconnect(),
              "Could not establish connection. Receiving end uses different "
              "message serialization format.");
    EXPECT_EQ(GetConnectionCount(), 0u);
  }

  // Reusing an active channel ID is rejected without disturbing the existing
  // connection, and sending a structured-clone message over an open JSON port
  // disconnects it with an error.
  {
    ScopedMapperNavigationBlocker blocker;
    FakeMessagePort open_port;
    mojo::AssociatedRemote<mojom::MessagePortHost> open_port_host;
    const PortId active_port_id(base::UnguessableToken::Create(), 2,
                                /*is_opener=*/true,
                                mojom::SerializationFormat::kJson);
    MessageService::Get(profile())->OpenChannelToDriver(
        driver_source, active_port_id, open_port.BindNewRemote(),
        open_port_host.BindNewEndpointAndPassDedicatedReceiver());
    ASSERT_TRUE(WaitForPendingConnectionCount(1));

    FakeMessagePort duplicate_port;
    mojo::AssociatedRemote<mojom::MessagePortHost> duplicate_port_host;
    MessageService::Get(profile())->OpenChannelToDriver(
        driver_source, active_port_id, duplicate_port.BindNewRemote(),
        duplicate_port_host.BindNewEndpointAndPassDedicatedReceiver());
    EXPECT_TRUE(duplicate_port.WaitForClose());
    EXPECT_FALSE(duplicate_port.HasDisconnectError());
    EXPECT_EQ(GetConnectionCount(), 1u);

    StructuredCloneMessageData structured_data;
    structured_data.sender_agent_cluster_id = base::UnguessableToken::Create();
    open_port_host->PostMessage(
        Message(std::move(structured_data), /*user_gesture=*/false));
    EXPECT_EQ(open_port.WaitForDisconnect(),
              "Could not send message. Receiving end expects JSON "
              "serialization.");
    EXPECT_TRUE(WaitForConnectionCount(0));
  }

  // `is_opener == false` terminates the renderer with a bad-message kill and
  // does not open a connection. Host an extension page in the process so
  // `RenderProcessHostImpl::Cleanup()` does not synthesize a normal exit when
  // the lone service worker pipe drops before `ProcessDied()` runs.
  {
    content::WebContents* tab = GetActiveWebContents();
    ASSERT_TRUE(
        NavigateToURL(tab, driver_extension->GetResourceURL("page.html")));
    content::RenderFrameHost* ext_frame = tab->GetPrimaryMainFrame();
    content::RenderProcessHost* ext_process = ext_frame->GetProcess();
    content::ScopedAllowRendererCrashes allow_renderer_crashes(ext_process);
    content::RenderProcessHostKillWaiter kill_waiter(
        ext_process, "Stability.BadMessageTerminated.Extensions");
    const ChannelEndpoint frame_source(
        profile(), ext_process->GetID(),
        PortContext::ForFrame(ext_frame->GetRoutingID()));
    FakeMessagePort fake_port;
    mojo::AssociatedRemote<mojom::MessagePortHost> port_host_remote;
    PortId port_id(base::UnguessableToken::Create(), 1, /*is_opener=*/false,
                   mojom::SerializationFormat::kJson);
    MessageService::Get(profile())->OpenChannelToDriver(
        frame_source, port_id, fake_port.BindNewRemote(),
        port_host_remote.BindNewEndpointAndPassDedicatedReceiver());
    EXPECT_EQ(kill_waiter.Wait(),
              static_cast<int>(bad_message::EMF_NON_OPENER_PORT_ID));
    EXPECT_TRUE(fake_port.WaitForClose());
    EXPECT_FALSE(fake_port.HasDisconnectError());
    EXPECT_EQ(GetConnectionCount(), 0u);
  }
}

// Reusing a channel ID already queued in `pending_lazy_context_channels_` is
// rejected instead of later hitting CHECK(!channels_.contains(channel_id)) when
// the lazy context finishes waking up.
IN_PROC_BROWSER_TEST_F(DriverApiTest,
                       OpenChannelToDriverRejectsCollidingPendingChannelId) {
  // Wait for `driver_extension`'s registration to be stored first because
  // `TestServiceWorkerContextObserver::OnRegistrationStored()` matches any
  // `chrome-extension://` scope rather than filtering by extension ID.
  const Extension* driver_extension = LoadTestExtension(
      kDriverManifest, {.wait_for_registration_stored = true});
  ASSERT_TRUE(driver_extension);
  const std::vector<WorkerId> driver_workers =
      ProcessManager::Get(profile())->GetServiceWorkersForExtension(
          driver_extension->id());
  ASSERT_EQ(driver_workers.size(), 1u);

  TestExtensionDir target_dir;
  target_dir.WriteManifest(kNoPermissionManifest);
  target_dir.WriteFile(
      FILE_PATH_LITERAL("script.js"),
      "chrome.runtime.onConnectExternal.addListener(port => {});");
  const Extension* target_extension = LoadExtension(
      target_dir.UnpackedPath(), {.wait_for_registration_stored = true});
  ASSERT_TRUE(target_extension);
  browsertest_util::StopServiceWorkerForExtensionGlobalScope(
      profile(), target_extension->id());

  MessageService* message_service = MessageService::Get(profile());
  const PortId colliding_port_id(base::UnguessableToken::Create(), 0,
                                 /*is_opener=*/true,
                                 mojom::SerializationFormat::kJson);
  ChannelEndpoint source(
      profile(), driver_workers[0].render_process_id,
      PortContext::ForWorker(
          driver_workers[0].thread_id, driver_workers[0].version_id,
          driver_workers[0].render_process_id.GetUnsafeValue(),
          driver_extension->id()));

  FakeMessagePort ext_port;
  mojo::AssociatedRemote<mojom::MessagePortHost> ext_port_host;
  mojom::ExternalConnectionInfo info;
  info.source_endpoint =
      MessagingEndpoint::ForExtension(driver_extension->id());
  info.target_id = target_extension->id();
  info.source_url = driver_extension->url();
  info.source_origin = driver_extension->origin();
  message_service->OpenChannelToExtension(
      source, colliding_port_id, info, mojom::ChannelType::kConnect,
      /*channel_name=*/"", ext_port.BindNewRemote(),
      ext_port_host.BindNewEndpointAndPassDedicatedReceiver());
  ASSERT_TRUE(message_service->HasPendingLazyContextChannelsForExtension(
      target_extension->id()));

  FakeMessagePort driver_port;
  mojo::AssociatedRemote<mojom::MessagePortHost> driver_port_host;
  message_service->OpenChannelToDriver(
      source, colliding_port_id, driver_port.BindNewRemote(),
      driver_port_host.BindNewEndpointAndPassDedicatedReceiver());
  EXPECT_EQ(GetConnectionCount(), 0u);
  EXPECT_TRUE(message_service->HasPendingLazyContextChannelsForExtension(
      target_extension->id()));
  EXPECT_TRUE(driver_port.WaitForClose());
  EXPECT_FALSE(driver_port.HasDisconnectError());

  // Completing the lazy wake must not crash in AddChannel().
  EXPECT_TRUE(base::test::RunUntil([&] {
    return !message_service->HasPendingLazyContextChannelsForExtension(
        target_extension->id());
  }));
  EXPECT_EQ(GetConnectionCount(), 0u);
}

// An extension with the "debugger" permission cannot attach to the mapper of a
// connection.
IN_PROC_BROWSER_TEST_F(DriverApiTest, DebuggerCannotAttach) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForConnectionCount(1));
  const std::vector<scoped_refptr<content::DevToolsAgentHost>> targets =
      GetMapperTargets(kMapperUrl);
  ASSERT_FALSE(targets.empty());

  const Extension* debugger_extension = LoadTestExtension(kDebuggerManifest);
  ASSERT_TRUE(debugger_extension);

  for (const auto& target : targets) {
    SCOPED_TRACE(target->GetType());
    auto attach_function = base::MakeRefCounted<DebuggerAttachFunction>();
    attach_function->set_extension(debugger_extension);
    EXPECT_FALSE(api_test_utils::RunFunction(
        attach_function.get(),
        base::StringPrintf(R"([{"targetId": "%s"}, "1.3"])",
                           target->GetId().c_str()),
        profile()));
    EXPECT_EQ(attach_function->GetError(), manifest_errors::kCannotAccessPage);
  }

  EXPECT_EQ(GetConnectionCount(), 1u);
  EXPECT_EQ(GetMapperCount(), 1u);
}

// Each extension is capped at its per-extension connection limit. Disconnecting
// a port frees a slot, and other extensions have independent quotas.
IN_PROC_BROWSER_TEST_F(DriverApiTest, ConnectionLimit) {
  DriverConnectionManager* manager = DriverConnectionManager::Get(profile());
  ASSERT_TRUE(manager);
  base::AutoReset<size_t> limit =
      manager->SetMaxConnectionsPerExtensionForTesting(2);

  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  const Extension* other_extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(other_extension);

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForConnectionCount(2));

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  EXPECT_EQ(TakeNext(*extension, 2), "disconnected:Too many open connections.");
  EXPECT_EQ(GetConnectionCount(), 2u);

  EXPECT_EQ(Evaluate(*other_extension, "openAndListen()"), "connected");
  EXPECT_TRUE(WaitForConnectionCount(3));

  ASSERT_EQ(Evaluate(*extension, "closeConnection(0)"), "closed");
  ASSERT_TRUE(WaitForConnectionCount(2));
  EXPECT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  EXPECT_TRUE(WaitForConnectionCount(3));
}

// Exceeding the per-connection startup queue message count cap disconnects the
// port with an error and tears down the pending connection.
IN_PROC_BROWSER_TEST_F(DriverApiTest, PendingMessageCountLimit) {
  DriverConnectionManager* manager = DriverConnectionManager::Get(profile());
  ASSERT_TRUE(manager);
  base::AutoReset<size_t> limit = manager->SetMaxPendingMessagesForTesting(2);

  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  ScopedMapperNavigationBlocker blocker;
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForPendingConnectionCount(1));

  ASSERT_EQ(Send(*extension, 0, Command(1, "session.status")), "sent");
  ASSERT_EQ(Send(*extension, 0, Command(2, "session.status")), "sent");
  ASSERT_EQ(Send(*extension, 0, Command(3, "session.status")), "sent");
  EXPECT_EQ(
      TakeNext(*extension, 0),
      "disconnected:Too many messages queued while starting WebDriver BiDi.");
  EXPECT_TRUE(WaitForConnectionCount(0));
}

// Exceeding the per-connection startup queue byte cap disconnects the port with
// an error and tears down the pending connection.
IN_PROC_BROWSER_TEST_F(DriverApiTest, PendingMessageByteLimit) {
  DriverConnectionManager* manager = DriverConnectionManager::Get(profile());
  ASSERT_TRUE(manager);
  const std::string cmd = Command(1, "session.status");
  base::AutoReset<size_t> limit =
      manager->SetMaxPendingBytesForTesting(cmd.size() + 1);

  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  ScopedMapperNavigationBlocker blocker;
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForPendingConnectionCount(1));

  ASSERT_EQ(Send(*extension, 0, cmd), "sent");
  ASSERT_EQ(Send(*extension, 0, Command(2, "session.status")), "sent");
  EXPECT_EQ(
      TakeNext(*extension, 0),
      "disconnected:Too many messages queued while starting WebDriver BiDi.");
  EXPECT_TRUE(WaitForConnectionCount(0));
}

// Outgoing messages exceeding the size cap disconnect the port both while
// connecting and once running.
IN_PROC_BROWSER_TEST_F(DriverApiTest, OutgoingMessageSizeLimit) {
  DriverConnectionManager* manager = DriverConnectionManager::Get(profile());
  ASSERT_TRUE(manager);
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  {
    base::AutoReset<size_t> limit =
        manager->SetMaxOutgoingMessageBytesForTesting(16);
    ScopedMapperNavigationBlocker blocker;
    ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
    ASSERT_TRUE(WaitForPendingConnectionCount(1));

    ASSERT_EQ(Send(*extension, 0, Command(1, "session.status")), "sent");
    EXPECT_EQ(TakeNext(*extension, 0),
              "disconnected:WebDriver BiDi message exceeded maximum allowed "
              "size.");
    EXPECT_TRUE(WaitForConnectionCount(0));
  }

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 1, "session.status")));

  base::AutoReset<size_t> limit =
      manager->SetMaxOutgoingMessageBytesForTesting(16);
  ASSERT_EQ(Send(*extension, 1, Command(2, "session.status")), "sent");
  EXPECT_EQ(TakeNext(*extension, 1),
            "disconnected:WebDriver BiDi message exceeded maximum allowed "
            "size.");
  EXPECT_TRUE(WaitForConnectionCount(0));
}

// Incoming messages from the mapper exceeding the size cap immediately tear
// down the connection and disconnect the port with an error.
IN_PROC_BROWSER_TEST_F(DriverApiTest, IncomingMessageSizeLimit) {
  DriverConnectionManager* manager = DriverConnectionManager::Get(profile());
  ASSERT_TRUE(manager);
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "session.status")));

  base::AutoReset<size_t> limit =
      manager->SetMaxIncomingMessageBytesForTesting(16);
  ASSERT_EQ(Send(*extension, 0, Command(2, "session.status")), "sent");
  EXPECT_EQ(TakeNext(*extension, 0),
            "disconnected:WebDriver BiDi message exceeded maximum allowed "
            "size.");
  EXPECT_TRUE(WaitForConnectionCount(0));
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(DriverApiTest, GuestProfile) {
  BrowserWindowInterface* guest_browser = CreateGuestBrowser();
  ASSERT_TRUE(guest_browser);
  Profile* guest_profile = guest_browser->GetProfile();
  ASSERT_TRUE(guest_profile);
  EXPECT_EQ(DriverConnectionManager::Get(guest_profile), nullptr);
  EXPECT_EQ(DriverConnectionManager::Get(guest_profile->GetOriginalProfile()),
            nullptr);

  std::string error;
  PortId receiver_port_id(base::UnguessableToken::Create(), 0,
                          /*is_opener=*/false,
                          mojom::SerializationFormat::kJson);
  EXPECT_EQ(DriverConnectionManager::CreateReceiverPort(
                guest_profile, /*channel_delegate=*/nullptr, "ext",
                receiver_port_id, &error),
            nullptr);
  EXPECT_EQ(error, "Not available in guest mode.");

  auto get_nav_fn = base::MakeRefCounted<DriverGetNavigableIdFunction>();
  EXPECT_EQ(api_test_utils::RunFunctionAndReturnError(get_nav_fn.get(), "[1]",
                                                      guest_profile),
            "Not available in guest mode.");
  auto get_tab_fn = base::MakeRefCounted<DriverGetTabIdFunction>();
  EXPECT_EQ(api_test_utils::RunFunctionAndReturnError(
                get_tab_fn.get(), R"(["abc"])", guest_profile),
            "Not available in guest mode.");
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(DriverApiTest, NonIncognitoOffTheRecordProfile) {
  Profile* otr_profile = profile()->GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForTesting(),
      /*create_if_needed=*/true);
  ASSERT_TRUE(otr_profile);
  EXPECT_EQ(DriverConnectionManager::Get(otr_profile), nullptr);

  std::string error;
  PortId receiver_port_id(base::UnguessableToken::Create(), 0,
                          /*is_opener=*/false,
                          mojom::SerializationFormat::kJson);
  EXPECT_EQ(DriverConnectionManager::CreateReceiverPort(
                otr_profile, /*channel_delegate=*/nullptr, "ext",
                receiver_port_id, &error),
            nullptr);
  EXPECT_EQ(error, "Not available in this profile.");

  auto get_nav_fn = base::MakeRefCounted<DriverGetNavigableIdFunction>();
  EXPECT_EQ(api_test_utils::RunFunctionAndReturnError(get_nav_fn.get(), "[1]",
                                                      otr_profile),
            "Not available in this profile.");
  auto get_tab_fn = base::MakeRefCounted<DriverGetTabIdFunction>();
  EXPECT_EQ(api_test_utils::RunFunctionAndReturnError(
                get_tab_fn.get(), R"(["abc"])", otr_profile),
            "Not available in this profile.");
}

// Content scripts are not privileged extension contexts and do not see
// chrome.driver even when the extension has the "driver" permission.
IN_PROC_BROWSER_TEST_F(DriverApiTest, ContentScriptHasNoApi) {
  constexpr char kContentScriptManifest[] =
      R"({
           "name": "chrome.driver content script test",
           "version": "0.1",
           "manifest_version": 3,
           "background": {"service_worker": "script.js"},
           "permissions": ["driver"],
           "content_scripts": [{
             "matches": ["<all_urls>"],
             "js": ["content.js"],
             "run_at": "document_end"
           }]
         })";
  TestExtensionDir dir;
  dir.WriteManifest(kContentScriptManifest);
  dir.WriteFile(FILE_PATH_LITERAL("script.js"), kScript);
  dir.WriteFile(
      FILE_PATH_LITERAL("content.js"),
      "document.documentElement.dataset.driverApi = typeof chrome.driver;");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  ASSERT_EQ(Evaluate(*extension, "typeof chrome.driver"), "object");

  ASSERT_TRUE(StartEmbeddedTestServer());
  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(tab, embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(content::EvalJs(tab, "document.documentElement.dataset.driverApi"),
            "undefined");
}

class DriverApiDisabledTest : public DriverApiTestBase {
 public:
  DriverApiDisabledTest() {
    feature_list_.InitAndDisableFeature(
        bidi_mapper::features::kChromeDriverExtensionApi);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    DriverApiTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kExtensionDriverApi);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(DriverApiDisabledTest, Disabled) {
  const Extension* driver_extension =
      LoadTestExtension(kDriverManifest, {.ignore_manifest_warnings = true});
  ASSERT_TRUE(driver_extension);
  EXPECT_EQ(Evaluate(*driver_extension, "typeof chrome.driver"), "undefined");

  const Extension* extension = LoadTestExtension(kNoPermissionManifest);
  ASSERT_TRUE(extension);
  EXPECT_EQ(Evaluate(*extension, "typeof chrome.driver"), "undefined");

  // Exercise the browser-side BidiMapperHost::IsEnabled() checks directly.
  // Calling MessageService::OpenChannelToDriver() here would fail earlier on
  // the missing "driver" permission because the feature flag gates it.
  std::string error;
  PortId receiver_port_id(base::UnguessableToken::Create(), 0,
                          /*is_opener=*/false,
                          mojom::SerializationFormat::kJson);
  EXPECT_EQ(DriverConnectionManager::CreateReceiverPort(
                profile(), /*channel_delegate=*/nullptr, driver_extension->id(),
                receiver_port_id, &error),
            nullptr);
  EXPECT_EQ(error, "WebDriver BiDi is not available.");
  EXPECT_EQ(GetConnectionCount(), 0u);

  auto get_nav_fn = base::MakeRefCounted<DriverGetNavigableIdFunction>();
  EXPECT_EQ(api_test_utils::RunFunctionAndReturnError(get_nav_fn.get(), "[1]",
                                                      profile()),
            "WebDriver BiDi is not available.");
  auto get_tab_fn = base::MakeRefCounted<DriverGetTabIdFunction>();
  EXPECT_EQ(api_test_utils::RunFunctionAndReturnError(get_tab_fn.get(),
                                                      R"(["abc"])", profile()),
            "WebDriver BiDi is not available.");
}

class DriverApiMissingSwitchTest : public DriverApiTestBase {
 public:
  DriverApiMissingSwitchTest() {
    feature_list_.InitAndEnableFeature(
        bidi_mapper::features::kChromeDriverExtensionApi);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(DriverApiMissingSwitchTest, MissingSwitch) {
  const Extension* driver_extension =
      LoadTestExtension(kDriverManifest, {.ignore_manifest_warnings = true});
  ASSERT_TRUE(driver_extension);
  EXPECT_EQ(Evaluate(*driver_extension, "typeof chrome.driver"), "undefined");

  const std::vector<WorkerId> workers =
      ProcessManager::Get(profile())->GetServiceWorkersForExtension(
          driver_extension->id());
  ASSERT_EQ(workers.size(), 1u);

  FakeMessagePort fake_port;
  mojo::AssociatedRemote<mojom::MessagePortHost> port_host_remote;
  PortId port_id(base::UnguessableToken::Create(), 0, /*is_opener=*/true,
                 mojom::SerializationFormat::kJson);
  ChannelEndpoint source(
      profile(), workers[0].render_process_id,
      PortContext::ForWorker(workers[0].thread_id, workers[0].version_id,
                             workers[0].render_process_id.GetUnsafeValue(),
                             driver_extension->id()));
  MessageService::Get(profile())->OpenChannelToDriver(
      source, port_id, fake_port.BindNewRemote(),
      port_host_remote.BindNewEndpointAndPassDedicatedReceiver());
  EXPECT_EQ(fake_port.WaitForDisconnect(),
            "Access to driver API requires driver permission.");
  EXPECT_EQ(GetConnectionCount(), 0u);
}

class DriverApiMissingSwitchWithApiAgentTest : public DriverApiTestBase {
 public:
  DriverApiMissingSwitchWithApiAgentTest() {
    feature_list_.InitWithFeatures(
        {bidi_mapper::features::kChromeDriverExtensionApi,
         extensions_features::kApiAgent},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// With both `kChromeDriverExtensionApi` and `kApiAgent` enabled but no
// `--enable-extension-driver-api` switch, a non-agent extension requesting
// "driver" must not receive the permission or open a BiDi channel.
IN_PROC_BROWSER_TEST_F(DriverApiMissingSwitchWithApiAgentTest,
                       NonAgentExtensionBlockedWithoutSwitch) {
  const Extension* driver_extension =
      LoadTestExtension(kDriverManifest, {.ignore_manifest_warnings = true});
  ASSERT_TRUE(driver_extension);
  EXPECT_EQ(Evaluate(*driver_extension, "typeof chrome.driver"), "undefined");

  const std::vector<WorkerId> workers =
      ProcessManager::Get(profile())->GetServiceWorkersForExtension(
          driver_extension->id());
  ASSERT_EQ(workers.size(), 1u);

  FakeMessagePort fake_port;
  mojo::AssociatedRemote<mojom::MessagePortHost> port_host_remote;
  PortId port_id(base::UnguessableToken::Create(), 0, /*is_opener=*/true,
                 mojom::SerializationFormat::kJson);
  ChannelEndpoint source(
      profile(), workers[0].render_process_id,
      PortContext::ForWorker(workers[0].thread_id, workers[0].version_id,
                             workers[0].render_process_id.GetUnsafeValue(),
                             driver_extension->id()));
  MessageService::Get(profile())->OpenChannelToDriver(
      source, port_id, fake_port.BindNewRemote(),
      port_host_remote.BindNewEndpointAndPassDedicatedReceiver());
  EXPECT_EQ(fake_port.WaitForDisconnect(),
            "Access to driver API requires driver permission.");
  EXPECT_EQ(GetConnectionCount(), 0u);
}

}  // namespace

}  // namespace extensions
