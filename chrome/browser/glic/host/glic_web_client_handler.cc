// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_web_client_handler.h"

#include <utility>
#include <variant>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/strings/pattern.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/actor/glic_actor_task_manager.h"
#include "chrome/browser/glic/common/glic_navigation.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_manager.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/glic_settings_util.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_provider.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/host/context/glic_tab_data_observer.h"
#include "chrome/browser/glic/host/context/glic_tab_favicon_observer.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_annotation_manager.h"
#include "chrome/browser/glic/host/glic_assistant_switcher.h"
#include "chrome/browser/glic/host/glic_client_data_storage.h"
#include "chrome/browser/glic/host/glic_drive_picker_types.h"
#include "chrome/browser/glic/host/glic_script_tool_rejection_handler.h"
#include "chrome/browser/glic/host/glic_skills_manager.h"
#include "chrome/browser/glic/host/glic_synthetic_trial_manager.h"
#include "chrome/browser/glic/host/glic_web_client_access.h"
#include "chrome/browser/glic/host/glic_web_client_responsiveness_monitor.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/host/page_metadata_manager.h"
#include "chrome/browser/glic/media/glic_media_link_helper.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_api_metrics.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_fre_store.h"
#include "chrome/browser/glic/public/glic_instance_metrics_backwards_compatibility.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/service/glic_actuation_locality_tracker.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_features.h"
#include "chrome/browser/glic/widget/browser_conditions.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/permissions/system/system_permission_settings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/safe_browsing/safe_browsing_service.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_page_handler.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/optimization_guide/core/model_quality/model_quality_util.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/content/browser/interstitials/ui_manager.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/security_interstitials/core/unsafe_resource.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/page_context.h"
#include "components/send_tab_to_self/send_tab_to_self_entry.h"
#include "components/send_tab_to_self/send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#include "components/subscription_eligibility/ai_subscription_tier_names.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/display/screen.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/unguessable_token.h"
#include "chrome/browser/feedback/system_logs/chrome_system_logs_fetcher.h"
#include "chrome/browser/glic/glic_hotkey.h"
#include "chrome/browser/glic/host/context/glic_focused_browser_manager.h"
#include "chrome/browser/glic/host/glic_drive_picker_manager.h"
#include "chrome/browser/glic/host/glic_tools_desktop.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#include "chrome/browser/media/audio_ducker.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "google_apis/gaia/gaia_id.h"
#else
#include "base/android/device_info.h"
#include "chrome/browser/glic/android/glic_tab_picker_bridge.h"
#endif

namespace mojo {

// Specializes a Mojo EqualsTraits to allow equality checks of SkBitmaps, so
// that `FocusedTabData` can be compared for equality. Given the unoptimized
// nature of the image comparison logic, this trait is being made available only
// within this compilation unit.
// TODO(b/426792593): avoid a glic-specific specialization here.
template <>
struct EqualsTraits<::SkBitmap> {
  static bool Equals(const ::SkBitmap& a, const ::SkBitmap& b) {
    return glic::FaviconEquals(a, b);
  }
};

}  // namespace mojo

namespace glic {

namespace {

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
BASE_FEATURE(kEnableGlicAiAvatarRing, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)

mojom::GetContextResultPtr LogErrorAndUnwrapContextResult(
    base::OnceCallback<void(GlicGetContextFromTabError)> error_logger,
    GlicGetContextResult result) {
  if (!result.has_value()) {
    std::move(error_logger).Run(result.error().error_code);
    return mojom::GetContextResult::NewErrorReason(result.error().message);
  }
  return std::move(result.value());
}

mojom::GetImageBytesResultPtr LogErrorAndUnwrapImageBytesResult(
    base::OnceCallback<void(GlicGetContextFromTabError)> error_logger,
    GlicGetImageBytesResult result) {
  if (!result.has_value()) {
    std::move(error_logger).Run(result.error().error_code);
    return mojom::GetImageBytesResult::NewErrorReason(result.error().message);
  }

  auto converted_result = mojom::ImageBytesResult::New();
  converted_result->bytes = std::move(result.value()->image_bytes);

  converted_result->image_info = mojom::ImageInfo::New();
  const blink::mojom::AIPageContentImageInfoPtr& image_info =
      result.value()->image_info;
  if (image_info) {
    converted_result->image_info->caption = image_info->image_caption;
    if (image_info->source_origin) {
      converted_result->image_info->source_origin = image_info->source_origin;
    }
    converted_result->image_info->url = image_info->url;
    converted_result->image_info->mime_type = image_info->mime_type;
  }
  return mojom::GetImageBytesResult::NewImageBytes(std::move(converted_result));
}

GlicUnpinTrigger FromMojomUnpinTrigger(mojom::UnpinTrigger trigger) {
  switch (trigger) {
    case mojom::UnpinTrigger::kWebClientUnknown:
      return GlicUnpinTrigger::kWebClientUnknown;
    case mojom::UnpinTrigger::kCandidatesToggle:
      return GlicUnpinTrigger::kCandidatesToggle;
    case mojom::UnpinTrigger::kChip:
      return GlicUnpinTrigger::kChip;
    case mojom::UnpinTrigger::kActuation:
      return GlicUnpinTrigger::kActuation;
  }
}

bool IsValidTabForSendTabToSelf(tabs::TabInterface* tab,
                                const Profile* profile) {
  if (!tab) {
    return false;
  }
  if (!tab->GetContents() || tab->GetContents()->IsBeingDestroyed()) {
    return false;
  }
  // Reject tabs belonging to another profile or an off-the-record window.
  if (tab->GetProfile() != profile) {
    return false;
  }
  return true;
}

// Monitors the panel state and the browser widget state. Emits an event any
// time the active state changes.
// inactive = (panel hidden) || (panel attached) && (window not active)
class ActiveStateCalculator {
 public:
  // Observes changes to active state.
  class Observer : public base::CheckedObserver {
   public:
    virtual void ActiveStateChanged(bool is_active) = 0;
  };

  explicit ActiveStateCalculator(Host* host) : host_(host) {
    panel_state_subscription_ =
        host_->instance().GetPanelState().AddObserverAndNotify(
            base::BindRepeating(&ActiveStateCalculator::PanelStateChanged,
                                base::Unretained(this)));
    // Calculate state immediately to avoid having an outdated state before
    // calc_timer_ triggers recalculation and any observers are attached.
    RecalculateAndNotify();
  }
  ~ActiveStateCalculator() = default;

  bool IsActive() const { return is_active_; }
  void AddObserver(Observer* observer) { observers_.AddObserver(observer); }
  void RemoveObserver(Observer* observer) {
    observers_.RemoveObserver(observer);
  }

 private:
  void PanelStateChanged(const glic::mojom::PanelState& panel_state) {
    panel_state_kind_ = panel_state.kind;
    if (panel_state_kind_ != glic::mojom::PanelStateKind::kHidden) {
      RecalculateAndNotify();
    } else {
      // Only delay hidden state. This ensures visible state is applied
      // immediately.
      PostRecalcAndNotify();
    }
  }
  // Calls RecalculateAndNotify after a short delay. This is required to prevent
  // transient states from being emitted.
  void PostRecalcAndNotify() {
    calc_timer_.Start(
        FROM_HERE, base::Milliseconds(10),
        base::BindRepeating(&ActiveStateCalculator::RecalculateAndNotify,
                            base::Unretained(this)));
  }

  void RecalculateAndNotify() {
    if (Calculate() != is_active_) {
      is_active_ = !is_active_;
      observers_.Notify(&Observer::ActiveStateChanged, is_active_);
    }
  }

  bool Calculate() {
    // TODO(b:444463509): Implement better calculation.
    return panel_state_kind_ != glic::mojom::PanelStateKind::kHidden;
  }

  base::OneShotTimer calc_timer_;

  raw_ptr<Host> host_;
  base::ObserverList<Observer> observers_;
  glic::mojom::PanelStateKind panel_state_kind_;
  base::CallbackListSubscription panel_state_subscription_;
  bool is_active_ = false;
};

class BrowserIsOpenCalculator : public BrowserCollectionObserver {
 public:
  class Observer : public base::CheckedObserver {
   public:
    virtual void BrowserIsOpenChanged(bool browser_is_open) = 0;
  };

  explicit BrowserIsOpenCalculator(Profile* profile, Observer* observer)
      : profile_(profile) {
    browser_collection_observation_.Observe(
        GlobalBrowserCollection::GetInstance());
    GlobalBrowserCollection::GetInstance()->ForEach(
        [this](BrowserWindowInterface* browser) {
          OnBrowserCreated(browser);
          return true;
        });
    // Don't notify observer during construction.
    observer_ = observer;
  }
  ~BrowserIsOpenCalculator() override = default;

  void OnBrowserCreated(BrowserWindowInterface* browser) override {
    if (browser->GetProfile() == profile_) {
      UpdateBrowserCount(1);
    }
  }
  void OnBrowserClosed(BrowserWindowInterface* browser) override {
    if (browser->GetProfile() == profile_) {
      UpdateBrowserCount(-1);
    }
  }

  bool IsOpen() const { return open_browser_count_ > 0; }

 private:
  void UpdateBrowserCount(int delta) {
    bool was_open = IsOpen();
    open_browser_count_ += delta;
    bool is_open = IsOpen();
    if (was_open != is_open && observer_) {
      observer_->BrowserIsOpenChanged(is_open);
    }
  }
  // Profile outlives this class. The glic web contents is torn down along
  // with GlicKeyedService, which is tied to the profile.
  raw_ptr<Profile> profile_;
  raw_ptr<Observer> observer_ = nullptr;
  int open_browser_count_ = 0;

  base::ScopedObservation<BrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};
};

// Does time-based debouncing and cache-based deduping of FocusedTabData
// updates.
// TODO(b/424242331): Debouncing & deduping should happen closer to where
// focused tab updates are generated.
// TODO(b/424242331): This logic should be moved to a separate file and be
// made more generic and configurable.
class DebouncerDeduper {
 public:
  using DataCallback = void(glic::mojom::FocusedTabDataPtr);

  DebouncerDeduper(base::TimeDelta debounce_delay,
                   int max_debounces,
                   base::RepeatingCallback<DataCallback> callback)
      : max_debounces_(max_debounces),
        update_callback_(callback),
        debounce_timer_(FROM_HERE,
                        debounce_delay,
                        base::BindRepeating(&DebouncerDeduper::MaybeSendUpdate,
                                            base::Unretained(this))),
        remaining_debounces_(max_debounces_) {}
  ~DebouncerDeduper() = default;

  void HandleUpdate(const glic::mojom::FocusedTabDataPtr data) {
    next_data_candidate_ = data.Clone();
    if (remaining_debounces_ > 0) {
      remaining_debounces_--;
      debounce_timer_.Reset();
    }
  }

 private:
  void MaybeSendUpdate() {
    if (next_data_candidate_ != last_sent_data_) {
      last_sent_data_ = next_data_candidate_->Clone();
      update_callback_.Run(std::move(next_data_candidate_));
    }
    next_data_candidate_ = nullptr;
    remaining_debounces_ = max_debounces_;
  }

  const int max_debounces_;
  base::RepeatingCallback<DataCallback> update_callback_;
  base::RetainingOneShotTimer debounce_timer_;
  int remaining_debounces_;
  glic::mojom::FocusedTabDataPtr last_sent_data_;
  glic::mojom::FocusedTabDataPtr next_data_candidate_;
};

}  // namespace

