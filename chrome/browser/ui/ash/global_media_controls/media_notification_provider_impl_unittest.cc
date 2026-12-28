// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/global_media_controls/media_notification_provider_impl.h"

#include <memory>
#include <string>
#include <vector>

#include "ash/system/media/media_notification_provider_observer.h"
#include "ash/test_shell_delegate.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "chrome/browser/media/router/chrome_media_router_factory.h"
#include "chrome/browser/media/router/discovery/mdns/dns_sd_registry.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/ui/global_media_controls/cast_media_notification_item.h"
#include "chrome/browser/ui/global_media_controls/cast_media_session_controller.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/test/base/chrome_ash_test_base.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/global_media_controls/public/constants.h"
#include "components/global_media_controls/public/media_item_manager.h"
#include "components/global_media_controls/public/media_session_item_producer.h"
#include "components/global_media_controls/public/media_session_notification_item.h"
#include "components/global_media_controls/public/mojom/device_service.mojom.h"
#include "components/global_media_controls/public/test/mock_device_service.h"
#include "components/global_media_controls/public/views/media_item_ui_detailed_view.h"
#include "components/global_media_controls/public/views/media_item_ui_footer.h"
#include "components/global_media_controls/public/views/media_item_ui_list_view.h"
#include "components/global_media_controls/public/views/media_item_ui_view.h"
#include "components/media_message_center/mock_media_notification_item.h"
#include "components/media_message_center/notification_theme.h"
#include "components/media_router/browser/test/mock_media_router.h"
#include "components/media_router/common/media_route.h"
#include "components/media_router/common/media_source.h"
#include "components/session_manager/core/fake_session_manager_delegate.h"
#include "components/session_manager/core/session_manager.h"
#include "components/sessions/content/session_tab_helper.h"
#include "content/public/browser/media_session.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "media/base/audio_codecs.h"
#include "media/base/video_codecs.h"
#include "services/media_session/public/cpp/media_session_service.h"
#include "services/media_session/public/mojom/audio_focus.mojom.h"
#include "services/media_session/public/mojom/media_session.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view.h"
#include "url/gurl.h"
#include "url/origin.h"

using global_media_controls::mojom::DeviceListClient;
using global_media_controls::mojom::DeviceListHost;
using global_media_controls::mojom::DevicePickerProvider;
using global_media_controls::test::MockDeviceService;
using media_session::mojom::AudioFocusRequestState;
using media_session::mojom::AudioFocusRequestStatePtr;
using media_session::mojom::MediaSessionInfo;
using media_session::mojom::MediaSessionInfoPtr;

namespace ash {

namespace {

class MockCastMediaNotificationItem : public CastMediaNotificationItem {
 public:
  MockCastMediaNotificationItem(
      const media_router::MediaRoute& route,
      global_media_controls::MediaItemManager* item_manager,
      Profile* profile)
      : CastMediaNotificationItem(route, item_manager, nullptr, profile) {}

  MOCK_METHOD(void, StopCasting, ());
};

class MockMediaNotificationProviderObserver
    : public MediaNotificationProviderObserver {
 public:
  MOCK_METHOD(void, OnNotificationListChanged, ());
  MOCK_METHOD(void, OnNotificationListViewSizeChanged, ());
};

class FakeMediaSessionService : public media_session::MediaSessionService {
 public:
  FakeMediaSessionService() = default;
  FakeMediaSessionService(const FakeMediaSessionService&) = delete;
  FakeMediaSessionService& operator=(const FakeMediaSessionService&) = delete;
  ~FakeMediaSessionService() override = default;

  // media_session::MediaSessionService:
  void BindAudioFocusManager(
      mojo::PendingReceiver<media_session::mojom::AudioFocusManager> receiver)
      override {}
  void BindAudioFocusManagerDebug(
      mojo::PendingReceiver<media_session::mojom::AudioFocusManagerDebug>
          receiver) override {}
  void BindMediaControllerManager(
      mojo::PendingReceiver<media_session::mojom::MediaControllerManager>
          receiver) override {}
};

class MediaTestShellDelegate : public TestShellDelegate {
 public:
  MediaTestShellDelegate() = default;
  ~MediaTestShellDelegate() override = default;

