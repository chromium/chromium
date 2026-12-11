// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_media_permission_helper_android.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/android/device_info.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/android/glic_helper_android.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_permission_manager.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace glic {
namespace {

// Records the arguments the media request was answered with.
class MediaResponseRecorder {
 public:
  content::MediaResponseCallback GetCallback() {
    return base::BindOnce(&MediaResponseRecorder::OnResponse,
                          base::Unretained(this));
  }

  bool responded() const { return responded_; }
  blink::mojom::MediaStreamRequestResult result() const { return result_; }

 private:
  void OnResponse(const blink::mojom::StreamDevicesSet& stream_devices_set,
                  blink::mojom::MediaStreamRequestResult result,
                  std::unique_ptr<content::MediaStreamUI> ui) {
    responded_ = true;
    result_ = result;
  }

  bool responded_ = false;
  blink::mojom::MediaStreamRequestResult result_ =
      blink::mojom::MediaStreamRequestResult::OK;
};

class FakeMicPermissionUi : public MicPermissionUi {
 public:
  void ShowMicPermissionDialog(
      ui::WindowAndroid* window_android,
      base::OnceCallback<void(bool)> callback) override {
    ++dialog_count_;
    if (defer_mic_prompts_) {
      pending_mic_dialog_callback_ = std::move(callback);
      return;
    }
    std::move(callback).Run(dialog_result_);
  }
  bool HasMicOsPermission(ui::WindowAndroid* window_android) override {
    return has_os_permission_;
  }
  void RequestMicOsPermission(
      ui::WindowAndroid* window_android,
      base::OnceCallback<void(bool)> callback) override {
    ++os_prompt_count_;
    if (defer_mic_prompts_) {
      pending_mic_os_callback_ = std::move(callback);
      return;
    }
    std::move(callback).Run(os_prompt_result_);
  }
  void ShowMicDisabledSnackbar(ui::WindowAndroid* window_android) override {
    ++snackbar_count_;
  }
  void ShowCameraPermissionDialog(
      ui::WindowAndroid* window_android,
      base::OnceCallback<void(CameraDialogResult)> callback) override {
    ++camera_dialog_count_;
    if (defer_camera_prompts_) {
      pending_camera_dialog_callback_ = std::move(callback);
      return;
    }
    std::move(callback).Run(camera_dialog_result_);
  }
  bool HasCameraOsPermission(ui::WindowAndroid* window_android) override {
    return has_camera_os_permission_;
  }
  bool CanRequestCameraOsPermission(
      ui::WindowAndroid* window_android) override {
    return can_request_camera_os_permission_;
  }
  void RequestCameraOsPermission(
      ui::WindowAndroid* window_android,
      base::OnceCallback<void(bool)> callback) override {
    ++camera_os_prompt_count_;
    if (defer_camera_prompts_) {
      pending_camera_os_callback_ = std::move(callback);
      return;
    }
    std::move(callback).Run(camera_os_prompt_result_);
  }
  void ShowCameraDisabledSnackbar(ui::WindowAndroid* window_android,
                                  bool open_glic_settings) override {
    ++(open_glic_settings ? camera_setting_snackbar_count_
                          : camera_snackbar_count_);
  }

  void set_dialog_result(bool allowed) { dialog_result_ = allowed; }
  void set_has_os_permission(bool granted) { has_os_permission_ = granted; }
  void set_os_prompt_result(bool granted) { os_prompt_result_ = granted; }
  void set_defer_mic_prompts(bool defer) { defer_mic_prompts_ = defer; }
  base::OnceCallback<void(bool)> TakePendingMicDialogCallback() {
    return std::move(pending_mic_dialog_callback_);
  }
  base::OnceCallback<void(bool)> TakePendingMicOsCallback() {
    return std::move(pending_mic_os_callback_);
  }
  void set_camera_dialog_result(CameraDialogResult result) {
    camera_dialog_result_ = result;
  }
  void set_camera_os_prompt_result(bool granted) {
    camera_os_prompt_result_ = granted;
  }
  // Leaves the camera dialog and OS prompt unanswered until the test takes the
  // pending callback.
  void set_defer_camera_prompts(bool defer) { defer_camera_prompts_ = defer; }
  base::OnceCallback<void(CameraDialogResult)>
  TakePendingCameraDialogCallback() {
    return std::move(pending_camera_dialog_callback_);
  }
  base::OnceCallback<void(bool)> TakePendingCameraOsCallback() {
    return std::move(pending_camera_os_callback_);
  }
  void set_has_camera_os_permission(bool granted) {
    has_camera_os_permission_ = granted;
  }
  // False once Android stops showing its prompt (the user denied it twice).
  void set_can_request_camera_os_permission(bool can_request) {
    can_request_camera_os_permission_ = can_request;
  }

  int dialog_count() const { return dialog_count_; }
  int os_prompt_count() const { return os_prompt_count_; }
  int snackbar_count() const { return snackbar_count_; }
  int camera_dialog_count() const { return camera_dialog_count_; }
  int camera_os_prompt_count() const { return camera_os_prompt_count_; }
  // Snackbars pointing to Chrome's Android app settings.
  int camera_snackbar_count() const { return camera_snackbar_count_; }
  // Snackbars pointing to the Gemini camera setting.
  int camera_setting_snackbar_count() const {
    return camera_setting_snackbar_count_;
  }

