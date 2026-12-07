// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CONTENTS_MANAGER_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CONTENTS_MANAGER_H_

#include <optional>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/glic_webui.mojom.h"
#include "content/public/browser/visibility.h"

namespace content {
class WebContents;
}

namespace glic {
class Host;
class GlicWebClientManager;
class ScopedModalDialogManagerDelegate;

// Abstract interface managing the lifecycle, presentation, and client routing
// of the WebContents backing a Glic panel instance.
//
// There are two concrete implementations:
// 1. `GlicWebUIContentsManager`: Hosts the guest client inside a nested
//    `<webview>` tag within a single WebUI WebContents (`chrome://glic`).
// 2. `GlicNoWebviewContentsManager`: Uses a standalone PrivilegedWebContents
//    (PWC) for the guest and an independent WebUI WebContents
//    (`chrome://glic/overlay`) for loading/error overlays that are swapped as
//    needed.
class GlicWebContentsManager {
 public:
  using WebContentsChangedCallback =
      base::RepeatingCallback<void(content::WebContents*)>;
  using NativeLoadingChangedCallback = base::RepeatingCallback<void(bool)>;

  GlicWebContentsManager();
  GlicWebContentsManager(const GlicWebContentsManager&) = delete;
  GlicWebContentsManager& operator=(const GlicWebContentsManager&) = delete;
  virtual ~GlicWebContentsManager();

  // Attaches this manager's WebContents to the provided Host. This must be
  // called exactly once when the manager is connected to a live panel host.
  virtual void AttachToHost(Host* host) = 0;

  // Attaches `delegate` to all WebContents managed by this manager.
  virtual void AttachModalDialogManagerDelegate(
      ScopedModalDialogManagerDelegate& delegate) = 0;

  // Sets the visibility state of the managed WebContents.
  virtual void SetVisibility(content::Visibility visibility) = 0;

  // Returns the active WebContents currently presented in the view hierarchy
  // (e.g. the primary WebUI contents, the guest contents, or the
  // loading/error overlay).
  //
  // Returns nullptr when no WebContents is currently active for display (i.e.
  // while warming in the background pool, when attached to a host but hidden,
  // or while presenting the native loading placeholder).
  virtual content::WebContents* active_web_contents() const = 0;

  // Returns whether the manager is currently presenting the native loading
  // placeholder instead of an active `WebContents`.
  virtual bool IsShowingNativeLoading() const;

  // Registers a callback invoked whenever `IsShowingNativeLoading()` changes.
  virtual base::CallbackListSubscription RegisterNativeLoadingChangedCallback(
      NativeLoadingChangedCallback callback);

  // Returns the WebUI WebContents owned by this manager (e.g. `chrome://glic`
  // in `<webview>` mode, or `chrome://glic/overlay` while allocated in
  // NoWebview mode), or nullptr if no WebUI WebContents currently exists.
  // Unlike `active_web_contents()`, never returns the guest WebContents.
  virtual content::WebContents* webui_contents() const = 0;

  // Returns the WebClient (guest) WebContents, or nullptr if none exists (e.g.
  // before the guest is attached in WebUI mode).
  virtual content::WebContents* guest_contents() const = 0;

  // What the guest is showing, or `std::nullopt` if this manager does not track
  // it (the `<webview>` manager).
  virtual std::optional<GuestState> GetGuestState() const;

  // Notifies the manager when actuation state changes.
  virtual void OnActuatingChanged(bool actuating) = 0;

  // Notifies the manager when task tabs visibility changes.
  virtual void OnTaskTabsVisibilityChanged(bool has_visible_tab) = 0;

  // Registers a callback to be notified when the active WebContents returned by
  // `web_contents()` changes (e.g. when swapping from loading overlay to
  // guest).
  virtual base::CallbackListSubscription RegisterWebContentsChangedCallback(
      WebContentsChangedCallback callback) = 0;

  // Returns the manager responsible for Mojo routing to the guest web client.
  virtual GlicWebClientManager& web_client_manager() = 0;

  // Returns true if the manager encountered an error or crash from which it
  // may be able to recover by reloading (creating a fresh manager instance)
  // when shown or taken from the warming pool.
  //
  // Returns false if the manager is healthy or if it is in an unrecoverable
  // state (such as a sign-in or policy error panel) that should be presented
  // to the user rather than reloaded.
  virtual bool ShouldReloadOnShow() const = 0;

  // Returns true if the manager or any of its managed WebContents has crashed
  // (e.g. its renderer process terminated abnormally).
  virtual bool IsCrashed() const = 0;

  // Performs a zoom action (ZoomIn, ZoomOut, Reset) on the managed guest
  // contents.
  virtual void Zoom(mojom::ZoomAction zoom_action, ZoomSource source) {}

  // Waits for the client load to finish, or runs `callback` immediately if
  // loading has already succeeded or failed.
  virtual void WaitForLoad(base::OnceCallback<void(bool failed)> callback) = 0;

  // Registers a callback invoked if the manager encounters an error requiring
  // reload (i.e. ShouldReloadOnShow() becomes true). Used by the warming pool
  // to discard failed background containers immediately.
  //
  // If ShouldReloadOnShow() is already true when this method is called, the
  // callback is scheduled asynchronously via PostTask to avoid reentrancy.
  virtual void SetErrorCallback(base::RepeatingClosure callback) {}

  // Called when the host's provider switch notice is cleared without the user
  // continuing from it here, e.g. because they did in another instance.
  virtual void OnProviderSwitchNoticeCleared();

  // Registers a callback invoked when this manager is being destroyed.
  base::CallbackListSubscription AddWillDestroyCallback(
      base::OnceClosure callback);

 private:
  base::OnceClosureList will_destroy_callbacks_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_WEB_CONTENTS_MANAGER_H_
