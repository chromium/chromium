// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_TAB_HELPER_H_
#define CHROME_BROWSER_EXTENSIONS_TAB_HELPER_H_

#include <memory>
#include <set>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "extensions/browser/api/declarative_net_request/web_contents_helper.h"
#include "extensions/browser/extension_function_dispatcher.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/script_executor.h"
#include "extensions/browser/webstore_install_result.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/stack_frame.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "third_party/blink/public/mojom/frame/frame.mojom-forward.h"
#include "third_party/skia/include/core/SkBitmap.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace content {
class NavigationHandle;
class RenderFrameHost;
}

namespace extensions {
class ExtensionActionRunner;
class Extension;

// Per-tab extension helper.
class TabHelper : public content::WebContentsObserver,
                  public ExtensionFunctionDispatcher::Delegate,
                  public ExtensionRegistryObserver,
                  public content::WebContentsUserData<TabHelper> {
 public:
  TabHelper(const TabHelper&) = delete;
  TabHelper& operator=(const TabHelper&) = delete;

  ~TabHelper() override;

  static void BindInjectedScriptHost(
      content::RenderFrameHost* rfh,
      mojo::PendingReceiver<blink::mojom::InjectedScriptHost> receiver);

  bool HasInjectedScriptHostReceiversForTesting() const {
    return active_injected_script_host_count_ > 0;
  }

  // Sets whether the tab will require a page reload for applying
  // `site_setting`.
  void SetReloadRequired(PermissionsManager::UserSiteSetting site_setting);

  // Sets whether the tab requires a page reload for applying site access
  // changes for the given extensions. If `show_bubble_if_visible` is true,
  // immediately shows the reload bubble if this WebContents is visible.
  void SetReloadRequired(const std::vector<const Extension*>& extensions,
                         bool show_bubble_if_visible = true);

  // Returns whether a page reload is required to apply the user site settings
  // in the tab.
  bool IsReloadRequired();

  ScriptExecutor* script_executor() {
    return script_executor_.get();
  }

  ExtensionActionRunner* extension_action_runner() {
    return extension_action_runner_.get();
  }

  void OnWatchedPageChanged(const std::vector<std::string>& css_selectors);

 private:
  // Utility function to invoke member functions on all relevant
  // ContentRulesRegistries.
  template <class Func>
  void InvokeForContentRulesRegistries(const Func& func);

  explicit TabHelper(content::WebContents* web_contents);

  friend class content::WebContentsUserData<TabHelper>;

  // content::WebContentsObserver overrides.
  void RenderFrameCreated(content::RenderFrameHost* host) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidCloneToNewWebContents(
      content::WebContents* old_web_contents,
      content::WebContents* new_web_contents) override;
  void OnVisibilityChanged(content::Visibility visibility) override;
  void WebContentsDestroyed() override;

  class InjectedScriptHostImpl;

  void RecordUnbundledScriptExecution(const std::string& script_injector_id);

  // ExtensionFunctionDispatcher::Delegate overrides.
  WindowController* GetExtensionWindowController() override;

  // ExtensionRegistryObserver:
  void OnExtensionLoaded(content::BrowserContext* browser_context,
                         const Extension* extension) override;
  void OnExtensionUnloaded(content::BrowserContext* browser_context,
                           const Extension* extension,
                           UnloadedExtensionReason reason) override;

  // Sends our tab ID to `render_frame_host`.
  void SetTabId(content::RenderFrameHost* render_frame_host);

  // Displays the reload page bubble if the tab is visible and reload extensions
  // are pending.
  void ShowReloadBubbleIfVisible();

  // Records telemetry for extension-initiated navigations that redirect away
  // from the default search engine results page to a cross-site destination.
  void MaybeRecordSearchRedirectMetrics(
      content::NavigationHandle* navigation_handle);

  raw_ptr<Profile> profile_;

  std::unique_ptr<ScriptExecutor> script_executor_;

  std::unique_ptr<ExtensionActionRunner> extension_action_runner_;

  declarative_net_request::WebContentsHelper declarative_net_request_helper_;

  // Whether the tab needs a page reload to apply the user site settings.
  bool reload_required_ = false;

  // Extensions that require a page reload to apply changes.
  std::vector<scoped_refptr<const Extension>> reload_extensions_;

  // Tracks extension IDs whose unbundled script execution has already been
  // recorded to UKM for the current primary main frame navigation.
  std::set<ExtensionId> recorded_unbundled_script_extensions_;

  // Number of active DocumentService-backed InjectedScriptHost receivers
  // associated with this tab (for test synchronization).
  size_t active_injected_script_host_count_ = 0;

  base::ScopedObservation<ExtensionRegistry, ExtensionRegistryObserver>
      registry_observation_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_TAB_HELPER_H_