 private:
  bool dialog_result_ = true;
  bool has_os_permission_ = true;
  bool os_prompt_result_ = true;
  bool defer_mic_prompts_ = false;
  base::OnceCallback<void(bool)> pending_mic_dialog_callback_;
  base::OnceCallback<void(bool)> pending_mic_os_callback_;
  int dialog_count_ = 0;
  int os_prompt_count_ = 0;
  int snackbar_count_ = 0;
  CameraDialogResult camera_dialog_result_ = CameraDialogResult::kAllowed;
  bool defer_camera_prompts_ = false;
  base::OnceCallback<void(CameraDialogResult)> pending_camera_dialog_callback_;
  int camera_dialog_count_ = 0;
  bool camera_os_prompt_result_ = true;
  base::OnceCallback<void(bool)> pending_camera_os_callback_;
  bool has_camera_os_permission_ = true;
  bool can_request_camera_os_permission_ = true;
  int camera_os_prompt_count_ = 0;
  int camera_snackbar_count_ = 0;
  int camera_setting_snackbar_count_ = 0;
};

class FakeFileSelectListener : public content::FileSelectListener {
 public:
  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {}
  void FileSelectionCanceled() override { ++cancel_count_; }

  int cancel_count() const { return cancel_count_; }

 private:
  ~FakeFileSelectListener() override = default;

  int cancel_count_ = 0;
};

content::MediaStreamRequest MakeAudioRequest() {
  return content::MediaStreamRequest(
      /*render_process_id=*/0, /*render_frame_id=*/0, /*page_request_id=*/0,
      url::Origin::Create(GURL("https://example.com")), /*user_gesture=*/true,
      blink::MEDIA_DEVICE_ACCESS, /*requested_audio_device_ids=*/{},
      /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::NO_SERVICE, /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
}

}  // namespace

class GlicMediaPermissionHelperAndroidTest : public testing::Test {
 public:
  GlicMediaPermissionHelperAndroidTest() {
    // GlicVoice is off on desktop and automotive form factors. Pin both off so
    // the GlicVoice tests behave the same on desktop and automotive bots.
    base::android::device_info::set_is_desktop_for_testing(false);
    base::android::device_info::set_is_automotive_for_testing(false);
  }
  ~GlicMediaPermissionHelperAndroidTest() override {
    // set_is_desktop_for_testing(true) also pins automotive and XR to false.
    base::android::device_info::reset_is_desktop_for_testing();
    base::android::device_info::reset_is_automotive_for_testing();
    base::android::device_info::reset_is_xr_for_testing();
  }

  TestingProfile* profile() { return &profile_; }

 protected:
  std::unique_ptr<content::WebContents> CreateWebContentsWithWindow() {
    if (!window_android_) {
      window_android_ = ui::WindowAndroid::CreateForTesting();
    }
    auto web_contents =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    window_android_->get()->AddChild(web_contents->GetNativeView());
    return web_contents;
  }

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting>
      window_android_;
  TestingProfile profile_;
};

// Rejecting Chrome's microphone pre-prompt should fail the request without
// ever reaching the OS permission prompt.
TEST_F(GlicMediaPermissionHelperAndroidTest, MicPermissionDialogDenied) {
  FakeMicPermissionUi mic_permission_ui;
  mic_permission_ui.set_has_os_permission(false);
  mic_permission_ui.set_dialog_result(false);
  GlicMediaPermissionHelper helper(profile(), base::DoNothing());
  helper.SetMicPermissionUiForTesting(&mic_permission_ui);

  auto web_contents = CreateWebContentsWithWindow();
  MediaResponseRecorder recorder;
  helper.RequestMediaAccessPermission(web_contents.get(), MakeAudioRequest(),
                                      recorder.GetCallback());

  EXPECT_EQ(1, mic_permission_ui.dialog_count());
  EXPECT_EQ(0, mic_permission_ui.os_prompt_count());
  EXPECT_TRUE(recorder.responded());
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED,
            recorder.result());
  EXPECT_FALSE(helper.IsShowingPermissionPrompt());
}

// Accepting the pre-prompt after the WebContents is gone should fail the
// request rather than continuing to the OS prompt.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       MicPermissionDialogAcceptedWithDeadWebContents) {
  FakeMicPermissionUi mic_permission_ui;
  mic_permission_ui.set_has_os_permission(false);
  mic_permission_ui.set_defer_mic_prompts(true);
  GlicMediaPermissionHelper helper(profile(), base::DoNothing());
  helper.SetMicPermissionUiForTesting(&mic_permission_ui);

  auto web_contents = CreateWebContentsWithWindow();
  MediaResponseRecorder recorder;
  helper.RequestMediaAccessPermission(web_contents.get(), MakeAudioRequest(),
                                      recorder.GetCallback());
  ASSERT_TRUE(helper.IsShowingPermissionPrompt());

  web_contents.reset();
  mic_permission_ui.TakePendingMicDialogCallback().Run(/*allowed=*/true);

  EXPECT_EQ(0, mic_permission_ui.os_prompt_count());
  EXPECT_TRUE(recorder.responded());
  EXPECT_EQ(
      blink::mojom::MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER,
      recorder.result());
  EXPECT_FALSE(helper.IsShowingPermissionPrompt());
}