  // ShellDelegate:
  media_session::MediaSessionService* GetMediaSessionService() override {
    return &media_session_service_;
  }
  std::unique_ptr<MediaNotificationProvider> CreateMediaNotificationProvider()
      override {
    return std::make_unique<MediaNotificationProviderImpl>(
        GetMediaSessionService());
  }

 private:
  FakeMediaSessionService media_session_service_;
};

class TestMediaNotificationItem
    : public media_message_center::test::MockMediaNotificationItem {
 public:
  std::optional<base::UnguessableToken> GetSourceId() const override {
    return source_id_;
  }

 private:
  const base::UnguessableToken source_id_{base::UnguessableToken::Create()};
};

}  // namespace

class MediaNotificationProviderImplTest : public ChromeAshTestBase {
 protected:
  MediaNotificationProviderImplTest()
      : ChromeAshTestBase(std::make_unique<content::BrowserTaskEnvironment>(
            content::BrowserTaskEnvironment::REAL_IO_THREAD)) {}
  ~MediaNotificationProviderImplTest() override = default;

  void SetUpInitParams(ash::AshTestHelper::InitParams& init_params) override {
    ChromeAshTestBase::SetUpInitParams(init_params);
    auto shell_delegate = std::make_unique<MediaTestShellDelegate>();
    shell_delegate_ = shell_delegate.get();
    init_params.delegate = std::move(shell_delegate);
    // TODO(crbug.com/473653626): Migrate to AshTestHelper::LogIn().
    // UserManager is initialized before AshTestHelper::SetUp(), so
    // UserSessionTestEnvironment is not available.
    init_params.use_legacy_login = true;
  }

  void SetUp() override {
    ASSERT_TRUE(testing_profile_manager_.SetUp());

    ChromeAshTestBase::SetUp();

    provider_ = static_cast<MediaNotificationProviderImpl*>(
        MediaNotificationProvider::Get());
    observer_ = std::make_unique<MockMediaNotificationProviderObserver>();
    provider_->AddObserver(observer_.get());
    layout_provider_ = std::make_unique<ChromeLayoutProvider>();

    profile_ = testing_profile_manager_.CreateTestingProfile("Profile");
    media_router_ = static_cast<media_router::MockMediaRouter*>(
        media_router::ChromeMediaRouterFactory::GetInstance()
            ->SetTestingFactoryAndUse(
                profile_,
                base::BindRepeating(&media_router::MockMediaRouter::Create)));
    ON_CALL(*media_router_, RegisterMediaSinksObserver)
        .WillByDefault(testing::Return(true));
    provider_->set_profile_for_testing(profile_);
  }

  void TearDown() override {
    media_router_ = nullptr;
    profile_ = nullptr;
    // This is needed for avoiding a DCHECK failure caused by
    // TestNetworkConnectionTracker having an observer when it's destroyed.
    media_router::DnsSdRegistry::GetInstance()->ResetForTest();

    provider_->RemoveObserver(observer_.get());
    observer_.reset();
    ChromeAshTestBase::TearDown();
  }

  void SimulateShowNotification(
      base::UnguessableToken id,
      MediaSessionInfoPtr session_info = nullptr,
      std::optional<base::UnguessableToken> source_id = std::nullopt) {
    if (!session_info) {
      session_info = MediaSessionInfo::New();
      session_info->is_controllable = true;
    }

    AudioFocusRequestStatePtr focus(AudioFocusRequestState::New());
    focus->request_id = id;
    focus->session_info = std::move(session_info);
    focus->source_id = source_id;

    provider_->media_session_item_producer_for_testing()->OnFocusGained(
        std::move(focus));
    provider_->media_session_item_producer_for_testing()->ActivateItem(
        id.ToString());
  }

  void SimulateHideNotification(base::UnguessableToken id) {
    provider_->media_session_item_producer_for_testing()->HideItem(
        id.ToString());
  }

  void SimulateRefreshNotification(base::UnguessableToken id) {
    provider_->media_session_item_producer_for_testing()->RefreshItem(
        id.ToString());
  }