// WARNING: One instance of this class is created per WebUI navigated to
// chrome://glic. The design and implementation of this class, which plumbs
// events through GlicKeyedService to other components, relies on the assumption
// that there is exactly 1 WebUI instance. If this assumption is ever violated
// then many classes will break.
class GlicWebClientHandler
    : public mojom::WebClientHandler,
      public GlicWebClientAccess,
      public BrowserAttachObserver,
      public ActiveStateCalculator::Observer,
      public BrowserIsOpenCalculator::Observer,
      public GlicClientDataStorage::Observer,
      public GlicWebClientResponsivenessMonitor::Delegate {
 public:
  explicit GlicWebClientHandler(
      Host* host,
      content::BrowserContext* browser_context,
      mojo::PendingReceiver<mojom::WebClientHandler> receiver,
      WebClientDisconnectCallback disconnect_callback,
      WebClientStateChangedCallback state_changed_callback)
      : profile_(Profile::FromBrowserContext(browser_context)),
        metric_reporter_(profile_),
        host_(host),
        glic_service_(
            GlicKeyedServiceFactory::GetGlicKeyedService(browser_context)),
        window_controller_(&glic_service_->instance_coordinator()),
        pref_service_(profile_->GetPrefs()),
        active_state_calculator_(host),
        browser_is_open_calculator_(profile_, this),
        receiver_(this, std::move(receiver)),
        disconnect_callback_(std::move(disconnect_callback)),
        state_changed_callback_(std::move(state_changed_callback)),
        annotation_manager_(
            std::make_unique<GlicAnnotationManager>(glic_service_, host)) {
    VLOG(1) << "Glic [WebClientHandler] Constructor";
    receiver_.set_disconnect_handler(base::BindOnce(
        &GlicWebClientHandler::OnDisconnected, base::Unretained(this)));
    active_state_calculator_.AddObserver(this);
  }

  ~GlicWebClientHandler() override {
    VLOG(1) << "Glic [WebClientHandler] Destructor";
    responsiveness_monitor_.reset();
    SetState(mojom::WebClientState::kUninitialized);
    active_state_calculator_.RemoveObserver(this);
    if (web_client_) {
      Uninstall();
    }
    CancelDrivePicker();
  }

  // GlicWebClientResponsivenessMonitor::Delegate implementation.
  void CheckResponsive(base::OnceClosure callback) override {
    if (web_client_) {
      web_client_->CheckResponsive(std::move(callback));
    }
  }

  Host& host() { return *host_; }
  GlicSharingManagerInternal& GetSharingManagerInternal() {
    return host().GetSharingManagerInternal();
  }

  void LogApiRequest(GlicHostApiRequestId request_type_id) {
    LogApiRequestCount(request_type_id,
                       mojom::GlicRequestEvent::kRequestReceived);
    if (!active_state_calculator_.IsActive()) {
      LogApiRequestCount(
          request_type_id,
          mojom::GlicRequestEvent::kRequestReceivedWhileInactive);
    }
  }

  template <typename... Args>
  base::OnceCallback<void(Args...)> WrapCallbackToLogApiRequestWithLatency(
      GlicHostApiRequestId request_type_id,
      base::OnceCallback<void(Args...)> callback) {
    LogApiRequest(request_type_id);
    return WrapCallbackToLogApiRequestLatency(request_type_id,
                                              std::move(callback));
  }

  // glic::mojom::WebClientHandler implementation.
  void SwitchConversation(glic::mojom::ConversationInfoPtr info,
                          SwitchConversationCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSwitchConversation);
    host().SwitchConversation(std::move(info), std::move(callback));
  }

  void RegisterConversation(glic::mojom::ConversationInfoPtr info,
                            RegisterConversationCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kRegisterConversation);
    host().instance_delegate().RegisterConversation(std::move(info),
                                                    std::move(callback));
  }

  void UpdateConversationStatus(mojom::ConversationStatusPtr status) override {
    LogApiRequest(GlicHostApiRequestId::kUpdateConversationStatus);
    has_explicit_conversation_status_ = true;
    host().instance_delegate().OnConversationStatusChanged(
        std::move(status),
        Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  }

  void OpenLinkInPopup(const ::GURL& url,
                       int32_t popup_width,
                       int32_t popup_height) override {
    if (!url.SchemeIsHTTPOrHTTPS()) {
      return;
    }

    content::WebContents* parent_web_contents = host_->active_web_contents();
    if (!parent_web_contents) {
      return;
    }
    gfx::NativeView native_view = parent_web_contents->GetContentNativeView();
    const display::Display& display =
        display::Screen::Get()->GetDisplayNearestView(native_view);
    const gfx::Rect work_area = display.work_area();

    // Calculate the center coordinates.
    const int x = work_area.x() + (work_area.width() - popup_width) / 2;
    const int y = work_area.y() + (work_area.height() - popup_height) / 2;

    std::unique_ptr<NavigateParams> params = std::make_unique<NavigateParams>(
        profile_, url, ui::PAGE_TRANSITION_LINK);
    params->disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
    params->opened_by_another_window = true;
    params->window_features.bounds = gfx::Rect(x, y, popup_width, popup_height);
    glic::NavigateAsync(std::move(params), base::DoNothing());
  }

  void ReportApiRequestCount(int32_t request_type_id,
                             glic::mojom::GlicRequestEvent event) override {
    LogApiRequestCount(request_type_id, event);
  }

  void ReportApiRequestLatency(const std::string& request_type,
                               base::TimeDelta latency) override {
    if (request_type.empty()) {
      return;
    }
    // Not split: recorded on every API call across many ApiRequestType
    // variants; see go/geic-metrics-split.
    base::UmaHistogramTimes(
        base::StrCat({"Glic.Api.RequestHostLatency.", request_type}), latency);
  }

  void RecordSparseValue(const std::string& name, int32_t value) override {
    if (name.empty()) {
      return;
    }
    base::UmaHistogramSparse(name, value);
  }

  void WebClientCreated(
      ::mojo::PendingRemote<glic::mojom::WebClient> web_client,
      WebClientCreatedCallback callback) override {
    LogApiRequestCount(GlicHostApiRequestId::kWebClientCreated);
    VLOG(1) << "Glic [WebClientHandler] WebClientCreated";
    web_client_.Bind(std::move(web_client));
    web_client_.set_disconnect_handler(base::BindOnce(
        &GlicWebClientHandler::OnDisconnected, base::Unretained(this)));
    SetState(mojom::WebClientState::kWarmed);

    page_metadata_manager_ =
        std::make_unique<PageMetadataManager>(profile_, web_client_.get());

    // Listen for changes to prefs.
    pref_change_registrar_.Init(pref_service_);
    pref_change_registrar_.Add(
        prefs::kGlicMicrophoneEnabled,
        base::BindRepeating(&GlicWebClientHandler::OnPrefChanged,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kGlicGeolocationEnabled,
        base::BindRepeating(&GlicWebClientHandler::OnPrefChanged,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kGlicTabContextEnabled,
        base::BindRepeating(&GlicWebClientHandler::OnPrefChanged,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kGlicClosedCaptioningEnabled,
        base::BindRepeating(&GlicWebClientHandler::OnPrefChanged,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kGlicDefaultTabContextEnabled,
        base::BindRepeating(&GlicWebClientHandler::OnPrefChanged,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        glic::prefs::kGlicFileUploadAllowed,
        base::BindRepeating(&GlicWebClientHandler::OnPrefChanged,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kGlicZoomLevel,
        base::BindRepeating(&GlicWebClientHandler::OnPrefChanged,
                            base::Unretained(this)));
    if (base::FeatureList::IsEnabled(features::kGlicClientDataStorage)) {
      client_storage_observation_.Observe(
          &glic_service_->client_data_storage());
    }
    if (glic_service_->provider_spec().IsActuationSupported()) {
      web_actuation_pref_subscription_ =
          glic_service_->enabling().RegisterOnUserEnabledActuationOnWebChanged(
              base::BindRepeating(
                  &GlicWebClientHandler::OnUserEnabledActuationOnWebChanged,
                  base::Unretained(this)));
    }
    consent_subscription_ =
        glic_service_->enabling().RegisterOnConsentChanged(base::BindRepeating(
            &GlicWebClientHandler::OnConsentChanged, base::Unretained(this)));
    panel_state_subscription_ =
        host().instance().GetPanelState().AddObserver(base::BindRepeating(
            &GlicWebClientHandler::PanelStateChanged, base::Unretained(this)));

    if (base::FeatureList::IsEnabled(
            features::kGlicTabFocusDataDedupDebounce)) {
      const base::TimeDelta debounce_delay =
          base::Milliseconds(features::kGlicTabFocusDataDebounceDelayMs.Get());
      const int max_debounces = features::kGlicTabFocusDataMaxDebounces.Get();
      debouncer_deduper_ = std::make_unique<DebouncerDeduper>(
          debounce_delay, max_debounces,
          base::BindRepeating(
              &GlicWebClientHandler::NotifyWebClientFocusedTabChanged,
              base::Unretained(this)));
    }

    focus_changed_subscription_ =
        GetSharingManagerInternal().AddFocusedTabChangedCallback(
            base::BindRepeating(&GlicWebClientHandler::OnFocusedTabChanged,
                                base::Unretained(this)));

    pinned_tabs_changed_subscription_ =
        GetSharingManagerInternal().AddPinnedTabsChangedCallback(
            base::BindRepeating(&GlicWebClientHandler::OnPinningChanged,
                                base::Unretained(this)));

    pinned_tab_data_changed_subscription_ =
        GetSharingManagerInternal().AddPinnedTabDataChangedCallback(
            base::BindRepeating(&GlicWebClientHandler::OnPinnedTabDataChanged,
                                base::Unretained(this)));

    focus_data_changed_subscription_ =
        GetSharingManagerInternal().AddFocusedTabDataChangedCallback(
            base::BindRepeating(&GlicWebClientHandler::OnFocusedTabDataChanged,
                                base::Unretained(this)));

    system_permission_settings_observation_ =
        system_permission_settings::Observe(base::BindRepeating(
            &GlicWebClientHandler::OnOsPermissionSettingChanged,
            base::Unretained(this)));

    if (glic_service_->provider_spec().IsActuationSupported() &&
        base::FeatureList::IsEnabled(features::kGlicActor)) {
      // CallbackListSubscription prevents these callbacks from being invoked
      // when this object is destructed.
      act_on_web_capability_changed_subscription_ =
          glic_service_->AddActOnWebCapabilityChangedCallback(
              base::BindRepeating(
                  &GlicWebClientHandler::NotifyActOnWebCapabilityChanged,
                  base::Unretained(this)));
    }

    actuation_locality_changed_subscription_ =
        host()
            .instance_delegate()
            .actuation_locality_tracker()
            .AddLocalityChangedCallback(base::BindRepeating(
                &GlicWebClientHandler::NotifyActuationLocalityChanged,
                base::Unretained(this)));

    auto state = glic::mojom::WebClientInitialState::New();
    PopulateGlobalClientInitialState(state.get(), profile_);

    state->panel_state = host().instance().GetPanelState()->Clone();
    state->actuation_locality = host()
                                    .instance_delegate()
                                    .actuation_locality_tracker()
                                    .GetCurrentState();

    state->focused_tab_data =
        CreateFocusedTabData(GetSharingManagerInternal().GetFocusedTabData());
    state->can_attach = ComputeCanAttach();
    state->panel_is_active = active_state_calculator_.IsActive();

    OnPinningChanged(GetSharingManagerInternal().GetPinnedTabs());

    state->browser_is_open = browser_is_open_calculator_.IsOpen();
    state->instance_is_active = host().instance().IsActive();

    local_state_pref_change_registrar_.Init(g_browser_process->local_state());
#if !BUILDFLAG(IS_ANDROID)  // NEEDS_ANDROID_IMPL
    local_state_pref_change_registrar_.Add(
        prefs::kGlicLauncherHotkey,
        base::BindRepeating(&GlicWebClientHandler::OnLocalStatePrefChanged,
                            base::Unretained(this)));
#endif

    std::move(callback).Run(std::move(state));
  }

  mojom::WebClient* web_client() override { return web_client_.get(); }
  mojom::WebClientState web_client_state() const override { return state_; }

  void WebClientInitializeFailed() override {
    host().WebClientInitializeFailed();
    SetState(mojom::WebClientState::kError);
  }

  void WebClientInitialized() override {
    LogApiRequestCount(GlicHostApiRequestId::kWebClientInitialized);
    VLOG(1) << "Glic [WebClientHandler] WebClientInitialized";
    host().WebClientInitialized();
    SetState(mojom::WebClientState::kResponsive);
    responsiveness_monitor_ =
        std::make_unique<GlicWebClientResponsivenessMonitor>(
            this, host_->GetGuestMainFrame(),
            base::BindRepeating(&GlicWebClientHandler::OnResponsivenessChanged,
                                base::Unretained(this)));
    responsiveness_monitor_->Start();
  }

  void CreateTab(const ::GURL& url,
                 glic::mojom::CreateTabOptionsPtr create_options,
                 CreateTabCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kCreateTab);
    bool open_in_background = create_options->open_in_background;
    std::optional<int32_t> window_id = create_options->window_id;
    if (auto* tab = GetSharingManagerInternal().GetFocusedTabData().focus()) {
      const bool replaced =
          GlicMediaLinkHelper(tab->GetContents()).MaybeReplaceNavigation(url);
      metric_reporter_.RecordBoolean("MaybeReplaceNavigation.Result", replaced);
      if (replaced) {
        std::move(callback).Run(nullptr);
        return;
      }
    }
    host().instance_delegate().CreateTab(url, open_in_background, window_id,
                                         std::move(callback));
  }

  void ActivateTabWithUrl(const ::GURL& exact_url,
                          glic::mojom::ActivateTabOptionsPtr options,
                          ActivateTabWithUrlCallback callback) override {
    LogApiRequestCount(GlicHostApiRequestId::kActivateTabWithUrl);
    tabs::TabInterface* exact_match_tab = nullptr;
    tabs::TabInterface* pattern_match_tab = nullptr;
    std::string pattern_str = options ? options->pattern : "";

    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [&](BrowserWindowInterface* browser) {
          if (browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL ||
              browser->GetProfile() != profile_) {
            return true;
          }
          TabListInterface* tab_list = TabListInterface::From(browser);
          if (!tab_list) {
            return true;
          }
          for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
            if (tab->GetURL().EqualsIgnoringRef(exact_url)) {
              exact_match_tab = tab;
              return false;
            }
            if (!pattern_match_tab && !pattern_str.empty() &&
                base::MatchPattern(tab->GetURL().spec(), pattern_str)) {
              pattern_match_tab = tab;
            }
          }
          return true;
        });

    tabs::TabInterface* found_tab =
        exact_match_tab ? exact_match_tab : pattern_match_tab;

    if (found_tab) {
      const tabs::TabHandle tab_handle = found_tab->GetHandle();
      BrowserWindowInterface* browser = found_tab->GetBrowserWindowInterface();
      if (browser && browser->GetWindow()) {
        browser->GetWindow()->Activate();
      }
      tabs::TabInterface* const tab_to_activate = tab_handle.Get();
      if (!tab_to_activate) {
        std::move(callback).Run(nullptr);
        return;
      }
      if (BrowserWindowInterface* active_browser =
              tab_to_activate->GetBrowserWindowInterface()) {
        if (TabListInterface* tab_list =
                TabListInterface::From(active_browser)) {
          tab_list->ActivateTab(tab_handle);
        }
      }
      mojom::TabDataPtr tab_data = CreateTabData(tab_to_activate);
      std::move(callback).Run(std::move(tab_data));
      return;
    }

    std::optional<int32_t> win_id =
        options ? options->fallback_window_id : std::nullopt;
    host().instance_delegate().CreateTab(
        exact_url, /*open_in_background=*/false, win_id, std::move(callback),
        /*show_side_panel=*/false);
  }

  void OpenGlicSettingsPage(mojom::OpenSettingsOptionsPtr options) override {
    LogApiRequestCount(GlicHostApiRequestId::kOpenGlicSettingsPage);
    std::string_view metric_suffix;
    switch (options->highlightField) {
      case mojom::SettingsPageField::kOsHotkey:
        ::glic::OpenGlicKeyboardShortcutSetting(profile_);
        metric_suffix = "OsHotkey";
        break;
      case mojom::SettingsPageField::kOsEntrypointToggle:
        ::glic::OpenGlicOsToggleSetting(profile_);
        metric_suffix = "OsEntrypointToggle";
        break;
      case mojom::SettingsPageField::kLocationPermission:
        ::glic::OpenGlicLocationSetting(profile_);
        metric_suffix = "LocationPermission";
        break;
      case mojom::SettingsPageField::kNone:  // Default value.
        ::glic::OpenGlicSettingsPage(profile_);
        metric_suffix = "Default";
        break;
    }
    base::RecordComputedAction(
        base::StrCat({"GlicSessionSettingsOpened.", metric_suffix}));
  }

  void OpenPasswordManagerSettingsPage() override {
    LogApiRequestCount(GlicHostApiRequestId::kOpenPasswordManagerSettingsPage);
    if (!base::FeatureList::IsEnabled(
            features::kGlicOpenPasswordManagerSettingsPageApi)) {
      return;
    }
    ::glic::OpenPasswordManagerSettingsPage(profile_);
  }

  void OpenContactInfoSettingsPage() override {
    LogApiRequestCount(GlicHostApiRequestId::kOpenContactInfoSettingsPage);
    if (!base::FeatureList::IsEnabled(
            features::kGlicOpenContactInfoSettingsPageApi)) {
      return;
    }
    ::glic::OpenContactInfoSettingsPage(profile_);
  }

  void ClosePanel() override {
    LogApiRequestCount(GlicHostApiRequestId::kClosePanel);
    host().ClosePanel();
  }

  void ClosePanelAndShutdown() override {
    LogApiRequestCount(GlicHostApiRequestId::kClosePanelAndShutdown);
    host().ClosePanel();
  }

  void AttachPanel() override {
    LogApiRequestCount(GlicHostApiRequestId::kAttachPanel);
    host().AttachPanel();
  }

  void DetachPanel() override {
    if (!GlicEnabling::IsLiveAndFloatyEnabledForProfile(profile_)) {
      receiver_.ReportBadMessage(
          "Client should not call DetachPanel when live and floaty are not "
          "supported.");
      return;
    }
    LogApiRequestCount(GlicHostApiRequestId::kDetachPanel);
    host().DetachPanel();
  }

  void ShowProfilePicker() override {
    LogApiRequestCount(GlicHostApiRequestId::kShowProfilePicker);
    glic::GlicProfileManager::GetInstance()->ShowProfilePicker();
  }

  void ShowDrivePicker(glic::mojom::DrivePickerOptionsPtr options,
                       ShowDrivePickerCallback callback) override {
    if (!glic_service_->provider_spec().SupportsFeature(
            GlicFeature::kDrivePicker)) {
      receiver_.ReportBadMessage(
          "Client should not call ShowDrivePicker when the Drive picker "
          "feature is not supported.");
      return;
    }
    LogApiRequest(GlicHostApiRequestId::kShowDrivePicker);
    // Never drop the callback (e.g. if the handler is destroyed while the
    // picker is open); resolve with an empty list (cancelled) instead.
    callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
        std::move(callback), mojom::DrivePickerResult::NewFiles(
                                 std::vector<GlicDriveFileSelection>()));
#if !BUILDFLAG(IS_ANDROID)
    auto* manager = glic_service_->drive_picker_manager();
    if (!manager) {
      std::move(callback).Run(mojom::DrivePickerResult::NewErrorReason(
          GlicDrivePickerError::kUnsupported));
      return;
    }
    const bool is_panel_showing = host_->GetPrimaryWebClient() == this &&
                                  host_->instance().GetPanelState()->kind !=
                                      mojom::PanelStateKind::kHidden;
    const GaiaId expected_gaia(options->account_id);
    manager->ShowDrivePicker(
        drive_picker_owner_token_, expected_gaia, is_panel_showing,
        host_->active_web_contents(),
        base::BindOnce(
            [](ShowDrivePickerCallback cb,
               base::expected<std::vector<GlicDriveFileSelection>,
                              GlicDrivePickerError> result) {
              if (!result.has_value()) {
                std::move(cb).Run(
                    mojom::DrivePickerResult::NewErrorReason(result.error()));
                return;
              }
              std::move(cb).Run(
                  mojom::DrivePickerResult::NewFiles(std::move(*result)));
            },
            std::move(callback)));
#else
    std::move(callback).Run(mojom::DrivePickerResult::NewErrorReason(
        GlicDrivePickerError::kUnsupported));
#endif
  }

  void OnModeChange(glic::mojom::WebClientMode new_mode) override {
    LogApiRequest(GlicHostApiRequestId::kOnModeChange);
    host().OnInteractionModeChange(new_mode);
  }

  void OnMicrophoneStatusChange(glic::mojom::MicrophoneStatus status) override {
    LogApiRequest(GlicHostApiRequestId::kOnMicrophoneStatusChange);
    host().OnMicrophoneStatusChanged(status);
  }

  void ResizeWidget(const gfx::Size& size,
                    base::TimeDelta duration,
                    ResizeWidgetCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kResizeWindow);
    host().ResizePanel(size, duration, std::move(callback));
  }

  void GetModelQualityClientId(
      GetModelQualityClientIdCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kGetModelQualityClientId);
    auto* local_state = g_browser_process->local_state();
    std::string client_id =
        optimization_guide::GetOrCreateGlicModelQualityClientId(local_state);
    std::move(callback).Run(std::move(client_id));
  }

  // TODO(b/576030201): Decide whether GEiC tab context sharing (focused/tab
  // context, pinning, image bytes) should be gated on GEiC FRE completion.
  // Today GEiC uses the same checks as consumer Glic, which don't depend on FRE
  // consent.
  void GetContextFromFocusedTab(
      glic::mojom::TabContextOptionsPtr options,
      GetContextFromFocusedTabCallback callback) override {
    callback = WrapCallbackToLogApiRequestWithLatency(
        GlicHostApiRequestId::kGetContextFromFocusedTab, std::move(callback));
    FocusedTabData ftd = GetSharingManagerInternal().GetFocusedTabData();
    if (ftd.unfocused_tab()) {
      CHECK(!ftd.focus());
      // Fail early if the active tab is un-focusable.
      host().instance_metrics().LogGetContextFromFocusedTabError(
          GlicGetContextFromTabError::kPermissionDenied);
      std::move(callback).Run(
          mojom::GetContextResult::NewErrorReason("permission denied"));
      return;
    }

    tabs::TabInterface* tab = ftd.focus();
    if (tab) {
      host().instance_metrics().DidRequestContextFromFocusedTab();
    }
    auto tab_handle = tab ? tab->GetHandle() : tabs::TabHandle::Null();
    GetSharingManagerInternal().GetContextFromTab(
        tab_handle, *options,
        base::BindOnce(
            &LogErrorAndUnwrapContextResult,
            base::BindOnce(
                &GlicInstanceMetrics::LogGetContextFromFocusedTabError,
                host().instance_metrics().GetWeakPtr()))
            .Then(std::move(callback)));
  }

  void GetContextFromTab(int32_t tab_id,
                         glic::mojom::TabContextOptionsPtr options,
                         GetContextFromTabCallback callback) override {
    callback = WrapCallbackToLogApiRequestWithLatency(
        GlicHostApiRequestId::kGetContextFromTab, std::move(callback));
    // Extra activation gating is done in this function.
    host().instance_metrics().DidRequestContextFromTab();
    GetSharingManagerInternal().GetContextFromTab(
        tabs::TabHandle(tab_id), *options,
        base::BindOnce(
            &LogErrorAndUnwrapContextResult,
            base::BindOnce(&GlicInstanceMetrics::LogGetContextFromTabError,
                           host().instance_metrics().GetWeakPtr()))
            .Then(std::move(callback)));
  }

  void GetImageBytesFromTab(int32_t tab_id,
                            const std::string& document_id,
                            int32_t dom_node_id,
                            GetImageBytesFromTabCallback callback) override {
    callback = WrapCallbackToLogApiRequestWithLatency(
        GlicHostApiRequestId::kGetImageBytesFromTab, std::move(callback));
    GetSharingManagerInternal().GetImageBytes(
        tabs::TabHandle(tab_id), document_id, dom_node_id,
        base::BindOnce(
            &LogErrorAndUnwrapImageBytesResult,
            base::BindOnce(&GlicInstanceMetrics::LogGetImageBytesFromTabError,
                           host().instance_metrics().GetWeakPtr()))
            .Then(std::move(callback)));
  }

  void SetMaximumNumberOfPinnedTabs(
      uint32_t num_tabs,
      SetMaximumNumberOfPinnedTabsCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSetMaximumNumberOfPinnedTabs);
    uint32_t effective_max =
        GetSharingManagerInternal().SetMaxPinnedTabs(num_tabs);
    std::move(callback).Run(effective_max);
  }

  void PinTabs(const std::vector<int32_t>& tab_ids,
               mojom::PinTabsOptionsPtr options,
               PinTabsCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kPinTabs);
    std::vector<tabs::TabHandle> tab_handles;
    for (auto tab_id : tab_ids) {
      tab_handles.push_back(tabs::TabHandle(tab_id));
    }
    GlicPinTrigger trigger = GlicPinTrigger::kWebClientUnknown;
    if (options) {
      switch (options->pin_trigger) {
        case mojom::PinTrigger::kWebClientUnknown:
          trigger = GlicPinTrigger::kWebClientUnknown;
          break;
        case mojom::PinTrigger::kCandidatesToggle:
          trigger = GlicPinTrigger::kCandidatesToggle;
          break;
        case mojom::PinTrigger::kAtMention:
          trigger = GlicPinTrigger::kAtMention;
          break;
        case mojom::PinTrigger::kActuation:
          trigger = GlicPinTrigger::kActuation;
          break;
      }
    }
    std::move(callback).Run(
        GetSharingManagerInternal().PinTabs(tab_handles, trigger));
  }

  void UnpinTabs(const std::vector<int32_t>& tab_ids,
                 mojom::UnpinTabsOptionsPtr options,
                 UnpinTabsCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kUnpinTabs);
    std::vector<tabs::TabHandle> tab_handles;
    for (auto tab_id : tab_ids) {
      tab_handles.push_back(tabs::TabHandle(tab_id));
    }
    GlicUnpinTrigger trigger = GlicUnpinTrigger::kWebClientUnknown;
    if (options) {
      trigger = FromMojomUnpinTrigger(options->unpin_trigger);
    }
    std::move(callback).Run(
        GetSharingManagerInternal().UnpinTabs(tab_handles, trigger));
  }

  void UnpinAllTabs(mojom::UnpinTabsOptionsPtr options) override {
    LogApiRequest(GlicHostApiRequestId::kUnpinAllTabs);
    GlicUnpinTrigger trigger = GlicUnpinTrigger::kWebClientUnknown;
    if (options) {
      trigger = FromMojomUnpinTrigger(options->unpin_trigger);
    }
    GetSharingManagerInternal().UnpinAllTabs(trigger);
  }

  void OpenPinnedTabPicker(
      mojom::OpenPinnedTabPickerOptionsPtr options,
      mojom::WebClientHandler::OpenPinnedTabPickerCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kOpenPinnedTabPicker);