// The user accepted Chrome's pre-prompt and then granted the OS permission:
// the request succeeds and the prompt-finished callback runs.
//
// The hop through MediaCaptureDevicesDispatcher (and thus the real OS prompt)
// cannot run in a unit test, so the dispatcher's reply is injected directly.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       MicPermissionDialogAcceptedAndSystemGranted) {
  int prompt_finished_count = 0;
  GlicMediaPermissionHelper helper(
      profile(), base::BindRepeating([](int* count) { ++*count; },
                                     &prompt_finished_count));
  helper.is_requesting_media_permission_ = true;

  MediaResponseRecorder recorder;
  helper.OnMediaAccessPermissionResult(
      /*web_contents=*/nullptr,
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      recorder.GetCallback(), blink::mojom::StreamDevicesSet(),
      blink::mojom::MediaStreamRequestResult::OK, /*ui=*/nullptr);

  EXPECT_TRUE(recorder.responded());
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, recorder.result());
  EXPECT_FALSE(helper.is_requesting_media_permission_);
  EXPECT_EQ(1, prompt_finished_count);
}

// The user accepted Chrome's pre-prompt but denied the OS prompt: the denial is
// forwarded to the caller and the request is no longer in flight.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       MicPermissionDialogAcceptedButSystemDenied) {
  int prompt_finished_count = 0;
  GlicMediaPermissionHelper helper(
      profile(), base::BindRepeating([](int* count) { ++*count; },
                                     &prompt_finished_count));
  helper.is_requesting_media_permission_ = true;

  MediaResponseRecorder recorder;
  helper.OnMediaAccessPermissionResult(
      /*web_contents=*/nullptr,
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      recorder.GetCallback(), blink::mojom::StreamDevicesSet(),
      blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED,
      /*ui=*/nullptr);

  EXPECT_TRUE(recorder.responded());
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED,
            recorder.result());
  EXPECT_FALSE(helper.is_requesting_media_permission_);
  EXPECT_EQ(1, prompt_finished_count);
  // NOTE: the "microphone disabled" snackbar is skipped here because the
  // WebContents is gone; showing it needs a live WindowAndroid and is only
  // reachable from a browser test.
}

// If the panel went away while the OS prompt was up, the request fails without
// being forwarded.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       MicOsPermissionResultRejectsWhenWebContentsGone) {
  FakeMicPermissionUi mic_permission_ui;
  mic_permission_ui.set_has_os_permission(false);
  mic_permission_ui.set_defer_mic_prompts(true);
  GlicMediaPermissionHelper helper(profile(), base::DoNothing());
  helper.SetMicPermissionUiForTesting(&mic_permission_ui);

  auto web_contents = CreateWebContentsWithWindow();
  MediaResponseRecorder recorder;
  helper.RequestMediaAccessPermission(web_contents.get(), MakeAudioRequest(),
                                      recorder.GetCallback());
  mic_permission_ui.TakePendingMicDialogCallback().Run(/*allowed=*/true);
  ASSERT_EQ(1, mic_permission_ui.os_prompt_count());
  ASSERT_TRUE(helper.IsShowingPermissionPrompt());

  web_contents.reset();
  mic_permission_ui.TakePendingMicOsCallback().Run(/*granted=*/true);

  EXPECT_TRUE(recorder.responded());
  EXPECT_EQ(
      blink::mojom::MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER,
      recorder.result());
  EXPECT_FALSE(helper.IsShowingPermissionPrompt());
}

// When the Glic microphone setting is off and Android has already granted the
// mic, Chrome's dialog is shown and accepting it skips the Android prompt.
//
// The hop through MediaCaptureDevicesDispatcher cannot complete in a unit test,
// so the dispatcher's reply and pref update are tested separately in
// MicPermissionDialogAcceptedAndSystemGrantedUpdatesMicPref.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       MicPermissionDialogAcceptedWhenMicSettingDisabledSkipsOsPrompt) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, false);

  FakeMicPermissionUi mic_permission_ui;
  GlicMediaPermissionHelper helper(profile(), base::DoNothing());
  helper.SetMicPermissionUiForTesting(&mic_permission_ui);

  auto web_contents = CreateWebContentsWithWindow();
  MediaResponseRecorder recorder;
  helper.RequestMediaAccessPermission(web_contents.get(), MakeAudioRequest(),
                                      recorder.GetCallback());

  EXPECT_EQ(1, mic_permission_ui.dialog_count());
  EXPECT_EQ(0, mic_permission_ui.os_prompt_count());
}

