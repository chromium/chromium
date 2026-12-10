// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/global_media_controls/media_notification_service.h"

#include <memory>
#include <utility>

#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/media/router/chrome_media_router_factory.h"
#include "chrome/browser/ui/global_media_controls/cast_device_list_host.h"
#include "chrome/browser/ui/global_media_controls/cast_media_notification_producer.h"
#include "chrome/browser/ui/global_media_controls/test_helper.h"
#include "chrome/browser/ui/media_router/cast_dialog_model.h"
#include "chrome/browser/ui/media_router/media_route_starter.h"
#include "chrome/browser/ui/media_router/query_result_manager.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/global_media_controls/public/media_item_manager.h"
#include "components/global_media_controls/public/media_session_item_producer.h"
#include "components/global_media_controls/public/media_session_notification_item.h"
#include "components/global_media_controls/public/mojom/device_service.mojom.h"
#include "components/global_media_controls/public/test/mock_device_service.h"
#include "components/global_media_controls/public/test/mock_media_dialog_delegate.h"
#include "components/media_message_center/media_notification_item.h"
#include "components/media_message_center/media_notification_util.h"
#include "components/media_router/browser/presentation/start_presentation_context.h"
#include "components/media_router/browser/test/mock_media_router.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_media_session.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "media/base/media_switches.h"
#include "services/media_session/public/mojom/audio_focus.mojom.h"
#include "services/media_session/public/mojom/media_session.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/time/time.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/user_education/tutorial_identifiers.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/tutorial/tutorial_service.h"
#include "components/user_education/test/mock_feature_promo_controller.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/web_contents_tester.h"
#include "ui/base/test/mock_base_window.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)

namespace mojom {
using global_media_controls::mojom::DeviceListClient;
using global_media_controls::mojom::DeviceListHost;
using global_media_controls::mojom::DevicePtr;
}  // namespace mojom

using global_media_controls::test::MockDeviceListClient;
using media_router::MediaRoute;
using media_router::StartPresentationContext;
using media_session::mojom::AudioFocusRequestState;
using media_session::mojom::AudioFocusRequestStatePtr;
using media_session::mojom::MediaSessionInfo;
using media_session::mojom::MediaSessionInfoPtr;
using testing::_;
using testing::AtLeast;
using testing::Expectation;
using testing::NiceMock;
using testing::Return;

#if !BUILDFLAG(IS_CHROMEOS)
using feature_engagement::kIPHGMCSaveVideoFrameFeature;
using media_session::mojom::MediaPlaybackState;
using SessionState = media_session::mojom::MediaSessionInfo::SessionState;
using user_education::test::MatchFeaturePromoParams;

namespace {

struct IphSessionInfoOptions {
  SessionState state = SessionState::kSuspended;
  MediaPlaybackState playback_state = MediaPlaybackState::kPaused;
  bool is_controllable = true;
  bool has_presentation = false;
};

class IphTestBrowserContext : public content::WebContentsDelegate {
 public:
  explicit IphTestBrowserContext(ChromeRenderViewHostTestHarness* harness)
      : harness_(harness), user_education_(&browser_) {
    ON_CALL(window_, IsActive()).WillByDefault(Return(true));
    ON_CALL(window_, IsFullscreen()).WillByDefault(Return(false));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::TYPE_NORMAL));
    ON_CALL(browser_, GetWindow()).WillByDefault(Return(&window_));
    ON_CALL(browser_, GetWeakPtr()).WillByDefault([this]() {
      return browser_weak_factory_.GetWeakPtr();
    });
    ON_CALL(tab_, GetBrowserWindowInterface()).WillByDefault(Return(&browser_));
    ON_CALL(tab_, IsActivated()).WillByDefault(Return(true));
    ResetUserEducation();
    harness_->web_contents()->SetDelegate(this);
    tabs::TabLookupFromWebContents::CreateForWebContents(
        harness_->web_contents(), &tab_);
  }

  ~IphTestBrowserContext() override {
    // Destroy WebContents before `this` (WebContentsDelegate) and `tab_`.
    if (auto* wc = harness_->web_contents()) {
      wc->SetDelegate(nullptr);
      harness_->DeleteContents();
    }
  }

  bool IsFullscreenForTabOrPending(
      const content::WebContents* web_contents) override {
    return is_fullscreen_;
  }

  void ExpectShow() {
    EXPECT_CALL(user_education_, MaybeShowFeaturePromo(MatchFeaturePromoParams(
                                     kIPHGMCSaveVideoFrameFeature)))
        .WillOnce(Return(true));
  }

  void ExpectAbort() {
    EXPECT_CALL(user_education_,
                AbortFeaturePromo(testing::Ref(kIPHGMCSaveVideoFrameFeature)))
        .WillOnce(Return(true));
  }

  void ResetUserEducation() {
    testing::Mock::VerifyAndClearExpectations(&user_education_);
    EXPECT_CALL(user_education_, IsFeaturePromoQueued(_))
        .Times(testing::AnyNumber())
        .WillRepeatedly(Return(false));
    EXPECT_CALL(user_education_, IsFeaturePromoActive(_))
        .Times(testing::AnyNumber())
        .WillRepeatedly(Return(false));
  }

  NiceMock<ui::MockBaseWindow>& window() { return window_; }
  NiceMock<MockBrowserWindowInterface>& browser() { return browser_; }
  MockBrowserUserEducationInterface& user_education() {
    return user_education_;
  }
  tabs::MockTabInterface& tab() { return tab_; }
  void set_is_fullscreen(bool is_fullscreen) { is_fullscreen_ = is_fullscreen; }

 private:
  raw_ptr<ChromeRenderViewHostTestHarness> harness_;
  NiceMock<ui::MockBaseWindow> window_;
  NiceMock<MockBrowserWindowInterface> browser_;
  testing::StrictMock<MockBrowserUserEducationInterface> user_education_;
  tabs::MockTabInterface tab_;
  bool is_fullscreen_ = false;
  base::WeakPtrFactory<BrowserWindowInterface> browser_weak_factory_{&browser_};
};

}  // namespace
#endif  // !BUILDFLAG(IS_CHROMEOS)

