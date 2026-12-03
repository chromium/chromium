// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/webrtc/desktop_capture_access_handler.h"

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/media/webrtc/fake_desktop_media_picker_factory.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/browser/desktop_streams_registry.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "media/base/media_switches.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_types.h"

#if BUILDFLAG(IS_CHROMEOS)
#include <array>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "chrome/browser/ash/policy/dlp/test/mock_dlp_content_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "chromeos/ash/components/browser_context_helper/annotated_account_id.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "components/account_id/account_id.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/test_helper.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_type.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/aura/window.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#include "chrome/browser/permissions/system/system_media_capture_permissions_mac.h"
#endif

namespace {

constexpr char kOrigin[] = "https://origin/";
constexpr char kComponentExtension[] = "Component Extension";

#if BUILDFLAG(IS_CHROMEOS)
AccountId PrimaryTestAccountId() {
  return AccountId::FromUserEmailGaiaId("primary@example.com",
                                        GaiaId("primary-gaia-id"));
}

AccountId SecondaryTestAccountId() {
  return AccountId::FromUserEmailGaiaId("secondary@example.com",
                                        GaiaId("secondary-gaia-id"));
}

class AccountIdAnnotatingProfileDelegate : public Profile::Delegate {
 public:
  explicit AccountIdAnnotatingProfileDelegate(const AccountId& account_id)
      : account_id_(account_id) {}

  void OnProfileCreationStarted(Profile* profile,
                                Profile::CreateMode create_mode) override {
    ash::AnnotatedAccountId::Set(profile, account_id_);
  }

  void OnProfileCreationFinished(Profile* profile,
                                 Profile::CreateMode create_mode,
                                 bool success,
                                 bool is_new_profile) override {}

 private:
  const AccountId account_id_;
};

// Installs a MockDlpContentManager that expects either zero DLP checks (when
// `on_check` is null) or one check that runs `on_check` then proceeds.
class ScopedDlpCheckExpectation {
 public:
  explicit ScopedDlpCheckExpectation(base::OnceClosure on_check = {}) {
    if (on_check) {
      EXPECT_CALL(mock_, CheckScreenShareRestriction)
          .WillOnce([on_check = std::move(on_check)](
                        const content::DesktopMediaID&, const std::u16string&,
                        base::OnceCallback<void(bool)> callback) mutable {
            std::move(on_check).Run();
            std::move(callback).Run(/*should_proceed=*/true);
          });
    } else {
      EXPECT_CALL(mock_, CheckScreenShareRestriction).Times(0);
    }
  }

 private:
  policy::MockDlpContentManager mock_;
  policy::ScopedDlpContentObserverForTesting scoped_{&mock_};
};
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

class DesktopCaptureAccessHandlerTest : public ChromeRenderViewHostTestHarness {
 public:
#if BUILDFLAG(IS_CHROMEOS)
  DesktopCaptureAccessHandlerTest()
      : ChromeRenderViewHostTestHarness(
            LogInParams{.account_id = PrimaryTestAccountId()}) {}
#else
  DesktopCaptureAccessHandlerTest() = default;
#endif
  ~DesktopCaptureAccessHandlerTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
#if BUILDFLAG(IS_MAC)
    system_permission_settings::SetIsScreenCaptureAllowedForTesting(true);
#endif
    NavigateAndCommit(GURL(kOrigin));
    auto picker_factory = std::make_unique<FakeDesktopMediaPickerFactory>();
    picker_factory_ = picker_factory.get();
    access_handler_ = std::make_unique<DesktopCaptureAccessHandler>(
        std::move(picker_factory));
  }

  void TearDown() override {
#if BUILDFLAG(IS_MAC)
    system_permission_settings::SetIsScreenCaptureAllowedForTesting(
        std::nullopt);
#endif
    ChromeRenderViewHostTestHarness::TearDown();
  }

  std::string RegisterStream(
      const GURL& origin,
      const content::DesktopMediaID& media_id,
      content::WebContents* target_web_contents = nullptr) {
    content::WebContents* contents =
        target_web_contents ? target_web_contents : web_contents();
    const content::GlobalRenderFrameHostId rfh_id =
        contents->GetPrimaryMainFrame()->GetGlobalId();
    // TODO(crbug.com/379869738): Remove GetUnsafeValue.
    return content::DesktopStreamsRegistry::GetInstance()->RegisterStream(
        rfh_id.child_id.GetUnsafeValue(), rfh_id.frame_routing_id,
        url::Origin::Create(origin), media_id,
        content::DesktopStreamRegistryType::kRegistryStreamTypeDesktop);
  }

#if BUILDFLAG(IS_MAC)
  void ExpectGenerateStreamWithTccDenied(
      bool enable_sck_picker,
      std::initializer_list<content::DesktopMediaID> media_ids,
      blink::mojom::MediaStreamRequestResult expected_result) {
    system_permission_settings::SetIsScreenCaptureAllowedForTesting(false);
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureState(media::kUseSCContentSharingPicker,
                                             enable_sck_picker);

    const GURL origin(kOrigin);
    for (const auto& media_id : media_ids) {
      const std::string id = RegisterStream(origin, media_id);
      blink::mojom::MediaStreamRequestResult result;
      blink::mojom::StreamDevices devices;
      ProcessGenerateStreamRequest({id}, origin, /*extension=*/nullptr, &result,
                                   &devices);
      EXPECT_EQ(expected_result, result) << "media_id=" << media_id.ToString();
      EXPECT_EQ(expected_result == blink::mojom::MediaStreamRequestResult::OK,
                devices.video_device.has_value())
          << "media_id=" << media_id.ToString();
    }
  }

  void ExpectDirectScreenCaptureWithTccDenied(
      blink::mojom::MediaStreamRequestResult expected_result) {
    system_permission_settings::SetIsScreenCaptureAllowedForTesting(false);
    base::test::ScopedFeatureList scoped_feature_list(
        media::kUseSCContentSharingPicker);

    blink::mojom::MediaStreamRequestResult result;
    blink::mojom::StreamDevices devices;
    ProcessGenerateStreamRequest(/*requested_video_device_ids=*/{},
                                 GURL(kOrigin), /*extension=*/nullptr, &result,
                                 &devices);

    EXPECT_EQ(expected_result, result);
    EXPECT_FALSE(devices.video_device.has_value());
  }

  void ExpectFeedbackRequestDeniedWithTccDenied(bool enable_sck_picker) {
    system_permission_settings::SetIsScreenCaptureAllowedForTesting(false);
    NavigateAndCommit(GURL(chrome::kChromeUIFeedbackURL));
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureState(media::kUseSCContentSharingPicker,
                                             enable_sck_picker);
    picker_factory_->SetTestFlags({});

    blink::mojom::MediaStreamRequestResult result;
    blink::mojom::StreamDevices devices;
    ProcessGenerateStreamRequest({}, GURL(chrome::kChromeUIFeedbackURL),
                                 /*extension=*/nullptr, &result, &devices);

    EXPECT_EQ(
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM,
        result);
    EXPECT_FALSE(devices.video_device.has_value());
  }
#endif  // BUILDFLAG(IS_MAC)

