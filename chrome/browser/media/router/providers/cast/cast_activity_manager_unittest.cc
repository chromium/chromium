// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/router/providers/cast/cast_activity_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/media/router/providers/cast/cast_activity_test_base.h"
#include "chrome/browser/media/router/providers/cast/cast_media_route_provider_metrics.h"
#include "chrome/browser/media/router/providers/cast/cast_session_client.h"
#include "chrome/browser/media/router/providers/cast/mirroring_activity.h"
#include "chrome/browser/media/router/providers/cast/mock_app_activity.h"
#include "chrome/browser/media/router/providers/cast/mock_mirroring_activity.h"
#include "chrome/browser/media/router/providers/cast/test_util.h"
#include "chrome/browser/media/router/test/mock_mojo_media_router.h"
#include "chrome/browser/media/router/test/provider_test_helpers.h"
#include "chrome/test/base/testing_profile.h"
#include "components/media_router/browser/presentation/web_contents_presentation_manager.h"
#include "components/media_router/common/media_source.h"
#include "components/media_router/common/mojom/debugger.mojom.h"
#include "components/media_router/common/mojom/logger.mojom.h"
#include "components/media_router/common/providers/cast/channel/cast_message_util.h"
#include "components/media_router/common/providers/cast/channel/cast_test_util.h"
#include "components/media_router/common/test/mock_logger.h"
#include "components/media_router/common/test/test_helper.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/presentation_request.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/openscreen/src/cast/common/public/cast_streaming_app_ids.h"

using base::test::IsJson;
using base::test::ParseJsonDict;
using testing::_;
using testing::AnyNumber;
using testing::ByRef;
using testing::ElementsAre;
using testing::IsEmpty;
using testing::NiceMock;
using testing::Not;
using testing::Return;
using testing::WithArg;

namespace media_router {

namespace {
constexpr int kChannelId = 42;
constexpr int kChannelId2 = 43;
constexpr char kClientId[] = "theClientId";
constexpr char kOrigin[] = "https://google.com";
constexpr content::FrameTreeNodeId kFrameTreeNodeId =
    content::FrameTreeNodeId(123);
constexpr content::FrameTreeNodeId kFrameTreeNodeId2 =
    content::FrameTreeNodeId(234);
constexpr char kAppId1[] = "ABCDEFGH";
constexpr char kAppId2[] = "BBBBBBBB";
constexpr char kAppParams[] = R"(
{
  "requiredFeatures" : ["STREAM_TRANSFER"],
  "launchCheckerParams" : {
    "credentialsData" : {
      "credentialsType" : "mobile",
      "credentials" : "99843n2idsguyhga"
    }
  }
}
)";
constexpr char kPresentationId[] = "presentationId";
constexpr char kPresentationId2[] = "presentationId2";
constexpr char histogram[] =
    "AccessCodeCast.Session.SavedDeviceRouteCreationDuration";

std::string MakeSourceId(const std::string& app_id = kAppId1,
                         const std::string& app_params = "",
                         const std::string& client_id = kClientId) {
  return base::StrCat(
      {"cast:", app_id, "?clientId=", client_id, "&appParams=", app_params});
}

base::DictValue MakeReceiverStatus(const std::string& app_id,
                                   bool update_display_name = false) {
  return ParseJsonDict(R"({
        "applications": [{
          "appId": ")" +
                       app_id +
                       R"(",
          "displayName": "theDisplayName)" +
                       std::string(update_display_name ? "1" : "2") + R"(",
          "namespaces": [
            {"name": "urn:x-cast:com.google.cast.media"},
            {"name": "urn:x-cast:com.google.foo"},
          ],
          "sessionId": "theSessionId",
          "statusText": "theAppStatus",
          "transportId": "theTransportId",
        }],
      })");
}

class MockLaunchSessionCallback {
 public:
  MOCK_METHOD(void,
              Run,
              (const std::optional<MediaRoute>& route,
               mojom::RoutePresentationConnectionPtr presentation_connections,
               const std::optional<std::string>& error_message,
               media_router::mojom::RouteRequestResultCode result_code));
};

using MockAppActivityCallback = base::RepeatingCallback<void(MockAppActivity*)>;
using MockMirroringActivityCallback =
    base::RepeatingCallback<void(MockMirroringActivity*)>;
}  // namespace