class MediaNotificationServiceTest : public ChromeRenderViewHostTestHarness {
 public:
  MediaNotificationServiceTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            base::test::TaskEnvironment::MainThreadType::UI) {}
  ~MediaNotificationServiceTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    media_router::ChromeMediaRouterFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating(&media_router::MockMediaRouter::Create));
    service_ = std::make_unique<MediaNotificationService>(profile(), false);
  }

  void TearDown() override {
    SimulateCloseDialog();
    service_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  base::UnguessableToken SimulatePlayingControllableMedia(
      base::UnguessableToken id) {
    SimulateFocusGained(id, true);
    SimulateNecessaryMetadata(id);
    return id;
  }

  base::UnguessableToken SimulatePlayingControllableMediaForWebContents(
      content::WebContents* contents) {
    content::MediaSession::Get(contents);
    auto id = content::MediaSession::GetRequestIdFromWebContents(contents);
    SimulatePlayingControllableMedia(id);
    base::RunLoop().RunUntilIdle();
    return id;
  }

  AudioFocusRequestStatePtr CreateFocusRequest(const base::UnguessableToken& id,
                                               bool controllable) {
    MediaSessionInfoPtr session_info(MediaSessionInfo::New());
    session_info->is_controllable = controllable;

    AudioFocusRequestStatePtr focus(AudioFocusRequestState::New());
    focus->request_id = id;
    focus->session_info = std::move(session_info);
    return focus;
  }

  void SimulateFocusGained(const base::UnguessableToken& id,
                           bool controllable) {
    service_->media_session_item_producer_->OnFocusGained(
        CreateFocusRequest(id, controllable));
  }

  void SimulateFocusLost(const base::UnguessableToken& id) {
    AudioFocusRequestStatePtr focus(AudioFocusRequestState::New());
    focus->request_id = id;
    service_->media_session_item_producer_->OnFocusLost(std::move(focus));
  }

  void SimulateRequestIdReleased(const base::UnguessableToken& id) {
    service_->media_session_item_producer_->OnRequestIdReleased(id);
  }

  void SimulateNecessaryMetadata(const base::UnguessableToken& id) {
    // In order for the MediaNotificationItem to tell the
    // MediaNotificationService to show a media session, that session needs
    // a title and artist. Typically this would happen through the media session
    // service, but since the service doesn't run for this test, we'll manually
    // grab the MediaNotificationItem from the MediaNotificationService and
    // set the metadata.
    auto* session_item = GetNotificationSessionItem(id);
    ASSERT_NE(nullptr, session_item);

    media_session::MediaMetadata metadata;
    metadata.title = u"title";
    metadata.artist = u"artist";
    session_item->MediaSessionMetadataChanged(std::move(metadata));
  }

  void SimulateDialogOpened(
      global_media_controls::test::MockMediaDialogDelegate* delegate) {
    service_->media_item_manager()->SetDialogDelegate(delegate);
    base::RunLoop().RunUntilIdle();
  }

  void SimulateCloseDialog() {
    service_->media_item_manager()->SetDialogDelegate(nullptr);
    base::RunLoop().RunUntilIdle();
  }

  void SimulateDialogOpenedForPresentationRequest(
      global_media_controls::test::MockMediaDialogDelegate* delegate,
      content::WebContents* content) {
    service_->SetDialogDelegateForWebContents(delegate, content);
  }

  void SimulateMediaRoutesUpdate(
      const std::vector<media_router::MediaRoute>& routes) {
    service_->cast_notification_producer_->OnRoutesUpdated(routes);
  }

  global_media_controls::MediaSessionNotificationItem*
  GetNotificationSessionItem(const base::UnguessableToken& id) {
    return static_cast<global_media_controls::MediaSessionNotificationItem*>(
        service_->media_session_item_producer_->GetMediaItem(id.ToString())
            .get());
  }

#if !BUILDFLAG(IS_CHROMEOS)
  // Sends a MediaSessionInfo update; defaults to a controllable paused state.
  void SendIphSessionInfo(const std::string& id_str,
                          IphSessionInfoOptions options = {}) {
    auto session_info = MediaSessionInfo::New();
    session_info->state = options.state;
    session_info->playback_state = options.playback_state;
    session_info->is_controllable = options.is_controllable;
    session_info->has_presentation = options.has_presentation;
    service()->OnMediaSessionInfoChanged(id_str, std::move(session_info));
  }

  void SimulateEligiblePlayingVideo(
      const std::string& id_str,
      base::TimeDelta playback_time = base::Seconds(10)) {
    SendIphSessionInfo(id_str,
                       {.state = SessionState::kActive,
                        .playback_state = MediaPlaybackState::kPlaying});
    service()->OnMediaSessionActionsChanged(
        id_str, {media_session::mojom::MediaSessionAction::kSaveVideoFrame});
    service()->OnMediaSessionPositionChanged(
        id_str,
        media_session::MediaPosition(1.0, base::Seconds(600), base::Seconds(5),
                                     /*end_of_media=*/false));
    task_environment()->FastForwardBy(playback_time);
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  void ResetServiceForAllProfiles() {
    service_->Shutdown();
    service_ = std::make_unique<MediaNotificationService>(
        profile(), /*show_from_all_profiles=*/true);
  }

  MediaNotificationService* service() { return service_.get(); }

 private:
  std::unique_ptr<MediaNotificationService> service_;
};

// This class enables the features for starting/stopping cast sessions from
// the Zenith dialog.
// Also, it sets up the MockWebContentsPresentationManager as a test instance
// that's used by the MediaNotificationService to get MediaRoute updates.
class MediaNotificationServiceCastTest : public MediaNotificationServiceTest {
 public:
  void SetUp() override {
    presentation_manager_ =
        std::make_unique<NiceMock<MockWebContentsPresentationManager>>();
    media_router::WebContentsPresentationManager::SetTestInstance(
        presentation_manager_.get());
    MediaNotificationServiceTest::SetUp();
  }

  void TearDown() override {
    MediaNotificationService::SetMediaSessionForTest(nullptr);
    media_router::WebContentsPresentationManager::SetTestInstance(nullptr);
    MediaNotificationServiceTest::TearDown();
  }

  media_router::MediaRoute CreateMediaRoute(
      media_router::MediaRoute::Id route_id) {
    media_router::MediaRoute media_route(
        route_id, media_router::MediaSource("cast:123456"), "sink_id",
        "description", true);
    media_route.set_controller_type(
        media_router::RouteControllerType::kGeneric);
    return media_route;
  }

  content::PresentationRequest CreatePresentationRequest() {
    return content::PresentationRequest(main_rfh()->GetGlobalId(),
                                        {GURL(), GURL()},
                                        url::Origin::Create(GURL()));
  }

  bool HasPresentationContextForSession(const std::string& session_id) {
    return service()->HasPresentationContextForSession(session_id);
  }

  std::unique_ptr<StartPresentationContext> CreateStartPresentationContext(
      content::PresentationRequest presentation_request,
      StartPresentationContext::PresentationConnectionCallback success_cb =
          base::DoNothing(),
      StartPresentationContext::PresentationConnectionErrorCallback error_cb =
          base::DoNothing()) {
    return std::make_unique<StartPresentationContext>(
        presentation_request, std::move(success_cb), std::move(error_cb));
  }

  // Simulate a supplementalNotification for |web_contents()|.
  std::string SimulateSupplementalNotification() {
    auto presentation_request = CreatePresentationRequest();

    // Create a SupplementalDevicePickerItem.
    service()->OnStartPresentationContextCreated(
        CreateStartPresentationContext(presentation_request));
    base::RunLoop().RunUntilIdle();
    auto notification_id =
        service()
            ->supplemental_device_picker_producer_
            ->GetOrCreateNotificationItem(base::UnguessableToken::Create())
            .id();
    EXPECT_FALSE(notification_id.empty());
    auto item = service()
                    ->presentation_request_notification_producer_
                    ->GetNotificationItem();
    EXPECT_TRUE(item);
    EXPECT_EQ(item->request(), presentation_request);
    return notification_id;
  }

  void SetMediaRoutesManagedByPresentationManager(
      std::vector<media_router::MediaRoute> routes) {
    ON_CALL(*presentation_manager_, GetMediaRoutes())
        .WillByDefault(Return(routes));
  }

  base::WeakPtr<PresentationRequestNotificationItem>
  GetSupplementalNotification() {
    return service()
        ->presentation_request_notification_producer_->GetNotificationItem();
  }

  template <class T>
  mojo::PendingRemote<T> TakeRemote(mojo::Receiver<T>& receiver,
                                    int expected_disconnect_count) {
    auto remote = receiver.BindNewPipeAndPassRemote();
    receiver.set_disconnect_handler(receiver_disconnect_handler_.Get());
    EXPECT_CALL(receiver_disconnect_handler_, Run())
        .Times(expected_disconnect_count);
    return remote;
  }

  template <class T>
  mojo::PendingRemote<T> TakeRemoteAndExpectDisconnect(
      mojo::Receiver<T>& receiver) {
    return TakeRemote(receiver, /*expected_disconnect_count=*/1);
  }

  template <class T>
  mojo::PendingRemote<T> TakeRemoteAndExpectNoDisconnect(
      mojo::Receiver<T>& receiver) {
    return TakeRemote(receiver, /*expected_disconnect_count=*/0);
  }

  template <class T>
  mojo::PendingReceiver<T> TakeReceiver(mojo::Remote<T>& remote,
                                        int expected_disconnect_count) {
    auto receiver = remote.BindNewPipeAndPassReceiver();
    remote.set_disconnect_handler(remote_disconnect_handler_.Get());
    EXPECT_CALL(remote_disconnect_handler_, Run())
        .Times(expected_disconnect_count);
    return receiver;
  }

  template <class T>
  mojo::PendingReceiver<T> TakeReceiverAndExpectDisconnect(
      mojo::Remote<T>& remote) {
    return TakeReceiver(remote, /*expected_disconnect_count=*/1);
  }

  template <class T>
  mojo::PendingReceiver<T> TakeReceiverAndExpectNoDisconnect(
      mojo::Remote<T>& remote) {
    return TakeReceiver(remote, /*expected_disconnect_count=*/0);
  }

  bool HasPresentationContext() { return service()->context_ != nullptr; }

  std::unique_ptr<media_router::CastDialogController>
  CreateCastDialogControllerForSession(const std::string& id) {
    return service()->CreateCastDialogControllerForSession(id);
  }

  MockWebContentsPresentationManager* presentation_manager() {
    return presentation_manager_.get();
  }

 private:
  std::unique_ptr<MockWebContentsPresentationManager> presentation_manager_;
  base::MockCallback<base::OnceClosure> remote_disconnect_handler_;
  base::MockCallback<base::OnceClosure> receiver_disconnect_handler_;
};

// CastMediaNotificationProducer is owned by
// CastMediaNotificationProducerKeyedService in Ash.
#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(MediaNotificationServiceCastTest,
       ShowCastSessionsForPresentationRequest) {
  NiceMock<global_media_controls::test::MockMediaDialogDelegate>
      dialog_delegate;

  std::unique_ptr<content::WebContents> web_contents_1(
      content::RenderViewHostTestHarness::CreateTestWebContents());
  std::unique_ptr<content::WebContents> web_contents_2(
      content::RenderViewHostTestHarness::CreateTestWebContents());

  // Simulate a Cast notification.
  const std::string id_1 = "route_id";
  auto media_route = CreateMediaRoute(id_1);
  SimulateMediaRoutesUpdate({media_route});

  // Simulate a Media session notification in |web_contents_2|.
  auto id_2 =
      SimulatePlayingControllableMediaForWebContents(web_contents_2.get());

  // Open the dialog from |web_contents_1|. Overwrite the return value of
  // GetMediaRoutes() so that MediaNotificationService associates
  // |web_contents_1| with the cast notification.
  SetMediaRoutesManagedByPresentationManager({media_route});
  EXPECT_CALL(dialog_delegate, ShowMediaItem(id_1, _));
  SimulateDialogOpenedForPresentationRequest(&dialog_delegate,
                                             web_contents_1.get());
  testing::Mock::VerifyAndClearExpectations(&dialog_delegate);
  SimulateCloseDialog();

  // Open the dialog from |web_contents_2|, which has a media session
  // notification and no cast session notification.
  SetMediaRoutesManagedByPresentationManager({});
  EXPECT_CALL(dialog_delegate, ShowMediaItem(id_2.ToString(), _));
  SimulateDialogOpenedForPresentationRequest(&dialog_delegate,
                                             web_contents_2.get());
  testing::Mock::VerifyAndClearExpectations(&dialog_delegate);
  SimulateCloseDialog();
}
#endif

