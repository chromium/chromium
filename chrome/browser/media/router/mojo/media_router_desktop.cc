// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/router/mojo/media_router_desktop.h"

#include <stddef.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/linear_find.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/observer_list.h"
#include "base/strings/stringprintf.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/media/cast_mirroring_service_host.h"
#include "chrome/browser/media/cast_remoting_connector.h"
#include "chrome/browser/media/router/discovery/mdns/cast_media_sink_service_impl.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/media/router/mojo/media_router_mojo_metrics.h"
#include "chrome/browser/media/router/mojo/media_sink_service_status.h"
#include "chrome/browser/media/router/providers/cast/cast_media_route_provider.h"
#include "chrome/browser/media/router/providers/cast/chrome_cast_message_handler.h"
#include "chrome/browser/media/router/providers/wired_display/wired_display_media_route_provider.h"
#include "chrome/browser/media/webrtc/desktop_media_picker_controller.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/media_router/browser/issues_observer.h"
#include "components/media_router/browser/media_router.h"
#include "components/media_router/browser/media_router_factory.h"
#include "components/media_router/browser/media_router_metrics.h"
#include "components/media_router/browser/media_routes_observer.h"
#include "components/media_router/browser/media_sinks_observer.h"
#include "components/media_router/browser/mirroring_media_controller_host_impl.h"
#include "components/media_router/browser/presentation_connection_message_observer.h"
#include "components/media_router/common/media_source.h"
#include "components/media_router/common/providers/cast/cast_media_source.h"
#include "components/media_router/common/providers/cast/channel/cast_socket_service.h"
#include "components/openscreen_platform/socket_factory.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "extensions/buildflags/buildflags.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/media_session/public/mojom/media_session.mojom.h"
#include "services/network/public/mojom/socket_factory.mojom.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/media/router/mojo/media_route_provider_util_win.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "extensions/common/constants.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(ENABLE_MEDIA_REMOTING_REDIRECTION)
#include "chrome/browser/media/router/providers/redirection/redirection_media_route_provider.h"
#endif  // BUILDFLAG(ENABLE_MEDIA_REMOTING_REDIRECTION)

namespace media_router {
namespace {

const int kDefaultFrameTreeNodeId = -1;

constexpr char kLoggerComponent[] = "MediaRouterDesktop";

content::MediaSession* g_media_session_for_test = nullptr;

content::MediaSession* GetMediaSession(content::WebContents* web_contents) {
  if (g_media_session_for_test) {
    return g_media_session_for_test;
  }
  return content::MediaSession::Get(web_contents);
}

DesktopMediaPickerController::Params MakeDesktopPickerParams(
    content::WebContents* web_contents) {
#if !BUILDFLAG(IS_CHROMEOS)
  CHECK(web_contents, base::NotFatalUntil::M161);
#endif

  DesktopMediaPickerController::Params params(
      DesktopMediaPickerController::Params::RequestSource::kCast);
  // Value of `web_contents` comes from the UI, and typically corresponds to
  // the active tab.
  params.web_contents = web_contents;
  if (web_contents) {
    params.context = web_contents->GetTopLevelNativeWindow();
  }
  params.app_name = l10n_util::GetStringUTF16(IDS_SHORT_PRODUCT_NAME);
  params.target_name = params.app_name;
  params.select_only_screen = true;
  // Cast desktop mirroring always captures system audio when supported by
  // the platform, so do not show an audio-sharing toggle in the screen
  // picker.
  params.request_audio = true;
  params.force_audio_on = true;
  params.includable_web_contents_filter =
      base::BindRepeating([](content::WebContents* wc) { return true; });

  return params;
}

// Returns a vector of media routes that are in `routes_a` and not in
// `routes_b`. Compares routes only by route id, and returns the version of
// the routes from `routes_a`.
std::vector<MediaRoute> GetRouteSetDifference(
    std::vector<MediaRoute> routes_a,
    std::vector<MediaRoute> routes_b) {
  std::vector<MediaRoute> routes;
  for (const auto& route_a : routes_a) {
    bool route_seen = false;
    for (const auto& route_b : routes_b) {
      if (route_a.media_route_id() == route_b.media_route_id()) {
        route_seen = true;
      }
    }

    if (!route_seen) {
      routes.emplace_back(route_a);
    }
  }

  return routes;
}

}  // namespace

// Observes the MediaSession of a tab being mirrored and reports a warning
// issue to IssueManager when hardware-protected (e.g. Widevine L1) video is
// playing, which cannot be captured via tab mirroring and renders as a black
// video frame. Software-protected (L3) playback is unaffected.
class MediaRouterDesktop::EncryptedMediaRouteObserver
    : public media_session::mojom::MediaSessionObserver {
 public:
  // `media_session` is only used during construction to register the observer
  // and is not retained. `issue_manager` is retained and must outlive this
  // observer.
  EncryptedMediaRouteObserver(const MediaRoute& route,
                              content::MediaSession& media_session,
                              IssueManager& issue_manager)
      : route_(route), issue_manager_(issue_manager) {
    media_session.AddObserver(observer_receiver_.BindNewPipeAndPassRemote());
  }
  EncryptedMediaRouteObserver(const EncryptedMediaRouteObserver&) = delete;
  EncryptedMediaRouteObserver& operator=(const EncryptedMediaRouteObserver&) =
      delete;
  ~EncryptedMediaRouteObserver() override {
    if (has_encrypted_media_issue_) {
      issue_manager_->ClearIssuesWithRouteId(route_.media_route_id());
    }
  }

  // media_session::mojom::MediaSessionObserver:
  void MediaSessionInfoChanged(
      media_session::mojom::MediaSessionInfoPtr session_info) override {
    const bool is_hw_secure_playing =
        session_info &&
        session_info->playback_state ==
            media_session::mojom::MediaPlaybackState::kPlaying &&
        session_info->has_hardware_secure_video;

    if (is_hw_secure_playing && !has_encrypted_media_issue_) {
      has_encrypted_media_issue_ = true;
      IssueInfo issue_info(
          l10n_util::GetStringUTF8(
              IDS_MEDIA_ROUTER_ISSUE_ENCRYPTED_MEDIA_TAB_MIRROR),
          IssueInfo::Severity::WARNING, route_.media_sink_id());
      issue_info.route_id = route_.media_route_id();
      issue_manager_->AddIssue(issue_info);
    } else if (!is_hw_secure_playing && has_encrypted_media_issue_) {
      has_encrypted_media_issue_ = false;
      issue_manager_->ClearIssuesWithRouteId(route_.media_route_id());
    }
  }
  void MediaSessionMetadataChanged(
      const std::optional<media_session::MediaMetadata>& metadata) override {}
  void MediaSessionActionsChanged(
      const std::vector<media_session::mojom::MediaSessionAction>& actions)
      override {}
  void MediaSessionImagesChanged(
      const base::flat_map<media_session::mojom::MediaSessionImageType,
                           std::vector<media_session::MediaImage>>& images)
      override {}
  void MediaSessionPositionChanged(
      const std::optional<media_session::MediaPosition>& position) override {}

 private:
  const MediaRoute route_;
  const raw_ref<IssueManager> issue_manager_;
  bool has_encrypted_media_issue_ = false;
  mojo::Receiver<media_session::mojom::MediaSessionObserver> observer_receiver_{
      this};
};

MediaRouterDesktop::MediaRouterDesktop(content::BrowserContext* context)
    : context_(context),
      media_router_debugger_(context),
      cast_provider_(nullptr, base::OnTaskRunnerDeleter(nullptr)),
      dial_provider_(nullptr, base::OnTaskRunnerDeleter(nullptr)) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
}