  void ProcessGenerateStreamRequest(
      const std::vector<std::string>& requested_video_device_ids,
      const GURL& origin,
      const extensions::Extension* extension,
      blink::mojom::MediaStreamRequestResult* request_result,
      blink::mojom::StreamDevices* devices_result,
      bool expect_result = true,
      std::unique_ptr<content::MediaStreamUI>* ui_result = nullptr,
      content::WebContents* target_web_contents = nullptr) {
    content::WebContents* contents =
        target_web_contents ? target_web_contents : web_contents();
    content::MediaStreamRequest request(
        contents->GetPrimaryMainFrame()->GetProcess()->GetID().GetUnsafeValue(),
        contents->GetPrimaryMainFrame()->GetRoutingID(),
        /*page_request_id=*/0, url::Origin::Create(origin),
        /*user_gesture=*/false, blink::MEDIA_GENERATE_STREAM,
        /*requested_audio_device_ids=*/{}, requested_video_device_ids,
        blink::mojom::MediaStreamType::NO_SERVICE,
        blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
        /*disable_local_echo=*/false,
        /*request_pan_tilt_zoom_permission=*/false,
        /*captured_surface_control_active=*/false);
    base::RunLoop wait_loop;
    content::MediaResponseCallback callback = base::BindOnce(
        [](base::RunLoop* wait_loop, bool expect_result,
           blink::mojom::MediaStreamRequestResult* request_result,
           blink::mojom::StreamDevices* devices_result,
           std::unique_ptr<content::MediaStreamUI>* ui_result,
           const blink::mojom::StreamDevicesSet& stream_devices_set,
           blink::mojom::MediaStreamRequestResult result,
           std::unique_ptr<content::MediaStreamUI> ui) {
          *request_result = result;
          if (result == blink::mojom::MediaStreamRequestResult::OK) {
            ASSERT_EQ(stream_devices_set.stream_devices.size(), 1u);
            *devices_result = *stream_devices_set.stream_devices[0];
          } else {
            ASSERT_TRUE(stream_devices_set.stream_devices.empty());
            *devices_result = blink::mojom::StreamDevices();
          }
          if (ui_result) {
            *ui_result = std::move(ui);
          }
          EXPECT_TRUE(expect_result) << "MediaResponseCallback should not be "
                                        "called when expect_result is false.";
          wait_loop->Quit();
        },
        &wait_loop, expect_result, request_result, devices_result, ui_result);
    access_handler_->HandleRequest(contents, request, std::move(callback),
                                   extension);
    if (expect_result) {
      wait_loop.Run();
    } else {
      wait_loop.RunUntilIdle();
    }
  }

  void ProcessDeviceUpdateRequest(
      const base::expected<content::DesktopMediaID,
                           blink::mojom::MediaStreamRequestResult>& response,
      blink::mojom::MediaStreamRequestResult* request_result,
      blink::mojom::StreamDevices* stream_devices_result,
      blink::MediaStreamRequestType request_type,
      bool request_audio) {
    FakeDesktopMediaPickerFactory::TestFlags test_flags[] = {
        {.expect_screens = false,
         .expect_windows = false,
         .expect_tabs = true,
         .expect_current_tab = false,
         .expect_audio = request_audio,
         .picker_result = response}};
    picker_factory_->SetTestFlags(test_flags);
    blink::mojom::MediaStreamType audio_type =
        request_audio ? blink::mojom::MediaStreamType::GUM_DESKTOP_AUDIO_CAPTURE
                      : blink::mojom::MediaStreamType::NO_SERVICE;
    content::MediaStreamRequest request(
        web_contents()->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
        web_contents()->GetPrimaryMainFrame()->GetRoutingID(),
        /*page_request_id=*/0, url::Origin::Create(GURL(kOrigin)), false,
        request_type,
        /*requested_audio_device_ids=*/{},
        /*requested_video_device_ids=*/{}, audio_type,
        blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
        /*disable_local_echo=*/false,
        /*request_pan_tilt_zoom_permission=*/false,
        /*captured_surface_control_active=*/false);

    base::RunLoop wait_loop;
    content::MediaResponseCallback callback = base::BindOnce(
        [](base::RunLoop* wait_loop,
           blink::mojom::MediaStreamRequestResult* request_result,
           blink::mojom::StreamDevices* devices_result,
           const blink::mojom::StreamDevicesSet& stream_devices_set,
           blink::mojom::MediaStreamRequestResult result,
           std::unique_ptr<content::MediaStreamUI> ui) {
          *request_result = result;
          if (!stream_devices_set.stream_devices.empty()) {
            *devices_result = *stream_devices_set.stream_devices[0];
          } else {
            *devices_result = blink::mojom::StreamDevices();
          }
          wait_loop->Quit();
        },
        &wait_loop, request_result, stream_devices_result);
    access_handler_->HandleRequest(web_contents(), request, std::move(callback),
                                   nullptr /* extension */);
    wait_loop.Run();
    EXPECT_TRUE(test_flags[0].picker_created);

    access_handler_.reset();
    EXPECT_TRUE(test_flags[0].picker_deleted);
  }

  void NotifyWebContentsDestroyed() {
    access_handler_->WebContentsDestroyed(web_contents());
  }

  const DesktopCaptureAccessHandler::RequestsQueues& GetRequestQueues() {
    return access_handler_->pending_requests_;
  }

  void SetSameOriginPolicy(const std::string& origin_pattern) {
    base::ListValue matchlist;
    matchlist.Append(origin_pattern);
    profile()->GetPrefs()->SetList(prefs::kSameOriginTabCaptureAllowedByOrigins,
                                   std::move(matchlist));
  }

  std::unique_ptr<content::WebContents> CreateTabAndGetCaptureId(
      const GURL& url,
      content::WebContentsMediaCaptureId* out_capture_id) {
    std::unique_ptr<content::WebContents> tab =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    content::NavigationSimulator::CreateBrowserInitiated(url, tab.get())
        ->Commit();
    *out_capture_id = content::WebContentsMediaCaptureId(
        tab->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
        tab->GetPrimaryMainFrame()->GetRoutingID());
    return tab;
  }

  // Registers a stream for the capture of the tab identified by `capture_id`,
  // like chooseDesktopMedia() does once the user has picked a tab, and returns
  // the ID of the stream.
  std::string RegisterStreamForTab(
      const content::WebContentsMediaCaptureId& capture_id) {
    return content::DesktopStreamsRegistry::GetInstance()->RegisterStream(
        web_contents()->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
        web_contents()->GetPrimaryMainFrame()->GetRoutingID(),
        url::Origin::Create(GURL(kOrigin)),
        content::DesktopMediaID(content::DesktopMediaID::TYPE_WEB_CONTENTS,
                                content::DesktopMediaID::kNullId, capture_id),
        content::DesktopStreamRegistryType::kRegistryStreamTypeDesktop);
  }

  void RunChangeSourceWithDeviceId(
      const std::string& video_device_id,
      blink::mojom::MediaStreamRequestResult* request_result,
      blink::mojom::StreamDevices* devices_result) {
    content::MediaStreamRequest request(
        web_contents()->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
        web_contents()->GetPrimaryMainFrame()->GetRoutingID(),
        /*page_request_id=*/0, url::Origin::Create(GURL(kOrigin)), false,
        blink::MEDIA_DEVICE_UPDATE,
        /*requested_audio_device_ids=*/{}, {video_device_id},
        blink::mojom::MediaStreamType::NO_SERVICE,
        blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
        /*disable_local_echo=*/false,
        /*request_pan_tilt_zoom_permission=*/false,
        /*captured_surface_control_active=*/false);

    base::RunLoop wait_loop;
    content::MediaResponseCallback callback = base::BindOnce(
        [](base::RunLoop* wait_loop,
           blink::mojom::MediaStreamRequestResult* request_result,
           blink::mojom::StreamDevices* devices_result,
           const blink::mojom::StreamDevicesSet& stream_devices_set,
           blink::mojom::MediaStreamRequestResult result,
           std::unique_ptr<content::MediaStreamUI> ui) {
          *request_result = result;
          if (!stream_devices_set.stream_devices.empty()) {
            *devices_result = *stream_devices_set.stream_devices[0];
          }
          wait_loop->Quit();
        },
        &wait_loop, request_result, devices_result);
    access_handler_->HandleRequest(web_contents(), request, std::move(callback),
                                   nullptr /* extension */);
    wait_loop.Run();
  }

#if BUILDFLAG(IS_CHROMEOS)
  void SetPrimaryRootWindow(aura::Window* window) {
    access_handler_->primary_root_window_for_testing_ = window;
  }