TEST_F(MediaNotificationServiceCastTest, ShowMediaItemsForPresentationRequest) {
  std::unique_ptr<content::WebContents> web_contents_1(
      content::RenderViewHostTestHarness::CreateTestWebContents());
  std::unique_ptr<content::WebContents> web_contents_2(
      content::RenderViewHostTestHarness::CreateTestWebContents());

  // Simulate two active media sessions.
  auto id_1 =
      SimulatePlayingControllableMediaForWebContents(web_contents_1.get());
  auto id_2 =
      SimulatePlayingControllableMediaForWebContents(web_contents_2.get());

  // If the dialog is opened for a presentation request from |web_contents_1|,
  // only the media session with |id_1| should show up.
  NiceMock<global_media_controls::test::MockMediaDialogDelegate>
      dialog_delegate;
  EXPECT_CALL(dialog_delegate, ShowMediaItem(id_1.ToString(), _));
  SimulateDialogOpenedForPresentationRequest(&dialog_delegate,
                                             web_contents_1.get());
  testing::Mock::VerifyAndClearExpectations(&dialog_delegate);
  SimulateCloseDialog();

  // If the dialog is opened for a presentation request from |web_contents_2|,
  // only the media session with |id_2| should show up.
  EXPECT_CALL(dialog_delegate, ShowMediaItem(id_2.ToString(), _));
  SimulateDialogOpenedForPresentationRequest(&dialog_delegate,
                                             web_contents_2.get());
  testing::Mock::VerifyAndClearExpectations(&dialog_delegate);
  SimulateCloseDialog();
}

// SupplementalDevicePickerProducer is not owned by MediaNotificationService
// on Chrome OS.
#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(MediaNotificationServiceCastTest, ShowSupplementalNotifications) {
  NiceMock<global_media_controls::test::MockMediaDialogDelegate>
      dialog_delegate;
  // Do not show a supplemental notification if there is no start presentation
  // request context.
  EXPECT_FALSE(GetSupplementalNotification());
  EXPECT_CALL(dialog_delegate, ShowMediaItem(_, _)).Times(0);
  SimulateDialogOpened(&dialog_delegate);
  testing::Mock::VerifyAndClearExpectations(&dialog_delegate);
  SimulateCloseDialog();

  // Create a SupplementalDevicePickerItem.
  auto supplemental_notification_id = SimulateSupplementalNotification();

  // Open the dialog and a supplemental notification should show up.
  EXPECT_CALL(dialog_delegate, ShowMediaItem(supplemental_notification_id, _));
  SimulateDialogOpened(&dialog_delegate);
  testing::Mock::VerifyAndClearExpectations(&dialog_delegate);
  SimulateCloseDialog();

  // Closing the dialog has deleted the notification. Create another one.
  supplemental_notification_id = SimulateSupplementalNotification();
  EXPECT_CALL(dialog_delegate, ShowMediaItem(supplemental_notification_id, _));
  SimulateDialogOpenedForPresentationRequest(&dialog_delegate, web_contents());
  testing::Mock::VerifyAndClearExpectations(&dialog_delegate);
  SimulateCloseDialog();

  // If there are notifications from other WebContents, still show dummy
  // notifications.
  std::unique_ptr<content::WebContents> test_web_contents(
      content::RenderViewHostTestHarness::CreateTestWebContents());
  auto media_session_id =
      SimulatePlayingControllableMediaForWebContents(test_web_contents.get());
  supplemental_notification_id = SimulateSupplementalNotification();
  // Create a cast session not associated with any WebContents.
  const std::string route_id = "route_id";
  SimulateMediaRoutesUpdate({CreateMediaRoute(route_id)});
  EXPECT_CALL(dialog_delegate, ShowMediaItem(route_id, _));
  EXPECT_CALL(dialog_delegate, ShowMediaItem(media_session_id.ToString(), _));
  EXPECT_CALL(dialog_delegate, ShowMediaItem(supplemental_notification_id, _));
  SimulateDialogOpened(&dialog_delegate);
  testing::Mock::VerifyAndClearExpectations(&dialog_delegate);
  SimulateCloseDialog();
}

