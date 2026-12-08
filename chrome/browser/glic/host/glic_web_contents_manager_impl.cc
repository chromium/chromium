// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_web_contents_manager_impl.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/json/string_escape.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/glic/common/glic_navigation.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_net_log.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/glic_assistant_switcher.h"
#include "chrome/browser/glic/host/glic_overlay_ui.h"
#include "chrome/browser/glic/host/glic_pwc_permission_delegate.h"
#include "chrome/browser/glic/host/glic_pwc_policy_delegate.h"
#include "chrome/browser/glic/host/glic_theme_util.h"
#include "chrome/browser/glic/host/glic_web_client_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/guest_source.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/guest_util_internal.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_perf_traits_tracker.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/prefs/prefs_tab_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "net/base/net_errors.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/size.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/widget/scoped_modal_dialog_manager_delegate.h"
#include "ui/views/controls/webview/web_contents_set_background_color.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/actor/android/background_tabs/offscreen_rendering_manager_android.h"
#include "ui/android/view_android.h"
#include "ui/gfx/geometry/size_conversions.h"
#endif

namespace glic {

namespace {
constexpr base::TimeDelta kHibernateDisconnectedClientDelay = base::Seconds(20);

content::WebContents::CreateParams MakeOverlayCreateParams(
    Profile* profile,
    bool initially_hidden) {
  auto params = content::WebContents::CreateParams(
      profile, content::SiteInstance::CreateForURL(
                   profile, GURL(chrome::kChromeUIGlicURL)));
  params.initially_hidden = initially_hidden;
  return params;
}

std::u16string GetBootstrapScript() {
  static constexpr char kBootstrapScriptTemplate[] = R"js(
(function() {
window.__glic_bootstrap_active = true;
const source = $1;
const ping = () => {
  if (!window.__glic_bootstrap_active) return;
  try {
    window.dispatchEvent(new MessageEvent('message', {
      data: { type: 'glic-bootstrap', glicApiSource: source },
      origin: 'chrome://glic',
      source: window
    }));
  } catch (e) {
    console.error('[GlicNoWebview Bootstrap Error]', e);
  }
  if (!window.__glic_bootstrap_active) return;
  setTimeout(ping, 50);
};

document.addEventListener('DOMContentLoaded', ping, { once: true });
document.addEventListener('readystatechange', ping);

ping();
})();
)js";

  std::string guest_source = GetGuestAPISource();
  std::string escaped_source = base::GetQuotedJSONString(guest_source);
  std::string js = base::ReplaceStringPlaceholders(
      kBootstrapScriptTemplate, {std::move(escaped_source)}, nullptr);
  return base::UTF8ToUTF16(js);
}

// The relaunch panel variant for `pending_change`. `prior_user` is whether
// the user had already used the latched provider.
mojom::ErrorPanelType ErrorForPendingProviderChange(
    GlicProviderChange pending_change,
    bool prior_user) {
  switch (pending_change) {
    case GlicProviderChange::kGeminiToGeic:
      return prior_user
                 ? mojom::ErrorPanelType::
                       kPendingProviderChangeGeminiToGeicPriorUser
                 : mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeic;
    case GlicProviderChange::kGeicToGemini:
      return mojom::ErrorPanelType::kPendingProviderChangeGeicToGemini;
    case GlicProviderChange::kGeicToOtherGeic:
      return mojom::ErrorPanelType::kPendingProviderChangeGeicToOtherGeic;
    case GlicProviderChange::kNone:
      NOTREACHED();
  }
}

// The provider switch notice variant for `notice`, or nullopt if there's none.
std::optional<mojom::ErrorPanelType> ErrorForProviderSwitchNotice(
    GlicProviderChange notice) {
  switch (notice) {
    case GlicProviderChange::kGeminiToGeic:
      return mojom::ErrorPanelType::kProviderSwitchNoticeGeminiToGeic;
    case GlicProviderChange::kGeicToGemini:
      return mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini;
    case GlicProviderChange::kGeicToOtherGeic:
      return mojom::ErrorPanelType::kProviderSwitchNoticeGeicToOtherGeic;
    case GlicProviderChange::kNone:
      return std::nullopt;
  }
}

std::optional<mojom::ErrorPanelType> ErrorForProfileReadyState(
    mojom::ProfileReadyState ready_state) {
  switch (ready_state) {
    case mojom::ProfileReadyState::kReady:
      return std::nullopt;
    case mojom::ProfileReadyState::kSignInRequired:
      return mojom::ErrorPanelType::kSignIn;
    case mojom::ProfileReadyState::kIneligibleAccount:
      return mojom::ErrorPanelType::kIneligibleAccount;
    case mojom::ProfileReadyState::kLocationMismatch:
      return mojom::ErrorPanelType::kLocationMismatch;
    case mojom::ProfileReadyState::kDisabledByAdmin:
      return mojom::ErrorPanelType::kDisabledByAdmin;
    case mojom::ProfileReadyState::kIneligible:
    case mojom::ProfileReadyState::kUnknownError:
      return mojom::ErrorPanelType::kUnavailable;
  }
}

// Mirrors the webview client's mapping of ProfileReadyState to
// ClientLoadErrorReason. Only called when ErrorForProfileReadyState() returns
// an error.
ClientLoadErrorReason ReasonForProfileReadyState(
    mojom::ProfileReadyState ready_state) {
  switch (ready_state) {
    case mojom::ProfileReadyState::kReady:
      NOTREACHED();
    case mojom::ProfileReadyState::kSignInRequired:
      return ClientLoadErrorReason::kSignIn;
    case mojom::ProfileReadyState::kIneligibleAccount:
      return ClientLoadErrorReason::kIneligibleAccount;
    case mojom::ProfileReadyState::kLocationMismatch:
      return ClientLoadErrorReason::kLocationMismatch;
    case mojom::ProfileReadyState::kDisabledByAdmin:
      return ClientLoadErrorReason::kDisabledByAdmin;
    case mojom::ProfileReadyState::kIneligible:
    case mojom::ProfileReadyState::kUnknownError:
      return ClientLoadErrorReason::kUnavailable;
  }
}

// A transient error is only displayed if the guest is not ready. A
// non-transient error is displayed regardless.
bool IsTransientError(mojom::ErrorPanelType error_type) {
  switch (error_type) {
    case mojom::ErrorPanelType::kOffline:
    case mojom::ErrorPanelType::kError:
    case mojom::ErrorPanelType::kUnavailable:
      return true;
    case mojom::ErrorPanelType::kIneligibleAccount:
    case mojom::ErrorPanelType::kDisabledByAdmin:
    case mojom::ErrorPanelType::kDisabledByAdminWithLink:
    case mojom::ErrorPanelType::kSignIn:
    case mojom::ErrorPanelType::kLocationMismatch:
    case mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeic:
    case mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser:
    case mojom::ErrorPanelType::kPendingProviderChangeGeicToGemini:
    case mojom::ErrorPanelType::kPendingProviderChangeGeicToOtherGeic:
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeminiToGeic:
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini:
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeicToOtherGeic:
      return false;
  }
}

const char* ErrorPanelTypeToHistogramSuffix(mojom::ErrorPanelType error_type) {
  switch (error_type) {
    case mojom::ErrorPanelType::kOffline:
      return "Offline";
    case mojom::ErrorPanelType::kError:
      return "Error";
    case mojom::ErrorPanelType::kUnavailable:
      return "Unavailable";
    case mojom::ErrorPanelType::kIneligibleAccount:
      return "IneligibleAccount";
    case mojom::ErrorPanelType::kDisabledByAdmin:
    case mojom::ErrorPanelType::kDisabledByAdminWithLink:
      return "DisabledByAdmin";
    case mojom::ErrorPanelType::kSignIn:
      return "SignIn";
    case mojom::ErrorPanelType::kLocationMismatch:
      return "LocationMismatch";
    case mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeic:
    case mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser:
    case mojom::ErrorPanelType::kPendingProviderChangeGeicToGemini:
    case mojom::ErrorPanelType::kPendingProviderChangeGeicToOtherGeic:
      return "PendingProviderChange";
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeminiToGeic:
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini:
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeicToOtherGeic:
      return "ProviderSwitchNotice";
  }
}

bool ShouldDisableLoadingOverlay(Profile* profile,
                                 bool guest_main_page_loaded) {
  if (!GetGlicProviderSpec(profile).SupportsSsr()) {
    return false;
  }
  if (features::kGlicShowLoaderUntilMainPageOnload.Get()) {
    return guest_main_page_loaded;
  }
  return true;
}

}  // namespace