#if BUILDFLAG(IS_ANDROID)
    if (base::android::device_info::is_desktop()) {
      std::move(callback).Run();
      return;
    }

    content::WebContents* web_contents = host().active_web_contents();
    ui::WindowAndroid* window_android =
        web_contents ? web_contents->GetTopLevelNativeWindow() : nullptr;
    if (!window_android) {
      DUMP_WILL_BE_NOTREACHED();
      std::move(callback).Run();
      return;
    }

    GlicTabPickerBridge::OpenTabPicker(window_android,
                                       GetSharingManagerInternal().GetWeakPtr(),
                                       std::move(callback));
#else
    std::move(callback).Run();
#endif
  }

  void CreateActorHandler(
      mojo::PendingReceiver<mojom::ActorHandler> receiver,
      mojo::PendingRemote<mojom::ActorClient> client) override {
    if (!glic_service_->provider_spec().IsActuationSupported()) {
      return;
    }
    auto* actor_task_manager = host().instance().GetActorTaskManager();
    if (!actor_task_manager) {
      return;
    }
    actor_task_manager->Bind(std::move(receiver), std::move(client));
  }

  void CreateExperimentalTriggeringClient(
      mojo::PendingRemote<mojom::ExperimentalTriggeringClient> client)
      override {
    if (!glic_service_->provider_spec().SupportsFeature(
            GlicFeature::kExperimentalTriggering)) {
      return;
    }
    if (auto* manager =
            host().instance_delegate().GetExperimentalTriggeringManager()) {
      manager->Bind(std::move(client));
    }
  }

  void CreateAnnotationHandler(
      mojo::PendingReceiver<mojom::AnnotationHandler> receiver) override {
    if (!base::FeatureList::IsEnabled(features::kGlicScrollTo)) {
      receiver_.ReportBadMessage(
          "CreateAnnotationHandler cannot be called without GlicScrollTo "
          "enabled.");
      return;
    }
    annotation_manager_->Bind(std::move(receiver));
  }

  void CreateSkillsHandler(
      mojo::PendingReceiver<mojom::SkillsHandler> receiver,
      mojo::PendingRemote<mojom::SkillsClient> client) override {
    host().instance_delegate().skills_manager().Bind(std::move(receiver),
                                                     std::move(client));
  }

  void CreateZeroStateSuggestionsHandler(
      mojo::PendingReceiver<mojom::ZeroStateSuggestionsHandler> receiver)
      override {
    host().instance_delegate().CreateZeroStateSuggestionsHandler(
        std::move(receiver));
  }

  void CreateAiOverlayTools(
      mojo::PendingReceiver<ai_overlay_dialog::mojom::AiOverlayTools> receiver)
      override {
#if !BUILDFLAG(IS_ANDROID)
    if (!GetGlicProviderSpec(profile_).SupportsFeature(
            GlicFeature::kDynamicChromeTools)) {
      // Dropping `receiver` disconnects the client's remote.
      return;
    }
    ai_overlay_tools_ =
        CreateAiOverlayToolsForGlic(profile_, std::move(receiver));
#endif
  }

  void CreateGeminiEnterpriseHandler(
      mojo::PendingReceiver<mojom::GeminiEnterpriseHandler> receiver) override {
    host().instance_delegate().CreateGeminiEnterpriseHandler(
        std::move(receiver));
  }

  void SetClientStorageItem(const std::string& key,
                            const std::optional<std::string>& value,
                            SetClientStorageItemCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSetClientStorageItem);
    if (base::FeatureList::IsEnabled(features::kGlicClientDataStorage)) {
      // Suppress `OnClientStorageItemChanged()` on this handler while mutating
      // storage so we don't send a redundant `NotifyClientStorageItemChanged`
      // back to the client that originated the write. Other open Glic instances
      // still receive the notification.
      base::AutoReset<bool> ignore(&ignore_client_storage_pref_change_, true);
      glic_service_->client_data_storage().SetItem(key, value);
    }
    std::move(callback).Run();
  }

  void ClearClientStorage(ClearClientStorageCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kClearClientStorage);
    if (base::FeatureList::IsEnabled(features::kGlicClientDataStorage)) {
      // Suppress `OnClientStorageCleared()` on this handler while clearing
      // storage so we don't send a redundant `NotifyClientStorageCleared` back
      // to the client that originated the clear. Other open Glic instances
      // still receive the notification.
      base::AutoReset<bool> ignore(&ignore_client_storage_pref_change_, true);
      glic_service_->client_data_storage().Clear();
    }
    std::move(callback).Run();
  }

  void SetGuestUrlQueryParam(const std::string& key,
                             const std::optional<std::string>& value,
                             SetGuestUrlQueryParamCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSetGuestUrlQueryParam);
    glic::SetGuestUrlQueryParam(profile_, key, value);
    std::move(callback).Run();
  }

  void GetSendTabToSelfDevices(
      GetSendTabToSelfDevicesCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kGetSendTabToSelfDevices);
    send_tab_to_self::SendTabToSelfSyncService* const service =
        SendTabToSelfSyncServiceFactory::GetForProfile(profile_);
    send_tab_to_self::SendTabToSelfModel* const model =
        service ? service->GetSendTabToSelfModel() : nullptr;
    if (!model || !model->IsReady()) {
      std::move(callback).Run({});
      return;
    }

    std::vector<syncer::RemoteDeviceInfo> devices =
        model->GetTargetDeviceInfoSortedList();
    std::vector<mojom::SendTabToSelfDevicePtr> result;
    result.reserve(devices.size());
    for (syncer::RemoteDeviceInfo& info : devices) {
      auto device = mojom::SendTabToSelfDevice::New();
      device->device_guid = std::move(info.cache_guid);
      device->device_name = std::move(info.device_name);
      switch (info.form_factor) {
        case syncer::DeviceInfo::FormFactor::kDesktop:
          device->form_factor = mojom::FormFactor::kDesktop;
          break;
        case syncer::DeviceInfo::FormFactor::kPhone:
          device->form_factor = mojom::FormFactor::kPhone;
          break;
        case syncer::DeviceInfo::FormFactor::kTablet:
          device->form_factor = mojom::FormFactor::kTablet;
          break;
        default:
          device->form_factor = mojom::FormFactor::kUnknown;
          break;
      }
      device->last_updated_time = info.last_updated_timestamp;
      result.push_back(std::move(device));
    }
    std::move(callback).Run(std::move(result));
  }

  void SendTabToSelf(mojom::SendTabToSelfRequestPtr request,
                     SendTabToSelfCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSendTabToSelf);
    // Exactly one of `url` or `tab_id` must be specified.
    if (request->url.has_value() == request->tab_id.has_value()) {
      std::move(callback).Run(mojom::SendTabToSelfErrorReason::kInvalidRequest);
      return;
    }

    send_tab_to_self::SendTabToSelfSyncService* const service =
        SendTabToSelfSyncServiceFactory::GetForProfile(profile_);
    send_tab_to_self::SendTabToSelfModel* const model =
        service ? service->GetSendTabToSelfModel() : nullptr;
    if (!model || !model->IsReady()) {
      std::move(callback).Run(mojom::SendTabToSelfErrorReason::kModelNotReady);
      return;
    }

    std::optional<syncer::RemoteDeviceInfo> target_device =
        model->GetTargetDeviceInfo(request->target_device_guid);
    if (!target_device) {
      std::move(callback).Run(
          mojom::SendTabToSelfErrorReason::kTargetDeviceNotFound);
      return;
    }

    // 1. Custom URL: send the specified URL directly (e.g. a link or citation
    // from a model response that is not open in a tab).
    if (request->url.has_value()) {
      if (!send_tab_to_self::SendTabToSelfEntry::IsValidUrl(*request->url)) {
        std::move(callback).Run(mojom::SendTabToSelfErrorReason::kInvalidUrl);
        return;
      }
      model->SendEntry(*request->url, request->title.value_or(""),
                       request->target_device_guid,
                       send_tab_to_self::PageContext(),
                       send_tab_to_self::NavigationHistory(), base::DoNothing(),
                       send_tab_to_self::ShareEntryPoint::kGlic);
      // Note: Returning std::nullopt indicates that the entry was queued in the
      // local SendTabToSelfModel; actual delivery to the target device depends
      // on sync/network connectivity.
      std::move(callback).Run(std::nullopt);
      return;
    }

    // 2. Explicit tab ID: send the specified tab.
    CHECK(request->tab_id.has_value());
    tabs::TabInterface* tab = tabs::TabHandle(*request->tab_id).Get();
    if (!IsValidTabForSendTabToSelf(tab, profile_)) {
      std::move(callback).Run(mojom::SendTabToSelfErrorReason::kTabNotFound);
      return;
    }

    content::WebContents* web_contents = tab->GetContents();
    const GURL target_url = web_contents->GetLastCommittedURL();
    if (!send_tab_to_self::SendTabToSelfEntry::IsValidUrl(target_url)) {
      std::move(callback).Run(mojom::SendTabToSelfErrorReason::kInvalidUrl);
      return;
    }

    const std::string target_title =
        base::UTF16ToUTF8(web_contents->GetTitle());
    send_tab_to_self::SendTabToSelfPageHandler* handler =
        send_tab_to_self::SendTabToSelfPageHandler::GetOrCreateForWebContents(
            web_contents);
