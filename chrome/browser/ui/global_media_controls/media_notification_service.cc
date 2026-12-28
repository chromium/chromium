// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/global_media_controls/media_notification_service.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/global_media_controls/cast_device_list_host.h"
#include "chrome/browser/ui/global_media_controls/cast_media_notification_producer.h"
#include "chrome/browser/ui/global_media_controls/media_notification_device_provider_impl.h"
#include "chrome/browser/ui/global_media_controls/presentation_request_notification_producer.h"
#include "chrome/browser/ui/media_router/cast_dialog_controller.h"
#include "chrome/browser/ui/media_router/media_router_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/buildflags.h"
#include "components/feature_engagement/public/tracker.h"
#include "components/global_media_controls/public/media_dialog_delegate.h"
#include "components/global_media_controls/public/media_item_manager.h"
#include "components/global_media_controls/public/media_item_producer.h"
#include "components/global_media_controls/public/media_session_item_producer.h"
#include "components/global_media_controls/public/supplemental_device_picker_producer.h"
#include "components/media_message_center/media_notification_item.h"
#include "components/media_router/browser/media_router_factory.h"
#include "components/media_router/browser/presentation/start_presentation_context.h"
#include "components/media_router/browser/presentation/web_contents_presentation_manager.h"
#include "components/sessions/content/session_tab_helper.h"
#include "content/public/browser/audio_service.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/media_session_service.h"
#include "content/public/browser/render_frame_host.h"
#include "media/base/media_switches.h"
#include "media/remoting/device_capability_checker.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "services/media_session/public/mojom/media_session.mojom.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/session/session_controller_impl.h"
#include "ash/shell.h"
#include "ash/system/media/media_notification_provider.h"
#include "ash/system/media/media_tray.h"
#include "ash/system/status_area_widget.h"
#include "ash/system/unified/unified_system_tray.h"
#include "ash/system/unified/unified_system_tray_bubble.h"
#include "ash/system/unified/unified_system_tray_controller.h"
#include "chromeos/ui/base/window_properties.h"
#include "chromeos/ui/base/window_state_type.h"
#include "ui/aura/window.h"
#else
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/user_education/tutorial_identifiers.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/tutorial/tutorial_service.h"
#include "ui/base/base_window.h"
#endif

namespace mojom {
using global_media_controls::mojom::DeviceListClient;
using global_media_controls::mojom::DeviceListHost;
}  // namespace mojom

namespace {

// The maximum number of actions we will record to UKM for a specific source.
constexpr int kMaxActionsRecordedToUKM = 100;

#if !BUILDFLAG(IS_CHROMEOS)
// The minimum video duration required to show the Save Video Frame IPH.
constexpr base::TimeDelta kSaveVideoFrameIphMinDuration = base::Minutes(5);

// The minimum continuous playback time before the Save Video Frame IPH can be
// shown.
constexpr base::TimeDelta kSaveVideoFrameIphPlaybackTime = base::Seconds(10);
#endif  // !BUILDFLAG(IS_CHROMEOS)

void CancelRequest(
    std::unique_ptr<media_router::StartPresentationContext> context,
    const std::string& message) {
  context->InvokeErrorCallback(blink::mojom::PresentationError(
      blink::mojom::PresentationErrorType::PRESENTATION_REQUEST_CANCELLED,
      message));
}

// Here we check to see if the WebContents is focused. Note that we can't just
// use |WebContentsObserver::OnWebContentsFocused()| and
// |WebContentsObserver::OnWebContentsLostFocus()| because focusing the
// MediaDialogView causes the WebContents to "lose focus", so we'd never be
// focused.
bool IsWebContentsFocused(content::WebContents* web_contents) {
  DCHECK(web_contents);
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  if (!browser) {
    return false;
  }
  // If the given WebContents is not in the focused window, then it's not
  // focused. Note that we know a Browser is focused because otherwise the user
  // could not interact with the MediaDialogView.
  if (GetLastActiveBrowserWindowInterfaceWithAnyProfile() != browser) {
    return false;
  }
  return browser->GetTabStripModel()->GetActiveWebContents() == web_contents;
}

content::MediaSession* g_media_session_for_test = nullptr;

content::MediaSession* GetMediaSession(content::WebContents* web_contents) {
  if (g_media_session_for_test) {
    return g_media_session_for_test;
  }
  return content::MediaSession::Get(web_contents);
}

// Returns true if `web_contents` has a default PresentationRequest and the
// active MediaSession's routed frame (if any) is same-origin with that
// request's frame origin. Since only the outermost main frame can set a
// default PresentationRequest, a MediaSession routed to a cross-origin
// subframe should not use the main frame's default PresentationRequest.
bool HasSameOriginDefaultPresentationRequest(
    content::WebContents* web_contents) {
  base::WeakPtr<media_router::WebContentsPresentationManager>
      presentation_manager =
          media_router::WebContentsPresentationManager::Get(web_contents);
  if (!presentation_manager ||
      !presentation_manager->HasDefaultPresentationRequest()) {
    return false;
  }

  auto* media_session = GetMediaSession(web_contents);
  if (!media_session) {
    return true;
  }
  content::RenderFrameHost* routed_frame = media_session->GetRoutedFrame();
  if (!routed_frame) {
    return true;
  }
  return routed_frame->GetLastCommittedOrigin().IsSameOriginWith(
      presentation_manager->GetDefaultPresentationRequest().frame_origin);
}

bool ShouldInitializeWithRemotePlaybackSource(
    content::WebContents* web_contents,
    media_session::mojom::RemotePlaybackMetadataPtr remote_playback_metadata) {
  if (!base::FeatureList::IsEnabled(media::kMediaRemotingWithoutFullscreen)) {
    return false;
  }

  // Do not initialize MediaRouterUI with RemotePlayback media source when there
  // exists a default presentation request from the same origin as the media
  // session's routed frame.
  if (HasSameOriginDefaultPresentationRequest(web_contents)) {
    return false;
  }

  if (!remote_playback_metadata) {
    return false;
  }

  if (media::remoting::ParseVideoCodec(remote_playback_metadata->video_codec) ==
          media::VideoCodec::kUnknown ||
      media::remoting::ParseAudioCodec(remote_playback_metadata->audio_codec) ==
          media::AudioCodec::kUnknown) {
    return false;
  }

  return true;
}

}  // namespace