TEST_F(MediaNotificationServiceCastTest, HideSupplementalNotifications) {
  NiceMock<global_media_controls::test::MockMediaDialogDelegate>
      dialog_delegate;
  SimulateSupplementalNotification();
  // If there is a media session, hide the supplemental notification.
  auto media_session_id =
      SimulatePlayingControllableMediaForWebContents(web_contents());

  EXPECT_CALL(dialog_delegate, ShowMediaItem(media_session_id.ToString(), _));
  SimulateDialogOpened(&dialog_delegate);
  testing::Mock::VerifyAndClearExpectations(&dialog_delegate);
  SimulateCloseDialog();

  EXPECT_CALL(dialog_delegate, ShowMediaItem(media_session_id.ToString(), _));
  SimulateDialogOpenedForPresentationRequest(&dialog_delegate, web_contents());
  testing::Mock::VerifyAndClearExpectations(&dialog_delegate);
  SimulateCloseDialog();

  SimulateFocusLost(media_session_id);
  // If there is a cast session, hide the supplemental notification.
  auto media_route = CreateMediaRoute("route_id");
  SimulateMediaRoutesUpdate({media_route});

  SetMediaRoutesManagedByPresentationManager({media_route});
  service()->media_item_manager()->OnItemsChanged();
  EXPECT_CALL(dialog_delegate, ShowMediaItem(media_route.media_route_id(), _));
  SimulateDialogOpened(&dialog_delegate);
  SimulateCloseDialog();

  EXPECT_CALL(dialog_delegate, ShowMediaItem(media_route.media_route_id(), _));
  SimulateDialogOpened(&dialog_delegate);
  SimulateCloseDialog();
}

TEST_F(MediaNotificationServiceCastTest,
       OnStartPresentationContextCreated_ForPresentationRequestNotifications) {
  // If there does not exist an active notification, pass the
  // StartPresentationContext to SupplementalDevicePickerProducer.
  service()->OnStartPresentationContextCreated(
      CreateStartPresentationContext(CreatePresentationRequest()));
  auto supplemental_notification = GetSupplementalNotification();
  EXPECT_TRUE(supplemental_notification);
  EXPECT_FALSE(supplemental_notification->is_default_presentation_request());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(MediaNotificationServiceCastTest,
       OnStartPresentationContextCreated_ForMediaSessionNotifications) {
  SimulatePlayingControllableMediaForWebContents(web_contents());
  base::MockCallback<content::PresentationConnectionErrorCallback>
      mock_error_cb;
  auto context = CreateStartPresentationContext(
      CreatePresentationRequest(), base::DoNothing(), mock_error_cb.Get());
  auto* context_ptr = context.get();

  // If there only exists a media session notification, pass |context| to
  // global_media_controls::MediaSessionItemProducer.
  EXPECT_CALL(mock_error_cb, Run).Times(0);
  service()->OnStartPresentationContextCreated(std::move(context));

  // Invoke callback before |mock_error_cb| is deleted.
  testing::Mock::VerifyAndClearExpectations(&mock_error_cb);
  context_ptr->InvokeErrorCallback(blink::mojom::PresentationError(
      blink::mojom::PresentationErrorType::PRESENTATION_REQUEST_CANCELLED, ""));
}

TEST_F(MediaNotificationServiceCastTest,
       OnStartPresentationContextCreated_ForCastNotifications) {
  auto media_route = CreateMediaRoute("route_id");
  SetMediaRoutesManagedByPresentationManager({media_route});

  // If there exists cast notifications, |context| will not be passed to any
  // notification producer and its error callback should be evoked.
  base::MockCallback<content::PresentationConnectionErrorCallback>
      mock_error_cb;
  EXPECT_CALL(mock_error_cb, Run);
  service()->OnStartPresentationContextCreated(CreateStartPresentationContext(
      CreatePresentationRequest(), base::DoNothing(), mock_error_cb.Get()));
}

TEST_F(MediaNotificationServiceCastTest,
       OnStartPresentationContextCreated_ForRemovedWebContents) {
  // If the StartPresentationContext is from a WebContents that has been
  // removed, its error callback should be evoked.
  base::MockCallback<content::PresentationConnectionErrorCallback>
      mock_error_cb;
  auto context = CreateStartPresentationContext(
      CreatePresentationRequest(), base::DoNothing(), mock_error_cb.Get());
  EXPECT_CALL(mock_error_cb, Run);
  DeleteContents();
  service()->OnStartPresentationContextCreated(std::move(context));
}

TEST_F(MediaNotificationServiceCastTest, GetDeviceListHostForSession) {
  mojo::Remote<mojom::DeviceListHost> host_remote;
  MockDeviceListClient client;
  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  service()->GetDeviceListHostForSession(
      id.ToString(), TakeReceiverAndExpectNoDisconnect(host_remote),
      TakeRemoteAndExpectNoDisconnect(client.receiver()));
  host_remote.FlushForTesting();
  client.receiver().FlushForTesting();
}

TEST_F(MediaNotificationServiceCastTest,
       DisconnectOnGetDeviceListHostForInvalidSession) {
  mojo::Remote<mojom::DeviceListHost> host_remote;
  MockDeviceListClient client;
  service()->GetDeviceListHostForSession(
      "invalid_id", TakeReceiverAndExpectDisconnect(host_remote),
      TakeRemoteAndExpectDisconnect(client.receiver()));
  host_remote.FlushForTesting();
  client.receiver().FlushForTesting();
}

TEST_F(MediaNotificationServiceCastTest, GetDeviceListHostForPresentation) {
  mojo::Remote<mojom::DeviceListHost> host_remote;
  MockDeviceListClient client;
  service()->OnStartPresentationContextCreated(
      CreateStartPresentationContext(CreatePresentationRequest()));
  service()->GetDeviceListHostForPresentation(
      TakeReceiverAndExpectNoDisconnect(host_remote),
      TakeRemoteAndExpectNoDisconnect(client.receiver()));
  host_remote.FlushForTesting();
  client.receiver().FlushForTesting();
}

TEST_F(MediaNotificationServiceCastTest,
       DisconnectOnGetDeviceListHostForNonexistentPresentation) {
  mojo::Remote<mojom::DeviceListHost> host_remote;
  MockDeviceListClient client;
  service()->GetDeviceListHostForPresentation(
      TakeReceiverAndExpectDisconnect(host_remote),
      TakeRemoteAndExpectDisconnect(client.receiver()));
  host_remote.FlushForTesting();
  client.receiver().FlushForTesting();
}

TEST_F(MediaNotificationServiceCastTest, DeleteDeviceListHostOnShutdown) {
  mojo::Remote<mojom::DeviceListHost> host_remote;
  MockDeviceListClient client;
  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  service()->GetDeviceListHostForSession(
      id.ToString(), TakeReceiverAndExpectDisconnect(host_remote),
      TakeRemoteAndExpectDisconnect(client.receiver()));

  // Shutdown() should cause a disconnect, fulfilling the expectations in
  // TakeReceiver...() and TakeRemote...() above.
  service()->Shutdown();
  host_remote.FlushForTesting();
  client.receiver().FlushForTesting();
}

TEST_F(MediaNotificationServiceCastTest,
       CreateCastDialogControllerWithRemotePlayback) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kMediaRemotingWithoutFullscreen);

  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  auto* session_item = GetNotificationSessionItem(id);
  ASSERT_NE(nullptr, session_item);

  // At this point `session_item` has no RemotePlaybackMetadata and there's no
  // default MediaSource.
  std::unique_ptr<media_router::CastDialogController> controller_presentation =
      CreateCastDialogControllerForSession(id.ToString());
  std::unique_ptr<media_router::MediaRouteStarter> starter =
      controller_presentation->TakeMediaRouteStarter();
  const auto* query_result_manager = starter->GetQueryResultManagerForTesting();
  EXPECT_TRUE(query_result_manager->GetSupportedCastModes().empty());

  // Send MediaSessionInfo with RemotePlaybackMetadata to `session_item`.
  auto session_info = MediaSessionInfo::New();
  session_info->remote_playback_metadata =
      media_session::mojom::RemotePlaybackMetadata::New("vp8", "opus", false,
                                                        false, "", false);
  session_info->is_controllable = true;
  session_item->MediaSessionInfoChanged(std::move(session_info));

  std::unique_ptr<media_router::CastDialogController>
      controller_remote_playback =
          CreateCastDialogControllerForSession(id.ToString());
  starter = controller_remote_playback->TakeMediaRouteStarter();
  query_result_manager = starter->GetQueryResultManagerForTesting();
  const media_router::CastModeSet mode = {
      media_router::MediaCastMode::REMOTE_PLAYBACK};
  EXPECT_EQ(mode, query_result_manager->GetSupportedCastModes());
}

