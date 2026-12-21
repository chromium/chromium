// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/dictation_keyed_service.h"

#include <optional>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "chrome/browser/dictation/connector_component_extension.h"
#include "chrome/browser/dictation/dictation_keyed_service_factory.h"
#include "chrome/browser/dictation/dom_target.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/dictation/listener_stream_provider.h"
#include "chrome/browser/dictation/logging.h"
#include "chrome/browser/dictation/metrics.h"
#include "chrome/browser/dictation/on_device_model_manager.h"
#include "chrome/browser/dictation/onboarding_manager.h"
#include "chrome/browser/dictation/session_controller.h"
#include "chrome/browser/dictation/session_state.h"
#include "chrome/browser/dictation/session_ui.h"
#include "chrome/browser/dictation/session_ui_impl.h"
#include "chrome/browser/dictation/target.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/voice/hotkeys/application_hotkey_registration_delegate.h"
#include "chrome/common/pref_names.h"
#include "components/feature_engagement/public/event_constants.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/optimization_guide/core/hints/optimization_guide_decider.h"
#include "components/optimization_guide/core/hints/optimization_guide_decision.h"
#include "components/optimization_guide/core/hints/optimization_metadata.h"
#include "components/optimization_guide/proto/dictation_metadata.pb.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/device_service.h"
#include "content/public/browser/global_dom_node_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_utils.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

