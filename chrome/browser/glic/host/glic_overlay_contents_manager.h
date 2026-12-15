// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_OVERLAY_CONTENTS_MANAGER_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_OVERLAY_CONTENTS_MANAGER_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/glic/common/observable_value.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_guest_contents_manager.h"
#include "chrome/browser/glic/host/glic_overlay.mojom.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/gfx/geometry/size.h"

class GURL;
class Profile;

namespace blink {
class WebInputEvent;
}  // namespace blink

namespace content {
class NavigationHandle;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace glic {

class GlicOverlayUI;

// Manages the lifetime, WebUI page handler bindings, and observer events for
// the on-demand loading/error overlay WebContents (`chrome://glic/overlay`).
class GlicOverlayContentsManager : public content::WebContentsObserver,
                                   public mojom::GlicOverlayPageHandler {
 public:
  class Delegate {
   public:
    virtual ~Delegate() = default;
    virtual void OnOverlayResized(const gfx::Size& size) = 0;
    virtual void OnOverlayUserInteraction() = 0;
    virtual void OnOverlayRetryClicked() = 0;
    virtual void OnOverlaySignInClicked() = 0;
    virtual void OnOverlayClosePanelClicked() = 0;
    virtual void OnOverlayShowErrorClicked() = 0;
    virtual void OnOverlayProviderSwitchNoticeContinueClicked() = 0;
    virtual void OnOverlayAssistantChoiceAcceptClicked() = 0;
    virtual void OnOverlayAssistantChoiceDeclineClicked() = 0;
  };

  GlicOverlayContentsManager(
      Profile* profile,
      Delegate* delegate,
      ObservableValueView<std::optional<GuestError>>& blocking_error,
      ObservableValueView<GuestStatus>& guest_status);
  ~GlicOverlayContentsManager() override;

  GlicOverlayContentsManager(const GlicOverlayContentsManager&) = delete;
  GlicOverlayContentsManager& operator=(const GlicOverlayContentsManager&) =
      delete;

  // Returns true if the loading overlay should be skipped for `profile` given
  // whether the guest main page has finished onload (used when the provider
  // supports SSR).
  static bool ShouldDisableLoadingOverlay(Profile* profile,
                                          bool guest_main_page_loaded);

  // Determines what the overlay state should be based on explicit inputs:
  // - `error_type`: If an error is active, the overlay shows that error panel.
  // - `guest_state`: If `GuestState::kLoading`, a loading skeleton is shown;
  //   otherwise (kReady, kLogin, kGuestError, kSecurityInterstitial), the guest
  //   WebContents is presented directly and no overlay is needed (returns
  //   nullptr).
  // - `panel_state_kind`: Detached panels show a floating loading skeleton;
  //   otherwise, a side-panel loading skeleton is shown.
  // - `profile`: The loading overlay is only skipped if the profile's provider
  //   supports SSR (see `GlicProviderSpec::SupportsSsr()`).
  static mojom::OverlayStatePtr DetermineOverlayState(
      std::optional<mojom::ErrorPanelType> error_type,
      GuestState guest_state,
      std::optional<mojom::PanelStateKind> panel_state_kind,
      Profile* profile,
      bool guest_main_page_loaded);

  content::WebContents* EnsureWebContents();
  void DestroyWebContents();
  content::WebContents* web_contents() const;
  bool IsCrashed() const;
  void ObservePanelState(ObservableValueView<mojom::PanelState>& panel_state);
  void SetVisibility(content::Visibility visibility);

  // Evaluates current inputs to determine the desired overlay state.
  mojom::OverlayStatePtr DetermineOverlayState();

  mojom::GlicOverlayPageHandler* GetPageHandlerForTesting() { return this; }

 private:
  GlicOverlayUI* GetOverlayUI() const;
  std::optional<mojom::ErrorPanelType> effective_error_type() const;
  // Applies the computed overlay state to the overlay WebUI.
  void UpdateOverlayState();
  // content::WebContentsObserver:
  void RenderFrameCreated(content::RenderFrameHost* render_frame_host) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void PrimaryMainFrameWasResized(bool width_changed) override;
  void DidGetUserInteraction(const blink::WebInputEvent& event) override;

  // mojom::GlicOverlayPageHandler:
  void OnRetryClicked() override;
  void OnSignInClicked() override;
  void OnProfilePickerClicked() override;
  void OnIneligibleAccountHelpClicked() override;
  void OnLocationMismatchHelpClicked() override;
  void OnDisabledByAdminCloseClicked() override;
  void OnDisabledByAdminLinkClicked() override;
  void OnClosePanelClicked() override;
  void OnShowErrorClicked() override;
  void OnRelaunchClicked() override;
  void OnProviderSwitchNoticeContinueClicked() override;
  void OnAssistantChoiceAcceptClicked() override;
  void OnAssistantChoiceDeclineClicked() override;

  void OpenUrlAndClosePanel(const GURL& url);

  raw_ptr<Profile> profile_;
  const raw_ref<Delegate> delegate_;
  std::unique_ptr<content::WebContents> web_contents_;
  ObservedValue<std::optional<GuestError>> blocking_error_;
  ObservedValue<GuestStatus> guest_status_;
  std::optional<ObservedValue<mojom::PanelState>> panel_state_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_OVERLAY_CONTENTS_MANAGER_H_