#if BUILDFLAG(IS_ANDROID)
    // On Android, the confirmation toast lives in Java
    // (SendTabToSelfCoordinator), while native callers pass base::DoNothing().
    base::OnceCallback<void(send_tab_to_self::SendTabToSelfResult)>
        commit_confirmation = base::DoNothing();
#else
    auto commit_confirmation =
        base::BindOnce(&send_tab_to_self::OnSendTabToDeviceComplete,
                       web_contents->GetWeakPtr(), target_device->device_name,
                       target_device->form_factor);
#endif
    handler->SendTabToDevice(request->target_device_guid, target_url,
                             target_title, std::move(commit_confirmation),
                             send_tab_to_self::ShareEntryPoint::kGlic);
    std::move(callback).Run(std::nullopt);
  }

  void ActivateTab(int32_t tab_id) override {
    LogApiRequest(GlicHostApiRequestId::kActivateTab);
    tabs::TabInterface* tab = tabs::TabHandle(tab_id).Get();
    if (!tab) {
      return;
    }
    content::WebContents* contents = tab->GetContents();
    if (!contents) {
      return;
    }

    host().instance_metrics().OnActivateTabFromInstance(tab);
    contents->GetDelegate()->ActivateContents(contents);
  }

  void CaptureRegion(mojo::PendingRemote<mojom::CaptureRegionObserver> observer,
                     mojom::CaptureRegionParamsPtr params) override {
    LogApiRequest(GlicHostApiRequestId::kSubscribeToCaptureRegion);
#if !BUILDFLAG(IS_ANDROID)  // NEEDS_ANDROID_IMPL: CaptureRegion (b/494315475)
    std::optional<int32_t> tab_id =
        params ? std::optional<int32_t>(params->tab_id) : std::nullopt;
    mojom::TabContextOptionsPtr tab_context_options =
        params ? std::move(params->options) : nullptr;
    tabs::TabInterface* tab = nullptr;
    if (tab_id.has_value()) {
      tab = tabs::TabHandle(*tab_id).Get();
    } else {
      const FocusedTabData& focus =
          GetSharingManagerInternal().GetFocusedTabData();
      // Prioritize the focused tab, but fall back to the unfocused tab if one
      // is available. This is useful in cases where the active tab is not
      // "focusable" by Glic (e.g. chrome:// pages).
      tab = focus.is_focus() ? focus.focus() : focus.unfocused_tab();
    }
    bool capture_region_handoff =
        params ? params->capture_region_handoff : false;
    SelectionOverlayController::CaptureRegion(
        tab, GetSharingManagerInternal(), std::move(observer),
        std::move(tab_context_options), capture_region_handoff);
#else
    NOTIMPLEMENTED();
#endif
  }

  void DeleteCapturedRegion(int32_t tab_id,
                            const base::UnguessableToken& id) override {
    LogApiRequest(GlicHostApiRequestId::kDeleteCapturedRegion);
#if !BUILDFLAG(IS_ANDROID)  // NEEDS_ANDROID_IMPL: CaptureRegion (b/494315475)
    tabs::TabInterface* tab = tabs::TabHandle(tab_id).Get();
    if (!tab) {
      return;
    }
    if (tab->GetProfile() != profile_) {
      return;
    }
    if (auto* web_contents = tab->GetContents()) {
      if (auto* selection_overlay_controller =
              SelectionOverlayController::FromTabWebContents(web_contents)) {
        selection_overlay_controller->DeleteRegion(id,
                                                   /*is_using_keyboard=*/false);
      }
    }
#else
    NOTIMPLEMENTED();
#endif
  }

  void SetAudioDucking(bool enabled,
                       SetAudioDuckingCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSetAudioDucking);
    // NEEDS_ANDROID_IMPL: AudioDucking not in android build.