MediaRouterDesktop::~MediaRouterDesktop() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  if (media_sink_service_) {
    media_sink_service_->RemoveLogger(GetLogger());
  }
}

void MediaRouterDesktop::Initialize() {
  media_sink_service_ = ShouldInitializeMediaRouteProviders()
                            ? DualMediaSinkService::GetInstance()
                            : nullptr;

  desktop_picker_ = std::make_unique<DesktopMediaPickerController>();

  if (media_sink_service_) {
    media_sink_service_->AddLogger(GetLogger());
    media_sink_service_->SetDiscoveryPermissionRejectedCallback(
        base::BindRepeating(
            &MediaRouterDesktop::OnLocalDiscoveryPermissionRejected,
            weak_factory_.GetWeakPtr()));
    InitializeMediaRouteProviders();
#if BUILDFLAG(IS_WIN)
    CanFirewallUseLocalPorts(
        base::BindOnce(&MediaRouterDesktop::OnFirewallCheckComplete,
                       weak_factory_.GetWeakPtr()));
#endif
  }
}

void MediaRouterDesktop::CreateRoute(const MediaSource::Id& source_id,
                                     const MediaSink::Id& sink_id,
                                     const url::Origin& origin,
                                     content::WebContents* web_contents,
                                     MediaRouteResponseCallback callback,
                                     base::TimeDelta timeout) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(callback);
  const MediaSink* sink = GetSinkById(sink_id);
  if (!sink) {
    std::unique_ptr<RouteRequestResult> result = RouteRequestResult::FromError(
        "Sink not found", mojom::RouteRequestResultCode::SINK_NOT_FOUND);
    MediaRouterMetrics::RecordCreateRouteResultCode(result->result_code());
    std::move(callback).Run(nullptr, *result);
    return;
  }

  const MediaSource source(source_id);
  if (source.IsTabMirroringSource()) {
    if (web_contents) {
      pending_tab_mirroring_web_contents_[sink_id] = web_contents->GetWeakPtr();
      callback = base::BindOnce(
          [](base::WeakPtr<MediaRouterDesktop> router,
             const MediaSink::Id& sink_id, MediaRouteResponseCallback callback,
             mojom::RoutePresentationConnectionPtr connection,
             const RouteRequestResult& result) {
            if (!result.route() && router) {
              router->pending_tab_mirroring_web_contents_.erase(sink_id);
            }
            std::move(callback).Run(std::move(connection), result);
          },
          weak_factory_.GetWeakPtr(), sink_id, std::move(callback));
    }
    // Ensure the CastRemotingConnector is created before mirroring starts.
    CastRemotingConnector* const connector =
        CastRemotingConnector::Get(web_contents);
    connector->ResetRemotingPermission();

    MediaRouterMojoMetrics::RecordTabMirroringMetrics(web_contents);
  } else if (source.IsRemotePlaybackSource() && web_contents) {
    if (CastRemotingConnector* const connector =
            CastRemotingConnector::Get(web_contents)) {
      std::optional<url::Origin> authorized_origin;
      if (!origin.opaque()) {
        authorized_origin = origin;
      } else if (auto* media_session =
                     content::MediaSession::GetIfExists(web_contents)) {
        auto info = media_session->GetMediaSessionInfoSync();
        if (info && info->is_controllable && media_session->GetRoutedFrame()) {
          authorized_origin =
              media_session->GetRoutedFrame()->GetLastCommittedOrigin();
        }
      }
      connector->GrantPermissionForRemotePlayback(std::move(authorized_origin));
      callback = base::BindOnce(
          [](base::WeakPtr<content::WebContents> web_contents,
             MediaRouteResponseCallback callback,
             mojom::RoutePresentationConnectionPtr connection,
             const RouteRequestResult& result) {
            if (!result.route() && web_contents) {
              if (CastRemotingConnector* const connector =
                      CastRemotingConnector::Get(web_contents.get())) {
                connector->ResetRemotingPermission();
              }
            }
            std::move(callback).Run(std::move(connection), result);
          },
          web_contents->GetWeakPtr(), std::move(callback));
    }
  }

  if (IsSiteInitiatedMirroringSource(source_id)) {
    MediaRouterMojoMetrics::RecordSiteInitiatedMirroringStarted(web_contents,
                                                                source);
  }

  MediaRouterMetrics::RecordMediaSinkType(sink->icon_type());
  // Record which of the possible ways the sink may render the source's
  // presentation URL (if it has one).
  if (source.url().is_valid()) {
    RecordPresentationRequestUrlBySink(source, sink->provider_id());
  }

  const mojom::MediaRouteProviderId provider_id = sink->provider_id();

  const std::string presentation_id = MediaRouterBase::CreatePresentationId();
  auto mr_callback = base::BindOnce(&MediaRouterDesktop::RouteResponseReceived,
                                    weak_factory_.GetWeakPtr(), presentation_id,
                                    provider_id, std::move(callback), false);

  if (source.IsDesktopMirroringSource()) {
    desktop_picker_->Show(
        MakeDesktopPickerParams(web_contents),
        {DesktopMediaList::Type::kScreen},
        base::BindOnce(&MediaRouterDesktop::CreateRouteWithSelectedDesktop,
                       weak_factory_.GetWeakPtr(), provider_id, sink_id,
                       presentation_id, origin, web_contents, timeout,
                       std::move(mr_callback)));
  } else {
    const content::FrameTreeNodeId frame_tree_node_id =
        web_contents ? web_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId()
                     : content::FrameTreeNodeId();
    media_route_providers_[provider_id]->CreateRoute(
        source_id, sink_id, presentation_id, origin, frame_tree_node_id.value(),
        timeout, std::move(mr_callback));
  }
}