MediaNotificationService::MediaNotificationService(Profile* profile,
                                                   bool show_from_all_profiles)
    : profile_(profile), receiver_(this) {
  item_manager_ = global_media_controls::MediaItemManager::Create();

#if BUILDFLAG(IS_CHROMEOS)
  if (auto* provider = ash::MediaNotificationProvider::Get(); provider) {
    provider_observation_.Observe(provider);
  }
#endif

  std::optional<base::UnguessableToken> source_id;
  if (!show_from_all_profiles) {
    source_id = content::MediaSession::GetSourceId(profile);
  }

  mojo::Remote<media_session::mojom::AudioFocusManager> audio_focus_remote;
  mojo::Remote<media_session::mojom::MediaControllerManager>
      controller_manager_remote;

  // Connect to receive audio focus events.
  content::GetMediaSessionService().BindAudioFocusManager(
      audio_focus_remote.BindNewPipeAndPassReceiver());

  // Connect to the controller manager so we can create media controllers for
  // media sessions.
  content::GetMediaSessionService().BindMediaControllerManager(
      controller_manager_remote.BindNewPipeAndPassReceiver());

  media_session_item_producer_ =
      std::make_unique<global_media_controls::MediaSessionItemProducer>(
          std::move(audio_focus_remote), std::move(controller_manager_remote),
          item_manager_.get(), source_id);

  // It is safe to use `base::Unretained` here because
  // `media_session_item_producer_` is owned by `this`.
  media_session_item_producer_->SetIsIdBlockedCallback(base::BindRepeating(
      &MediaNotificationService::IsIdBlocked, base::Unretained(this)));

  media_session_item_producer_->AddObserver(this);
  item_manager_->AddItemProducer(media_session_item_producer_.get());

  if (!media_router::MediaRouterEnabled(profile)) {
    return;
  }
  // CastMediaNotificationProducer is owned by
  // CastMediaNotificationProducerKeyedService in Ash.
#if !BUILDFLAG(IS_CHROMEOS)
  // base::Unretained() is safe here because `cast_notification_producer_` is
  // deleted before `item_manager_`.
  cast_notification_producer_ = std::make_unique<CastMediaNotificationProducer>(
      profile, item_manager_.get());
  item_manager_->AddItemProducer(cast_notification_producer_.get());
#endif  // !BUILDFLAG(IS_CHROMEOS)

  presentation_request_notification_producer_ =
      std::make_unique<PresentationRequestNotificationProducer>(
          base::BindRepeating(
              &MediaNotificationService::HasActiveNotificationsForWebContents,
              base::Unretained(this)),
          content::MediaSession::GetSourceId(profile));

  auto* item_manager = GetMediaItemManagerForSupplementalDevicePickerProducer();
  if (item_manager) {
    supplemental_device_picker_producer_ = std::make_unique<
        global_media_controls::SupplementalDevicePickerProducer>(item_manager);
    item_manager->AddItemProducer(supplemental_device_picker_producer_.get());
    SetDevicePickerProvider(supplemental_device_picker_producer_->PassRemote());
  }
}

