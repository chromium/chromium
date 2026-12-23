// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PWC_PRIVILEGED_WEB_CONTENTS_H_
#define CHROME_BROWSER_PWC_PRIVILEGED_WEB_CONTENTS_H_

#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/pwc/pwc_permission_delegate.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/preloading_trigger_type.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom-forward.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom-shared.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom-forward.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom-forward.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

class GURL;

namespace content {
class BrowserContext;
struct DropData;
class FileSelectListener;
class NavigationHandle;
struct OpenURLParams;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace gfx {
class Size;
}  // namespace gfx

namespace input {
struct NativeWebKeyboardEvent;
}  // namespace input

namespace url {
class Origin;
}  // namespace url

namespace pwc {

class PwcApiBinder;

// Optional settings for the WebContents owned by a PrivilegedWebContents.
// Only settings that cannot weaken PWC's structural guarantees (storage
// partition, privileged params, no opener, etc.) belong here.
struct PwcCreateOptions {
  // If true, the WebContents is created hidden (see
  // content::WebContents::CreateParams::initially_hidden).
  bool initially_hidden = false;

  // Keeps this WebContents out of the renderer processes of others with the
  // same component but a different key. Required for some components (see
  // PwcComponentPolicy's constructor).
  std::string isolation_key;
};

// Owns a WebContents that hosts remote content for a blessed component with
// elevated browser capabilities.
//
// Structural properties (see the PWC design doc):
// - A PrivilegedWebContents is not a tab: it owns its WebContents exclusively.
//   The only exception is kAgent, which can move into a tab strip and back (see
//   ReleaseToTab()).
// - The WebContents lives in the profile's default StoragePartition, so the
//   component shares the live cookie jar with ordinary browsing.
// - PrivilegedWebContents is the WebContentsDelegate for its WebContents,
//   except in a tab strip.
//
// This is the skeleton: enforcement (process isolation, service worker
// controls, navigation policy, capability bridge) is added by later CLs.
class PrivilegedWebContents : public content::WebContentsDelegate,
                              public content::WebContentsObserver {
 public:
  // Creates a PrivilegedWebContents for `component` in `browser_context`.
  // `policy_delegate` supplies the component's origin allowlists and is
  // implemented by the component owner (see PwcPolicyDelegate); it is
  // consulted through the structural guardrails of PwcComponentPolicy.
  static std::unique_ptr<PrivilegedWebContents> Create(
      PrivilegedComponent component,
      content::BrowserContext* browser_context,
      std::unique_ptr<PwcPolicyDelegate> policy_delegate,
      const PwcCreateOptions& options = {});

  // Returns the PrivilegedWebContents of `web_contents`, including while it is
  // in a tab, or nullptr if it doesn't have one.
  static PrivilegedWebContents* FromWebContents(
      content::WebContents* web_contents);

  // Gives up ownership of `pwc`'s WebContents, so that it can be inserted into
  // a tab strip without reloading. Until TakeFromTab(), the WebContents owns
  // `pwc` instead, which keeps enforcing its policy and is destroyed with the
  // tab. `pwc` must be a kAgent and not have an embedder delegate. Requires
  // features::kAgentsPwcPanes.
  //
  // The browser window becomes the WebContentsDelegate, so the overrides below
  // don't apply in a tab. BrowserWebContentsDelegate blocks prerendering and
  // media capture, and HandleWindowCreation() opens new windows as unrelated
  // tabs.
  //
  // This is only meant for experimentation. Some code still treats these tabs
  // as ordinary ones: for example, extensions can capture them, and duplicating
  // one creates an ordinary tab.
  // TODO(crbug.com/593046030): Replace this with isolated documents.
  static std::unique_ptr<content::WebContents> ReleaseToTab(
      std::unique_ptr<PrivilegedWebContents> pwc);

  // Reverses ReleaseToTab(). `web_contents` must no longer be in a tab strip.
  static std::unique_ptr<PrivilegedWebContents> TakeFromTab(
      std::unique_ptr<content::WebContents> web_contents);

  // Returns whether `web_contents` was returned by ReleaseToTab(), and not
  // taken back since. No other privileged WebContents can be in a tab strip.
  static bool IsReleasedToTab(content::WebContents* web_contents);

  // Returns params that open `target_url` without a relationship to the
  // PrivilegedWebContents. The arguments are those of HandleWindowCreation().
  static content::OpenURLParams CreateUnrelatedWindowParams(
      content::RenderFrameHost& opener,
      const GURL& target_url,
      ui::mojom::WindowOpenDisposition disposition,
      bool user_gesture,
      const url::Origin& initiator_origin);

  PrivilegedWebContents(const PrivilegedWebContents&) = delete;
  PrivilegedWebContents& operator=(const PrivilegedWebContents&) = delete;
  ~PrivilegedWebContents() override;

  content::WebContents* web_contents() { return web_contents_.get(); }
  const PwcComponentPolicy& policy() const { return policy_; }
  PrivilegedComponent component() const { return policy_.component(); }

  // The browser-side host for the capability bridge exposed to this PWC's
  // qualifying main frame. Owned by (and lives as long as) this
  // PrivilegedWebContents.
  PwcApiBinder& bridge() { return *bridge_; }

  // Registry for the serving component's PWC-scoped browser-side state. The
  // component (e.g. //chrome/browser/geic) creates and owns its own helper --
  // typically alongside the PrivilegedWebContents it creates -- and registers
  // it here via ScopedUnownedUserData; consumers with the PrivilegedWebContents
  // retrieve it by type (e.g. GeicHost::Get(pwc.unowned_user_data_host())).
  // PrivilegedWebContents does not own or depend on the component's helper, so
  // there is no dependency cycle. The host must outlive everything registered
  // in it, which holds because the component scopes its helper to this PWC.
  ui::UnownedUserDataHost& unowned_user_data_host() {
    return unowned_user_data_host_;
  }

  // Optional embedder delegate for forwarding embedder-specific
  // WebContentsDelegate callbacks (e.g. keyboard events, zoom changes, and
  // media access permissions) to UI embedders.
  // The registered delegate must either outlive `PrivilegedWebContents` or call
  // `SetEmbedderDelegate(nullptr)` prior to its destruction.
  class EmbedderDelegate {
   public:
    virtual ~EmbedderDelegate() = default;
    virtual content::KeyboardEventProcessingResult PreHandleKeyboardEvent(
        content::WebContents* source,
        const input::NativeWebKeyboardEvent& event);
    virtual bool HandleKeyboardEvent(
        content::WebContents* source,
        const input::NativeWebKeyboardEvent& event);
    virtual void ContentsZoomChange(bool zoom_in);
    virtual void DidChangeCloseSignalInterceptStatus();
    virtual void RequestMediaAccessPermission(
        content::WebContents* web_contents,
        const content::MediaStreamRequest& request,
        content::MediaResponseCallback callback);
    virtual bool CheckMediaAccessPermission(
        content::RenderFrameHost* render_frame_host,
        const url::Origin& security_origin,
        blink::mojom::MediaStreamType type);
    virtual void RunFileChooser(
        content::RenderFrameHost* render_frame_host,
        scoped_refptr<content::FileSelectListener> listener,
        const blink::mojom::FileChooserParams& params);
    virtual bool CanDragEnter(content::WebContents* source,
                              const content::DropData& data,
                              blink::DragOperationsMask operations_allowed);
    virtual void DraggableRegionsChanged(
        const std::vector<blink::mojom::DraggableRegionPtr>& regions,
        content::WebContents* contents);
    virtual void ResizeDueToAutoResize(content::WebContents* source,
                                       const gfx::Size& new_size);
    // Gives the embedder the opportunity to handle an off-PWC window creation
    // request (such as window.open() or target=_blank link navigation) before
    // related window creation is denied. `user_gesture` has been validated
    // against browser-side user activation by PrivilegedWebContents (except for
    // browser context-menu opens), and activation is consumed if this returns
    // true. Returns true if handled.
    virtual bool HandleWindowCreation(
        content::RenderFrameHost* opener,
        const GURL& target_url,
        ui::mojom::WindowOpenDisposition disposition,
        const blink::mojom::WindowFeatures& features,
        bool user_gesture,
        const url::Origin& initiator_origin);
  };

  void SetEmbedderDelegate(EmbedderDelegate* delegate) {
    embedder_delegate_ = delegate;
  }
  EmbedderDelegate* embedder_delegate() const { return embedder_delegate_; }

  // Gives the embedder the opportunity to handle an off-PWC window creation
  // request from CanCreateWindow before related window creation is denied. In a
  // tab, there is no embedder, so this opens an unrelated tab or window itself.
  // Verifies real transient user activation on `opener` and consumes it if the
  // request is handled. Returns true if handled.
  bool HandleWindowCreation(content::RenderFrameHost* opener,
                            const GURL& target_url,
                            ui::mojom::WindowOpenDisposition disposition,
                            const blink::mojom::WindowFeatures& features,
                            bool user_gesture,
                            const url::Origin& initiator_origin);

  // Optional permission delegate for handling and overriding component-specific
  // permission requests (e.g. microphone, geolocation). See
  // PwcPermissionDelegate for how permissions and site settings behave in a
  // PrivilegedWebContents by default.
  void SetPermissionDelegate(std::unique_ptr<PwcPermissionDelegate> delegate) {
    permission_delegate_ = std::move(delegate);
  }
  PwcPermissionDelegate* permission_delegate() const {
    return permission_delegate_.get();
  }

  // Sets or clears a zoom level override for this PrivilegedWebContents's
  // primary main frame. Unlike HostZoomMap::SetTemporaryZoomLevel(), this
  // override applies across navigations (including before the initial
  // navigation commits) without modifying HostZoomMap host preferences.
  void SetOverrideZoomLevel(std::optional<double> zoom_level);

  // Returns the permission status override for `type` if `render_frame_host`
  // belongs to a PrivilegedWebContents. Returns std::nullopt if
  // `render_frame_host` does not belong to a PrivilegedWebContents or if the
  // component's permission delegate does not handle `type`.
  // Before querying the delegate:
  // - Denies if `render_frame_host` is not the primary main frame.
  // - Denies if `render_frame_host`'s origin is not an allowed capability
  //   origin under PwcComponentPolicy.
  static std::optional<content::PermissionResult> GetPermissionStatus(
      content::RenderFrameHost* render_frame_host,
      ContentSettingsType type);

  // content::WebContentsDelegate:
  // Privileged content never prerenders: a prerendered page is activated into
  // the primary main frame without running navigation throttles, which would
  // let an off-allowlist page bypass PwcNavigationThrottle. Disabling
  // prerendering outright is the primary defense (the throttle also covers the
  // prerendered main frame as defense in depth).
  content::PreloadingEligibility IsPrerender2Supported(
      content::WebContents& web_contents,
      content::PreloadingTriggerType trigger_type) override;
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override;
  // A privileged WebContents never creates related windows
  // (ChromeContentBrowserClient::CanCreateWindow denies them), so this must be
  // unreachable.
  content::WebContents* AddNewContents(
      content::WebContents* source,
      std::unique_ptr<content::WebContents> new_contents,
      const GURL& target_url,
      ui::mojom::WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      bool user_gesture,
      bool* was_blocked) override;
  content::KeyboardEventProcessingResult PreHandleKeyboardEvent(
      content::WebContents* source,
      const input::NativeWebKeyboardEvent& event) override;
  bool HandleKeyboardEvent(content::WebContents* source,
                           const input::NativeWebKeyboardEvent& event) override;
  void ContentsZoomChange(bool zoom_in) override;
  std::optional<double> GetOverrideZoomLevel(
      content::WebContents* source) override;
  void DidChangeCloseSignalInterceptStatus() override;
  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback) override;
  bool CheckMediaAccessPermission(content::RenderFrameHost* render_frame_host,
                                  const url::Origin& security_origin,
                                  blink::mojom::MediaStreamType type) override;
  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override;
  bool CanDragEnter(content::WebContents* source,
                    const content::DropData& data,
                    blink::DragOperationsMask operations_allowed) override;
  void DraggableRegionsChanged(
      const std::vector<blink::mojom::DraggableRegionPtr>& regions,
      content::WebContents* contents) override;
  void ResizeDueToAutoResize(content::WebContents* source,
                             const gfx::Size& new_size) override;