#if !BUILDFLAG(IS_ANDROID)
    content::RenderFrameHost* guest_frame = host_->GetGuestMainFrame();
    if (!guest_frame) {
      std::move(callback).Run(false);
      return;
    }
    AudioDucker* audio_ducker =
        AudioDucker::GetOrCreateForPage(guest_frame->GetPage());
    std::move(callback).Run(enabled ? audio_ducker->StartDuckingOtherAudio()
                                    : audio_ducker->StopDuckingOtherAudio());
#else
    std::move(callback).Run(false);
#endif
  }

  void SetMinimumPanelSize(const gfx::Size& size) override {
    LogApiRequest(GlicHostApiRequestId::kSetMinimumWidgetSize);
    host().SetMinimumWidgetSize(size);
  }

  void EnableDragResize(bool enabled) override {
    LogApiRequest(GlicHostApiRequestId::kEnableDragResize);
    host().SetDragResizeEnabled(enabled);
  }

  void SetMicrophonePermissionState(
      bool enabled,
      SetMicrophonePermissionStateCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSetMicrophonePermissionState);
    pref_service_->SetBoolean(prefs::kGlicMicrophoneEnabled, enabled);
    if (enabled) {
      base::RecordAction(
          base::UserMetricsAction("GlicMicrophonePermissionEnabled"));
    } else {
      base::RecordAction(
          base::UserMetricsAction("GlicMicrophonePermissionDisabled"));
    }
    std::move(callback).Run();
  }

  void SetLocationPermissionState(
      bool enabled,
      SetLocationPermissionStateCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSetLocationPermissionState);
    pref_service_->SetBoolean(prefs::kGlicGeolocationEnabled, enabled);
    if (enabled) {
      base::RecordAction(
          base::UserMetricsAction("GlicLocationPermissionEnabled"));
    } else {
      base::RecordAction(
          base::UserMetricsAction("GlicLocationPermissionDisabled"));
    }
    std::move(callback).Run();
  }

  void SetTabContextPermissionState(
      bool enabled,
      SetTabContextPermissionStateCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSetTabContextPermissionState);
    pref_service_->SetBoolean(prefs::kGlicTabContextEnabled, enabled);
    if (enabled) {
      base::RecordAction(
          base::UserMetricsAction("GlicTabContextPermissionEnabled"));
    } else {
      base::RecordAction(
          base::UserMetricsAction("GlicTabContextPermissionDisabled"));
    }
    std::move(callback).Run();
  }

  void SetClosedCaptioningSetting(
      bool enabled,
      SetClosedCaptioningSettingCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSetClosedCaptioningSetting);
    pref_service_->SetBoolean(prefs::kGlicClosedCaptioningEnabled, enabled);
    if (enabled) {
      base::RecordAction(
          base::UserMetricsAction("GlicClosedCaptioningEnabled"));
    } else {
      base::RecordAction(
          base::UserMetricsAction("GlicClosedCaptioningDisabled"));
    }
    std::move(callback).Run();
  }

  void SetActuationOnWebSetting(
      bool enabled,
      SetActuationOnWebSettingCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSetActuationOnWebSetting);
    if (!glic_service_->provider_spec().IsActuationSupported()) {
      std::move(callback).Run();
      return;
    }
    glic_service_->enabling().SetUserEnabledActuationOnWeb(enabled);
    base::RecordAction(
        enabled ? base::UserMetricsAction("GlicUserEnabledActuationOnWeb")
                : base::UserMetricsAction("GlicUserDisabledActuationOnWeb"));
    std::move(callback).Run();
  }

  void ShouldAllowMediaPermissionRequest(
      ShouldAllowMediaPermissionRequestCallback callback) override {
    std::move(callback).Run(
        pref_service_->GetBoolean(prefs::kGlicMicrophoneEnabled) &&
        host().IsWidgetShowing(this));
  }

  void ShouldAllowGeolocationPermissionRequest(
      ShouldAllowGeolocationPermissionRequestCallback callback) override {
    std::move(callback).Run(
        pref_service_->GetBoolean(prefs::kGlicGeolocationEnabled) &&
        host().IsWidgetShowing(this));
  }

  void SetContextAccessIndicator(bool enabled) override {
    LogApiRequestCount(GlicHostApiRequestId::kSetContextAccessIndicator);
    host().SetContextAccessIndicator(enabled);
  }

  void GetUserProfileInfo(GetUserProfileInfoCallback callback) override {
    callback = WrapCallbackToLogApiRequestWithLatency(
        GlicHostApiRequestId::kGetUserProfileInfo, std::move(callback));
    ProfileAttributesEntry* entry =
        g_browser_process->profile_manager()
            ->GetProfileAttributesStorage()
            .GetProfileAttributesWithPath(profile_->GetPath());
    auto* identity_manager =
        IdentityManagerFactory::GetForProfileIfExists(profile_);
    if (!entry || !identity_manager) {
      std::move(callback).Run(nullptr);
      return;
    }

    // ChromeOS doesn't support multi-profile, so `entry` would not be populated
    // with the correct user information. However, all profile entries are
    // populated from IdentityManager, which is supported on all platforms.
    const auto account_info =
        identity_manager->FindExtendedAccountInfoByGaiaId(entry->GetGAIAId());

    auto result = glic::mojom::UserProfileInfo::New();

    result->display_name = account_info.GetFullName().value_or("");
    result->email = account_info.GetEmail();
    result->given_name = account_info.GetGivenName().value_or("");

    policy::ManagementService* management_service =
        policy::ManagementServiceFactory::GetForProfile(profile_);
    result->is_managed =
        management_service && management_service->IsAccountManaged();

#if BUILDFLAG(IS_CHROMEOS)
    // ChromeOS doesn't support profile, so local profile name and custom
    // profile avatar are not supported. Instead, we will just use the user
    // account avatar.
    auto icon = account_info.GetAvatarImage();
    if (icon.has_value()) {
      result->avatar_icon = icon->AsBitmap();
    }
#else
    result->local_profile_name =
        base::UTF16ToUTF8(entry->GetLocalProfileName());
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
    result->has_avatar_ring =
        base::FeatureList::IsEnabled(kEnableGlicAiAvatarRing) &&
        GetAvatarAiDecoration(profile_).show_decoration;
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)

    // TODO(crbug.com/382794680): Determine the correct size.
    gfx::Image icon = entry->GetAvatarIcon(512);
    if (!icon.IsEmpty()) {
      result->avatar_icon = icon.AsBitmap();
    }