#if BUILDFLAG(IS_CHROMEOS)
void MediaNotificationService::ShowDialogAsh(
    std::unique_ptr<media_router::StartPresentationContext> context) {
  auto* web_contents = content::WebContents::FromRenderFrameHost(
      content::RenderFrameHost::FromID(
          context->presentation_request().render_frame_host_id));
  // Do not open Ash tray bubbles (MediaTray or Quick Settings) from a
  // trusted-pinned (locked fullscreen) window.
  if (web_contents) {
    if (aura::Window* const window = web_contents->GetTopLevelNativeWindow();
        window && window->GetProperty(chromeos::kWindowStateTypeKey) ==
                      chromeos::WindowStateType::kTrustedPinned) {
      CancelRequest(std::move(context),
                    "Presentation is not allowed in locked fullscreen.");
      return;
    }
  }
  OnStartPresentationContextCreated(std::move(context));
  auto routes = media_router::WebContentsPresentationManager::Get(web_contents)
                    ->GetMediaRoutes();
  std::string item_id;
  if (!routes.empty()) {
    // When `routes` is not empty, we'd ideally set `item_id` to be the ID of a
    // MediaRoute so that we'd only show the corresponding notification item.
    item_id = routes.begin()->media_route_id();
  } else {
    item_id = content::MediaSession::GetRequestIdFromWebContents(web_contents)
                  .ToString();
  }

  // Keep Media Tray pinned to use a separate widget in kiosk sessions because
  // the Unified System Tray bubble is not available.
  if (ash::Shell::Get()->session_controller()->IsRunningInAppMode()) {
    ash::MediaTray::SetPinnedToShelf(true);
  }

  if (ash::MediaTray::IsPinnedToShelf()) {
    ash::StatusAreaWidget::ForWindow(ash::Shell::Get()->GetPrimaryRootWindow())
        ->media_tray()
        ->ShowBubbleWithItem(item_id);
  } else {
    ash::UnifiedSystemTray* tray =
        ash::StatusAreaWidget::ForWindow(
            ash::Shell::Get()->GetPrimaryRootWindow())
            ->unified_system_tray();
    tray->ShowBubble();
    tray->bubble()
        ->unified_system_tray_controller()
        ->ShowMediaControlsDetailedView(
            global_media_controls::GlobalMediaControlsEntryPoint::kPresentation,
            item_id);
  }
}