// Granting microphone access when GlicVoice is enabled and the setting is off
// updates the Glic microphone pref to true and records the user action once.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       MicPermissionDialogAcceptedAndSystemGrantedUpdatesMicPref) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, false);
  base::UserActionTester user_action_tester;

  GlicMediaPermissionHelper helper(profile(), base::DoNothing());
  helper.is_requesting_media_permission_ = true;

  MediaResponseRecorder recorder;
  helper.OnMediaAccessPermissionResult(
      /*web_contents=*/nullptr,
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      recorder.GetCallback(), blink::mojom::StreamDevicesSet(),
      blink::mojom::MediaStreamRequestResult::OK, /*ui=*/nullptr);

  EXPECT_TRUE(recorder.responded());
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::OK, recorder.result());
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(prefs::kGlicMicrophoneEnabled));
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("GlicMicrophonePermissionEnabled"));

  // Subsequent grants when the setting is already enabled do not re-record the
  // action.
  MediaResponseRecorder second_recorder;
  helper.OnMediaAccessPermissionResult(
      /*web_contents=*/nullptr,
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      second_recorder.GetCallback(), blink::mojom::StreamDevicesSet(),
      blink::mojom::MediaStreamRequestResult::OK, /*ui=*/nullptr);
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("GlicMicrophonePermissionEnabled"));
}

// Declining Chrome's dialog when the Glic microphone setting is off rejects the
// request without prompting the OS or enabling the setting.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       MicSettingDisabledDialogDeclinedRejectsWithoutEnablingMic) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, false);

  FakeMicPermissionUi mic_permission_ui;
  mic_permission_ui.set_dialog_result(false);
  GlicMediaPermissionHelper helper(profile(), base::DoNothing());
  helper.SetMicPermissionUiForTesting(&mic_permission_ui);

  auto web_contents = CreateWebContentsWithWindow();
  MediaResponseRecorder recorder;
  helper.RequestMediaAccessPermission(web_contents.get(), MakeAudioRequest(),
                                      recorder.GetCallback());

  EXPECT_EQ(1, mic_permission_ui.dialog_count());
  EXPECT_EQ(0, mic_permission_ui.os_prompt_count());
  EXPECT_TRUE(recorder.responded());
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED,
            recorder.result());
  EXPECT_FALSE(
      profile()->GetPrefs()->GetBoolean(prefs::kGlicMicrophoneEnabled));
}

// When the Glic microphone setting is off and the dialog cannot be shown (e.g.
// no WindowAndroid), the request is rejected rather than forwarded to the
// system check.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       MicSettingDisabledRejectsWhenDialogCannotBeShown) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, false);

  GlicMediaPermissionHelper helper(profile(), base::DoNothing());

  MediaResponseRecorder recorder;
  helper.RequestMediaAccessPermission(
      /*web_contents=*/nullptr, MakeAudioRequest(), recorder.GetCallback());

  EXPECT_TRUE(recorder.responded());
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED,
            recorder.result());
  EXPECT_FALSE(
      profile()->GetPrefs()->GetBoolean(prefs::kGlicMicrophoneEnabled));
}

// When both the Glic microphone setting and the Android permission are enabled,
// no dialog or OS prompt is shown.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       MicSettingEnabledWithOsPermissionSkipsDialog) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, true);

  FakeMicPermissionUi mic_permission_ui;
  GlicMediaPermissionHelper helper(profile(), base::DoNothing());
  helper.SetMicPermissionUiForTesting(&mic_permission_ui);

  auto web_contents = CreateWebContentsWithWindow();
  MediaResponseRecorder recorder;
  helper.RequestMediaAccessPermission(web_contents.get(), MakeAudioRequest(),
                                      recorder.GetCallback());

  EXPECT_EQ(0, mic_permission_ui.dialog_count());
  EXPECT_EQ(0, mic_permission_ui.os_prompt_count());
}

// Denying the OS permission prompt leaves the Glic microphone pref false.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       MicPermissionDialogAcceptedButSystemDeniedDoesNotUpdateMicPref) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, false);

  GlicMediaPermissionHelper helper(profile(), base::DoNothing());
  helper.is_requesting_media_permission_ = true;

  MediaResponseRecorder recorder;
  helper.OnMediaAccessPermissionResult(
      /*web_contents=*/nullptr,
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      recorder.GetCallback(), blink::mojom::StreamDevicesSet(),
      blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED,
      /*ui=*/nullptr);

  EXPECT_TRUE(recorder.responded());
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED,
            recorder.result());
  EXPECT_FALSE(
      profile()->GetPrefs()->GetBoolean(prefs::kGlicMicrophoneEnabled));
}

// GlicVoice stays off on desktop form factors even with kGlicVoice enabled, so
// a microphone request skips Chrome's dialog when the Glic setting is off.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       DesktopFormFactorIgnoresMicSetting) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  base::android::device_info::set_is_desktop_for_testing(true);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, false);

  FakeMicPermissionUi mic_permission_ui;
  GlicMediaPermissionHelper helper(profile(), base::DoNothing());
  helper.SetMicPermissionUiForTesting(&mic_permission_ui);

  auto web_contents = CreateWebContentsWithWindow();
  MediaResponseRecorder recorder;
  helper.RequestMediaAccessPermission(web_contents.get(), MakeAudioRequest(),
                                      recorder.GetCallback());

  EXPECT_EQ(0, mic_permission_ui.dialog_count());
  EXPECT_EQ(0, mic_permission_ui.os_prompt_count());
}

