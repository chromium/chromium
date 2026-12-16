// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_overlay_contents_manager.h"

#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "build/build_config.h"
#include "chrome/browser/glic/common/glic_navigation.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_assistant_switcher.h"
#include "chrome/browser/glic/host/glic_overlay_ui.h"
#include "chrome/browser/glic/host/glic_panel_interaction_util.h"
#include "chrome/browser/glic/host/glic_theme_util.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/prefs/prefs_tab_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "ui/views/controls/webview/web_contents_set_background_color.h"
#endif

namespace glic {

namespace {

content::WebContents::CreateParams MakeOverlayCreateParams(
    Profile* profile,
    bool initially_hidden) {
  auto params = content::WebContents::CreateParams(
      profile, content::SiteInstance::CreateForURL(
                   profile, GURL(chrome::kChromeUIGlicURL)));
  params.initially_hidden = initially_hidden;
  return params;
}

}  // namespace

GlicOverlayContentsManager::GlicOverlayContentsManager(
    Profile* profile,
    Delegate* delegate,
    ObservableValueView<std::optional<GuestError>>& blocking_error,
    ObservableValueView<GuestStatus>& guest_status)
    : profile_(profile),
      delegate_(CHECK_DEREF(delegate)),
      blocking_error_(blocking_error.Observe(
          this,
          &GlicOverlayContentsManager::UpdateOverlayState)),
      guest_status_(guest_status.Observe(
          this,
          &GlicOverlayContentsManager::UpdateOverlayState)) {}

GlicOverlayContentsManager::~GlicOverlayContentsManager() {
  Observe(nullptr);
}

// static
bool GlicOverlayContentsManager::ShouldDisableLoadingOverlay(
    Profile* profile,
    bool guest_main_page_loaded) {
  if (!GetGlicProviderSpec(profile).SupportsSsr()) {
    return false;
  }
  if (features::kGlicShowLoaderUntilMainPageOnload.Get()) {
    return guest_main_page_loaded;
  }
  return true;
}

content::WebContents* GlicOverlayContentsManager::EnsureWebContents() {
  if (web_contents_) {
    return web_contents_.get();
  }
  // The overlay is only created when Glic is visible (kShowingOverlay), so it
  // is never created hidden.
  web_contents_ = content::WebContents::Create(
      MakeOverlayCreateParams(profile_, /*initially_hidden=*/false));
  CHECK(web_contents_);

  SetProfileColorProviderSource(profile_, web_contents_.get());

  SkColor glic_bg_color =
      GetGlicBackgroundColor(profile_, web_contents_->GetColorProvider());
  web_contents_->SetPageBaseBackgroundColor(glic_bg_color);
#if !BUILDFLAG(IS_ANDROID)
  views::WebContentsSetBackgroundColor::CreateForWebContentsWithColor(
      web_contents_.get(), glic_bg_color);
#endif
  if (web_contents_->GetRenderWidgetHostView()) {
    web_contents_->GetRenderWidgetHostView()->SetBackgroundColor(glic_bg_color);
  }

  Observe(web_contents_.get());
  PrefsTabHelper::CreateForWebContents(web_contents_.get());
  CreateGlicOverlayData(web_contents_.get());
  web_contents_->SetSupportsDraggableRegions(true);

  // Load the overlay WebUI.
  web_contents_->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(
          GURL{chrome::kChromeUIGlicOverlayURL}));
  return web_contents_.get();
}

void GlicOverlayContentsManager::DestroyWebContents() {
  if (web_contents_) {
    Observe(nullptr);
    web_contents_.reset();
  }
}

content::WebContents* GlicOverlayContentsManager::web_contents() const {
  return web_contents_.get();
}

bool GlicOverlayContentsManager::IsCrashed() const {
  return web_contents_ && web_contents_->IsCrashed();
}