// TODO(crbug.com/1418747): The auto-join and/or "mirroring to flinging"
// features result in multiple presentations with identical presentation IDs
// of "auto-join".  This is a latent bug because the rest of the code assumes
// presentation IDs are unique.
void MediaRouterDesktop::JoinRoute(const MediaSource::Id& source_id,
                                   const std::string& presentation_id,
                                   const url::Origin& origin,
                                   content::WebContents* web_contents,
                                   MediaRouteResponseCallback callback,
                                   base::TimeDelta timeout) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  std::optional<mojom::MediaRouteProviderId> provider_id =
      GetProviderIdForPresentation(presentation_id);
  if (!provider_id || !HasJoinableRoute()) {
    std::unique_ptr<RouteRequestResult> result = RouteRequestResult::FromError(
        "Route not found", mojom::RouteRequestResultCode::ROUTE_NOT_FOUND);
    MediaRouterMetrics::RecordJoinRouteResultCode(result->result_code());
    // TODO(btolsch): This should really move `result` now that there's only a
    // single callback.
    std::move(callback).Run(nullptr, *result);
    return;
  }

  if (IsDesktopCaptureEscalation(MediaSource(source_id), presentation_id)) {
    std::unique_ptr<RouteRequestResult> result = RouteRequestResult::FromError(
        "Cannot switch to desktop capture without user consent",
        mojom::RouteRequestResultCode::USER_NOT_ALLOWED);
    MediaRouterMetrics::RecordJoinRouteResultCode(result->result_code(),
                                                  provider_id);
    std::move(callback).Run(nullptr, *result);
    return;
  }

  const content::FrameTreeNodeId frame_tree_node_id =
      web_contents ? web_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId()
                   : content::FrameTreeNodeId();
  auto mr_callback = base::BindOnce(&MediaRouterDesktop::RouteResponseReceived,
                                    weak_factory_.GetWeakPtr(), presentation_id,
                                    *provider_id, std::move(callback), true);
  media_route_providers_[*provider_id]->JoinRoute(
      source_id, presentation_id, origin, frame_tree_node_id.value(), timeout,
      std::move(mr_callback));
}

void MediaRouterDesktop::TerminateRoute(const MediaRoute::Id& route_id) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  std::optional<mojom::MediaRouteProviderId> provider_id =
      GetProviderIdForRoute(route_id);
  if (!provider_id) {
    MediaRouterMetrics::RecordJoinRouteResultCode(
        mojom::RouteRequestResultCode::ROUTE_NOT_FOUND);
    return;
  }
  auto callback =
      base::BindOnce(&MediaRouterDesktop::OnTerminateRouteResult,
                     weak_factory_.GetWeakPtr(), route_id, *provider_id);
  media_route_providers_[*provider_id]->TerminateRoute(route_id,
                                                       std::move(callback));
}

void MediaRouterDesktop::DetachRoute(MediaRoute::Id route_id) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  std::optional<mojom::MediaRouteProviderId> provider_id =
      GetProviderIdForRoute(route_id);
  if (!provider_id) {
    return;
  }
  media_route_providers_[*provider_id]->DetachRoute(route_id);
}

void MediaRouterDesktop::SendRouteMessage(const MediaRoute::Id& route_id,
                                          const std::string& message) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  std::optional<mojom::MediaRouteProviderId> provider_id =
      GetProviderIdForRoute(route_id);
  if (!provider_id) {
    return;
  }
  media_route_providers_[*provider_id]->SendRouteMessage(route_id, message);
}

void MediaRouterDesktop::SendRouteBinaryMessage(
    const MediaRoute::Id& route_id,
    std::unique_ptr<std::vector<uint8_t>> data) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  std::optional<mojom::MediaRouteProviderId> provider_id =
      GetProviderIdForRoute(route_id);
  if (!provider_id) {
    return;
  }
  media_route_providers_[*provider_id]->SendRouteBinaryMessage(route_id, *data);
}

void MediaRouterDesktop::OnUserGesture() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  if (!media_sink_service_) {
    return;
  }

  if (media_sink_service_->MdnsDiscoveryStarted() &&
      media_sink_service_->DialDiscoveryStarted()) {
    DiscoverSinksNow();
  } else {
    GetLogger()->LogInfo(
        mojom::LogCategory::kDiscovery, kLoggerComponent,
        "The user interacted with MR. Starting dial and mDNS discovery.", "",
        "", "");
    media_sink_service_->StartDiscovery();
  }

  if (!media_sink_service_subscription_) {
    media_sink_service_subscription_ =
        media_sink_service_->AddSinksDiscoveredCallback(
            base::BindRepeating(&MediaSinkServiceStatus::UpdateDiscoveredSinks,
                                media_sink_service_status_.GetWeakPtr()));
  }
}

std::vector<MediaRoute> MediaRouterDesktop::GetCurrentRoutes() const {
  return current_routes_;
}

std::unique_ptr<media::FlingingController>
MediaRouterDesktop::GetFlingingController(const MediaRoute::Id& route_id) {
  return nullptr;
}

MirroringMediaControllerHost*
MediaRouterDesktop::GetMirroringMediaControllerHost(
    const MediaRoute::Id& route_id) {
  auto it = mirroring_media_controller_hosts_.find(route_id);
  if (it != mirroring_media_controller_hosts_.end()) {
    return it->second.get();
  } else {
    return nullptr;
  }
}

IssueManager* MediaRouterDesktop::GetIssueManager() {
  return &issue_manager_;
}

void MediaRouterDesktop::GetMediaController(
    const MediaRoute::Id& route_id,
    mojo::PendingReceiver<mojom::MediaController> controller,
    mojo::PendingRemote<mojom::MediaStatusObserver> observer) {
  auto* route = GetRoute(route_id);
  std::optional<mojom::MediaRouteProviderId> provider_id =
      GetProviderIdForRoute(route_id);
  if (!route || !provider_id ||
      route->controller_type() == RouteControllerType::kNone) {
    return;
  }
  auto callback = base::BindOnce(&MediaRouterDesktop::OnMediaControllerBound,
                                 weak_factory_.GetWeakPtr(), route_id);
  media_route_providers_[*provider_id]->BindMediaController(
      route_id, std::move(controller), std::move(observer),
      std::move(callback));
}

base::Value MediaRouterDesktop::GetLogs() const {
  return logger_.GetLogsAsValue();
}

base::DictValue MediaRouterDesktop::GetState() const {
  return media_sink_service_status_.GetStatusAsValue();
}

void MediaRouterDesktop::GetProviderState(
    mojom::MediaRouteProviderId provider_id,
    mojom::MediaRouteProvider::GetStateCallback callback) const {
  if (provider_id == mojom::MediaRouteProviderId::CAST) {
    media_route_providers_.at(provider_id)->GetState(std::move(callback));
  } else {
    std::move(callback).Run(mojom::ProviderStatePtr());
  }
}

LoggerImpl* MediaRouterDesktop::GetLogger() {
  return &logger_;
}

MediaRouterDebugger& MediaRouterDesktop::GetDebugger() {
  return media_router_debugger_;
}