// CheckMediaAccessPermission returns false for audio capture when the Glic
// microphone setting is off, and passes through when it is on.
TEST_F(GlicMediaPermissionHelperAndroidTest,
       CheckMediaAccessPermissionChecksMicSetting) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  auto permission_manager =
      std::make_unique<testing::NiceMock<content::MockPermissionManager>>();
  ON_CALL(*permission_manager, GetPermissionResultForCurrentDocument)
      .WillByDefault(testing::Return(
          content::PermissionResult(blink::mojom::PermissionStatus::GRANTED)));
  profile()->SetPermissionControllerDelegate(std::move(permission_manager));

  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  const GURL kUrl("https://example.com");
  content::WebContentsTester::For(web_contents.get())->NavigateAndCommit(kUrl);

  GlicMediaPermissionHelper helper(profile(), base::DoNothing());

  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, false);
  EXPECT_FALSE(helper.CheckMediaAccessPermission(
      web_contents->GetPrimaryMainFrame(), url::Origin::Create(kUrl),
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));

  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, true);
  EXPECT_TRUE(helper.CheckMediaAccessPermission(
      web_contents->GetPrimaryMainFrame(), url::Origin::Create(kUrl),
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));
}

// Sets kGlicCameraSetting before the test fixture's task environment starts
// threads, so it's a base class listed first.
class CameraSettingFeature {
 protected:
  explicit CameraSettingFeature(bool enabled) {
    feature_list_.InitWithFeatureState(features::kGlicCameraSetting, enabled);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Covers the camera option in Gemini's "+" menu (<input capture>), which asks
// for camera access in two steps: Chrome's dialog for the Gemini camera
// setting, then Android's CAMERA permission.
class GlicMediaPermissionHelperAndroidCameraTest
    : private CameraSettingFeature,
      public GlicMediaPermissionHelperAndroidTest {
 protected:
  enum class Result {
    // The file chooser was cancelled.
    kCancelled,
    // The camera (the file chooser) was opened.
    kOpened,
    // Still waiting on a deferred dialog or OS prompt.
    kPending,
  };

  explicit GlicMediaPermissionHelperAndroidCameraTest(
      bool camera_setting_feature = true)
      : CameraSettingFeature(camera_setting_feature) {}

  void SetUp() override {
    GlicMediaPermissionHelperAndroidTest::SetUp();
    file_dialog_factory_.emplace();
    file_dialog_factory_->SetOpenCallback(base::BindRepeating(
        [](int* opened) { ++*opened; }, &file_dialog_open_count_));
    web_contents_ = CreateWebContentsWithWindow();
    content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
        ->InitializeRenderFrameIfNeeded();
    helper_ = std::make_unique<GlicMediaPermissionHelper>(
        profile(), base::BindRepeating([](int* count) { ++*count; },
                                       &prompt_finished_count_));
    helper_->SetMicPermissionUiForTesting(&permission_ui_);
  }

  void TearDown() override {
    helper_.reset();
    web_contents_.reset();
    file_dialog_factory_.reset();
    GlicMediaPermissionHelperAndroidTest::TearDown();
  }

  static blink::mojom::FileChooserParams CameraParams() {
    blink::mojom::FileChooserParams params;
    params.use_media_capture = true;
    params.accept_types = {u"image/*"};
    return params;
  }

  // Runs a file chooser like the "+" menu's camera option does and returns
  // what happened. `listener` is set so tests can finish deferred requests.
  Result RunFileChooser(const blink::mojom::FileChooserParams& params) {
    listener_ = base::MakeRefCounted<FakeFileSelectListener>();
    int opened_before = file_dialog_open_count_;
    helper_->RunFileChooser(web_contents_->GetPrimaryMainFrame(), listener_,
                            params);
    return GetResult(opened_before);
  }
  Result TapCamera() { return RunFileChooser(CameraParams()); }

  // Answers the deferred dialog and returns what happened.
  Result Answer(CameraDialogResult result) {
    int opened_before = file_dialog_open_count_;
    permission_ui_.TakePendingCameraDialogCallback().Run(result);
    return GetResult(opened_before);
  }

  // Answers the deferred OS prompt and returns what happened.
  Result AnswerOsPrompt(bool granted) {
    int opened_before = file_dialog_open_count_;
    permission_ui_.TakePendingCameraOsCallback().Run(granted);
    return GetResult(opened_before);
  }

  bool camera_setting() {
    return profile()->GetPrefs()->GetBoolean(prefs::kGlicCameraEnabled);
  }
  void set_camera_setting(bool enabled) {
    profile()->GetPrefs()->SetBoolean(prefs::kGlicCameraEnabled, enabled);
  }

  FakeMicPermissionUi& permission_ui() { return permission_ui_; }
  std::unique_ptr<GlicMediaPermissionHelper>& helper() { return helper_; }
  std::unique_ptr<content::WebContents>& web_contents() {
    return web_contents_;
  }
  int prompt_finished_count() const { return prompt_finished_count_; }

 private:
  Result GetResult(int opened_before) {
    // FileSelectHelper hops to the thread pool before opening the dialog.
    RunUntilIdle();
    bool opened = file_dialog_open_count_ > opened_before;
    EXPECT_LE(listener_->cancel_count(), 1);
    EXPECT_FALSE(opened && listener_->cancel_count() > 0);
    if (listener_->cancel_count() > 0) {
      return Result::kCancelled;
    }
    if (!opened) {
      return Result::kPending;
    }
    // Close the dialog so FileSelectHelper releases itself.
    file_dialog_factory_->GetLastDialog()->CallFileSelectionCanceled();
    return Result::kOpened;
  }

  int file_dialog_open_count_ = 0;
  int prompt_finished_count_ = 0;
  std::optional<ui::FakeSelectFileDialog::ScopedFactory> file_dialog_factory_;
  FakeMicPermissionUi permission_ui_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<GlicMediaPermissionHelper> helper_;
  scoped_refptr<FakeFileSelectListener> listener_;
};

class GlicMediaPermissionHelperAndroidCameraFeatureDisabledTest
    : public GlicMediaPermissionHelperAndroidCameraTest {
 protected:
  GlicMediaPermissionHelperAndroidCameraFeatureDisabledTest()
      : GlicMediaPermissionHelperAndroidCameraTest(
            /*camera_setting_feature=*/false) {}
};

// --- Requests the flow doesn't apply to. ---

// With GlicCameraSetting off, the camera opens as before, with no dialog or
// snackbar, even for a user who declined the dialog earlier.
TEST_F(GlicMediaPermissionHelperAndroidCameraFeatureDisabledTest,
       OpensWithoutDialogsOrSnackbar) {
  profile()->GetPrefs()->SetBoolean(prefs::kGlicCameraPermissionDialogDeclined,
                                    true);

  EXPECT_EQ(Result::kOpened, TapCamera());
  EXPECT_EQ(0, permission_ui().camera_dialog_count());
  EXPECT_EQ(0, permission_ui().camera_setting_snackbar_count());
}

// File uploads without the capture attribute don't open the camera.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       FileUploadOpensWithoutDialogs) {
  blink::mojom::FileChooserParams params = CameraParams();
  params.use_media_capture = false;

  EXPECT_EQ(Result::kOpened, RunFileChooser(params));
  EXPECT_EQ(0, permission_ui().camera_dialog_count());
}

// Audio capture opens a sound recorder, not the camera.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       AudioCaptureOpensWithoutDialogs) {
  blink::mojom::FileChooserParams params = CameraParams();
  params.accept_types = {u"audio/*"};

