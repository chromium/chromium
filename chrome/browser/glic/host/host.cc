// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/host.h"

#include <algorithm>
#include <memory>
#include <ranges>

#include "base/check_op.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notimplemented.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_provider.h"
#include "chrome/browser/glic/host/context/glic_sharing_manager_provider.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_page_handler.h"
#include "chrome/browser/glic/host/glic_skills_manager.h"
#include "chrome/browser/glic/host/glic_ui.h"
#include "chrome/browser/glic/host/glic_web_client_access.h"
#include "chrome/browser/glic/host/glic_web_client_handler.h"
#include "chrome/browser/glic/host/glic_web_client_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance_metrics_backwards_compatibility.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/glic_provider_switch_notice.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "printing/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_PRINTING)
#include "chrome/browser/printing/print_view_manager_common.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include "mojo/public/cpp/bindings/associated_remote.h"
#endif  // BUILDFLAG(IS_CHROMEOS)
#endif  // BUILDFLAG(ENABLE_PRINTING)

namespace glic {

void Host::EmbedderDelegate::Resize(const gfx::Size& size,
                                    base::TimeDelta duration,
                                    base::OnceClosure callback) {
  std::move(callback).Run();
}

void Host::EmbedderDelegate::SetDragResizeEnabled(bool enabled) {}

void Host::EmbedderDelegate::SetMinimumWidgetSize(const gfx::Size& size) {}

bool Host::EmbedderDelegate::ShouldRestoreFocusAfterReload() {
  return false;
}

void Host::EmbedderDelegate::RestoreFocusAfterReload() {}

bool EmptyEmbedderDelegate::IsShowing() const {
  return true;
}

void EmptyEmbedderDelegate::Resize(const gfx::Size& size,
                                   base::TimeDelta duration,
                                   base::OnceClosure callback) {
  std::move(callback).Run();
}

void EmptyEmbedderDelegate::SwitchConversation(
    glic::mojom::ConversationInfoPtr info,
    mojom::WebClientHandler::SwitchConversationCallback callback) {
  std::move(callback).Run(std::nullopt);
}
void Host::Metrics::OnContentsCreated() {
  contents_creation_time_ = base::TimeTicks::Now();
}

void Host::Metrics::OnContentsDestroyed() {
  if (!contents_creation_time_.is_null()) {
    base::TimeDelta lifetime = base::TimeTicks::Now() - contents_creation_time_;
    base::UmaHistogramCustomTimes("Glic.Host.AwakeDuration", lifetime,
                                  base::Milliseconds(1), base::Days(7), 50);
    contents_creation_time_ = base::TimeTicks();
  }
}

Host::Host(Profile* profile,
           GlicSharingManagerProvider* sharing_manager_provider,
           GlicInstance* glic_instance,
           InstanceDelegate* instance_delegate)
    : profile_(profile),
      pending_provider_change_(GlicEnabling::GetPendingProviderChange(profile)),
      onboarded_to_latched_provider_(
          GlicEnabling::HasConsentedForProfile(profile)),
      // The relaunch prompt takes priority over the notice.
      provider_switch_notice_(pending_provider_change_ ==
                                      GlicProviderChange::kNone
                                  ? GetProviderSwitchNotice(*profile)
                                  : GlicProviderChange::kNone),
      instance_delegate_(instance_delegate),
      glic_instance_(glic_instance),
      sharing_manager_provider_(sharing_manager_provider) {
  VLOG(1) << "Glic [Host] Constructor";
  if (provider_switch_notice_ != GlicProviderChange::kNone) {
    // Drops the notice if the user continues from it in another instance.
    known_provider_registrar_.Init(profile_->GetPrefs());
    known_provider_registrar_.Add(
        prefs::kGlicProviderSwitchNoticeKnownProviderKey,
        base::BindRepeating(&Host::OnKnownProviderChanged,
                            base::Unretained(this)));
  }
}

Host::~Host() {
  VLOG(1) << "Glic [Host] Destructor";
  HibernateImpl(/*is_destroying=*/true);
}

void Host::SetDelegate(EmbedderDelegate* new_delegate) {
  CHECK(new_delegate);
  delegate_ = new_delegate;
  delegate_->SetDragResizeEnabled(drag_resize_enabled_);
}

void Host::HibernateImpl(bool is_destroying) {
  TRACE_EVENT("glic", "Host::Hibernate");
  VLOG(1) << "Glic [Host] Hibernate";

  if (is_destroying) {
    weak_ptr_factory_.InvalidateWeakPtrsAndDoom();
  }
  client_state_ = {};
  page_handler_ = nullptr;
  login_page_committed_ = false;
  contents_changed_subscription_ = {};
  native_loading_changed_subscription_ = {};
  // The web client is about to go away, so any previous verdict about it is
  // stale. Clear it before `contents_` is destroyed, since tearing the client
  // down recomputes the load state, and that recompute must not see the old
  // failure. This also keeps `Reload()` (Hibernate() then Awaken()) from
  // carrying a failure from the old load into the new one.
  client_load_failed_ = false;
  client_load_error_reason_.reset();
  if (contents_) {
    metrics_.OnContentsDestroyed();
  }
  contents_.reset();
  web_contents_visibility_ = content::Visibility::HIDDEN;
  if (!is_destroying) {
    // `page_handler_` was cleared above before `contents_.reset()`, which
    // skipped `WebUIPageHandlerRemoved()` resetting `primary_webui_state_`.
    // Reset it explicitly so observers, native loading, and reload waiters do
    // not see stale `kReady` state after the WebUI is torn down.
    WebUiStateChanged(nullptr, mojom::WebUiState::kUninitialized);
    // Covers hibernating with no web client to tear down.
    UpdateClientLoadState();
    UpdateNativeLoadingState();
  } else {
    primary_webui_state_ = mojom::WebUiState::kUninitialized;
    is_showing_native_loading_ = false;
  }
}

void Host::Hibernate() {
  HibernateImpl(/*is_destroying=*/false);
}

bool Host::IsAwake() const {
  return contents_ != nullptr;
}

bool Host::IsWebContentPresentAndMatches(
    content::RenderFrameHost* render_frame_host) {
  // A hibernated host has no WebContents to match against.
  if (!render_frame_host || !contents_) {
    return false;
  }
  content::WebContents* rfh_contents =
      content::WebContents::FromRenderFrameHost(render_frame_host);
  if (!rfh_contents) {
    return false;
  }
  return rfh_contents == webui_contents() ||
         rfh_contents == web_client_contents();
}

void Host::NotifyActorTaskListRowClicked(int32_t task_id) {
  if (auto* client = GetPrimaryWebClient()) {
    client->NotifyActorTaskListRowClicked(task_id);
  }
}

void Host::Invoke(mojom::InvokeOptionsPtr options, base::OnceClosure callback) {
  CHECK(!options->auto_submit) << "Use InvokeWithAutoSubmit instead.";
  InvokeInternal(std::move(options), std::move(callback));
}

void Host::InvokeWithAutoSubmit(InvokeWithAutoSubmitPasskey auto_submit_passkey,
                                mojom::InvokeOptionsPtr options,
                                base::OnceClosure callback) {
  InvokeInternal(std::move(options), std::move(callback));
}

void Host::InvokeInternal(mojom::InvokeOptionsPtr options,
                          base::OnceClosure callback) {
  if (auto* client = GetPrimaryWebClient()) {
    client->Invoke(std::move(options), std::move(callback));
  } else {
    std::move(callback).Run();
  }
}

void Host::AcknowledgeProviderSwitchNotice() {
  if (provider_switch_notice_ == GlicProviderChange::kNone) {
    return;
  }
  provider_switch_notice_ = GlicProviderChange::kNone;
  known_provider_registrar_.RemoveAll();
  glic::AcknowledgeProviderSwitchNotice(*profile_);
}

void Host::OnKnownProviderChanged() {
  // The registrar only observes while this instance has a notice.
  CHECK_NE(provider_switch_notice_, GlicProviderChange::kNone);
  // Only ever clears the notice: one is never added to an existing instance.
  if (GetProviderSwitchNotice(*profile_) != GlicProviderChange::kNone) {
    return;
  }
  provider_switch_notice_ = GlicProviderChange::kNone;
  known_provider_registrar_.RemoveAll();
  if (contents_) {
    contents_->OnProviderSwitchNoticeCleared();
  }
  if (page_handler_) {
    page_handler_->HideProviderSwitchNotice();
  }
}

void Host::Reload() {
  if (!contents_) {
    return;
  }

  const bool restore_focus =
      delegate_ && delegate_->ShouldRestoreFocusAfterReload();
  UnsetWebClient();
  Hibernate();
  Awaken();
  if (restore_focus && delegate_) {
    delegate_->RestoreFocusAfterReload();
  }
}

void Host::Awaken() {
  if (contents_) {
    return;
  }
  TRACE_EVENT("glic", "Host::CreateContents");
  VLOG(1) << "Glic [Host] CreateContents";

  login_page_committed_ = false;
  contents_ = instance_delegate_->CreateWebContentsManager();
  metrics_.OnContentsCreated();
  contents_changed_subscription_ =
      contents_->RegisterWebContentsChangedCallback(base::BindRepeating(
          &Host::OnActiveWebContentsChanged, base::Unretained(this)));
  native_loading_changed_subscription_ =
      contents_->RegisterNativeLoadingChangedCallback(base::BindRepeating(
          &Host::OnNativeLoadingChanged, base::Unretained(this)));
  contents_->AttachToHost(this);
  UpdateVisibility();
  UpdateNativeLoadingState();
  observers_.Notify(&Observer::ContentsCreated);
}

void Host::OnActiveWebContentsChanged(content::WebContents* new_contents) {
  for (auto& observer : observers_) {
    observer.ActiveWebContentsChanged(new_contents);
  }
}

Host::PanelWillOpenOptions::PanelWillOpenOptions() = default;
Host::PanelWillOpenOptions::~PanelWillOpenOptions() = default;
Host::PanelWillOpenOptions::PanelWillOpenOptions(PanelWillOpenOptions&&) =
    default;
Host::PanelWillOpenOptions& Host::PanelWillOpenOptions::operator=(
    PanelWillOpenOptions&&) = default;

void Host::SetDebouncedVisibility(bool is_visible) {
  debounced_visibility_ = is_visible;
  UpdateVisibility();
}

void Host::PanelWillOpen(mojom::InvocationSource invocation_source,
                         PanelWillOpenOptions options) {
  VLOG(1) << "Glic [Host] PanelWillOpen";
  CHECK(delegate_);
  panel_open_ = true;
  client_state_.open_complete = false;
  invocation_source_ = invocation_source;
  if (auto* client = GetPrimaryWebClient()) {
    client->PanelWillOpen(
        glic_instance_
            ? mojom::PanelOpeningData::New(
                  glic_instance_->GetPanelState()->Clone(), invocation_source,
                  std::move(options.prompt_suggestion), options.auto_send,
                  /*skill_to_invoke=*/nullptr,
                  std::move(options.recently_active_conversations),
                  std::move(options.conversation_info), options.fre_override)
            : mojom::PanelOpeningData::New(),
        base::BindOnce(&Host::PanelWillOpenComplete, GetWeakPtr(), client));
  } else {
    pending_panel_open_options_ = std::move(options);
  }
}

void Host::PanelWasClosed() {
  VLOG(1) << "Glic [Host] PanelWasClosed";
  panel_open_ = false;
  client_state_.open_complete = false;
  pending_additional_contexts_.clear();
  if (auto* client = GetPrimaryWebClient()) {
    client->PanelWasClosed(base::DoNothing());
  }
}

void Host::StopMicrophone(base::OnceClosure done) {
  if (auto* client = GetPrimaryWebClient()) {
    client->StopMicrophone(std::move(done));
  } else {
    std::move(done).Run();
  }
}

void Host::SwitchConversation(
    glic::mojom::ConversationInfoPtr info,
    mojom::WebClientHandler::SwitchConversationCallback callback) {
  delegate_->SwitchConversation(std::move(info), std::move(callback));
}

void Host::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void Host::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void Host::WebUIPageHandlerAdded(GlicPageHandler* page_handler) {
  CHECK(!contents_ ||
        contents_->active_web_contents() == page_handler->webui_contents());
  if (page_handler_) {
    // The glic window supports right-click->Reload. When this happens, there
    // is momentarily two page handlers for the same web contents. Since this
    // can affect real users, it needs to be handled specially here.
    WebUiStateChanged(page_handler_, mojom::WebUiState::kUninitialized);
    ClearClientLoadFailed();
    // TODO(harringtond): Web client liveness needs detangled from the page
    // handler. This is currently needed because, on reload, the web client
    // isn't cleared soon enough otherwise.
    if (GetPrimaryWebClient()) {
      UnsetWebClient();
    }
  }
  page_handler_ = page_handler;
  login_page_committed_ = false;
  UpdateNativeLoadingState();
}

void Host::WebUIPageHandlerRemoved(GlicPageHandler* page_handler) {
  if (page_handler_ != page_handler) {
    return;
  }
  page_handler_ = nullptr;
  login_page_committed_ = false;
  WebUiStateChanged(page_handler, mojom::WebUiState::kUninitialized);
  ClearClientLoadFailed();
  // TODO(harringtond): Web client liveness needs detangled from the page
  // handler. This is currently needed because, on reload, the web client
  // isn't cleared soon enough otherwise.
  if (GetPrimaryWebClient()) {
    UnsetWebClient();
  }
  UpdateNativeLoadingState();
}

void Host::LoginPageCommitted(GlicPageHandler* page_handler) {
  login_page_committed_ = true;
  UpdateNativeLoadingState();
  observers_.Notify(&Observer::LoginPageCommitted);
}

GlicKeyedService& Host::glic_service() {
  return *GlicKeyedService::Get(profile_);
}

GlicSharingManagerInternal& Host::GetSharingManagerInternal() {
  return sharing_manager_provider_->GetSharingManagerInternal();
}

GlicPinCandidateProvider& Host::pin_candidate_provider() {
  return sharing_manager_provider_->pin_candidate_provider();
}

Host::InstanceDelegate& Host::instance_delegate() {
  CHECK(instance_delegate_);
  return *instance_delegate_;
}

GlicPageHandler* Host::page_handler() const {
  return page_handler_;
}

GlicPageHandler* Host::FindPageHandlerForWebUiContents(
    const content::WebContents* webui_contents) {
  if (page_handler_ && page_handler_->webui_contents() == webui_contents) {
    return page_handler_;
  }
  return nullptr;
}

void Host::NotifyWindowIntentToShow() {
  if (glic_service().IsNoWebviewEnabled()) {
    if (contents_ && contents_->ShouldReloadOnShow()) {
      Reload();
      return;
    }
  }
  if (page_handler_) {
    page_handler_->NotifyWindowIntentToShow();
  }
}

void Host::MaybeReloadOnReactivation() {
  if (contents_ && contents_->ShouldReloadOnShow()) {
    Reload();
  }
}

void Host::WaitForLoad(base::OnceCallback<void(bool failed)> callback) {
  if (!contents_) {
    std::move(callback).Run(/*failed=*/true);
    return;
  }
  contents_->WaitForLoad(std::move(callback));
}

void Host::Zoom(mojom::ZoomAction zoom_action, ZoomSource source) {
  if (glic_service().IsNoWebviewEnabled()) {
    if (contents_) {
      contents_->Zoom(zoom_action, source);
    }
    return;
  }
  if (GlicPageHandler* handler = page_handler()) {
    handler->Zoom(zoom_action, source);
  }
}

bool Host::Print() {
#if BUILDFLAG(ENABLE_PRINTING)
  if (!profile_->GetPrefs()->GetBoolean(::prefs::kPrintingEnabled)) {
    return false;
  }
  content::WebContents* web_contents = web_client_contents();
  if (!web_contents) {
    web_contents = webui_contents();
  }
  if (!web_contents || web_contents->IsCrashed()) {
    return true;
  }
#if !BUILDFLAG(IS_ANDROID)
  if (const auto* manager =
          web_modal::WebContentsModalDialogManager::FromWebContents(
              guest_view::GuestViewBase::GetTopLevelWebContents(
                  web_contents->GetResponsibleWebContents()));
      manager && manager->IsDialogActive()) {
    return true;
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  printing::StartPrint(
      web_contents,
#if BUILDFLAG(IS_CHROMEOS)
      /*print_renderer=*/mojo::NullAssociatedRemote(),
#endif
      profile_->GetPrefs()->GetBoolean(::prefs::kPrintPreviewDisabled),
      /*has_selection=*/false);
  return true;
#else
  return false;
#endif  // BUILDFLAG(ENABLE_PRINTING)
}

GlicWebClientAccess* Host::GetPrimaryWebClient() const {
  auto* manager = web_client_manager();
  return manager ? manager->web_client_access() : nullptr;
}

void Host::UnsetWebClient() {
  client_state_.open_complete = false;
  if (auto* manager = web_client_manager()) {
    manager->UnsetWebClient();
  }
}

void Host::CreateWebClient(
    mojo::PendingReceiver<glic::mojom::WebClientHandler> web_client_receiver) {
  if (auto* manager = web_client_manager()) {
    manager->CreateWebClient(std::move(web_client_receiver));
  }
}

void Host::WebClientInitialized() {
  if (auto* manager = web_client_manager()) {
    manager->WebClientInitialized();
  }
  auto* client = GetPrimaryWebClient();
  CHECK(client);

  if (is_manually_resizing_) {
    client->ManualResizeChanged(true);
  }
  if (invocation_source_) {
    std::optional<std::string> prompt_suggestion;
    std::optional<std::vector<mojom::ConversationInfoPtr>>
        recently_active_conversations;
    auto conversation_info = mojom::ConversationInfo::New();

    bool auto_send = false;
    mojom::FreOverride fre_override = mojom::FreOverride::kUnspecified;
    if (pending_panel_open_options_) {
      prompt_suggestion =
          std::move(pending_panel_open_options_->prompt_suggestion);
      recently_active_conversations =
          std::move(pending_panel_open_options_->recently_active_conversations);
      conversation_info =
          std::move(pending_panel_open_options_->conversation_info);
      auto_send = pending_panel_open_options_->auto_send;
      fre_override = pending_panel_open_options_->fre_override;
      pending_panel_open_options_.reset();
    }

    client->PanelWillOpen(
        mojom::PanelOpeningData::New(
            glic_instance_ ? glic_instance_->GetPanelState()->Clone()
                           : mojom::PanelState::New(),
            *invocation_source_, std::move(prompt_suggestion), auto_send,
            /*skill_to_invoke=*/nullptr,
            std::move(recently_active_conversations),
            std::move(conversation_info), fre_override),
        base::BindOnce(&Host::PanelWillOpenComplete, GetWeakPtr(), client));
    if (!panel_open_) {
      client->PanelWasClosed(base::DoNothing());
    }
  }
  instance_delegate().skills_manager().UpdateSkillPreviews(std::nullopt);

  observers_.Notify(&Observer::WebClientConnected);
}

void Host::WebClientInitializeFailed() {
  SetClientLoadFailed(
      client_load_error_reason_.value_or(ClientLoadErrorReason::kClientError));
  observers_.Notify(&Observer::WebClientInitializeFailed);
}

void Host::SetContextAccessIndicator(bool enabled) {
  if (client_state_.context_access_indicator_enabled == enabled) {
    return;
  }
  client_state_.context_access_indicator_enabled = enabled;
  observers_.Notify(&Observer::ContextAccessIndicatorChanged, enabled);
}

bool Host::IsContextAccessIndicatorEnabled() const {
  return client_state_.context_access_indicator_enabled;
}

void Host::ManualResizeChanged(bool resizing) {
  is_manually_resizing_ = resizing;
  if (auto* client = GetPrimaryWebClient()) {
    client->ManualResizeChanged(resizing);
  }
}

bool Host::IsPrimaryClientOpen() const {
  return panel_open_ && client_state_.open_complete &&
         GetPrimaryWebClient() != nullptr;
}

InstanceId Host::GetInstanceId() const {
  return glic_instance_ ? glic_instance_->id() : InstanceId::CreateNullId();
}

content::WebContents* Host::webui_contents() const {
  return contents_ ? contents_->active_web_contents() : nullptr;
}

void Host::AttachModalDialogManagerDelegate(
    ScopedModalDialogManagerDelegate& delegate) {
  if (contents_) {
    contents_->AttachModalDialogManagerDelegate(delegate);
  }
}

void Host::SetWebContentsVisibilityOverride(
    std::optional<content::Visibility> visibility_override) {
  visibility_override_ = visibility_override;
  UpdateVisibility();
}

void Host::UpdateVisibility() {
  content::Visibility visibility = GetExpectedVisibility();
  if (web_contents_visibility_ == visibility) {
    return;
  }
  web_contents_visibility_ = visibility;
  UpdateNativeLoadingState();
  if (contents_) {
    contents_->SetVisibility(visibility);
  }
  if (content::WebContents* client_contents = web_client_contents()) {
    client_contents->UpdateWebContentsVisibility(visibility);
  }
}

content::Visibility Host::GetExpectedVisibility() const {
  if (visibility_override_.has_value()) {
    return visibility_override_.value();
  }
  if (!contents_) {
    return content::Visibility::HIDDEN;
  }
  if (debounced_visibility_) {
    return content::Visibility::VISIBLE;
  }
  return content::Visibility::HIDDEN;
}

content::WebContents* Host::web_client_contents() const {
  auto* manager = web_client_manager();
  return manager ? manager->web_client_contents() : nullptr;
}

void Host::OnGuestWebClientCleared(bool had_web_client) {
  if (had_web_client) {
    if (IsContextAccessIndicatorEnabled()) {
      observers_.Notify(&Observer::ContextAccessIndicatorChanged, false);
    }
    instance_delegate().OnWebClientCleared();
  }
  client_state_ = {};
  UpdateClientLoadState();
  observers_.Notify(&Observer::WebClientDisconnected);
}

bool Host::IsGlicWebUiHost(content::RenderProcessHost* host) const {
  if (page_handler_ &&
      page_handler_->webui_contents()->GetPrimaryMainFrame()->GetProcess() ==
          host) {
    return true;
  }
  return false;
}

content::RenderFrameHost* Host::GetGuestMainFrame() const {
  auto* manager = web_client_manager();
  return manager ? manager->GetGuestMainFrame() : nullptr;
}

GlicWebClientManager* Host::web_client_manager() {
  if (contents_) {
    return &contents_->web_client_manager();
  }
  return nullptr;
}

const GlicWebClientManager* Host::web_client_manager() const {
  if (contents_) {
    return &contents_->web_client_manager();
  }
  return nullptr;
}

GlicWebClientManager* Host::GetWebClientManagerForTesting() {
  return web_client_manager();
}

mojom::WebClientState Host::web_client_state() const {
  const auto* manager = web_client_manager();
  return manager ? manager->web_client_state()
                 : mojom::WebClientState::kUninitialized;
}

std::optional<GuestState> Host::GetGuestState() const {
  return contents_ ? contents_->GetGuestState() : std::nullopt;
}

bool Host::IsGlicWebUi(content::WebContents* contents) const {
  return page_handler_ && page_handler_->webui_contents() == contents;
}

std::vector<GlicPageHandler*> Host::GetPageHandlersForTesting() {
  if (!page_handler_) {
    return {};
  }
  return {page_handler_};
}

GlicPageHandler* Host::GetPrimaryPageHandlerForTesting() {
  return page_handler_;
}

void Host::OnWebClientStateChanged(mojom::WebClientState state) {
  // The web client state machine is what readiness is derived from, so this is
  // the one place the load state needs recomputing as the client comes and
  // goes.
  UpdateClientLoadState();
  UpdateNativeLoadingState();
  observers_.Notify(&Observer::WebClientStateChanged, state);
}

void Host::PanelWillOpenComplete(GlicWebClientAccess* client,
                                 mojom::OpenPanelInfoPtr open_info) {
  CHECK(client);
  if (GetPrimaryWebClient() == client) {
    if (panel_open_) {
      client_state_.open_complete = true;
      for (auto& [source, context] : pending_additional_contexts_) {
        client->NotifyAdditionalContext(std::move(context));
      }
    }
    pending_additional_contexts_.clear();
    SetDragResizeEnabled(open_info->can_user_resize);
    // Notify observers that the client is ready even if `panel_open_` is false
    // (e.g. if the user backgrounded or closed the panel during load) so that
    // metrics can record load completion and clear any pending timers.
    observers_.Notify(&Observer::ClientReadyToShow, *open_info);
  }
}

bool Host::IsWebClientConnected() const {
  return GetPrimaryWebClient() != nullptr;
}

void Host::WebUiStateChanged(GlicPageHandler* page_handler,
                             mojom::WebUiState new_state) {
  if (primary_webui_state_ == new_state) {
    return;
  }
  base::UmaHistogramEnumeration("Glic.PanelWebUiState", new_state);
  if (!GlicEnabling::HasConsentedForProfile(profile_)) {
    base::UmaHistogramEnumeration("Glic.Fre.PanelWebUiState", new_state);
  }
  // UI State has changed
  primary_webui_state_ = new_state;
  UpdateNativeLoadingState();
  observers_.Notify(&Observer::WebUiStateChanged, primary_webui_state_);
}

void Host::ClientLoadErrorOccurred(ClientLoadErrorReason reason) {
  client_load_error_reason_ = reason;
  observers_.Notify(&Observer::ClientLoadErrorOccurred, reason);
}

void Host::SetClientLoadFailed(ClientLoadErrorReason error_reason) {
  client_load_failed_ = true;
  client_load_error_reason_ = error_reason;
  UpdateClientLoadState();
}

void Host::ClearClientLoadFailed() {
  // The failure is withdrawn (reload, retry on show), and with it its cause.
  // A host that fails again reports the new cause before or with the new
  // failure.
  client_load_failed_ = false;
  client_load_error_reason_.reset();
  UpdateClientLoadState();
}

void Host::SetClientLoadFailed(GlicPageHandler* page_handler,
                               ClientLoadErrorReason error_reason) {
  if (page_handler != page_handler_) {
    // A page handler that is no longer current is on its way out; its report
    // describes the load being replaced, not the one in progress.
    return;
  }
  SetClientLoadFailed(error_reason);
}

void Host::ClearClientLoadFailed(GlicPageHandler* page_handler) {
  if (page_handler != page_handler_) {
    return;
  }
  ClearClientLoadFailed();
}

void Host::UpdateClientLoadState() {
  // Readiness is decided here, not reported: a client that reached
  // `kResponsive` is usable by definition, and one that never got there is
  // not, whatever its host believes. The host supplies only the failure bit,
  // which tells "still loading" apart from "gave up".
  //
  // `kUnresponsive` still counts as ready: the client is up and can become
  // responsive again on its own, without being reloaded.
  const mojom::WebClientState web_state = web_client_state();
  ClientLoadState state;
  if (web_state == mojom::WebClientState::kResponsive ||
      web_state == mojom::WebClientState::kUnresponsive) {
    state = ClientLoadState::kReady;
    client_load_error_reason_.reset();
  } else if (client_load_failed_) {
    state = ClientLoadState::kError;
  } else {
    state = ClientLoadState::kLoading;
  }
  if (client_load_state_ == state) {
    return;
  }
  client_load_state_ = state;
  UpdateNativeLoadingState();
  observers_.Notify(&Observer::ClientLoadStateChanged, client_load_state_);
}

void Host::OnNativeLoadingChanged(bool is_showing) {
  UpdateNativeLoadingState();
}

bool Host::IsShowingNativeLoading() const {
  return is_showing_native_loading_;
}

void Host::OnGuestNavigationStarted() {
  login_page_committed_ = false;
  UpdateNativeLoadingState();
}

void Host::OnPanelUserInteraction() {
  observers_.Notify(&Observer::PanelUserInteraction);
}

void Host::UpdateNativeLoadingState() {
  const bool should_show = ComputeIsShowingNativeLoading();
  if (is_showing_native_loading_ == should_show) {
    return;
  }
  is_showing_native_loading_ = should_show;
  observers_.Notify(&Observer::NativeLoadingStateChanged,
                    is_showing_native_loading_);
  if (contents_) {
    contents_->OnHostNativeLoadingChanged(is_showing_native_loading_);
  }
}

bool Host::ComputeIsShowingNativeLoading() const {
  if (!features::IsGlicNativeLoadingPlaceholderEnabled() || !contents_) {
    return false;
  }
  if (auto* service = GlicKeyedService::Get(profile_);
      service && service->IsNoWebviewEnabled()) {
    return contents_->IsShowingNativeLoading();
  }
  if (GetExpectedVisibility() != content::Visibility::VISIBLE) {
    return false;
  }
  if (client_load_state_ != ClientLoadState::kLoading) {
    return false;
  }
  const GlicWebClientManager* client_manager = web_client_manager();
  if (GetGlicProviderSpec(profile_).SupportsSsr() &&
      (!features::kGlicShowLoaderUntilMainPageOnload.Get() ||
       (client_manager && client_manager->guest_main_page_loaded()))) {
    return false;
  }
  if (login_page_committed_) {
    return false;
  }
  if (client_manager &&
      client_manager->last_committed_page_type().has_value() &&
      *client_manager->last_committed_page_type() !=
          mojom::GuestPageType::kRegular) {
    return false;
  }
  switch (primary_webui_state_) {
    case mojom::WebUiState::kUninitialized:
    case mojom::WebUiState::kBeginLoad:
    case mojom::WebUiState::kShowLoading:
    case mojom::WebUiState::kHoldLoading:
    case mojom::WebUiState::kFinishLoading:
      return true;
    case mojom::WebUiState::kWarmed:
      // `GlicAppController` enters `kWarmed` once the web client reports
      // itself warmed, so the client is normally connected by now. Keep the
      // native placeholder visible defensively until a client connects.
      return !IsWebClientConnected();
    case mojom::WebUiState::kError:
    case mojom::WebUiState::kOffline:
    case mojom::WebUiState::kUnavailable:
    case mojom::WebUiState::kReady:
    case mojom::WebUiState::kUnresponsive:
    case mojom::WebUiState::kSignIn:
    case mojom::WebUiState::kGuestError:
    case mojom::WebUiState::kDisabledByAdmin:
    case mojom::WebUiState::kLocationMismatch:
    case mojom::WebUiState::kIneligibleAccount:
    case mojom::WebUiState::kGuestLoaded:
    case mojom::WebUiState::kPendingProviderChangeGeminiToGeic:
    case mojom::WebUiState::kProviderSwitchNoticeGeicToGemini:
      return false;
  }
}

void Host::NotifyInstanceActivationChanged(bool is_active) {
  if (auto* client = GetPrimaryWebClient()) {
    client->NotifyInstanceActivationChanged(is_active);
  }
}

void Host::OnActuatingChanged(bool actuating) {
  if (contents_) {
    contents_->OnActuatingChanged(actuating);
  }
}

void Host::OnTaskTabsVisibilityChanged(bool has_visible_tab) {
  if (contents_) {
    contents_->OnTaskTabsVisibilityChanged(has_visible_tab);
  }
}

void Host::NotifyAdditionalContext(mojom::AdditionalContextPtr context) {
  if (IsPrimaryClientOpen()) {
    GetPrimaryWebClient()->NotifyAdditionalContext(std::move(context));
    return;
  }
  pending_additional_contexts_[context->source] = std::move(context);
}

void Host::NotifyDataTransferActionsBlocked(
    mojom::DataTransferActionsBlockedNoticePtr notice) {
  if (auto* client = GetPrimaryWebClient()) {
    client->NotifyDataTransferActionsBlocked(std::move(notice));
  }
}

content::RenderProcessHost* Host::GetWebClientRenderProcessHost() const {
  auto* guest_frame = GetGuestMainFrame();
  if (guest_frame) {
    return guest_frame->GetProcess();
  }
  return nullptr;
}

void Host::OnInteractionModeChange(mojom::WebClientMode new_mode) {
  instance_delegate_->OnInteractionModeChange(new_mode);
}

void Host::OnMicrophoneStatusChanged(mojom::MicrophoneStatus status) {
  microphone_status_ = status;
  delegate_->OnMicrophoneStatusChanged(status);
}

void Host::ResizePanel(const gfx::Size& size,
                       base::TimeDelta duration,
                       base::OnceClosure callback) {
  delegate_->Resize(size, duration, std::move(callback));
}

void Host::SetDragResizeEnabled(bool enabled) {
  drag_resize_enabled_ = enabled;
  delegate_->SetDragResizeEnabled(enabled);
}

void Host::AttachPanel() {
  delegate_->Attach();
}

void Host::DetachPanel() {
  delegate_->Detach();
}

void Host::ClosePanel() {
  delegate_->ClosePanel();
}

void Host::SetMinimumWidgetSize(const gfx::Size& size) {
  delegate_->SetMinimumWidgetSize(size);
}

bool Host::IsWidgetShowing(GlicWebClientAccess* client) const {
  return delegate_->IsShowing();
}

void Host::FloatingPanelCanAttachChanged(bool can_attach) {
  if (auto* client = GetPrimaryWebClient()) {
    client->FloatingPanelCanAttachChanged(can_attach);
  }
}

}  // namespace glic