void MediaNotificationService::OnMediaNotificationProviderWillBeDestroyed() {
  if (supplemental_device_picker_producer_) {
    if (auto* item_manager =
            GetMediaItemManagerForSupplementalDevicePickerProducer()) {
      item_manager->RemoveItemProducer(
          supplemental_device_picker_producer_.get());
    }
    supplemental_device_picker_producer_.reset();
  }
  provider_observation_.Reset();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

MediaNotificationService::~MediaNotificationService() {
  media_session_item_producer_->RemoveObserver(this);
  item_manager_->RemoveItemProducer(media_session_item_producer_.get());

  if (supplemental_device_picker_producer_) {
    if (auto* item_manager =
            GetMediaItemManagerForSupplementalDevicePickerProducer()) {
      item_manager->RemoveItemProducer(
          supplemental_device_picker_producer_.get());
    }
  }
}

void MediaNotificationService::Shutdown() {
  shutdown_has_started_ = true;
#if !BUILDFLAG(IS_CHROMEOS)
  save_video_frame_iph_states_.clear();
  active_iph_session_id_.clear();
  active_iph_browser_.reset();
#endif
  // `cast_notification_producer_`,
  // `presentation_request_notification_producer_` and `host_receivers_`
  // depend on MediaRouter, which is another keyed service. So they must be
  // destroyed here.
  if (cast_notification_producer_) {
    item_manager_->RemoveItemProducer(cast_notification_producer_.get());
  }
  cast_notification_producer_.reset();
  presentation_request_notification_producer_.reset();
  for (const auto& host : host_receivers_) {
    if (host.second) {
      host.second->Close();
    }
  }
}

void MediaNotificationService::OnAudioSinkChosen(const std::string& item_id,
                                                 const std::string& sink_id) {
  media_session_item_producer_->SetAudioSinkId(item_id, sink_id);
}

base::CallbackListSubscription
MediaNotificationService::RegisterAudioOutputDeviceDescriptionsCallback(
    MediaNotificationDeviceProvider::GetOutputDevicesCallback callback) {
  if (!device_provider_) {
    device_provider_ = std::make_unique<MediaNotificationDeviceProviderImpl>(
        content::CreateAudioSystemForAudioService());
  }
  return device_provider_->RegisterOutputDeviceDescriptionsCallback(
      std::move(callback));
}

base::CallbackListSubscription
MediaNotificationService::RegisterIsAudioOutputDeviceSwitchingSupportedCallback(
    const std::string& id,
    base::RepeatingCallback<void(bool)> callback) {
  return media_session_item_producer_
      ->RegisterIsAudioOutputDeviceSwitchingSupportedCallback(
          id, std::move(callback));
}

void MediaNotificationService::OnMediaRemotingRequested(
    const std::string& item_id) {
  auto item = media_session_item_producer_->GetMediaItem(item_id);
  if (!item) {
    return;
  }

  item->RequestMediaRemoting();
  auto* web_contents =
      content::MediaSession::GetWebContentsFromRequestId(item_id);
  if (web_contents && web_contents->GetLastCommittedURL().SchemeIsFile()) {
    feature_engagement::TrackerFactory::GetForBrowserContext(profile_)
        ->NotifyEvent("media_route_started_from_gmc");
  }
}

void MediaNotificationService::OnSinksDiscovered(const std::string& item_id) {
  auto item = media_session_item_producer_->GetMediaItem(item_id);
  auto* web_contents =
      content::MediaSession::GetWebContentsFromRequestId(item_id);

  if (web_contents) {
    should_show_cast_local_media_iph_ =
        web_contents->GetLastCommittedURL().SchemeIsFile();
  }
}

void MediaNotificationService::OnMediaSessionActionButtonPressed(
    const std::string& id,
    media_session::mojom::MediaSessionAction action) {
  auto* web_contents = content::MediaSession::GetWebContentsFromRequestId(id);
  if (!web_contents) {
    return;
  }
#if !BUILDFLAG(IS_CHROMEOS)
  if (action == media_session::mojom::MediaSessionAction::kSaveVideoFrame &&
      !shutdown_has_started_) {
    if (auto* const user_ed =
            BrowserUserEducationInterface::MaybeGetForWebContentsInTab(
                web_contents)) {
      // Close any showing or queued promo when the user uses the feature
      // directly, but keep the continued promo alive while its tutorial runs.
      auto* const ue_service =
          UserEducationServiceFactory::GetForBrowserContext(profile_);
      const bool is_tutorial_running =
          ue_service && ue_service->tutorial_service() &&
          ue_service->tutorial_service()->IsRunningTutorial(
              kSaveVideoFrameTutorialId);
      user_ed->NotifyFeaturePromoFeatureUsed(
          feature_engagement::kIPHGMCSaveVideoFrameFeature,
          is_tutorial_running
              ? FeaturePromoFeatureUsedAction::kIgnorePromoIfPresent
              : FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
    }
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)
  base::UmaHistogramBoolean("Media.GlobalMediaControls.UserActionFocus",
                            IsWebContentsFocused(web_contents));

  ukm::UkmRecorder* recorder = ukm::UkmRecorder::Get();
  ukm::SourceId source_id =
      web_contents->GetPrimaryMainFrame()->GetPageUkmSourceId();

  if (++actions_recorded_to_ukm_[source_id] > kMaxActionsRecordedToUKM) {
    return;
  }
  ukm::builders::Media_GlobalMediaControls_ActionButtonPressed(source_id)
      .SetMediaSessionAction(static_cast<int64_t>(action))
      .Record(recorder);
}

#if !BUILDFLAG(IS_CHROMEOS)
void MediaNotificationService::OnMediaSessionInfoChanged(
    const std::string& id,
    const media_session::mojom::MediaSessionInfoPtr& session_info) {
  if (shutdown_has_started_ || !media_session_item_producer_ ||
      !media_session_item_producer_->HasSession(id)) {
    return;
  }
  using SessionState = media_session::mojom::MediaSessionInfo::SessionState;
  if (!session_info || session_info->state == SessionState::kInactive) {
    ClearSaveVideoFrameIphState(id);
    return;
  }
  SaveVideoFrameIphState& state = save_video_frame_iph_states_[id];
  state.is_controllable =
      session_info->is_controllable && !session_info->has_presentation;
  state.session_state = session_info->state;
  state.playback_state = session_info->playback_state;
  EvaluateSaveVideoFrameIph(id);
}

void MediaNotificationService::OnMediaSessionActionsChanged(
    const std::string& id,
    const std::vector<media_session::mojom::MediaSessionAction>& actions) {
  if (shutdown_has_started_ || !media_session_item_producer_ ||
      !media_session_item_producer_->HasSession(id)) {
    return;
  }
  using media_session::mojom::MediaSessionAction;
  SaveVideoFrameIphState& state = save_video_frame_iph_states_[id];
  state.is_video_frame_available =
      std::ranges::contains(actions, MediaSessionAction::kSaveVideoFrame);
  state.is_ad = std::ranges::contains(actions, MediaSessionAction::kSkipAd);
  EvaluateSaveVideoFrameIph(id);
}

void MediaNotificationService::OnMediaSessionPositionChanged(
    const std::string& id,
    const std::optional<media_session::MediaPosition>& position) {
  if (shutdown_has_started_ || !media_session_item_producer_ ||
      !media_session_item_producer_->HasSession(id)) {
    return;
  }
  SaveVideoFrameIphState& state = save_video_frame_iph_states_[id];
  state.is_duration_sufficient =
      position && position->duration() >= kSaveVideoFrameIphMinDuration;
  EvaluateSaveVideoFrameIph(id);
}

void MediaNotificationService::OnMediaSessionFocusLost(const std::string& id) {
  if (shutdown_has_started_) {
    return;
  }
  ClearSaveVideoFrameIphState(id);
}

void MediaNotificationService::OnMediaSessionRemoved(const std::string& id) {
  if (shutdown_has_started_) {
    return;
  }
  ClearSaveVideoFrameIphState(id);
}

void MediaNotificationService::EvaluateSaveVideoFrameIph(
    const std::string& id) {
  using media_session::mojom::MediaPlaybackState;
  using SessionState = media_session::mojom::MediaSessionInfo::SessionState;

  auto it = save_video_frame_iph_states_.find(id);
  if (it == save_video_frame_iph_states_.end()) {
    return;
  }
  SaveVideoFrameIphState& state = it->second;

  auto* web_contents = content::MediaSession::GetWebContentsFromRequestId(id);
  const bool is_eligible =
      web_contents && web_contents->GetBrowserContext() == profile_ &&
      !web_contents->IsFullscreen() && state.is_controllable &&
      state.is_video_frame_available && !state.is_ad &&
      state.is_duration_sufficient;
  if (is_eligible && state.session_state == SessionState::kSuspended &&
      state.playback_state == MediaPlaybackState::kPaused) {
    const base::TimeTicks start =
        std::exchange(state.eligible_playback_start_time, base::TimeTicks());
    if (start.is_null() ||
        base::TimeTicks::Now() - start < kSaveVideoFrameIphPlaybackTime ||
        !media_session_item_producer_ ||
        !media_session_item_producer_->GetActiveControllableItemIds().contains(
            id)) {
      return;
    }
    auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents);
    auto* browser = tab ? tab->GetBrowserWindowInterface() : nullptr;
    auto* window = browser ? browser->GetWindow() : nullptr;
    if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
        !tab->IsActivated() || !window || !window->IsActive() ||
        window->IsFullscreen()) {
      return;
    }
    const base::Feature& feature =
        feature_engagement::kIPHGMCSaveVideoFrameFeature;
    auto* user_ed = BrowserUserEducationInterface::From(browser);
    if (!user_ed || user_ed->IsFeaturePromoQueued(feature) ||
        user_ed->IsFeaturePromoActive(feature)) {
      return;
    }
    if (user_ed->MaybeShowFeaturePromo(feature)) {
      active_iph_session_id_ = id;
      active_iph_browser_ = browser->GetWeakPtr();
    }
    return;
  }

  MaybeAbortSaveVideoFrameIph(id);

  if (is_eligible && state.session_state == SessionState::kActive &&
      state.playback_state == MediaPlaybackState::kPlaying) {
    if (state.eligible_playback_start_time.is_null()) {
      state.eligible_playback_start_time = base::TimeTicks::Now();
    }
  } else if (!is_eligible || state.session_state != SessionState::kSuspended ||
             state.playback_state != MediaPlaybackState::kPlaying) {
    // Keep the playback timer across (kSuspended, kPlaying) because Media
    // Session API sites (e.g. YouTube) move to kSuspended before updating
    // playbackState to kPaused. Reset for all other non-playing states.
    state.eligible_playback_start_time = base::TimeTicks();
  }
}