  EXPECT_EQ(Result::kOpened, RunFileChooser(params));
  EXPECT_EQ(0, permission_ui().camera_dialog_count());
}

// Video capture uses the camera, so it goes through the flow.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest, VideoCaptureShowsDialog) {
  blink::mojom::FileChooserParams params = CameraParams();
  params.accept_types = {u"video/*"};

  EXPECT_EQ(Result::kOpened, RunFileChooser(params));
  EXPECT_EQ(1, permission_ui().camera_dialog_count());
}

// Capture with no accept types makes Android's file chooser take a photo, so
// it goes through the flow.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       CaptureWithoutAcceptTypesShowsDialog) {
  blink::mojom::FileChooserParams params = CameraParams();
  params.accept_types.clear();

  EXPECT_EQ(Result::kOpened, RunFileChooser(params));
  EXPECT_EQ(1, permission_ui().camera_dialog_count());
}

// Accept types are matched case-insensitively.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       UpperCaseAcceptTypeShowsDialog) {
  blink::mojom::FileChooserParams params = CameraParams();
  params.accept_types = {u"IMAGE/JPEG"};

  EXPECT_EQ(Result::kOpened, RunFileChooser(params));
  EXPECT_EQ(1, permission_ui().camera_dialog_count());
}

// Accepting any type, or image or video file extensions, also opens the camera.
// Other extensions don't.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       AnyTypeOrMediaExtensionShowsDialog) {
  blink::mojom::FileChooserParams params = CameraParams();
  int dialogs = 0;
  // Types SelectFileDialog.java ignores leave no types, so they count as any
  // type.
  for (const char16_t* type : {u"*/*", u".jpg", u".mp4", u"..jpg", u"."}) {
    set_camera_setting(false);
    params.accept_types = {type};
    EXPECT_EQ(Result::kOpened, RunFileChooser(params)) << type;
    EXPECT_EQ(++dialogs, permission_ui().camera_dialog_count()) << type;
  }
  for (const char16_t* type : {u".mp3", u".txt", u".notanextension"}) {
    set_camera_setting(false);
    params.accept_types = {type};
    EXPECT_EQ(Result::kOpened, RunFileChooser(params)) << type;
    EXPECT_EQ(dialogs, permission_ui().camera_dialog_count()) << type;
  }
}

// --- One tap. ---