// Test parameters are a boolean indicating whether the client connection should
// be closed by a leave_session message, and the URL used to create the test
// session.
class CastActivityManagerTest : public testing::Test,
                                public CastActivityFactoryForTest {
 public:
  CastActivityManagerTest()
      : socket_service_(content::GetUIThreadTaskRunner({})),
        message_handler_(&socket_service_),
        cast_streaming_app_id_(
            openscreen::cast::GetCastStreamingAudioVideoAppId()) {
    media_sink_service_.AddOrUpdateSink(sink_);
    socket_.set_id(kChannelId);
  }

  ~CastActivityManagerTest() override = default;

  void SetUp() override {
    CastActivityManager::SetActitityFactoryForTest(this);

    router_receiver_ = std::make_unique<mojo::Receiver<mojom::MediaRouter>>(
        &mock_router_, router_remote_.BindNewPipeAndPassReceiver());

    session_tracker_.reset(
        new CastSessionTracker(&media_sink_service_, &message_handler_,
                               socket_service_.task_runner()));

    logger_receiver_ = std::make_unique<mojo::Receiver<mojom::Logger>>(
        &mock_logger_, logger_.BindNewPipeAndPassReceiver());

    manager_ = std::make_unique<CastActivityManager>(
        &media_sink_service_, session_tracker_.get(), &message_handler_,
        router_remote_.get(), logger_, debugger_, "theHashToken");

    ON_CALL(message_handler_, StopSession)
        .WillByDefault(WithArg<3>([this](auto callback) {
          std::move(callback).Run(stop_session_callback_arg_);
        }));

    RunUntilIdle();
  }

  void TearDown() override {
    // This is a no-op for many tests, but it serves as a good sanity check in
    // any case.
    RunUntilIdle();

    manager_.reset();
    CastActivityManager::SetActitityFactoryForTest(nullptr);
  }

  AppActivity* AddAppActivity(const MediaRoute& route,
                              const std::string& app_id) {
    return manager_->AddAppActivity(route, app_id);
  }

  CastActivity* AddMirroringActivity(
      const MediaRoute& route,
      const std::string& app_id,
      content::FrameTreeNodeId frame_tree_node_id,
      const CastSinkExtraData& cast_data) {
    return manager_->AddMirroringActivity(route, app_id, frame_tree_node_id,
                                          cast_data);
  }

  // from CastActivityFactoryForTest
  std::unique_ptr<AppActivity> MakeAppActivity(
      const MediaRoute& route,
      const std::string& app_id) override {
    auto activity = std::make_unique<NiceMock<MockAppActivity>>(route, app_id);
    app_activity_ = activity.get();
    if (use_real_add_client_) {
      UseRealAddClient(activity.get());
    }
    app_activity_callback_.Run(activity.get());
    return activity;
  }

  // Makes `activity` track connected clients like a real AppActivity, so that
  // session join and auto-join logic can be exercised.
  static void UseRealAddClient(MockAppActivity* activity) {
    ON_CALL(*activity, AddClient)
        .WillByDefault([activity](const CastMediaSource& source,
                                  const url::Origin& origin,
                                  content::FrameTreeNodeId frame_tree_node_id) {
          return activity->CastActivity::AddClient(source, origin,
                                                   frame_tree_node_id);
        });
  }

  // from CastActivityFactoryForTest
  std::unique_ptr<MirroringActivity> MakeMirroringActivity(
      const MediaRoute& route,
      const std::string& app_id,
      MirroringActivity::OnStopCallback on_stop,
      OnSourceChangedCallback on_source_changed) override {
    auto activity = std::make_unique<NiceMock<MockMirroringActivity>>(
        route, app_id, std::move(on_stop), std::move(on_source_changed));
    mirroring_activity_ = activity.get();
    mirroring_activity_callback_.Run(activity.get());
    return activity;
  }

  // Run any pending events and verify expectations associated with them.  This
  // method is sometimes called when there are clearly no pending events simply
  // to check expectations for code executed synchronously.
  void RunUntilIdle() {
    task_environment_.RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(&message_handler_);
    testing::Mock::VerifyAndClearExpectations(&mock_router_);
  }

  void ExpectLaunchSessionSuccess(
      const std::optional<MediaRoute>& route,
      mojom::RoutePresentationConnectionPtr presentation_connections,
      const std::optional<std::string>&,
      media_router::mojom::RouteRequestResultCode) {
    ASSERT_TRUE(route);
    route_ = std::make_unique<MediaRoute>(*route);
    presentation_connections_ = std::move(presentation_connections);
  }

  void ExpectLaunchSessionFailure(
      const std::optional<MediaRoute>& route,
      mojom::RoutePresentationConnectionPtr presentation_connections,
      const std::optional<std::string>& error_message,
      media_router::mojom::RouteRequestResultCode result_code) {
    ASSERT_FALSE(route);
    LaunchSessionFailed();
  }

  MOCK_METHOD(void, LaunchSessionFailed, ());

  void CallLaunchSessionCommon(
      const std::string& app_id,
      const std::string& app_params,
      const std::string& client_id,
      mojom::MediaRouteProvider::CreateRouteCallback callback,
      content::FrameTreeNodeId frame_tree_node_id = kFrameTreeNodeId) {
    ExpectSingleRouteUpdate();
    // A launch session request is sent to the sink.
    const std::optional<base::Value> json = base::JSONReader::Read(
        app_params, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
    EXPECT_CALL(message_handler_,
                LaunchSession(kChannelId, app_id, kDefaultLaunchTimeout,
                              testing::ElementsAre("WEB"),
                              testing::Eq(testing::ByRef(json)), _))
        .WillOnce(WithArg<5>([this](auto callback) {
          launch_session_callback_ = std::move(callback);
        }));

    auto source = CastMediaSource::FromMediaSourceId(
        MakeSourceId(app_id, app_params, client_id));
    ASSERT_TRUE(source);

    // Callback needs to be invoked by running |launch_session_callback_|.
    manager_->LaunchSession(*source, sink_, kPresentationId, origin_,
                            frame_tree_node_id, std::move(callback));

    RunUntilIdle();
  }

  void CallLaunchSessionSuccess(
      const std::string& app_id = kAppId1,
      const std::string& app_params = "",
      const std::string& client_id = kClientId,
      content::FrameTreeNodeId frame_tree_node_id = kFrameTreeNodeId) {
    app_activity_callback_ =
        base::BindLambdaForTesting([this](MockAppActivity* activity) {
          // TODO(crbug.com/1291744): Check parameters.
          EXPECT_CALL(*activity, AddClient);
          EXPECT_CALL(*activity, SendMessageToClient).Times(2);
          EXPECT_CALL(*activity, OnSessionSet).WillOnce([this]() {
            EXPECT_EQ(sink_, app_activity_->sink());
          });
          app_activity_callback_ = base::DoNothing();
        });

    CallLaunchSessionCommon(
        app_id, app_params, client_id,
        base::BindOnce(&CastActivityManagerTest::ExpectLaunchSessionSuccess,
                       base::Unretained(this)),
        frame_tree_node_id);
  }

  void CallLaunchSessionFailure(const std::string& app_id = kAppId1,
                                const std::string& app_params = "",
                                const std::string& client_id = kClientId) {
    CallLaunchSessionCommon(
        app_id, app_params, client_id,
        base::BindOnce(&CastActivityManagerTest::ExpectLaunchSessionFailure,
                       base::Unretained(this)));
  }

  void ReceiveLaunchSuccessResponseFromReceiver(
      const std::string& app_id = kAppId1) {
    cast_channel::LaunchSessionResponse response;
    response.result = cast_channel::LaunchSessionResponse::Result::kOk;
    response.receiver_status = MakeReceiverStatus(app_id);

    SetSessionForTest(sink_.id(),
                      CastSession::From(sink_, *response.receiver_status));

    std::move(launch_session_callback_).Run(std::move(response), nullptr);
    RunUntilIdle();
  }

  void LaunchAppSession(const std::string& app_id = kAppId1,
                        const std::string& app_params = "",
                        const std::string& client_id = kClientId) {
    CallLaunchSessionSuccess(app_id, app_params, client_id);

    // 3 things will happen after a launch session response is received:
    // (1) SDK client receives "receiver_action" and "new_session" message.
    // (2) Virtual connection is created.
    // (3) Route list will be updated.

    EXPECT_CALL(message_handler_,
                EnsureConnection(kChannelId, client_id, "theTransportId",
                                 cast_channel::VirtualConnectionType::kStrong));
    EXPECT_CALL(message_handler_,
                SendMediaRequest(kChannelId,
                                 // NOTE: MEDIA_GET_STATUS is translated to
                                 // GET_STATUS inside SendMediaRequest.
                                 IsJson(R"({"type": "MEDIA_GET_STATUS"})"),
                                 client_id, "theTransportId"));

    // MediaRouter is notified of new route.
    ExpectSingleRouteUpdate();

    ReceiveLaunchSuccessResponseFromReceiver(app_id);
  }

  void ExpectAppActivityStoppedTimes(int times) {
    EXPECT_CALL(*app_activity_, SendStopSessionMessageToClients).Times(times);

    if (times == 0) {
      EXPECT_CALL(message_handler_, StopSession).Times(0);
    } else {
      // TODO(crbug.com/1291744): Check other parameters
      EXPECT_CALL(message_handler_, StopSession(kChannelId, _, _, _))
          .Times(times);
    }
  }

  void LaunchNonSdkMirroringSession(
      content::FrameTreeNodeId frame_tree_node_id = kFrameTreeNodeId) {
    mirroring_activity_callback_ =
        base::BindLambdaForTesting([this](MockMirroringActivity* activity) {
          EXPECT_CALL(*activity, OnSessionSet).WillOnce([this]() {
            EXPECT_EQ(sink_, mirroring_activity_->sink());
          });
          mirroring_activity_callback_ = base::DoNothing();
        });

    CallLaunchSessionSuccess(cast_streaming_app_id_, /* app_params */ "",
                             /* client_id */ "", frame_tree_node_id);

    ResolveMirroringSessionLaunch();
  }

  void LaunchCastSdkMirroringSession() {
    CallLaunchSessionSuccess(cast_streaming_app_id_, kAppParams, kClientId);
    mirroring_activity_callback_ =
        base::BindLambdaForTesting([this](MockMirroringActivity* activity) {
          EXPECT_CALL(*activity, OnSessionSet).WillOnce([this]() {
            EXPECT_EQ(sink_, mirroring_activity_->sink());
          });
          mirroring_activity_callback_ = base::DoNothing();
        });
    // We expect EnsureConnection() to be called for both the sender client and
    // |message_handler_.source_id()|. The latter is captured in
    // ResolveMirroringSessionLaunch().
    //
    // CallLaunchSessionSuccess() calls VerifyAndClearExpectations() on
    // |message_handler_|, so this EXPECT_CALL() must come after that.
    EXPECT_CALL(message_handler_,
                EnsureConnection(kChannelId, kClientId, "theTransportId",
                                 cast_channel::VirtualConnectionType::kStrong));
    ResolveMirroringSessionLaunch();
  }

  void ResolveMirroringSessionLaunch() {
    // MediaRouter is notified of new route.
    ExpectSingleRouteUpdate();
    EXPECT_CALL(message_handler_,
                EnsureConnection(kChannelId, message_handler_.source_id(),
                                 "theTransportId",
                                 cast_channel::VirtualConnectionType::kStrong));

    ReceiveLaunchSuccessResponseFromReceiver();
    DCHECK(mirroring_activity_);
  }

  void AddRemoteMirroringSession() {
    auto session =
        CastSession::From(sink2_, MakeReceiverStatus(cast_streaming_app_id_));
    manager_->OnSessionAddedOrUpdated(sink2_, *session);
    SetSessionForTest(sink2_.id(), std::move(session));
    DCHECK(mirroring_activity_);
    DCHECK(!mirroring_activity_->route().is_local());
  }

  void ExpectMirroringActivityStoppedTimes(int times) {
    DCHECK(mirroring_activity_);
    EXPECT_CALL(message_handler_, StopSession).Times(times);
    EXPECT_CALL(*mirroring_activity_, SendStopSessionMessageToClients)
        .Times(times);
  }

  void TerminateSession(bool expect_success, const MediaRoute::Id& route_id) {
    stop_session_callback_arg_ = expect_success ? cast_channel::Result::kOk
                                                : cast_channel::Result::kFailed;
    manager_->TerminateSession(route_id,
                               MakeTerminateRouteCallback(expect_success));
  }

  void TerminateSession(bool expect_success) {
    TerminateSession(expect_success, route_->media_route_id());
  }

  mojom::MediaRouteProvider::TerminateRouteCallback MakeTerminateRouteCallback(
      bool expect_success) {
    return base::BindLambdaForTesting(
        [expect_success](const std::optional<std::string>& error_text,
                         mojom::RouteRequestResultCode result_code) {
          if (expect_success) {
            EXPECT_FALSE(error_text.has_value());
            EXPECT_EQ(mojom::RouteRequestResultCode::OK, result_code);
          } else {
            EXPECT_TRUE(error_text.has_value());
            EXPECT_NE(mojom::RouteRequestResultCode::OK, result_code);
          }
        });
  }

  // Expect a call to OnRoutesUpdated() with a single route, which will be saved
  // in |updated_route_|.
  void ExpectSingleRouteUpdate() {
    updated_route_ = std::nullopt;
    EXPECT_CALL(mock_router_, OnRoutesUpdated(mojom::MediaRouteProviderId::CAST,
                                              ElementsAre(_)))
        .WillOnce(WithArg<1>(
            [this](const auto& routes) { updated_route_ = routes[0]; }));
  }

  // Expect a call to OnRoutesUpdated() with no routes.
  void ExpectEmptyRouteUpdate() {
    updated_route_ = std::nullopt;
    EXPECT_CALL(mock_router_,
                OnRoutesUpdated(mojom::MediaRouteProviderId::CAST, IsEmpty()))
        .Times(1);
  }

  // Expect that OnRoutesUpdated() will not be called.
  void ExpectNoRouteUpdate() {
    updated_route_ = std::nullopt;
    EXPECT_CALL(mock_router_, OnRoutesUpdated).Times(0);
  }

  std::unique_ptr<CastSession> MakeSession(const std::string& app_id,
                                           bool update_display_name = false) {
    return CastSession::From(sink_,
                             MakeReceiverStatus(app_id, update_display_name));
  }

  // Needed because CastSessionTracker::SetSessionForTest is private.
  void SetSessionForTest(const MediaSink::Id& sink_id,
                         std::unique_ptr<CastSession> session) {
    session_tracker_->SetSessionForTest(sink_id, std::move(session));
  }

  // This method starts out with `route_id_to_move` associated with
  // `frame_id_before`, and `route_id_to_terminate` with `frame_id_after`. We
  // move `route_id_to_move` to `frame_id_after`, and that results in the
  // termination of `route_id_to_terminate`.
  void UpdateRouteSourceTabInRoutesMap(
      content::FrameTreeNodeId frame_id_before,
      const MediaRoute::Id& route_id_to_move,
      content::FrameTreeNodeId frame_id_after,
      const MediaRoute::Id& route_id_to_terminate) {
    EXPECT_EQ(2u, manager_->GetRoutes().size());

    // `route_id_to_move` is connected to `sink_`.
    EXPECT_TRUE(manager_->GetRoute(route_id_to_move));
    EXPECT_EQ(manager_->GetSinkForMirroringActivity(frame_id_before), sink_);

    // `route_id_to_terminate` is connected to `sink2_`.
    EXPECT_TRUE(manager_->GetRoute(route_id_to_terminate));
    EXPECT_EQ(manager_->GetSinkForMirroringActivity(frame_id_after), sink2_);

    ExpectMirroringActivityStoppedTimes(1);
    ExpectSingleRouteUpdate();
    manager_->OnSourceChanged(route_id_to_move, frame_id_before,
                              frame_id_after);
    router_remote_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&mock_router_);
    // The route with id `route_id_to_terminate` should be terminated.
    // `frame_id_before` should have no route connected to it.
    // `frame_id_after` should be connected to `route_id_to_move`.

    // Verify that `route_id_to_terminate` was terminated.
    EXPECT_EQ(1u, manager_->GetRoutes().size());
    EXPECT_FALSE(manager_->GetRoute(route_id_to_terminate));
    EXPECT_TRUE(manager_->GetRoute(route_id_to_move));

    // Verify that the source tab has been updated.
    EXPECT_FALSE(manager_->GetSinkForMirroringActivity(frame_id_before));
    EXPECT_EQ(manager_->GetSinkForMirroringActivity(frame_id_after), sink_);

    ExpectNoRouteUpdate();
    manager_->OnSourceChanged(route_id_to_move, frame_id_before,
                              frame_id_after);
    // Nothing is expected to happen as there is no route exist for the given
    // `frame_id_before`.
    EXPECT_EQ(1u, manager_->GetRoutes().size());
    EXPECT_TRUE(manager_->GetRoute(route_id_to_move));
    EXPECT_FALSE(manager_->GetSinkForMirroringActivity(frame_id_before));
    EXPECT_EQ(manager_->GetSinkForMirroringActivity(frame_id_after), sink_);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  NiceMock<MockMojoMediaRouter> mock_router_;
  mojo::Remote<mojom::MediaRouter> router_remote_;
  std::unique_ptr<mojo::Receiver<mojom::MediaRouter>> router_receiver_;
  cast_channel::MockCastSocketService socket_service_;
  cast_channel::MockCastSocket socket_;
  NiceMock<cast_channel::MockCastMessageHandler> message_handler_;
  MediaSinkInternal sink_ = CreateCastSink(kChannelId);
  MediaSinkInternal sink2_ = CreateCastSink(kChannelId2);
  std::unique_ptr<MediaRoute> route_;
  cast_channel::LaunchSessionCallback launch_session_callback_;
  TestMediaSinkService media_sink_service_;
  MockCastAppDiscoveryService app_discovery_service_;
  std::unique_ptr<CastActivityManager> manager_;
  std::unique_ptr<CastSessionTracker> session_tracker_;
  raw_ptr<MockAppActivity, DanglingUntriaged> app_activity_ = nullptr;
  raw_ptr<MockMirroringActivity, DanglingUntriaged> mirroring_activity_ =
      nullptr;
  MockAppActivityCallback app_activity_callback_ = base::DoNothing();
  MockMirroringActivityCallback mirroring_activity_callback_ =
      base::DoNothing();
  const url::Origin origin_ = url::Origin::Create(GURL(kOrigin));
  const MediaSource::Id route_query_ = "theRouteQuery";
  std::optional<MediaRoute> updated_route_;
  cast_channel::Result stop_session_callback_arg_ = cast_channel::Result::kOk;
  mojom::RoutePresentationConnectionPtr presentation_connections_;
  const std::string cast_streaming_app_id_;
  // If true, app activities created by this fixture track connected clients.
  bool use_real_add_client_ = false;
  NiceMock<MockLogger> mock_logger_;
  mojo::Remote<mojom::Logger> logger_;
  std::unique_ptr<mojo::Receiver<mojom::Logger>> logger_receiver_;
  mojo::Remote<mojom::Debugger> debugger_;
};

TEST_F(CastActivityManagerTest, LaunchAppSession) {
  LaunchAppSession();
  EXPECT_EQ(RouteControllerType::kGeneric, route_->controller_type());
}

TEST_F(CastActivityManagerTest, LaunchAppSessionWithAppParams) {
  LaunchAppSession(kAppId1, kAppParams);
  EXPECT_EQ(RouteControllerType::kGeneric, route_->controller_type());
}

TEST_F(CastActivityManagerTest, LaunchSessionSuccessWhenUserAllowed) {
  CallLaunchSessionSuccess();

  cast_channel::LaunchSessionCallbackWrapper out_callback;

  cast_channel::LaunchSessionResponse response;
  response.result =
      cast_channel::LaunchSessionResponse::Result::kPendingUserAuth;
  std::move(launch_session_callback_).Run(std::move(response), &out_callback);

  EXPECT_FALSE(out_callback.callback.is_null());

  cast_channel::LaunchSessionResponse response2;
  response2.result = cast_channel::LaunchSessionResponse::Result::kUserAllowed;
  std::move(out_callback.callback).Run(std::move(response2), &out_callback);

  EXPECT_FALSE(out_callback.callback.is_null());

  cast_channel::LaunchSessionResponse response3;
  response3.result = cast_channel::LaunchSessionResponse::Result::kOk;
  response3.receiver_status = MakeReceiverStatus(kAppId1);

  std::move(out_callback.callback).Run(std::move(response3), &out_callback);

  EXPECT_TRUE(out_callback.callback.is_null());

  RunUntilIdle();

  EXPECT_EQ(RouteControllerType::kGeneric, route_->controller_type());
}

TEST_F(CastActivityManagerTest, LaunchMirroringSession) {
  LaunchNonSdkMirroringSession();
  EXPECT_EQ(RouteControllerType::kMirroring, route_->controller_type());
}

TEST_F(CastActivityManagerTest, LaunchMirroringSessionViaCastSdk) {
  LaunchCastSdkMirroringSession();
  EXPECT_EQ(RouteControllerType::kMirroring, route_->controller_type());
}

TEST_F(CastActivityManagerTest, LaunchSiteInitiatedMirroringSession) {
  // For a session initiated by a website with the mirroring source we should be
  // establishing a presentation connection, even if the client ID isn't set.
  CallLaunchSessionSuccess(cast_streaming_app_id_, /*app_params*/ "",
                           /*client_id*/ "");
  ReceiveLaunchSuccessResponseFromReceiver(cast_streaming_app_id_);
  EXPECT_FALSE(presentation_connections_.is_null());
  EXPECT_EQ(RouteControllerType::kMirroring, route_->controller_type());
}

TEST_F(CastActivityManagerTest, MirroringSessionStopped) {
  LaunchNonSdkMirroringSession();
  ExpectMirroringActivityStoppedTimes(1);
  ExpectEmptyRouteUpdate();
  mirroring_activity_->DidStop();
}

TEST_F(CastActivityManagerTest, LaunchSessionFails) {
  // 3 things will happen:
  // (1) Route is removed
  // (2) Issue will be sent.
  // (3) The PresentationConnection associated with the route will be closed
  //     with error.

  // A launch session request is sent to the sink.
  CallLaunchSessionFailure();

  EXPECT_CALL(
      *app_activity_,
      ClosePresentationConnections(
          blink::mojom::PresentationConnectionCloseReason::CONNECTION_ERROR));
  ExpectEmptyRouteUpdate();
  EXPECT_CALL(mock_router_, OnIssue);

  cast_channel::LaunchSessionResponse response;
  response.result = cast_channel::LaunchSessionResponse::Result::kError;
  std::move(launch_session_callback_).Run(std::move(response), nullptr);
  RunUntilIdle();
}

TEST_F(CastActivityManagerTest, LaunchSessionFailsWhenUserNotAllowed) {
  CallLaunchSessionFailure();

  cast_channel::LaunchSessionCallbackWrapper out_callback;
  cast_channel::LaunchSessionResponse response;
  response.result =
      cast_channel::LaunchSessionResponse::Result::kPendingUserAuth;
  std::move(launch_session_callback_).Run(std::move(response), &out_callback);

  EXPECT_FALSE(out_callback.callback.is_null());

  EXPECT_CALL(
      *app_activity_,
      ClosePresentationConnections(
          blink::mojom::PresentationConnectionCloseReason::CONNECTION_ERROR));
  ExpectEmptyRouteUpdate();

  cast_channel::LaunchSessionResponse response2;
  response2.result =
      cast_channel::LaunchSessionResponse::Result::kUserNotAllowed;
  std::move(out_callback.callback).Run(std::move(response2), &out_callback);
  EXPECT_TRUE(out_callback.callback.is_null());
}

TEST_F(CastActivityManagerTest,
       LaunchSessionFailsWhenNotificationsAreDisabledOnReceiver) {
  CallLaunchSessionFailure();

  EXPECT_CALL(
      *app_activity_,
      ClosePresentationConnections(
          blink::mojom::PresentationConnectionCloseReason::CONNECTION_ERROR));
  ExpectEmptyRouteUpdate();

  cast_channel::LaunchSessionResponse response;
  response.result =
      cast_channel::LaunchSessionResponse::Result::kNotificationDisabled;
  std::move(launch_session_callback_).Run(std::move(response), nullptr);
  RunUntilIdle();
}

TEST_F(CastActivityManagerTest, LaunchSessionFailsWhenSessionIsRemoved) {
  CallLaunchSessionFailure();
  manager_->OnSessionRemoved(sink_);

  // The launch session callback should still be called even if the session was
  // removed before receiving a response from the receiver.
  EXPECT_CALL(*this, LaunchSessionFailed());
  cast_channel::LaunchSessionResponse response;
  response.result = cast_channel::LaunchSessionResponse::Result::kError;
  std::move(launch_session_callback_).Run(std::move(response), nullptr);
}

TEST_F(CastActivityManagerTest, LaunchAppSessionFailsWithAppParams) {
  EXPECT_CALL(message_handler_, LaunchSession).Times(0);
  auto source =
      CastMediaSource::FromMediaSourceId(MakeSourceId(kAppId1, "invalidjson"));
  ASSERT_TRUE(source);

  // Callback will be invoked synchronously.
  manager_->LaunchSession(
      *source, sink_, kPresentationId, origin_, kFrameTreeNodeId,
      base::BindOnce(&CastActivityManagerTest::ExpectLaunchSessionFailure,
                     base::Unretained(this)));

  RunUntilIdle();
}

TEST_F(CastActivityManagerTest, LaunchSessionTerminatesExistingSessionFromTab) {
  LaunchAppSession();
  ExpectAppActivityStoppedTimes(1);

  // Launch a new session from the same tab on a different sink.
  auto source = CastMediaSource::FromMediaSourceId(MakeSourceId(kAppId2));
  manager_->LaunchSession(
      *source, sink2_, kPresentationId2, origin_, kFrameTreeNodeId,
      base::BindOnce(&CastActivityManagerTest::ExpectLaunchSessionSuccess,
                     base::Unretained(this)));
}

TEST_F(CastActivityManagerTest, LaunchSessionTerminatesPendingLaunchFromTab) {
  CallLaunchSessionFailure();
  // Stop session message not sent because session has not launched yet.
  ExpectAppActivityStoppedTimes(0);

  // Launch a new session from the same tab on a different sink.
  auto source = CastMediaSource::FromMediaSourceId(MakeSourceId(kAppId2));
  manager_->LaunchSession(
      *source, sink2_, kPresentationId2, origin_, kFrameTreeNodeId,
      base::BindOnce(&CastActivityManagerTest::ExpectLaunchSessionSuccess,
                     base::Unretained(this)));
}

TEST_F(CastActivityManagerTest, AddRemoveNonLocalActivity) {
  auto session = MakeSession(kAppId1);
  ExpectSingleRouteUpdate();
  manager_->OnSessionAddedOrUpdated(sink_, *session);
  RunUntilIdle();
  ASSERT_TRUE(updated_route_);
  EXPECT_FALSE(updated_route_->is_local());

  ExpectEmptyRouteUpdate();
  manager_->OnSessionRemoved(sink_);
}

TEST_F(CastActivityManagerTest, UpdateNewlyCreatedSession) {
  LaunchAppSession();

  EXPECT_CALL(*app_activity_, OnSessionUpdated).WillOnce([this]() {
    EXPECT_EQ(sink_, app_activity_->sink());
  });
  auto session = MakeSession(kAppId1);
  ExpectSingleRouteUpdate();
  manager_->OnSessionAddedOrUpdated(sink_, *session);
  RunUntilIdle();
  ASSERT_TRUE(updated_route_);
  EXPECT_TRUE(updated_route_->is_local());
}

// This test is essentially the same as UpdateNewlyCreatedSession, but it uses
// mirroring, which at one point was handled differently enough that this test
// would have failed.
TEST_F(CastActivityManagerTest, UpdateNewlyCreatedMirroringSession) {
  LaunchCastSdkMirroringSession();

  ASSERT_TRUE(mirroring_activity_);
  auto session = MakeSession(cast_streaming_app_id_);
  ExpectSingleRouteUpdate();
  manager_->OnSessionAddedOrUpdated(sink_, *session);
  RunUntilIdle();
  ASSERT_TRUE(updated_route_);
  EXPECT_TRUE(updated_route_->is_local());
}

TEST_F(CastActivityManagerTest, OnSessionAddedOrUpdated) {
  LaunchAppSession();
  auto session = MakeSession(kAppId1);
  ExpectSingleRouteUpdate();
  EXPECT_CALL(*app_activity_, OnSessionUpdated(_, "theHashToken"));
  manager_->OnSessionAddedOrUpdated(sink_, *session);
}

// TODO(takumif): Add a test case to terminate a session and launch another.
TEST_F(CastActivityManagerTest, TerminateSession) {
  LaunchAppSession();
  ExpectAppActivityStoppedTimes(1);
  ExpectEmptyRouteUpdate();
  TerminateSession(true);
}

TEST_F(CastActivityManagerTest, TerminateSessionFails) {
  LaunchAppSession();
  ExpectAppActivityStoppedTimes(1);
  ExpectNoRouteUpdate();
  TerminateSession(false);
}

TEST_F(CastActivityManagerTest, DestructorClosesLocalMirroringSession) {
  LaunchNonSdkMirroringSession();
  ExpectMirroringActivityStoppedTimes(1);
  ExpectEmptyRouteUpdate();
  manager_.reset();
}

TEST_F(CastActivityManagerTest, DestructorIgnoresNonlocalMirroringSession) {
  AddRemoteMirroringSession();
  ExpectMirroringActivityStoppedTimes(0);
  manager_.reset();
}

TEST_F(CastActivityManagerTest, DestructorIgnoresAppSession) {
  LaunchAppSession();
  ExpectAppActivityStoppedTimes(0);
  manager_.reset();
}

TEST_F(CastActivityManagerTest, TerminateSessionBeforeLaunchResponse) {
  CallLaunchSessionFailure();
  // Stop session message not sent because session has not launched yet.
  ExpectAppActivityStoppedTimes(0);
  ExpectNoRouteUpdate();
  TerminateSession(true,
                   MediaRoute::GetMediaRouteId(
                       kPresentationId, sink_.id(),
                       MediaSource(MakeSourceId(kAppId1, "", kClientId))));
  ExpectEmptyRouteUpdate();
  ReceiveLaunchSuccessResponseFromReceiver();
}

TEST_F(CastActivityManagerTest, AppMessageFromReceiver) {
  LaunchAppSession();

  // Destination ID matches client ID.
  openscreen::cast::proto::CastMessage message =
      cast_channel::CreateCastMessage("urn:x-cast:com.google.foo",
                                      base::Value(base::DictValue()),
                                      "sourceId", "theClientId");

  EXPECT_CALL(*app_activity_, OnAppMessage(IsCastChannelMessage(message)));
  manager_->OnAppMessage(kChannelId, message);
}

TEST_F(CastActivityManagerTest, OnMediaStatusUpdated) {
  LaunchAppSession();

  const char status[] = R"({"foo": "bar"})";
  std::optional<int> request_id(345);

  EXPECT_CALL(*app_activity_,
              SendMediaStatusToClients(IsJson(status), request_id));
  manager_->OnMediaStatusUpdated(sink_, ParseJsonDict(status), request_id);
}

TEST_F(CastActivityManagerTest, OnSourceChanged) {
  LaunchNonSdkMirroringSession();

  MediaRoute::Id route_id = MediaRoute::GetMediaRouteId(
      kPresentationId, sink_.id(),
      MediaSource(MakeSourceId(cast_streaming_app_id_, /* app_params */ "",
                               /* client_id */ "")));

  // Launch a 2nd session from a different tab on a different sink.
  media_sink_service_.AddOrUpdateSink(sink2_);
  EXPECT_CALL(message_handler_,
              LaunchSession(kChannelId2, cast_streaming_app_id_, _, _, _, _))
      .WillOnce(WithArg<5>([this](auto callback) {
        launch_session_callback_ = std::move(callback);
      }));

  auto source2 =
      CastMediaSource::FromMediaSourceId(MakeSourceId(cast_streaming_app_id_));
  manager_->LaunchSession(
      *source2, sink2_, kPresentationId2, origin_, kFrameTreeNodeId2,
      base::BindOnce(&CastActivityManagerTest::ExpectLaunchSessionSuccess,
                     base::Unretained(this)));

  RunUntilIdle();
  ReceiveLaunchSuccessResponseFromReceiver(cast_streaming_app_id_);

  MediaRoute::Id route_id2 = MediaRoute::GetMediaRouteId(
      kPresentationId2, sink2_.id(), MediaSource(source2->source_id()));

  UpdateRouteSourceTabInRoutesMap(kFrameTreeNodeId, route_id, kFrameTreeNodeId2,
                                  route_id2);
}

TEST_F(CastActivityManagerTest, StartSessionAndRemoveExistingSessionOnSink) {
  LaunchAppSession();

  // Launch another route on the same sink and store it in `route_`.
  EXPECT_CALL(message_handler_, LaunchSession(kChannelId, kAppId2, _, _, _, _))
      .WillOnce(WithArg<5>([this](auto callback) {
        launch_session_callback_ = std::move(callback);
      }));
  auto source = CastMediaSource::FromMediaSourceId(MakeSourceId(kAppId2));
  manager_->LaunchSession(
      *source, sink_, kPresentationId2, origin_, kFrameTreeNodeId2,
      base::BindOnce(&CastActivityManagerTest::ExpectLaunchSessionSuccess,
                     base::Unretained(this)));
  RunUntilIdle();
  ReceiveLaunchSuccessResponseFromReceiver(kAppId2);

  // Removing a session from the sink removes the first route, leaving us with
  // `route_`.
  ExpectSingleRouteUpdate();
  manager_->OnSessionRemoved(sink_);
  RunUntilIdle();
  EXPECT_EQ(updated_route_->media_route_id(), route_->media_route_id());
}

TEST_F(CastActivityManagerTest, FindMirroringActivityByRouteIdNonMirroring) {
  LaunchAppSession();
  EXPECT_FALSE(
      manager_->FindMirroringActivityByRouteId(route_->media_route_id()));
}

TEST_F(CastActivityManagerTest, FindMirroringActivityByRouteId) {
  LaunchCastSdkMirroringSession();
  EXPECT_TRUE(
      manager_->FindMirroringActivityByRouteId(route_->media_route_id()));
}

TEST_F(CastActivityManagerTest, LaunchAccessCodeCastSavedDeviceSuccess) {
  // Set the sink member variable to a saved device.
  sink_.cast_data().discovery_type =
      CastDiscoveryType::kAccessCodeRememberedDevice;

  base::HistogramTester histogram_tester;
  histogram_tester.ExpectTotalCount(histogram, 0);

  // A successful saved device mirroring request should trigger 1 histogram
  // count.
  LaunchNonSdkMirroringSession();
  histogram_tester.ExpectTotalCount(histogram, 1);
}

TEST_F(CastActivityManagerTest, LaunchAccessCodeCastSavedDeviceFailure) {
  // Set the sink member variable to a saved device.
  sink_.cast_data().discovery_type =
      CastDiscoveryType::kAccessCodeRememberedDevice;

  base::HistogramTester histogram_tester;
  histogram_tester.ExpectTotalCount(histogram, 0);

  // A failed saved device mirroring request should trigger 0 histogram count.
  CallLaunchSessionFailure();
  histogram_tester.ExpectTotalCount(histogram, 0);
}

TEST_F(CastActivityManagerTest, LaunchAccessCodeCastInstantDeviceSuccess) {
  base::HistogramTester histogram_tester;
  histogram_tester.ExpectTotalCount(histogram, 0);

  // Set the sink member variable to a instant device.
  sink_.cast_data().discovery_type = CastDiscoveryType::kAccessCodeManualEntry;

  // A successful instant device mirroring request should not trigger any
  // histogram count.
  LaunchNonSdkMirroringSession();
  histogram_tester.ExpectTotalCount(histogram, 0);
}

TEST_F(CastActivityManagerTest, LaunchMdnsInstantDeviceSuccess) {
  base::HistogramTester histogram_tester;
  histogram_tester.ExpectTotalCount(histogram, 0);

  // Set the sink member variable to Mdns.
  sink_.cast_data().discovery_type = CastDiscoveryType::kMdns;

  // A successful instant device mirroring request should not trigger any
  // histogram count.
  LaunchNonSdkMirroringSession();
  histogram_tester.ExpectTotalCount(histogram, 0);
}

// Regression test for crbug.com/500091052.
TEST_F(CastActivityManagerTest, AddAppActivityCollision) {
  MediaSource source(MakeSourceId(kAppId1));
  MediaRoute route(kPresentationId, source, sink_.sink().id(), "description",
                   true);

  // First call to AddAppActivity should succeed.
  AppActivity* activity1 = AddAppActivity(route, kAppId1);
  ASSERT_TRUE(activity1);
  EXPECT_EQ(1u, manager_->GetRoutes().size());

  // Second call with same route_id should overwrite the existing activity
  // instead of creating a dangling pointer.
  AppActivity* activity2 = AddAppActivity(route, kAppId1);
  ASSERT_TRUE(activity2);
  EXPECT_NE(activity1, activity2);
  EXPECT_EQ(1u, manager_->GetRoutes().size());

  // Verify that the pointer in app_activities_ has been updated to the new
  // activity.
  EXPECT_EQ(activity2,
            manager_->app_activities_for_testing().at(route.media_route_id()));
}

// Regression test for crbug.com/500091052.
TEST_F(CastActivityManagerTest, AddMirroringActivityCollision) {
  MediaSource source = MediaSource::ForTab(123);
  MediaRoute route(kPresentationId, source, sink_.sink().id(), "description",
                   true);
  route.set_controller_type(RouteControllerType::kMirroring);

  // First call to AddMirroringActivity should succeed.
  CastActivity* activity1 = AddMirroringActivity(
      route, cast_streaming_app_id_, kFrameTreeNodeId, sink_.cast_data());
  ASSERT_TRUE(activity1);
  EXPECT_EQ(1u, manager_->activities_for_testing().size());

  // Second call with same route_id should overwrite the existing activity.
  CastActivity* activity2 = AddMirroringActivity(
      route, cast_streaming_app_id_, kFrameTreeNodeId, sink_.cast_data());
  ASSERT_TRUE(activity2);
  EXPECT_NE(activity1, activity2);
  EXPECT_EQ(1u, manager_->activities_for_testing().size());

  // Verify that activities_ map has been updated to the new activity.
  EXPECT_EQ(
      activity2,
      manager_->activities_for_testing().at(route.media_route_id()).get());
}

TEST_F(CastActivityManagerTest, AddMirroringActivityOverwritesAppActivity) {
  MediaSource source = MediaSource::ForTab(123);
  MediaRoute route(kPresentationId, source, sink_.sink().id(), "description",
                   true);
  route.set_controller_type(RouteControllerType::kGeneric);

  AppActivity* activity1 = AddAppActivity(route, kAppId1);
  ASSERT_TRUE(activity1);
  EXPECT_EQ(1u, manager_->activities_for_testing().size());
  EXPECT_EQ(activity1,
            manager_->app_activities_for_testing().at(route.media_route_id()));

  // Adding a mirroring activity with the same route ID should overwrite the app
  // activity and remove it from app_activities_.
  CastActivity* activity2 = AddMirroringActivity(
      route, cast_streaming_app_id_, kFrameTreeNodeId, sink_.cast_data());
  ASSERT_TRUE(activity2);
  EXPECT_NE(activity1, activity2);
  EXPECT_EQ(1u, manager_->activities_for_testing().size());
  EXPECT_TRUE(
      manager_->app_activities_for_testing().find(route.media_route_id()) ==
      manager_->app_activities_for_testing().end());
}

namespace {

constexpr char kClientId2[] = "theClientId2";
constexpr char kOtherOrigin[] = "https://example.com";
constexpr char kSessionPresentationId[] = "cast-session_theSessionId";

std::string MakeJoinSourceId(const std::string& app_id,
                             const std::string& client_id,
                             const std::string& auto_join_policy) {
  return base::StrCat({"cast:", app_id, "?clientId=", client_id,
                       "&autoJoinPolicy=", auto_join_policy});
}

struct JoinResult {
  std::optional<MediaRoute> route;
  std::optional<std::string> error_message;
  mojom::RouteRequestResultCode result_code =
      mojom::RouteRequestResultCode::UNKNOWN_ERROR;
};

}  // namespace

// Tests for joining an existing app session, either by session ID (as the
// Cast SDK does when reconnecting) or through an auto-join policy.
class CastActivityManagerJoinTest : public CastActivityManagerTest,
                                    public CastSessionClientFactoryForTest {
 public:
  void SetUp() override {
    CastActivityManagerTest::SetUp();
    use_real_add_client_ = true;
    CastActivity::SetClientFactoryForTest(this);
  }

  void TearDown() override {
    CastActivityManagerTest::TearDown();
    CastActivity::SetClientFactoryForTest(nullptr);
  }

  // from CastSessionClientFactoryForTest
  std::unique_ptr<CastSessionClient> MakeClientForTest(
      const std::string& client_id,
      const url::Origin& origin,
      content::FrameTreeNodeId frame_tree_node_id) override {
    return std::make_unique<NiceMock<MockCastSessionClient>>(
        client_id, origin, frame_tree_node_id);
  }

  // Launches an app session for `kAppId1` from `origin_` and
  // `kFrameTreeNodeId`, with a connected client `kClientId`.
  void LaunchSessionForJoin() {
    LaunchAppSession();
    ASSERT_TRUE(app_activity_);
    ASSERT_EQ("theSessionId", app_activity_->session_id());
    // Expectations set during launch would be oversaturated by a join, so
    // reset them and restore the client tracking behavior.
    testing::Mock::VerifyAndClearExpectations(app_activity_);
    UseRealAddClient(app_activity_);
  }

  JoinResult JoinSession(const std::string& source_id,
                         const std::string& presentation_id,
                         const url::Origin& origin,
                         content::FrameTreeNodeId frame_tree_node_id) {
    auto source = CastMediaSource::FromMediaSourceId(source_id);
    CHECK(source);
    JoinResult result;
    bool called = false;
    manager_->JoinSession(
        *source, presentation_id, origin, frame_tree_node_id,
        base::BindLambdaForTesting(
            [&](const std::optional<MediaRoute>& route,
                mojom::RoutePresentationConnectionPtr,
                const std::optional<std::string>& error_message,
                mojom::RouteRequestResultCode result_code) {
              called = true;
              result.route = route;
              result.error_message = error_message;
              result.result_code = result_code;
            }));
    RunUntilIdle();
    EXPECT_TRUE(called);
    return result;
  }

  // Expects a successful join by `client_id` to send the client a
  // "new_session" message and to open a virtual connection for it.
  void ExpectJoinSuccess(const std::string& client_id) {
    EXPECT_CALL(
        *app_activity_,
        AddClient(testing::Property(&CastMediaSource::client_id, client_id), _,
                  _));
    EXPECT_CALL(*app_activity_, SendMessageToClient(client_id, _));
    EXPECT_CALL(message_handler_,
                EnsureConnection(kChannelId, client_id, "theTransportId",
                                 cast_channel::VirtualConnectionType::kStrong));
  }

  void ExpectNoJoin() {
    EXPECT_CALL(*app_activity_, AddClient).Times(0);
    EXPECT_CALL(message_handler_, EnsureConnection).Times(0);
  }

  const url::Origin other_origin_ = url::Origin::Create(GURL(kOtherOrigin));
};

TEST_F(CastActivityManagerJoinTest, JoinSessionBySessionId) {
  LaunchSessionForJoin();
  ExpectJoinSuccess(kClientId2);

  JoinResult result =
      JoinSession(MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"),
                  kSessionPresentationId, other_origin_, kFrameTreeNodeId2);

  EXPECT_EQ(mojom::RouteRequestResultCode::OK, result.result_code);
  ASSERT_TRUE(result.route);
  EXPECT_EQ(route_->media_route_id(), result.route->media_route_id());
  EXPECT_TRUE(result.route->is_local());
}

TEST_F(CastActivityManagerJoinTest, JoinSessionWithUnknownSessionIdFails) {
  LaunchSessionForJoin();
  ExpectNoJoin();

  JoinResult result =
      JoinSession(MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"),
                  "cast-session_notTheSessionId", origin_, kFrameTreeNodeId);

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
  EXPECT_FALSE(result.route);
}

TEST_F(CastActivityManagerJoinTest,
       JoinSessionWithNonSessionPresentationIdFails) {
  LaunchSessionForJoin();
  ExpectNoJoin();

  // Only "cast-session_<session ID>" presentation IDs can be joined directly.
  JoinResult result =
      JoinSession(MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"),
                  kPresentationId, origin_, kFrameTreeNodeId);

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
}

TEST_F(CastActivityManagerJoinTest, JoinSessionForDifferentAppFails) {
  LaunchSessionForJoin();
  ExpectNoJoin();

  JoinResult result =
      JoinSession(MakeJoinSourceId(kAppId2, kClientId2, "page_scoped"),
                  kSessionPresentationId, origin_, kFrameTreeNodeId);

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
}

TEST_F(CastActivityManagerJoinTest, JoinSessionWithConnectedClientIdFails) {
  LaunchSessionForJoin();
  ExpectNoJoin();

  // `kClientId` is already connected to the session it launched.
  JoinResult result =
      JoinSession(MakeJoinSourceId(kAppId1, kClientId, "page_scoped"),
                  kSessionPresentationId, origin_, kFrameTreeNodeId);

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
}

TEST_F(CastActivityManagerJoinTest, JoinSessionAfterSinkRemovedFails) {
  LaunchSessionForJoin();

  // Removing the sink removes its session, which tears down the activity, so
  // there is no longer a route to join.
  media_sink_service_.RemoveSink(sink_);
  RunUntilIdle();
  app_activity_ = nullptr;
  EXPECT_TRUE(manager_->GetRoutes().empty());

  EXPECT_CALL(message_handler_, EnsureConnection).Times(0);
  JoinResult result =
      JoinSession(MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"),
                  kSessionPresentationId, origin_, kFrameTreeNodeId);

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
}

TEST_F(CastActivityManagerJoinTest, AutoJoinTabAndOriginScopedSameTab) {
  LaunchSessionForJoin();
  ExpectJoinSuccess(kClientId2);

  JoinResult result = JoinSession(
      MakeJoinSourceId(kAppId1, kClientId2, "tab_and_origin_scoped"),
      kAutoJoinPresentationId, origin_, kFrameTreeNodeId);

  EXPECT_EQ(mojom::RouteRequestResultCode::OK, result.result_code);
  ASSERT_TRUE(result.route);
  EXPECT_EQ(route_->media_route_id(), result.route->media_route_id());
}

TEST_F(CastActivityManagerJoinTest, AutoJoinTabAndOriginScopedOtherTabFails) {
  LaunchSessionForJoin();
  ExpectNoJoin();

  JoinResult result = JoinSession(
      MakeJoinSourceId(kAppId1, kClientId2, "tab_and_origin_scoped"),
      kAutoJoinPresentationId, origin_, kFrameTreeNodeId2);

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
}

TEST_F(CastActivityManagerJoinTest,
       AutoJoinTabAndOriginScopedOtherOriginFails) {
  LaunchSessionForJoin();
  ExpectNoJoin();

  JoinResult result = JoinSession(
      MakeJoinSourceId(kAppId1, kClientId2, "tab_and_origin_scoped"),
      kAutoJoinPresentationId, other_origin_, kFrameTreeNodeId);

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
}

TEST_F(CastActivityManagerJoinTest, AutoJoinOriginScopedOtherTab) {
  LaunchSessionForJoin();
  ExpectJoinSuccess(kClientId2);

  JoinResult result =
      JoinSession(MakeJoinSourceId(kAppId1, kClientId2, "origin_scoped"),
                  kAutoJoinPresentationId, origin_, kFrameTreeNodeId2);

  EXPECT_EQ(mojom::RouteRequestResultCode::OK, result.result_code);
  ASSERT_TRUE(result.route);
  EXPECT_EQ(route_->media_route_id(), result.route->media_route_id());
}

TEST_F(CastActivityManagerJoinTest, AutoJoinOriginScopedOtherOriginFails) {
  LaunchSessionForJoin();
  ExpectNoJoin();

  JoinResult result =
      JoinSession(MakeJoinSourceId(kAppId1, kClientId2, "origin_scoped"),
                  kAutoJoinPresentationId, other_origin_, kFrameTreeNodeId);

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
}

TEST_F(CastActivityManagerJoinTest, AutoJoinPageScopedFails) {
  LaunchSessionForJoin();
  ExpectNoJoin();

  // Page-scoped sessions can never be auto-joined, even from the same page.
  JoinResult result =
      JoinSession(MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"),
                  kAutoJoinPresentationId, origin_, kFrameTreeNodeId);

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
}

TEST_F(CastActivityManagerJoinTest, AutoJoinForDifferentAppFails) {
  LaunchSessionForJoin();
  ExpectNoJoin();

  JoinResult result =
      JoinSession(MakeJoinSourceId(kAppId2, kClientId2, "origin_scoped"),
                  kAutoJoinPresentationId, origin_, kFrameTreeNodeId);

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
}

namespace {

class FakeWebContentsPresentationManager
    : public WebContentsPresentationManager {
 public:
  FakeWebContentsPresentationManager() = default;
  ~FakeWebContentsPresentationManager() override = default;

  void SetDefaultPresentationRequest(
      const content::PresentationRequest& request) {
    default_presentation_request_ = request;
  }

  void ClearDefaultPresentationRequest() {
    default_presentation_request_.reset();
  }

  bool HasDefaultPresentationRequest() const override {
    return default_presentation_request_.has_value();
  }

  const content::PresentationRequest& GetDefaultPresentationRequest()
      const override {
    return *default_presentation_request_;
  }

  base::WeakPtr<WebContentsPresentationManager> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }

  void AddObserver(content::PresentationObserver* observer) override {}
  void RemoveObserver(content::PresentationObserver* observer) override {}
  std::vector<MediaRoute> GetMediaRoutes() override { return {}; }
  void OnPresentationResponse(
      const content::PresentationRequest& presentation_request,
      mojom::RoutePresentationConnectionPtr connection,
      const RouteRequestResult& result) override {}

 private:
  std::optional<content::PresentationRequest> default_presentation_request_;
  base::WeakPtrFactory<FakeWebContentsPresentationManager> weak_factory_{this};
};

}  // namespace

