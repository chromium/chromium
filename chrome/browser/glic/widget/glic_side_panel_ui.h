// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_WIDGET_GLIC_SIDE_PANEL_UI_H_
#define CHROME_BROWSER_GLIC_WIDGET_GLIC_SIDE_PANEL_UI_H_

#include <memory>

#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/glic/common/local_hotkey_manager.h"
#include "chrome/browser/glic/common/panel_focus_dependent_hotkey_manager.h"
#include "chrome/browser/glic/common/panel_visibility_dependent_hotkey_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_webui.mojom.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/service/glic_ui_embedder.h"
#include "chrome/browser/glic/widget/glic_view.h"
#include "chrome/browser/glic/widget/scoped_modal_dialog_manager_delegate.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "components/web_modal/web_contents_modal_dialog_manager_delegate.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/snapshot/snapshot.h"
#include "ui/views/widget/widget_observer.h"

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace glic {

class GlicView;
class GlicInstanceMetrics;

// Implementation of GlicUiEmbedder for side panel UIs.
class GlicSidePanelUi
    : public GlicUiEmbedder,
      public Host::EmbedderDelegate,
      public Host::Observer,
      public LocalHotkeyManager::Panel,
      public web_modal::WebContentsModalDialogManagerDelegate {
 public:
  GlicSidePanelUi(Profile* profile,
                  base::WeakPtr<tabs::TabInterface> tab,
                  GlicUiEmbedder::Delegate& delegate,
                  GlicInstanceMetrics& instance_metrics);
  ~GlicSidePanelUi() override;

  // GlicUiEmbedder:
  Host::EmbedderDelegate* GetHostEmbedderDelegate() override;
  void Show(const ShowOptions& options) override;
  void ShowNativeFre() override;
  void Close(const CloseOptions& options) override;
  void Focus() override;
  mojom::PanelState GetPanelState() const override;
  gfx::Size GetPanelSize() override;
  std::string DescribeForTesting() override;
  std::unique_ptr<GlicUiEmbedder> CreateInactiveEmbedder() const override;

  // Host::EmbedderDelegate:
  void Attach() override;
  void Detach() override;
  void SwitchConversation(
      glic::mojom::ConversationInfoPtr info,
      mojom::WebClientHandler::SwitchConversationCallback callback) override;
  bool ShouldRestoreFocusAfterReload() override;
  void RestoreFocusAfterReload() override;

  // GlicUiEmbedder and Host::Delegate:
  bool IsShowing() const override;
  bool IsShowingOrBackgrounded() const override;
  void ClosePanel() override;
  void OnMicrophoneStatusChanged(mojom::MicrophoneStatus status) override {}

  // Host::Observer:
  void ActiveWebContentsChanged(content::WebContents* new_contents) override;
  void ContentsCreated() override;
  void NativeLoadingStateChanged(bool is_showing) override;

  void SidePanelStateChanged(GlicSidePanelCoordinator::State state);

  // LocalHotkeyManager::Panel:
  void FocusIfOpen() override;
  bool HasFocus() override;
  bool ActivateBrowser() override;
  void Zoom(mojom::ZoomAction zoom_action, ZoomSource source) override;
  bool Print() override;
  bool Find() override;
  bool HasSelectionOverlay() override;
  void CloseSelectionOverlay() override;
  base::WeakPtr<views::View> GetView() override;
  BrowserWindowInterface* GetBrowserWindowInterface() override;

  // web_modal::WebContentsModalDialogManagerDelegate:
  web_modal::WebContentsModalDialogHost* GetWebContentsModalDialogHost(
      content::WebContents* web_contents) override;

 private:
  void OnBrowserWindowActivated(BrowserWindowInterface* bwi);
  void OnBrowserWindowDeactivated(BrowserWindowInterface* bwi);
  void SetFocusDelayed();
  GlicSidePanelCoordinator* GetGlicSidePanelCoordinator() const;
  std::unique_ptr<views::View> CreateView(Profile* profile);

  base::CallbackListSubscription panel_visibility_subscription_;
  mojom::PanelState panel_state_;
  // Set by Close() when the user closed the panel, and read when the side
  // panel reports that it hid.
  bool pending_user_close_ = false;
  raw_ptr<Profile> profile_;
  base::WeakPtr<tabs::TabInterface> tab_;
  raw_ref<GlicUiEmbedder::Delegate> delegate_;
  raw_ref<GlicInstanceMetrics> instance_metrics_;
  base::WeakPtr<GlicView> glic_view_;
  std::unique_ptr<PanelVisibilityDependentHotkeyManager>
      panel_visibility_dependent_hotkey_manager_;
  std::unique_ptr<PanelFocusDependentHotkeyManager>
      panel_focus_dependent_hotkey_manager_;
  base::CallbackListSubscription activation_subscription_;
  base::CallbackListSubscription deactivation_subscription_;
  base::OneShotTimer focus_timer_;

  base::ScopedObservation<Host, Host::Observer> host_observation_{this};
  ScopedModalDialogManagerDelegate scoped_modal_dialog_delegate_{this};

  base::WeakPtrFactory<GlicSidePanelUi> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_WIDGET_GLIC_SIDE_PANEL_UI_H_