TEST_F(
    MediaNotificationServiceCastTest,
    CreateCastDialogController_CrossOriginDefaultPresentationRequestAllowsRemotePlayback) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kMediaRemotingWithoutFullscreen);

  NavigateAndCommit(GURL("https://example.com"));

  content::PresentationRequest default_request(
      main_rfh()->GetGlobalId(), {GURL("https://receiver.example.com")},
      url::Origin::Create(GURL("https://example.com")));
  presentation_manager()->SetDefaultPresentationRequest(default_request);

  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())
          ->AppendChild("child_frame");
  child_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://subframe.example.org"), child_rfh);

  content::MockMediaSession mock_media_session;
  EXPECT_CALL(mock_media_session, GetRoutedFrame())
      .WillRepeatedly(testing::Return(child_rfh));
  MediaNotificationService::SetMediaSessionForTest(&mock_media_session);

  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  auto* session_item = GetNotificationSessionItem(id);
  ASSERT_NE(nullptr, session_item);

  // Send MediaSessionInfo with RemotePlaybackMetadata to `session_item`.
  auto session_info = MediaSessionInfo::New();
  session_info->remote_playback_metadata =
      media_session::mojom::RemotePlaybackMetadata::New("vp8", "opus", false,
                                                        false, "", false);
  session_info->is_controllable = true;
  session_item->MediaSessionInfoChanged(std::move(session_info));

  // The cross-origin default presentation request should not prevent
  // initializing with RemotePlayback.
  std::unique_ptr<media_router::CastDialogController>
      controller_remote_playback =
          CreateCastDialogControllerForSession(id.ToString());
  ASSERT_NE(nullptr, controller_remote_playback);
  std::unique_ptr<media_router::MediaRouteStarter> starter =
      controller_remote_playback->TakeMediaRouteStarter();
  const auto* query_result_manager = starter->GetQueryResultManagerForTesting();
  const media_router::CastModeSet expected_mode = {
      media_router::MediaCastMode::REMOTE_PLAYBACK};
  EXPECT_EQ(expected_mode, query_result_manager->GetSupportedCastModes());
}

TEST_F(
    MediaNotificationServiceCastTest,
    CreateCastDialogController_CrossOriginDefaultPresentationRequestBlocksDefaultSource) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kMediaRemotingWithoutFullscreen);

  NavigateAndCommit(GURL("https://example.com"));

  content::PresentationRequest default_request(
      main_rfh()->GetGlobalId(), {GURL("https://receiver.example.com")},
      url::Origin::Create(GURL("https://example.com")));
  presentation_manager()->SetDefaultPresentationRequest(default_request);

  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())
          ->AppendChild("child_frame");
  child_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://subframe.example.org"), child_rfh);

  content::MockMediaSession mock_media_session;
  EXPECT_CALL(mock_media_session, GetRoutedFrame())
      .WillRepeatedly(testing::Return(child_rfh));
  MediaNotificationService::SetMediaSessionForTest(&mock_media_session);

  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  auto* session_item = GetNotificationSessionItem(id);
  ASSERT_NE(nullptr, session_item);

  // No RemotePlaybackMetadata is sent, so RemotePlayback cannot be used.
  // Because the default presentation request belongs to the main frame and the
  // media session is routed to a cross-origin subframe, the service must not
  // attach the unrelated default presentation request to the subframe session.
  EXPECT_EQ(nullptr, CreateCastDialogControllerForSession(id.ToString()));
}

TEST_F(
    MediaNotificationServiceCastTest,
    CreateCastDialogController_SameOriginDefaultPresentationRequestPrefersPresentation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kMediaRemotingWithoutFullscreen);

  NavigateAndCommit(GURL("https://example.com"));

  content::PresentationRequest default_request(
      main_rfh()->GetGlobalId(), {GURL("https://receiver.example.com")},
      url::Origin::Create(GURL("https://example.com")));
  presentation_manager()->SetDefaultPresentationRequest(default_request);

  content::MockMediaSession mock_media_session;
  EXPECT_CALL(mock_media_session, GetRoutedFrame())
      .WillRepeatedly(testing::Return(main_rfh()));
  MediaNotificationService::SetMediaSessionForTest(&mock_media_session);

  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  auto* session_item = GetNotificationSessionItem(id);
  ASSERT_NE(nullptr, session_item);

  // Send MediaSessionInfo with RemotePlaybackMetadata to `session_item`.
  auto session_info = MediaSessionInfo::New();
  session_info->remote_playback_metadata =
      media_session::mojom::RemotePlaybackMetadata::New("vp8", "opus", false,
                                                        false, "", false);
  session_info->is_controllable = true;
  session_item->MediaSessionInfoChanged(std::move(session_info));

  // When the default presentation request matches the session's routed frame
  // origin, presentation is preferred over RemotePlayback.
  std::unique_ptr<media_router::CastDialogController> controller =
      CreateCastDialogControllerForSession(id.ToString());
  ASSERT_NE(nullptr, controller);
  std::unique_ptr<media_router::MediaRouteStarter> starter =
      controller->TakeMediaRouteStarter();
  const auto* query_result_manager = starter->GetQueryResultManagerForTesting();
  EXPECT_TRUE(query_result_manager->GetSupportedCastModes().contains(
      media_router::MediaCastMode::PRESENTATION));
  EXPECT_FALSE(query_result_manager->GetSupportedCastModes().contains(
      media_router::MediaCastMode::REMOTE_PLAYBACK));
}

TEST_F(MediaNotificationServiceCastTest,
       CreateCastDialogControllerWithMultipleSessions) {
  // Set up the first WebContents and session.
  std::unique_ptr<content::WebContents> first_contents(
      content::RenderViewHostTestHarness::CreateTestWebContents());
  auto first_id =
      SimulatePlayingControllableMediaForWebContents(first_contents.get());

  // Set up the second WebContents and session.
  std::unique_ptr<content::WebContents> second_contents(
      content::RenderViewHostTestHarness::CreateTestWebContents());
  auto second_id =
      SimulatePlayingControllableMediaForWebContents(second_contents.get());

  // The second session initiates a cast request.
  auto second_request = content::PresentationRequest(
      second_contents->GetPrimaryMainFrame()->GetGlobalId(), {GURL(), GURL()},
      url::Origin::Create(GURL()));
  auto context = CreateStartPresentationContext(second_request);

  // Pass the second session's context to the service.
  service()->OnStartPresentationContextCreated(std::move(context));
  EXPECT_TRUE(HasPresentationContext());

  // Try to create a CastDialogController for the first session.
  // It should NOT consume the context because of origin mismatch.
  std::unique_ptr<media_router::CastDialogController> controller_first =
      CreateCastDialogControllerForSession(first_id.ToString());
  EXPECT_TRUE(HasPresentationContext());

  // Creating it for the second session SHOULD consume the context.
  std::unique_ptr<media_router::CastDialogController> controller_second =
      CreateCastDialogControllerForSession(second_id.ToString());
  EXPECT_FALSE(HasPresentationContext());
}