class CastActivityManagerMirroringToFlingingTest
    : public CastActivityManagerJoinTest {
 public:
  void SetUp() override {
    CastActivityManagerJoinTest::SetUp();
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(origin_.GetURL());
    presentation_manager_ =
        std::make_unique<FakeWebContentsPresentationManager>();
    WebContentsPresentationManager::SetTestInstance(
        presentation_manager_.get());
  }

  void TearDown() override {
    WebContentsPresentationManager::SetTestInstance(nullptr);
    presentation_manager_.reset();
    web_contents_.reset();
    CastActivityManagerJoinTest::TearDown();
  }

 protected:
  content::FrameTreeNodeId MainFrameTreeNodeId() const {
    return web_contents_->GetPrimaryMainFrame()->GetFrameTreeNodeId();
  }

  void SetDefaultCastApp(const std::string& app_id,
                         const url::Origin& request_origin) {
    presentation_manager_->SetDefaultPresentationRequest(
        content::PresentationRequest(
            web_contents_->GetPrimaryMainFrame()->GetGlobalId(),
            {GURL(MakeSourceId(app_id))}, request_origin));
  }

  JoinResult JoinSessionAndWait(const std::string& source_id,
                                const std::string& presentation_id,
                                const url::Origin& origin,
                                content::FrameTreeNodeId frame_tree_node_id) {
    auto source = CastMediaSource::FromMediaSourceId(source_id);
    CHECK(source);
    JoinResult result;
    base::RunLoop run_loop;
    manager_->JoinSession(*source, presentation_id, origin, frame_tree_node_id,
                          base::BindLambdaForTesting(
                              [&](const std::optional<MediaRoute>& route,
                                  mojom::RoutePresentationConnectionPtr,
                                  const std::optional<std::string>& error,
                                  mojom::RouteRequestResultCode result_code) {
                                result.route = route;
                                result.error_message = error;
                                result.result_code = result_code;
                                run_loop.Quit();
                              }));
    run_loop.Run();
    return result;
  }

  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<FakeWebContentsPresentationManager> presentation_manager_;
};