// Allow in Chrome's dialog: the setting turns on and the camera opens.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest, NewUserAllowsDialog) {
  EXPECT_EQ(Result::kOpened, TapCamera());
  EXPECT_EQ(1, permission_ui().camera_dialog_count());
  EXPECT_TRUE(camera_setting());
}

// Deny in Chrome's dialog: cancelled, and the setting stays off.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest, NewUserDeniesDialog) {
  permission_ui().set_camera_dialog_result(CameraDialogResult::kDeclined);

  EXPECT_EQ(Result::kCancelled, TapCamera());
  EXPECT_EQ(1, permission_ui().camera_dialog_count());
  EXPECT_EQ(0, permission_ui().camera_setting_snackbar_count());
  EXPECT_FALSE(camera_setting());
}

// With the Gemini camera setting on, Chrome's dialog is skipped.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest, SettingOnOpensDirectly) {
  set_camera_setting(true);

  EXPECT_EQ(Result::kOpened, TapCamera());
  EXPECT_EQ(0, permission_ui().camera_dialog_count());
  EXPECT_EQ(0, permission_ui().camera_os_prompt_count());
}

// Without the camera permission UI (e.g. no GlicKeyedService), the request is
// cancelled rather than opening the camera.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest, NoPermissionUiCancels) {
  helper()->SetMicPermissionUiForTesting(nullptr);

  EXPECT_EQ(Result::kCancelled, TapCamera());
}

// --- Several taps in a row. ---

// After allowing, later taps open the camera with no dialog. Turning the
// setting off later brings the dialog back.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       AllowThenTapAgainThenTurnSettingOff) {
  EXPECT_EQ(Result::kOpened, TapCamera());
  EXPECT_EQ(Result::kOpened, TapCamera());
  EXPECT_EQ(1, permission_ui().camera_dialog_count());

  set_camera_setting(false);
  EXPECT_EQ(Result::kOpened, TapCamera());
  EXPECT_EQ(2, permission_ui().camera_dialog_count());
}

// After "Don't allow" in Chrome's dialog, the next taps show a snackbar
// pointing to the Gemini camera setting instead of the dialog.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       DenyDialogThenTapShowsSnackbar) {
  permission_ui().set_camera_dialog_result(CameraDialogResult::kDeclined);
  EXPECT_EQ(Result::kCancelled, TapCamera());

  EXPECT_EQ(Result::kCancelled, TapCamera());
  EXPECT_EQ(Result::kCancelled, TapCamera());
  EXPECT_EQ(1, permission_ui().camera_dialog_count());
  EXPECT_EQ(2, permission_ui().camera_setting_snackbar_count());
  EXPECT_FALSE(camera_setting());
}

// Closing Chrome's dialog without a button (e.g. Back) cancels, but the next
// tap shows the dialog again rather than the snackbar.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       DismissDialogThenTapShowsDialog) {
  permission_ui().set_camera_dialog_result(CameraDialogResult::kDismissed);
  EXPECT_EQ(Result::kCancelled, TapCamera());

  permission_ui().set_camera_dialog_result(CameraDialogResult::kAllowed);
  EXPECT_EQ(Result::kOpened, TapCamera());
  EXPECT_EQ(2, permission_ui().camera_dialog_count());
  EXPECT_EQ(0, permission_ui().camera_setting_snackbar_count());
}

// After declining Chrome's dialog, turning the camera setting on in Gemini
// settings opens the camera on the next tap.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       DenyDialogThenTurnSettingOn) {
  permission_ui().set_camera_dialog_result(CameraDialogResult::kDeclined);
  EXPECT_EQ(Result::kCancelled, TapCamera());

  set_camera_setting(true);
  EXPECT_EQ(Result::kOpened, TapCamera());
  EXPECT_EQ(1, permission_ui().camera_dialog_count());
}

// --- Dialog answered later. ---

// Chrome's dialog stays up until the user answers it.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest, DialogAnsweredLater) {
  permission_ui().set_defer_camera_prompts(true);
  EXPECT_EQ(Result::kPending, TapCamera());
  EXPECT_FALSE(camera_setting());

  EXPECT_EQ(Result::kOpened, Answer(CameraDialogResult::kAllowed));
  EXPECT_TRUE(camera_setting());
}

// Like the microphone prompt, the dialog doesn't count as backgrounding the
// panel while it's up.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       DialogSuppressesDeactivation) {
  permission_ui().set_defer_camera_prompts(true);
  EXPECT_EQ(Result::kPending, TapCamera());
  EXPECT_TRUE(helper()->IsShowingPermissionPrompt());
  EXPECT_EQ(0, prompt_finished_count());

  EXPECT_EQ(Result::kCancelled, Answer(CameraDialogResult::kDeclined));
  EXPECT_FALSE(helper()->IsShowingPermissionPrompt());
  EXPECT_EQ(1, prompt_finished_count());
}

// The side panel going away while Chrome's dialog is up cancels the request,
// even if the user then allows it.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       PanelClosedWhileDialogShowing) {
  permission_ui().set_defer_camera_prompts(true);
  EXPECT_EQ(Result::kPending, TapCamera());

  helper().reset();
  EXPECT_EQ(Result::kCancelled, Answer(CameraDialogResult::kAllowed));
  EXPECT_FALSE(camera_setting());
}