  std::unique_ptr<global_media_controls::MediaItemUIListView>
  CreateNotificationListView() {
    auto view = provider_->GetMediaNotificationListView(
        1, /*should_clip_height=*/true,
        global_media_controls::GlobalMediaControlsEntryPoint::kSystemTray,
        /*show_devices_for_item_id=*/"");
    return base::WrapUnique(
        static_cast<global_media_controls::MediaItemUIListView*>(
            view.release()));
  }

  // Currently, Ash, which is maintained ChromeAshTestBase, needs to be
  // destroyed *before* TestingProfileManager.
  // However, it also holds SessionManager, which is required on destroying
  // TestingProfileManager (in more precise, some BrowserContextKeyedServices
  // depend on SessionManager).
  // To break the circular dependency, set up SessionManager in this class
  // member so AshTestHelper will use this instance, and destruction order will
  // follow the production behavior.
  session_manager::SessionManager session_manager_{
      std::make_unique<session_manager::FakeSessionManagerDelegate>()};

  std::unique_ptr<ChromeLayoutProvider> layout_provider_;
  std::unique_ptr<MockMediaNotificationProviderObserver> observer_;
  raw_ptr<MediaNotificationProviderImpl, DanglingUntriaged> provider_ = nullptr;
  raw_ptr<MediaTestShellDelegate, DanglingUntriaged> shell_delegate_ = nullptr;
  TestingProfileManager testing_profile_manager_{
      TestingBrowserProcess::GetGlobal()};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  raw_ptr<Profile> profile_ = nullptr;
  raw_ptr<media_router::MockMediaRouter> media_router_ = nullptr;
};

TEST_F(MediaNotificationProviderImplTest, NotificationListTest) {
  auto id_1 = base::UnguessableToken::Create();
  auto id_2 = base::UnguessableToken::Create();

  EXPECT_CALL(*observer_, OnNotificationListViewSizeChanged).Times(2);
  SimulateShowNotification(id_1);
  SimulateShowNotification(id_2);
  auto notification_list_view = CreateNotificationListView();
  EXPECT_EQ(notification_list_view->items_for_testing().size(), 2u);

  EXPECT_CALL(*observer_, OnNotificationListViewSizeChanged);
  SimulateHideNotification(id_1);
  EXPECT_EQ(notification_list_view->items_for_testing().size(), 1u);

  provider_->OnBubbleClosing();
}

TEST_F(MediaNotificationProviderImplTest, NotifyObserverOnListChangeTest) {
  auto id = base::UnguessableToken::Create();

  // Expecting 2 calls: one when MediaSessionNotificationItem is created in
  // MediaNotificationService::OnFocusgained, one when
  // MediaNotificationService::ShowNotification is called in
  // SimulateShownotification.
  EXPECT_CALL(*observer_, OnNotificationListChanged).Times(2);
  SimulateShowNotification(id);

  EXPECT_CALL(*observer_, OnNotificationListChanged);
  SimulateHideNotification(id);
}

// Regression test for https://crbug.com/40059272. This should not crash on ASan
// builds (or any other build of course).
TEST_F(MediaNotificationProviderImplTest, DontUseDeletedListView) {
  // Simulate a media session item.
  auto id = base::UnguessableToken::Create();
  SimulateShowNotification(id);

  // Create a list view with that item.
  auto notification_list_view = CreateNotificationListView();

  // Delete the list view.
  notification_list_view.reset();

  // Hide the item. This should not call into the deleted view.
  SimulateHideNotification(id);
}

TEST_F(MediaNotificationProviderImplTest, RefreshMediaItem) {
  auto id = base::UnguessableToken::Create();
  SimulateShowNotification(id);
  auto notification_list_view = CreateNotificationListView();

  EXPECT_EQ(notification_list_view->items_for_testing().size(), 1u);

  EXPECT_CALL(*observer_, OnNotificationListViewSizeChanged);
  SimulateRefreshNotification(id);
  EXPECT_EQ(notification_list_view->items_for_testing().size(), 1u);
}

TEST_F(MediaNotificationProviderImplTest, UpdateMediaItemSourceOrigin) {
  auto id = base::UnguessableToken::Create();
  SimulateShowNotification(id);
  auto notification_list_view = CreateNotificationListView();

  url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  provider_->UpdateMediaItemSourceOrigin(id.ToString(), origin);

  auto items = notification_list_view->items_for_testing();
  ASSERT_EQ(1u, items.size());

  auto media_item_ui_view = items.begin()->second;
  EXPECT_EQ(media_item_ui_view->view_for_testing()
                ->GetSourceLabelForTesting()
                ->GetText(),
            u"example.com");
}

TEST_F(MediaNotificationProviderImplTest, ShowCastFooterView) {
  auto notification_list_view = CreateNotificationListView();
  MockCastMediaNotificationItem item{
      media_router::MediaRoute{}, provider_->GetMediaItemManager(), profile_};
  auto* media_item_ui_view =
      provider_->ShowMediaItem("item_id", item.GetWeakPtr());
  global_media_controls::MediaItemUIFooter* footer_view =
      static_cast<global_media_controls::MediaItemUIView*>(media_item_ui_view)
          ->footer_view_for_testing();
  ASSERT_TRUE(footer_view);
  EXPECT_TRUE(footer_view && footer_view->GetVisible());

  // Click on the "Stop casting" button.
  EXPECT_CALL(item, StopCasting());
  views::Button* stop_casting_button =
      static_cast<views::Button*>(footer_view->children()[0]);
  views::test::ButtonTestApi(stop_casting_button)
      .NotifyClick(ui::MouseEvent(
          ui::EventType::kMousePressed, gfx::Point(0, 0), gfx::Point(0, 0),
          ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
}

TEST_F(MediaNotificationProviderImplTest,
       ShowCastFooterViewForLocalMediaSession) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  content::MediaSession::Get(web_contents.get());
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents.get()).id();

  const std::string route_id = "route_123";
  media_router::MediaRoute route(route_id,
                                 media_router::MediaSource::ForTab(tab_id),
                                 "sink_1", "Test Cast Route", true);
  route.set_media_sink_name("Living Room TV");
  EXPECT_CALL(*media_router_, GetCurrentRoutes())
      .WillRepeatedly(
          testing::Return(std::vector<media_router::MediaRoute>{route}));

  auto request_id =
      content::MediaSession::GetRequestIdFromWebContents(web_contents.get());
  SimulateShowNotification(request_id);

  auto notification_list_view = CreateNotificationListView();
  auto items = notification_list_view->items_for_testing();
  ASSERT_EQ(1u, items.size());

  global_media_controls::MediaItemUIView* media_item_ui_view =
      items.begin()->second.get();
  global_media_controls::MediaItemUIFooter* footer_view =
      media_item_ui_view->footer_view_for_testing();
  ASSERT_NE(nullptr, footer_view);
  EXPECT_TRUE(footer_view->GetVisible());

  // Click on the "Stop casting" button.
  EXPECT_CALL(*media_router_, TerminateRoute(route_id));
  views::Button* stop_casting_button =
      static_cast<views::Button*>(footer_view->children()[0]);
  views::test::ButtonTestApi(stop_casting_button)
      .NotifyClick(ui::MouseEvent(
          ui::EventType::kMousePressed, gfx::Point(0, 0), gfx::Point(0, 0),
          ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
}

// Regression test for https://crbug.com/587111021. Stopping a Tab Mirroring
// session from the footer must remove the footer once the route ends, without
// reopening the bubble.
TEST_F(MediaNotificationProviderImplTest,
       RemoveCastFooterViewWhenTabMirroringRouteEnds) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  content::MediaSession::Get(web_contents.get());
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents.get()).id();

  const std::string route_id = "route_123";
  std::vector<media_router::MediaRoute> current_routes{media_router::MediaRoute(
      route_id, media_router::MediaSource::ForTab(tab_id), "sink_1",
      "Test Cast Route", true)};
  EXPECT_CALL(*media_router_, GetCurrentRoutes())
      .WillRepeatedly(testing::ReturnPointee(&current_routes));

  auto request_id =
      content::MediaSession::GetRequestIdFromWebContents(web_contents.get());
  SimulateShowNotification(request_id);

  auto notification_list_view = CreateNotificationListView();
  auto items = notification_list_view->items_for_testing();
  ASSERT_EQ(1u, items.size());
  global_media_controls::MediaItemUIView* media_item_ui_view =
      items.begin()->second.get();
  global_media_controls::MediaItemUIFooter* footer_view =
      media_item_ui_view->footer_view_for_testing();
  ASSERT_NE(nullptr, footer_view);

  // Click on the "Stop casting" button.
  EXPECT_CALL(*media_router_, TerminateRoute(route_id));
  views::Button* stop_casting_button =
      static_cast<views::Button*>(footer_view->children()[0]);
  views::test::ButtonTestApi(stop_casting_button)
      .NotifyClick(ui::MouseEvent(
          ui::EventType::kMousePressed, gfx::Point(0, 0), gfx::Point(0, 0),
          ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
  testing::Mock::VerifyAndClearExpectations(media_router_.get());

  // The Media Router removes the route and notifies its observers.
  current_routes.clear();
  EXPECT_CALL(*media_router_, GetCurrentRoutes())
      .WillRepeatedly(testing::ReturnPointee(&current_routes));
  for (auto& observer : media_router_->routes_observers()) {
    observer.OnRoutesUpdated(current_routes);
  }

  EXPECT_EQ(nullptr, media_item_ui_view->footer_view_for_testing());
  EXPECT_EQ(1u, notification_list_view->items_for_testing().size());

  // Closing the bubble stops observing routes.
  provider_->OnBubbleClosing();
  EXPECT_TRUE(media_router_->routes_observers().empty());
}

// Starting a Tab Mirroring session while the bubble is open must add the
// footer, without reopening the bubble.
TEST_F(MediaNotificationProviderImplTest,
       AddCastFooterViewWhenTabMirroringRouteStarts) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  content::MediaSession::Get(web_contents.get());
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents.get()).id();

  std::vector<media_router::MediaRoute> current_routes;
  EXPECT_CALL(*media_router_, GetCurrentRoutes())
      .WillRepeatedly(testing::ReturnPointee(&current_routes));

  // Give the item a source ID and a device service so that it has a device
  // selector.
  MockDeviceService device_service;
  provider_->set_device_service_for_testing(&device_service);
  auto request_id =
      content::MediaSession::GetRequestIdFromWebContents(web_contents.get());
  SimulateShowNotification(request_id, /*session_info=*/nullptr,
                           base::UnguessableToken::Create());

  auto notification_list_view = CreateNotificationListView();
  auto items = notification_list_view->items_for_testing();
  ASSERT_EQ(1u, items.size());
  global_media_controls::MediaItemUIView* media_item_ui_view =
      items.begin()->second.get();
  EXPECT_EQ(nullptr, media_item_ui_view->footer_view_for_testing());
  ASSERT_NE(nullptr, media_item_ui_view->device_selector_view_for_testing());

  // Cast devices are available, so the start casting button is shown.
  global_media_controls::MediaItemUIDetailedView* detailed_view =
      media_item_ui_view->view_for_testing();
  detailed_view->UpdateDeviceSelectorAvailability(/*has_devices=*/true);
  ASSERT_TRUE(detailed_view->GetStartCastingButtonForTesting()->GetVisible());

  current_routes.emplace_back("route_123",
                              media_router::MediaSource::ForTab(tab_id),
                              "sink_1", "Test Cast Route", true);
  for (auto& observer : media_router_->routes_observers()) {
    observer.OnRoutesUpdated(current_routes);
  }

  global_media_controls::MediaItemUIFooter* footer_view =
      media_item_ui_view->footer_view_for_testing();
  ASSERT_NE(nullptr, footer_view);
  EXPECT_TRUE(footer_view->GetVisible());
  // The device selector is removed along with the start casting button that
  // toggles it.
  EXPECT_EQ(nullptr, media_item_ui_view->device_selector_view_for_testing());
  EXPECT_FALSE(detailed_view->GetStartCastingButtonForTesting()->GetVisible());

  provider_->OnBubbleClosing();
}

// If the list view is destroyed without OnBubbleClosing(), route observation
// stops.
TEST_F(MediaNotificationProviderImplTest,
       StopObservingRoutesWhenListViewDestroyed) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  content::MediaSession::Get(web_contents.get());
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents.get()).id();

  std::vector<media_router::MediaRoute> current_routes{media_router::MediaRoute(
      "route_123", media_router::MediaSource::ForTab(tab_id), "sink_1",
      "Test Cast Route", true)};
  EXPECT_CALL(*media_router_, GetCurrentRoutes())
      .WillRepeatedly(testing::ReturnPointee(&current_routes));
  SimulateShowNotification(
      content::MediaSession::GetRequestIdFromWebContents(web_contents.get()));
  auto notification_list_view = CreateNotificationListView();
  ASSERT_FALSE(media_router_->routes_observers().empty());

  notification_list_view.reset();
  // Route observation stops asynchronously.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return media_router_->routes_observers().empty(); }));
}