TEST_F(CastActivityManagerMirroringToFlingingTest,
       AutoJoinWhileMirroringAllowedLaunchesCastApp) {
  base::HistogramTester histogram_tester;
  SetDefaultCastApp(kAppId1, origin_);
  LaunchNonSdkMirroringSession(MainFrameTreeNodeId());
  ASSERT_TRUE(mirroring_activity_);
  ASSERT_TRUE(route_);
  // Clear unused `app_activity_callback_` set by CallLaunchSessionSuccess()
  // during LaunchNonSdkMirroringSession().
  app_activity_callback_ = base::DoNothing();

  ExpectMirroringActivityStoppedTimes(1);
  EXPECT_CALL(mock_router_, OnRoutesUpdated).Times(testing::AtLeast(1));
  base::RunLoop launch_run_loop;
  EXPECT_CALL(message_handler_,
              LaunchSession(kChannelId, kAppId1, kDefaultLaunchTimeout,
                            testing::ElementsAre("WEB"), _, _))
      .WillOnce(WithArg<5>([this, &launch_run_loop](auto callback) {
        launch_session_callback_ = std::move(callback);
        launch_run_loop.Quit();
      }));

  auto source = CastMediaSource::FromMediaSourceId(
      MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"));
  ASSERT_TRUE(source);
  JoinResult result;
  bool called = false;
  manager_->JoinSession(*source, kAutoJoinPresentationId, origin_,
                        MainFrameTreeNodeId(),
                        base::BindLambdaForTesting(
                            [&](const std::optional<MediaRoute>& route,
                                mojom::RoutePresentationConnectionPtr,
                                const std::optional<std::string>& error_message,
                                mojom::RouteRequestResultCode result_code) {
                              called = true;
                              result.route = route;
                              result.error_message = error_message;
                              result.result_code = result_code;
                            }));
  launch_run_loop.Run();
  ASSERT_TRUE(launch_session_callback_);
  ASSERT_TRUE(app_activity_);

  EXPECT_CALL(*app_activity_, SendMessageToClient).Times(2);
  EXPECT_CALL(*app_activity_, OnSessionSet);
  EXPECT_CALL(message_handler_,
              EnsureConnection(kChannelId, kClientId2, "theTransportId",
                               cast_channel::VirtualConnectionType::kStrong));
  EXPECT_CALL(
      message_handler_,
      SendMediaRequest(kChannelId, IsJson(R"({"type": "MEDIA_GET_STATUS"})"),
                       kClientId2, "theTransportId"));

  ReceiveLaunchSuccessResponseFromReceiver(kAppId1);
  EXPECT_TRUE(called);
  EXPECT_EQ(mojom::RouteRequestResultCode::OK, result.result_code);
  ASSERT_TRUE(result.route);
  EXPECT_EQ(kAppId1, app_activity_->app_id());
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingAutoJoinAttempt,
      MirroringToFlingingAutoJoinAttempt::kAllowed, 1);
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingLaunchResult,
      mojom::RouteRequestResultCode::OK, 1);
  testing::Mock::VerifyAndClearExpectations(mirroring_activity_);
  testing::Mock::VerifyAndClearExpectations(&message_handler_);
}