// The Gemini page going away while Chrome's dialog is up cancels the request.
// The user's answer to Chrome's dialog still updates the setting.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       PageClosedWhileDialogShowing) {
  permission_ui().set_defer_camera_prompts(true);
  EXPECT_EQ(Result::kPending, TapCamera());

  web_contents().reset();
  EXPECT_EQ(Result::kCancelled, Answer(CameraDialogResult::kAllowed));
  EXPECT_TRUE(camera_setting());
}

// The Gemini page's renderer crashing while Chrome's dialog is up cancels the
// request.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       RendererCrashedWhileDialogShowing) {
  permission_ui().set_defer_camera_prompts(true);
  EXPECT_EQ(Result::kPending, TapCamera());

  static_cast<content::MockRenderProcessHost*>(
      web_contents()->GetPrimaryMainFrame()->GetProcess())
      ->SimulateCrash();
  EXPECT_EQ(Result::kCancelled, Answer(CameraDialogResult::kAllowed));
}

// --- Android's CAMERA permission. ---

// Denying Android's prompt cancels the request, with no snackbar.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest, OsPromptDenied) {
  set_camera_setting(true);
  permission_ui().set_has_camera_os_permission(false);
  permission_ui().set_camera_os_prompt_result(false);

  EXPECT_EQ(Result::kCancelled, TapCamera());
  EXPECT_EQ(1, permission_ui().camera_os_prompt_count());
  EXPECT_EQ(0, permission_ui().camera_snackbar_count());
}

// If Android won't show its prompt anymore, a snackbar pointing to Android
// settings is shown instead.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest, OsBlockedShowsSnackbar) {
  set_camera_setting(true);
  permission_ui().set_has_camera_os_permission(false);
  permission_ui().set_can_request_camera_os_permission(false);

  EXPECT_EQ(Result::kCancelled, TapCamera());
  EXPECT_EQ(0, permission_ui().camera_os_prompt_count());
  EXPECT_EQ(1, permission_ui().camera_snackbar_count());
}

// A new user allows Chrome's dialog, then Android's prompt. While Android's
// permission is still missing (e.g. "Only this time" expired), the next tap
// shows Android's prompt again, but not Chrome's dialog.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       AllowThenOsPermissionMissing) {
  permission_ui().set_has_camera_os_permission(false);
  EXPECT_EQ(Result::kOpened, TapCamera());
  EXPECT_EQ(1, permission_ui().camera_os_prompt_count());

  EXPECT_EQ(Result::kOpened, TapCamera());
  EXPECT_EQ(1, permission_ui().camera_dialog_count());
  EXPECT_EQ(2, permission_ui().camera_os_prompt_count());
}

// Android's prompt stays up until the user answers it.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest, OsPromptAnsweredLater) {
  set_camera_setting(true);
  permission_ui().set_has_camera_os_permission(false);
  permission_ui().set_defer_camera_prompts(true);
  EXPECT_EQ(Result::kPending, TapCamera());

  EXPECT_EQ(Result::kOpened, AnswerOsPrompt(true));
}

// Android's prompt doesn't count as backgrounding the panel while it's up,
// including between Chrome's dialog closing and Android's prompt opening.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       OsPromptSuppressesDeactivation) {
  permission_ui().set_has_camera_os_permission(false);
  permission_ui().set_defer_camera_prompts(true);
  EXPECT_EQ(Result::kPending, TapCamera());
  EXPECT_TRUE(helper()->IsShowingPermissionPrompt());
  EXPECT_EQ(0, prompt_finished_count());

  EXPECT_EQ(Result::kPending, Answer(CameraDialogResult::kAllowed));
  EXPECT_TRUE(helper()->IsShowingPermissionPrompt());
  EXPECT_EQ(1, prompt_finished_count());

  EXPECT_EQ(Result::kOpened, AnswerOsPrompt(true));
  EXPECT_FALSE(helper()->IsShowingPermissionPrompt());
  EXPECT_EQ(2, prompt_finished_count());
}

// The side panel going away while Android's prompt is up cancels the request.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       PanelClosedWhileOsPromptShowing) {
  set_camera_setting(true);
  permission_ui().set_has_camera_os_permission(false);
  permission_ui().set_defer_camera_prompts(true);
  EXPECT_EQ(Result::kPending, TapCamera());

  helper().reset();
  EXPECT_EQ(Result::kCancelled, AnswerOsPrompt(true));
}

// The Gemini page going away while Android's prompt is up cancels the request
// instead of opening the camera for a page that's gone.
TEST_F(GlicMediaPermissionHelperAndroidCameraTest,
       PageClosedWhileOsPromptShowing) {
  set_camera_setting(true);
  permission_ui().set_has_camera_os_permission(false);
  permission_ui().set_defer_camera_prompts(true);
  EXPECT_EQ(Result::kPending, TapCamera());

  web_contents().reset();
  EXPECT_EQ(Result::kCancelled, AnswerOsPrompt(true));
}

}  // namespace glic