bool MediaRouterDesktop::RegisterMediaSinksObserver(
    MediaSinksObserver* observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  const MediaSource source = MediaSinksQuery::GetKey(*observer);

#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_WIN)
  // On Windows and macOS, where discovery might trigger a permission
  // prompt, do not start discovery service.
  if (media_sink_service_) {
    if (base::FeatureList::IsEnabled(kDelayBackgroundDialDiscovery)) {
      if (!media_sink_service_->MdnsDiscoveryStarted()) {
        media_sink_service_->StartMdnsDiscovery();
        GetLogger()->LogInfo(
            mojom::LogCategory::kDiscovery, kLoggerComponent,
            "Starting mDNS discovery because a media sink observer was "
            "registered.",
            "", "", "");
      }
      if (source.IsDialSource() &&
          !media_sink_service_->DialDiscoveryStarted()) {
        media_sink_service_->StartDialDiscovery();
        GetLogger()->LogInfo(
            mojom::LogCategory::kDiscovery, kLoggerComponent,
            "Starting DIAL discovery because a DIAL media sink observer was "
            "registered.",
            "", "", "");
      }
    } else {
      media_sink_service_->StartDiscovery();
      GetLogger()->LogInfo(mojom::LogCategory::kDiscovery, kLoggerComponent,
                           "Starting the DIAL and mDNS discovery because a "
                           "media sink is registered for the first time.",
                           "", "", "");
    }
  }
#endif

  // Create an observer list for the media source and add `observer`
  // to it. Fail if `observer` is already registered.
  std::unique_ptr<MediaSinksQuery>& sinks_query = sinks_queries_[source.id()];
  bool is_new_query = false;
  if (!sinks_query) {
    is_new_query = true;
    sinks_query = std::make_unique<MediaSinksQuery>();
  } else {
    CHECK(!sinks_query->HasObserver(observer), base::NotFatalUntil::M161);
  }
  sinks_query->AddObserver(observer);

  // If the query isn't new, then there is no need to call MRPs.
  if (is_new_query) {
    for (const auto& provider : media_route_providers_) {
      provider.second->StartObservingMediaSinks(source.id());
    }
  }
  return true;
}

void MediaRouterDesktop::UnregisterMediaSinksObserver(
    MediaSinksObserver* observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  const MediaSource source = MediaSinksQuery::GetKey(*observer);
  auto it = sinks_queries_.find(source.id());
  if (it == sinks_queries_.end() || !it->second->HasObserver(observer)) {
    return;
  }

  // If we are removing the final observer for the source, then stop
  // observing sinks for it.
  // HasObservers() is reliable here on the assumption that this call
  // is not inside the ObserverList iteration.
  it->second->RemoveObserver(observer);
  // Since all tabs share the tab sinks query, we don't want to delete it
  // here.
  if (!it->second->HasObservers() && !source.IsTabMirroringSource()) {
    for (const auto& provider : media_route_providers_) {
      provider.second->StopObservingMediaSinks(source.id());
    }
    sinks_queries_.erase(source.id());
  }
}

void MediaRouterDesktop::RegisterMediaRoutesObserver(
    MediaRoutesObserver* observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  const bool is_first_observer = !routes_query_.HasObservers();
  if (!is_first_observer) {
    CHECK(!routes_query_.HasObserver(observer), base::NotFatalUntil::M161);
  }

  routes_query_.AddObserver(observer);
  if (is_first_observer) {
    for (const auto& provider : media_route_providers_) {
      provider.second->StartObservingMediaRoutes();
      // The MRPs will call MediaRouterDesktop::OnRoutesUpdated() soon, if
      // there are any existing routes the new observer should be aware of.
    }
  } else {
    // Return to the event loop before notifying of a cached route list because
    // MediaRoutesObserver is calling this method from its constructor, and that
    // must complete before invoking its virtual OnRoutesUpdated() method.
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(&MediaRouterDesktop::NotifyNewObserversOfExistingRoutes,
                       weak_factory_.GetWeakPtr()));
  }
}

void MediaRouterDesktop::UnregisterMediaRoutesObserver(
    MediaRoutesObserver* observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  routes_query_.RemoveObserver(observer);
}

void MediaRouterDesktop::RegisterPresentationConnectionMessageObserver(
    PresentationConnectionMessageObserver* observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(observer, base::NotFatalUntil::M161);
  const MediaRoute::Id& route_id = observer->route_id();
  auto& observer_list = message_observers_[route_id];
  if (!observer_list) {
    observer_list =
        std::make_unique<PresentationConnectionMessageObserverList>();
  } else {
    CHECK(!observer_list->HasObserver(observer), base::NotFatalUntil::M161);
  }
  observer_list->AddObserver(observer);
}

void MediaRouterDesktop::UnregisterPresentationConnectionMessageObserver(
    PresentationConnectionMessageObserver* observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(observer, base::NotFatalUntil::M161);

  const MediaRoute::Id& route_id = observer->route_id();
  auto it = message_observers_.find(route_id);
  if (it == message_observers_.end() || !it->second->HasObserver(observer)) {
    return;
  }

  it->second->RemoveObserver(observer);
}

void MediaRouterDesktop::RegisterMediaRouteProvider(
    mojom::MediaRouteProviderId provider_id,
    mojo::PendingRemote<mojom::MediaRouteProvider>
        media_route_provider_remote) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(!media_route_providers_.contains(provider_id),
        base::NotFatalUntil::M161);
  mojo::Remote<mojom::MediaRouteProvider> bound_remote(
      std::move(media_route_provider_remote));
  bound_remote.set_disconnect_handler(
      base::BindOnce(&MediaRouterDesktop::OnProviderConnectionError,
                     weak_factory_.GetWeakPtr(), provider_id));
  media_route_providers_[provider_id] = std::move(bound_remote);
}

void MediaRouterDesktop::OnSinksReceived(
    mojom::MediaRouteProviderId provider_id,
    const std::string& media_source,
    const std::vector<MediaSinkInternal>& internal_sinks,
    const std::vector<url::Origin>& origins) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  media_sink_service_status_.UpdateAvailableSinks(provider_id, media_source,
                                                  internal_sinks);
  auto it = sinks_queries_.find(MediaSinksQuery::GetKey(media_source).id());
  if (it == sinks_queries_.end()) {
    return;
  }

  std::vector<MediaSink> sinks;
  sinks.reserve(internal_sinks.size());
  for (const auto& internal_sink : internal_sinks) {
    sinks.push_back(internal_sink.sink());
  }

  auto* sinks_query = it->second.get();
  sinks_query->SetSinksForProvider(provider_id, sinks);
  sinks_query->set_origins(origins);
  sinks_query->NotifyObservers();
}