  void EnsureSecondaryUserSession() {
    const AccountId secondary_account_id = SecondaryTestAccountId();
    auto* session_manager = session_manager::SessionManager::Get();
    if (!session_manager->HasSessionForAccountId(secondary_account_id)) {
      user_manager::UserManager::Get()->EnsureUser(
          secondary_account_id, user_manager::UserType::kRegular,
          /*is_ephemeral=*/false);
      session_manager->CreateSession(
          secondary_account_id,
          user_manager::TestHelper::GetFakeUsernameHash(secondary_account_id),
          /*new_user=*/false, /*has_active_session=*/true);
    }
  }

  void SwitchToSecondaryUser() {
    EnsureSecondaryUserSession();
    session_manager::SessionManager::Get()->SwitchActiveSession(
        SecondaryTestAccountId());
  }

  std::unique_ptr<TestingProfile> CreateSecondaryUserProfile() {
    EnsureSecondaryUserSession();
    const AccountId secondary_account_id = SecondaryTestAccountId();
    TestingProfile::Builder builder;
    builder.SetDelegate(&secondary_profile_delegate_);
    builder.SetPath(
        ash::BrowserContextHelper::Get()->GetBrowserContextPathByUserIdHash(
            user_manager::TestHelper::GetFakeUsernameHash(
                secondary_account_id)));
    return builder.Build();
  }

  std::unique_ptr<TestingProfile> CreateNonUserProfile() {
    TestingProfile::Builder builder;
    builder.SetPath(
        ash::BrowserContextHelper::Get()->GetSigninBrowserContextPath());
    return builder.Build();
  }

  std::unique_ptr<content::WebContents> CreateWebContentsForProfile(
      Profile* target_profile) {
    auto contents = content::WebContentsTester::CreateTestWebContents(
        target_profile, nullptr);
    content::NavigationSimulator::CreateBrowserInitiated(GURL(kOrigin),
                                                         contents.get())
        ->Commit();
    return contents;
  }

  void ExpectGenerateStreamResult(
      content::WebContents* contents,
      blink::mojom::MediaStreamRequestResult expected_result,
      const std::string& pre_registered_id = "") {
    const std::string id =
        pre_registered_id.empty()
            ? RegisterStream(
                  GURL(kOrigin),
                  content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                                          content::DesktopMediaID::kFakeId),
                  contents)
            : pre_registered_id;
    blink::mojom::MediaStreamRequestResult result =
        blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED;
    blink::mojom::StreamDevices devices;
    std::unique_ptr<content::MediaStreamUI> ui;
    ProcessGenerateStreamRequest({id}, GURL(kOrigin), /*extension=*/nullptr,
                                 &result, &devices, /*expect_result=*/true, &ui,
                                 contents);
    EXPECT_EQ(expected_result, result);
    const bool expect_ok =
        expected_result == blink::mojom::MediaStreamRequestResult::OK;
    EXPECT_EQ(expect_ok, devices.video_device.has_value());
    EXPECT_EQ(expect_ok, ui != nullptr);
  }

  content::MediaStreamRequest MakeChangeSourceRequest(int page_request_id) {
    const content::GlobalRenderFrameHostId rfh_id =
        web_contents()->GetPrimaryMainFrame()->GetGlobalId();
    return content::MediaStreamRequest(
        rfh_id.child_id.GetUnsafeValue(), rfh_id.frame_routing_id,
        page_request_id, url::Origin::Create(GURL(kOrigin)),
        /*user_gesture=*/false, blink::MEDIA_DEVICE_UPDATE,
        /*requested_audio_device_ids=*/{}, /*requested_video_device_ids=*/{},
        blink::mojom::MediaStreamType::NO_SERVICE,
        blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
        /*disable_local_echo=*/false,
        /*request_pan_tilt_zoom_permission=*/false,
        /*captured_surface_control_active=*/false);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

 protected:
#if BUILDFLAG(IS_CHROMEOS)
  AccountIdAnnotatingProfileDelegate secondary_profile_delegate_{
      SecondaryTestAccountId()};
#endif  // BUILDFLAG(IS_CHROMEOS)
  raw_ptr<FakeDesktopMediaPickerFactory, DanglingUntriaged> picker_factory_;
  std::unique_ptr<DesktopCaptureAccessHandler> access_handler_;
};

TEST_F(DesktopCaptureAccessHandlerTest,
       ChangeSourceWithoutAudioRequestPermissionGiven) {
  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices stream_devices;
  ProcessDeviceUpdateRequest(
      content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                              content::DesktopMediaID::kFakeId),
      &result, &stream_devices, blink::MEDIA_DEVICE_UPDATE,
      false /*request_audio*/);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_EQ(1u, blink::CountDevices(stream_devices));
  EXPECT_EQ(blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
            stream_devices.video_device.value().type);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       ChangeSourceWithAudioRequestPermissionGiven) {
  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices stream_devices;
  ProcessDeviceUpdateRequest(
      content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                              content::DesktopMediaID::kFakeId,
                              true /* audio_share */),
      &result, &stream_devices, blink::MEDIA_DEVICE_UPDATE,
      true /* request_audio */);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_EQ(2u, blink::CountDevices(stream_devices));
  EXPECT_EQ(blink::mojom::MediaStreamType::GUM_DESKTOP_AUDIO_CAPTURE,
            stream_devices.audio_device.value().type);
  EXPECT_EQ(blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
            stream_devices.video_device.value().type);
}

TEST_F(DesktopCaptureAccessHandlerTest, ChangeSourcePermissionDenied) {
  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices stream_devices;
  ProcessDeviceUpdateRequest(
      base::unexpected(
          blink::mojom::MediaStreamRequestResult::DLP_PERMISSION_DENIED),
      &result, &stream_devices, blink::MEDIA_DEVICE_UPDATE,
      false /*request audio*/);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::DLP_PERMISSION_DENIED,
            result);
  EXPECT_EQ(0u, blink::CountDevices(stream_devices));
}