TEST_F(MediaNotificationProviderImplTest,
       NoCastFooterViewForLocalMediaSessionWithoutRoute) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  content::MediaSession::Get(web_contents.get());

  EXPECT_CALL(*media_router_, GetCurrentRoutes())
      .WillRepeatedly(testing::Return(std::vector<media_router::MediaRoute>{}));

  auto request_id =
      content::MediaSession::GetRequestIdFromWebContents(web_contents.get());
  SimulateShowNotification(request_id);

  auto notification_list_view = CreateNotificationListView();
  auto items = notification_list_view->items_for_testing();
  ASSERT_EQ(1u, items.size());

  global_media_controls::MediaItemUIView* media_item_ui_view =
      items.begin()->second.get();
  EXPECT_EQ(nullptr, media_item_ui_view->footer_view_for_testing());
}

TEST_F(MediaNotificationProviderImplTest,
       NoCastFooterViewForLocalMediaSessionWithUnrelatedRoute) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  content::MediaSession::Get(web_contents.get());
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents.get()).id();

  const std::string route_id = "route_123";
  // Create route for a different tab ID.
  media_router::MediaRoute route(route_id,
                                 media_router::MediaSource::ForTab(tab_id + 1),
                                 "sink_1", "Test Cast Route", true);
  route.set_media_sink_name("Living Room TV");
  EXPECT_CALL(*media_router_, GetCurrentRoutes())
      .WillRepeatedly(
          testing::Return(std::vector<media_router::MediaRoute>{route}));

  auto request_id =
      content::MediaSession::GetRequestIdFromWebContents(web_contents.get());
  SimulateShowNotification(request_id);

  auto notification_list_view = CreateNotificationListView();
  auto items = notification_list_view->items_for_testing();
  ASSERT_EQ(1u, items.size());

  global_media_controls::MediaItemUIView* media_item_ui_view =
      items.begin()->second.get();
  EXPECT_EQ(nullptr, media_item_ui_view->footer_view_for_testing());
}