void MediaRouterDesktop::OnIssue(const IssueInfo& issue) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  GetIssueManager()->AddIssue(issue);
}

void MediaRouterDesktop::ClearTopIssueForSink(const MediaSink::Id& sink_id) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  GetIssueManager()->ClearTopIssueForSink(sink_id);
}

void MediaRouterDesktop::OnRoutesUpdated(
    mojom::MediaRouteProviderId provider_id,
    const std::vector<MediaRoute>& routes) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  auto current_routes = GetCurrentRoutes();
  std::vector<MediaRoute> added_routes =
      GetRouteSetDifference(routes, current_routes);
  std::vector<MediaRoute> removed_routes =
      GetRouteSetDifference(current_routes, routes);

  // Update the `current_routes_` and SetRoutesForProvider before
  // AddMirroringMediaControllerHost, since the latter relies on these to be up
  // to date.
  current_routes_ = routes;
  routes_query_.SetRoutesForProvider(provider_id, routes);

  for (const auto& route : added_routes) {
    if (route.IsLocalMirroringRoute()) {
      AddMirroringMediaControllerHost(route);
    }
  }
  for (const auto& route : removed_routes) {
    mirroring_media_controller_hosts_.erase(route.media_route_id());
    encrypted_media_route_observers_.erase(route.media_route_id());
  }

  routes_query_.NotifyObservers();
}

void MediaRouterDesktop::OnPresentationConnectionStateChanged(
    const std::string& route_id,
    blink::mojom::PresentationConnectionState state) {
  NotifyPresentationConnectionStateChange(route_id, state);
}

void MediaRouterDesktop::OnPresentationConnectionClosed(
    const std::string& route_id,
    blink::mojom::PresentationConnectionCloseReason reason,
    const std::string& message) {
  NotifyPresentationConnectionClose(route_id, reason, message);
}

void MediaRouterDesktop::OnRouteMessagesReceived(
    const std::string& route_id,
    std::vector<mojom::RouteMessagePtr> messages) {
  if (messages.empty()) {
    return;
  }

  auto it = message_observers_.find(route_id);
  if (it == message_observers_.end()) {
    return;
  }

  for (auto& observer : *it->second) {
    // TODO(mfoltz): We have to clone the messages here in case there are
    // multiple observers.  This can be removed once we stop passing messages
    // through the MR and use the PresentationConnectionPtr directly.
    std::vector<mojom::RouteMessagePtr> messages_copy;
    for (auto& message : messages) {
      messages_copy.emplace_back(message->Clone());
    }

    observer.OnMessagesReceived(std::move(messages_copy));
  }
}

void MediaRouterDesktop::GetMediaSinkServiceStatus(
    mojom::MediaRouter::GetMediaSinkServiceStatusCallback callback) {
  std::move(callback).Run(media_sink_service_status_.GetStatusAsJSONString());
}

void MediaRouterDesktop::GetLogger(
    mojo::PendingReceiver<mojom::Logger> receiver) {
  logger_.BindReceiver(std::move(receiver));
}

void MediaRouterDesktop::GetDebugger(
    mojo::PendingReceiver<mojom::Debugger> receiver) {
  media_router_debugger_.BindReceiver(std::move(receiver));
}

void MediaRouterDesktop::GetLogsAsString(GetLogsAsStringCallback callback) {
  std::move(callback).Run(logger_.GetLogsAsJson());
}

void MediaRouterDesktop::OnTerminateRouteResult(
    const MediaRoute::Id& route_id,
    mojom::MediaRouteProviderId provider_id,
    const std::optional<std::string>& error_text,
    mojom::RouteRequestResultCode result_code) {
  MediaRouterMetrics::RecordMediaRouteProviderTerminateRoute(result_code,
                                                             provider_id);
}

void MediaRouterDesktop::OnRouteAdded(mojom::MediaRouteProviderId provider_id,
                                      const MediaRoute& route) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  if (routes_query_.AddRouteForProvider(provider_id, route)) {
    current_routes_ =
        routes_query_.cached_route_list().value_or(std::vector<MediaRoute>{});
    if (route.IsLocalMirroringRoute()) {
      AddMirroringMediaControllerHost(route);
    }
  }
  routes_query_.NotifyObservers();
}

void MediaRouterDesktop::RouteResponseReceived(
    const std::string& presentation_id,
    mojom::MediaRouteProviderId provider_id,
    MediaRouteResponseCallback callback,
    bool is_join,
    const std::optional<MediaRoute>& media_route,
    mojom::RoutePresentationConnectionPtr connection,
    const std::optional<std::string>& error_text,
    mojom::RouteRequestResultCode result_code) {
  CHECK(!connection ||
            (connection->connection_remote && connection->connection_receiver),
        base::NotFatalUntil::M161);
  std::unique_ptr<RouteRequestResult> result;
  if (!media_route) {
    // An error occurred.
    const std::string& error = (error_text && !error_text->empty())
                                   ? *error_text
                                   : std::string("Unknown error.");
    result = RouteRequestResult::FromError(error, result_code);
  } else {
    result = RouteRequestResult::FromSuccess(*media_route, presentation_id);
    OnRouteAdded(provider_id, *media_route);
  }

  if (is_join) {
    MediaRouterMetrics::RecordJoinRouteResultCode(result->result_code(),
                                                  provider_id);
  } else {
    MediaRouterMetrics::RecordCreateRouteResultCode(result->result_code(),
                                                    provider_id);
  }

  std::move(callback).Run(std::move(connection), *result);
}

void MediaRouterDesktop::OnLocalDiscoveryPermissionRejected() {
  if (base::FeatureList::IsEnabled(kShowCastPermissionRejectedError)) {
    GetIssueManager()->AddPermissionRejectedIssue();
  }
}

void MediaRouterDesktop::OnMediaControllerBound(const MediaRoute::Id& route_id,
                                                bool success) {
  MediaRouterMojoMetrics::RecordMediaRouteControllerCreationResult(success);
}

// static
base::AutoReset<content::MediaSession*>
MediaRouterDesktop::SetMediaSessionForTest(
    content::MediaSession* media_session) {
  return base::AutoReset<content::MediaSession*>(&g_media_session_for_test,
                                                 media_session);
}

