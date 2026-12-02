// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_SERVICE_GLIC_INSTANCE_COORDINATOR_H_
#define CHROME_BROWSER_GLIC_PUBLIC_SERVICE_GLIC_INSTANCE_COORDINATOR_H_

#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/scoped_observation_traits.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/glic_web_client_access.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_window_invocation_tracker.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "ui/gfx/native_ui_types.h"

namespace content {
class RenderFrameHost;
}

namespace tabs {
class TabInterface;
}

namespace glic {

class GlicWebHost;

// GlicInstanceCoordinator is the interface for managing Glic instances.
class GlicInstanceCoordinator {
 public:
  enum class ActivateTabResult {
    kSuccess,
    kConversationNotFound,
    kNoBoundTabs,
    kTabNotInWindow,
    kLockedFullscreen,
  };
  static GlicInstanceCoordinator* Get(Profile* profile);

  GlicInstanceCoordinator(const GlicInstanceCoordinator&) = delete;
  GlicInstanceCoordinator& operator=(const GlicInstanceCoordinator&) = delete;
  GlicInstanceCoordinator() = default;
  virtual ~GlicInstanceCoordinator() = default;

  virtual bool IsAnyPanelShowing() const = 0;
  virtual bool IsConversationPresent(
      const std::string& conversation_id) const = 0;
  // Returns true if an active non-completed Gemini `ActorTask` with a live
  // controlled tab exists for `conversation_id` in this profile.
  virtual bool HasActiveActuationTab(
      const std::string& conversation_id) const = 0;
  // Returns whether a Glic panel for `conversation_id` is currently visible
  // when viewing `tab`—either in `tab`'s side panel (as opposed to another
  // tab's or window's side panel) or in the global floating panel. If `tab` is
  // null, only checks the floating panel.
  virtual bool IsConversationPanelShowingForTab(
      const std::string& conversation_id,
      const tabs::TabInterface* tab) const = 0;
  virtual ActivateTabResult ActivateTabWithConversation(
      const std::string& conversation_id) = 0;
  virtual GlicInstance* GetInstanceForConversationId(
      const std::string& conversation_id) const = 0;
  virtual GlicInstance* GetInstanceForTaskId(int task_id) const = 0;
  virtual GlicInstance* GetInstanceForTab(
      const tabs::TabInterface* tab) const = 0;
  virtual GlicInstance* ShowInstanceForTabGroup(
      tab_groups::TabGroupId group_id) = 0;
  virtual GlicSharingManagerInternal& active_instance_sharing_manager() = 0;
  virtual GlicInstance* GetInstanceWithGlicWebContents(
      content::WebContents* glic_web_contents) const = 0;
  virtual std::vector<ConversationInfo> GetRecentlyActiveInstances(
      size_t limit,
      base::TimeDelta max_time_since_active) = 0;

  virtual bool IsTabPinnedToAnyInstance(
      const tabs::TabHandle& tab_handle) const = 0;

  virtual void UnpinTabsFromAllInstances(
      base::span<const tabs::TabHandle> tab_handles,
      GlicUnpinTrigger trigger) = 0;

  virtual GlicInvocationHandle Invoke(GlicInvokeOptions options) = 0;

  // Show, summon, or activate the panel if needed.
  virtual void Show(BrowserWindowInterface* browser,
                    mojom::InvocationSource source) = 0;

  // Show, summon, or activate the panel if needed, or close it if it's already
  // active and prevent_close is false.
  virtual void Toggle(BrowserWindowInterface* browser,
                      bool prevent_close,
                      mojom::InvocationSource source) = 0;

  // Checks resource constraints (e.g., memory pressure) before readying glic to
  // show. Returns true if preloading proceeded, or false otherwise.
  virtual bool MaybeStartWarming(GlicWarmingTrigger trigger) = 0;

  // Shuts down all instances and coordinator resources.
  virtual void Shutdown() = 0;

  // Closes the floating panel if an instance is currently showing one.
  virtual void CloseFloatingPanel() = 0;

  // Closes the active embedder of an instance with matching render_frame_host
  // with resetting webcontents.
  virtual void CloseAndShutdownInstanceWithFrame(
      content::RenderFrameHost* render_frame_host) = 0;
  virtual void ArchiveInstanceWithFrame(
      content::RenderFrameHost* render_frame_host) = 0;

  // Returns whether the given browser is showing a glic panel for its active
  // tab.
  virtual bool IsPanelShowingForBrowser(
      const BrowserWindowInterface& bwi) const = 0;

  // Returns whether toggling `browser` (or Floaty if null) would close a panel
  // rather than open one. Best-effort snapshot for labelling UI affordances.
  virtual bool WouldToggleClose(BrowserWindowInterface* browser) const = 0;

  // Registers a callback to be run when any instance opens or closes.
  virtual base::CallbackListSubscription AddGlobalShowHideCallback(
      base::RepeatingClosure callback) = 0;

  // Registers a callback to be run after any invocation ends, whether it
  // succeeded, failed, or was cancelled.
  virtual base::CallbackListSubscription AddInvokeFinishedCallback(
      base::RepeatingClosure callback) = 0;

  // Reloads the glic web contents or the FRE's web contents (depending on
  // which is currently visible).
  virtual void Reload(content::RenderFrameHost* render_frame_host) = 0;

  using ActiveInstanceChangedCallback =
      base::RepeatingCallback<void(GlicInstance* new_instance)>;
  virtual base::CallbackListSubscription
  AddActiveInstanceChangedCallbackAndNotifyImmediately(
      ActiveInstanceChangedCallback callback) = 0;
  virtual GlicInstance* GetActiveInstance() = 0;

  // Resolves or creates an instance for `web_host` without opening Side Panel /
  // Floaty or awakening `Host`, and attaches `web_host` to it.
  //
  // Instance lifetime/scope: the resolved or created instance is owned by the
  // coordinator in `instances_` (not by `web_host`). When `conversation_id` is
  // non-empty, reuses or creates the named conversation instance, which remains
  // alive while it has attached web tabs, embedders, or pinned tabs. When
  // `conversation_id` is empty, reassociates with `preferred_instance_id` if it
  // still identifies a blank, uncommitted instance (e.g. preserved across
  // BFCache); otherwise creates a new blank zero-state instance that is torn
  // down (and its tabs unpinned) once permanently detached or released after
  // BFCache eviction if no embedders remain.
  virtual void RegisterWebHost(
      GlicWebHost& web_host,
      const std::optional<std::string>& conversation_id,
      const std::optional<InstanceId>& preferred_instance_id) = 0;

  // Releases a blank web-tab instance kept alive for a BFCached document if it
  // is still blank, uncommitted, and has no attached web tabs or embedders.
  virtual void ReleaseCachedBlankWebInstance(const InstanceId& instance_id) = 0;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_PUBLIC_SERVICE_GLIC_INSTANCE_COORDINATOR_H_