// Runs with default features to ensure that the "Stop casting" button is shown
// for Remote Playback on ChromeOS, where kMediaRemotingWithoutFullscreen is
// disabled by default.
TEST_F(MediaNotificationProviderImplTest,
       ShowCastFooterViewForLocalMediaSessionRemotePlayback) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  content::MediaSession::Get(web_contents.get());
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents.get()).id();

  const std::string route_id = "route_remote_playback";
  media_router::MediaRoute route(
      route_id,
      media_router::MediaSource::ForRemotePlayback(
          tab_id, media::VideoCodec::kVP8, media::AudioCodec::kOpus),
      "sink_1", "Test Remote Playback Route", true);
  route.set_media_sink_name("Living Room TV");
  EXPECT_CALL(*media_router_, GetCurrentRoutes())
      .WillRepeatedly(
          testing::Return(std::vector<media_router::MediaRoute>{route}));

  MediaSessionInfoPtr session_info(MediaSessionInfo::New());
  session_info->is_controllable = true;
  session_info->remote_playback_metadata =
      media_session::mojom::RemotePlaybackMetadata::New(
          "video/vp8", "audio/opus",
          /*remote_playback_disabled=*/false,
          /*remote_playback_started=*/true,
          /*unused_field=*/std::nullopt,
          /*is_encrypted_media=*/false);

  auto request_id =
      content::MediaSession::GetRequestIdFromWebContents(web_contents.get());
  SimulateShowNotification(request_id, std::move(session_info));

  auto notification_list_view = CreateNotificationListView();
  auto items = notification_list_view->items_for_testing();
  ASSERT_EQ(1u, items.size());

  global_media_controls::MediaItemUIView* media_item_ui_view =
      items.begin()->second.get();
  global_media_controls::MediaItemUIFooter* footer_view =
      media_item_ui_view->footer_view_for_testing();
  ASSERT_NE(nullptr, footer_view);
  EXPECT_TRUE(footer_view->GetVisible());

  // Click on the "Stop casting" button.
  EXPECT_CALL(*media_router_, TerminateRoute(route_id));
  views::Button* stop_casting_button =
      static_cast<views::Button*>(footer_view->children()[0]);
  views::test::ButtonTestApi(stop_casting_button)
      .NotifyClick(ui::MouseEvent(
          ui::EventType::kMousePressed, gfx::Point(0, 0), gfx::Point(0, 0),
          ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
}

// The Remote Playback route alone is sufficient to show the "Stop casting"
// button, even if the media session has not reported Remote Playback metadata.
TEST_F(MediaNotificationProviderImplTest,
       ShowCastFooterViewForLocalMediaSessionRemotePlaybackWithoutMetadata) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  content::MediaSession::Get(web_contents.get());
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents.get()).id();

  const std::string route_id = "route_remote_playback";
  media_router::MediaRoute route(
      route_id,
      media_router::MediaSource::ForRemotePlayback(
          tab_id, media::VideoCodec::kVP8, media::AudioCodec::kOpus),
      "sink_1", "Test Remote Playback Route", true);
  route.set_media_sink_name("Living Room TV");
  EXPECT_CALL(*media_router_, GetCurrentRoutes())
      .WillRepeatedly(
          testing::Return(std::vector<media_router::MediaRoute>{route}));

  auto request_id =
      content::MediaSession::GetRequestIdFromWebContents(web_contents.get());
  SimulateShowNotification(request_id);

  auto notification_list_view = CreateNotificationListView();
  auto items = notification_list_view->items_for_testing();
  ASSERT_EQ(1u, items.size());

  global_media_controls::MediaItemUIView* media_item_ui_view =
      items.begin()->second.get();
  global_media_controls::MediaItemUIFooter* footer_view =
      media_item_ui_view->footer_view_for_testing();
  ASSERT_NE(nullptr, footer_view);
  EXPECT_TRUE(footer_view->GetVisible());
}