class GlicWebContentsManagerImpl::Metrics {
 public:
  explicit Metrics(Profile* profile) : metric_reporter_(profile) {}

  void Update(DisplayState state,
              std::optional<mojom::ErrorPanelType> error_type) {
    const bool is_overlay_or_loading =
        state == DisplayState::kShowingOverlay ||
        state == DisplayState::kShowingNativeLoading;
    const bool is_loading = is_overlay_or_loading && !error_type.has_value();
    const std::optional<mojom::ErrorPanelType> visible_error =
        is_overlay_or_loading ? error_type : std::nullopt;

    // 1. Total overlay/placeholder duration (spans loading <-> error).
    if (is_overlay_or_loading) {
      if (!total_overlay_timer_) {
        total_overlay_timer_.emplace();
      }
    } else if (total_overlay_timer_) {
      metric_reporter_.RecordCustomTimes(
          "Overlay.DisplayDuration", total_overlay_timer_->Elapsed(),
          base::Milliseconds(1), base::Seconds(60), 50);
      total_overlay_timer_.reset();
    }

    // 2. Loading duration.
    if (is_loading) {
      if (!loading_timer_) {
        loading_timer_.emplace();
      }
    } else if (loading_timer_) {
      const char* histogram =
          state == DisplayState::kShowingGuest
              ? "Overlay.DisplayDuration.LoadingAndCompleted"
              : "Overlay.DisplayDuration.Loading";
      metric_reporter_.RecordCustomTimes(histogram, loading_timer_->Elapsed(),
                                         base::Milliseconds(1),
                                         base::Seconds(60), 50);
      loading_timer_.reset();
    }

    // 3. Error duration (also handles changing from one ErrorPanelType to
    // another).
    if (visible_error != active_error_type_) {
      if (active_error_type_ && error_timer_) {
        metric_reporter_.RecordLongTimes(
            base::StrCat(
                {"Overlay.DisplayDuration.",
                 ErrorPanelTypeToHistogramSuffix(*active_error_type_)}),
            error_timer_->Elapsed());
      }
      active_error_type_ = visible_error;
      if (active_error_type_) {
        error_timer_.emplace();
      } else {
        error_timer_.reset();
      }
    }
  }

 private:
  GlicMetricReporter metric_reporter_;
  std::optional<base::ElapsedTimer> total_overlay_timer_;
  std::optional<base::ElapsedTimer> loading_timer_;
  std::optional<base::ElapsedTimer> error_timer_;
  std::optional<mojom::ErrorPanelType> active_error_type_;
};

///////////////////////////////////////////////////////////////////////////////
// GlicWebContentsManagerImpl::OverlayContentsManager:

GlicWebContentsManagerImpl::OverlayContentsManager::OverlayContentsManager(
    Profile* profile,
    GlicWebContentsManagerImpl* owner,
    ObservableValueView<std::optional<mojom::ErrorPanelType>>& error_type,
    ObservableValueView<GuestState>& guest_state,
    ObservableValueView<bool>& guest_main_page_loaded)
    : profile_(profile),
      owner_(owner),
      error_type_(
          error_type.Observe(this,
                             &OverlayContentsManager::UpdateOverlayState)),
      guest_state_(
          guest_state.Observe(this,
                              &OverlayContentsManager::UpdateOverlayState)),
      guest_main_page_loaded_(guest_main_page_loaded.Observe(
          this,
          &OverlayContentsManager::UpdateOverlayState)) {}

GlicWebContentsManagerImpl::OverlayContentsManager::~OverlayContentsManager() {
  Observe(nullptr);
}