void MediaRouterDesktop::AddMirroringMediaControllerHost(
    const MediaRoute& route) {
  mojo::Remote<media_router::mojom::MediaController> controller_remote;
  mojo::PendingReceiver<media_router::mojom::MediaController>
      controller_receiver = controller_remote.BindNewPipeAndPassReceiver();
  auto host = std::make_unique<MirroringMediaControllerHostImpl>(
      std::move(controller_remote));
  auto observer_remote = host->GetMediaStatusObserverPendingRemote();
  GetMediaController(route.media_route_id(), std::move(controller_receiver),
                     std::move(observer_remote));
  mirroring_media_controller_hosts_[route.media_route_id()] = std::move(host);

  auto it = pending_tab_mirroring_web_contents_.find(route.media_sink_id());
  if (it != pending_tab_mirroring_web_contents_.end()) {
    content::WebContents* web_contents = it->second.get();
    pending_tab_mirroring_web_contents_.erase(it);
    if (web_contents && route.media_source().IsTabMirroringSource()) {
      if (content::MediaSession* media_session =
              GetMediaSession(web_contents)) {
        encrypted_media_route_observers_[route.media_route_id()] =
            std::make_unique<EncryptedMediaRouteObserver>(route, *media_session,
                                                          issue_manager_);
      }
    }
  }
}

void MediaRouterDesktop::InitializeMediaRouteProviders() {
  CHECK(!base::CommandLine::ForCurrentProcess()->HasSwitch(
            kDisableMediaRouteProvidersForTestSwitch),
        base::NotFatalUntil::M161);

  if (!openscreen_platform::SocketFactoryGetter::IsSet()) {
    openscreen_platform::SocketFactoryGetter::Set(
        base::BindRepeating([]() -> network::mojom::SocketFactory* {
          CHECK_CURRENTLY_ON(content::BrowserThread::UI,
                             base::NotFatalUntil::M161);
          static base::NoDestructor<mojo::Remote<network::mojom::SocketFactory>>
              socket_factory;
          if (!socket_factory->is_bound()) {
            network::mojom::NetworkContext* context =
                g_browser_process->system_network_context_manager()
                    ->GetContext();
            if (context) {
              context->CreateSocketFactory(
                  socket_factory->BindNewPipeAndPassReceiver());
              mojo::Remote<network::mojom::SocketFactory>* raw_remote =
                  socket_factory.get();
              socket_factory->set_disconnect_handler(base::BindOnce(
                  [](mojo::Remote<network::mojom::SocketFactory>* remote) {
                    remote->reset();
                  },
                  raw_remote));
            }
          }
          return socket_factory->get();
        }));
  }

  InitializeWiredDisplayMediaRouteProvider();
  InitializeCastMediaRouteProvider();
  InitializeDialMediaRouteProvider();
  if (RedirectionMediaRouteProviderEnabled()) {
    InitializeRedirectionMediaRouteProvider();
  }
}

void MediaRouterDesktop::InitializeWiredDisplayMediaRouteProvider() {
  mojo::PendingRemote<mojom::MediaRouter> media_router_remote;
  MediaRouterDesktop::BindToMojoReceiver(
      media_router_remote.InitWithNewPipeAndPassReceiver());
  mojo::PendingRemote<mojom::MediaRouteProvider> wired_display_provider_remote;
  wired_display_provider_ = std::make_unique<WiredDisplayMediaRouteProvider>(
      wired_display_provider_remote.InitWithNewPipeAndPassReceiver(),
      std::move(media_router_remote), Profile::FromBrowserContext(context()));
  RegisterMediaRouteProvider(mojom::MediaRouteProviderId::WIRED_DISPLAY,
                             std::move(wired_display_provider_remote));
}

void MediaRouterDesktop::InitializeCastMediaRouteProvider() {
  CHECK(media_sink_service_, base::NotFatalUntil::M161);
  auto task_runner =
      cast_channel::CastSocketService::GetInstance()->task_runner();
  mojo::PendingRemote<mojom::MediaRouter> media_router_remote;
  MediaRouterDesktop::BindToMojoReceiver(
      media_router_remote.InitWithNewPipeAndPassReceiver());
  mojo::PendingRemote<mojom::MediaRouteProvider> cast_provider_remote;
  cast_provider_ =
      std::unique_ptr<CastMediaRouteProvider, base::OnTaskRunnerDeleter>(
          new CastMediaRouteProvider(
              cast_provider_remote.InitWithNewPipeAndPassReceiver(),
              std::move(media_router_remote),
              media_sink_service_->GetCastMediaSinkServiceImpl(),
              media_sink_service_->cast_app_discovery_service(),
              GetCastMessageHandler(), GetHashToken(), task_runner),
          base::OnTaskRunnerDeleter(task_runner));
  RegisterMediaRouteProvider(mojom::MediaRouteProviderId::CAST,
                             std::move(cast_provider_remote));
}

void MediaRouterDesktop::InitializeDialMediaRouteProvider() {
  CHECK(media_sink_service_, base::NotFatalUntil::M161);
  mojo::PendingRemote<mojom::MediaRouter> media_router_remote;
  MediaRouterDesktop::BindToMojoReceiver(
      media_router_remote.InitWithNewPipeAndPassReceiver());
  mojo::PendingRemote<mojom::MediaRouteProvider> dial_provider_remote;

  auto* dial_media_sink_service =
      media_sink_service_->GetDialMediaSinkServiceImpl();
  auto task_runner = dial_media_sink_service->task_runner();

  dial_provider_ =
      std::unique_ptr<DialMediaRouteProvider, base::OnTaskRunnerDeleter>(
          new DialMediaRouteProvider(
              dial_provider_remote.InitWithNewPipeAndPassReceiver(),
              std::move(media_router_remote), dial_media_sink_service,
              GetHashToken(), task_runner),
          base::OnTaskRunnerDeleter(task_runner));
  RegisterMediaRouteProvider(mojom::MediaRouteProviderId::DIAL,
                             std::move(dial_provider_remote));
}

void MediaRouterDesktop::InitializeRedirectionMediaRouteProvider() {
#if BUILDFLAG(ENABLE_MEDIA_REMOTING_REDIRECTION)
  mojo::PendingRemote<mojom::MediaRouter> media_router_remote;
  MediaRouterDesktop::BindToMojoReceiver(
      media_router_remote.InitWithNewPipeAndPassReceiver());
  mojo::PendingRemote<mojom::MediaRouteProvider> redirection_provider_remote;
  redirection_provider_ = std::make_unique<RedirectionMediaRouteProvider>(
      redirection_provider_remote.InitWithNewPipeAndPassReceiver(),
      std::move(media_router_remote));
  RegisterMediaRouteProvider(mojom::MediaRouteProviderId::REDIRECTION,
                             std::move(redirection_provider_remote));
#else
  NOTREACHED() << "Redirection Media Route Provider is not enabled.";
#endif  // BUILDFLAG(ENABLE_MEDIA_REMOTING_REDIRECTION)
}

#if BUILDFLAG(IS_WIN)
void MediaRouterDesktop::EnsureMdnsDiscoveryEnabled() {
  CHECK(media_sink_service_, base::NotFatalUntil::M161);
  media_sink_service_->StartMdnsDiscovery();
}