#endif  //  BUILDFLAG(IS_CHROMEOS)
    std::move(callback).Run(std::move(result));
  }

  void SyncCookies(SyncCookiesCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kRefreshSignInCookies);
    std::move(callback).Run(true);
  }

  void ClientErrorDialogStateChanged(
      std::optional<glic::mojom::ClientErrorDialogType> shown_dialog_type)
      override {
    if (shown_dialog_type) {
      metric_reporter_.RecordEnumeration("Api.Client.ErrorDialogShown",
                                         *shown_dialog_type);
    }
  }

  void ReportClientTransientError(
      mojo_base::mojom::AbslStatusCode status_code) override {
    metric_reporter_.RecordSparse("Api.Client.TransientError",
                                  static_cast<int>(status_code));
  }

  void ProcessCounterAbuseVerdict(
      int32_t tab_id,
      mojom::CounterAbuseVerdictPtr verdict) override {
    LogApiRequest(GlicHostApiRequestId::kProcessCounterAbuseVerdict);
    if (!base::FeatureList::IsEnabled(
            features::kGlicProcessCounterAbuseVerdict)) {
      return;
    }
    if (!safe_browsing::IsSafeBrowsingEnabled(*pref_service_)) {
      return;
    }
    if (!verdict || !verdict->sb_verdict_result) {
      metric_reporter_.RecordEnumeration(
          "Api.ProcessCounterAbuseVerdict.Result",
          GlicProcessCounterAbuseVerdictResult::kInvalidVerdict);
      return;
    }
    if (!verdict->sb_verdict_result->show_interstitial) {
      metric_reporter_.RecordEnumeration(
          "Api.ProcessCounterAbuseVerdict.Result",
          GlicProcessCounterAbuseVerdictResult::kNoInterstitialRequested);
      return;
    }

    tabs::TabInterface* tab = tabs::TabHandle(tab_id).Get();
    if (!tab) {
      return;
    }
    content::WebContents* contents = tab->GetContents();
    if (!contents) {
      return;
    }
    GURL active_url = contents->GetVisibleURL();
    if (GURL(verdict->sb_verdict_result->url) != active_url) {
      metric_reporter_.RecordEnumeration(
          "Api.ProcessCounterAbuseVerdict.Result",
          GlicProcessCounterAbuseVerdictResult::kUrlMismatch);
      return;
    }
    if (!g_browser_process->safe_browsing_service()) {
      return;
    }
    safe_browsing::BaseUIManager* ui_manager =
        g_browser_process->safe_browsing_service()->ui_manager().get();
    if (ui_manager) {
      security_interstitials::UnsafeResource resource;
      resource.url = GURL(verdict->sb_verdict_result->url);
      resource.original_url = GURL(verdict->sb_verdict_result->url);
      resource.threat_source = safe_browsing::ThreatSource::GLIC_COUNTER_ABUSE;

      switch (verdict->sb_verdict_result->threat_type) {
        case mojom::SbThreatType::kSocialEngineering:
          resource.threat_type =
              safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_PHISHING;
          break;
        case mojom::SbThreatType::kMalware:
          resource.threat_type =
              safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_MALWARE;
          break;
        case mojom::SbThreatType::kUnwantedSoftware:
          resource.threat_type =
              safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_UNWANTED;
          break;
        default:
          metric_reporter_.RecordEnumeration(
              "Api.ProcessCounterAbuseVerdict.Result",
              GlicProcessCounterAbuseVerdictResult::kUnsupportedThreatType);
          return;
      }

      content::RenderFrameHost* primary_main_frame =
          contents->GetPrimaryMainFrame();
      if (primary_main_frame) {
        const content::GlobalRenderFrameHostId primary_main_frame_id =
            primary_main_frame->GetGlobalId();
        resource.rfh_locator = security_interstitials::UnsafeResourceLocator::
            CreateForRenderFrameToken(
                primary_main_frame_id.child_id.value(),
                primary_main_frame->GetFrameToken().value());
      }

      if (ui_manager->IsAllowlisted(
              resource.url, resource.rfh_locator, resource.navigation_id,
              resource.threat_type, resource.threat_source) ||
          safe_browsing::IsURLAllowlistedByPolicy(resource.url,
                                                  *pref_service_)) {
        metric_reporter_.RecordEnumeration(
            "Api.ProcessCounterAbuseVerdict.Result",
            GlicProcessCounterAbuseVerdictResult::
                kInterstitialSkippedAllowlist);
      } else {
        metric_reporter_.RecordEnumeration(
            "Api.ProcessCounterAbuseVerdict.Result",
            GlicProcessCounterAbuseVerdictResult::kSuccess);
        metric_reporter_.RecordEnumeration(
            "Api.ProcessCounterAbuseVerdict.ThreatType",
            verdict->sb_verdict_result->threat_type);
        ui_manager->DisplayBlockingPage(resource);
      }
    }
  }

  void ReportScriptToolRejections(
      std::vector<mojom::ScriptToolRejectionPtr> rejections) override {
    LogApiRequest(GlicHostApiRequestId::kReportScriptToolRejections);
    glic::ReportScriptToolRejections(*profile_, rejections);
  }

  void OnOptinImpression() override {
    LogApiRequest(GlicHostApiRequestId::kOnOptinImpression);
    host().instance_metrics().OnOptinImpression();
  }

  void OnOptinRejected() override {
    LogApiRequest(GlicHostApiRequestId::kOnOptinRejected);
    host().instance_metrics().OnOptinRejected();
  }

  void OnUserInputHeldForOnboarding() override {
    LogApiRequest(GlicHostApiRequestId::kOnUserInputHeldForOnboarding);
    host().instance_metrics().OnUserInputHeldForOnboarding();
  }

  void OnInputFocused() override {
    LogApiRequest(GlicHostApiRequestId::kOnInputFocused);
    host().instance_metrics().OnInputFocused();
  }

  void OnUserInputSubmitted(mojom::WebClientMode mode,
                            mojom::PromptType prompt_type) override {
    LogApiRequest(GlicHostApiRequestId::kOnUserInputSubmitted);
    host().instance_metrics_backwards_compatibility().OnUserInputSubmitted(
        mode, prompt_type);

    // TODO(crbug.com/462769104): move this to a non-metrics API.
    GetSharingManagerInternal().OnConversationTurnSubmitted();
    host().instance_delegate().OnUserInputSubmitted(mode, prompt_type);
    if (mode != mojom::WebClientMode::kAudio) {
      MaybeSynthesizeConversationStatus(
          mojom::ConversationStatus::NewResponding(std::monostate{}));
    }
  }

  void OnContextUploadStarted() override {
    LogApiRequest(GlicHostApiRequestId::kOnContextUploadStarted);
    host().instance_metrics().OnContextUploadStarted();
  }

  void OnContextUploadCompleted() override {
    LogApiRequest(GlicHostApiRequestId::kOnContextUploadCompleted);
    host().instance_metrics().OnContextUploadCompleted();
  }

  void OnReaction(mojom::MetricUserInputReactionType reaction_type) override {
    LogApiRequest(GlicHostApiRequestId::kOnReaction);
    host().instance_metrics().OnReaction(reaction_type);
  }

  void OnResponseStarted() override {
    LogApiRequest(GlicHostApiRequestId::kOnResponseStarted);
    host().instance_metrics().OnResponseStarted();
    host().instance_metrics().RecordAttachedContextTabCount(
        GetSharingManagerInternal().GetNumPinnedTabs());
    host().instance_delegate().OnResponseStarted();
    MaybeSynthesizeConversationStatus(
        mojom::ConversationStatus::NewResponding(std::monostate{}));
  }

  void OnResponseStopped(mojom::OnResponseStoppedDetailsPtr details) override {
    LogApiRequest(GlicHostApiRequestId::kOnResponseStopped);
    mojom::ResponseStopCause cause = mojom::ResponseStopCause::kUnknown;
    if (details) {
      cause = details->cause;
    }
    host().instance_metrics().OnResponseStopped(cause);
    host().instance_delegate().OnResponseStopped(cause);
    switch (cause) {
      case mojom::ResponseStopCause::kUser:
        MaybeSynthesizeConversationStatus(
            mojom::ConversationStatus::NewIdle(std::monostate{}));
        break;
      case mojom::ResponseStopCause::kOther:
        MaybeSynthesizeConversationStatus(
            mojom::ConversationStatus::NewError(std::monostate{}));
        break;
      case mojom::ResponseStopCause::kUnknown:
        MaybeSynthesizeConversationStatus(
            mojom::ConversationStatus::NewResponseReady(std::monostate{}));
        break;
    }
  }

  void OnSessionTerminated() override {
    LogApiRequest(GlicHostApiRequestId::kOnSessionTerminated);
    host().instance_metrics().OnSessionTerminated();
  }

  void OnTurnCompleted(glic::mojom::WebClientModel model,
                       base::TimeDelta duration) override {
    LogApiRequest(GlicHostApiRequestId::kOnTurnCompleted);
    host().instance_metrics().OnTurnCompleted(model, duration);
  }

  void OnResponseRated(bool positive) override {
    LogApiRequest(GlicHostApiRequestId::kOnResponseRated);
    host().instance_metrics().OnResponseRated(positive);
  }

  void OnClosedCaptionsShown() override {
    LogApiRequest(GlicHostApiRequestId::kOnClosedCaptionsShown);
    host().instance_metrics().LogClosedCaptionsShown();
  }

  void OnActionSubmitted(bool is_retry) override {
    LogApiRequest(GlicHostApiRequestId::kOnActionSubmitted);
    host().instance_metrics().OnActionSubmitted(is_retry);
    MaybeSynthesizeConversationStatus(
        mojom::ConversationStatus::NewResponding(std::monostate{}));
  }

  void OnTooltipImpression(mojom::TooltipImpressionType impression) override {
    LogApiRequest(GlicHostApiRequestId::kOnTooltipImpression);
    host().instance_metrics().OnTooltipImpression(impression);
  }

  void OnTooltipHidden() override {
    LogApiRequest(GlicHostApiRequestId::kOnTooltipHidden);
    host().instance_metrics().OnTooltipHidden();
  }

  void SwitchAssistant(mojom::SwitchAssistantOptionsPtr options,
                       SwitchAssistantCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSwitchAssistant);
    glic::SwitchAssistant(*profile_, options->target, std::move(callback));
  }

  void SetSyntheticExperimentState(const std::string& trial_name,
                                   const std::string& group_name) override {
    LogApiRequest(GlicHostApiRequestId::kSetSyntheticExperimentState);
    g_browser_process->GetFeatures()
        ->glic_synthetic_trial_manager()
        ->SetSyntheticExperimentState(trial_name, group_name);
  }

  void OpenOsPermissionSettingsMenu(ContentSettingsType type) override {
    LogApiRequestCount(GlicHostApiRequestId::kOpenOsPermissionSettingsMenu);
    if (type != ContentSettingsType::MEDIASTREAM_MIC &&
        type != ContentSettingsType::GEOLOCATION) {
      // This will terminate the render process.
      receiver_.ReportBadMessage(
          "OpenOsPermissionSettingsMenu received for unsupported "
          "OS permission.");
      return;
    }
    system_permission_settings::OpenSystemSettings(host_->active_web_contents(),
                                                   type);
  }

  void GetOsMicrophonePermissionStatus(
      GetOsMicrophonePermissionStatusCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kGetOsMicrophonePermissionStatus);
    std::move(callback).Run(system_permission_settings::IsAllowed(
        ContentSettingsType::MEDIASTREAM_MIC));
  }

  void SubscribeToPinCandidates(
      mojom::GetPinCandidatesOptionsPtr options,
      mojo::PendingRemote<mojom::PinCandidatesObserver> observer) override {
    LogApiRequest(GlicHostApiRequestId::kSubscribeToPinCandidates);
    host().pin_candidate_provider().SubscribeToPinCandidates(
        std::move(options), std::move(observer));
  }

  void SetOnboardingCompleted() override {
    LogApiRequest(GlicHostApiRequestId::kSetOnboardingCompleted);
    host().instance_metrics().OnWebFreAccepted();
    // Before CompleteOnboarding(), so the attempt is still unconsented.
    host().instance_metrics().OnOnboardingCompleted();
    glic_service_->provider_spec().GetFreStore().CompleteOnboarding(profile_);
  }

  void SubscribeToActionFirstSuggestions(
      mojo::PendingRemote<mojom::ActionFirstSuggestionsHandler> handler)
      override {
    LogApiRequest(GlicHostApiRequestId::kSubscribeToActionFirstSuggestions);
    if (!base::FeatureList::IsEnabled(features::kGlicActionFirstSuggestions)) {
      receiver_.ReportBadMessage(
          "SubscribeToActionFirstSuggestions cannot be called without "
          "GlicActionFirstSuggestions enabled.");
      return;
    }
    mojo::RemoteSetElementId id =
        action_first_suggestions_handlers_.Add(std::move(handler));
    // Tabs are not evaluated yet, so there are never any suggestions.
    action_first_suggestions_handlers_.Get(id)->OnActionFirstSuggestionsChanged(
        nullptr);
  }

  // GlicInstanceCoordinator::StateObserver implementation.
  void PanelStateChanged(const glic::mojom::PanelState& panel_state) override {
    web_client_->NotifyPanelStateChange(panel_state.Clone());
  }

  // GlicWebClientAccess implementation.

  void FloatingPanelCanAttachChanged(bool can_attach) override {
    floating_panel_can_attach_ = can_attach;
    NotifyCanAttachChanged();
  }

  void PanelWillOpen(glic::mojom::PanelOpeningDataPtr panel_opening_data,
                     PanelWillOpenCallback done) override {
    host().SetInvocationSource(panel_opening_data->invocation_source);
    // Computed before the async hop; the Profile may be gone when the callback
    // runs.

    web_client_->NotifyPanelWillOpen(
        std::move(panel_opening_data),
        base::BindOnce(
            [](GlicMetricReporter reporter, PanelWillOpenCallback done,
               base::WeakPtr<GlicInstanceMetrics> instance_metrics,
               glic::mojom::OpenPanelInfoPtr info) {
              reporter.RecordEnumeration("Api.NotifyPanelWillOpen",
                                         info->web_client_mode);
              if (instance_metrics) {
                instance_metrics->SetWebClientMode(info->web_client_mode);
              }
              std::move(done).Run(std::move(info));
            },
            metric_reporter_, std::move(done),
            host().instance_metrics().GetWeakPtr()));
    host().instance_delegate().skills_manager().NotifyPanelOpenedOrActivated();
  }

  void PanelWasClosed(base::OnceClosure done) override {
    CancelDrivePicker();
    host().SetInvocationSource(mojom::InvocationSource::kUnsupported);
    if (web_client_) {
      web_client_->NotifyPanelWasClosed(
          mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(done)));
    } else {
      std::move(done).Run();
    }
  }

  void StopMicrophone(base::OnceClosure done) override {
    if (web_client_) {
      web_client_->StopMicrophone(std::move(done));
    } else {
      std::move(done).Run();
    }
  }

  void ManualResizeChanged(bool resizing) override {
    if (web_client_) {
      web_client_->NotifyManualResizeChanged(resizing);
    }
  }

  void NotifyAdditionalContext(mojom::AdditionalContextPtr context) override {
    if (web_client_) {
      web_client_->NotifyAdditionalContext(std::move(context));
    }
  }

  void NotifyDataTransferActionsBlocked(
      mojom::DataTransferActionsBlockedNoticePtr notice) override {
    if (web_client_) {
      web_client_->NotifyDataTransferActionsBlocked(std::move(notice));
    }
  }

  void NotifyActorTaskListRowClicked(int32_t task_id) override {
    if (web_client_) {
      web_client_->NotifyActorTaskListRowClicked(task_id);
    }
  }

  // BrowserAttachmentObserver implementation.
  void CanAttachToBrowserChanged(bool can_attach) override {
    NotifyCanAttachChanged();
  }
  // ActiveStateCalculator implementation.
  void ActiveStateChanged(bool is_active) override {
    if (web_client_) {
      web_client_->NotifyPanelActiveChange(is_active);
      if (is_active) {
        host()
            .instance_delegate()
            .skills_manager()
            .NotifyPanelOpenedOrActivated();
      }
    }
  }

  // BrowserIsOpenCalculator implementation.
  void BrowserIsOpenChanged(bool is_open) override {
    if (web_client_) {
      web_client_->NotifyBrowserIsOpenChanged(is_open);
    }
  }

  void GetZeroStateSuggestionsForFocusedTab(
      std::optional<bool> is_fre,
      GetZeroStateSuggestionsForFocusedTabCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kGetZeroStateSuggestionsForFocusedTab);
    // LINT.IfChange(GlicZeroStateSuggestionsEnabled)
    if (!IsZeroStateSuggestionsEnabled(profile_)) {
      receiver_.ReportBadMessage(
          "Client should not call "
          "GetZeroStateSuggestionsForFocusedTab "
          "without the GlicZeroStateSuggestions feature enabled.");
      return;
    }
    // LINT.ThenChange(//chrome/browser/glic/host/guest_util.cc:GlicZeroStateSuggestionsEnabled)

    // TODO(crbug.com/424472586): Pass supported tools to service from web
    // client.
    host().instance_delegate().FetchZeroStateSuggestions(is_fre.value_or(false),
                                                         /*supported_tools=*/{},
                                                         std::move(callback));
  }

  void MaybeRefreshUserStatus() override {
    LogApiRequest(GlicHostApiRequestId::kMaybeRefreshUserStatus);
    if (!base::FeatureList::IsEnabled(features::kGlicUserStatusCheck) ||
        !features::kGlicUserStatusRefreshApi.Get()) {
      receiver_.ReportBadMessage(
          "Client should not call MaybeRefreshUserStatus without the "
          "GlicUserStatusCheck feature enabled with the refresh API.");
      return;
    }
    glic_service_->enabling().UpdateUserStatusWithThrottling();
  }

  void IsDebuggerAttached(IsDebuggerAttachedCallback callback) override {
    content::RenderFrameHost* guest_main_frame = host_->GetGuestMainFrame();
    if (!guest_main_frame) {
      std::move(callback).Run(false);
      return;
    }
    content::WebContents* guest_web_contents =
        content::WebContents::FromRenderFrameHost(guest_main_frame);
    std::move(callback).Run(
        content::DevToolsAgentHost::IsDebuggerAttached(guest_web_contents));
  }

  void OnOsPermissionSettingChanged(ContentSettingsType content_type,
                                    bool is_blocked) {
    // Ignore other content types.
    if (content_type == ContentSettingsType::GEOLOCATION) {
      web_client_->NotifyOsLocationPermissionStateChanged(!is_blocked);
    }
  }

  void OnPinningChanged(
      const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs) {
    std::vector<glic::mojom::TabDataPtr> tab_data;
    for (tabs::TabInterface* tab : pinned_tabs) {
      tab_data.push_back(CreateTabData(tab));
    }
    web_client_->NotifyPinnedTabsChanged(std::move(tab_data));
  }

  void SubscribeToPageMetadata(
      int32_t tab_id,
      const std::vector<std::string>& names,
      SubscribeToPageMetadataCallback callback) override {
    LogApiRequest(GlicHostApiRequestId::kSubscribeToPageMetadata);
    // TODO(b/480418718): Not sure how this happens but we sometimes get here
    // with a null page_metadata_manager_. The mojo pipe is cleared on mojo
    // disconnect and destruction (which also closes the mojo pipe) so suspect
    // this is more likely because we receive the message before the
    // WebClientCreated message is received (and thus before a manager is
    // created). This is a bandaid but better than crashing the browser.
    if (page_metadata_manager_) {
      page_metadata_manager_->SubscribeToPageMetadata(tab_id, names,
                                                      std::move(callback));
    } else {
      std::move(callback).Run(/*success=*/false);
    }
  }

  void OnPinnedTabDataChanged(const TabDataChange& change) {
    if (!change.tab_data) {
      return;
    }
    web_client_->NotifyPinnedTabDataChanged(change.tab_data->Clone());
  }

  void NotifyActOnWebCapabilityChanged(bool can_act_on_web) {
    web_client_->NotifyActOnWebCapabilityChanged(can_act_on_web);
  }

  void NotifyActuationLocalityChanged(
      const mojom::ActuationLocalityState& state) {
    if (web_client_) {
      web_client_->NotifyActuationLocalityChanged(state.Clone());
    }
  }

  void SubscribeToTabData(
      int32_t tab_id,
      ::mojo::PendingRemote<mojom::TabDataHandler> receiver) override {
    LogApiRequest(GlicHostApiRequestId::kSubscribeToTabData);
    glic_service_->tab_data_observer().SubscribeToTabData(tab_id,
                                                          std::move(receiver));
  }

  void SubscribeToTabFavicon(
      int32_t tab_id,
      ::mojo::PendingRemote<mojom::TabFaviconHandler> receiver) override {
    LogApiRequest(GlicHostApiRequestId::kSubscribeToTabFavicon);
    glic_service_->tab_favicon_observer().SubscribeToTabFavicon(
        tab_id, std::move(receiver));
  }

  void Invoke(mojom::InvokeOptionsPtr options,
              base::OnceClosure callback) override {
    web_client_->Invoke(std::move(options), std::move(callback));
  }

  void OnUserInputSubmittedForTesting(  // IN-TEST
      mojom::WebClientMode mode,
      mojom::PromptType prompt_type) override {
    OnUserInputSubmitted(mode, prompt_type);
  }

  GlicWebClientResponsivenessMonitor*
  responsiveness_monitor_for_testing()  // IN-TEST
      override {
    return responsiveness_monitor_.get();
  }

 private:
  void MaybeSynthesizeConversationStatus(mojom::ConversationStatusPtr status) {
    if (has_explicit_conversation_status_) {
      return;
    }
    host().instance_delegate().OnConversationStatusChanged(
        std::move(status),
        Host::InstanceDelegate::ConversationStatusSource::kSynthesized);
  }

  bool ComputeCanAttach() const { return floating_panel_can_attach_; }

  void NotifyCanAttachChanged() {
    if (!web_client_) {
      return;
    }
    web_client_->NotifyPanelCanAttachChange(ComputeCanAttach());
  }

  void Uninstall() {
    host().SetInvocationSource(mojom::InvocationSource::kUnsupported);
    page_metadata_manager_.reset();
    SetAudioDucking(false, base::DoNothing());
    pref_change_registrar_.Reset();
    local_state_pref_change_registrar_.Reset();
    panel_state_subscription_ = {};
    focus_changed_subscription_ = {};
    action_first_suggestions_handlers_.Clear();
    pinned_tabs_changed_subscription_ = {};
    pinned_tab_data_changed_subscription_ = {};
    actuation_locality_changed_subscription_ = {};
    web_actuation_pref_subscription_ = {};
    consent_subscription_ = {};
    client_storage_observation_.Reset();
    browser_attach_observation_.reset();
    CancelDrivePicker();
  }

  void CancelDrivePicker() {
#if !BUILDFLAG(IS_ANDROID)
    if (auto* manager = glic_service_->drive_picker_manager()) {
      manager->CancelForOwner(drive_picker_owner_token_);
    }
#endif
  }

  void SetState(mojom::WebClientState new_state) {
    if (state_ == new_state || state_ == mojom::WebClientState::kError) {
      return;
    }
    state_ = new_state;
    // Error state is terminal.
    if (state_ == mojom::WebClientState::kError) {
      if (web_client_) {
        Uninstall();
      }
    }
    if (state_changed_callback_) {
      state_changed_callback_.Run(state_);
    }
    if (state_ == mojom::WebClientState::kError) {
      if (disconnect_callback_) {
        std::move(disconnect_callback_)
            .Run(WebClientDisconnectReason::kClientError);
      }
    }
  }

  void OnResponsivenessChanged(mojom::WebClientState state) { SetState(state); }

  void OnDisconnected() {
    VLOG(1) << "Glic [WebClientHandler] OnDisconnected";
    if (state_ == mojom::WebClientState::kError) {
      return;
    }
    if (disconnect_callback_) {
      std::move(disconnect_callback_)
          .Run(WebClientDisconnectReason::kPipeDisconnected);
    }
  }

  void OnUserEnabledActuationOnWebChanged() {
    web_client_->NotifyActuationOnWebSettingChanged(
        glic_service_->enabling().GetUserEnabledActuationOnWeb());
  }

  void OnConsentChanged() {
    web_client_->NotifyOnboardingCompletedChanged(
        glic_service_->enabling().GetCompletedFre() ==
        prefs::FreStatus::kCompleted);
  }

  void OnPrefChanged(const std::string& pref_name) {
    if (pref_name == prefs::kGlicMicrophoneEnabled) {
      web_client_->NotifyMicrophonePermissionStateChanged(
          pref_service_->GetBoolean(pref_name));
    } else if (pref_name == prefs::kGlicGeolocationEnabled) {
      web_client_->NotifyLocationPermissionStateChanged(
          pref_service_->GetBoolean(pref_name));
    } else if (pref_name == prefs::kGlicTabContextEnabled) {
      web_client_->NotifyTabContextPermissionStateChanged(
          pref_service_->GetBoolean(pref_name));
    } else if (pref_name == prefs::kGlicClosedCaptioningEnabled) {
      web_client_->NotifyClosedCaptioningSettingChanged(
          pref_service_->GetBoolean(pref_name));
    } else if (pref_name == prefs::kGlicDefaultTabContextEnabled) {
      web_client_->NotifyDefaultTabContextPermissionStateChanged(
          pref_service_->GetBoolean(pref_name));
    } else if (pref_name == glic::prefs::kGlicFileUploadAllowed) {
      web_client_->NotifyFileUploadStateChanged(
          glic::prefs::GetFileUploadAllowedCapability(profile_->GetPrefs()));
    } else if (pref_name == prefs::kGlicZoomLevel) {
      web_client_->NotifyZoomLevelChanged(GetZoomFactor(pref_service_));
    } else {
      DCHECK(false) << "Unknown Glic permission pref changed: " << pref_name;
    }
  }

  // GlicClientDataStorage::Observer implementation.
  void OnClientStorageItemChanged(
      const std::string& key,
      const std::optional<std::string>& value) override {
    if (!ignore_client_storage_pref_change_) {
      web_client_->NotifyClientStorageItemChanged(key, value);
    }
  }

  void OnClientStorageCleared() override {
    if (!ignore_client_storage_pref_change_) {
      web_client_->NotifyClientStorageCleared();
    }
  }

  void OnLocalStatePrefChanged(const std::string& pref_name) {
#if !BUILDFLAG(IS_ANDROID)  // NEEDS_ANDROID_IMPL
    if (pref_name == prefs::kGlicLauncherHotkey) {
      web_client_->NotifyOsHotkeyStateChanged(GetHotkeyString());
    } else {
      CHECK(false) << "Unknown local state pref changed: " << pref_name;
    }
#endif
  }

  void OnFocusedTabChanged(const FocusedTabData& focused_tab_data) {
    MaybeNotifyFocusedTabChanged(CreateFocusedTabData(focused_tab_data));
  }

  void OnFocusedTabDataChanged(const glic::mojom::TabData* tab_data) {
    if (!tab_data) {
      return;
    }
    MaybeNotifyFocusedTabChanged(
        glic::mojom::FocusedTabData::NewFocusedTab(tab_data->Clone()));
  }

  void OnFocusedBrowserChanged(BrowserWindowInterface* browser_interface) {
    const bool is_browser_active = browser_interface != nullptr;
    NotifyInstanceActivationChanged(is_browser_active);
  }

  void NotifyInstanceActivationChanged(bool is_active) override {
    if (web_client_) {
      web_client_->NotifyInstanceActivationChanged(is_active);
    }
  }

  void MaybeNotifyFocusedTabChanged(
      glic::mojom::FocusedTabDataPtr focused_tab_data) {
    if (debouncer_deduper_) {
      debouncer_deduper_->HandleUpdate(std::move(focused_tab_data));
      return;
    }
    NotifyWebClientFocusedTabChanged(std::move(focused_tab_data));
  }

  void NotifyWebClientFocusedTabChanged(glic::mojom::FocusedTabDataPtr data) {
    web_client_->NotifyFocusedTabChanged(std::move(data));
  }

  PrefChangeRegistrar pref_change_registrar_;
  PrefChangeRegistrar local_state_pref_change_registrar_;
  raw_ptr<Profile> profile_;
  GlicMetricReporter metric_reporter_;
  raw_ptr<Host> host_;
  raw_ptr<GlicKeyedService> glic_service_;
  raw_ptr<GlicInstanceCoordinator> window_controller_;
  raw_ptr<PrefService> pref_service_;
  ActiveStateCalculator active_state_calculator_;
  BrowserIsOpenCalculator browser_is_open_calculator_;
  base::CallbackListSubscription focus_changed_subscription_;
  base::CallbackListSubscription pinned_tabs_changed_subscription_;
  base::CallbackListSubscription pinned_tab_data_changed_subscription_;
  base::CallbackListSubscription tab_data_changed_subscription_;
  base::CallbackListSubscription focus_data_changed_subscription_;
  mojo::RemoteSet<mojom::ActionFirstSuggestionsHandler>
      action_first_suggestions_handlers_;
  base::CallbackListSubscription focused_browser_changed_subscription_;
  base::CallbackListSubscription active_browser_changed_subscription_;
  base::CallbackListSubscription actor_task_state_changed_subscription_;
  base::CallbackListSubscription act_on_web_capability_changed_subscription_;
  base::CallbackListSubscription actuation_locality_changed_subscription_;
  base::CallbackListSubscription web_actuation_pref_subscription_;
  base::CallbackListSubscription consent_subscription_;
  base::ScopedObservation<GlicClientDataStorage,
                          GlicClientDataStorage::Observer>
      client_storage_observation_{this};
  base::CallbackListSubscription panel_state_subscription_;
  mojo::Receiver<mojom::WebClientHandler> receiver_;
  mojo::Remote<glic::mojom::WebClient> web_client_;
  WebClientDisconnectCallback disconnect_callback_;
  WebClientStateChangedCallback state_changed_callback_;
  mojom::WebClientState state_ = mojom::WebClientState::kUninitialized;
  std::unique_ptr<GlicWebClientResponsivenessMonitor> responsiveness_monitor_;
  std::unique_ptr<BrowserAttachObservation> browser_attach_observation_;
  const std::unique_ptr<GlicAnnotationManager> annotation_manager_;
  std::unique_ptr<system_permission_settings::ScopedObservation>
      system_permission_settings_observation_;

  std::unique_ptr<DebouncerDeduper> debouncer_deduper_;
  std::unique_ptr<PageMetadataManager> page_metadata_manager_;
  bool floating_panel_can_attach_ = false;
  bool ignore_client_storage_pref_change_ = false;
  bool has_explicit_conversation_status_ = false;
#if !BUILDFLAG(IS_ANDROID)
  std::unique_ptr<GlicToolsHolder> ai_overlay_tools_;
  const base::UnguessableToken drive_picker_owner_token_ =
      base::UnguessableToken::Create();
#endif
};

std::unique_ptr<GlicWebClientAccess> MakeGlicWebClient(
    Host* host,
    content::BrowserContext* browser_context,
    mojo::PendingReceiver<glic::mojom::WebClientHandler> receiver,
    WebClientDisconnectCallback disconnect_callback,
    WebClientStateChangedCallback state_changed_callback) {
  return std::make_unique<GlicWebClientHandler>(
      host, browser_context, std::move(receiver),
      std::move(disconnect_callback), std::move(state_changed_callback));
}

}  // namespace glic