TEST_F(DesktopCaptureAccessHandlerTest,
       ChangeSourceUpdateMediaRequestStateWithClosing) {
  const int render_process_id =
      web_contents()->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID();
  const int render_frame_id =
      web_contents()->GetPrimaryMainFrame()->GetRoutingID();
  const int page_request_id = 0;
  const blink::mojom::MediaStreamType stream_type =
      blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE;
  FakeDesktopMediaPickerFactory::TestFlags test_flags[] = {
      {false /* expect_screens */, false /* expect_windows*/,
       true /* expect_tabs */, false /* expect_current_tab */,
       false /* expect_audio */, content::DesktopMediaID(),
       true /* cancelled */}};
  picker_factory_->SetTestFlags(test_flags);
  content::MediaStreamRequest request(
      render_process_id, render_frame_id, page_request_id,
      url::Origin::Create(GURL(kOrigin)), false, blink::MEDIA_DEVICE_UPDATE,
      /*requested_audio_device_ids=*/{}, /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::NO_SERVICE, stream_type,
      /*disable_local_echo=*/false, /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
  content::MediaResponseCallback callback;
  access_handler_->HandleRequest(web_contents(), request, std::move(callback),
                                 nullptr /* extension */);
  EXPECT_TRUE(test_flags[0].picker_created);
  EXPECT_EQ(1u, GetRequestQueues().size());
  auto queue_it = GetRequestQueues().find(web_contents());
  EXPECT_TRUE(queue_it != GetRequestQueues().end());
  EXPECT_EQ(1u, queue_it->second.size());

  access_handler_->UpdateMediaRequestState(
      render_process_id, render_frame_id, page_request_id, stream_type,
      content::MEDIA_REQUEST_STATE_CLOSING);
  EXPECT_EQ(1u, GetRequestQueues().size());
  queue_it = GetRequestQueues().find(web_contents());
  EXPECT_TRUE(queue_it != GetRequestQueues().end());
  EXPECT_EQ(0u, queue_it->second.size());
  EXPECT_TRUE(test_flags[0].picker_deleted);
  access_handler_.reset();
}

TEST_F(DesktopCaptureAccessHandlerTest, ChangeSourceWebContentsDestroyed) {
  FakeDesktopMediaPickerFactory::TestFlags test_flags[] = {
      {false /* expect_screens */, false /* expect_windows*/,
       true /* expect_tabs */, false /* expect_current_tab */,
       false /* expect_audio */, content::DesktopMediaID(),
       true /* cancelled */}};
  picker_factory_->SetTestFlags(test_flags);
  content::MediaStreamRequest request(
      web_contents()->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
      web_contents()->GetPrimaryMainFrame()->GetRoutingID(),
      /*page_request_id=*/0, url::Origin::Create(GURL(kOrigin)), false,
      blink::MEDIA_DEVICE_UPDATE, /*requested_audio_device_ids=*/{},
      /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::NO_SERVICE,
      blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
      /*disable_local_echo=*/false, /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
  content::MediaResponseCallback callback;
  access_handler_->HandleRequest(web_contents(), request, std::move(callback),
                                 nullptr /* extension */);
  EXPECT_TRUE(test_flags[0].picker_created);
  EXPECT_EQ(1u, GetRequestQueues().size());
  auto queue_it = GetRequestQueues().find(web_contents());
  EXPECT_TRUE(queue_it != GetRequestQueues().end());
  EXPECT_EQ(1u, queue_it->second.size());

  NotifyWebContentsDestroyed();
  EXPECT_EQ(0u, GetRequestQueues().size());
  access_handler_.reset();
}

TEST_F(DesktopCaptureAccessHandlerTest, ChangeSourceMultipleRequests) {
  FakeDesktopMediaPickerFactory::TestFlags test_flags[] = {
      {false /* expect_screens */, false /* expect_windows*/,
       true /* expect_tabs */, false /* expect_current_tab */,
       false /* expect_audio */,
       content::DesktopMediaID(
           content::DesktopMediaID::TYPE_SCREEN,
           content::DesktopMediaID::kFakeId) /* selected_source */},
      {false /* expect_screens */, false /* expect_windows*/,
       true /* expect_tabs */, false /* expect_current_tab */,
       false /* expect_audio */,
       content::DesktopMediaID(
           content::DesktopMediaID::TYPE_WINDOW,
           content::DesktopMediaID::kNullId) /* selected_source */}};
  const size_t kTestFlagCount = 2;
  picker_factory_->SetTestFlags(test_flags);

  blink::mojom::MediaStreamRequestResult result;
  blink::MediaStreamDevices devices;
  base::RunLoop wait_loop[kTestFlagCount];
  for (base::RunLoop& loop : wait_loop) {
    content::MediaStreamRequest request(
        web_contents()->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
        web_contents()->GetPrimaryMainFrame()->GetRoutingID(),
        /*page_request_id=*/0, url::Origin::Create(GURL(kOrigin)), false,
        blink::MEDIA_DEVICE_UPDATE, /*requested_audio_device_ids=*/{},
        /*requested_video_device_ids=*/{},
        blink::mojom::MediaStreamType::NO_SERVICE,
        blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
        /*disable_local_echo=*/false,
        /*request_pan_tilt_zoom_permission=*/false,
        /*captured_surface_control_active=*/false);
    content::MediaResponseCallback callback = base::BindOnce(
        [](base::RunLoop* wait_loop,
           blink::mojom::MediaStreamRequestResult* request_result,
           blink::MediaStreamDevices* devices_result,
           const blink::mojom::StreamDevicesSet& stream_devices_set,
           blink::mojom::MediaStreamRequestResult result,
           std::unique_ptr<content::MediaStreamUI> ui) {
          ASSERT_EQ(stream_devices_set.stream_devices.size(), 1u);
          *request_result = result;
          *devices_result = blink::ToMediaStreamDevicesList(stream_devices_set);
          wait_loop->Quit();
        },
        &loop, &result, &devices);
    access_handler_->HandleRequest(web_contents(), request, std::move(callback),
                                   nullptr /* extension */);
  }
  wait_loop[0].Run();
  EXPECT_TRUE(test_flags[0].picker_created);
  EXPECT_TRUE(test_flags[0].picker_deleted);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_EQ(1u, devices.size());
  EXPECT_EQ(blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
            devices[0].type);

  blink::MediaStreamDevice first_device = devices[0];
  EXPECT_TRUE(test_flags[1].picker_created);
  EXPECT_FALSE(test_flags[1].picker_deleted);
  wait_loop[1].Run();
  EXPECT_TRUE(test_flags[1].picker_deleted);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_EQ(1u, devices.size());
  EXPECT_EQ(blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
            devices[0].type);
  EXPECT_FALSE(devices[0].IsSameDevice(first_device));

  access_handler_.reset();
}

TEST_F(DesktopCaptureAccessHandlerTest, GenerateStreamSuccess) {
  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices devices;
  const GURL origin(kOrigin);
  const std::string id =
      content::DesktopStreamsRegistry::GetInstance()->RegisterStream(
          web_contents()
              ->GetPrimaryMainFrame()
              ->GetProcess()
              ->GetDeprecatedID(),
          web_contents()->GetPrimaryMainFrame()->GetRoutingID(),
          url::Origin::Create(origin),
          content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                                  content::DesktopMediaID::kFakeId),
          content::DesktopStreamRegistryType::kRegistryStreamTypeDesktop);

  ProcessGenerateStreamRequest({id}, origin, /*extension=*/nullptr, &result,
                               &devices);

  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_TRUE(devices.video_device.has_value());
}

TEST_F(DesktopCaptureAccessHandlerTest,
       GenerateStreamReportsInsecureCaptureForOtherTabs) {
  std::unique_ptr<content::WebContents> other_web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::RenderFrameHost* other_rfh =
      other_web_contents->GetPrimaryMainFrame();

  const GURL origin(kOrigin);
  const std::string id =
      content::DesktopStreamsRegistry::GetInstance()->RegisterStream(
          web_contents()
              ->GetPrimaryMainFrame()
              ->GetProcess()
              ->GetDeprecatedID(),
          web_contents()->GetPrimaryMainFrame()->GetRoutingID(),
          url::Origin::Create(origin),
          content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                                  content::DesktopMediaID::kFakeId),
          content::DesktopStreamRegistryType::kRegistryStreamTypeDesktop);

  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices devices;
  ProcessGenerateStreamRequest({id}, origin, /*extension=*/nullptr, &result,
                               &devices);
  ASSERT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);

  EXPECT_TRUE(access_handler_->IsInsecureCapturingInProgress(
      other_rfh->GetProcess()->GetDeprecatedID(), other_rfh->GetRoutingID()));
}

