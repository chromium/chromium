// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_INSPECT_INSPECT_UI_H_
#define CHROME_BROWSER_UI_WEBUI_INSPECT_INSPECT_UI_H_

#include <map>
#include <memory>
#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/common/webui_url_constants.h"
#include "components/prefs/pref_change_registrar.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/url_constants.h"

namespace content {
class BrowserContext;
class DevToolsAgentHost;
}

class BrowserWindowInterface;
class DevToolsTargetsUIHandler;
class InspectUI;
class PortForwardingStatusSerializer;

class InspectUIConfig : public content::DefaultWebUIConfig<InspectUI> {
 public:
  InspectUIConfig()
      : DefaultWebUIConfig(content::kChromeUIScheme,
                           chrome::kChromeUIInspectHost) {}

  // content::WebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
};

class InspectUI : public content::WebUIController,
                  public content::WebContentsObserver {
 public:
  explicit InspectUI(content::WebUI* web_ui);
  InspectUI(const InspectUI&) = delete;
  InspectUI& operator=(const InspectUI&) = delete;
  ~InspectUI() override;

  void InitUI();
  void Inspect(const std::string& source_id, const std::string& target_id);
  void InspectFallback(const std::string& source_id,
                       const std::string& target_id);
  void Activate(const std::string& source_id, const std::string& target_id);
  void Close(const std::string& source_id, const std::string& target_id);
  void Reload(const std::string& source_id, const std::string& target_id);
  void Open(const std::string& source_id,
            const std::string& browser_id,
            const std::string& url);
  void Pause(const std::string& source_id, const std::string& target_id);
  void InspectBrowserWithCustomFrontend(const std::string& source_id,
                                        const std::string& browser_id,
                                        const GURL& frontend_url);

#if !BUILDFLAG(IS_ANDROID)
  void PopulateNativeUITargets(const base::ListValue& targets);
  void ShowNativeUILaunchButton(bool enabled);
#endif
  void SetHostVersion(const std::string& version);
  void SetRemoteDebuggingEnabled(bool enabled);

  void StartListeningNotifications();
  void StopListeningNotifications();

#if !BUILDFLAG(IS_ANDROID)
  static void InspectDevices(BrowserWindowInterface* browser);
#endif

 private:
  // content::WebContentsObserver:
  void WebContentsDestroyed() override;

  void UpdateDiscoverUsbDevicesEnabled();
  void UpdatePortForwardingEnabled();
  void UpdatePortForwardingConfig();
  void UpdateTCPDiscoveryEnabled();
  void UpdateTCPDiscoveryConfig();
#if !BUILDFLAG(IS_ANDROID)
  void UpdateBubbleLockingCheckbox();
#endif
  void UpdateRemoteDebuggingEnabled();

  void SetPortForwardingDefaults();

  const base::Value* GetPrefValue(const char* name);

  void AddTargetUIHandler(std::unique_ptr<DevToolsTargetsUIHandler> handler);

  DevToolsTargetsUIHandler* FindTargetHandler(const std::string& source_id);
  scoped_refptr<content::DevToolsAgentHost> FindTarget(
      const std::string& source_id,
      const std::string& target_id);

  void PopulateTargets(const std::string& source_id,
                       const base::Value& targets);

#if !BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/566012865): Enable on Android once remote device port
  // forwarding is supported.
  void PopulatePortStatus(base::Value status);
#endif  // !BUILDFLAG(IS_ANDROID)

  void ShowIncognitoWarning();

  // A scoped container for preference change registries.
  PrefChangeRegistrar pref_change_registrar_;
  PrefChangeRegistrar local_state_pref_change_registrar_;

  std::map<std::string, std::unique_ptr<DevToolsTargetsUIHandler>>
      target_handlers_;

#if !BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/566012865): Enable on Android once remote device port
  // forwarding is supported.
  std::unique_ptr<PortForwardingStatusSerializer> port_status_serializer_;
#endif  // !BUILDFLAG(IS_ANDROID)

  base::WeakPtrFactory<InspectUI> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_INSPECT_INSPECT_UI_H_