void MediaRouterDesktop::OnFirewallCheckComplete(
    bool firewall_can_use_local_ports) {
  if (firewall_can_use_local_ports) {
    GetLogger()->LogInfo(
        mojom::LogCategory::kDiscovery, kLoggerComponent,
        "Windows firewall allows mDNS. Ensuring mDNS discovery is enabled.", "",
        "", "");
    EnsureMdnsDiscoveryEnabled();
  } else {
    GetLogger()->LogInfo(mojom::LogCategory::kDiscovery, kLoggerComponent,
                         "Windows firewall does not allows mDNS. mDNS "
                         "discovery can be enabled by user gesture.",
                         "", "", "");
  }
}
#endif

std::string MediaRouterDesktop::GetHashToken() {
  return GetReceiverIdHashToken(
      Profile::FromBrowserContext(context())->GetPrefs());
}

void MediaRouterDesktop::DiscoverSinksNow() {
  media_sink_service_->DiscoverSinksNow();
  for (const auto& provider : media_route_providers_) {
    provider.second->DiscoverSinksNow();
  }
}

void MediaRouterDesktop::OnProviderConnectionError(
    mojom::MediaRouteProviderId provider_id) {
  media_route_providers_.erase(provider_id);
}

void MediaRouterDesktop::BindToMojoReceiver(
    mojo::PendingReceiver<mojom::MediaRouter> receiver) {
  receivers_.Add(this, std::move(receiver));
}

void MediaRouterDesktop::CreateRouteWithSelectedDesktop(
    mojom::MediaRouteProviderId provider_id,
    const std::string& sink_id,
    const std::string& presentation_id,
    const url::Origin& origin,
    content::WebContents* web_contents,
    base::TimeDelta timeout,
    mojom::MediaRouteProvider::CreateRouteCallback mr_callback,
    const std::string& err,
    content::DesktopMediaID media_id) {
  if (!err.empty()) {
    std::move(mr_callback)
        .Run(std::nullopt, nullptr, err,
             mojom::RouteRequestResultCode::DESKTOP_PICKER_FAILED);
    return;
  }

  if (media_id.is_null()) {
    std::move(mr_callback)
        .Run(std::nullopt, nullptr, "User canceled capture dialog",
             mojom::RouteRequestResultCode::CANCELLED);
    return;
  }

  media_route_providers_[provider_id]->CreateRoute(
      MediaSource::ForDesktop(media_id.ToString(), media_id.audio_share).id(),
      sink_id, presentation_id, origin, kDefaultFrameTreeNodeId, timeout,
      base::BindOnce(
          [](mojom::MediaRouteProvider::CreateRouteCallback inner_callback,
             const std::optional<media_router::MediaRoute>& route,
             mojom::RoutePresentationConnectionPtr connection,
             const std::optional<std::string>& error_text,
             mojom::RouteRequestResultCode result_code) {
            std::move(inner_callback)
                .Run(route, std::move(connection), error_text, result_code);
          },
          std::move(mr_callback)));
}

std::optional<mojom::MediaRouteProviderId>
MediaRouterDesktop::GetProviderIdForPresentation(
    const std::string& presentation_id) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  if (presentation_id == kAutoJoinPresentationId ||
      presentation_id.starts_with(kCastPresentationIdPrefix)) {
    return mojom::MediaRouteProviderId::CAST;
  }
  for (const auto& provider_to_routes : routes_query_.providers_to_routes()) {
    const mojom::MediaRouteProviderId provider_id = provider_to_routes.first;
    const std::vector<MediaRoute>& routes = provider_to_routes.second;
    CHECK_LE(std::ranges::count(routes, presentation_id,
                                &MediaRoute::presentation_id),
             1, base::NotFatalUntil::M161);
    if (std::ranges::contains(routes, presentation_id,
                              &MediaRoute::presentation_id)) {
      return provider_id;
    }
  }
  return std::nullopt;
}

std::optional<mojom::MediaRouteProviderId>
MediaRouterDesktop::GetProviderIdForRoute(const MediaRoute::Id& route_id) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  for (const auto& provider_to_routes : routes_query_.providers_to_routes()) {
    const mojom::MediaRouteProviderId provider_id = provider_to_routes.first;
    const std::vector<MediaRoute>& routes = provider_to_routes.second;
    if (std::ranges::contains(routes, route_id, &MediaRoute::media_route_id)) {
      return provider_id;
    }
  }
  return std::nullopt;
}

std::optional<mojom::MediaRouteProviderId>
MediaRouterDesktop::GetProviderIdForSink(const MediaSink::Id& sink_id) {
  const MediaSink* sink = GetSinkById(sink_id);
  return sink ? std::make_optional<mojom::MediaRouteProviderId>(
                    sink->provider_id())
              : std::nullopt;
}

const MediaSink* MediaRouterDesktop::GetSinkById(
    const MediaSink::Id& sink_id) const {
  // TODO(takumif): It is inefficient to iterate through all the sinks queries,
  // so there should be one list containing all the sinks.
  for (const auto& sinks_query : sinks_queries_) {
    const std::vector<MediaSink>& sinks =
        sinks_query.second->cached_sink_list();
    CHECK_LE(std::ranges::count(sinks, sink_id, &MediaSink::id), 1,
             base::NotFatalUntil::M161);
    if (const MediaSink* sink =
            base::LinearFind(sinks, sink_id, &MediaSink::id)) {
      return sink;
    }
  }
  return nullptr;
}

const MediaRoute* MediaRouterDesktop::GetRoute(
    const MediaRoute::Id& route_id) const {
  return base::LinearFind(current_routes_, route_id,
                          &MediaRoute::media_route_id);
}

void MediaRouterDesktop::NotifyNewObserversOfExistingRoutes() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  routes_query_.NotifyNewObserversOfExistingRoutes();
}

// NOTE: To record this on Android, will need to move to
// //components/media_router and refactor to avoid the extensions dependency.
void MediaRouterDesktop::RecordPresentationRequestUrlBySink(
    const MediaSource& source,
    mojom::MediaRouteProviderId provider_id) {
  PresentationUrlBySink value = PresentationUrlBySink::kUnknown;
  // URLs that can be rendered in offscreen tabs (for cloud or Chromecast
  // sinks), or on a wired display.
  bool is_normal_url = source.url().SchemeIs(url::kHttpsScheme) ||
#if BUILDFLAG(ENABLE_EXTENSIONS)
                       source.url().SchemeIs(extensions::kExtensionScheme) ||
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)
                       source.url().SchemeIs(url::kFileScheme);
  switch (provider_id) {
    case mojom::MediaRouteProviderId::WIRED_DISPLAY:
      if (is_normal_url) {
        value = PresentationUrlBySink::kNormalUrlToWiredDisplay;
      }
      break;
    case mojom::MediaRouteProviderId::CAST:
      if (source.IsCastPresentationUrl()) {
        value = PresentationUrlBySink::kCastUrlToChromecast;
      } else if (source.IsRemotePlaybackSource()) {
        value = PresentationUrlBySink::kRemotePlayback;
      } else if (is_normal_url) {
        value = PresentationUrlBySink::kNormalUrlToChromecast;
      }
      break;
    case mojom::MediaRouteProviderId::DIAL:
      if (source.IsDialSource()) {
        value = PresentationUrlBySink::kDialUrlToDial;
      }
      break;
    case mojom::MediaRouteProviderId::ANDROID_CAF:
    case mojom::MediaRouteProviderId::REDIRECTION:
    case mojom::MediaRouteProviderId::TEST:
      break;
  }
  base::UmaHistogramEnumeration("MediaRouter.PresentationRequest.UrlBySink2",
                                value);
}