TEST_F(MediaNotificationServiceCastTest,
       GetDeviceListHostForSessionWithMultipleSessions) {
  // Set up the first WebContents and session.
  std::unique_ptr<content::WebContents> first_contents(
      content::RenderViewHostTestHarness::CreateTestWebContents());
  auto first_id =
      SimulatePlayingControllableMediaForWebContents(first_contents.get());

  // Set up the second WebContents and session.
  std::unique_ptr<content::WebContents> second_contents(
      content::RenderViewHostTestHarness::CreateTestWebContents());
  auto second_id =
      SimulatePlayingControllableMediaForWebContents(second_contents.get());

  // The second session initiates a cast request.
  auto second_request = content::PresentationRequest(
      second_contents->GetPrimaryMainFrame()->GetGlobalId(), {GURL(), GURL()},
      url::Origin::Create(GURL()));
  auto context = CreateStartPresentationContext(second_request);

  // Pass the second session's context to the service.
  service()->OnStartPresentationContextCreated(std::move(context));
  EXPECT_TRUE(HasPresentationContext());

  // Get DeviceListHost for the first session (mismatched presentation context).
  // It should NOT consume the context.
  mojo::Remote<mojom::DeviceListHost> host_remote_1;
  MockDeviceListClient client_1;
  service()->GetDeviceListHostForSession(
      first_id.ToString(), TakeReceiverAndExpectNoDisconnect(host_remote_1),
      TakeRemoteAndExpectNoDisconnect(client_1.receiver()));
  host_remote_1.FlushForTesting();
  client_1.receiver().FlushForTesting();
  EXPECT_TRUE(HasPresentationContext());

  // Get DeviceListHost for the second session (matched presentation context).
  // It should consume the context.
  mojo::Remote<mojom::DeviceListHost> host_remote_2;
  MockDeviceListClient client_2;
  service()->GetDeviceListHostForSession(
      second_id.ToString(), TakeReceiverAndExpectNoDisconnect(host_remote_2),
      TakeRemoteAndExpectNoDisconnect(client_2.receiver()));
  host_remote_2.FlushForTesting();
  client_2.receiver().FlushForTesting();
  EXPECT_FALSE(HasPresentationContext());
}

TEST_F(MediaNotificationServiceCastTest,
       OrphanedPresentationContextIsCleanedUp) {
  std::unique_ptr<content::WebContents> contents(
      content::RenderViewHostTestHarness::CreateTestWebContents());
  auto id = SimulatePlayingControllableMediaForWebContents(contents.get());

  auto request = content::PresentationRequest(
      contents->GetPrimaryMainFrame()->GetGlobalId(), {GURL(), GURL()},
      url::Origin::Create(GURL()));
  auto context = CreateStartPresentationContext(request);

  // Pass the context to the service.
  service()->OnStartPresentationContextCreated(std::move(context));
  EXPECT_TRUE(HasPresentationContext());

  // Delete the WebContents. This destroys the RenderFrameHost as well.
  contents.reset();

  // Get DeviceListHost for the session. Since the initiator_rfh is now null
  // (orphaned), calling GetDeviceListHostForSession should reset the context.
  mojo::Remote<mojom::DeviceListHost> host_remote;
  MockDeviceListClient client;
  service()->GetDeviceListHostForSession(
      id.ToString(), TakeReceiverAndExpectDisconnect(host_remote),
      TakeRemoteAndExpectDisconnect(client.receiver()));
  host_remote.FlushForTesting();
  client.receiver().FlushForTesting();

  EXPECT_FALSE(HasPresentationContext());
}

TEST_F(MediaNotificationServiceCastTest, RequestMediaRemoting) {
  service()->OnMediaRemotingRequested("invalid_item_id");
  auto id = base::UnguessableToken::Create();
  SimulatePlayingControllableMedia(id);
  // TODO(takumif): Confirm that this calls the MediaNotificationItem.
  service()->OnMediaRemotingRequested(id.ToString());
}

TEST_F(MediaNotificationServiceCastTest, OnSinksDiscoveredForLocalMedia) {
  // Playing the media.
  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());

  NiceMock<global_media_controls::test::MockMediaDialogDelegate>
      dialog_delegate;

  // Opening the dialog.
  SimulateDialogOpened(&dialog_delegate);

  service()->OnSinksDiscovered(id.ToString());
  EXPECT_FALSE(service()->should_show_cast_local_media_iph());

  // Navigating to a page with local media.
  NavigateAndCommit(GURL("file:///example.mp4"));

  service()->OnSinksDiscovered(id.ToString());
  EXPECT_TRUE(service()->should_show_cast_local_media_iph());
}

TEST_F(MediaNotificationServiceCastTest, PresentationRequestOriginLifecycle) {
  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  auto* item = GetNotificationSessionItem(id);
  ASSERT_TRUE(item);
  EXPECT_FALSE(item->optional_presentation_request_origin().has_value());

  content::PresentationRequest presentation_request(
      main_rfh()->GetGlobalId(),
      {GURL("https://example.com"), GURL("https://example.com")},
      url::Origin::Create(GURL("https://example.com")));
  auto context = CreateStartPresentationContext(presentation_request);
  auto origin = context->presentation_request().frame_origin;
  service()->OnStartPresentationContextCreated(std::move(context));

  // The origin override is set and the context is alive.
  EXPECT_EQ(item->optional_presentation_request_origin(), origin);
  EXPECT_TRUE(HasPresentationContextForSession(id.ToString()));

  // Creating the cast dialog controller consumes the context, so the origin
  // override is reset.
  auto dialog_controller = CreateCastDialogControllerForSession(id.ToString());
  EXPECT_FALSE(item->optional_presentation_request_origin().has_value());
}

TEST_F(MediaNotificationServiceCastTest,
       PresentationRequestOriginNotResetByNewDummyRequest) {
  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  auto* item = GetNotificationSessionItem(id);
  ASSERT_TRUE(item);
  EXPECT_FALSE(item->optional_presentation_request_origin().has_value());

  content::PresentationRequest presentation_request1(
      main_rfh()->GetGlobalId(),
      {GURL("https://example.com"), GURL("https://example.com")},
      url::Origin::Create(GURL("https://example.com")));
  auto context1 = CreateStartPresentationContext(presentation_request1);
  auto origin1 = context1->presentation_request().frame_origin;
  service()->OnStartPresentationContextCreated(std::move(context1));

  // The origin override is set and the context is alive.
  EXPECT_EQ(item->optional_presentation_request_origin(), origin1);
  EXPECT_TRUE(HasPresentationContextForSession(id.ToString()));

  // Create a second WebContents and a second presentation request for it.
  // There is no controllable media on this second WebContents.
  std::unique_ptr<content::WebContents> web_contents2(CreateTestWebContents());
  content::PresentationRequest presentation_request2(
      web_contents2->GetPrimaryMainFrame()->GetGlobalId(),
      {GURL("https://example2.com"), GURL("https://example2.com")},
      url::Origin::Create(GURL("https://example2.com")));
  auto context2 = CreateStartPresentationContext(presentation_request2);

  // When we send the second request, since it doesn't have an active
  // controllable session on web_contents2, it should go to
  // presentation_request_notification_producer_ and we expect the previous
  // presentation context for web_contents1 to remain intact.
  service()->OnStartPresentationContextCreated(std::move(context2));

  // The origin override on the first item should remain unchanged.
  EXPECT_EQ(item->optional_presentation_request_origin(), origin1);
  EXPECT_TRUE(HasPresentationContextForSession(id.ToString()));
}

