// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEVTOOLS_CHROME_DEVTOOLS_MANAGER_DELEGATE_H_
#define CHROME_BROWSER_DEVTOOLS_CHROME_DEVTOOLS_MANAGER_DELEGATE_H_

#include <map>
#include <memory>
#include <set>
#include <string>

#include "base/gtest_prod_util.h"
#include "chrome/browser/devtools/device/devtools_device_discovery.h"
#include "chrome/browser/devtools/global_confirm_info_bar.h"
#include "chrome/browser/devtools/protocol/protocol.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/infobars/core/confirm_infobar_delegate.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "content/public/browser/devtools_agent_host_observer.h"
#include "content/public/browser/devtools_manager_delegate.h"
#include "net/base/host_port_pair.h"

class ChromeDevToolsSession;
class ScopedKeepAlive;
#if BUILDFLAG(ENTERPRISE_CDP_ATTRIBUTION)
namespace enterprise_connectors {
class CdpActorSessionTracker;
}  // namespace enterprise_connectors
#endif  // BUILDFLAG(ENTERPRISE_CDP_ATTRIBUTION)
using RemoteLocations = std::set<net::HostPortPair>;

class ChromeDevToolsManagerDelegate : public content::DevToolsManagerDelegate,
                                      public ConfirmInfoBarDelegate::Observer {
 public:
  static const char kTypeApp[];
  static const char kTypeBackgroundPage[];
  static const char kTypePage[];

  ChromeDevToolsManagerDelegate();

  ChromeDevToolsManagerDelegate(const ChromeDevToolsManagerDelegate&) = delete;
  ChromeDevToolsManagerDelegate& operator=(
      const ChromeDevToolsManagerDelegate&) = delete;

  ~ChromeDevToolsManagerDelegate() override;

  static ChromeDevToolsManagerDelegate* GetInstance();
  void UpdateDeviceDiscovery();

  // Resets |device_manager_|.
  void ResetAndroidDeviceManagerForTesting();

  std::vector<base::WeakPtr<content::BrowserContext>> GetBrowserContexts()
      override;
  content::BrowserContext* GetDefaultBrowserContext() override;
  content::BrowserContext* GetBrowserContext(
      const std::string& context_id) override;

  // Closes browser soon, not in the current task.
  static void CloseBrowserSoon();

  // Release browser keep alive allowing browser to close.
  static void AllowBrowserToClose();

  // Attributes `web_contents` to `channel` when `channel` creates a new tab.
  void OnTargetCreated(content::DevToolsAgentHostClientChannel* channel,
                       content::WebContents* web_contents);

 private:
  friend class DevToolsManagerDelegateTest;
  FRIEND_TEST_ALL_PREFIXES(DevToolsRemoteServerInfobarBrowserTest,
                           NoCrashWhenAllBrowsersClosedBeforeDisconnect);
  FRIEND_TEST_ALL_PREFIXES(DevToolsRemoteServerInfobarBrowserTest,
                           AcceptAfterBrowserClosedUsesActiveBrowser);

  // content::DevToolsManagerDelegate implementation.
  void Inspect(content::DevToolsAgentHost* agent_host) override;
  scoped_refptr<content::DevToolsAgentHost> GetDevToolsAgentHost(
      content::DevToolsAgentHost* agent_host) override;
  scoped_refptr<content::DevToolsAgentHost> OpenDevTools(
      content::DevToolsAgentHost* agent_host,
      const content::DevToolsManagerDelegate::DevToolsOptions& devtools_options)
      override;
  void Activate(content::DevToolsAgentHost* agent_host) override;
  void HandleCommand(content::DevToolsAgentHostClientChannel* channel,
                     base::span<const uint8_t> message,
                     NotHandledCallback callback) override;
  std::string GetTargetType(content::WebContents* web_contents) override;
  std::string GetTargetTitle(content::WebContents* web_contents) override;
  std::unique_ptr<base::DictValue> GetTargetEmbedderData(
      content::DevToolsAgentHost* agent_host) override;
  std::optional<bool> ShouldReportAsTabTarget(
      content::WebContents* web_contents) override;

  content::BrowserContext* CreateBrowserContext() override;
  void DisposeBrowserContext(content::BrowserContext*,
                             DisposeCallback callback) override;

  bool AllowInspectingRenderFrameHost(content::RenderFrameHost* rfh) override;
  bool AllowInspectingTarget(content::DevToolsAgentHost* agent_host) override;
  void ClientAttached(
      content::DevToolsAgentHostClientChannel* channel) override;
  void ClientDetached(
      content::DevToolsAgentHostClientChannel* channel) override;
  void TargetCreatedFromHttpRequest(
      content::DevToolsAgentHost* agent_host,
      const net::IPEndPoint& remote_endpoint) override;
  scoped_refptr<content::DevToolsAgentHost> CreateNewTarget(
      const GURL& url,
      TargetType target_type,
      bool new_window) override;
  bool HasBundledFrontendResources() override;
  void GetBrowserWindowCaptureDevice(
      content::WebContents* web_contents,
      BrowserWindowCaptureDeviceCallback callback) override;
  void AcceptDebugging(AcceptCallback) override;
  bool ShouldIssueDebuggingAuthTokens() const override;
  void SetActiveWebSocketConnections(size_t count) override;

  void DevicesAvailable(
      const DevToolsDeviceDiscovery::CompleteDevices& devices);

  // ConfirmInfoBarDelegate::Observer
  void OnAccept() override;
  void OnDismiss() override;

  // The infobar can delete itself if it cannot be shown in a tab.
  base::WeakPtr<GlobalConfirmInfoBar> infobar_;
  std::map<content::DevToolsAgentHostClientChannel*,
           std::unique_ptr<ChromeDevToolsSession>>
      sessions_;

  std::unique_ptr<AndroidDeviceManager> device_manager_;
  std::unique_ptr<DevToolsDeviceDiscovery> device_discovery_;
  content::DevToolsAgentHost::List remote_agent_hosts_;
  RemoteLocations remote_locations_;
  std::unique_ptr<ScopedKeepAlive> keep_alive_;
  std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive_;
#if BUILDFLAG(ENTERPRISE_CDP_ATTRIBUTION)
  std::unique_ptr<enterprise_connectors::CdpActorSessionTracker>
      cdp_actor_session_tracker_;
#endif  // BUILDFLAG(ENTERPRISE_CDP_ATTRIBUTION)
};

#endif  // CHROME_BROWSER_DEVTOOLS_CHROME_DEVTOOLS_MANAGER_DELEGATE_H_