void MediaNotificationService::ClearSaveVideoFrameIphState(
    const std::string& id) {
  save_video_frame_iph_states_.erase(id);
  MaybeAbortSaveVideoFrameIph(id);
}

void MediaNotificationService::MaybeAbortSaveVideoFrameIph(
    const std::string& id) {
  if (active_iph_session_id_ != id) {
    return;
  }
  active_iph_session_id_.clear();
  base::WeakPtr<BrowserWindowInterface> browser =
      std::exchange(active_iph_browser_, nullptr);
  if (!browser) {
    return;
  }
  auto* user_ed_service =
      UserEducationServiceFactory::GetForBrowserContext(profile_);
  if (const auto* tutorial_service =
          user_ed_service ? user_ed_service->tutorial_service() : nullptr;
      tutorial_service &&
      tutorial_service->IsRunningTutorial(kSaveVideoFrameTutorialId)) {
    return;
  }
  if (auto* user_ed = BrowserUserEducationInterface::From(browser.get())) {
    user_ed->AbortFeaturePromo(
        feature_engagement::kIPHGMCSaveVideoFrameFeature);
  }
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

void MediaNotificationService::SetDialogDelegateForWebContents(
    global_media_controls::MediaDialogDelegate* delegate,
    content::WebContents* contents) {
  DCHECK(delegate);
  DCHECK(contents);

  // When the dialog is opened by a PresentationRequest, there should be only
  // one notification, in the following priority order:
  // 1. A cast presentation session associated with `contents`.
  // 2. A local media session associated with `contents`. This media session
  // might potentially be associated with a Remote Playback route.
  // 3. A supplemental notification populated using the PresentationRequest.
  std::string item_id;

  // Find the cast presentation route associated with `contents`.
  // WebContentsPresentationManager manages all presentation routes including
  // Cast and Remote Playback presentations. For the sake of displaying media
  // routes in the GMC dialog, Cast presentation routes should be shown as Cast
  // notification items and Remote Playback presentation routes should be shown
  // as media session notification items.
  std::optional<std::string> cast_presentation_route_id;
  for (const auto& route :
       media_router::WebContentsPresentationManager::Get(contents)
           ->GetMediaRoutes()) {
    if (route.media_source().IsCastPresentationUrl()) {
      cast_presentation_route_id = route.media_route_id();
      break;
    }
  }

  if (cast_presentation_route_id.has_value()) {
    // It is possible for a sender page to connect to two routes. For the
    // sake of the Zenith dialog, only one notification is needed.
    item_id = cast_presentation_route_id.value();
  } else if (HasActiveControllableSessionForWebContents(contents)) {
    item_id = GetActiveControllableSessionForWebContents(contents);
  } else {
    const global_media_controls::SupplementalDevicePickerItem&
        supplemental_item =
            supplemental_device_picker_producer_->GetOrCreateNotificationItem(
                content::MediaSession::GetSourceId(profile_));
    item_id = supplemental_item.id();
    DCHECK(presentation_request_notification_producer_->GetWebContents() ==
           contents);
  }

  item_manager_->SetDialogDelegateForId(delegate, item_id);
}

bool MediaNotificationService::HasActiveNotificationsForWebContents(
    content::WebContents* web_contents) const {
  bool has_media_session =
      HasActiveControllableSessionForWebContents(web_contents);
  return HasCastNotificationsForWebContents(web_contents) || has_media_session;
}

bool MediaNotificationService::HasLocalCastNotifications() const {
  return cast_notification_producer_
             ? cast_notification_producer_->HasLocalMediaRoute()
             : false;
}

void MediaNotificationService::OnStartPresentationContextCreated(
    std::unique_ptr<media_router::StartPresentationContext> context) {
  auto* web_contents = content::WebContents::FromRenderFrameHost(
      content::RenderFrameHost::FromID(
          context->presentation_request().render_frame_host_id));
  if (!web_contents) {
    CancelRequest(std::move(context), "The web page is closed.");
    return;
  }

  // If there exists a cast notification associated with `web_contents`, delete
  // `context` because users should not start a new presentation at this time.
  if (HasCastNotificationsForWebContents(web_contents)) {
    CancelRequest(std::move(context), "A presentation has already started.");
  } else if (HasActiveControllableSessionForWebContents(web_contents)) {
    // If there exists a media session notification and a tab mirroring session,
    // both, associated with `web_contents`, delete `context` because users
    // should not start a new presentation at this time.
    if (HasTabMirroringSessionForWebContents(web_contents)) {
      CancelRequest(std::move(context),
                    "A tab mirroring session has already started.");
      return;
    }

    ResetPresentationContext();

    // If there exists a media session notification associated with
    // |web_contents|, hold onto the context for later use.
    context_ = std::move(context);

    // When a media session item is associated with PresentationRequest, we
    // must show the origin associated with the request rather than that for
    // the top frame.
    std::string item_id =
        GetActiveControllableSessionForWebContents(web_contents);
    context_item_id_ = item_id;
    media_session_item_producer_->UpdateMediaItemSourceOrigin(
        item_id, context_->presentation_request().frame_origin);
#if BUILDFLAG(IS_CHROMEOS)
    if (auto* provider = ash::MediaNotificationProvider::Get(); provider) {
      provider->UpdateMediaItemSourceOrigin(
          item_id, context_->presentation_request().frame_origin);
    }
#endif
  } else if (presentation_request_notification_producer_) {
    // If there do not exist active notifications, pass |context| to
    // |presentation_request_notification_producer_| to create a dummy
    // notification.
    presentation_request_notification_producer_
        ->OnStartPresentationContextCreated(std::move(context));
  } else {
    CancelRequest(std::move(context), "Unable to start presentation.");
  }
}

void MediaNotificationService::GetDeviceListHostForSession(
    const std::string& session_id,
    mojo::PendingReceiver<mojom::DeviceListHost> host_receiver,
    mojo::PendingRemote<mojom::DeviceListClient> client_remote) {
  std::optional<std::string> remoting_session_id;
  // `remoting_session_id` is used to construct the MediaRemotingCallback for
  // CastDeviceListHost to request Media Remoting for a MediaSession. This is
  // used for Media Remoting sessions started from the GMC dialog. However, when
  // the dialog is opened for RemotePlayback#prompt() (when there is a matching
  // presentation context), the Remote Playback API on the blink side handles
  // sending the Media Remoting request and there's no need for requesting Media
  // Remoting from MNS.
  if (!HasPresentationContextForSession(session_id)) {
    remoting_session_id = session_id;
  }
  CreateCastDeviceListHost(CreateCastDialogControllerForSession(session_id),
                           std::move(host_receiver), std::move(client_remote),
                           remoting_session_id);
}

void MediaNotificationService::GetDeviceListHostForPresentation(
    mojo::PendingReceiver<mojom::DeviceListHost> host_receiver,
    mojo::PendingRemote<mojom::DeviceListClient> client_remote) {
  CreateCastDeviceListHost(CreateCastDialogControllerForPresentationRequest(),
                           std::move(host_receiver), std::move(client_remote),
                           std::nullopt);
}

void MediaNotificationService::SetDevicePickerProvider(
    mojo::PendingRemote<global_media_controls::mojom::DevicePickerProvider>
        provider_remote) {
  presentation_request_notification_producer_->BindProvider(
      std::move(provider_remote));
}

std::unique_ptr<media_router::CastDialogController>
MediaNotificationService::CreateCastDialogControllerForSession(
    const std::string& id) {
  auto* web_contents = content::MediaSession::GetWebContentsFromRequestId(id);
  if (!web_contents) {
    return nullptr;
  }

  if (HasPresentationContextForSession(id)) {
    auto dialog_controller =
        media_router::MediaRouterUI::CreateWithStartPresentationContext(
            web_contents, std::move(context_));
    ResetPresentationContext();
    return dialog_controller;
  }

  auto remote_playback_metadata =
      media_session_item_producer_->GetRemotePlaybackMetadataFromItem(id);
  if (ShouldInitializeWithRemotePlaybackSource(
          web_contents, remote_playback_metadata.Clone())) {
    return media_router::MediaRouterUI::CreateWithMediaSessionRemotePlayback(
        web_contents,
        media::remoting::ParseVideoCodec(remote_playback_metadata->video_codec),
        media::remoting::ParseAudioCodec(
            remote_playback_metadata->audio_codec));
  }

  base::WeakPtr<media_router::WebContentsPresentationManager>
      presentation_manager =
          media_router::WebContentsPresentationManager::Get(web_contents);
  if (presentation_manager &&
      presentation_manager->HasDefaultPresentationRequest() &&
      !HasSameOriginDefaultPresentationRequest(web_contents)) {
    return nullptr;
  }

  return media_router::MediaRouterUI::CreateWithDefaultMediaSource(
      web_contents);
}

std::unique_ptr<media_router::CastDialogController>
MediaNotificationService::CreateCastDialogControllerForPresentationRequest() {
  auto* web_contents =
      presentation_request_notification_producer_->GetWebContents();
  if (!web_contents) {
    return nullptr;
  }
  if (!presentation_request_notification_producer_->GetNotificationItem()
           ->is_default_presentation_request()) {
    return media_router::MediaRouterUI::CreateWithStartPresentationContext(
        web_contents,
        presentation_request_notification_producer_->GetNotificationItem()
            ->PassContext());
  }
  return media_router::MediaRouterUI::CreateWithDefaultMediaSource(
      web_contents);
}

void MediaNotificationService::CreateCastDeviceListHost(
    std::unique_ptr<media_router::CastDialogController> dialog_controller,
    mojo::PendingReceiver<mojom::DeviceListHost> host_pending_receiver,
    mojo::PendingRemote<mojom::DeviceListClient> client_remote,
    std::optional<std::string> remoting_session_id) {
  if (!dialog_controller) {
    // We discard the PendingReceiver/Remote here, and if they have disconnect
    // handlers set, those get called.
    return;
  }
  auto media_remoting_callback_ =
      remoting_session_id.has_value()
          ? base::BindRepeating(
                &MediaNotificationService::OnMediaRemotingRequested,
                weak_ptr_factory_.GetWeakPtr(), remoting_session_id.value())
          : base::DoNothing();
  auto on_sinks_discovered_callback =
      remoting_session_id.has_value()
          ? base::BindRepeating(&MediaNotificationService::OnSinksDiscovered,
                                weak_ptr_factory_.GetWeakPtr(),
                                remoting_session_id.value())
          : base::DoNothing();
  auto host = std::make_unique<CastDeviceListHost>(
      std::move(dialog_controller), std::move(client_remote),
      std::move(media_remoting_callback_),
      base::BindRepeating(&global_media_controls::MediaItemManager::HideDialog,
                          item_manager_->GetWeakPtr()),
      std::move(on_sinks_discovered_callback));
  int host_id = host->id();
  mojo::SelfOwnedReceiverRef<global_media_controls::mojom::DeviceListHost>
      host_receiver = mojo::MakeSelfOwnedReceiver(
          std::move(host), std::move(host_pending_receiver));
  host_receiver->set_connection_error_handler(
      base::BindOnce(&MediaNotificationService::RemoveDeviceListHost,
                     weak_ptr_factory_.GetWeakPtr(), host_id));
  host_receivers_.emplace(host_id, std::move(host_receiver));
}

bool MediaNotificationService::HasPresentationContextForSession(
    const std::string& session_id) {
  if (!context_) {
    return false;
  }
  auto* initiator_rfh = content::RenderFrameHost::FromID(
      context_->presentation_request().render_frame_host_id);
  if (!initiator_rfh || !initiator_rfh->IsActive()) {
    ResetPresentationContext();
    return false;
  }
  auto* web_contents =
      content::MediaSession::GetWebContentsFromRequestId(session_id);
  return web_contents && content::WebContents::FromRenderFrameHost(
                             initiator_rfh) == web_contents;
}

void MediaNotificationService::ResetPresentationContext() {
  context_.reset();
  if (!context_item_id_.empty()) {
    media_session_item_producer_->UpdateMediaItemSourceOrigin(context_item_id_,
                                                              std::nullopt);
#if BUILDFLAG(IS_CHROMEOS)
    if (auto* provider = ash::MediaNotificationProvider::Get(); provider) {
      provider->UpdateMediaItemSourceOrigin(context_item_id_, std::nullopt);
    }
#endif
    context_item_id_.clear();
  }
}

void MediaNotificationService::set_device_provider_for_testing(
    std::unique_ptr<MediaNotificationDeviceProvider> device_provider) {
  device_provider_ = std::move(device_provider);
}

// static
void MediaNotificationService::SetMediaSessionForTest(
    content::MediaSession* media_session) {
  g_media_session_for_test = media_session;
}

bool MediaNotificationService::HasCastNotificationsForWebContents(
    content::WebContents* web_contents) const {
  return !media_router::WebContentsPresentationManager::Get(web_contents)
              ->GetMediaRoutes()
              .empty();
}

bool MediaNotificationService::HasTabMirroringSessionForWebContents(
    content::WebContents* web_contents) const {
  // Return true if there exists a tab mirroring session associated with
  // `web_contents`.
  const int item_tab_id =
      sessions::SessionTabHelper::IdForTab(web_contents).id();
  for (const auto& route :
       media_router::MediaRouterFactory::GetApiForBrowserContext(
           web_contents->GetBrowserContext())
           ->GetCurrentRoutes()) {
    media_router::MediaSource media_source = route.media_source();
    if (media_source.IsTabMirroringSource() &&
        media_source.TabId().has_value() &&
        media_source.TabId().value() == item_tab_id) {
      return true;
    }
  }
  return false;
}

bool MediaNotificationService::HasActiveControllableSessionForWebContents(
    content::WebContents* web_contents) const {
  DCHECK(web_contents);
  auto item_ids = media_session_item_producer_->GetActiveControllableItemIds();
  return std::ranges::any_of(item_ids, [web_contents](const auto& item_id) {
    return web_contents ==
           content::MediaSession::GetWebContentsFromRequestId(item_id);
  });
}

std::string
MediaNotificationService::GetActiveControllableSessionForWebContents(
    content::WebContents* web_contents) const {
  DCHECK(web_contents);
  for (const auto& item_id :
       media_session_item_producer_->GetActiveControllableItemIds()) {
    if (web_contents ==
        content::MediaSession::GetWebContentsFromRequestId(item_id)) {
      return item_id;
    }
  }
  return "";
}

void MediaNotificationService::RemoveDeviceListHost(int host_id) {
  // If shutdown has started, then we may currently be iterating through
  // `host_receivers_` so we should not erase from it. `host_receivers_` will
  // get destroyed soon anyways.
  if (!shutdown_has_started_) {
    host_receivers_.erase(host_id);
  }
}

bool MediaNotificationService::IsIdBlocked(
    const std::string& request_id) const {
  return glic::IsMediaRequestFromGlic(profile_, request_id);
}

global_media_controls::MediaItemManager* MediaNotificationService::
    GetMediaItemManagerForSupplementalDevicePickerProducer() {
#if BUILDFLAG(IS_CHROMEOS)
  auto* media_notification_provider = ash::MediaNotificationProvider::Get();
  return media_notification_provider
             ? media_notification_provider->GetMediaItemManager()
             : nullptr;
#else
  return item_manager_.get();
#endif
}