TEST_F(MediaNotificationServiceCastTest,
       HasPresentationContextForSessionWithInactiveFrame) {
  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  auto* item = GetNotificationSessionItem(id);
  ASSERT_TRUE(item);
  EXPECT_FALSE(item->optional_presentation_request_origin().has_value());

  content::PresentationRequest presentation_request(
      main_rfh()->GetGlobalId(),
      {GURL("https://example.com"), GURL("https://example.com")},
      url::Origin::Create(GURL("https://example.com")));
  auto context = CreateStartPresentationContext(presentation_request);
  auto origin = context->presentation_request().frame_origin;
  service()->OnStartPresentationContextCreated(std::move(context));

  // The origin override is set and the context is alive.
  EXPECT_EQ(item->optional_presentation_request_origin(), origin);
  EXPECT_TRUE(HasPresentationContextForSession(id.ToString()));

  // Simulate the WebContents being deleted.
  DeleteContents();

  // The session no longer has a presentation context because the initiating
  // frame is deleted.
  EXPECT_FALSE(HasPresentationContextForSession(id.ToString()));
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(MediaNotificationServiceTest,
       SaveVideoFrameIphShownOnControllablePause) {
  IphTestBrowserContext ctx(this);
  std::string id_str =
      SimulatePlayingControllableMediaForWebContents(web_contents()).ToString();

  // Pausing before 10s of playback does not trigger IPH.
  SimulateEligiblePlayingVideo(id_str, base::Seconds(5));
  SendIphSessionInfo(id_str);

  // Pausing after 10s shows IPH once; a duplicate pause does not re-trigger.
  SimulateEligiblePlayingVideo(id_str);
  ctx.ExpectShow();
  SendIphSessionInfo(id_str);
  SendIphSessionInfo(id_str);
  ctx.ResetUserEducation();

  // Media Session API sites (e.g. YouTube) move to kSuspended while
  // playback_state is still kPlaying, then update playback_state to kPaused.
  ctx.ExpectAbort();
  SimulateEligiblePlayingVideo(id_str);
  SendIphSessionInfo(id_str, {.state = SessionState::kSuspended,
                              .playback_state = MediaPlaybackState::kPlaying});
  ctx.ExpectShow();
  SendIphSessionInfo(id_str);
  ctx.ResetUserEducation();

  // Entering (kSuspended, kPlaying) without prior active playback must not
  // start the timer or show IPH when kPaused arrives.
  ctx.ExpectAbort();
  SendIphSessionInfo(id_str, {.state = SessionState::kSuspended,
                              .playback_state = MediaPlaybackState::kPlaying});
  task_environment()->FastForwardBy(base::Seconds(10));
  SendIphSessionInfo(id_str);
}

TEST_F(MediaNotificationServiceTest, SaveVideoFrameIphNotShownWhenIneligible) {
  IphTestBrowserContext ctx(this);
  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  std::string id_str = id.ToString();
  auto check_blocked = [&](auto make_ineligible, auto restore) {
    SimulateEligiblePlayingVideo(id_str);
    make_ineligible();
    SendIphSessionInfo(id_str);
    restore();
  };

  // Video end, non-controllable pause, presentation, ad, and short videos.
  SimulateEligiblePlayingVideo(id_str);
  SendIphSessionInfo(id_str, {.state = SessionState::kInactive});
  SimulateEligiblePlayingVideo(id_str);
  SendIphSessionInfo(id_str, {.is_controllable = false});
  SimulateEligiblePlayingVideo(id_str);
  SendIphSessionInfo(id_str, {.has_presentation = true});
  SimulateEligiblePlayingVideo(id_str);
  service()->OnMediaSessionActionsChanged(
      id_str, {media_session::mojom::MediaSessionAction::kSaveVideoFrame,
               media_session::mojom::MediaSessionAction::kSkipAd});
  SendIphSessionInfo(id_str);
  SimulateEligiblePlayingVideo(id_str);
  service()->OnMediaSessionPositionChanged(
      id_str, media_session::MediaPosition(1.0, base::Seconds(299),
                                           base::Seconds(10), false));
  SendIphSessionInfo(id_str);

  // Inactive tab/window, fullscreen window/WebContents, and popup windows.
  check_blocked(
      [&] { ON_CALL(ctx.tab(), IsActivated()).WillByDefault(Return(false)); },
      [&] { ON_CALL(ctx.tab(), IsActivated()).WillByDefault(Return(true)); });
  check_blocked(
      [&] { ON_CALL(ctx.window(), IsActive()).WillByDefault(Return(false)); },
      [&] { ON_CALL(ctx.window(), IsActive()).WillByDefault(Return(true)); });
  check_blocked(
      [&] {
        ON_CALL(ctx.window(), IsFullscreen()).WillByDefault(Return(true));
      },
      [&] {
        ON_CALL(ctx.window(), IsFullscreen()).WillByDefault(Return(false));
      });
  check_blocked([&] { ctx.set_is_fullscreen(true); },
                [&] { ctx.set_is_fullscreen(false); });
  check_blocked(
      [&] {
        ON_CALL(ctx.browser(), GetType())
            .WillByDefault(Return(BrowserWindowInterface::TYPE_POPUP));
      },
      [&] {
        ON_CALL(ctx.browser(), GetType())
            .WillByDefault(Return(BrowserWindowInterface::TYPE_NORMAL));
      });

  // Focus lost, non-tab WebContents, non-WebContents session, and shutdown.
  SimulateEligiblePlayingVideo(id_str);
  SimulateFocusLost(id);
  SendIphSessionInfo(id_str);

  auto non_tab_contents = CreateTestWebContents();
  std::string non_tab_id =
      SimulatePlayingControllableMediaForWebContents(non_tab_contents.get())
          .ToString();
  SimulateEligiblePlayingVideo(non_tab_id);
  SendIphSessionInfo(non_tab_id);

  std::string non_web_id =
      SimulatePlayingControllableMedia(base::UnguessableToken::Create())
          .ToString();
  SimulateEligiblePlayingVideo(non_web_id);
  SendIphSessionInfo(non_web_id);

  SimulatePlayingControllableMediaForWebContents(web_contents());
  SimulateEligiblePlayingVideo(id_str);
  service()->Shutdown();
  task_environment()->FastForwardBy(base::Seconds(10));
  SendIphSessionInfo(id_str);
}

TEST_F(MediaNotificationServiceTest, SaveVideoFrameIphNotShownForOtherProfile) {
  ResetServiceForAllProfiles();
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  SetContents(
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr));
  IphTestBrowserContext otr_ctx(this);
  std::string otr_id =
      SimulatePlayingControllableMediaForWebContents(web_contents()).ToString();
  SimulateEligiblePlayingVideo(otr_id);
  SendIphSessionInfo(otr_id);
}