TEST_F(CastActivityManagerMirroringToFlingingTest,
       AutoJoinWhileMirroringLaunchFailureRecordsHistogram) {
  base::HistogramTester histogram_tester;
  SetDefaultCastApp(kAppId1, origin_);
  LaunchNonSdkMirroringSession(MainFrameTreeNodeId());
  ASSERT_TRUE(mirroring_activity_);
  ASSERT_TRUE(route_);
  app_activity_callback_ = base::DoNothing();

  ExpectMirroringActivityStoppedTimes(1);
  EXPECT_CALL(mock_router_, OnRoutesUpdated).Times(testing::AtLeast(1));
  base::RunLoop launch_run_loop;
  EXPECT_CALL(message_handler_,
              LaunchSession(kChannelId, kAppId1, kDefaultLaunchTimeout,
                            testing::ElementsAre("WEB"), _, _))
      .WillOnce(WithArg<5>([this, &launch_run_loop](auto callback) {
        launch_session_callback_ = std::move(callback);
        launch_run_loop.Quit();
      }));

  auto source = CastMediaSource::FromMediaSourceId(
      MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"));
  ASSERT_TRUE(source);
  JoinResult result;
  bool called = false;
  base::RunLoop result_run_loop;
  manager_->JoinSession(*source, kAutoJoinPresentationId, origin_,
                        MainFrameTreeNodeId(),
                        base::BindLambdaForTesting(
                            [&](const std::optional<MediaRoute>& route,
                                mojom::RoutePresentationConnectionPtr,
                                const std::optional<std::string>& error_message,
                                mojom::RouteRequestResultCode result_code) {
                              called = true;
                              result.route = route;
                              result.error_message = error_message;
                              result.result_code = result_code;
                              result_run_loop.Quit();
                            }));
  launch_run_loop.Run();
  ASSERT_TRUE(launch_session_callback_);

  cast_channel::LaunchSessionResponse response;
  response.result = cast_channel::LaunchSessionResponse::Result::kTimedOut;
  std::move(launch_session_callback_).Run(std::move(response), nullptr);
  result_run_loop.Run();

  EXPECT_TRUE(called);
  EXPECT_EQ(mojom::RouteRequestResultCode::TIMED_OUT, result.result_code);
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingAutoJoinAttempt,
      MirroringToFlingingAutoJoinAttempt::kAllowed, 1);
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingLaunchResult,
      mojom::RouteRequestResultCode::TIMED_OUT, 1);
  testing::Mock::VerifyAndClearExpectations(mirroring_activity_);
  testing::Mock::VerifyAndClearExpectations(&message_handler_);
}