TEST_F(DesktopCaptureAccessHandlerTest, ScreenCaptureAccessSuccess) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kEnableUserMediaScreenCapturing);
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kAllowHttpScreenCapture);

  extensions::ExtensionBuilder extensionBuilder(kComponentExtension);
  extensionBuilder.SetLocation(extensions::mojom::ManifestLocation::kComponent);

#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<aura::Window> primary_root_window =
      std::make_unique<aura::Window>(/*delegate=*/nullptr);
  primary_root_window->Init(ui::LAYER_NOT_DRAWN);
  SetPrimaryRootWindow(primary_root_window.get());
#endif  // BUILDFLAG(IS_CHROMEOS)

  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices devices;

  ProcessGenerateStreamRequest(/*requested_video_device_ids=*/{}, GURL(kOrigin),
                               extensionBuilder.Build().get(), &result,
                               &devices);

  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_TRUE(devices.video_device.has_value());
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(DesktopCaptureAccessHandlerTest, ScreenCaptureAccessDlpRestricted) {
  // Setup Data Leak Prevention restriction.
  policy::MockDlpContentManager mock_dlp_content_manager;
  policy::ScopedDlpContentObserverForTesting scoped_dlp_content_manager(
      &mock_dlp_content_manager);
  EXPECT_CALL(mock_dlp_content_manager, CheckScreenShareRestriction)
      .WillOnce([&](const content::DesktopMediaID& media_id,
                    const std::u16string& application_title,
                    base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(/*should_proceed=*/false);
      });

  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kEnableUserMediaScreenCapturing);

  extensions::ExtensionBuilder extensionBuilder(kComponentExtension);
  extensionBuilder.SetLocation(extensions::mojom::ManifestLocation::kComponent);
  std::unique_ptr<aura::Window> primary_root_window =
      std::make_unique<aura::Window>(/*delegate=*/nullptr);
  primary_root_window->Init(ui::LAYER_NOT_DRAWN);
  SetPrimaryRootWindow(primary_root_window.get());

  blink::mojom::MediaStreamRequestResult result =
      blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED;
  blink::mojom::StreamDevices devices;

  ProcessGenerateStreamRequest(/*requested_video_device_ids=*/{}, GURL(kOrigin),
                               extensionBuilder.Build().get(), &result,
                               &devices);

  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::DLP_PERMISSION_DENIED,
            result);
  EXPECT_FALSE(devices.video_device.has_value());
}

TEST_F(DesktopCaptureAccessHandlerTest, ScreenCaptureAccessDlpNotRestricted) {
  // Setup Data Leak Prevention restriction.
  policy::MockDlpContentManager mock_dlp_content_manager;
  policy::ScopedDlpContentObserverForTesting scoped_dlp_content_manager(
      &mock_dlp_content_manager);
  EXPECT_CALL(mock_dlp_content_manager, CheckScreenShareRestriction)
      .WillOnce([&](const content::DesktopMediaID& media_id,
                    const std::u16string& application_title,
                    base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(/*should_proceed=*/true);
      });

  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kEnableUserMediaScreenCapturing);

  extensions::ExtensionBuilder extensionBuilder(kComponentExtension);
  extensionBuilder.SetLocation(extensions::mojom::ManifestLocation::kComponent);
  std::unique_ptr<aura::Window> primary_root_window =
      std::make_unique<aura::Window>(/*delegate=*/nullptr);
  primary_root_window->Init(ui::LAYER_NOT_DRAWN);
  SetPrimaryRootWindow(primary_root_window.get());

  blink::mojom::MediaStreamRequestResult result =
      blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED;
  blink::mojom::StreamDevices devices;

  ProcessGenerateStreamRequest(/*requested_video_device_id=*/{}, GURL(kOrigin),
                               extensionBuilder.Build().get(), &result,
                               &devices);

  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_TRUE(devices.video_device.has_value());
}

TEST_F(DesktopCaptureAccessHandlerTest,
       ScreenCaptureAccessDlpWebContentsDestroyed) {
  // Setup Data Leak Prevention restriction.
  policy::MockDlpContentManager mock_dlp_content_manager;
  policy::ScopedDlpContentObserverForTesting scoped_dlp_content_manager(
      &mock_dlp_content_manager);
  EXPECT_CALL(mock_dlp_content_manager, CheckScreenShareRestriction)
      .Times(1)
      .WillOnce([&](const content::DesktopMediaID& media_id,
                    const std::u16string& application_title,
                    base::OnceCallback<void(bool)> callback) {
        DeleteContents();
        std::move(callback).Run(/*should_proceed=*/false);
      });

  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kEnableUserMediaScreenCapturing);

  extensions::ExtensionBuilder extensionBuilder(kComponentExtension);
  extensionBuilder.SetLocation(extensions::mojom::ManifestLocation::kComponent);
  std::unique_ptr<aura::Window> primary_root_window =
      std::make_unique<aura::Window>(/*delegate=*/nullptr);
  primary_root_window->Init(ui::LAYER_NOT_DRAWN);
  SetPrimaryRootWindow(primary_root_window.get());

  blink::mojom::MediaStreamRequestResult result =
      blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED;
  blink::mojom::StreamDevices devices;

  ProcessGenerateStreamRequest(/*requested_video_device_id=*/{}, GURL(kOrigin),
                               extensionBuilder.Build().get(), &result,
                               &devices, /*expect_result=*/false);

  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED, result);
  EXPECT_FALSE(devices.video_device.has_value());
}

TEST_F(DesktopCaptureAccessHandlerTest, GenerateStreamDlpRestricted) {
  // Setup Data Leak Prevention restriction.
  policy::MockDlpContentManager mock_dlp_content_manager;
  policy::ScopedDlpContentObserverForTesting scoped_dlp_content_manager(
      &mock_dlp_content_manager);
  EXPECT_CALL(mock_dlp_content_manager, CheckScreenShareRestriction)
      .Times(1)
      .WillOnce([](const content::DesktopMediaID& media_id,
                   const std::u16string& application_title,
                   base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(/*should_proceed=*/false);
      });

  const std::string id =
      content::DesktopStreamsRegistry::GetInstance()->RegisterStream(
          web_contents()
              ->GetPrimaryMainFrame()
              ->GetProcess()
              ->GetDeprecatedID(),
          web_contents()->GetPrimaryMainFrame()->GetRoutingID(),
          url::Origin::Create(GURL(kOrigin)),
          content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                                  content::DesktopMediaID::kFakeId),
          content::DesktopStreamRegistryType::kRegistryStreamTypeDesktop);
  blink::mojom::MediaStreamRequestResult result =
      blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED;
  blink::mojom::StreamDevices devices;

  ProcessGenerateStreamRequest({id}, GURL(kOrigin), /*extension=*/nullptr,
                               &result, &devices);

  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::DLP_PERMISSION_DENIED,
            result);
  EXPECT_FALSE(devices.video_device.has_value());
}