GlicOverlayUI* GlicOverlayContentsManager::GetOverlayUI() const {
  if (!web_contents_) {
    return nullptr;
  }
  content::WebUI* web_ui = web_contents_->GetWebUI();
  return web_ui && web_ui->GetController()
             ? web_ui->GetController()->GetAs<GlicOverlayUI>()
             : nullptr;
}

void GlicOverlayContentsManager::ObservePanelState(
    ObservableValueView<mojom::PanelState>& panel_state) {
  panel_state_.emplace(panel_state.Observe(
      this, &GlicOverlayContentsManager::UpdateOverlayState));
  UpdateOverlayState();
}

// static
mojom::OverlayStatePtr GlicOverlayContentsManager::DetermineOverlayState(
    std::optional<mojom::ErrorPanelType> error_type,
    GuestState guest_state,
    std::optional<mojom::PanelStateKind> panel_state_kind,
    Profile* profile,
    bool guest_main_page_loaded) {
  // Input 1: Active error state. An error panel always takes precedence.
  if (error_type.has_value()) {
    return mojom::OverlayState::NewError(*error_type);
  }

  // Input 2: Guest presentation. When the guest is ready, or displaying a
  // login, security interstitial, or in-page error page, or when the loading
  // overlay is disabled, the guest WebContents is shown and no overlay is
  // needed.
  if (guest_state != GuestState::kLoading ||
      ShouldDisableLoadingOverlay(profile, guest_main_page_loaded)) {
    return nullptr;
  }

  // Input 3: Panel state. When loading, detached panels show a floating
  // skeleton; otherwise (attached to side panel or warming in background),
  // show side panel.
  mojom::LoadingStyle loading_style =
      (panel_state_kind == mojom::PanelStateKind::kDetached)
          ? mojom::LoadingStyle::kFloating
          : mojom::LoadingStyle::kSidePanel;
  return mojom::OverlayState::NewLoading(loading_style);
}

std::optional<mojom::ErrorPanelType>
GlicOverlayContentsManager::effective_error_type() const {
  if (blocking_error_->has_value()) {
    return (*blocking_error_)->panel_type;
  }
  if (guest_status_->error.has_value()) {
    return guest_status_->error->panel_type;
  }
  return std::nullopt;
}

mojom::OverlayStatePtr GlicOverlayContentsManager::DetermineOverlayState() {
  std::optional<mojom::PanelStateKind> panel_state_kind;
  if (panel_state_) {
    panel_state_kind = (*panel_state_)->kind;
  }
  return DetermineOverlayState(effective_error_type(), guest_status_->state,
                               panel_state_kind, profile_,
                               guest_status_->main_page_loaded);
}

void GlicOverlayContentsManager::UpdateOverlayState() {
  auto* overlay_ui = GetOverlayUI();
  if (!overlay_ui) {
    return;
  }
  mojom::OverlayStatePtr state = DetermineOverlayState();
  if (state) {
    overlay_ui->SetOverlayState(std::move(state));
  }
}

void GlicOverlayContentsManager::SetVisibility(content::Visibility visibility) {
  // The overlay WebContents is created on demand when needed and destroyed when
  // not in use. Visibility is applied once created.
  if (web_contents_) {
    web_contents_->UpdateWebContentsVisibility(visibility);
  }
}

void GlicOverlayContentsManager::RenderFrameCreated(
    content::RenderFrameHost* render_frame_host) {
  if (render_frame_host->GetParentOrOuterDocument() ||
      !render_frame_host->GetView() || !web_contents_) {
    return;
  }
  render_frame_host->GetView()->SetBackgroundColor(
      GetGlicBackgroundColor(profile_, web_contents_->GetColorProvider()));
}

void GlicOverlayContentsManager::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted()) {
    return;
  }
  auto* overlay_ui = GetOverlayUI();
  if (!overlay_ui) {
    return;
  }
  overlay_ui->SetPageHandler(this);
  UpdateOverlayState();
}