namespace dictation {

namespace {
constexpr int kVoiceTypingSettingsDisabled = 2;

bool IsVoiceTypingDisabledByPolicy(const PrefService& prefs) {
  return prefs.GetInteger(prefs::kVoiceTypingSettings) ==
         kVoiceTypingSettingsDisabled;
}

ToastId GetOnDeviceModelNotAvailableToastId(
    OnDeviceModelManager::Availability availability) {
  switch (availability) {
    case OnDeviceModelManager::Availability::kInitializing:
      return ToastId::kDictationOnDeviceModelInitializing;
    case OnDeviceModelManager::Availability::kNotReady:
      return ToastId::kDictationOnDeviceModelDownloading;
    case OnDeviceModelManager::Availability::kUnsupported:
      return ToastId::kDictationOnDeviceModelUnsupported;
    case OnDeviceModelManager::Availability::kAvailable:
      NOTREACHED();
  }
}

content::WebContents* GetWebContentsForHotkey(
    BrowserWindowInterface* active_browser,
    tabs::TabInterface* active_tab) {
  if (auto* const browser_view =
          BrowserView::GetBrowserViewForBrowser(active_browser)) {
    if (views::FocusManager* const focus_manager =
            browser_view->GetFocusManager()) {
      if (auto* const web_view = views::AsViewClass<views::WebView>(
              focus_manager->GetFocusedView())) {
        if (content::WebContents* const web_contents =
                web_view->web_contents()) {
          if (glic::IsGlicGuest(web_contents) ||
              webui::GetTabInterface(web_contents) == active_tab) {
            return web_contents;
          }
        }
      }
    }
  }
  return active_tab->GetContents();
}

// Returns the focused editable in `active_tab` (or a focused Glic panel), or
// nullopt if nothing editable is focused.
std::optional<TargetDetails> GetFocusedEditableTarget(
    BrowserWindowInterface* active_browser,
    tabs::TabInterface* active_tab) {
  content::WebContents* web_contents =
      GetWebContentsForHotkey(active_browser, active_tab);
  if (!web_contents) {
    return std::nullopt;
  }

  content::RenderFrameHost* focused_frame = web_contents->GetFocusedFrame();
  if (!focused_frame) {
    return std::nullopt;
  }

  content::EditableLevel editable_level =
      focused_frame->GetFocusedEditableLevel();
  if (editable_level == content::EditableLevel::kNotEditable ||
      focused_frame->IsFocusedElementPasswordLike()) {
    return std::nullopt;
  }

  blink::DOMNodeIdType node_id = focused_frame->GetFocusedDOMNodeId();
  if (node_id.is_null()) {
    return std::nullopt;
  }

  content::GlobalDOMNodeId global_id{focused_frame->GetWeakDocumentPtr(),
                                     node_id};
  return TargetDetails(
      global_id, editable_level == content::EditableLevel::kRichlyEditable);
}

}  // namespace

// static
DictationKeyedService* DictationKeyedService::Get(
    content::BrowserContext* context) {
  return DictationKeyedServiceFactory::GetDictationKeyedService(context);
}

DictationKeyedService::SessionState::SessionState(
    SessionControllerDelegate& delegate,
    tabs::TabInterface& tab,
    SessionParams params)
    : controller_(delegate, std::move(params)), tab_(tab.GetWeakPtr()) {}

DictationKeyedService::SessionState::~SessionState() = default;

DictationKeyedService::DictationKeyedService(Profile* profile)
    : profile_(profile),
      optimization_guide_decider_(
          OptimizationGuideKeyedServiceFactory::GetForProfile(profile)),
      connector_extension_(profile),
      on_device_model_manager_(
          profile,
          !IsVoiceTypingDisabledByPolicy(*profile->GetPrefs())),
      onboarding_manager_(*this, *profile->GetPrefs()),
      log_buffer_(profile) {
  CHECK(base::FeatureList::IsEnabled(kDictation));
  pref_change_registrar_.Init(profile_->GetPrefs());
  pref_change_registrar_.Add(
      prefs::kVoiceTypingSettings,
      base::BindRepeating(&DictationKeyedService::OnPrefChanged,
                          base::Unretained(this)));
  // `kDictation` is implicitly enabled by virtue of DictationKeyedService being
  // created (`CHECK`ed above).
  RecordDictationIsEnabledOnProfileInit(!IsDisabledByPolicy());

  last_notified_availability_ = IsEnabledAndReady();
  MaybeRegisterOptimizationTypes();
  UpdateHotkeyManager();
}

DictationKeyedService::~DictationKeyedService() = default;

void DictationKeyedService::Shutdown() {
  on_device_model_manager_.Shutdown();
  EndActiveSession(DictationStreamEndTrigger::kDestructor);
  // Ensure accelerators are unregistered safely before UI objects are
  // destroyed.
  hotkey_manager_.reset();
}

content::BrowserContext* DictationKeyedService::GetBrowserContext() const {
  return profile_;
}

std::unique_ptr<StreamProvider> DictationKeyedService::CreateStreamProvider(
    SessionController& controller) const {
  return std::make_unique<ListenerStreamProvider>(profile_, controller,
                                                  ShouldUseOnDeviceBackend());
}

std::unique_ptr<SessionUi> DictationKeyedService::CreateUi(
    SessionController& controller) const {
  CHECK(session_);
  tabs::TabInterface* tab = session_->tab_.get();

  // We must have a tab since this is called synchronously from session
  // creation.
  CHECK(tab);
  if (const SessionUiFactory& ui_factory = controller.params().ui_factory) {
    return ui_factory.Run(*tab, controller);
  }
  return std::make_unique<SessionUiImpl>(*tab, controller,
                                         ConsumeShowReviewingPageStatus());
}

void DictationKeyedService::BindWakeLockProvider(
    mojo::PendingReceiver<device::mojom::WakeLockProvider> receiver) {
  content::GetDeviceService().BindWakeLockProvider(std::move(receiver));
}

bool DictationKeyedService::ConsumeShowReviewingPageStatus() const {
  return reviewing_page_status_ui_controller_.ConsumeShowReviewingPageStatus(
      session_ ? session_->tab_.get() : nullptr);
}

void DictationKeyedService::SetReviewingPageStatusEnabledForTesting(
    bool enabled) {
  reviewing_page_status_ui_controller_.SetEnabledForTesting(  // IN-TEST
      enabled);
}

base::CallbackListSubscription
DictationKeyedService::AddDictationTabChangedCallback(
    base::RepeatingCallback<void(tabs::TabInterface*)> callback) {
  callback.Run(GetActiveDictationTab());
  return dictation_tab_changed_callbacks_.Add(std::move(callback));
}

tabs::TabInterface* DictationKeyedService::GetActiveDictationTab() const {
  return HasTabIndicator() ? session_->tab_.get() : nullptr;
}

base::CallbackListSubscription DictationKeyedService::AddSessionEndedCallback(
    base::RepeatingCallback<void(const content::GlobalDOMNodeId& target)>
        callback) {
  return session_ended_callbacks_.Add(std::move(callback));
}

base::WeakPtr<SessionController> DictationKeyedService::StartSession(
    tabs::TabInterface& tab,
    std::unique_ptr<Target> target,
    SessionParams params,
    base::TimeTicks trigger_time) {
  CHECK(IsEnabledAndReady());
  CHECK(!session_);
  CHECK(target);
  CHECK(!notifying_observers_);

  if (onboarding_manager_.NeedsOnboarding()) {
    onboarding_manager_.ShowOnboarding(tab, std::move(target),
                                       std::move(params));
    // If onboarding is shown, it will call DidCompleteOnboarding if completed.
    return nullptr;
  }

  RecordDictationSessionStartSource(params.entry_point);
  if (std::optional<DictationUrlCategory> url_category =
          target->GetUrlCategory()) {
    RecordDictationSessionUrlCategory(*url_category);
  }

  UpdateUserEducationForStartSession(tab, params.entry_point);

  session_.emplace(*this, tab, std::move(params));
  base::WeakPtr<SessionController> controller =
      session_->controller_.GetWeakPtr();
  // Unretained is safe: `this` owns `session_`, which owns the subscription.
  session_->session_state_subscription_ =
      session_->controller_.AddSessionStateChangedCallback(
          base::BindRepeating(&DictationKeyedService::OnSessionStateChanged,
                              base::Unretained(this)));

  session_->controller_.ResetUi();
  if (HasTabIndicator()) {
    NotifyDictationTabChanged(&tab);
  }

  session_->controller_.StartDictationStream(
      std::move(target), DictationStreamStartTrigger::kSessionStart,
      trigger_time);
  CHECK(controller);
  return controller;
}

void DictationKeyedService::DidCompleteOnboarding(
    tabs::TabInterface& tab,
    std::unique_ptr<Target> target,
    SessionParams params) {
  if (!IsEnabledAndReady() || !target) {
    return;
  }
  UpdateHotkeyManager();
  if (!EnsureOnDeviceModelReady(tab, params)) {
    return;
  }
  StartSession(tab, std::move(target), std::move(params),
               base::TimeTicks::Now());
}

void DictationKeyedService::StartSessionForTesting(  // IN-TEST
    tabs::TabInterface& tab,
    const TargetDetails& target_details,
    DictationSessionEntryPoint entry_point) {
  SessionParams params;
  params.entry_point = entry_point;
  auto target =
      std::make_unique<DomTarget>(target_details, ShouldShowPartials());
  if (tabs::TabInterface* host_tab = target->GetHostTab()) {
    CHECK_EQ(host_tab, &tab);
  }
  StartSession(tab, std::move(target), std::move(params),
               base::TimeTicks::Now());
}

void DictationKeyedService::EndSession() {
  CHECK(!notifying_observers_);
  CHECK(session_);
  CHECK_EQ(session_->controller_.GetState(), dictation::SessionState::kEnded);
  const bool had_tab_indicator = HasTabIndicator();
  session_.reset();
  if (had_tab_indicator) {
    NotifyDictationTabChanged(nullptr);
  }
}

void DictationKeyedService::EndActiveSession(
    DictationStreamEndTrigger trigger) {
  CHECK(!notifying_observers_);
  if (session_) {
    session_->controller_.EndSessionSynchronously(trigger);
    CHECK(!session_);
  }
}

void DictationKeyedService::UpdateUserEducationForStartSession(
    tabs::TabInterface& tab,
    DictationSessionEntryPoint entry_point) {
  switch (entry_point) {
    case DictationSessionEntryPoint::kContextMenu:
    case DictationSessionEntryPoint::kHotkeyToggle:
      break;
    case DictationSessionEntryPoint::kSelectionOverlay:
      return;
  }
  auto* const user_education =
      BrowserUserEducationInterface::MaybeGetForWebContentsInTab(
          tab.GetContents());
  if (!user_education) {
    return;
  }
  // The user has found dictation, so the dictation IPH shouldn't show again.
  user_education->NotifyFeaturePromoFeatureUsed(
      feature_engagement::kIPHDictationFeature,
      FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
  // Starting dictation with the hotkey means the user knows about it.
  if (entry_point == DictationSessionEntryPoint::kHotkeyToggle) {
    user_education->NotifyFeaturePromoFeatureUsed(
        feature_engagement::kIPHDictationHotkeyFeature,
        FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
  }
  // Counts towards showing the hotkey IPH.
  user_education->NotifyAdditionalConditionEvent(
      feature_engagement::events::kDictationInvoked);
}

bool DictationKeyedService::ShouldShowContextMenuItem() const {
  return IsEnabledAndReady();
}

bool DictationKeyedService::ShouldShowSettingsPage() const {
  return IsEnabledAndReady() && HasCompletedOnboarding();
}

bool DictationKeyedService::EnsureOnDeviceModelReady(
    tabs::TabInterface& tab,
    const SessionParams& params) {
  if (!on_device_model_manager_.ShouldUseOnDeviceBackend()) {
    return true;
  }
  const OnDeviceModelManager::Availability availability =
      on_device_model_manager_.CheckAvailabilityOrRequestDownload();
  if (availability == OnDeviceModelManager::Availability::kAvailable) {
    return true;
  }
  EndActiveSession(DictationStreamEndTrigger::kNewSessionTriggered);
  if (!params.ui_factory) {
    if (ToastController* const toast_controller =
            ToastController::MaybeGetForTabInterface(&tab)) {
      toast_controller->MaybeShowToast(
          ToastParams(GetOnDeviceModelNotAvailableToastId(availability)));
    }
  }
  return false;
}

base::WeakPtr<SessionController> DictationKeyedService::TriggerSession(
    std::unique_ptr<Target> target,
    SessionParams params) {
  CHECK(target);
  CHECK(!notifying_observers_);
  CHECK(!session_ ||
        session_->controller_.GetState() != dictation::SessionState::kEnded);

  if (!IsEnabledAndReady()) {
    return nullptr;
  }
  const base::TimeTicks trigger_time = base::TimeTicks::Now();

  tabs::TabInterface* tab = target->GetHostTab();
  if (!tab) {
    return nullptr;
  }

  // Show onboarding before checking on-device model readiness so we do not
  // request a user-blocking download or show a model toast before the user
  // accepts onboarding. `DidCompleteOnboarding()` checks readiness once
  // onboarding completes.
  if (!session_ && onboarding_manager_.NeedsOnboarding()) {
    onboarding_manager_.ShowOnboarding(*tab, std::move(target),
                                       std::move(params));
    return nullptr;
  }

  if (!EnsureOnDeviceModelReady(*tab, params)) {
    return nullptr;
  }

  // Tear down any existing session when either session uses a custom UI
  // factory or selection-overlay entry point, or starting a non-DOM session, so
  // the new session starts with its own UI and configuration.
  if (session_ &&
      (session_->controller_.params().ui_factory || params.ui_factory ||
       session_->controller_.params().entry_point ==
           DictationSessionEntryPoint::kSelectionOverlay ||
       params.entry_point == DictationSessionEntryPoint::kSelectionOverlay ||
       !target->AsDomTarget())) {
    EndActiveSession(DictationStreamEndTrigger::kNewSessionTriggered);
    CHECK(!session_);
  }

  if (!session_) {
    VT_LOG(profile_) << "Starting new session";
    return StartSession(*tab, std::move(target), std::move(params),
                        trigger_time);
  }

  // Always stop existing stream before starting a new one.
  if (session_->controller_.attached_stream_provider()) {
    session_->controller_.EndDictationStream(
        DictationStreamEndTrigger::kNewSessionTriggered);
    CHECK(session_);
  }

  tabs::TabInterface* old_tab = session_->tab_.get();
  bool tab_changed = (tab != old_tab);

  if (tab_changed) {
    VT_LOG(profile_) << "Moving session to new tab: " << tab;
    const bool had_tab_indicator = HasTabIndicator();
    session_->tab_ = tab->GetWeakPtr();
    session_->controller_.ResetUi();
    if (HasTabIndicator()) {
      NotifyDictationTabChanged(tab);
    } else if (had_tab_indicator) {
      NotifyDictationTabChanged(nullptr);
    }
    CHECK(session_);
  }

  VT_LOG(profile_) << "Starting in existing session";
  DictationStreamStartTrigger trigger;
  switch (params.entry_point) {
    case DictationSessionEntryPoint::kContextMenu:
      trigger = DictationStreamStartTrigger::kContextMenuExistingSession;
      break;
    case DictationSessionEntryPoint::kHotkeyToggle:
      trigger = DictationStreamStartTrigger::kHotkeyToggleExistingSession;
      break;
    case DictationSessionEntryPoint::kSelectionOverlay:
      NOTREACHED();
  }
  base::WeakPtr<SessionController> controller =
      session_->controller_.GetWeakPtr();
  session_->controller_.StartDictationStream(std::move(target), trigger,
                                             trigger_time);
  CHECK(controller);
  return controller;
}

void DictationKeyedService::ContextMenuHandler(
    const TargetDetails& target_details) {
  // Policy could have changed to disabled while the context menu was open.
  if (!IsEnabledAndReady()) {
    return;
  }

  SessionParams params;
  params.entry_point = DictationSessionEntryPoint::kContextMenu;
  TriggerSession(
      std::make_unique<DomTarget>(target_details, ShouldShowPartials()),
      std::move(params));
}

void DictationKeyedService::ToggleHotkeyHandler() {
  HandleHotkeyPressed();
}

bool DictationKeyedService::PressAndHoldHotkeyHandler() {
  return HandleHotkeyPressed();
}

bool DictationKeyedService::HandleHotkeyPressed() {
  CHECK(IsEnabledAndReady(), base::NotFatalUntil::M155);

  CHECK(HasCompletedOnboarding());

  BrowserWindowInterface* active_browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  if (!active_browser || active_browser->GetProfile() != profile_) {
    return false;
  }

  tabs::TabInterface* active_tab = active_browser->GetActiveTabInterface();
  if (!active_tab) {
    return false;
  }

  std::optional<TargetDetails> target_details =
      GetFocusedEditableTarget(active_browser, active_tab);

  if (session_ && session_->controller_.attached_stream_provider()) {
    const bool same_tab = active_tab == session_->tab_.get();
    // In the tab being dictated into, the hotkey toggles dictation off.
    // Elsewhere (e.g. another window of this profile), stop dictation in the
    // original tab if nothing editable is focused. Otherwise, TriggerSession()
    // below moves dictation to the focused editable, implicitly ending the
    // current stream.
    if (same_tab || !target_details) {
      session_->controller_.EndDictationStream(
          DictationStreamEndTrigger::kHotkeyToggle);
      return false;
    }
  }

  if (!target_details) {
    return false;
  }

  SessionParams params;
  params.entry_point = DictationSessionEntryPoint::kHotkeyToggle;
  return TriggerSession(
             std::make_unique<DomTarget>(*target_details, ShouldShowPartials()),
             std::move(params)) != nullptr;
}

bool DictationKeyedService::IsEnabledAndReady() const {
  CHECK(profile_);
  // Until the connector extension is available consider the feature disabled.
  return !connector_extension_.IsPending() && !IsDisabledByPolicy();
}

base::CallbackListSubscription
DictationKeyedService::AddAvailabilityChangedCallback(
    base::RepeatingCallback<void(bool)> callback) {
  return availability_changed_callbacks_.Add(std::move(callback));
}

bool DictationKeyedService::ShouldUseOnDeviceBackend() const {
  return on_device_model_manager_.ShouldUseOnDeviceBackend();
}

bool DictationKeyedService::ShouldShowPartials() const {
  return on_device_model_manager_.ShouldShowPartials();
}

optimization_guide::PageContextEligibilityStatus
DictationKeyedService::CheckOptimizationGuideHint(const GURL& url) const {
  // Optimization Guide does not fetch hints for non-HTTP(S) URLs, so WebUI
  // pages will never have a cached DICTATION_ELIGIBLE hint.
  if (content::HasWebUIScheme(url)) {
    return optimization_guide::PageContextEligibilityStatus::kEligible;
  }
  if (!optimization_guide_decider_) {
    return optimization_guide::PageContextEligibilityStatus::kNotEligible;
  }
  // Uses the synchronous API, which only consults cached hints, because the
  // asynchronous one may wait indefinitely and block the stream from starting.
  optimization_guide::OptimizationMetadata metadata;
  switch (optimization_guide_decider_->CanApplyOptimization(
      url, optimization_guide::proto::DICTATION_ELIGIBLE, &metadata)) {
    case optimization_guide::OptimizationGuideDecision::kUnknown:
      return optimization_guide::PageContextEligibilityStatus::kUnknown;
    case optimization_guide::OptimizationGuideDecision::kFalse:
      return optimization_guide::PageContextEligibilityStatus::kNotEligible;
    case optimization_guide::OptimizationGuideDecision::kTrue: {
      // The server attaches DICTATION_ELIGIBLE to any page it has a safety
      // verdict for, so the hint alone isn't enough: the verdict must say
      // eligible.
      const auto dictation_metadata =
          metadata
              .ParsedMetadata<optimization_guide::proto::DictationMetadata>();
      return (dictation_metadata && dictation_metadata->eligible())
                 ? optimization_guide::PageContextEligibilityStatus::kEligible
                 : optimization_guide::PageContextEligibilityStatus::
                       kNotEligible;
    }
  }
}

void DictationKeyedService::OnPrefChanged() {
  on_device_model_manager_.SetEnabledByPolicy(!IsDisabledByPolicy());
  if (!IsEnabledAndReady()) {
    EndActiveSession(DictationStreamEndTrigger::kDestructor);
  }
  MaybeRegisterOptimizationTypes();
  UpdateHotkeyManager();
  NotifyAvailabilityChangedIfNeeded();
}

void DictationKeyedService::DidInstallConnector() {
  UpdateHotkeyManager();
  NotifyAvailabilityChangedIfNeeded();
}

void DictationKeyedService::NotifyAvailabilityChangedIfNeeded() {
  const bool is_available = IsEnabledAndReady();
  if (is_available == last_notified_availability_) {
    return;
  }
  last_notified_availability_ = is_available;
  availability_changed_callbacks_.Notify(is_available);
}

void DictationKeyedService::NotifyDictationTabChanged(tabs::TabInterface* tab) {
  CHECK(!notifying_observers_);
  base::AutoReset<bool> notifying(&notifying_observers_, true);
  dictation_tab_changed_callbacks_.Notify(tab);
}

void DictationKeyedService::UpdateHotkeyManager() {
  if (!IsEnabledAndReady() || !HasCompletedOnboarding()) {
    hotkey_manager_.reset();
  } else if (!hotkey_manager_) {
    const bool should_register_hotkey =
        session_ && session_->controller_.ui() &&
        session_->controller_.ui()->ShouldRegisterGlobalHotkey();
    hotkey_manager_ = std::make_unique<HotkeyManager>(
        profile_,
        std::make_unique<voice::ApplicationHotkeyRegistrationDelegate>(
            *profile_),
        /*is_listening=*/should_register_hotkey &&
            IsListeningState(session_->controller_.GetState()));
  }
}

bool DictationKeyedService::HasCompletedOnboarding() const {
  return profile_->GetPrefs()->GetBoolean(
      prefs::kPrefDictationOnboardingCompleted);
}

bool DictationKeyedService::HasTabIndicator() const {
  return session_ && session_->controller_.ui() &&
         session_->controller_.ui()->ShouldShowTabIndicator();
}

bool DictationKeyedService::IsDisabledByPolicy() const {
  return IsVoiceTypingDisabledByPolicy(*profile_->GetPrefs());
}

void DictationKeyedService::MaybeRegisterOptimizationTypes() {
  // Avoid fetching hints that can't be used while Dictation is disabled. Note
  // that Optimization Guide does not support unregistering types if the policy
  // later changes from enabled to disabled.
  if (!optimization_guide_decider_ || IsDisabledByPolicy()) {
    return;
  }
  // Registration is idempotent, so this may be called on every policy change.
  optimization_guide_decider_->RegisterOptimizationTypes(
      {optimization_guide::proto::DICTATION_ELIGIBLE});
}

void DictationKeyedService::OnSessionStateChanged(
    dictation::SessionState state) {
  CHECK(session_);
  if (hotkey_manager_) {
    const bool should_register_hotkey =
        session_->controller_.ui() &&
        session_->controller_.ui()->ShouldRegisterGlobalHotkey();
    hotkey_manager_->OnSessionStateChanged(
        should_register_hotkey ? state : dictation::SessionState::kInactive);
  }
  if (state == dictation::SessionState::kEnded) {
    // The session is still alive, so its target ID is available.
    if (const std::optional<content::GlobalDOMNodeId>& target_id =
            session_->controller_.last_used_target_id()) {
      CHECK(!notifying_observers_);
      base::AutoReset<bool> notifying(&notifying_observers_, true);
      session_ended_callbacks_.Notify(*target_id);
    }
  }
}

void DictationKeyedService::UpdateAudioLevel(float audio_level) {
  if (session_) {
    session_->controller_.UpdateAudioLevel(audio_level);
  }
}

}  // namespace dictation