TEST_F(CastActivityManagerMirroringToFlingingTest,
       AutoJoinWhileMirroringMissingDefaultRequestDoesNotLaunch) {
  base::HistogramTester histogram_tester;
  LaunchNonSdkMirroringSession(MainFrameTreeNodeId());
  ASSERT_TRUE(mirroring_activity_);
  ASSERT_TRUE(route_);
  const MediaRoute::Id mirroring_route_id = route_->media_route_id();

  EXPECT_CALL(message_handler_, LaunchSession).Times(0);
  ExpectMirroringActivityStoppedTimes(0);

  JoinResult result = JoinSessionAndWait(
      MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"),
      kAutoJoinPresentationId, origin_, MainFrameTreeNodeId());

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
  EXPECT_FALSE(result.route);
  EXPECT_TRUE(manager_->GetRoute(mirroring_route_id));
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingAutoJoinAttempt,
      MirroringToFlingingAutoJoinAttempt::kBlockedDefaultRequestMismatch, 1);
  histogram_tester.ExpectTotalCount(
      kHistogramCastMirroringToFlingingLaunchResult, 0);
  testing::Mock::VerifyAndClearExpectations(mirroring_activity_);
  testing::Mock::VerifyAndClearExpectations(&message_handler_);
}

TEST_F(CastActivityManagerMirroringToFlingingTest,
       AutoJoinWhileMirroringMismatchedAppIdDoesNotLaunch) {
  base::HistogramTester histogram_tester;
  SetDefaultCastApp(kAppId1, origin_);
  LaunchNonSdkMirroringSession(MainFrameTreeNodeId());
  ASSERT_TRUE(mirroring_activity_);
  ASSERT_TRUE(route_);
  const MediaRoute::Id mirroring_route_id = route_->media_route_id();

  EXPECT_CALL(message_handler_, LaunchSession).Times(0);
  ExpectMirroringActivityStoppedTimes(0);

  JoinResult result = JoinSessionAndWait(
      MakeJoinSourceId(kAppId2, kClientId2, "page_scoped"),
      kAutoJoinPresentationId, origin_, MainFrameTreeNodeId());

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
  EXPECT_FALSE(result.route);
  EXPECT_TRUE(manager_->GetRoute(mirroring_route_id));
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingAutoJoinAttempt,
      MirroringToFlingingAutoJoinAttempt::kBlockedDefaultRequestMismatch, 1);
  histogram_tester.ExpectTotalCount(
      kHistogramCastMirroringToFlingingLaunchResult, 0);
  testing::Mock::VerifyAndClearExpectations(mirroring_activity_);
  testing::Mock::VerifyAndClearExpectations(&message_handler_);
}