void GlicOverlayContentsManager::PrimaryMainFrameWasResized(
    bool width_changed) {
  if (guest_status_->state != GuestState::kLoading || !web_contents_ ||
      !web_contents_->GetRenderWidgetHostView()) {
    return;
  }
  gfx::Size size =
      web_contents_->GetRenderWidgetHostView()->GetVisibleViewportSize();
  if (size.IsEmpty()) {
    return;
  }
  delegate_->OnOverlayResized(size);
}

void GlicOverlayContentsManager::DidGetUserInteraction(
    const blink::WebInputEvent& event) {
  if (IsDirectPanelInteractionEvent(event)) {
    delegate_->OnOverlayUserInteraction();
  }
}

void GlicOverlayContentsManager::OnRetryClicked() {
  base::RecordAction(base::UserMetricsAction("Glic.Overlay.RetryClicked"));
  delegate_->OnOverlayRetryClicked();
}

void GlicOverlayContentsManager::OnSignInClicked() {
  base::RecordAction(base::UserMetricsAction("Glic.Overlay.SignInClicked"));
  delegate_->OnOverlaySignInClicked();
}

void GlicOverlayContentsManager::OnProfilePickerClicked() {
  base::RecordAction(
      base::UserMetricsAction("Glic.Overlay.ProfilePickerClicked"));
  GlicProfileManager::GetInstance()->ShowProfilePicker();
}

void GlicOverlayContentsManager::OpenUrlAndClosePanel(const GURL& url) {
  auto params = std::make_unique<NavigateParams>(
      profile_, url, ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  params->disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  glic::NavigateAsync(std::move(params), base::DoNothing());
  OnClosePanelClicked();
}

void GlicOverlayContentsManager::OnIneligibleAccountHelpClicked() {
  base::RecordAction(
      base::UserMetricsAction("Glic.Overlay.IneligibleAccountHelpClicked"));
  OpenUrlAndClosePanel(GURL(features::kGlicIneligibleAccountHelpUrl.Get()));
}

void GlicOverlayContentsManager::OnLocationMismatchHelpClicked() {
  base::RecordAction(
      base::UserMetricsAction("Glic.Overlay.LocationMismatchHelpClicked"));
  OpenUrlAndClosePanel(GURL(features::kGlicLocationMismatchHelpUrl.Get()));
}

void GlicOverlayContentsManager::OnDisabledByAdminCloseClicked() {
  OnClosePanelClicked();
}

void GlicOverlayContentsManager::OnDisabledByAdminLinkClicked() {
  OpenUrlAndClosePanel(GURL(features::kGlicCaaLinkUrl.Get()));
  base::RecordAction(
      base::UserMetricsAction("Glic.DisabledByAdminPanelLinkClicked"));
}

void GlicOverlayContentsManager::OnClosePanelClicked() {
  delegate_->OnOverlayClosePanelClicked();
}

void GlicOverlayContentsManager::OnShowErrorClicked() {
  if (effective_error_type() != mojom::ErrorPanelType::kError ||
      !GlicOverlayUI::IsShowErrorAllowed(profile_)) {
    return;
  }
  delegate_->OnOverlayShowErrorClicked();
}

void GlicOverlayContentsManager::OnRelaunchClicked() {
  MaybeRelaunchForProviderChange(profile_);
}

void GlicOverlayContentsManager::OnProviderSwitchNoticeContinueClicked() {
  delegate_->OnOverlayProviderSwitchNoticeContinueClicked();
}

void GlicOverlayContentsManager::OnAssistantChoiceAcceptClicked() {
  if (effective_error_type() != mojom::ErrorPanelType::kAssistantChoice) {
    return;
  }
  delegate_->OnOverlayAssistantChoiceAcceptClicked();
}

void GlicOverlayContentsManager::OnAssistantChoiceDeclineClicked() {
  if (effective_error_type() != mojom::ErrorPanelType::kAssistantChoice) {
    return;
  }
  delegate_->OnOverlayAssistantChoiceDeclineClicked();
}

}  // namespace glic