content::WebContents*
GlicWebContentsManagerImpl::OverlayContentsManager::EnsureWebContents() {
  if (web_contents_) {
    return web_contents_.get();
  }
  // The overlay is only created when Glic is visible (kShowingOverlay), so it
  // is never created hidden regardless of `initially_hidden`.
  web_contents_ = content::WebContents::Create(
      MakeOverlayCreateParams(profile_, /*initially_hidden=*/false));
  CHECK(web_contents_);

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

void GlicWebContentsManagerImpl::OverlayContentsManager::DestroyWebContents() {
  if (web_contents_) {
    Observe(nullptr);
    web_contents_.reset();
  }
}

content::WebContents*
GlicWebContentsManagerImpl::OverlayContentsManager::web_contents() const {
  return web_contents_.get();
}

bool GlicWebContentsManagerImpl::OverlayContentsManager::IsCrashed() const {
  return web_contents_ && web_contents_->IsCrashed();
}

GlicOverlayUI*
GlicWebContentsManagerImpl::OverlayContentsManager::GetOverlayUI() const {
  if (!web_contents_) {
    return nullptr;
  }
  content::WebUI* web_ui = web_contents_->GetWebUI();
  return web_ui && web_ui->GetController()
             ? web_ui->GetController()->GetAs<GlicOverlayUI>()
             : nullptr;
}

void GlicWebContentsManagerImpl::OverlayContentsManager::ObservePanelState(
    ObservableValueView<mojom::PanelState>& panel_state) {
  panel_state_.emplace(
      panel_state.Observe(this, &OverlayContentsManager::UpdateOverlayState));
  UpdateOverlayState();
}

mojom::OverlayStatePtr
GlicWebContentsManagerImpl::OverlayContentsManager::DetermineOverlayState(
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

mojom::OverlayStatePtr
GlicWebContentsManagerImpl::OverlayContentsManager::DetermineOverlayState() {
  std::optional<mojom::PanelStateKind> panel_state_kind;
  if (panel_state_) {
    panel_state_kind = (*panel_state_)->kind;
  }
  return DetermineOverlayState(*error_type_, *guest_state_, panel_state_kind,
                               profile_, *guest_main_page_loaded_);
}

void GlicWebContentsManagerImpl::OverlayContentsManager::UpdateOverlayState() {
  auto* overlay_ui = GetOverlayUI();
  if (!overlay_ui) {
    return;
  }
  mojom::OverlayStatePtr state = DetermineOverlayState();
  if (state) {
    overlay_ui->SetOverlayState(std::move(state));
  }
}

void GlicWebContentsManagerImpl::OverlayContentsManager::SetVisibility(
    content::Visibility visibility) {
  // The overlay WebContents is created on demand when needed and destroyed when
  // not in use. Visibility is applied once created.
  if (web_contents_) {
    web_contents_->UpdateWebContentsVisibility(visibility);
  }
}

bool GlicWebContentsManagerImpl::OverlayContentsManager::ShouldReloadOnShow()
    const {
  if (IsCrashed()) {
    return true;
  }
  return error_type_->has_value() && IsTransientError(error_type_->value());
}

void GlicWebContentsManagerImpl::OverlayContentsManager::RenderFrameCreated(
    content::RenderFrameHost* render_frame_host) {
  if (render_frame_host->GetParentOrOuterDocument() ||
      !render_frame_host->GetView() || !web_contents_) {
    return;
  }
  render_frame_host->GetView()->SetBackgroundColor(
      GetGlicBackgroundColor(profile_, web_contents_->GetColorProvider()));
}

void GlicWebContentsManagerImpl::OverlayContentsManager::DidFinishNavigation(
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

void GlicWebContentsManagerImpl::OverlayContentsManager::
    PrimaryMainFrameWasResized(bool width_changed) {
  if (guest_state_ != GuestState::kLoading || !web_contents_ ||
      !web_contents_->GetRenderWidgetHostView()) {
    return;
  }
  gfx::Size size =
      web_contents_->GetRenderWidgetHostView()->GetVisibleViewportSize();
  if (size.IsEmpty()) {
    return;
  }
  owner_->cached_overlay_size_ = size;
  owner_->ApplySizeToGuest();
}

void GlicWebContentsManagerImpl::OverlayContentsManager::DidGetUserInteraction(
    const blink::WebInputEvent& event) {
  if (owner_->host_ && IsDirectPanelInteractionEvent(event)) {
    owner_->host_->OnPanelUserInteraction();
  }
}

void GlicWebContentsManagerImpl::OverlayContentsManager::OnRetryClicked() {
  base::RecordAction(base::UserMetricsAction("Glic.Overlay.RetryClicked"));
  if (owner_->host_) {
    // Asynchronously request reload on the host so that Mojo message dispatch
    // and caller promises complete before this manager is destroyed.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&Host::Reload, owner_->host_->GetWeakPtr()));
  }
}

void GlicWebContentsManagerImpl::OverlayContentsManager::OnSignInClicked() {
  base::RecordAction(base::UserMetricsAction("Glic.Overlay.SignInClicked"));
  StartGlicSignIn(
      profile_, web_contents_ ? web_contents_.get() : owner_->guest_contents(),
      base::BindOnce(
          [](base::WeakPtr<GlicWebContentsManagerImpl> self,
             base::WeakPtr<Host> host) {
            if (self) {
              if (self->error_type_.get() == mojom::ErrorPanelType::kSignIn) {
                self->ClearErrorState();
                self->LoadGuest();
              }
            } else if (host) {
              if (!host->IsAwake()) {
                host->Awaken();
              } else if (host->client_load_error_reason() ==
                         ClientLoadErrorReason::kSignIn) {
                host->Reload();
              }
            }
          },
          owner_->weak_ptr_factory_.GetWeakPtr(),
          owner_->host_ ? owner_->host_->GetWeakPtr() : nullptr));
}

void GlicWebContentsManagerImpl::OverlayContentsManager::
    OnProfilePickerClicked() {
  base::RecordAction(
      base::UserMetricsAction("Glic.Overlay.ProfilePickerClicked"));
  GlicProfileManager::GetInstance()->ShowProfilePicker();
}

void GlicWebContentsManagerImpl::OverlayContentsManager::OpenUrlAndClosePanel(
    const GURL& url) {
  auto params = std::make_unique<NavigateParams>(
      profile_, url, ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  params->disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  glic::NavigateAsync(std::move(params), base::DoNothing());
  OnClosePanelClicked();
}

void GlicWebContentsManagerImpl::OverlayContentsManager::
    OnIneligibleAccountHelpClicked() {
  base::RecordAction(
      base::UserMetricsAction("Glic.Overlay.IneligibleAccountHelpClicked"));
  OpenUrlAndClosePanel(GURL(features::kGlicIneligibleAccountHelpUrl.Get()));
}

void GlicWebContentsManagerImpl::OverlayContentsManager::
    OnLocationMismatchHelpClicked() {
  base::RecordAction(
      base::UserMetricsAction("Glic.Overlay.LocationMismatchHelpClicked"));
  OpenUrlAndClosePanel(GURL(features::kGlicLocationMismatchHelpUrl.Get()));
}

void GlicWebContentsManagerImpl::OverlayContentsManager::
    OnDisabledByAdminCloseClicked() {
  OnClosePanelClicked();
}

void GlicWebContentsManagerImpl::OverlayContentsManager::
    OnDisabledByAdminLinkClicked() {
  OpenUrlAndClosePanel(GURL(features::kGlicCaaLinkUrl.Get()));
  base::RecordAction(
      base::UserMetricsAction("Glic.DisabledByAdminPanelLinkClicked"));
}

void GlicWebContentsManagerImpl::OverlayContentsManager::OnClosePanelClicked() {
  if (owner_->host_) {
    owner_->host_->ClosePanel();
  }
}

void GlicWebContentsManagerImpl::OverlayContentsManager::OnShowErrorClicked() {
  if (error_type_ != mojom::ErrorPanelType::kError ||
      !GlicOverlayUI::IsShowErrorAllowed(profile_) ||
      !owner_->guest_contents() || owner_->guest_contents()->IsCrashed()) {
    return;
  }
  owner_->StopGuestBootstrap();
  owner_->ShowGuestDirectly(GuestState::kGuestError);
}

void GlicWebContentsManagerImpl::OverlayContentsManager::OnRelaunchClicked() {
  MaybeRelaunchForProviderChange(profile_);
}

void GlicWebContentsManagerImpl::OverlayContentsManager::
    OnProviderSwitchNoticeContinueClicked() {
  if (!owner_->host_ ||
      owner_->host_->provider_switch_notice() == GlicProviderChange::kNone) {
    return;
  }
  owner_->host_->AcknowledgeProviderSwitchNotice();
  // The profile's ready state hasn't changed. Re-decide what to show now that
  // the notice is gone: a profile error if there is one, else the client.
  owner_->UpdateForProfileReadyState(/*is_initial=*/true);
}

GlicWebContentsManagerImpl::GlicWebContentsManagerImpl(Profile* profile,
                                                       GlicEnabling* enabling,
                                                       bool initially_hidden)
    : profile_(profile),
      enabling_(enabling),
      metrics_(std::make_unique<Metrics>(profile)),
      guest_state_{GuestState::kLoading},
      error_type_subscription_(error_type_.AddObserver(
          this,
          &GlicWebContentsManagerImpl::UpdateDisplayState)),
      overlay_manager_(profile,
                       this,
                       error_type_,
                       guest_state_,
                       guest_main_page_loaded_),
      privileged_guest_contents_(pwc::PrivilegedWebContents::Create(
          pwc::PrivilegedComponent::kGlic,
          profile,
          std::make_unique<GlicPwcPolicyDelegate>(profile),
          {.initially_hidden = initially_hidden})),
      zoom_controller_(
          privileged_guest_contents_.get(),
          profile ? profile->GetPrefs() : nullptr,
          base::BindRepeating(&GlicWebContentsManagerImpl::OnZoomLevelChange,
                              base::Unretained(this))) {
  CHECK(enabling_);
  CHECK(privileged_guest_contents_);
  privileged_guest_contents_->SetPermissionDelegate(
      std::make_unique<GlicPwcPermissionDelegate>(profile));
  content::WebContents* guest = guest_contents();
  CHECK(guest);

  SkColor glic_bg_color =
      GetGlicBackgroundColor(profile, guest->GetColorProvider());
  guest->SetPageBaseBackgroundColor(glic_bg_color);
#if !BUILDFLAG(IS_ANDROID)
  views::WebContentsSetBackgroundColor::CreateForWebContentsWithColor(
      guest, glic_bg_color);
#endif
  if (guest->GetRenderWidgetHostView()) {
    guest->GetRenderWidgetHostView()->SetBackgroundColor(glic_bg_color);
  }

  PrepareGlicGuestWebContents(*guest, *this);
  web_client_manager_.AttachGuestContents(guest);
  web_client_manager_.SetDelegate(this);

  profile_ready_subscription_ =
      enabling_->RegisterProfileReadyStateChanged(base::BindRepeating(
          &GlicWebContentsManagerImpl::OnProfileReadyStateChanged,
          base::Unretained(this)));
  // Reload after GEiC sign-in completes if this instance is on the sign-in
  // panel, or is still loading (with no non-transient panel such as a
  // provider change prompt) and hasn't navigated to `GetGuestURL()` yet.
  sign_in_completed_subscription_ = RegisterGlicSignInCompletedCallback(
      profile_,
      base::BindRepeating(
          [](GlicWebContentsManagerImpl* self) {
            if (self->error_type_.get() == mojom::ErrorPanelType::kSignIn ||
                (!self->HasNonTransientError() &&
                 self->guest_state_.get() == GuestState::kLoading &&
                 self->guest_contents() &&
                 self->guest_contents()->GetVisibleURL() !=
                     GetGuestURL(self->profile_))) {
              self->ClearErrorState();
              self->LoadGuest();
            }
          },
          base::Unretained(this)));

  UpdateForProfileReadyState(/*is_initial=*/true);
}

GlicWebContentsManagerImpl::~GlicWebContentsManagerImpl() {
#if BUILDFLAG(IS_ANDROID)
  if (guest_contents() &&
      base::FeatureList::IsEnabled(features::kGlicAndroidOffscreenRendering)) {
    actor::StopOffscreenRenderingForWebContents(guest_contents());
  }
#endif
}

content::WebContents* GlicWebContentsManagerImpl::guest_contents() const {
  return privileged_guest_contents_ ? privileged_guest_contents_->web_contents()
                                    : nullptr;
}

content::WebContents* GlicWebContentsManagerImpl::overlay_contents() const {
  return overlay_manager_.web_contents();
}

mojom::GlicOverlayPageHandler*
GlicWebContentsManagerImpl::GetOverlayPageHandlerForTesting() const {
  return const_cast<OverlayContentsManager&>(overlay_manager_)
      .GetPageHandlerForTesting();
}

content::WebContents* GlicWebContentsManagerImpl::EnsureOverlayContents() {
  return overlay_manager_.EnsureWebContents();
}

void GlicWebContentsManagerImpl::DestroyOverlayContents() {
  CancelOverlayDeletion();
  overlay_manager_.DestroyWebContents();
}

void GlicWebContentsManagerImpl::ScheduleOverlayDeletion(
    base::TimeDelta delay) {
  if (!overlay_contents()) {
    return;
  }
  overlay_deletion_timer_.Start(
      FROM_HERE, delay,
      base::BindOnce(&GlicWebContentsManagerImpl::DestroyOverlayContents,
                     weak_ptr_factory_.GetWeakPtr()));
}

void GlicWebContentsManagerImpl::CancelOverlayDeletion() {
  overlay_deletion_timer_.Stop();
}

void GlicWebContentsManagerImpl::AttachToHost(Host* host) {
  CHECK(!host_);
  host_ = host;

  if (guest_contents()) {
    SetHostForGuest(*guest_contents(), host);
  }

  // A pending provider change or provider switch notice takes priority over an
  // error set before the contents were attached, which describes the latched
  // provider.
  if (!MaybeShowProviderChangePanel() && error_reason_.has_value()) {
    host_->ClientLoadErrorOccurred(*error_reason_, error_net_error_);
  }

  web_client_manager_.AttachToHost(host);
  overlay_manager_.ObservePanelState(host->instance().GetPanelState());
  // Move from warming pool state to attached-hidden state.
  UpdateDisplayState();
}

void GlicWebContentsManagerImpl::AttachModalDialogManagerDelegate(
    ScopedModalDialogManagerDelegate& delegate) {
#if !BUILDFLAG(IS_ANDROID)
  if (auto* overlay = overlay_manager_.web_contents()) {
    delegate.AddWebContents(overlay);
  }
  if (auto* guest = guest_contents()) {
    delegate.AddWebContents(guest);
  }
#endif
}

base::CallbackListSubscription
GlicWebContentsManagerImpl::RegisterWebContentsChangedCallback(
    WebContentsChangedCallback callback) {
  return web_contents_changed_callbacks_.Add(std::move(callback));
}

bool GlicWebContentsManagerImpl::IsShowingNativeLoading() const {
  return state_ == DisplayState::kShowingNativeLoading;
}

base::CallbackListSubscription
GlicWebContentsManagerImpl::RegisterNativeLoadingChangedCallback(
    NativeLoadingChangedCallback callback) {
  return native_loading_changed_callbacks_.Add(std::move(callback));
}

std::optional<GuestState> GlicWebContentsManagerImpl::GetGuestState() const {
  return guest_state_.get();
}

GlicWebClientManager& GlicWebContentsManagerImpl::web_client_manager() {
  return web_client_manager_;
}

bool GlicWebContentsManagerImpl::ShouldReloadOnShow() const {
  if ((guest_contents() && guest_contents()->IsCrashed()) ||
      guest_state_.get() == GuestState::kGuestError) {
    return true;
  }
  return overlay_manager_.ShouldReloadOnShow();
}

bool GlicWebContentsManagerImpl::IsCrashed() const {
  return (guest_contents() && guest_contents()->IsCrashed()) ||
         overlay_manager_.IsCrashed();
}

void GlicWebContentsManagerImpl::Zoom(mojom::ZoomAction zoom_action,
                                      ZoomSource source) {
  zoom_controller_.Zoom(zoom_action, source);
}

void GlicWebContentsManagerImpl::SetErrorCallback(
    base::RepeatingClosure callback) {
  error_callback_ = std::move(callback);
  // `GlicWebContentsWarmingPool::TakeContainer()` passes a null `callback` to
  // clear the warming pool's error handler; only post a task if a non-null
  // callback was registered.
  if (error_callback_ && ShouldReloadOnShow()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                             error_callback_);
  }
}

void GlicWebContentsManagerImpl::WaitForLoad(
    base::OnceCallback<void(bool failed)> callback) {
  const mojom::WebClientState state = web_client_manager_.web_client_state();
  if (state == mojom::WebClientState::kResponsive ||
      state == mojom::WebClientState::kUnresponsive) {
    std::move(callback).Run(/*failed=*/false);
    return;
  }
  if (HasClientLoadFailed()) {
    std::move(callback).Run(/*failed=*/true);
    return;
  }
  pending_wait_for_load_callbacks_.push_back(std::move(callback));
}

void GlicWebContentsManagerImpl::ResolvePendingWaitForLoadCallbacks() {
  if (pending_wait_for_load_callbacks_.empty()) {
    return;
  }
  const mojom::WebClientState state = web_client_manager_.web_client_state();
  const bool is_ready = state == mojom::WebClientState::kResponsive ||
                        state == mojom::WebClientState::kUnresponsive;
  const bool is_failed = HasClientLoadFailed();
  if (!is_ready && !is_failed) {
    return;
  }
  auto callbacks = std::exchange(pending_wait_for_load_callbacks_, {});
  for (auto& cb : callbacks) {
    std::move(cb).Run(is_failed);
  }
}

void GlicWebContentsManagerImpl::OnZoomLevelChange() {
  if (host_) {
    host_->instance_metrics().OnZoomLevelChange();
  }
}

void GlicWebContentsManagerImpl::NotifyWebContentsChanged() {
  web_contents_changed_callbacks_.Notify(active_web_contents());
}

void GlicWebContentsManagerImpl::ApplySizeToGuest() {
  if (!guest_contents()) {
    return;
  }
  gfx::Size target_size;
  if (host_) {
    target_size = host_->instance().GetPanelSize();
    if (!target_size.IsEmpty()) {
      cached_overlay_size_ = target_size;
    }
  }
  if (target_size.IsEmpty()) {
    target_size = cached_overlay_size_;
  }
  if (target_size.IsEmpty() &&
      (base::FeatureList::IsEnabled(features::kGlicGuestInitialSize) ||
       features::IsGlicNativeLoadingPlaceholderEnabled())) {
    // Give the guest WebContents a non-zero initial viewport while warming in
    // the background (or while native loading skips overlay WebContents
    // creation) so Blink layout, ResizeObserver/IntersectionObserver callbacks,
    // and async UI island hydration complete before the panel swaps to guest.
    // The exact dimensions are not critical as long as the viewport is
    // non-empty; 384x675 DIPs matches the default side panel width and lands in
    // the same narrow-column CSS breakpoint (~352-412 DIPs) used across desktop
    // side panel, floaty, and Android surfaces.
    target_size = gfx::Size(384, 675);
  }
  if (target_size.IsEmpty()) {
    return;
  }
#if BUILDFLAG(IS_ANDROID)
  if (gfx::NativeView native_view = guest_contents()->GetNativeView()) {
    gfx::Size size_px =
        gfx::ScaleToCeiledSize(target_size, native_view->GetDipScale());
    native_view->OnSizeChanged(size_px.width(), size_px.height());
    native_view->OnPhysicalBackingSizeChanged(size_px);
  }
#else
  // Resize the WebContentsView container bounds (and any active
  // RenderWidgetHostView). Sizing the WebContentsView before
  // `LoadURLWithParams()` ensures `WebContentsImpl::GetSizeForMainFrame()`
  // returns `target_size` when creating both the initial RenderWidgetHostView
  // and any speculative RenderWidgetHostView (e.g. for
  // Cross-Origin-Opener-Policy or RenderDocument swaps), so the renderer never
  // observes a 0x0 viewport.
  guest_contents()->Resize(gfx::Rect(target_size));
  if (content::RenderWidgetHostView* rwhv =
          guest_contents()->GetRenderWidgetHostView()) {
    rwhv->SetSize(target_size);
  }
#endif
  // While the overlay is shown, the guest is not attached to a view, so mark it
  // visible to let it load and render at full priority.
  if (is_visible_) {
    guest_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  }
}

void GlicWebContentsManagerImpl::ShowGuestDirectly(GuestState state) {
  CHECK_NE(state, GuestState::kLoading);
  if (!HasNonTransientError()) {
    guest_state_.Set(state);
  }
  ClearTransientErrorState();
  UpdateDisplayState();
  if (error_callback_ && ShouldReloadOnShow()) {
    error_callback_.Run();
  }
}

GlicWebContentsManagerImpl::DisplayState
GlicWebContentsManagerImpl::CalculateDesiredState() const {
  if (!is_visible_) {
    return host_ ? DisplayState::kAttachedHidden : DisplayState::kWarming;
  }
  // When an overlay error is active, keep displaying the overlay UI regardless
  // of whether the guest client connects in the background.
  if (error_type_->has_value()) {
    return DisplayState::kShowingOverlay;
  }
  if (guest_state_ != GuestState::kLoading ||
      ShouldDisableLoadingOverlay(profile_, *guest_main_page_loaded_)) {
    return DisplayState::kShowingGuest;
  }
  if (features::IsGlicNativeLoadingPlaceholderEnabled()) {
    return DisplayState::kShowingNativeLoading;
  }
  return DisplayState::kShowingOverlay;
}

bool GlicWebContentsManagerImpl::HasClientLoadFailed() const {
  return CurrentClientLoadErrorReason().has_value();
}

std::optional<ClientLoadErrorReason>
GlicWebContentsManagerImpl::CurrentClientLoadErrorReason() const {
  // Unresponsiveness is deliberately not included: the client is still
  // connected and can become responsive again without being reloaded.
  if (error_type_->has_value()) {
    return error_reason_;
  }
  if (web_client_manager_.web_client_state() == mojom::WebClientState::kError) {
    return ClientLoadErrorReason::kClientError;
  }
  if (guest_state_ == GuestState::kGuestError) {
    return ClientLoadErrorReason::kGuestErrorPage;
  }
  return std::nullopt;
}

void GlicWebContentsManagerImpl::UpdateClientLoadFailed() {
  if (host_) {
    if (std::optional<ClientLoadErrorReason> reason =
            CurrentClientLoadErrorReason()) {
      host_->SetClientLoadFailed(*reason);
    } else {
      host_->ClearClientLoadFailed();
    }
  }
  ResolvePendingWaitForLoadCallbacks();
}

void GlicWebContentsManagerImpl::UpdateDisplayState() {
  UpdateClientLoadFailed();
  DisplayState desired = CalculateDesiredState();
  if (state_ != desired) {
    TransitionTo(desired);
  }
  metrics_->Update(state_, *error_type_);
  UpdateLoadingTimer();
}

void GlicWebContentsManagerImpl::OnGuestNavigationStarted() {
  StopGuestBootstrap();
  guest_main_page_loaded_.Set(false);
  guest_state_.Set(GuestState::kLoading);
  ClearTransientErrorState();
  // If `ErrorPanelType::kSignIn` was set by a guest navigation redirect (rather
  // than a profile-level account sign-in requirement), clear it so a subsequent
  // guest navigation or retry can proceed cleanly.
  if (error_type_.get() == mojom::ErrorPanelType::kSignIn &&
      GlicEnabling::GetProfileReadyState(profile_) !=
          mojom::ProfileReadyState::kSignInRequired) {
    ClearErrorState();
  }
  UpdateClientLoadFailed();
  // Allow the full loading time after navigation. UpdateDisplayState() will
  // start the timer.
  loading_timer_.Stop();
  UpdateDisplayState();
}

void GlicWebContentsManagerImpl::OnGuestMainPageLoaded() {
  guest_main_page_loaded_.Set(true);
  UpdateDisplayState();
}

void GlicWebContentsManagerImpl::OnGuestNavigated(
    const GURL& url,
    bool is_api_allowed,
    mojom::GuestPageType page_type,
    net::Error net_error) {
  StopGuestBootstrap();
  guest_main_page_loaded_.Set(false);

  const std::optional<net::Error> guest_net_error =
      net_error != net::OK ? std::optional(net_error) : std::nullopt;

  switch (page_type) {
    case mojom::GuestPageType::kDisabledByAdmin:
      guest_state_.Set(GuestState::kLoading);
      SetGuestNavigationErrorState(
          mojom::ErrorPanelType::kDisabledByAdminWithLink,
          ClientLoadErrorReason::kDisabledByAdmin);
      break;
    case mojom::GuestPageType::kOffline:
      guest_state_.Set(GuestState::kLoading);
      SetGuestNavigationErrorState(mojom::ErrorPanelType::kError,
                                   ClientLoadErrorReason::kOffline,
                                   guest_net_error);
      break;
    case mojom::GuestPageType::kLoadError:
      guest_state_.Set(GuestState::kLoading);
      SetGuestNavigationErrorState(mojom::ErrorPanelType::kError,
                                   ClientLoadErrorReason::kGuestLoadFailed,
                                   guest_net_error);
      break;
    case mojom::GuestPageType::kHttpClientError:
      guest_state_.Set(GuestState::kLoading);
      SetGuestNavigationErrorState(mojom::ErrorPanelType::kError,
                                   ClientLoadErrorReason::kGuestHttpClientError,
                                   guest_net_error);
      break;
    case mojom::GuestPageType::kHttpServerError:
      guest_state_.Set(GuestState::kLoading);
      SetGuestNavigationErrorState(mojom::ErrorPanelType::kError,
                                   ClientLoadErrorReason::kGuestHttpServerError,
                                   guest_net_error);
      break;
    case mojom::GuestPageType::kOriginBlocked:
      guest_state_.Set(GuestState::kLoading);
      SetGuestNavigationErrorState(mojom::ErrorPanelType::kError,
                                   GetGuestOriginBlockedReason(url, profile_));
      break;
    case mojom::GuestPageType::kSignInRequired:
      guest_state_.Set(GuestState::kLoading);
      SetGuestNavigationErrorState(mojom::ErrorPanelType::kSignIn,
                                   ClientLoadErrorReason::kSignIn);
      break;
    case mojom::GuestPageType::kLogin:
      // When the guest encounters a web login or proxy authentication page,
      // present the guest WebContents directly so the user can enter
      // credentials.
      ShowGuestDirectly(GuestState::kLogin);
      break;
    case mojom::GuestPageType::kSecurityInterstitial:
      // When the guest encounters a security interstitial (e.g. an enterprise
      // warning page), present the guest WebContents directly so the user can
      // interact with the interstitial.
      ShowGuestDirectly(GuestState::kSecurityInterstitial);
      break;
    case mojom::GuestPageType::kGuestError:
      // When the guest encounters an in-page error (e.g. /sorry/ or CAPTCHA),
      // present the guest WebContents directly so the user can see the error
      // or solve the challenge.
      ShowGuestDirectly(GuestState::kGuestError);
      break;
    case mojom::GuestPageType::kRegular:
      if (!is_api_allowed) {
        guest_state_.Set(GuestState::kLoading);
        SetGuestNavigationErrorState(
            mojom::ErrorPanelType::kError,
            ClientLoadErrorReason::kGuestApiNotAllowed);
      } else {
        guest_state_.Set(GuestState::kLoading);
        ClearTransientErrorState();
        if (!error_type_->has_value()) {
          StartGuestBootstrap();
        }
        UpdateDisplayState();
      }
      break;
  }

  UpdateClientLoadFailed();
}

void GlicWebContentsManagerImpl::StartGuestBootstrap() {
  if (GetGlicProviderSpec(profile_).SupportsApiBundleResource()) {
    return;
  }
  if (!guest_contents() || !guest_contents()->GetPrimaryMainFrame()) {
    return;
  }
  guest_contents()->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      GetBootstrapScript(), base::NullCallback(),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void GlicWebContentsManagerImpl::StopGuestBootstrap() {
  if (GetGlicProviderSpec(profile_).SupportsApiBundleResource()) {
    return;
  }
  if (!guest_contents() || !guest_contents()->GetPrimaryMainFrame()) {
    return;
  }
  static constexpr char16_t kStopScript[] =
      u"window.__glic_bootstrap_active = false;";
  guest_contents()->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      kStopScript, base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void GlicWebContentsManagerImpl::OnGuestProcessGone(
    base::TerminationStatus status) {
  StopGuestBootstrap();
  guest_main_page_loaded_.Set(false);
  guest_state_.Set(GuestState::kLoading);
  SetErrorState(mojom::ErrorPanelType::kError,
                GlicWebClientManager::ReasonForGuestProcessGone(status));
}

void GlicWebContentsManagerImpl::OnWebClientCreated() {
  StopGuestBootstrap();
  guest_state_.Set(GuestState::kReady);
  ClearTransientErrorState();
  // Client script connected; swap to guest if visible and error-free.
  UpdateDisplayState();
}

void GlicWebContentsManagerImpl::OnWebClientStateChanged(
    mojom::WebClientState state) {
  switch (state) {
    case mojom::WebClientState::kWarmed:
      StopGuestBootstrap();
      [[fallthrough]];
    case mojom::WebClientState::kResponsive:
      guest_state_.Set(GuestState::kReady);
      ClearTransientErrorState();
      // Client state became responsive; swap to guest if visible and
      // error-free.
      UpdateDisplayState();
      break;
    case mojom::WebClientState::kError:
      guest_state_.Set(GuestState::kLoading);
      SetErrorState(mojom::ErrorPanelType::kError,
                    ClientLoadErrorReason::kClientError);
      break;
    case mojom::WebClientState::kUninitialized:
    case mojom::WebClientState::kUnresponsive:
      break;
  }
}

void GlicWebContentsManagerImpl::LoadGuest() {
  guest_main_page_loaded_.Set(false);
  guest_state_.Set(GuestState::kLoading);
  UpdateClientLoadFailed();
  ApplySizeToGuest();
  GURL guest_url = GetGuestURL(profile_);
  net_log::LogDummyNetworkRequestForTrafficAnnotation(guest_url);
  guest_contents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(guest_url));
}

void GlicWebContentsManagerImpl::TransitionTo(DisplayState next_state) {
  if (state_ == next_state) {
    return;
  }
  const bool was_native_loading = state_ == DisplayState::kShowingNativeLoading;
  state_ = next_state;

  switch (state_) {
    case DisplayState::kWarming:
    case DisplayState::kAttachedHidden:
      // If the guest is already ready to display, immediately reclaim the
      // overlay. Otherwise debounce overlay deletion during transient hides
      // (e.g. tab switches).
      if (guest_state_ != GuestState::kLoading && !error_type_->has_value()) {
        ScheduleOverlayDeletion(base::Milliseconds(0));
      } else {
        ScheduleOverlayDeletion(base::Milliseconds(100));
      }
      break;

    case DisplayState::kShowingNativeLoading:
      // Notify native loading observers before `NotifyWebContentsChanged()`
      // clears `active_web_contents()` so embedders suppress inactive
      // placeholders and hide native web views prior to detaching
      // `WebContents`.
      native_loading_changed_callbacks_.Notify(true);
      // Do not call `EnsureOverlayContents()` for loading when the native
      // placeholder is active. Reclaim any prior error overlay immediately.
      ScheduleOverlayDeletion(base::Milliseconds(0));
      NotifyWebContentsChanged();
      loading_timer_.Stop();
      break;

    case DisplayState::kShowingOverlay:
      CancelOverlayDeletion();
      EnsureOverlayContents();
      NotifyWebContentsChanged();
      // Restart timer when showing overlay to grant full visible loading
      // duration.
      if (!error_type_->has_value()) {
        loading_timer_.Stop();
      }
      break;

    case DisplayState::kShowingGuest:
      CancelOverlayDeletion();
      NotifyWebContentsChanged();
      // Stop the timer so UpdateLoadingTimer() restarts it from zero if the
      // guest is still loading (e.g. under kGlicSsr), granting the full visible
      // loading duration.
      loading_timer_.Stop();
      // Destroy the loading overlay once the guest is ready and swapped.
      ScheduleOverlayDeletion(base::Milliseconds(0));
      break;
  }

  // When leaving native loading, notify after attaching the replacement
  // `WebContents` (guest or error overlay) so embedders seamlessly transition.
  if (was_native_loading) {
    native_loading_changed_callbacks_.Notify(false);
  }

  // The guest is mounted only while it's the WebContents shown in the panel.
  // Unlike <webview> mode, a visible panel can be showing the loading/error
  // overlay WebContents instead, so visibility alone isn't enough here.
  web_client_manager_.SetGuestMounted(state_ == DisplayState::kShowingGuest);
}

void GlicWebContentsManagerImpl::SetErrorState(
    mojom::ErrorPanelType error_type,
    ClientLoadErrorReason reason,
    std::optional<net::Error> net_error) {
  // If we already have a deterministic / policy error state (like sign-in
  // required, ineligible account, disabled by admin, location mismatch), do not
  // overwrite it with a generic transient error (e.g. kError or kOffline).
  if (HasNonTransientError() && IsTransientError(error_type)) {
    return;
  }
  StopGuestBootstrap();
  guest_main_page_loaded_.Set(false);
  guest_state_.Set(GuestState::kLoading);
  if (host_) {
    host_->ClientLoadErrorOccurred(reason, net_error);
  }
  error_reason_ = reason;
  error_net_error_ = net_error;
  error_type_.Set(error_type);

  // An error occurred; transition to overlay if visible, or record for when
  // shown.
  UpdateDisplayState();
  if (error_callback_ && ShouldReloadOnShow()) {
    error_callback_.Run();
  }
}

void GlicWebContentsManagerImpl::ClearErrorState() {
  error_reason_.reset();
  error_net_error_.reset();
  error_type_.Set(std::nullopt);
  UpdateDisplayState();
}

void GlicWebContentsManagerImpl::ClearTransientErrorState() {
  if (error_type_->has_value() && IsTransientError(error_type_->value())) {
    ClearErrorState();
  }
}

void GlicWebContentsManagerImpl::UpdateForProfileReadyState(bool is_initial) {
  // A pending provider change takes priority over profile errors, since a
  // relaunch replaces the provider they describe. The provider switch notice is
  // shown before them too, until the user continues.
  if (MaybeShowProviderChangePanel()) {
    return;
  }
  mojom::ProfileReadyState ready_state =
      GlicEnabling::GetProfileReadyState(profile_);
  if (std::optional<mojom::ErrorPanelType> error =
          ErrorForProfileReadyState(ready_state)) {
    SetErrorState(*error, ReasonForProfileReadyState(ready_state));
  } else if (is_initial || error_type_->has_value()) {
    // Transitioned back to ready while showing an error, or initially ready;
    // ensure error state is cleared and load the guest. Reset the guest first,
    // so a guest that finished loading behind the error isn't briefly shown.
    LoadGuest();
    ClearErrorState();
  }
}

bool GlicWebContentsManagerImpl::MaybeSetPendingProviderChangeError() {
  // Decided once per instance, when its host is created. Contents that aren't
  // attached to a host yet (e.g. warmed) load normally until they attach.
  GlicProviderChange pending_change =
      host_ ? host_->pending_provider_change() : GlicProviderChange::kNone;
  if (pending_change == GlicProviderChange::kNone) {
    return false;
  }
  const mojom::ErrorPanelType error = ErrorForPendingProviderChange(
      pending_change, host_->onboarded_to_latched_provider());
  // Don't report the same relaunch panel again if it's already showing.
  if (*error_type_ != error) {
    SetErrorState(error, ClientLoadErrorReason::kPendingProviderChange);
  }
  return true;
}

bool GlicWebContentsManagerImpl::MaybeSetProviderSwitchNotice() {
  const std::optional<mojom::ErrorPanelType> error =
      host_ ? ErrorForProviderSwitchNotice(host_->provider_switch_notice())
            : std::nullopt;
  if (!error) {
    return false;
  }
  // Don't report the same notice again if it's already showing.
  if (*error_type_ != *error) {
    SetErrorState(*error, ClientLoadErrorReason::kProviderSwitchNotice);
  }
  return true;
}

bool GlicWebContentsManagerImpl::MaybeShowProviderChangePanel() {
  return MaybeSetPendingProviderChangeError() || MaybeSetProviderSwitchNotice();
}

void GlicWebContentsManagerImpl::SetGuestNavigationErrorState(
    mojom::ErrorPanelType error_type,
    ClientLoadErrorReason reason,
    std::optional<net::Error> net_error) {
  // Warmed contents can finish loading the guest after their host is attached,
  // while a provider change panel is showing. Keep that panel, like profile
  // errors do. For the switch notice, the guest reloads once the user
  // continues.
  if (MaybeShowProviderChangePanel()) {
    return;
  }
  SetErrorState(error_type, reason, net_error);
}

bool GlicWebContentsManagerImpl::HasNonTransientError() const {
  return error_type_->has_value() && !IsTransientError(error_type_->value());
}

void GlicWebContentsManagerImpl::OnProfileReadyStateChanged() {
  UpdateForProfileReadyState(/*is_initial=*/false);
}

void GlicWebContentsManagerImpl::OnProviderSwitchNoticeCleared() {
  if (error_reason_ == ClientLoadErrorReason::kProviderSwitchNotice) {
    UpdateForProfileReadyState(/*is_initial=*/true);
  }
}

void GlicWebContentsManagerImpl::SetVisibility(content::Visibility visibility) {
  is_visible_ = (visibility == content::Visibility::VISIBLE);
  // Don't keep hidden guest contents, if they're not in a good state. Check on
  // delay after hide.
  if (is_visible_) {
    unconnected_hibernation_timer_.Stop();
  } else {
    unconnected_hibernation_timer_.Start(
        FROM_HERE,
        std::max(kHibernateDisconnectedClientDelay, GetMaxLoadingTime()), this,
        &GlicWebContentsManagerImpl::OnHibernationTimerExpired);
  }

  // Update the guest WebContents visibility before `UpdateDisplayState()` so
  // that if transitioning to `kShowingGuest` requests a visual state callback
  // (`InsertVisualStateCallback`) on an already-warmed guest, its
  // `RenderWidgetHost` is already visible and ready to produce a frame.
  if (guest_contents()) {
    guest_contents()->UpdateWebContentsVisibility(visibility);
  }
  // Re-evaluate display state on visibility change (swaps to guest/overlay
  // when visible, or tears down/debounces overlay when hidden).
  UpdateDisplayState();

  overlay_manager_.SetVisibility(visibility);
  if (guest_state_.get() == GuestState::kLoading && is_visible_ &&
      overlay_contents() && overlay_contents()->GetRenderWidgetHostView()) {
    gfx::Size size =
        overlay_contents()->GetRenderWidgetHostView()->GetVisibleViewportSize();
    if (!size.IsEmpty()) {
      cached_overlay_size_ = size;
      ApplySizeToGuest();
    }
  }
}

content::WebContents* GlicWebContentsManagerImpl::active_web_contents() const {
  switch (state_) {
    case DisplayState::kShowingGuest:
      return guest_contents();
    case DisplayState::kShowingOverlay:
      return overlay_contents();
    case DisplayState::kShowingNativeLoading:
    case DisplayState::kAttachedHidden:
    case DisplayState::kWarming:
      return nullptr;
  }
}

void GlicWebContentsManagerImpl::OnActuatingChanged(bool actuating) {
  if (!actuating) {
    is_actuating_ = false;
    guest_capture_runner_.RunAndReset();
  }
  if (!guest_contents()) {
    return;
  }
  is_actuating_ = actuating;
  if (actuating && !guest_capture_runner_) {
    guest_capture_runner_ = guest_contents()->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/true,
        /*is_activity=*/true);
  }

  UpdateActuationTracker();
}

void GlicWebContentsManagerImpl::OnAwaitingResponseChanged(
    bool awaiting_response) {
  if (!awaiting_response || !guest_contents()) {
    awaiting_response_capture_runner_.RunAndReset();
    return;
  }
  if (!awaiting_response_capture_runner_) {
    awaiting_response_capture_runner_ =
        guest_contents()->IncrementCapturerCount(
            gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/false,
            /*is_activity=*/true);
  }
}

void GlicWebContentsManagerImpl::OnTaskTabsVisibilityChanged(
    bool has_visible_tab) {
  is_actuating_on_visible_tab_ = has_visible_tab;
  UpdateActuationTracker();
}

void GlicWebContentsManagerImpl::UpdateActuationTracker() {
  if (!guest_contents()) {
    return;
  }
  GlicActuationState state = GlicActuationState::kNone;
  if (is_actuating_) {
    state = is_actuating_on_visible_tab_
                ? GlicActuationState::kActuatingOnVisibleTab
                : GlicActuationState::kActuatingOnBackgroundTab;
  }
  glic::GlicPerfTraitsTracker::GetInstance()->NotifyActuationStateChanged(
      guest_contents(), state);
}

void GlicWebContentsManagerImpl::UpdateLoadingTimer() {
  bool should_run_timer =
      guest_state_ == GuestState::kLoading && !error_type_->has_value();
  if (should_run_timer) {
    if (!loading_timer_.IsRunning()) {
      loading_timer_.Start(
          FROM_HERE, GetMaxLoadingTime(),
          base::BindOnce(&GlicWebContentsManagerImpl::OnLoadingTimeout,
                         weak_ptr_factory_.GetWeakPtr()));
    }
  } else {
    loading_timer_.Stop();
  }
}

void GlicWebContentsManagerImpl::OnLoadingTimeout() {
  const ClientLoadErrorReason reason =
      web_client_manager_.ReasonForClientLoadTimeout();
  if (!is_visible_ && guest_contents()) {
    guest_contents()->Stop();
  }
  SetErrorState(mojom::ErrorPanelType::kError, reason);
}

void GlicWebContentsManagerImpl::OnHibernationTimerExpired() {
  if (!host_ || host_->IsWebClientConnected()) {
    return;
  }
  // Route through the instance so eligibility stays unified, any active
  // embedder is deactivated, and in-flight show-only invocations are cancelled
  // rather than stranded. May destroy `this` when it returns true.
  if (!host_->instance_delegate().HibernateIfEligible()) {
    unconnected_hibernation_timer_.Start(
        FROM_HERE,
        std::max(kHibernateDisconnectedClientDelay, GetMaxLoadingTime()), this,
        &GlicWebContentsManagerImpl::OnHibernationTimerExpired);
  }
}

}  // namespace glic