TEST_F(DesktopCaptureAccessHandlerTest, GenerateStreamDlpNotRestricted) {
  // Setup Data Leak Prevention restriction.
  policy::MockDlpContentManager mock_dlp_content_manager;
  policy::ScopedDlpContentObserverForTesting scoped_dlp_content_manager(
      &mock_dlp_content_manager);
  EXPECT_CALL(mock_dlp_content_manager, CheckScreenShareRestriction)
      .Times(1)
      .WillOnce([](const content::DesktopMediaID& media_id,
                   const std::u16string& application_title,
                   base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(/*should_proceed=*/true);
      });

  const std::string id =
      content::DesktopStreamsRegistry::GetInstance()->RegisterStream(
          web_contents()
              ->GetPrimaryMainFrame()
              ->GetProcess()
              ->GetDeprecatedID(),
          web_contents()->GetPrimaryMainFrame()->GetRoutingID(),
          url::Origin::Create(GURL(kOrigin)),
          content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                                  content::DesktopMediaID::kFakeId),
          content::DesktopStreamRegistryType::kRegistryStreamTypeDesktop);
  blink::mojom::MediaStreamRequestResult result =
      blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED;
  blink::mojom::StreamDevices devices;

  ProcessGenerateStreamRequest({id}, GURL(kOrigin), /*extension=*/nullptr,
                               &result, &devices);

  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_TRUE(devices.video_device.has_value());
}

TEST_F(DesktopCaptureAccessHandlerTest, ChangeSourceDlpRestricted) {
  // Setup Data Leak Prevention restriction.
  policy::MockDlpContentManager mock_dlp_content_manager;
  policy::ScopedDlpContentObserverForTesting scoped_dlp_content_manager(
      &mock_dlp_content_manager);
  EXPECT_CALL(mock_dlp_content_manager, CheckScreenShareRestriction)
      .Times(1)
      .WillOnce([](const content::DesktopMediaID& media_id,
                   const std::u16string& application_title,
                   base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(/*should_proceed=*/false);
      });

  blink::mojom::MediaStreamRequestResult result =
      blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED;
  blink::mojom::StreamDevices stream_devices;
  ProcessDeviceUpdateRequest(
      content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                              content::DesktopMediaID::kFakeId),
      &result, &stream_devices, blink::MEDIA_DEVICE_UPDATE,
      /*request audio=*/false);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::DLP_PERMISSION_DENIED,
            result);
  EXPECT_EQ(0u, blink::CountDevices(stream_devices));
}

TEST_F(DesktopCaptureAccessHandlerTest, ChangeSourceDlpNotRestricted) {
  // Setup Data Leak Prevention restriction.
  policy::MockDlpContentManager mock_dlp_content_manager;
  policy::ScopedDlpContentObserverForTesting scoped_dlp_content_manager(
      &mock_dlp_content_manager);
  EXPECT_CALL(mock_dlp_content_manager, CheckScreenShareRestriction)
      .Times(1)
      .WillOnce([](const content::DesktopMediaID& media_id,
                   const std::u16string& application_title,
                   base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(/*should_proceed=*/true);
      });

  blink::mojom::MediaStreamRequestResult result =
      blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED;
  blink::mojom::StreamDevices stream_devices;
  ProcessDeviceUpdateRequest(
      content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                              content::DesktopMediaID::kFakeId),
      &result, &stream_devices, blink::MEDIA_DEVICE_UPDATE,
      /*request audio=*/false);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_EQ(1u, blink::CountDevices(stream_devices));
}

TEST_F(DesktopCaptureAccessHandlerTest, GenerateStreamRequiresActiveUser) {
  std::unique_ptr<TestingProfile> secondary_profile =
      CreateSecondaryUserProfile();
  std::unique_ptr<content::WebContents> secondary_contents =
      CreateWebContentsForProfile(secondary_profile.get());
  std::unique_ptr<TestingProfile> non_user_profile = CreateNonUserProfile();
  std::unique_ptr<content::WebContents> non_user_contents =
      CreateWebContentsForProfile(non_user_profile.get());
  std::unique_ptr<content::WebContents> incognito_contents =
      CreateWebContentsForProfile(
          profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true));

  // Primary user (including Incognito) is allowed while active; secondary and
  // non-user profiles are denied.
  ExpectGenerateStreamResult(web_contents(),
                             blink::mojom::MediaStreamRequestResult::OK);
  ExpectGenerateStreamResult(incognito_contents.get(),
                             blink::mojom::MediaStreamRequestResult::OK);
  ExpectGenerateStreamResult(
      secondary_contents.get(),
      blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
  ExpectGenerateStreamResult(
      non_user_contents.get(),
      blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);

  // Stream registered while the primary user was active.
  const std::string primary_stream_id = RegisterStream(
      GURL(kOrigin),
      content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                              content::DesktopMediaID::kFakeId));
  SwitchToSecondaryUser();

  // Scope the zero-DLP-check expectation so it tears down before the allowed
  // secondary-user request below.
  {
    ScopedDlpCheckExpectation no_dlp_checks;
    ExpectGenerateStreamResult(
        web_contents(),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM,
        primary_stream_id);
    ExpectGenerateStreamResult(
        incognito_contents.get(),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
    ExpectGenerateStreamResult(
        non_user_contents.get(),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
  }
  ExpectGenerateStreamResult(secondary_contents.get(),
                             blink::mojom::MediaStreamRequestResult::OK);
}

TEST_F(DesktopCaptureAccessHandlerTest, GenerateStreamRequiresActiveSession) {
  // Scope the zero-DLP-check expectation so it tears down before the allowed
  // ACTIVE-session request below.
  {
    ScopedDlpCheckExpectation no_dlp_checks;
    for (const auto blocked_state :
         {session_manager::SessionState::LOCKED,
          session_manager::SessionState::LOGIN_PRIMARY,
          session_manager::SessionState::LOGIN_SECONDARY,
          session_manager::SessionState::LOGGED_IN_NOT_ACTIVE,
          session_manager::SessionState::OOBE,
          session_manager::SessionState::UNKNOWN,
          session_manager::SessionState::RMA}) {
      SCOPED_TRACE(static_cast<int>(blocked_state));
      session_manager::SessionManager::Get()->SetSessionState(blocked_state);
      ExpectGenerateStreamResult(
          web_contents(),
          blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
    }
  }

  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::ACTIVE);
  ExpectGenerateStreamResult(web_contents(),
                             blink::mojom::MediaStreamRequestResult::OK);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       GenerateStreamRequiresActiveUserAfterDlpCheck) {
  ScopedDlpCheckExpectation dlp_check(
      base::BindLambdaForTesting([&]() { SwitchToSecondaryUser(); }));
  ExpectGenerateStreamResult(
      web_contents(),
      blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       GenerateStreamAllowedWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kDesktopCaptureRequireActiveUserSession);

  SwitchToSecondaryUser();
  // Precondition: the primary user is no longer active, so this request would
  // be denied if the kill switch were enabled.
  const user_manager::User* active_user =
      user_manager::UserManager::Get()->GetActiveUser();
  ASSERT_NE(active_user, nullptr);
  ASSERT_EQ(SecondaryTestAccountId(), active_user->GetAccountId());
  ExpectGenerateStreamResult(web_contents(),
                             blink::mojom::MediaStreamRequestResult::OK);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       ChangeSourceRequiresActiveUserAfterPicker) {
  ScopedDlpCheckExpectation no_dlp_checks;
  const FakeDesktopMediaPickerFactory::TestFlags kTabPickerFlags = {
      .expect_tabs = true,
      .picker_result =
          content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                                  content::DesktopMediaID::kFakeId)};
  std::array<FakeDesktopMediaPickerFactory::TestFlags, 2> test_flags = {
      kTabPickerFlags, kTabPickerFlags};
  picker_factory_->SetTestFlags(test_flags);
  base::ScopedClosureRunner clear_flags(base::BindLambdaForTesting([&]() {
    picker_factory_->SetTestFlags({});
    picker_factory_ = nullptr;
    access_handler_.reset();
  }));

  std::array<blink::mojom::MediaStreamRequestResult, 2> results = {
      blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED,
      blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED};
  std::array<base::RunLoop, 2> wait_loops;
  for (size_t i = 0; i < results.size(); ++i) {
    access_handler_->HandleRequest(
        web_contents(), MakeChangeSourceRequest(static_cast<int>(i)),
        base::BindLambdaForTesting(
            [&, i](const blink::mojom::StreamDevicesSet& stream_devices_set,
                   blink::mojom::MediaStreamRequestResult r,
                   std::unique_ptr<content::MediaStreamUI> ui) {
              results[i] = r;
              EXPECT_TRUE(stream_devices_set.stream_devices.empty());
              EXPECT_EQ(ui, nullptr);
              wait_loops[i].Quit();
            }),
        /*extension=*/nullptr);
  }

  // Both requests are denied once the primary user is no longer active, and the
  // second picker is not shown.
  SwitchToSecondaryUser();
  wait_loops[0].Run();
  wait_loops[1].Run();

  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM,
            results[0]);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM,
            results[1]);
  EXPECT_TRUE(test_flags[0].picker_shown);
  EXPECT_FALSE(test_flags[1].picker_shown);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(DesktopCaptureAccessHandlerTest, MalformedChangeSourceDeviceID) {
  blink::mojom::MediaStreamRequestResult result =
      blink::mojom::MediaStreamRequestResult::OK;
  blink::mojom::StreamDevices stream_devices;
  RunChangeSourceWithDeviceId("MALFORMED", &result, &stream_devices);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::INVALID_VIDEO_DEVICE_ID,
            result);
  EXPECT_EQ(0u, blink::CountDevices(stream_devices));
}