TEST_F(MediaNotificationServiceTest, SaveVideoFrameIphIsolatedAcrossSessions) {
  IphTestBrowserContext ctx(this);
  auto other_contents = CreateTestWebContents();
  tabs::TabLookupFromWebContents::CreateForWebContents(other_contents.get(),
                                                       &ctx.tab());
  std::string id_str =
      SimulatePlayingControllableMediaForWebContents(web_contents()).ToString();
  auto other_token =
      SimulatePlayingControllableMediaForWebContents(other_contents.get());
  std::string other_id = other_token.ToString();
  auto play_ineligible_other = [&]() {
    SendIphSessionInfo(other_id,
                       {.state = SessionState::kActive,
                        .playback_state = MediaPlaybackState::kPlaying});
    service()->OnMediaSessionActionsChanged(other_id, {});
    service()->OnMediaSessionPositionChanged(
        other_id, media_session::MediaPosition(1.0, base::Seconds(30),
                                               base::Seconds(5), false));
  };

  // Another session neither shows IPH nor disrupts `id_str`'s timer.
  SimulateEligiblePlayingVideo(id_str, base::Seconds(5));
  play_ineligible_other();
  SendIphSessionInfo(other_id);
  SendIphSessionInfo(other_id, {.state = SessionState::kInactive});
  task_environment()->FastForwardBy(base::Seconds(5));
  ctx.ExpectShow();
  SendIphSessionInfo(id_str);
  ctx.ResetUserEducation();

  // Another eligible session pausing while `id_str`'s promo is already queued
  // must not call `MaybeShowFeaturePromo()` or take over promo ownership.
  SimulateEligiblePlayingVideo(other_id);
  EXPECT_CALL(ctx.user_education(),
              IsFeaturePromoQueued(testing::Ref(kIPHGMCSaveVideoFrameFeature)))
      .WillOnce(Return(true));
  SendIphSessionInfo(other_id);
  ctx.ResetUserEducation();

  // Another session updating or losing focus does not abort `id_str`'s promo.
  play_ineligible_other();
  SimulateFocusLost(other_token);
  SimulateRequestIdReleased(other_token);

  // `id_str` resuming still aborts its own promo, and a new ineligible session
  // does not block `id_str` from showing again.
  ctx.ExpectAbort();
  SimulateEligiblePlayingVideo(id_str);
  ctx.ResetUserEducation();

  other_token =
      SimulatePlayingControllableMediaForWebContents(other_contents.get());
  other_id = other_token.ToString();
  play_ineligible_other();
  ctx.ExpectShow();
  SendIphSessionInfo(id_str);
}

TEST_F(MediaNotificationServiceTest,
       SaveVideoFrameIphAbortsOnResumeStopAndTabClose) {
  IphTestBrowserContext ctx(this);
  auto id = SimulatePlayingControllableMediaForWebContents(web_contents());
  std::string id_str = id.ToString();

  auto show_then_expect_abort = [&](auto trigger) {
    SimulateEligiblePlayingVideo(id_str);
    ctx.ExpectShow();
    SendIphSessionInfo(id_str);
    ctx.ExpectAbort();
    trigger();
    ctx.ResetUserEducation();
  };

  show_then_expect_abort([&] {
    SendIphSessionInfo(id_str,
                       {.state = SessionState::kActive,
                        .playback_state = MediaPlaybackState::kPlaying});
  });
  show_then_expect_abort(
      [&] { SendIphSessionInfo(id_str, {.state = SessionState::kInactive}); });
  show_then_expect_abort(
      [&] { service()->OnMediaSessionActionsChanged(id_str, {}); });
  show_then_expect_abort(
      [&] { SendIphSessionInfo(id_str, {.is_controllable = false}); });
  show_then_expect_abort([&] { SimulateFocusLost(id); });

  // Closing the tab destroys WebContents before focus loss and request ID
  // release arrive; the promo is still aborted via the browser weak pointer.
  SimulatePlayingControllableMediaForWebContents(web_contents());
  show_then_expect_abort([&] {
    web_contents()->SetDelegate(nullptr);
    DeleteContents();
    SimulateFocusLost(id);
    SimulateRequestIdReleased(id);
  });
}

TEST_F(MediaNotificationServiceTest,
       SaveVideoFrameActionNotifiesFeaturePromoUsed) {
  IphTestBrowserContext ctx(this);
  std::string id_str =
      SimulatePlayingControllableMediaForWebContents(web_contents()).ToString();

  // Non-SaveVideoFrame actions must not trigger any user education calls.
  service()->OnMediaSessionActionButtonPressed(
      id_str, media_session::mojom::MediaSessionAction::kPlay);

  EXPECT_CALL(ctx.user_education(),
              NotifyFeaturePromoFeatureUsed(
                  testing::Ref(kIPHGMCSaveVideoFrameFeature),
                  FeaturePromoFeatureUsedAction::kClosePromoIfPresent))
      .Times(1);
  service()->OnMediaSessionActionButtonPressed(
      id_str, media_session::mojom::MediaSessionAction::kSaveVideoFrame);
  ctx.ResetUserEducation();

  // After shutdown, Save Video Frame actions must not notify user education.
  service()->Shutdown();
  service()->OnMediaSessionActionButtonPressed(
      id_str, media_session::mojom::MediaSessionAction::kSaveVideoFrame);
}

#if !BUILDFLAG(CHROME_FOR_TESTING)
TEST_F(MediaNotificationServiceTest, SaveVideoFrameIphKeepsActiveTutorial) {
  IphTestBrowserContext ctx(this);
  std::string id_str =
      SimulatePlayingControllableMediaForWebContents(web_contents()).ToString();
  SimulateEligiblePlayingVideo(id_str);
  ctx.ExpectShow();
  SendIphSessionInfo(id_str);
  ctx.ResetUserEducation();

  auto* user_ed_service =
      UserEducationServiceFactory::GetForBrowserContext(profile());
  ASSERT_TRUE(user_ed_service);
  auto* tutorial_service = user_ed_service->tutorial_service();
  ASSERT_TRUE(tutorial_service);
  tutorial_service->StartTutorial(
      kSaveVideoFrameTutorialId,
      ui::ElementContext::CreateFakeContextForTesting(1));
  ASSERT_TRUE(tutorial_service->IsRunningTutorial(kSaveVideoFrameTutorialId));

  // StrictMock verifies AbortFeaturePromo() is not called while the tutorial
  // is actively running.
  SendIphSessionInfo(id_str, {.state = SessionState::kActive,
                              .playback_state = MediaPlaybackState::kPlaying});
  tutorial_service->CancelTutorialIfRunning(kSaveVideoFrameTutorialId);
}

TEST_F(MediaNotificationServiceTest,
       SaveVideoFrameActionIgnoresPromoWhileTutorialRunning) {
  IphTestBrowserContext ctx(this);
  std::string id_str =
      SimulatePlayingControllableMediaForWebContents(web_contents()).ToString();

  auto* const ue_service =
      UserEducationServiceFactory::GetForBrowserContext(profile());
  ASSERT_TRUE(ue_service);
  auto* const tutorial_service = ue_service->tutorial_service();
  ASSERT_TRUE(tutorial_service);
  tutorial_service->StartTutorial(
      kSaveVideoFrameTutorialId,
      ui::ElementContext::CreateFakeContextForTesting(1));
  base::ScopedClosureRunner cancel_tutorial(
      base::BindLambdaForTesting([tutorial_service] {
        tutorial_service->CancelTutorialIfRunning(kSaveVideoFrameTutorialId);
      }));
  ASSERT_TRUE(tutorial_service->IsRunningTutorial(kSaveVideoFrameTutorialId));

  EXPECT_CALL(ctx.user_education(),
              NotifyFeaturePromoFeatureUsed(
                  testing::Ref(kIPHGMCSaveVideoFrameFeature),
                  FeaturePromoFeatureUsedAction::kIgnorePromoIfPresent))
      .Times(1);
  service()->OnMediaSessionActionButtonPressed(
      id_str, media_session::mojom::MediaSessionAction::kSaveVideoFrame);
}
#endif  // !BUILDFLAG(CHROME_FOR_TESTING)
#endif  // !BUILDFLAG(IS_CHROMEOS)