TEST_F(CastActivityManagerMirroringToFlingingTest,
       AutoJoinWhileMirroringCrossOriginDoesNotLaunch) {
  base::HistogramTester histogram_tester;
  SetDefaultCastApp(kAppId1, origin_);
  LaunchNonSdkMirroringSession(MainFrameTreeNodeId());
  ASSERT_TRUE(mirroring_activity_);
  ASSERT_TRUE(route_);
  const MediaRoute::Id mirroring_route_id = route_->media_route_id();

  EXPECT_CALL(message_handler_, LaunchSession).Times(0);
  ExpectMirroringActivityStoppedTimes(0);

  JoinResult result = JoinSessionAndWait(
      MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"),
      kAutoJoinPresentationId, other_origin_, MainFrameTreeNodeId());

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
  EXPECT_FALSE(result.route);
  EXPECT_TRUE(manager_->GetRoute(mirroring_route_id));
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingAutoJoinAttempt,
      MirroringToFlingingAutoJoinAttempt::kBlockedDefaultRequestMismatch, 1);
  histogram_tester.ExpectTotalCount(
      kHistogramCastMirroringToFlingingLaunchResult, 0);
  testing::Mock::VerifyAndClearExpectations(mirroring_activity_);
  testing::Mock::VerifyAndClearExpectations(&message_handler_);
}