TEST_F(DesktopCaptureAccessHandlerTest, ChangeSourceSameOriginPolicyAllowed) {
  SetSameOriginPolicy("https://origin/");
  content::WebContentsMediaCaptureId target_capture_id;
  std::unique_ptr<content::WebContents> target_web_contents =
      CreateTabAndGetCaptureId(GURL("https://origin/page2"),
                               &target_capture_id);

  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices stream_devices;
  RunChangeSourceWithDeviceId(target_capture_id.ToString(), &result,
                              &stream_devices);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_EQ(1u, blink::CountDevices(stream_devices));
}

TEST_F(DesktopCaptureAccessHandlerTest,
       ChangeSourceSameOriginPolicyRejectedForCrossOriginTab) {
  SetSameOriginPolicy("https://origin/");
  content::WebContentsMediaCaptureId cross_origin_capture_id;
  std::unique_ptr<content::WebContents> cross_origin_web_contents =
      CreateTabAndGetCaptureId(GURL("https://different-origin/"),
                               &cross_origin_capture_id);

  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices stream_devices;
  RunChangeSourceWithDeviceId(cross_origin_capture_id.ToString(), &result,
                              &stream_devices);
  EXPECT_EQ(
      blink::mojom::MediaStreamRequestResult::CAPTURE_NOT_ALLOWED_BY_POLICY,
      result);
  EXPECT_EQ(0u, blink::CountDevices(stream_devices));
}

// The tab that the user picks in the picker of a change-source request is
// validated against the same-origin policy.
TEST_F(DesktopCaptureAccessHandlerTest,
       ChangeSourcePickerResultSameOriginPolicyAllowed) {
  SetSameOriginPolicy("https://origin/");
  content::WebContentsMediaCaptureId target_capture_id;
  std::unique_ptr<content::WebContents> target_web_contents =
      CreateTabAndGetCaptureId(GURL("https://origin/page2"),
                               &target_capture_id);

  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices stream_devices;
  ProcessDeviceUpdateRequest(
      content::DesktopMediaID(content::DesktopMediaID::TYPE_WEB_CONTENTS,
                              content::DesktopMediaID::kNullId,
                              target_capture_id),
      &result, &stream_devices, blink::MEDIA_DEVICE_UPDATE,
      /*request_audio=*/false);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_EQ(1u, blink::CountDevices(stream_devices));
}

TEST_F(DesktopCaptureAccessHandlerTest,
       ChangeSourcePickerResultSameOriginPolicyRejectedForCrossOriginTab) {
  SetSameOriginPolicy("https://origin/");
  content::WebContentsMediaCaptureId cross_origin_capture_id;
  std::unique_ptr<content::WebContents> cross_origin_web_contents =
      CreateTabAndGetCaptureId(GURL("https://different-origin/"),
                               &cross_origin_capture_id);

  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices stream_devices;
  ProcessDeviceUpdateRequest(
      content::DesktopMediaID(content::DesktopMediaID::TYPE_WEB_CONTENTS,
                              content::DesktopMediaID::kNullId,
                              cross_origin_capture_id),
      &result, &stream_devices, blink::MEDIA_DEVICE_UPDATE,
      /*request_audio=*/false);
  EXPECT_EQ(
      blink::mojom::MediaStreamRequestResult::CAPTURE_NOT_ALLOWED_BY_POLICY,
      result);
  EXPECT_EQ(0u, blink::CountDevices(stream_devices));
}

// The tab that a stream was registered for is validated against the
// same-origin policy when the stream is requested, because the tab may have
// navigated since the user picked it.
TEST_F(DesktopCaptureAccessHandlerTest,
       GenerateStreamSameOriginPolicyAllowedForSameOriginTab) {
  SetSameOriginPolicy("https://origin/");
  content::WebContentsMediaCaptureId target_capture_id;
  std::unique_ptr<content::WebContents> target_web_contents =
      CreateTabAndGetCaptureId(GURL("https://origin/page2"),
                               &target_capture_id);
  const std::string stream_id = RegisterStreamForTab(target_capture_id);

  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices devices;
  ProcessGenerateStreamRequest({stream_id}, GURL(kOrigin),
                               /*extension=*/nullptr, &result, &devices);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, result);
  EXPECT_TRUE(devices.video_device.has_value());
}

TEST_F(DesktopCaptureAccessHandlerTest,
       GenerateStreamSameOriginPolicyRejectedForCrossOriginTab) {
  SetSameOriginPolicy("https://origin/");
  content::WebContentsMediaCaptureId cross_origin_capture_id;
  std::unique_ptr<content::WebContents> cross_origin_web_contents =
      CreateTabAndGetCaptureId(GURL("https://different-origin/"),
                               &cross_origin_capture_id);
  const std::string stream_id = RegisterStreamForTab(cross_origin_capture_id);

  blink::mojom::MediaStreamRequestResult result;
  blink::mojom::StreamDevices devices;
  ProcessGenerateStreamRequest({stream_id}, GURL(kOrigin),
                               /*extension=*/nullptr, &result, &devices);
  EXPECT_EQ(
      blink::mojom::MediaStreamRequestResult::CAPTURE_NOT_ALLOWED_BY_POLICY,
      result);
  EXPECT_FALSE(devices.video_device.has_value());
}

