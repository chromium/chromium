// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_side_panel_ui.h"

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notimplemented.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/glic/common/panel_focus_dependent_hotkey_manager.h"
#include "chrome/browser/glic/common/panel_visibility_dependent_hotkey_manager.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#include "chrome/browser/glic/service/glic_ui_embedder.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/glic/widget/conversions.h"
#include "chrome/browser/glic/widget/glic_inactive_side_panel_ui.h"
#include "chrome/browser/glic/widget/glic_view.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "components/tabs/public/tab_interface.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "printing/buildflags/buildflags.h"
#include "ui/base/base_window.h"
#include "ui/views/view.h"

namespace glic {

GlicSidePanelUi::GlicSidePanelUi(Profile* profile,
                                 base::WeakPtr<tabs::TabInterface> tab,
                                 GlicUiEmbedder::Delegate& delegate,
                                 GlicInstanceMetrics& instance_metrics)
    : profile_(profile),
      tab_(tab),
      delegate_(delegate),
      instance_metrics_(instance_metrics) {
  auto* glic_side_panel_coordinator = GetGlicSidePanelCoordinator();
  if (!glic_side_panel_coordinator) {
    return;
  }

  panel_visibility_dependent_hotkey_manager_ =
      std::make_unique<PanelVisibilityDependentHotkeyManager>(
          profile_, weak_ptr_factory_.GetWeakPtr());
  panel_focus_dependent_hotkey_manager_ =
      std::make_unique<PanelFocusDependentHotkeyManager>(
          weak_ptr_factory_.GetWeakPtr());

  panel_visibility_subscription_ =
      glic_side_panel_coordinator->AddStateCallback(
          base::BindRepeating(&GlicSidePanelUi::SidePanelStateChanged,
                              weak_ptr_factory_.GetWeakPtr()));

  // If the tab gets moved to a different browser, then this object will be
  // destroyed and a new one will be created, so this subscription will be
  // on the correct window for the lifetime of this object.
  if (auto* browser_window = tab_->GetBrowserWindowInterface()) {
    activation_subscription_ = browser_window->RegisterDidBecomeActive(
        base::BindRepeating(&GlicSidePanelUi::OnBrowserWindowActivated,
                            weak_ptr_factory_.GetWeakPtr()));
    deactivation_subscription_ = browser_window->RegisterDidBecomeInactive(
        base::BindRepeating(&GlicSidePanelUi::OnBrowserWindowDeactivated,
                            weak_ptr_factory_.GetWeakPtr()));
    delegate_->OnEmbedderWindowActivationChanged(browser_window->IsActive());
  }

  glic_side_panel_coordinator->SetContentsView(CreateView(profile_));

  // Add capability to show web modal dialogs (e.g. Data Controls Dialogs for
  // enterprise users) via constrained_window APIs.
  delegate_->host().AttachModalDialogManagerDelegate(
      scoped_modal_dialog_delegate_);
  host_observation_.Observe(&delegate_->host());
  panel_state_.kind = mojom::PanelStateKind::kAttached;
}

std::unique_ptr<views::View> GlicSidePanelUi::CreateView(Profile* profile) {
  auto glic_view = std::make_unique<GlicView>(
      profile, gfx::Size(),
      panel_focus_dependent_hotkey_manager_->GetAcceleratorTargetWeakPtr());

  glic_view->SetZoomChangedCallback(base::BindRepeating(
      [](base::WeakPtr<LocalHotkeyManager::Panel> panel, bool zoom_in) {
        if (!panel) {
          return;
        }
        panel->Zoom(
            zoom_in ? mojom::ZoomAction::kZoomIn : mojom::ZoomAction::kZoomOut,
            ZoomSource::kScroll);
      },
      weak_ptr_factory_.GetWeakPtr()));

  glic_view->ConfigureLoadingPlaceholder(
      GlicLoadingPlaceholderView::Mode::kSidePanel,
      base::BindRepeating(&GlicSidePanelUi::ClosePanel,
                          weak_ptr_factory_.GetWeakPtr()),
      base::BindRepeating(&Host::OnPanelUserInteraction,
                          delegate_->host().GetWeakPtr()));
  glic_view->SetSizeChangedCallback(base::BindRepeating(
      &Host::OnPanelSizeChanged, delegate_->host().GetWeakPtr()));
  glic_view->SetShowingLoadingPlaceholder(
      delegate_->host().IsShowingNativeLoading());
  glic_view->SetWebContents(delegate_->host().active_web_contents());
  glic_view->UpdateBackgroundColor();
  glic_view_ = glic_view->GetWeakPtr();
  return glic_view;
}

GlicSidePanelUi::~GlicSidePanelUi() {
  scoped_modal_dialog_delegate_.Reset();
  if (glic_view_) {
    glic_view_->SetSizeChangedCallback({});
    glic_view_->SetWebContents(nullptr);
  }
}

Host::EmbedderDelegate* GlicSidePanelUi::GetHostEmbedderDelegate() {
  return this;
}

mojom::PanelState GlicSidePanelUi::GetPanelState() const {
  return panel_state_;
}

gfx::Size GlicSidePanelUi::GetPanelSize() {
  if (!glic_view_) {
    return {};
  }
  return glic_view_->GetContentsBounds().size();
}

void GlicSidePanelUi::Attach() {
  // The Side Panel Ui is already attached, do nothing.
}

void GlicSidePanelUi::Detach() {
  if (!tab_) {
    return;
  }
  // NOTE: `this` will be destroyed after this call.
  delegate_->Detach(*tab_);
}

bool GlicSidePanelUi::IsShowing() const {
  return GlicSidePanelCoordinator::IsShowing(tab_.get());
}

bool GlicSidePanelUi::IsShowingOrBackgrounded() const {
  return GlicSidePanelCoordinator::IsShowingOrBackgrounded(tab_.get());
}

void GlicSidePanelUi::Focus() {
  // When daisy chaining focus request is lost when opening a new tab.
  // Wait a little for things to settle.
  focus_timer_.Start(FROM_HERE, base::Milliseconds(50), this,
                     &GlicSidePanelUi::SetFocusDelayed);
}

void GlicSidePanelUi::SetFocusDelayed() {
  if (auto* web_contents = delegate_->host().active_web_contents();
      web_contents && !delegate_->host().IsShowingNativeLoading()) {
    web_contents->Focus();
  } else if (glic_view_) {
    glic_view_->RequestFocus();
  }
}

void GlicSidePanelUi::SidePanelStateChanged(
    GlicSidePanelCoordinator::State state) {
  // Showing only happens through glic entrypoint, hiding can also be triggered
  // by side panel coordinator when replacing glic with another entry.
  if (state != GlicSidePanelCoordinator::State::kShown && tab_) {
    GlicInstanceMetrics::CloseReason reason =
        state == GlicSidePanelCoordinator::State::kBackgrounded
            ? GlicInstanceMetrics::CloseReason::kTabSwitched
            : GlicInstanceMetrics::CloseReason::kExplicitlyClosed;
    instance_metrics_->OnSidePanelClosed(tab_.get(), reason);
    panel_state_.kind = mojom::PanelStateKind::kHidden;
    delegate_->UpdatePanelState();
    // A user close (close button, Esc) arrives as kClosed with
    // `pending_user_close_` set. Other kClosed events are closes Chrome makes,
    // e.g. on a conversation switch, when another side panel replaces Glic, or
    // when the Ask Gemini button toggles Glic off, and aren't reported.
    if (state == GlicSidePanelCoordinator::State::kBackgrounded ||
        pending_user_close_) {
      if (BrowserWindowInterface* window = tab_->GetBrowserWindowInterface()) {
        delegate_->OnUserLeftPanel(
            *window, /*closed_by_user=*/state !=
                         GlicSidePanelCoordinator::State::kBackgrounded);
      }
    }
    pending_user_close_ = false;
    EmbedderCloseReason close_reason =
        state == GlicSidePanelCoordinator::State::kBackgrounded
            ? EmbedderCloseReason::kBackgrounded
            : EmbedderCloseReason::kExplicitlyClosed;
    // NOTE: `this` will be destroyed after this call.
    delegate_->DidCloseFor(SidePanelEmbedderKey{*tab_}, close_reason);
  }
}

void GlicSidePanelUi::SwitchConversation(
    glic::mojom::ConversationInfoPtr info,
    mojom::WebClientHandler::SwitchConversationCallback callback) {
  // NOTE: `this` may be destroyed after this call.
  delegate_->SwitchConversation(ShowOptions::ForSidePanel(*tab_),
                                std::move(info), std::move(callback));
}

void GlicSidePanelUi::Show(const ShowOptions& options) {
  // A show cancels any close still in flight.
  pending_user_close_ = false;
  instance_metrics_->OnShowInSidePanel(tab_.get());
  auto* glic_side_panel_coordinator = GetGlicSidePanelCoordinator();
  if (!glic_side_panel_coordinator) {
    return;
  }
  delegate_->host().AttachModalDialogManagerDelegate(
      scoped_modal_dialog_delegate_);
  panel_state_.kind = mojom::PanelStateKind::kAttached;
  delegate_->UpdatePanelState();
  delegate_->host().FloatingPanelCanAttachChanged(false);
  panel_visibility_dependent_hotkey_manager_->InitializeAccelerators();
  panel_focus_dependent_hotkey_manager_->InitializeAccelerators();

  glic_side_panel_coordinator->Show(ConvertToCoordinatorShowOptions(
      options, glic_side_panel_coordinator->SupportsPeek()));
}

void GlicSidePanelUi::ShowNativeFre() {}

void GlicSidePanelUi::Close(const CloseOptions& options) {
  CloseSelectionOverlay();
  auto* glic_side_panel_coordinator = GetGlicSidePanelCoordinator();
  if (!glic_side_panel_coordinator) {
    return;
  }
  pending_user_close_ = options.user_initiated;
  // NOTE: `this` will be destroyed after this call.
  glic_side_panel_coordinator->Close(options);
}

void GlicSidePanelUi::ClosePanel() {
  // Only reached from the user closing the panel, e.g. its close button.
  Close({.user_initiated = true});
}

bool GlicSidePanelUi::ShouldRestoreFocusAfterReload() {
  return HasFocus();
}

void GlicSidePanelUi::RestoreFocusAfterReload() {
  if (glic_view_) {
    // Focus synchronously rather than posting Focus()'s 50ms delayed task.
    glic_view_->RequestFocus();
  }
}

void GlicSidePanelUi::ContentsCreated() {
  if (glic_view_) {
    glic_view_->SetShowingLoadingPlaceholder(
        delegate_->host().IsShowingNativeLoading());
    glic_view_->SetWebContents(delegate_->host().active_web_contents());
  }
  delegate_->host().AttachModalDialogManagerDelegate(
      scoped_modal_dialog_delegate_);
}

void GlicSidePanelUi::ActiveWebContentsChanged(
    content::WebContents* new_contents) {
  if (glic_view_) {
    glic_view_->SetWebContents(new_contents);
  }
  if (new_contents) {
    scoped_modal_dialog_delegate_.AddWebContents(new_contents);
  }
}

void GlicSidePanelUi::NativeLoadingStateChanged(bool is_showing) {
  if (glic_view_) {
    glic_view_->SetShowingLoadingPlaceholder(is_showing);
  }
}

std::unique_ptr<GlicUiEmbedder> GlicSidePanelUi::CreateInactiveEmbedder()
    const {
  return GlicInactiveSidePanelUi::CreateForVisibleTab(tab_, delegate_.get());
}

void GlicSidePanelUi::FocusIfOpen() {
  if (IsShowing()) {
    Focus();
  }
}

bool GlicSidePanelUi::HasFocus() {
  return glic_view_ && glic_view_->HasFocusInHierarchy();
}

bool GlicSidePanelUi::ActivateBrowser() {
  if (!tab_) {
    return false;
  }
  tab_->GetContents()->Focus();
  return true;
}

void GlicSidePanelUi::Zoom(mojom::ZoomAction zoom_action, ZoomSource source) {
  delegate_->host().Zoom(zoom_action, source);
}

bool GlicSidePanelUi::Print() {
  base::RecordAction(base::UserMetricsAction("Glic.PrintHotKey.SidePanel"));
#if BUILDFLAG(ENABLE_PRINTING)
  return base::FeatureList::IsEnabled(features::kGlicKeyboardPrint) &&
         delegate_->host().Print();
#else
  return false;
#endif  // BUILDFLAG(ENABLE_PRINTING)
}

bool GlicSidePanelUi::Find() {
  base::RecordAction(base::UserMetricsAction("Glic.FindHotKey.SidePanel"));
  return false;
}

bool GlicSidePanelUi::HasSelectionOverlay() {
  if (!tab_ || !tab_->IsActivated()) {
    return false;
  }
  auto* selection_overlay_controller =
      SelectionOverlayController::FromTabWebContents(tab_->GetContents());
  return selection_overlay_controller->state() ==
         SelectionOverlayController::State::kOverlay;
}

void GlicSidePanelUi::CloseSelectionOverlay() {
  if (!tab_ || !tab_->IsActivated()) {
    return;
  }
  auto* selection_overlay_controller =
      SelectionOverlayController::FromTabWebContents(tab_->GetContents());
  if (!selection_overlay_controller) {
    return;
  }
  selection_overlay_controller->Close();
}

base::WeakPtr<views::View> GlicSidePanelUi::GetView() {
  return glic_view_;
}

// web_modal::WebContentsModalDialogManagerDelegate
web_modal::WebContentsModalDialogHost*
GlicSidePanelUi::GetWebContentsModalDialogHost(
    content::WebContents* web_contents) {
  if (auto* bwi = GetBrowserWindowInterface()) {
    return bwi->GetWebContentsModalDialogHostForWindow();
  }
  return nullptr;
}

void GlicSidePanelUi::OnBrowserWindowActivated(BrowserWindowInterface* bwi) {
  delegate_->OnEmbedderWindowActivationChanged(true);
}

void GlicSidePanelUi::OnBrowserWindowDeactivated(BrowserWindowInterface* bwi) {
  focus_timer_.Stop();
  delegate_->OnEmbedderWindowActivationChanged(false);
}

GlicSidePanelCoordinator* GlicSidePanelUi::GetGlicSidePanelCoordinator() const {
  return GlicSidePanelCoordinator::GetForTab(tab_.get());
}

std::string GlicSidePanelUi::DescribeForTesting() {
  return base::StrCat({"SidePanelUi for tab ",
                       base::NumberToString(tab_->GetHandle().raw_value())});
}

BrowserWindowInterface* GlicSidePanelUi::GetBrowserWindowInterface() {
  return tab_ ? tab_->GetBrowserWindowInterface() : nullptr;
}

}  // namespace glic