TEST_F(CastActivityManagerMirroringToFlingingTest,
       AutoJoinWhileMirroringRejectsSubframeTreeNodeId) {
  base::HistogramTester histogram_tester;
  SetDefaultCastApp(kAppId1, origin_);
  LaunchNonSdkMirroringSession(MainFrameTreeNodeId());
  ASSERT_TRUE(mirroring_activity_);
  ASSERT_TRUE(route_);
  const MediaRoute::Id mirroring_route_id = route_->media_route_id();

  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  ASSERT_TRUE(subframe);

  EXPECT_CALL(message_handler_, LaunchSession).Times(0);
  ExpectMirroringActivityStoppedTimes(0);

  JoinResult result = JoinSessionAndWait(
      MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"),
      kAutoJoinPresentationId, origin_, subframe->GetFrameTreeNodeId());

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
  EXPECT_FALSE(result.route);
  EXPECT_TRUE(manager_->GetRoute(mirroring_route_id));
  histogram_tester.ExpectTotalCount(
      kHistogramCastMirroringToFlingingAutoJoinAttempt, 0);
  histogram_tester.ExpectTotalCount(
      kHistogramCastMirroringToFlingingLaunchResult, 0);
  testing::Mock::VerifyAndClearExpectations(mirroring_activity_);
  testing::Mock::VerifyAndClearExpectations(&message_handler_);
}

TEST_F(CastActivityManagerMirroringToFlingingTest,
       AutoJoinWhileMirroringRejectsNonCastUrl) {
  base::HistogramTester histogram_tester;
  SetDefaultCastApp(kAppId1, origin_);
  LaunchNonSdkMirroringSession(MainFrameTreeNodeId());
  ASSERT_TRUE(mirroring_activity_);
  ASSERT_TRUE(route_);
  const MediaRoute::Id mirroring_route_id = route_->media_route_id();

  EXPECT_CALL(message_handler_, LaunchSession).Times(0);
  ExpectMirroringActivityStoppedTimes(0);

  JoinResult result = JoinSessionAndWait("https://evil.example/offscreen",
                                         kAutoJoinPresentationId, origin_,
                                         MainFrameTreeNodeId());

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
  EXPECT_FALSE(result.route);
  EXPECT_TRUE(manager_->GetRoute(mirroring_route_id));
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingAutoJoinAttempt,
      MirroringToFlingingAutoJoinAttempt::kBlockedInvalidSource, 1);
  histogram_tester.ExpectTotalCount(
      kHistogramCastMirroringToFlingingLaunchResult, 0);
  testing::Mock::VerifyAndClearExpectations(mirroring_activity_);
  testing::Mock::VerifyAndClearExpectations(&message_handler_);
}

TEST_F(CastActivityManagerMirroringToFlingingTest,
       AutoJoinWhileMirroringRejectsStreamingApp) {
  base::HistogramTester histogram_tester;
  SetDefaultCastApp(kAppId1, origin_);
  LaunchNonSdkMirroringSession(MainFrameTreeNodeId());
  ASSERT_TRUE(mirroring_activity_);
  ASSERT_TRUE(route_);
  const MediaRoute::Id mirroring_route_id = route_->media_route_id();

  EXPECT_CALL(message_handler_, LaunchSession).Times(0);
  ExpectMirroringActivityStoppedTimes(0);

  JoinResult result = JoinSessionAndWait(
      MakeJoinSourceId(cast_streaming_app_id_, kClientId2, "page_scoped"),
      kAutoJoinPresentationId, origin_, MainFrameTreeNodeId());

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
  EXPECT_FALSE(result.route);
  EXPECT_TRUE(manager_->GetRoute(mirroring_route_id));
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingAutoJoinAttempt,
      MirroringToFlingingAutoJoinAttempt::kBlockedInvalidSource, 1);
  histogram_tester.ExpectTotalCount(
      kHistogramCastMirroringToFlingingLaunchResult, 0);
  testing::Mock::VerifyAndClearExpectations(mirroring_activity_);
  testing::Mock::VerifyAndClearExpectations(&message_handler_);
}

TEST_F(CastActivityManagerMirroringToFlingingTest,
       AutoJoinWhileMirroringRejectsCastThisTabPolicy) {
  base::HistogramTester histogram_tester;
  SetDefaultCastApp(kAppId1, origin_);
  LaunchNonSdkMirroringSession(MainFrameTreeNodeId());
  ASSERT_TRUE(mirroring_activity_);
  ASSERT_TRUE(route_);
  const MediaRoute::Id mirroring_route_id = route_->media_route_id();

  EXPECT_CALL(message_handler_, LaunchSession).Times(0);
  ExpectMirroringActivityStoppedTimes(0);

  JoinResult result = JoinSessionAndWait(
      base::StrCat({"cast:", kAppId1, "?clientId=", kClientId2,
                    "&defaultActionPolicy=cast_this_tab"}),
      kAutoJoinPresentationId, origin_, MainFrameTreeNodeId());

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
  EXPECT_FALSE(result.route);
  EXPECT_TRUE(manager_->GetRoute(mirroring_route_id));
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingAutoJoinAttempt,
      MirroringToFlingingAutoJoinAttempt::kBlockedCastThisTabPolicy, 1);
  histogram_tester.ExpectTotalCount(
      kHistogramCastMirroringToFlingingLaunchResult, 0);
  testing::Mock::VerifyAndClearExpectations(mirroring_activity_);
  testing::Mock::VerifyAndClearExpectations(&message_handler_);
}

TEST_F(CastActivityManagerMirroringToFlingingTest,
       AutoJoinWhileMirroringReturnsNotFoundIfMirroringStopsBeforeCheck) {
  base::HistogramTester histogram_tester;
  SetDefaultCastApp(kAppId1, origin_);
  LaunchNonSdkMirroringSession(MainFrameTreeNodeId());
  ASSERT_TRUE(mirroring_activity_);
  ASSERT_TRUE(route_);

  auto source = CastMediaSource::FromMediaSourceId(
      MakeJoinSourceId(kAppId1, kClientId2, "page_scoped"));
  ASSERT_TRUE(source);
  JoinResult result;
  base::RunLoop run_loop;
  EXPECT_CALL(message_handler_, LaunchSession).Times(0);
  manager_->JoinSession(*source, kAutoJoinPresentationId, origin_,
                        MainFrameTreeNodeId(),
                        base::BindLambdaForTesting(
                            [&](const std::optional<MediaRoute>& route,
                                mojom::RoutePresentationConnectionPtr,
                                const std::optional<std::string>& error_message,
                                mojom::RouteRequestResultCode result_code) {
                              result.route = route;
                              result.error_message = error_message;
                              result.result_code = result_code;
                              run_loop.Quit();
                            }));

  // Stop the mirroring activity before the UI-thread check reply executes.
  ExpectMirroringActivityStoppedTimes(1);
  ExpectEmptyRouteUpdate();
  TerminateSession(true);
  run_loop.Run();

  EXPECT_EQ(mojom::RouteRequestResultCode::ROUTE_NOT_FOUND, result.result_code);
  EXPECT_FALSE(result.route);
  histogram_tester.ExpectUniqueSample(
      kHistogramCastMirroringToFlingingAutoJoinAttempt,
      MirroringToFlingingAutoJoinAttempt::kMirroringStoppedBeforeCheck, 1);
  histogram_tester.ExpectTotalCount(
      kHistogramCastMirroringToFlingingLaunchResult, 0);
  testing::Mock::VerifyAndClearExpectations(&message_handler_);
}

}  // namespace media_router