#if BUILDFLAG(IS_MAC)
TEST_F(DesktopCaptureAccessHandlerTest, FeedbackUIRequestWithPickerEnabled) {
  if (base::mac::MacOSVersion() < 26'04'00) {
    GTEST_SKIP() << "SCContentSharingPicker is only enabled on macOS 26.4+.";
  }
  NavigateAndCommit(GURL("chrome://feedback/"));
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(media::kUseSCContentSharingPicker);

  content::DesktopMediaID fake_screen_id(content::DesktopMediaID::TYPE_SCREEN,
                                         2);
  FakeDesktopMediaPickerFactory::TestFlags test_flags[] = {
      {.expect_screens = true,
       .expect_windows = true,
       .expect_tabs = true,
       .expect_audio = false,
       .picker_result = fake_screen_id}};
  picker_factory_->SetTestFlags(test_flags);

  blink::mojom::MediaStreamRequestResult request_result;
  blink::mojom::StreamDevices devices_result;

  ProcessGenerateStreamRequest({}, GURL("chrome://feedback/"), nullptr,
                               &request_result, &devices_result);

  EXPECT_TRUE(test_flags[0].picker_created);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, request_result);
  EXPECT_EQ(fake_screen_id.ToString(), devices_result.video_device.value().id);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       FeedbackUIRequestOnPreMacOS26_4DoesNotUsePicker) {
  if (base::mac::MacOSVersion() >= 26'04'00) {
    GTEST_SKIP() << "Test verifies fallback behavior on macOS < 26.4.";
  }
  NavigateAndCommit(GURL("chrome://feedback/"));
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(media::kUseSCContentSharingPicker);

  picker_factory_->SetTestFlags({});

  blink::mojom::MediaStreamRequestResult request_result;
  blink::mojom::StreamDevices devices_result;

  ProcessGenerateStreamRequest({}, GURL("chrome://feedback/"), nullptr,
                               &request_result, &devices_result);

  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, request_result);
  EXPECT_EQ(content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                                    webrtc::kFullDesktopScreenId)
                .ToString(),
            devices_result.video_device.value().id);
}

TEST_F(DesktopCaptureAccessHandlerTest, FeedbackUIRequestWithPickerDisabled) {
  NavigateAndCommit(GURL("chrome://feedback/"));
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(media::kUseSCContentSharingPicker);

  picker_factory_->SetTestFlags({});

  blink::mojom::MediaStreamRequestResult request_result;
  blink::mojom::StreamDevices devices_result;

  ProcessGenerateStreamRequest({}, GURL("chrome://feedback/"), nullptr,
                               &request_result, &devices_result);

  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, request_result);
  EXPECT_EQ(content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                                    webrtc::kFullDesktopScreenId)
                .ToString(),
            devices_result.video_device.value().id);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       GenerateStreamWithTccDeniedSucceedsWithPickerEnabled) {
  if (base::mac::MacOSVersion() < 26'04'00) {
    GTEST_SKIP() << "SCContentSharingPicker is only enabled on macOS 26.4+.";
  }
  ExpectGenerateStreamWithTccDenied(
      /*enable_sck_picker=*/true,
      {content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                               content::DesktopMediaID::kFakeId),
       content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW,
                               content::DesktopMediaID::kFakeId)},
      blink::mojom::MediaStreamRequestResult::OK);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       GenerateStreamWithTccDeniedFailsWithPickerDisabled) {
  ExpectGenerateStreamWithTccDenied(
      /*enable_sck_picker=*/false,
      {content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                               content::DesktopMediaID::kFakeId),
       content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW,
                               content::DesktopMediaID::kFakeId)},
      blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       GenerateStreamWithTccDeniedFailsOnPreMacOS26_4) {
  if (base::mac::MacOSVersion() >= 26'04'00) {
    GTEST_SKIP() << "Test verifies behavior on macOS < 26.4.";
  }
  ExpectGenerateStreamWithTccDenied(
      /*enable_sck_picker=*/true,
      {content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN,
                               content::DesktopMediaID::kFakeId),
       content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW,
                               content::DesktopMediaID::kFakeId)},
      blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       GenerateStreamChromiumWindowWithTccDeniedSucceedsWithPickerDisabled) {
  content::DesktopMediaID window_id(content::DesktopMediaID::TYPE_WINDOW,
                                    content::DesktopMediaID::kFakeId);
  window_id.window_id = content::DesktopMediaID::kFakeId;
  ExpectGenerateStreamWithTccDenied(
      /*enable_sck_picker=*/false, {window_id},
      blink::mojom::MediaStreamRequestResult::OK);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       GenerateStreamTabWithTccDeniedSucceeds) {
  const content::GlobalRenderFrameHostId rfh_id =
      web_contents()->GetPrimaryMainFrame()->GetGlobalId();
  // TODO(crbug.com/379869738): Remove GetUnsafeValue.
  content::DesktopMediaID tab_id(
      content::DesktopMediaID::TYPE_WEB_CONTENTS,
      content::DesktopMediaID::kNullId,
      content::WebContentsMediaCaptureId(rfh_id.child_id.GetUnsafeValue(),
                                         rfh_id.frame_routing_id));
  ExpectGenerateStreamWithTccDenied(
      /*enable_sck_picker=*/false, {tab_id},
      blink::mojom::MediaStreamRequestResult::OK);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       DirectScreenCaptureWithoutFlagWithTccDeniedReturnsCaptureNotEnabled) {
  ExpectDirectScreenCaptureWithTccDenied(
      blink::mojom::MediaStreamRequestResult::CAPTURE_NOT_ENABLED);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       DirectScreenCaptureWithTccDeniedFailsEvenWithPickerEnabled) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableUserMediaScreenCapturing);
  ExpectDirectScreenCaptureWithTccDenied(
      blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       FeedbackUIRequestWithTccDeniedSucceedsWithPickerEnabled) {
  if (base::mac::MacOSVersion() < 26'04'00) {
    GTEST_SKIP() << "SCContentSharingPicker is only enabled on macOS 26.4+.";
  }
  system_permission_settings::SetIsScreenCaptureAllowedForTesting(false);
  NavigateAndCommit(GURL(chrome::kChromeUIFeedbackURL));
  base::test::ScopedFeatureList scoped_feature_list(
      media::kUseSCContentSharingPicker);

  content::DesktopMediaID fake_screen_id(content::DesktopMediaID::TYPE_SCREEN,
                                         2);
  FakeDesktopMediaPickerFactory::TestFlags test_flags[] = {
      {.expect_screens = true,
       .expect_windows = true,
       .expect_tabs = true,
       .expect_audio = false,
       .picker_result = fake_screen_id}};
  picker_factory_->SetTestFlags(test_flags);

  blink::mojom::MediaStreamRequestResult request_result;
  blink::mojom::StreamDevices devices_result;

  ProcessGenerateStreamRequest({}, GURL(chrome::kChromeUIFeedbackURL),
                               /*extension=*/nullptr, &request_result,
                               &devices_result);

  EXPECT_TRUE(test_flags[0].picker_created);
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, request_result);
  ASSERT_TRUE(devices_result.video_device.has_value());
  EXPECT_EQ(fake_screen_id.ToString(), devices_result.video_device.value().id);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       FeedbackUIRequestWithTccDeniedFailsWithPickerDisabled) {
  ExpectFeedbackRequestDeniedWithTccDenied(/*enable_sck_picker=*/false);
}

TEST_F(DesktopCaptureAccessHandlerTest,
       FeedbackUIRequestWithTccDeniedFailsOnPreMacOS26_4) {
  if (base::mac::MacOSVersion() >= 26'04'00) {
    GTEST_SKIP() << "Test verifies behavior on macOS < 26.4.";
  }
  ExpectFeedbackRequestDeniedWithTccDenied(/*enable_sck_picker=*/true);
}
#endif  // BUILDFLAG(IS_MAC)