bool MediaRouterDesktop::HasJoinableRoute() const {
  return !(current_routes_.empty());
}

bool MediaRouterDesktop::IsDesktopCaptureEscalation(
    const MediaSource& new_source,
    const std::string& presentation_id) const {
  if (!new_source.IsDesktopMirroringSource()) {
    return false;
  }

  if (presentation_id == kAutoJoinPresentationId) {
    // Auto-join is not supported for desktop mirroring to prevent silent
    // escalation from non-desktop to desktop capture without user consent.
    return true;
  }

  auto current_routes = GetCurrentRoutes();
  auto it = std::ranges::find_if(current_routes, [&](const MediaRoute& route) {
    return route.presentation_id() == presentation_id;
  });
  if (it != current_routes.end()) {
    // Block joining if the target route is not also desktop mirroring.
    // This prevents upgrading to desktop capture without explicit user consent.
    return !it->media_source().IsDesktopMirroringSource();
  }

  // Execution falls through here if a non-existent Cast route ID bypasses
  // prior checks. Returning true treats this as an escalation to block the
  // request.
  return true;
}

bool MediaRouterDesktop::ShouldInitializeMediaRouteProviders() const {
  return !(disable_media_route_providers_for_test_ ||
           base::CommandLine::ForCurrentProcess()->HasSwitch(
               kDisableMediaRouteProvidersForTestSwitch));
}

MediaRouterDesktop::MediaSinksQuery::MediaSinksQuery() = default;

MediaRouterDesktop::MediaSinksQuery::~MediaSinksQuery() = default;

// static
MediaSource MediaRouterDesktop::MediaSinksQuery::GetKey(
    const MediaSource::Id& id) {
  MediaSource source(id);
  if (source.IsTabMirroringSource()) {
    return MediaSource::ForAnyTab();
  }
  return source;
}

// static
MediaSource MediaRouterDesktop::MediaSinksQuery::GetKey(
    const MediaSinksObserver& observer) {
  if (!observer.source()) {
    return MediaSource{""};
  }
  return GetKey(observer.source()->id());
}

void MediaRouterDesktop::MediaSinksQuery::SetSinksForProvider(
    mojom::MediaRouteProviderId provider_id,
    const std::vector<MediaSink>& sinks) {
  std::erase_if(cached_sink_list_, [&provider_id](const MediaSink& sink) {
    return sink.provider_id() == provider_id;
  });
  cached_sink_list_.insert(cached_sink_list_.end(), sinks.begin(), sinks.end());
}

void MediaRouterDesktop::MediaSinksQuery::Reset() {
  cached_sink_list_.clear();
  origins_.clear();
}

void MediaRouterDesktop::MediaSinksQuery::AddObserver(
    MediaSinksObserver* observer) {
  observers_.AddObserver(observer);
  observer->OnSinksUpdated(cached_sink_list_, origins_);
}

void MediaRouterDesktop::MediaSinksQuery::RemoveObserver(
    MediaSinksObserver* observer) {
  observers_.RemoveObserver(observer);
}

void MediaRouterDesktop::MediaSinksQuery::NotifyObservers() {
  for (auto& observer : observers_) {
    observer.OnSinksUpdated(cached_sink_list_, origins_);
  }
}

bool MediaRouterDesktop::MediaSinksQuery::HasObserver(
    MediaSinksObserver* observer) const {
  return observers_.HasObserver(observer);
}

bool MediaRouterDesktop::MediaSinksQuery::HasObservers() const {
  return !observers_.empty();
}

MediaRouterDesktop::MediaRoutesQuery::MediaRoutesQuery() = default;

MediaRouterDesktop::MediaRoutesQuery::~MediaRoutesQuery() = default;

void MediaRouterDesktop::MediaRoutesQuery::SetRoutesForProvider(
    mojom::MediaRouteProviderId provider_id,
    const std::vector<MediaRoute>& routes) {
  providers_to_routes_[provider_id] = routes;
  UpdateCachedRouteList();
}

bool MediaRouterDesktop::MediaRoutesQuery::AddRouteForProvider(
    mojom::MediaRouteProviderId provider_id,
    const MediaRoute& route) {
  std::vector<MediaRoute>& routes = providers_to_routes_[provider_id];
  if (!std::ranges::contains(routes, route.media_route_id(),
                             &MediaRoute::media_route_id)) {
    routes.push_back(route);
    UpdateCachedRouteList();
    return true;
  }
  return false;
}

void MediaRouterDesktop::MediaRoutesQuery::UpdateCachedRouteList() {
  cached_route_list_.emplace();
  for (const auto& provider_to_routes : providers_to_routes_) {
    cached_route_list_->insert(cached_route_list_->end(),
                               provider_to_routes.second.begin(),
                               provider_to_routes.second.end());
  }
}

void MediaRouterDesktop::MediaRoutesQuery::AddObserver(
    MediaRoutesObserver* observer) {
  new_observers_.push_back(observer);
  observers_.AddObserver(observer);
}

void MediaRouterDesktop::MediaRoutesQuery::RemoveObserver(
    MediaRoutesObserver* observer) {
  std::erase(new_observers_, observer);
  observers_.RemoveObserver(observer);
}

void MediaRouterDesktop::MediaRoutesQuery::NotifyObservers() {
  new_observers_.clear();
  for (auto& observer : observers_) {
    observer.OnRoutesUpdated(
        cached_route_list_.value_or(std::vector<MediaRoute>()));
  }
}

bool MediaRouterDesktop::MediaRoutesQuery::HasObserver(
    MediaRoutesObserver* observer) const {
  return observers_.HasObserver(observer);
}

bool MediaRouterDesktop::MediaRoutesQuery::HasObservers() const {
  return !observers_.empty();
}

void MediaRouterDesktop::MediaRoutesQuery::
    NotifyNewObserversOfExistingRoutes() {
  while (!new_observers_.empty()) {
    auto observer = new_observers_.back();
    std::erase(new_observers_, observer);
    observer->OnRoutesUpdated(
        cached_route_list().value_or(std::vector<MediaRoute>{}));
  }
}

}  // namespace media_router