// Even if fallback to audio tab mirroring is disabled, an active Tab
// Mirroring route must show the "Stop casting" button in the GMC.
TEST_F(MediaNotificationProviderImplTest,
       ShowCastFooterViewForLocalMediaSessionTabMirroringWithFallbackDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      media_router::kFallbackToAudioTabMirroring);

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  content::MediaSession::Get(web_contents.get());
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents.get()).id();

  media_router::MediaRoute route("route_123",
                                 media_router::MediaSource::ForTab(tab_id),
                                 "sink_1", "Test Cast Route", true);
  route.set_media_sink_name("Living Room TV");
  EXPECT_CALL(*media_router_, GetCurrentRoutes())
      .WillRepeatedly(
          testing::Return(std::vector<media_router::MediaRoute>{route}));

  auto request_id =
      content::MediaSession::GetRequestIdFromWebContents(web_contents.get());
  SimulateShowNotification(request_id);

  auto notification_list_view = CreateNotificationListView();
  auto items = notification_list_view->items_for_testing();
  ASSERT_EQ(1u, items.size());

  global_media_controls::MediaItemUIView* media_item_ui_view =
      items.begin()->second.get();
  global_media_controls::MediaItemUIFooter* footer_view =
      media_item_ui_view->footer_view_for_testing();
  ASSERT_NE(nullptr, footer_view);
  EXPECT_TRUE(footer_view->GetVisible());
}

TEST_F(MediaNotificationProviderImplTest, ShowDeviceSelectorView) {
  auto notification_list_view = CreateNotificationListView();
  MockDeviceService device_service;
  TestMediaNotificationItem item;
  provider_->set_device_service_for_testing(&device_service);
  auto* media_item_ui_view =
      provider_->ShowMediaItem("item_id", item.GetWeakPtr());
  global_media_controls::MediaItemUIDeviceSelector* selector_view =
      static_cast<global_media_controls::MediaItemUIView*>(media_item_ui_view)
          ->device_selector_view_for_testing();
  EXPECT_TRUE(selector_view);
}

}  // namespace ash