  // content::WebContentsObserver:
  // Disables the back-forward cache for every committed document, so a
  // privileged page is never restored from bfcache (which would skip the
  // navigation gauntlet). Cross-document back/forward becomes a fresh load.
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

 private:
  PrivilegedWebContents(PrivilegedComponent component,
                        content::BrowserContext* browser_context,
                        std::unique_ptr<PwcPolicyDelegate> policy_delegate,
                        const PwcCreateOptions& options);

  bool IsPrimaryMainFrame(content::RenderFrameHost* render_frame_host) const;
  bool IsPrimaryMainFrame(int render_process_id, int render_frame_id) const;
  bool HasUnconsumedUserActivation(content::RenderFrameHost* rfh) const;
  void ConsumeUserActivation(content::RenderFrameHost* rfh);

  // HandleWindowCreation() for a PrivilegedWebContents in a tab.
  bool OpenUnrelatedWindowFromTab(content::RenderFrameHost& opener,
                                  const GURL& target_url,
                                  ui::mojom::WindowOpenDisposition disposition,
                                  bool user_gesture,
                                  const url::Origin& initiator_origin);

  const PwcComponentPolicy policy_;
  // Null while the WebContents is in a tab strip (see ReleaseToTab()).
  std::unique_ptr<content::WebContents> owned_web_contents_;
  raw_ptr<content::WebContents> web_contents_;
  std::unique_ptr<PwcApiBinder> bridge_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  raw_ptr<EmbedderDelegate> embedder_delegate_ = nullptr;
  std::unique_ptr<PwcPermissionDelegate> permission_delegate_;
  std::optional<double> override_zoom_level_;
  base::TimeTicks last_consumed_interaction_time_;
  base::WeakPtrFactory<PrivilegedWebContents> weak_ptr_factory_{this};
};

}  // namespace pwc

#endif  // CHROME_BROWSER_PWC_PRIVILEGED_WEB_CONTENTS_H_
