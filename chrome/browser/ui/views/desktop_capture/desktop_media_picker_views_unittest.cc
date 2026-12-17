// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/desktop_capture/desktop_media_picker_views.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/data_protection/data_protection_features.h"
#include "chrome/browser/media/webrtc/desktop_media_picker.h"
#include "chrome/browser/media/webrtc/desktop_media_picker_controller.h"
#include "chrome/browser/media/webrtc/desktop_media_picker_manager.h"
#include "chrome/browser/media/webrtc/desktop_media_picker_utils.h"
#include "chrome/browser/media/webrtc/fake_desktop_media_list.h"
#include "chrome/browser/ui/views/desktop_capture/audio_capture_permission_checker.h"
#include "chrome/browser/ui/views/desktop_capture/desktop_media_delegated_source_list_view.h"
#include "chrome/browser/ui/views/desktop_capture/desktop_media_list_controller.h"
#include "chrome/browser/ui/views/desktop_capture/desktop_media_list_view.h"
#include "chrome/browser/ui/views/desktop_capture/desktop_media_picker_views_test_api.h"
#include "chrome/browser/ui/views/desktop_capture/desktop_media_source_view.h"
#include "chrome/browser/ui/views/desktop_capture/share_audio_view.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/views/chrome_test_views_delegate.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "content/public/test/browser_task_environment.h"
#include "media/base/media_switches.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/ui_base_types.h"
#include "ui/events/event_utils.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_helper.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

#if BUILDFLAG(IS_MAC)
#include "base/command_line.h"
#include "base/mac/mac_util.h"
#include "ui/base/ui_base_switches.h"
#endif

using ::blink::mojom::MediaStreamRequestResult;
using ::content::DesktopMediaID;

using PickedIdOrErrorCode =
    base::expected<content::DesktopMediaID,
                   blink::mojom::MediaStreamRequestResult>;

namespace views {

class TestDialogObserver : public DesktopMediaPickerManager::DialogObserver {
 public:
  ~TestDialogObserver() override {
    EXPECT_TRUE(opened_);
    EXPECT_TRUE(closed_);
  }

 private:
  void OnDialogOpened(const DesktopMediaPicker::Params&) override {
    opened_ = true;
  }
  void OnDialogClosed() override { closed_ = true; }

  bool opened_ = false;
  bool closed_ = false;
};

std::string GetTypeAsTestNameString(const DesktopMediaList::Type type) {
  switch (type) {
    case DesktopMediaList::Type::kScreen:
      return "Screen";
    case DesktopMediaList::Type::kWindow:
      return "Window";
    case DesktopMediaList::Type::kWebContents:
      return "Tab";
    case DesktopMediaList::Type::kCurrentTab:
      NOTREACHED();
    case DesktopMediaList::Type::kNone:
      return "None";
  }
  NOTREACHED();
}

#if BUILDFLAG(IS_MAC)
// A fake implementation of AudioCapturePermissionChecker for testing.
class FakeAudioCapturePermissionChecker : public AudioCapturePermissionChecker {
 public:
  FakeAudioCapturePermissionChecker() = default;
  ~FakeAudioCapturePermissionChecker() override = default;

  // AudioCapturePermissionChecker implementation.
  State GetState() const override { return state_; }
  void RunCheck() override { run_check_called_ = true; }

  void SetState(State state) { state_ = state; }
  bool run_check_called() const { return run_check_called_; }
  void ResetRunCheckCalled() { run_check_called_ = false; }

 private:
  State state_ = State::kUnknown;
  bool run_check_called_ = false;
};
#endif

class DesktopMediaPickerViewsTestBase
    : public testing::Test,
      public AudioCapturePermissionChecker::Factory {
 public:
  explicit DesktopMediaPickerViewsTestBase(
      const std::vector<DesktopMediaList::Type>& source_types =
          {DesktopMediaList::Type::kWebContents,
           DesktopMediaList::Type::kWindow, DesktopMediaList::Type::kScreen})
      : source_types_(source_types) {}

  ~DesktopMediaPickerViewsTestBase() override = default;

  std::unique_ptr<AudioCapturePermissionChecker> Create(
      base::RepeatingClosure callback) override {
#if BUILDFLAG(IS_MAC)
    if (media::IsMacCatapSystemLoopbackCaptureSupported()) {
      auto fake = std::make_unique<views::FakeAudioCapturePermissionChecker>();
      last_created_fake_checker_ = fake.get();
      return fake;
    }
#endif
    return nullptr;
  }

  void SetUp() override {
#if BUILDFLAG(IS_MAC)
    AudioCapturePermissionChecker::SetFactoryForTesting(this);
    // These tests create actual child Widgets, which normally have a closure
    // animation on Mac; inhibit it here to avoid the tests flakily hanging.
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kDisableModalAnimations);
#endif
    DesktopMediaPickerManager::Get()->AddObserver(&observer_);
    MaybeCreatePickerViews();
  }

  virtual void MaybeCreatePickerViews() {
    CreatePickerViews(/*request_audio=*/true,
                      /*screen_exclude_system_audio=*/false,
                      blink::mojom::WindowAudioPreference::kExclude);
  }

  void TearDown() override {
#if BUILDFLAG(IS_MAC)
    AudioCapturePermissionChecker::SetFactoryForTesting(nullptr);
    last_created_fake_checker_ = nullptr;
#endif
    if (GetPickerDialogView()) {
      GetPickerDialogView()->GetWidget()->CloseNow();
    }
    if (widget_destroyed_waiter_) {
      widget_destroyed_waiter_->Wait();
    }
    DesktopMediaPickerManager::Get()->RemoveObserver(&observer_);
  }

  void CreatePickerViews(
      bool request_audio,
      bool screen_exclude_system_audio,
      blink::mojom::WindowAudioPreference window_audio_preference,
      blink::mojom::PreferredDisplaySurface preferred_display_surface =
          blink::mojom::PreferredDisplaySurface::NO_PREFERENCE,
      DesktopMediaPicker::Params::RequestSource request_source =
          DesktopMediaPicker::Params::RequestSource::kUnknown,
      bool audio_selection_preferred = false,
      bool suppress_local_audio_playback = false,
      bool restrict_own_audio = false,
      bool force_audio_on = false) {
    if (picker_views_ && GetPickerDialogView()) {
      GetPickerDialogView()->GetWidget()->CloseNow();
      if (widget_destroyed_waiter_) {
        widget_destroyed_waiter_->Wait();
      }
    }
    widget_destroyed_waiter_.reset();
    test_api_.set_picker(nullptr);
    picker_views_.reset();

    picker_views_ = std::make_unique<DesktopMediaPickerImpl>();
    test_api_.set_picker(picker_views_.get());

    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         "DesktopMediaPickerDialogView");

    const std::u16string kAppName = u"foo";
    DesktopMediaPicker::Params picker_params{request_source};
    picker_params.context = test_helper_->GetContext();
    picker_params.app_name = kAppName;
    picker_params.target_name = kAppName;
    picker_params.request_audio = request_audio;
    picker_params.force_audio_on = force_audio_on;
    picker_params.exclude_system_audio = screen_exclude_system_audio;
    picker_params.window_audio_preference = window_audio_preference;
    picker_params.preferred_display_surface = preferred_display_surface;
    picker_params.audio_selection_preferred = audio_selection_preferred;
    picker_params.suppress_local_audio_playback = suppress_local_audio_playback;
    picker_params.restrict_own_audio = restrict_own_audio;

    std::vector<std::unique_ptr<DesktopMediaList>> source_lists;
    for (const DesktopMediaList::Type type : source_types_) {
      source_lists.push_back(std::make_unique<FakeDesktopMediaList>(type));
      media_lists_[type] =
          static_cast<FakeDesktopMediaList*>(source_lists.back().get());
    }

    for (const DesktopMediaList::Type type : delegated_source_types_) {
      source_lists.push_back(std::make_unique<FakeDesktopMediaList>(
          type, /*is_source_list_delegated=*/true));
      media_lists_[type] =
          static_cast<FakeDesktopMediaList*>(source_lists.back().get());
    }

    picker_views_->Show(
        picker_params, std::move(source_lists),
        base::BindOnce(&DesktopMediaPickerViewsTestBase::OnPickerDone,
                       weak_factory_.GetWeakPtr()));
    widget_destroyed_waiter_ =
        std::make_unique<views::test::WidgetDestroyedWaiter>(
            waiter.WaitIfNeededAndGet());
  }

  DesktopMediaPickerDialogView* GetPickerDialogView() const {
    return picker_views_ ? picker_views_->GetDialogViewForTesting() : nullptr;
  }

  void OnPickerDone(PickedIdOrErrorCode result) {
    picker_result_ = result;
    run_loop_.Quit();
  }

  PickedIdOrErrorCode WaitForPickerResult() {
    run_loop_.Run();
    CHECK(picker_result_.has_value());
    return picker_result_.value();
  }

  // Checks whether `picker_result_` was ever set.
  bool has_picker_result() const { return picker_result_.has_value(); }

  const std::vector<DesktopMediaList::Type>& source_types() {
    return source_types_;
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<views::ViewsTestHelper> test_helper_ =
      views::ViewsTestHelper::Create(
          std::make_unique<ChromeTestViewsDelegate<>>());
  std::map<DesktopMediaList::Type,
           raw_ptr<FakeDesktopMediaList, DanglingUntriaged>>
      media_lists_;
  std::unique_ptr<DesktopMediaPickerImpl> picker_views_;
  DesktopMediaPickerViewsTestApi test_api_;
  TestDialogObserver observer_;
  std::vector<DesktopMediaList::Type> source_types_;
  std::vector<DesktopMediaList::Type> delegated_source_types_;

  base::RunLoop run_loop_;
  std::optional<PickedIdOrErrorCode> picker_result_;
  std::unique_ptr<views::test::WidgetDestroyedWaiter> widget_destroyed_waiter_;
#if BUILDFLAG(IS_MAC)
  raw_ptr<views::FakeAudioCapturePermissionChecker, DanglingUntriaged>
      last_created_fake_checker_ = nullptr;
#endif

  base::WeakPtrFactory<DesktopMediaPickerViewsTestBase> weak_factory_{this};
};

class DesktopMediaPickerViewsTest : public DesktopMediaPickerViewsTestBase {};

class DesktopMediaPickerDefaultAudioOnTest
    : public DesktopMediaPickerViewsTestBase,
      public ::testing::WithParamInterface<bool> {
 public:
  void TearDown() override {
    DesktopMediaPickerController::SetSystemAudioCaptureSupportedForTesting(
        std::nullopt);
    DesktopMediaPickerViewsTestBase::TearDown();
  }

  void MaybeCreatePickerViews() override {
    // CreatePickerViews() called directly from tests.
  }

 protected:
  void InitFeatures(bool is_system_audio_capture_supported = true) {
    DesktopMediaPickerController::SetSystemAudioCaptureSupportedForTesting(
        is_system_audio_capture_supported);

    std::vector<base::test::FeatureRef> enabled_features, disabled_features;

    (GetParam() ? enabled_features : disabled_features)
        .push_back(blink::features::kGetDisplayMediaAudioSelection);

    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void CreatePickerViewsForGetDisplayMedia(bool audio_selection_preferred) {
    CreatePickerViews(
        /*request_audio=*/true, /*screen_exclude_system_audio=*/false,
        blink::mojom::WindowAudioPreference::kSystem,
        blink::mojom::PreferredDisplaySurface::NO_PREFERENCE,
        DesktopMediaPicker::Params::RequestSource::kGetDisplayMedia,
        audio_selection_preferred);
  }

  void VerifySourceTypeAudioState(DesktopMediaList::Type type,
                                  bool audio_toggle_on) {
    test_api_.SelectTabForSourceType(type);
    if (!test_api_.AudioSupported(type)) {
      EXPECT_FALSE(test_api_.IsAudioSharingApprovedByUser());
      EXPECT_EQ(test_api_.GetAudioLabelText(),
                l10n_util::GetStringUTF16(
                    IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB));
      return;
    }
    EXPECT_EQ(test_api_.IsAudioSharingApprovedByUser(), audio_toggle_on);

    int expected_label_id;
    if (base::FeatureList::IsEnabled(
            blink::features::kGetDisplayMediaAudioSelection)) {
      expected_label_id =
          (type == DesktopMediaList::Type::kWebContents)
              ? IDS_DISPLAY_MEDIA_PICKER_SHARE_TAB_AUDIO_CHECKBOX
              : IDS_DISPLAY_MEDIA_PICKER_SHARE_SYSTEM_AUDIO_CHECKBOX;
    } else {
      expected_label_id =
          (type == DesktopMediaList::Type::kWebContents)
              ? IDS_DESKTOP_MEDIA_PICKER_ALSO_SHARE_TAB_AUDIO
              : IDS_DESKTOP_MEDIA_PICKER_ALSO_SHARE_SYSTEM_AUDIO;
    }

    EXPECT_EQ(test_api_.GetAudioLabelText(),
              l10n_util::GetStringUTF16(expected_label_id));
    EXPECT_FALSE(test_api_.IsAudioRecommendationVisible());
  }

  void VerifyAudioShareToggledState(DesktopMediaList::Type type) {
    if (!test_api_.AudioSupported(type)) {
      return;
    }
    test_api_.SelectTabForSourceType(type);
    EXPECT_EQ(test_api_.GetOkButtonLabelText(),
              l10n_util::GetStringUTF16(
                  IDS_DISPLAY_MEDIA_PICKER_CONFIRM_BUTTON_SHARE_WITH_AUDIO));

    content::DesktopMediaID::Type media_id_type;
    switch (type) {
      case DesktopMediaList::Type::kScreen:
        media_id_type = content::DesktopMediaID::TYPE_SCREEN;
        break;
      case DesktopMediaList::Type::kWindow:
        media_id_type = content::DesktopMediaID::TYPE_WINDOW;
        break;
      case DesktopMediaList::Type::kWebContents:
        media_id_type = content::DesktopMediaID::TYPE_WEB_CONTENTS;
        break;
      default:
        NOTREACHED();
    }

    media_lists_[type]->AddSourceByFullMediaID(
        content::DesktopMediaID(media_id_type, 1));
    test_api_.FocusSourceAtIndex(0);
    test_api_.SetAudioSharingApprovedByUser(false);
    EXPECT_TRUE(test_api_.IsAudioRecommendationVisible());
    EXPECT_EQ(test_api_.GetOkButtonLabelText(),
              l10n_util::GetStringUTF16(IDS_DESKTOP_MEDIA_PICKER_SHARE));
    EXPECT_TRUE(test_api_.IsOkButtonEnabled());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(DesktopMediaPickerDefaultAudioOnTest,
       DefaultAudioStateWithoutAudioSelection) {
  InitFeatures();

  CreatePickerViewsForGetDisplayMedia(/*audio_selection_preferred=*/false);

  VerifySourceTypeAudioState(DesktopMediaList::Type::kScreen,
                             /*audio_toggle_on=*/false);

  VerifySourceTypeAudioState(DesktopMediaList::Type::kWindow,
                             /*audio_toggle_on=*/false);

  VerifySourceTypeAudioState(DesktopMediaList::Type::kWebContents,
                             /*audio_toggle_on=*/true);
}

TEST_P(DesktopMediaPickerDefaultAudioOnTest,
       DefaultAudioStateWithAudioSelectionPreferred) {
  const bool audio_toggle_on = GetParam();
  InitFeatures();

  CreatePickerViewsForGetDisplayMedia(/*audio_selection_preferred=*/true);

  VerifySourceTypeAudioState(DesktopMediaList::Type::kScreen, audio_toggle_on);
  VerifySourceTypeAudioState(DesktopMediaList::Type::kWindow, audio_toggle_on);
  VerifySourceTypeAudioState(DesktopMediaList::Type::kWebContents,
                             /*audio_toggle_on=*/true);

  if (audio_toggle_on) {
    VerifyAudioShareToggledState(DesktopMediaList::Type::kScreen);
    VerifyAudioShareToggledState(DesktopMediaList::Type::kWindow);
    VerifyAudioShareToggledState(DesktopMediaList::Type::kWebContents);
  }
}

TEST_P(DesktopMediaPickerDefaultAudioOnTest,
       LabelHintShownWhenAudioNotSupported) {
  const bool audio_toggle_on = GetParam();
  InitFeatures(/*is_system_audio_capture_supported=*/false);

  CreatePickerViewsForGetDisplayMedia(/*audio_selection_preferred=*/true);

  VerifySourceTypeAudioState(DesktopMediaList::Type::kScreen, audio_toggle_on);
}

INSTANTIATE_TEST_SUITE_P(All,
                         DesktopMediaPickerDefaultAudioOnTest,
                         /*system_audio_on_by_default=*/testing::Bool());

namespace {

struct SystemAudioLabelTestCase {
  const char* name;
  bool suppress_local_audio_playback;
  bool restrict_own_audio;
  int expected_legacy_label_id;
  int expected_audio_selection_label_id;
};

class DesktopMediaPickerSystemAudioLabelTest
    : public DesktopMediaPickerViewsTestBase,
      public testing::WithParamInterface<SystemAudioLabelTestCase> {
 public:
  void TearDown() override {
    DesktopMediaPickerController::SetSystemAudioCaptureSupportedForTesting(
        std::nullopt);
    DesktopMediaPickerViewsTestBase::TearDown();
  }

  void MaybeCreatePickerViews() override {}

 protected:
  void VerifyLabel(bool audio_selection_enabled,
                   DesktopMediaPicker::Params::RequestSource request_source,
                   int expected_label_id) {
    feature_list_.InitWithFeatureState(
        blink::features::kGetDisplayMediaAudioSelection,
        audio_selection_enabled);
    DesktopMediaPickerController::SetSystemAudioCaptureSupportedForTesting(
        true);
    const SystemAudioLabelTestCase& test_case = GetParam();
    CreatePickerViews(
        /*request_audio=*/true,
        /*screen_exclude_system_audio=*/false,
        blink::mojom::WindowAudioPreference::kSystem,
        blink::mojom::PreferredDisplaySurface::NO_PREFERENCE, request_source,
        /*audio_selection_preferred=*/false,
        test_case.suppress_local_audio_playback, test_case.restrict_own_audio);

    const std::u16string expected =
        l10n_util::GetStringUTF16(expected_label_id);
    test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
    EXPECT_EQ(test_api_.GetAudioLabelText(), expected);
    test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
    EXPECT_EQ(test_api_.GetAudioLabelText(), expected);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(DesktopMediaPickerSystemAudioLabelTest, FeatureOff) {
  VerifyLabel(/*audio_selection_enabled=*/false,
              DesktopMediaPicker::Params::RequestSource::kGetDisplayMedia,
              GetParam().expected_legacy_label_id);
}

TEST_P(DesktopMediaPickerSystemAudioLabelTest, FeatureOn) {
  VerifyLabel(/*audio_selection_enabled=*/true,
              DesktopMediaPicker::Params::RequestSource::kGetDisplayMedia,
              GetParam().expected_audio_selection_label_id);
}

// Non-getDisplayMedia callers (e.g. `chrome.desktopCapture`, which also sets
// `suppress_local_audio_playback`) keep legacy labels even when the feature is
// enabled.
TEST_P(DesktopMediaPickerSystemAudioLabelTest, ExtensionAlwaysUsesLegacyLabel) {
  VerifyLabel(/*audio_selection_enabled=*/true,
              DesktopMediaPicker::Params::RequestSource::kExtension,
              GetParam().expected_legacy_label_id);
}

// `restrict_own_audio` shares all audio outputs only on Windows. It takes
// precedence over `suppress_local_audio_playback`.
#if BUILDFLAG(IS_WIN)
constexpr int kLegacyRestrictOwnAudioLabelId =
    IDS_DESKTOP_MEDIA_PICKER_ALSO_SHARE_ALL_AUDIO_OUTPUT;
constexpr int kAudioSelectionRestrictOwnAudioLabelId =
    IDS_DESKTOP_MEDIA_PICKER_ALSO_SHARE_ALL_AUDIO_OUTPUT;
#else
constexpr int kLegacyRestrictOwnAudioLabelId =
    IDS_DESKTOP_MEDIA_PICKER_ALSO_SHARE_SYSTEM_AUDIO;
constexpr int kAudioSelectionRestrictOwnAudioLabelId =
    IDS_DISPLAY_MEDIA_PICKER_SHARE_SYSTEM_AUDIO_CHECKBOX;
#endif

INSTANTIATE_TEST_SUITE_P(
    All,
    DesktopMediaPickerSystemAudioLabelTest,
    testing::Values(
        SystemAudioLabelTestCase{
            .name = "Default",
            .suppress_local_audio_playback = false,
            .restrict_own_audio = false,
            .expected_legacy_label_id =
                IDS_DESKTOP_MEDIA_PICKER_ALSO_SHARE_SYSTEM_AUDIO,
            .expected_audio_selection_label_id =
                IDS_DISPLAY_MEDIA_PICKER_SHARE_SYSTEM_AUDIO_CHECKBOX},
        SystemAudioLabelTestCase{
            .name = "Restrict",
            .suppress_local_audio_playback = false,
            .restrict_own_audio = true,
            .expected_legacy_label_id = kLegacyRestrictOwnAudioLabelId,
            .expected_audio_selection_label_id =
                kAudioSelectionRestrictOwnAudioLabelId},
        SystemAudioLabelTestCase{
            .name = "Suppress",
            .suppress_local_audio_playback = true,
            .restrict_own_audio = false,
            .expected_legacy_label_id =
                IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_SCREEN_WITH_MUTE_WARNING,
            .expected_audio_selection_label_id =
                IDS_DISPLAY_MEDIA_PICKER_SHARE_SYSTEM_AUDIO_WITH_MUTE_WARNING_CHECKBOX},
        SystemAudioLabelTestCase{
            .name = "SuppressAndRestrict",
            .suppress_local_audio_playback = true,
            .restrict_own_audio = true,
            .expected_legacy_label_id = kLegacyRestrictOwnAudioLabelId,
            .expected_audio_selection_label_id =
                kAudioSelectionRestrictOwnAudioLabelId}),
    [](const testing::TestParamInfo<SystemAudioLabelTestCase>& info) {
      return info.param.name;
    });

}  // namespace

TEST_F(DesktopMediaPickerViewsTest, ShareAudioViewWrapsLongLabel) {
  ShareAudioView view(
      l10n_util::GetStringUTF16(
          IDS_DISPLAY_MEDIA_PICKER_SHARE_SYSTEM_AUDIO_WITH_MUTE_WARNING_CHECKBOX),
      /*audio_offered=*/true, AudioSharingToggleStyle::kBoxed,
      base::RepeatingClosure());
  const gfx::Size preferred_size = view.GetPreferredSize({});
  EXPECT_GT(view.GetHeightForWidth(preferred_size.width() / 2),
            preferred_size.height());
}

TEST_F(DesktopMediaPickerViewsTest, DoneCallbackCalledWhenWindowClosed) {
  GetPickerDialogView()->GetWidget()->Close();
  EXPECT_EQ(
      WaitForPickerResult(),
      base::unexpected(MediaStreamRequestResult::PERMISSION_DENIED_BY_USER));
}

TEST_F(DesktopMediaPickerViewsTest, DoneCallbackCalledOnOkButtonPressed) {
  const DesktopMediaID kFakeId(DesktopMediaID::TYPE_WINDOW, 222);

  media_lists_[DesktopMediaList::Type::kWindow]->AddSourceByFullMediaID(
      kFakeId);

  EXPECT_FALSE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  test_api_.FocusSourceAtIndex(0);

  EXPECT_TRUE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));

  GetPickerDialogView()->AcceptDialog();
  EXPECT_EQ(kFakeId, WaitForPickerResult());
}

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
TEST_F(DesktopMediaPickerViewsTest, BlockedSourceOkButtonDisabled) {
  base::test::ScopedFeatureList feature_list(
      enterprise_data_protection::kEnableTabSharingProtection);

  DesktopMediaID fake_id(DesktopMediaID::TYPE_WEB_CONTENTS, 222);

  media_lists_[DesktopMediaList::Type::kWebContents]->AddSourceByFullMediaID(
      fake_id);
  media_lists_[DesktopMediaList::Type::kWebContents]->SetSourceSharingBlocked(
      0, true);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  test_api_.FocusSourceAtIndex(0);

  // Ok button should remain disabled because the tab is blocked by policy.
  EXPECT_FALSE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));
  EXPECT_FALSE(test_api_.IsOkButtonEnabled());

  // Attempting to accept via controller/Enter key should not succeed.
  GetPickerDialogView()->AcceptSource();
  EXPECT_FALSE(has_picker_result());
}
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)

// Regression test for https://crbug.com/40052774
TEST_F(DesktopMediaPickerViewsTest, DoneCallbackNotCalledOnDoubleTap) {
  const DesktopMediaID kFakeId(DesktopMediaID::TYPE_SCREEN, 222);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  if (test_api_.AudioSupported(DesktopMediaList::Type::kScreen)) {
    test_api_.SetAudioSharingApprovedByUser(false);
  }

  media_lists_[DesktopMediaList::Type::kScreen]->AddSourceByFullMediaID(
      kFakeId);
  test_api_.DoubleTapSourceAtIndex(0);
  EXPECT_FALSE(has_picker_result());
}

TEST_F(DesktopMediaPickerViewsTest, CancelButtonAlwaysEnabled) {
  EXPECT_TRUE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kCancel));
}

TEST_F(DesktopMediaPickerViewsTest, AudioCheckboxDefaultStates) {
  if (test_api_.AudioSupported(DesktopMediaList::Type::kScreen)) {
    test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
    EXPECT_FALSE(test_api_.IsAudioSharingApprovedByUser());
  }

  if (test_api_.AudioSupported(DesktopMediaList::Type::kWindow)) {
    test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
    EXPECT_FALSE(test_api_.IsAudioSharingApprovedByUser());
  }

  if (test_api_.AudioSupported(DesktopMediaList::Type::kWebContents)) {
    test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
    EXPECT_TRUE(test_api_.IsAudioSharingApprovedByUser());
  }
}

TEST_F(DesktopMediaPickerViewsTest, DistinctAudioCheckboxesHaveDistinctState) {
  DesktopMediaList::Type source_1 = DesktopMediaList::Type::kWebContents;
  DesktopMediaList::Type source_2 = DesktopMediaList::Type::kScreen;

  DCHECK(test_api_.AudioSupported(source_1));
  if (!test_api_.AudioSupported(source_2)) {
    return;  // Cannot run this particular variant of the test on this platform.
  }

  // Record source_1's audio state.
  test_api_.SelectTabForSourceType(source_1);
  const bool init_source_1_state = test_api_.IsAudioSharingApprovedByUser();

  // Toggle the audio state of source_2.
  test_api_.SelectTabForSourceType(source_2);
  const bool init_source_2_state = test_api_.IsAudioSharingApprovedByUser();
  const bool source_2_state = !init_source_2_state;
  test_api_.SetAudioSharingApprovedByUser(source_2_state);
  ASSERT_EQ(test_api_.IsAudioSharingApprovedByUser(), source_2_state);

  // The audio state of source_1 should remain unaffected.
  test_api_.SelectTabForSourceType(source_1);
  ASSERT_EQ(test_api_.IsAudioSharingApprovedByUser(), init_source_1_state);
}

// Verifies the visible status of audio checkbox.
// This test takes it as an article of faith that no checkbox is visible
// when GetAudioShareCheckbox() returns false.
TEST_F(DesktopMediaPickerViewsTest, AudioCheckboxVisibility) {
  bool is_system_audio_capture_supported =
      DesktopMediaPickerController::IsSystemAudioCaptureSupported(
          DesktopMediaPicker::Params::RequestSource::kGetDisplayMedia);
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  EXPECT_EQ(is_system_audio_capture_supported,
            test_api_.HasAudioShareControl());
  if (!is_system_audio_capture_supported) {
    EXPECT_EQ(test_api_.GetAudioLabelText(),
              l10n_util::GetStringUTF16(
                  IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB));
  }

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  EXPECT_FALSE(test_api_.HasAudioShareControl());
  EXPECT_EQ(test_api_.GetAudioLabelText(),
            l10n_util::GetStringUTF16(
                is_system_audio_capture_supported
                    ? IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB_OR_SCREEN
                    : IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB));

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  EXPECT_TRUE(test_api_.HasAudioShareControl());
}

// Verifies that audio share information is recorded in the ID if the checkbox
// is checked.
TEST_F(DesktopMediaPickerViewsTest, DoneWithAudioShare) {
  constexpr DesktopMediaID kOriginId(DesktopMediaID::TYPE_WEB_CONTENTS, 222);

  DesktopMediaID result_id(DesktopMediaID::TYPE_WEB_CONTENTS, 222, true);

  // This matches the real workflow that when a source is generated in
  // media_list, its |audio_share| bit is not set. The bit is set by the picker
  // UI if the audio checkbox is checked.
  media_lists_[DesktopMediaList::Type::kWebContents]->AddSourceByFullMediaID(
      kOriginId);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  test_api_.SetAudioSharingApprovedByUser(true);
  test_api_.FocusSourceAtIndex(0);

  GetPickerDialogView()->AcceptDialog();
  EXPECT_EQ(result_id, WaitForPickerResult());
}

TEST_F(DesktopMediaPickerViewsTest, OkButtonEnabledDuringAcceptSpecific) {
  DesktopMediaID fake_id(DesktopMediaID::TYPE_WEB_CONTENTS, 222);

  media_lists_[DesktopMediaList::Type::kWindow]->AddSourceByFullMediaID(
      fake_id);
  // Audio-sharing supported for tabs, but not for windows.
  fake_id.web_contents_id.disable_local_echo = true;
  fake_id.audio_share = true;

  EXPECT_FALSE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));

  GetPickerDialogView()->AcceptSpecificSource(fake_id);
  EXPECT_EQ(fake_id, WaitForPickerResult());
}

TEST_F(DesktopMediaPickerViewsTest, AccessibleBubbleFrameViewTitle) {
  // TODO(420734141): Make DesktopMediaPickerDialogView always have a
  // BubbleFrameView.
  views::BubbleFrameView* bubble_frame_view =
      GetPickerDialogView()->GetBubbleFrameView();
  if (bubble_frame_view) {
    ui::AXNodeData ax_node;
    bubble_frame_view->title()->GetViewAccessibility().GetAccessibleNodeData(
        &ax_node);
    EXPECT_EQ(ax_node.role, ax::mojom::Role::kHeading);
    EXPECT_EQ(ax_node.GetStringAttribute(ax::mojom::StringAttribute::kName),
              "Choose what to share");
    EXPECT_EQ(
        ax_node.GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel),
        1);
  }
}

#if BUILDFLAG(IS_MAC)
class DesktopMediaPickerViewsPermissionTest
    : public DesktopMediaPickerViewsTest {
 public:
  DesktopMediaPickerViewsPermissionTest() {
    // The permission pane and checker are only active when Chrome's built-in
    // picker is used rather than macOS's native SCContentSharingPicker.
    scoped_feature_list_.InitAndDisableFeature(
        media::kUseSCContentSharingPicker);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(DesktopMediaPickerViewsPermissionTest,
       OnPermissionUpdateWithPermissions) {
  test_api_.OnPermissionUpdate(true);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  EXPECT_TRUE(test_api_.GetActivePane()->IsContentPaneVisible());
  EXPECT_FALSE(test_api_.GetActivePane()->IsPermissionPaneVisible());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  EXPECT_TRUE(test_api_.GetActivePane()->IsContentPaneVisible());
  EXPECT_FALSE(test_api_.GetActivePane()->IsPermissionPaneVisible());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  EXPECT_TRUE(test_api_.GetActivePane()->IsContentPaneVisible());
  EXPECT_FALSE(test_api_.GetActivePane()->IsPermissionPaneVisible());
}

TEST_F(DesktopMediaPickerViewsPermissionTest,
       OnPermissionUpdateWithoutPermissions) {
  test_api_.OnPermissionUpdate(false);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  EXPECT_FALSE(test_api_.GetActivePane()->IsContentPaneVisible());
  EXPECT_TRUE(test_api_.GetActivePane()->IsPermissionPaneVisible());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  EXPECT_FALSE(test_api_.GetActivePane()->IsContentPaneVisible());
  EXPECT_TRUE(test_api_.GetActivePane()->IsPermissionPaneVisible());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  EXPECT_TRUE(test_api_.GetActivePane()->IsContentPaneVisible());
  EXPECT_FALSE(test_api_.GetActivePane()->IsPermissionPaneVisible());
}

// A floating picker (one opened from a floating companion surface) stays
// floating while the permission pane is merely visible, so that it remains
// usable over fullscreen spaces.
TEST_F(DesktopMediaPickerViewsPermissionTest,
       PermissionPaneKeepsPickerFloating) {
  views::Widget* const widget = GetPickerDialogView()->GetWidget();
  widget->SetZOrderLevel(ui::ZOrderLevel::kFloatingWindow);
  widget->SetActivationIndependence(true);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  test_api_.OnPermissionUpdate(false);

  EXPECT_EQ(ui::ZOrderLevel::kFloatingWindow, widget->GetZOrderLevel());
}

// Clicking the button sends the user to System Settings, which a floating
// picker would cover. The picker must get out of the way at that point.
TEST_F(DesktopMediaPickerViewsPermissionTest,
       PermissionButtonLowersFloatingPicker) {
  views::Widget* const widget = GetPickerDialogView()->GetWidget();
  widget->SetZOrderLevel(ui::ZOrderLevel::kFloatingWindow);
  widget->SetActivationIndependence(true);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  test_api_.OnPermissionUpdate(false);
  ASSERT_TRUE(test_api_.GetActivePane()->IsPermissionPaneVisible());

  test_api_.GetActivePane()->SimulatePermissionButtonClickForTesting();

  EXPECT_EQ(ui::ZOrderLevel::kNormal, widget->GetZOrderLevel());
}

TEST_F(DesktopMediaPickerViewsPermissionTest,
       PermissionButtonKeepsNormalPickerZOrder) {
  views::Widget* const widget = GetPickerDialogView()->GetWidget();
  ASSERT_EQ(ui::ZOrderLevel::kNormal, widget->GetZOrderLevel());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  test_api_.OnPermissionUpdate(false);
  ASSERT_TRUE(test_api_.GetActivePane()->IsPermissionPaneVisible());

  test_api_.GetActivePane()->SimulatePermissionButtonClickForTesting();

  EXPECT_EQ(ui::ZOrderLevel::kNormal, widget->GetZOrderLevel());
}

#endif

class DesktopMediaPickerViewsPerTypeTest
    : public DesktopMediaPickerViewsTestBase,
      public testing::WithParamInterface<DesktopMediaList::Type> {
 public:
  DesktopMediaPickerViewsPerTypeTest()
      : source_id_type_(AsDesktopMediaIdType(type())) {}
  ~DesktopMediaPickerViewsPerTypeTest() override = default;

  void SetUp() override {
    // We must first call the base class SetUp, as if we skip without doing so,
    // then teardown will fail.
    DesktopMediaPickerViewsTestBase::SetUp();

    if (!std::ranges::contains(source_types(), type())) {
      GTEST_SKIP();
    }

    test_api_.SelectTabForSourceType(type());
  }

  DesktopMediaList::Type type() const { return GetParam(); }
  DesktopMediaID::Type source_id_type() const { return source_id_type_; }

  static std::string GetDescription(
      const testing::TestParamInfo<
          DesktopMediaPickerViewsPerTypeTest::ParamType>& info) {
    return GetTypeAsTestNameString(info.param);
  }

 private:
  const DesktopMediaID::Type source_id_type_;
};

INSTANTIATE_TEST_SUITE_P(,
                         DesktopMediaPickerViewsPerTypeTest,
                         testing::Values(DesktopMediaList::Type::kWebContents,
                                         DesktopMediaList::Type::kWindow,
                                         DesktopMediaList::Type::kScreen),
                         &DesktopMediaPickerViewsPerTypeTest::GetDescription);

// Verifies that a MediaSourceView is selected with mouse left click and
// original selected MediaSourceView gets unselected.
TEST_P(DesktopMediaPickerViewsPerTypeTest, SelectMediaSourceViewOnSingleClick) {
  media_lists_[type()]->AddSourceByFullMediaID(
      DesktopMediaID(source_id_type(), 10));
  media_lists_[type()]->AddSourceByFullMediaID(
      DesktopMediaID(source_id_type(), 20));

  // By default, nothing should be selected.
  EXPECT_FALSE(test_api_.GetSelectedSourceId().has_value());

  test_api_.PressMouseOnSourceAtIndex(0);
  ASSERT_TRUE(test_api_.GetSelectedSourceId().has_value());
  EXPECT_EQ(10, test_api_.GetSelectedSourceId().value());

  test_api_.PressMouseOnSourceAtIndex(1);
  ASSERT_TRUE(test_api_.GetSelectedSourceId().has_value());
  EXPECT_EQ(20, test_api_.GetSelectedSourceId().value());
}

// Verifies that the MediaSourceView is added or removed when |media_list_| is
// updated.
TEST_P(DesktopMediaPickerViewsPerTypeTest, AddAndRemoveMediaSource) {
  // No media source at first.
  EXPECT_FALSE(test_api_.HasSourceAtIndex(0));

  for (int i = 0; i < 3; ++i) {
    media_lists_[type()]->AddSourceByFullMediaID(
        DesktopMediaID(source_id_type(), i));
    EXPECT_TRUE(test_api_.HasSourceAtIndex(i));
  }

  for (int i = 2; i >= 0; --i) {
    media_lists_[type()]->RemoveSource(i);
    EXPECT_FALSE(test_api_.HasSourceAtIndex(i));
  }
}

// Verifies that focusing the MediaSourceView marks it selected and the
// original selected MediaSourceView gets unselected.
TEST_P(DesktopMediaPickerViewsPerTypeTest, FocusMediaSourceViewToSelect) {
  media_lists_[type()]->AddSourceByFullMediaID(
      DesktopMediaID(source_id_type(), 10));
  media_lists_[type()]->AddSourceByFullMediaID(
      DesktopMediaID(source_id_type(), 20));

  test_api_.FocusSourceAtIndex(0);
  ASSERT_TRUE(test_api_.GetSelectedSourceId().has_value());
  EXPECT_EQ(10, test_api_.GetSelectedSourceId().value());

  if (test_api_.AudioSupported(type())) {
    test_api_.FocusAudioShareControl();
    ASSERT_TRUE(test_api_.GetSelectedSourceId().has_value());
    EXPECT_EQ(10, test_api_.GetSelectedSourceId().value());
  }

  test_api_.FocusSourceAtIndex(1);
  ASSERT_TRUE(test_api_.GetSelectedSourceId().has_value());
  EXPECT_EQ(20, test_api_.GetSelectedSourceId().value());
}

TEST_P(DesktopMediaPickerViewsPerTypeTest, OkButtonDisabledWhenNoSelection) {
  media_lists_[type()]->AddSourceByFullMediaID(
      DesktopMediaID(source_id_type(), 111));
  EXPECT_FALSE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));

  test_api_.FocusSourceAtIndex(0);
  EXPECT_TRUE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));

  media_lists_[type()]->RemoveSource(0);
  EXPECT_FALSE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));
}

// Verifies that the controller can successfully clear the selection when asked
// to do so.
TEST_P(DesktopMediaPickerViewsPerTypeTest, ClearSelection) {
  media_lists_[type()]->AddSourceByFullMediaID(
      DesktopMediaID(source_id_type(), 10));
  media_lists_[type()]->AddSourceByFullMediaID(
      DesktopMediaID(source_id_type(), 20));

  // By default, nothing should be selected.
  EXPECT_FALSE(test_api_.GetSelectedSourceId().has_value());

  // Select a Source ID.
  test_api_.PressMouseOnSourceAtIndex(0);
  ASSERT_TRUE(test_api_.GetSelectedSourceId().has_value());
  EXPECT_EQ(10, test_api_.GetSelectedSourceId().value());

  // Clear the selection and assert that nothing is selected.
  test_api_.GetSelectedController()->ClearSelection();
  EXPECT_FALSE(test_api_.GetSelectedSourceId().has_value());
}

class DesktopMediaPickerViewsPerTypeAndAudioTest
    : public DesktopMediaPickerViewsTestBase,
      public testing::WithParamInterface<std::tuple<
          DesktopMediaList::Type,
          /*RequireAudio=*/bool,
          /*SystemAudio=*/bool,
          /*WindowAudioPreference=*/blink::mojom::WindowAudioPreference>> {
 public:
  void SetUp() override {
#if BUILDFLAG(IS_WIN)
    feature_list_.InitAndEnableFeature(media::kApplicationAudioCaptureWin);
#elif BUILDFLAG(IS_MAC)
    feature_list_.InitAndEnableFeature(media::kApplicationAudioCaptureMac);
#endif  // BUILDFLAG(IS_WIN)
    DesktopMediaPickerViewsTestBase::SetUp();
  }

  void MaybeCreatePickerViews() override {
    CreatePickerViews(RequireAudio(), SystemAudio(), WindowAudioPreference());
  }

  DesktopMediaList::Type Type() const { return std::get<0>(GetParam()); }
  bool RequireAudio() const { return std::get<1>(GetParam()); }
  bool SystemAudio() const { return std::get<2>(GetParam()); }
  blink::mojom::WindowAudioPreference WindowAudioPreference() const {
    return std::get<3>(GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    DesktopMediaPickerViewsPerTypeAndAudioTest,
    testing::Combine(
        testing::Values(DesktopMediaList::Type::kWebContents,
                        DesktopMediaList::Type::kWindow,
                        DesktopMediaList::Type::kScreen),
        testing::Bool(),
        testing::Bool(),
        testing::Values(blink::mojom::WindowAudioPreference::kExclude,
                        blink::mojom::WindowAudioPreference::kSystem,
                        blink::mojom::WindowAudioPreference::kWindow)));

TEST_P(DesktopMediaPickerViewsPerTypeAndAudioTest, AcceptSpecific) {
  DesktopMediaID fake_id(AsDesktopMediaIdType(Type()), 333);

  // Audio is enabled by default for tabs
  if (RequireAudio() &&
      AsDesktopMediaIdType(Type()) == DesktopMediaID::TYPE_WEB_CONTENTS) {
    fake_id.audio_share = true;
  } else if (AsDesktopMediaIdType(Type()) == DesktopMediaID::TYPE_WINDOW) {
    // For Window captures, the `window_audio_type` will be set based on
    // platform support.
    fake_id.window_audio_type = test_api_.GetWindowAudioType();
  }
  media_lists_[Type()]->AddSourceByFullMediaID(fake_id);

  GetPickerDialogView()->AcceptSpecificSource(fake_id);
  EXPECT_EQ(fake_id, WaitForPickerResult());
}

class DesktopMediaPickerViewsSystemAudioTest
    : public DesktopMediaPickerViewsTestBase {
 public:
  void MaybeCreatePickerViews() override {
    // CreatePickerViews() called  directly from tests.
  }
};

TEST_F(DesktopMediaPickerViewsSystemAudioTest,
       SystemAudioCheckboxVisibleIfExcludeSystemAudioNotSpecified) {
  CreatePickerViews(/*request_audio=*/true, /*exclude_system_audio=*/false,
                    blink::mojom::WindowAudioPreference::kSystem);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);

  // System audio checkbox shown to the user iff the platform supports it.
  EXPECT_EQ(DesktopMediaPickerController::IsSystemAudioCaptureSupported(
                DesktopMediaPicker::Params::RequestSource::kGetDisplayMedia),
            test_api_.HasAudioShareControl());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);

  // System audio checkbox shown to the user iff the platform supports it.
  EXPECT_EQ(DesktopMediaPickerController::IsSystemAudioCaptureSupported(
                DesktopMediaPicker::Params::RequestSource::kGetDisplayMedia),
            test_api_.HasAudioShareControl());
}

TEST_F(DesktopMediaPickerViewsSystemAudioTest,
       SystemAudioCheckboxInvisibleIfExcludeSystemAudioSpecified) {
  CreatePickerViews(/*request_audio=*/true, /*exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);

  // Main expectation: System audio control not shown to the user, only a hint
  // to select a tab instead.
  EXPECT_FALSE(test_api_.HasAudioShareControl());
  EXPECT_EQ(
      test_api_.GetAudioLabelText(),
      l10n_util::GetStringUTF16(IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB));

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);

  // Main expectation: System audio control not shown to the user, only a hint
  // to select a tab instead.
  EXPECT_FALSE(test_api_.HasAudioShareControl());
  EXPECT_EQ(
      test_api_.GetAudioLabelText(),
      l10n_util::GetStringUTF16(IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB));

  // Secondary expectation: No effect on the tab-audio checkbox.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  EXPECT_TRUE(test_api_.HasAudioShareControl());
}

TEST_F(DesktopMediaPickerViewsSystemAudioTest,
       IfAudioNotRequestedThenExcludeSystemAudioHasNoEffect) {
  CreatePickerViews(/*request_audio=*/false, /*exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);

  // Main expectation: System audio checkbox not shown to the user.
  EXPECT_FALSE(test_api_.HasAudioShareControl());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);

  // Main expectation: System audio checkbox not shown to the user.
  EXPECT_FALSE(test_api_.HasAudioShareControl());

  // Secondary expectation: No effect on the tab-audio checkbox.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  EXPECT_FALSE(test_api_.HasAudioShareControl());  // Not requested.
}

TEST_F(DesktopMediaPickerViewsSystemAudioTest,
       CorrectHintsIfSystemAudioIsExcluded) {
  CreatePickerViews(/*request_audio=*/true, /*exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kSystem);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);

  // Main expectation: System audio checkbox not shown to the user.
  EXPECT_FALSE(test_api_.HasAudioShareControl());

  EXPECT_EQ(test_api_.GetAudioLabelText(),
            l10n_util::GetStringUTF16(
                DesktopMediaPickerController::IsSystemAudioCaptureSupported(
                    DesktopMediaPicker::Params::RequestSource::kGetDisplayMedia)
                    ? IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB_OR_WINDOW
                    : IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB));
}

TEST_F(DesktopMediaPickerViewsSystemAudioTest,
       CorrectHintsIfWindowAudioIsExcluded) {
  CreatePickerViews(/*request_audio=*/true, /*exclude_system_audio=*/false,
                    blink::mojom::WindowAudioPreference::kExclude);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);

  // Main expectation: System audio checkbox not shown to the user.
  EXPECT_FALSE(test_api_.HasAudioShareControl());

  EXPECT_EQ(test_api_.GetAudioLabelText(),
            l10n_util::GetStringUTF16(
                DesktopMediaPickerController::IsSystemAudioCaptureSupported(
                    DesktopMediaPicker::Params::RequestSource::kGetDisplayMedia)
                    ? IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB_OR_SCREEN
                    : IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB));
}

TEST_F(DesktopMediaPickerViewsSystemAudioTest,
       ForceAudioOnHidesAudioControlAndSetsAudioShareWhenSupported) {
  base::ScopedClosureRunner reset_support(base::BindOnce(
      &DesktopMediaPickerController::SetSystemAudioCaptureSupportedForTesting,
      std::nullopt));
  DesktopMediaPickerController::SetSystemAudioCaptureSupportedForTesting(true);

  source_types_ = {DesktopMediaList::Type::kScreen};
  CreatePickerViews(/*request_audio=*/true,
                    /*screen_exclude_system_audio=*/false,
                    blink::mojom::WindowAudioPreference::kExclude,
                    blink::mojom::PreferredDisplaySurface::NO_PREFERENCE,
                    DesktopMediaPicker::Params::RequestSource::kCast,
                    /*audio_selection_preferred=*/false,
                    /*suppress_local_audio_playback=*/false,
                    /*restrict_own_audio=*/false,
                    /*force_audio_on=*/true);

  EXPECT_FALSE(test_api_.HasAudioShareControl());
  EXPECT_TRUE(test_api_.GetAudioLabelText().empty());

  const content::DesktopMediaID kScreenId(content::DesktopMediaID::TYPE_SCREEN,
                                          42);
  media_lists_[DesktopMediaList::Type::kScreen]->AddSourceByFullMediaID(
      kScreenId);
  test_api_.FocusSourceAtIndex(0);
  GetPickerDialogView()->AcceptDialog();

  const PickedIdOrErrorCode result = WaitForPickerResult();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->type, content::DesktopMediaID::TYPE_SCREEN);
  EXPECT_EQ(result->id, 42);
  EXPECT_TRUE(result->audio_share);
}

TEST_F(DesktopMediaPickerViewsSystemAudioTest,
       ForceAudioOnHidesAudioControlAndDisablesAudioWhenUnsupported) {
  base::ScopedClosureRunner reset_support(base::BindOnce(
      &DesktopMediaPickerController::SetSystemAudioCaptureSupportedForTesting,
      std::nullopt));
  DesktopMediaPickerController::SetSystemAudioCaptureSupportedForTesting(false);

  source_types_ = {DesktopMediaList::Type::kScreen};
  CreatePickerViews(/*request_audio=*/true,
                    /*screen_exclude_system_audio=*/false,
                    blink::mojom::WindowAudioPreference::kExclude,
                    blink::mojom::PreferredDisplaySurface::NO_PREFERENCE,
                    DesktopMediaPicker::Params::RequestSource::kCast,
                    /*audio_selection_preferred=*/false,
                    /*suppress_local_audio_playback=*/false,
                    /*restrict_own_audio=*/false,
                    /*force_audio_on=*/true);

  EXPECT_FALSE(test_api_.HasAudioShareControl());
  EXPECT_TRUE(test_api_.GetAudioLabelText().empty());

  const content::DesktopMediaID kScreenId(content::DesktopMediaID::TYPE_SCREEN,
                                          42);
  media_lists_[DesktopMediaList::Type::kScreen]->AddSourceByFullMediaID(
      kScreenId);
  test_api_.FocusSourceAtIndex(0);
  GetPickerDialogView()->AcceptDialog();

  const PickedIdOrErrorCode result = WaitForPickerResult();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->type, content::DesktopMediaID::TYPE_SCREEN);
  EXPECT_EQ(result->id, 42);
  EXPECT_FALSE(result->audio_share);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
// Verifies the conditions that make the media picker audio checkbox enabled for
// each type of pane (Tab, Window, Screen) when application audio capture is
// available/unavailable. Also checks that the checkbox string is correct for
// each type of pane. Application audio capture is currently only supported on
// Windows and macOS.
class DesktopMediaPickerViewsApplicationAudioTest
    : public DesktopMediaPickerViewsTestBase,
      public testing::WithParamInterface<
          std::tuple<blink::mojom::WindowAudioPreference,
                     /*is_application_audio_capture_supported=*/bool,
                     /*request_audio=*/bool,
                     /*screen_exclude_system_audio=*/bool>> {
 public:
  void SetUp() override {
    if (ShouldEnableApplicationAudioCapture()) {
#if BUILDFLAG(IS_WIN)
      feature_list_.InitAndEnableFeature(media::kApplicationAudioCaptureWin);
#elif BUILDFLAG(IS_MAC)
      feature_list_.InitAndEnableFeature(media::kApplicationAudioCaptureMac);
#endif
    } else {
#if BUILDFLAG(IS_WIN)
      feature_list_.InitAndDisableFeature(media::kApplicationAudioCaptureWin);
#elif BUILDFLAG(IS_MAC)
      feature_list_.InitAndDisableFeature(media::kApplicationAudioCaptureMac);
#endif
    }
    DesktopMediaPickerViewsTestBase::SetUp();
  }

  void MaybeCreatePickerViews() override {
    // CreatePickerViews() called  directly from tests.
  }

  blink::mojom::WindowAudioPreference WindowAudioPreference() const {
    return std::get<0>(GetParam());
  }

  bool ShouldEnableApplicationAudioCapture() const {
    return std::get<1>(GetParam());
  }

  bool RequestAudio() const { return std::get<2>(GetParam()); }

  // Returns true if the `systemAudio` parameter passed to getisplayMedia was
  // set to "exclude".
  bool ScreenExcludeSystemAudio() const { return std::get<3>(GetParam()); }

  // Returns true if the screen tab should offer audio sharing.
  bool ShouldOfferScreenAudio() const {
#if BUILDFLAG(IS_MAC)
    // If system audio capture is not supported screen audio is never offered.
    if (!media::IsMacCatapSystemLoopbackCaptureSupported()) {
      return false;
    }
#endif  // BUILDFLAG(IS_MAC)
    return RequestAudio() && !ScreenExcludeSystemAudio();
  }

  // Returns true if the window tab should offer audio sharing.
  bool ShouldOfferWindowAudio() const {
#if BUILDFLAG(IS_MAC)
    // If system audio capture is not supported window audio is never offered.
    if (!media::IsMacCatapSystemLoopbackCaptureSupported()) {
      return false;
    }
#endif  // BUILDFLAG(IS_MAC)
    return RequestAudio() && WindowAudioPreference() !=
                                 blink::mojom::WindowAudioPreference::kExclude;
  }

  // Returns the expected label for the screen pane's audio toggle of the
  // getDisplayMedia picker UI.
  std::u16string GetExpectedScreenAudioLabel() const {
    if (!RequestAudio()) {
      return std::u16string();
    }

    if (ShouldOfferScreenAudio()) {
      return l10n_util::GetStringUTF16(
          IDS_DESKTOP_MEDIA_PICKER_ALSO_SHARE_SYSTEM_AUDIO);
    }

    if (ShouldOfferWindowAudio()) {
      return l10n_util::GetStringUTF16(
          IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB_OR_WINDOW);
    }

    return l10n_util::GetStringUTF16(
        IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB);
  }

  // Returns the expected label for the window pane's audio toggle of the
  // getDisplayMedia picker UI.
  std::u16string GetExpectedWindowAudioLabel() const {
    if (!RequestAudio()) {
      return std::u16string();
    }

    if (ShouldOfferWindowAudio()) {
      if (WindowAudioPreference() ==
              blink::mojom::WindowAudioPreference::kWindow &&
          media::IsApplicationLoopbackCaptureSupported()) {
        return l10n_util::GetStringUTF16(
            IDS_DESKTOP_MEDIA_PICKER_ALSO_SHARE_APPLICATION_AUDIO);
      }

      return l10n_util::GetStringUTF16(
          IDS_DESKTOP_MEDIA_PICKER_ALSO_SHARE_SYSTEM_AUDIO);
    }

    if (ShouldOfferScreenAudio()) {
      return l10n_util::GetStringUTF16(
          IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB_OR_SCREEN);
    }

    return l10n_util::GetStringUTF16(
        IDS_DESKTOP_MEDIA_PICKER_AUDIO_SHARE_HINT_TAB);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    DesktopMediaPickerViewsApplicationAudioTest,
    testing::Combine(
        testing::Values(blink::mojom::WindowAudioPreference::kExclude,
                        blink::mojom::WindowAudioPreference::kSystem,
                        blink::mojom::WindowAudioPreference::kWindow),
        testing::Bool(),
        testing::Bool(),
        testing::Bool()));

TEST_P(DesktopMediaPickerViewsApplicationAudioTest, AudioCheckbox) {
  CreatePickerViews(RequestAudio(), ScreenExcludeSystemAudio(),
                    WindowAudioPreference());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  EXPECT_EQ(test_api_.HasAudioShareControl(), ShouldOfferScreenAudio());
  EXPECT_EQ(test_api_.IsScreenAudioOffered(), ShouldOfferScreenAudio());
  if (ShouldOfferScreenAudio()) {
    EXPECT_FALSE(test_api_.IsAudioSharingApprovedByUser());
  }
  EXPECT_EQ(test_api_.GetAudioLabelText(), GetExpectedScreenAudioLabel());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  EXPECT_EQ(test_api_.HasAudioShareControl(), ShouldOfferWindowAudio());
  EXPECT_EQ(test_api_.IsWindowAudioOffered(), ShouldOfferWindowAudio());
  // By default, the audio sharing toggle is unchecked for window capture.
  if (ShouldOfferWindowAudio()) {
    EXPECT_FALSE(test_api_.IsAudioSharingApprovedByUser());
  }
  EXPECT_EQ(test_api_.GetAudioLabelText(), GetExpectedWindowAudioLabel());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  EXPECT_EQ(test_api_.HasAudioShareControl(), RequestAudio());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

// Creates a single pane DesktopMediaPickerImpl that only has a tab list.
class DesktopMediaPickerViewsSingleTabPaneTest
    : public DesktopMediaPickerViewsTestBase {
 public:
  DesktopMediaPickerViewsSingleTabPaneTest()
      : DesktopMediaPickerViewsTestBase(
            {DesktopMediaList::Type::kWebContents}) {}
  ~DesktopMediaPickerViewsSingleTabPaneTest() override = default;

 protected:
  void AddTabSource() {
    media_lists_[DesktopMediaList::Type::kWebContents]->AddSourceByFullMediaID(
        DesktopMediaID(DesktopMediaID::TYPE_WEB_CONTENTS, 0));
  }
};

// Validates that the tab list's preferred size is not zero.
// (https://crbug.com/41460157).
TEST_F(DesktopMediaPickerViewsSingleTabPaneTest, TabListPreferredSizeNotZero) {
  EXPECT_GT(test_api_.GetSelectedListView()->height(), 0);
}

// Validates that the tab list has a fixed height (https://crbug.com/41478575).
TEST_F(DesktopMediaPickerViewsSingleTabPaneTest, TabListHasFixedHeight) {
  auto GetDialogHeight = [&]() {
    return GetPickerDialogView()->GetPreferredSize().height();
  };

  int initial_size = GetDialogHeight();

  // The dialog's height should not change when going from zero sources to nine
  // sources.
  for (int i = 0; i < 9; i++) {
    AddTabSource();
  }
  EXPECT_EQ(GetDialogHeight(), initial_size);

  // The dialog's height should be fixed and equal to the equivalent of ten
  // rows, thus it should not change when going from nine to eleven either.
  AddTabSource();
  EXPECT_EQ(GetDialogHeight(), initial_size);
  AddTabSource();
  EXPECT_EQ(GetDialogHeight(), initial_size);

  // And then it shouldn't change when going to a larger number of sources.
  for (int i = 0; i < 50; i++) {
    AddTabSource();
  }
  EXPECT_EQ(GetDialogHeight(), initial_size);

  // And then it shouldn't change when going from a large number of sources (in
  // this case 61) to a larger number, because the ScrollView should scroll
  // large numbers of sources.
  for (int i = 0; i < 50; i++) {
    AddTabSource();
  }
  EXPECT_EQ(GetDialogHeight(), initial_size);
}

// Regression test for https://crbug.com/40668785.
TEST_F(DesktopMediaPickerViewsSingleTabPaneTest,
       CannotAcceptTabWithoutSelection) {
  AddTabSource();
  AddTabSource();
  AddTabSource();

  test_api_.FocusSourceAtIndex(0, false);
  EXPECT_EQ(std::nullopt, test_api_.GetSelectedSourceId());
  EXPECT_FALSE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));

  // Send the tab list a Return key press, to make sure it doesn't try to accept
  // with no selected source. If the fix to https://crbug.com/40668785
  // regresses, this test will crash here.
  test_api_.PressKeyOnSourceAtIndex(
      0, ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_RETURN, 0));
}

// Tests accessible properties of DesktopMediaListView and
// DesktopMediaSourceView.
TEST_F(DesktopMediaPickerViewsSingleTabPaneTest, AccessibleProperties) {
  ui::AXNodeData data;
  DesktopMediaSourceViewStyle style = DesktopMediaSourceViewStyle(
      /*columns=*/2,
      /*item_size=*/gfx::Size(266, 224),
      /*icon_rect=*/gfx::Rect(),
      /*label_rect=*/gfx::Rect(8, 196, 250, 36),
      /*text_alignment=*/gfx::HorizontalAlignment::ALIGN_CENTER,
      /*image_rect=*/gfx::Rect(8, 8, 250, 180));

  // DesktopMediaListView accessible properties test.

  std::u16string sample_accessible_name = u"Sample accessible name";
  auto list_view = std::make_unique<DesktopMediaListView>(
      test_api_.GetSelectedController(), style, style, sample_accessible_name);

  list_view->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kGroup);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            sample_accessible_name);
  EXPECT_EQ(list_view->GetViewAccessibility().GetCachedName(),
            sample_accessible_name);

  // DesktopMediaSourceView accessible properties test.
  const content::DesktopMediaID media_id(content::DesktopMediaID::TYPE_SCREEN,
                                         content::DesktopMediaID::kFakeId);
  auto source_view = std::make_unique<DesktopMediaSourceView>(list_view.get(),
                                                              media_id, style);
  data = ui::AXNodeData();

  ASSERT_TRUE(source_view);
  source_view->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kButton);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            l10n_util::GetStringUTF16(
                IDS_DESKTOP_MEDIA_SOURCE_EMPTY_ACCESSIBLE_NAME));
  EXPECT_EQ(source_view->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(
                IDS_DESKTOP_MEDIA_SOURCE_EMPTY_ACCESSIBLE_NAME));

  source_view->SetName(sample_accessible_name);

  data = ui::AXNodeData();
  source_view->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            sample_accessible_name);
  EXPECT_EQ(source_view->GetViewAccessibility().GetCachedName(),
            sample_accessible_name);

  // DesktopMediaDelegatedSourceListView accessible properties test.
  auto view = std::make_unique<DesktopMediaDelegatedSourceListView>(
      test_api_.GetSelectedController()->GetWeakPtr(), sample_accessible_name,
      DesktopMediaList::Type::kScreen);

  data = ui::AXNodeData();
  view->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kGroup);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            sample_accessible_name);
}

class DesktopMediaPickerPreferredDisplaySurfaceTest
    : public DesktopMediaPickerViewsTestBase,
      public testing::WithParamInterface<
          blink::mojom::PreferredDisplaySurface> {
 public:
  void MaybeCreatePickerViews() override {
    CreatePickerViews(/*request_audio=*/true,
                      /*screen_exclude_system_audio=*/false,
                      blink::mojom::WindowAudioPreference::kExclude,
                      PreferredDisplaySurface());
  }

  blink::mojom::PreferredDisplaySurface PreferredDisplaySurface() const {
    return GetParam();
  }
};

INSTANTIATE_TEST_SUITE_P(
    ,
    DesktopMediaPickerPreferredDisplaySurfaceTest,
    testing::Values(blink::mojom::PreferredDisplaySurface::NO_PREFERENCE,
                    blink::mojom::PreferredDisplaySurface::MONITOR,
                    blink::mojom::PreferredDisplaySurface::WINDOW,
                    blink::mojom::PreferredDisplaySurface::BROWSER));

TEST_P(DesktopMediaPickerPreferredDisplaySurfaceTest,
       SelectedTabMatchesPreferredDisplaySurface) {
  switch (PreferredDisplaySurface()) {
    case blink::mojom::PreferredDisplaySurface::NO_PREFERENCE:
      EXPECT_EQ(test_api_.GetSelectedSourceListType(),
                DesktopMediaList::Type::kWebContents);
      break;
    case blink::mojom::PreferredDisplaySurface::MONITOR:
      EXPECT_EQ(test_api_.GetSelectedSourceListType(),
                DesktopMediaList::Type::kScreen);
      break;
    case blink::mojom::PreferredDisplaySurface::WINDOW:
      EXPECT_EQ(test_api_.GetSelectedSourceListType(),
                DesktopMediaList::Type::kWindow);
      break;
    case blink::mojom::PreferredDisplaySurface::BROWSER:
      EXPECT_EQ(test_api_.GetSelectedSourceListType(),
                DesktopMediaList::Type::kWebContents);
      break;
  }
}

class DesktopMediaPickerCustomOrderTest
    : public DesktopMediaPickerViewsTestBase {
 public:
  DesktopMediaPickerCustomOrderTest()
      : DesktopMediaPickerViewsTestBase(
            {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow,
             DesktopMediaList::Type::kWebContents}) {}
  ~DesktopMediaPickerCustomOrderTest() override = default;
};

TEST_F(DesktopMediaPickerCustomOrderTest, RespectsCustomSourceListOrder) {
  EXPECT_EQ(test_api_.GetSelectedSourceListType(),
            DesktopMediaList::Type::kScreen);
}

class DesktopMediaPickerDoubleClickTest
    : public DesktopMediaPickerViewsTestBase,
      public testing::WithParamInterface<
          std::pair<DesktopMediaList::Type, DesktopMediaID::Type>> {};

INSTANTIATE_TEST_SUITE_P(
    ,
    DesktopMediaPickerDoubleClickTest,
    testing::Values(std::make_pair(DesktopMediaList::Type::kWindow,
                                   DesktopMediaID::TYPE_WINDOW),
                    std::make_pair(DesktopMediaList::Type::kScreen,
                                   DesktopMediaID::TYPE_SCREEN),
                    std::make_pair(DesktopMediaList::Type::kWebContents,
                                   DesktopMediaID::TYPE_WEB_CONTENTS)));

// Regression test for https://crbug.com/40052774 and https://crbug.com/40053331
TEST_P(DesktopMediaPickerDoubleClickTest, DoneCallbackNotCalledOnDoubleClick) {
  const DesktopMediaList::Type media_list_type = std::get<0>(GetParam());
  const DesktopMediaID::Type media_type = std::get<1>(GetParam());

  const DesktopMediaID kFakeId(media_type, 222);

  media_lists_[media_list_type]->AddSourceByFullMediaID(kFakeId);
  test_api_.SelectTabForSourceType(media_list_type);
  test_api_.PressMouseOnSourceAtIndex(0, true);

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop_.QuitClosure());
  run_loop_.Run();

  EXPECT_FALSE(has_picker_result());
}

// This class expects tests to directly call first SetSourceTypes() and then
// CreatePickerViews().
class DelegatedSourceListTest : public DesktopMediaPickerViewsTestBase {
 public:
  DelegatedSourceListTest() : DesktopMediaPickerViewsTestBase({}) {}
  ~DelegatedSourceListTest() override = default;

  void MaybeCreatePickerViews() override {}

  void SetSourceTypes(
      const std::vector<DesktopMediaList::Type>& source_types,
      const std::vector<DesktopMediaList::Type>& delegated_source_types) {
    source_types_ = source_types;
    delegated_source_types_ = delegated_source_types;
    ASSERT_FALSE(
        std::ranges::any_of(source_types_, [this](DesktopMediaList::Type type) {
          return std::ranges::contains(delegated_source_types_, type);
        }));
  }
};

#if !BUILDFLAG(IS_MAC)
// Covers the legacy preview-and-confirm mode when the
// kDesktopMediaPickerPortalButton kill switch is disabled.
class DelegatedSourceListLegacyTest : public DelegatedSourceListTest {
 public:
  DelegatedSourceListLegacyTest() {
    feature_list_.InitAndDisableFeature(kDesktopMediaPickerPortalButton);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};
#endif

// Ensures that Focus/Hide View events get plumbed correctly to the source lists
// upon the view being selected or not.
TEST_F(DelegatedSourceListTest, EnsureFocus) {
  SetSourceTypes(
      {DesktopMediaList::Type::kWebContents},
      {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  EXPECT_FALSE(media_lists_[DesktopMediaList::Type::kScreen]->is_focused());
  EXPECT_FALSE(media_lists_[DesktopMediaList::Type::kWindow]->is_focused());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  EXPECT_TRUE(media_lists_[DesktopMediaList::Type::kScreen]->is_focused());
  EXPECT_FALSE(media_lists_[DesktopMediaList::Type::kWindow]->is_focused());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  EXPECT_FALSE(media_lists_[DesktopMediaList::Type::kScreen]->is_focused());
  EXPECT_TRUE(media_lists_[DesktopMediaList::Type::kWindow]->is_focused());
}

#if BUILDFLAG(IS_MAC)

// Ensures that the first (only) source from a delegated source list is
// selected.
TEST_F(DelegatedSourceListTest, TestSelection) {
  SetSourceTypes(
      {DesktopMediaList::Type::kWebContents},
      {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  // Add the one entry that is expected for a delegated source list and switch
  // to it. Note that since this is a delegated source, we must select its pane
  // before the observer will be set for adding items to the list.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  media_lists_[DesktopMediaList::Type::kScreen]->AddSourceByFullMediaID(
      DesktopMediaID(AsDesktopMediaIdType(DesktopMediaList::Type::kScreen),
                     10));

  // On MacOS, the added source is automatically selected.
  ASSERT_TRUE(test_api_.GetSelectedSourceId().has_value());
  EXPECT_EQ(10, test_api_.GetSelectedSourceId().value());
}

#else

// Ensures that the first (only) source from a delegated source list is selected
// after being notified that it has made a selection.
TEST_F(DelegatedSourceListLegacyTest, TestSelection) {
  SetSourceTypes(
      {DesktopMediaList::Type::kWebContents},
      {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  // Add the one entry that is expected for a delegated source list and switch
  // to it. Note that since this is a delegated source, we must select its pane
  // before the observer will be set for adding items to the list.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  media_lists_[DesktopMediaList::Type::kScreen]->AddSourceByFullMediaID(
      DesktopMediaID(AsDesktopMediaIdType(DesktopMediaList::Type::kScreen),
                     10));
  ASSERT_FALSE(test_api_.GetSelectedSourceId().has_value());

  // Indicate that a selection has been made and ensure that our one source is
  // now selected.
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListSelection();

  ASSERT_TRUE(test_api_.GetSelectedSourceId().has_value());
  EXPECT_EQ(10, test_api_.GetSelectedSourceId().value());
}

#endif  // BUILDFLAG(IS_MACOS)

// Creates a single pane picker and verifies that when it gets notified that the
// delegated source list is dismissed that it finishes without a selection.
TEST_F(DelegatedSourceListTest, SinglePaneReject) {
  SetSourceTypes({}, {DesktopMediaList::Type::kScreen});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  test_api_.PressDelegatedButton();
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListDismissed();

  EXPECT_EQ(
      WaitForPickerResult(),
      base::unexpected(MediaStreamRequestResult::PERMISSION_DENIED_BY_USER));
}

// Creates a picker without the default fallback pane and verifies that when it
// gets notified that the delegated source list is dismissed that it finishes
// without a selection.
TEST_F(DelegatedSourceListTest, NoFallbackPaneReject) {
  // kWebContents is the fallback type, so give two types but ensure that it
  // isn't one of them.
  SetSourceTypes(
      {}, {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  test_api_.PressDelegatedButton();
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListDismissed();
  EXPECT_EQ(
      WaitForPickerResult(),
      base::unexpected(MediaStreamRequestResult::PERMISSION_DENIED_BY_USER));
}

#if BUILDFLAG(IS_MAC)
// Creates a picker with the default fallback pane and verifies that when it
// gets notified that the delegated source list is dismissed that it closes the
// picker.
TEST_F(DelegatedSourceListTest, ClosePickerOnSourceListDismissed) {
  // WebContents is the fallback type, so need to have a picker with it and
  // one other type.
  SetSourceTypes({DesktopMediaList::Type::kWebContents},
                 {DesktopMediaList::Type::kScreen});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  // Switch to the screen pane and simulate the user dismissing the native
  // picker.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListDismissed();

  // Dismissing the delegated source list should close the picker
  // without a selection.
  EXPECT_EQ(
      WaitForPickerResult(),
      base::unexpected(MediaStreamRequestResult::PERMISSION_DENIED_BY_USER));
}

// The delegated picker experience on MacOS (using SCContentSharingPicker)
// starts the capture immediately after the user has made their choice, so
// the reselect button is not enabled for any capture type
TEST_F(DelegatedSourceListTest, ReselectButtonAbsent) {
  SetSourceTypes(
      {DesktopMediaList::Type::kWebContents},
      {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  // Ensure that we don't have a reselect button for the non-delegated type.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  EXPECT_EQ(nullptr, test_api_.GetReselectButton());

  // Ensure that we don't have a reselect button for the screen delegated type.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  ASSERT_EQ(nullptr, test_api_.GetReselectButton());

  // Ensure that we don't have a reselect button for window delegated type.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  ASSERT_EQ(nullptr, test_api_.GetReselectButton());
}

#else
// Creates a picker with the default fallback pane and verifies that when it
// gets notified that the delegated source list is dismissed that it switches
// to that pane.
TEST_F(DelegatedSourceListLegacyTest, SwitchToWebContents) {
  // WebContents is the fallback type, so need to have a picker with it and
  // one other type.
  SetSourceTypes({DesktopMediaList::Type::kWebContents},
                 {DesktopMediaList::Type::kScreen});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  // Switch to the screen pane, dismiss it, then validate that we're back on
  // the WebContents pane.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListDismissed();

  EXPECT_EQ(DesktopMediaList::Type::kWebContents,
            test_api_.GetSelectedSourceListType());
}

// Creates a picker with the default fallback pane and verifies that when it
// gets notified that the delegated source list is dismissed that it switches
// to that pane and clears any previous selection.
TEST_F(DelegatedSourceListLegacyTest, EnsureNoWebContentsSelected) {
  // Ensure that we have the (Fallback) WebContents type and a different type
  SetSourceTypes({DesktopMediaList::Type::kWebContents},
                 {DesktopMediaList::Type::kScreen});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);
  const auto web_contents_source_type =
      AsDesktopMediaIdType(DesktopMediaList::Type::kWebContents);

  // Add a couple of tabs
  media_lists_[DesktopMediaList::Type::kWebContents]->AddSourceByFullMediaID(
      DesktopMediaID(web_contents_source_type, 10));
  media_lists_[DesktopMediaList::Type::kWebContents]->AddSourceByFullMediaID(
      DesktopMediaID(web_contents_source_type, 20));

  // Select a tab
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  test_api_.PressMouseOnSourceAtIndex(0);
  ASSERT_TRUE(test_api_.GetSelectedSourceId().has_value());
  EXPECT_EQ(10, test_api_.GetSelectedSourceId().value());

  // Switch to screen and then indicate that we need to switch back because it
  // has been dismissed.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListDismissed();

  // We should be back on the tab pane with no item selected.
  EXPECT_EQ(DesktopMediaList::Type::kWebContents,
            test_api_.GetSelectedSourceListType());
  ASSERT_FALSE(test_api_.GetSelectedSourceId().has_value());
}

// Verify that the reselect button is only present on the delegated source list
// type panes.
TEST_F(DelegatedSourceListLegacyTest, ReselectButtonEnabled) {
  SetSourceTypes(
      {DesktopMediaList::Type::kWebContents},
      {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  // Ensure that we don't have a reselect button for the non-delegated type.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  EXPECT_EQ(nullptr, test_api_.GetReselectButton());

  // Ensure that we do have a reselect button for the screen delegated type, and
  // that it is not enabled by default.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  ASSERT_NE(nullptr, test_api_.GetReselectButton());
  EXPECT_FALSE(test_api_.GetReselectButton()->GetEnabled());

  // Ensure that the reselect button is cleared by switching back to the non
  // delegated type.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWebContents);
  EXPECT_EQ(nullptr, test_api_.GetReselectButton());

  // Ensure that we do have a reselect button for the window delegated type, and
  // that it is not enabled by default.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  ASSERT_NE(nullptr, test_api_.GetReselectButton());
  EXPECT_FALSE(test_api_.GetReselectButton()->GetEnabled());
}

// Verifies that the reselect button is disabled until a selection has been
// made in the delegated source list, and then disables itself again after a
// click.
TEST_F(DelegatedSourceListLegacyTest, ReselectButtonEnabledState) {
  SetSourceTypes(
      {DesktopMediaList::Type::kWebContents},
      {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  // Ensure that we do have a reselect button for the screen delegated type, and
  // that it is not enabled by default.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  ASSERT_NE(nullptr, test_api_.GetReselectButton());
  EXPECT_FALSE(test_api_.GetReselectButton()->GetEnabled());

  // Simulate a selection and verify that the reselect button gets enabled.
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListSelection();
  EXPECT_TRUE(test_api_.GetReselectButton()->GetEnabled());

  // Verify that the other Reselect button remains disabled.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  ASSERT_NE(nullptr, test_api_.GetReselectButton());
  EXPECT_FALSE(test_api_.GetReselectButton()->GetEnabled());

  // Verify that clicking the button causes the button to become disabled.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(test_api_.GetReselectButton()).NotifyClick(event);
  EXPECT_FALSE(test_api_.GetReselectButton()->GetEnabled());

  // Simulate a selection and verify that the reselect button can get re-enabled
  // again.
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListSelection();
  EXPECT_TRUE(test_api_.GetReselectButton()->GetEnabled());
}

// Verifies that clicking the Reselect button will cause the delegated source
// list to be triggered to show again.
TEST_F(DelegatedSourceListLegacyTest, ReselectTriggersShowDelegatedSourceList) {
  SetSourceTypes(
      {DesktopMediaList::Type::kWebContents},
      {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow});
  CreatePickerViews(/*request_audio=*/false,
                    /*screen_exclude_system_audio=*/true,
                    blink::mojom::WindowAudioPreference::kExclude);

  // ClearSourceListSelection should not have been called on either list yet.
  EXPECT_EQ(0, media_lists_[DesktopMediaList::Type::kScreen]
                   ->clear_delegated_source_list_selection_count());
  EXPECT_EQ(0, media_lists_[DesktopMediaList::Type::kWindow]
                   ->clear_delegated_source_list_selection_count());

  // Ensure that we have an enabled source list button.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListSelection();
  ASSERT_NE(nullptr, test_api_.GetReselectButton());
  EXPECT_TRUE(test_api_.GetReselectButton()->GetEnabled());

  // Verify that clicking the button causes the selection to be cleared on the
  // current source list.
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(test_api_.GetReselectButton()).NotifyClick(event);
  EXPECT_EQ(1, media_lists_[DesktopMediaList::Type::kScreen]
                   ->clear_delegated_source_list_selection_count());
  EXPECT_EQ(0, media_lists_[DesktopMediaList::Type::kWindow]
                   ->clear_delegated_source_list_selection_count());
}

// Delegated source lists (such as the xdg-desktop-portal picker for PipeWire
// capture) shown as a button that opens the system picker by default, as on
// macOS.
class DelegatedSourceListButtonTest : public DelegatedSourceListTest {
 public:
  void SetUp() override {
    DelegatedSourceListTest::SetUp();
    SetSourceTypes(
        {DesktopMediaList::Type::kWebContents},
        {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow});
    CreatePickerViews(/*request_audio=*/false,
                      /*screen_exclude_system_audio=*/true,
                      blink::mojom::WindowAudioPreference::kExclude);
  }
};

// Selecting a delegated pane shows a button instead of starting the source
// list, since starting a PipeWire capturer opens the portal.
TEST_F(DelegatedSourceListButtonTest, ButtonStartsSourceList) {
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  EXPECT_EQ(test_api_.GetDelegatedButtonText(),
            l10n_util::GetStringUTF16(
                IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_SCREEN_BUTTON));
  EXPECT_EQ(nullptr, test_api_.GetReselectButton());

  FakeDesktopMediaList* screen_list =
      media_lists_[DesktopMediaList::Type::kScreen];
  EXPECT_FALSE(screen_list->is_updating());
  EXPECT_EQ(0, screen_list->show_delegated_list_count());

  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  EXPECT_EQ(test_api_.GetDelegatedButtonText(),
            l10n_util::GetStringUTF16(
                IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_WINDOW_BUTTON));
  FakeDesktopMediaList* window_list =
      media_lists_[DesktopMediaList::Type::kWindow];
  EXPECT_FALSE(window_list->is_updating());

  test_api_.PressDelegatedButton();
  EXPECT_TRUE(window_list->is_updating());
  EXPECT_EQ(1, window_list->show_delegated_list_count());
  EXPECT_FALSE(screen_list->is_updating());
  EXPECT_FALSE(has_picker_result());
}

// The source that appears once the user has selected it in the portal is
// accepted right away.
TEST_F(DelegatedSourceListButtonTest, SelectionIsAccepted) {
  const DesktopMediaID kScreenId(
      AsDesktopMediaIdType(DesktopMediaList::Type::kScreen), 10);
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  test_api_.PressDelegatedButton();
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListSelection();
  media_lists_[DesktopMediaList::Type::kScreen]->AddSourceByFullMediaID(
      kScreenId);

  EXPECT_EQ(kScreenId, WaitForPickerResult());
}

// Cancelling the portal cancels the request, since the picker was hidden when
// the portal was shown.
TEST_F(DelegatedSourceListButtonTest, DismissRejects) {
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  test_api_.PressDelegatedButton();
  media_lists_[DesktopMediaList::Type::kScreen]
      ->OnDelegatedSourceListDismissed();

  EXPECT_EQ(
      WaitForPickerResult(),
      base::unexpected(MediaStreamRequestResult::PERMISSION_DENIED_BY_USER));
}
#endif  // BUILDFLAG(IS_MAC)
}  // namespace views

#if BUILDFLAG(IS_MAC)
class DelegatedSourceListAudioTest : public views::DelegatedSourceListTest {
 public:
  void SetUp() override {
    DelegatedSourceListTest::SetUp();
    SetSourceTypes(
        {DesktopMediaList::Type::kWebContents},
        {DesktopMediaList::Type::kScreen, DesktopMediaList::Type::kWindow});
    CreatePickerViews(/*request_audio=*/true,
                      /*screen_exclude_system_audio=*/false,
                      blink::mojom::WindowAudioPreference::kSystem);
    if (!media::IsMacCatapSystemLoopbackCaptureSupported()) {
      GTEST_SKIP()
          << "System audio capture is not supported on this macOS version.";
    }
  }

  void SetupAudioSelectionTest(bool audio_selection_preferred,
                               bool enable_feature = true) {
    std::vector<base::test::FeatureRef> enabled_features, disabled_features;
    (enable_feature ? enabled_features : disabled_features)
        .push_back(blink::features::kGetDisplayMediaAudioSelection);
    feature_list_.InitWithFeatures(enabled_features, disabled_features);

    CreatePickerViews(
        /*request_audio=*/true, /*screen_exclude_system_audio=*/false,
        blink::mojom::WindowAudioPreference::kSystem,
        blink::mojom::PreferredDisplaySurface::NO_PREFERENCE,
        DesktopMediaPicker::Params::RequestSource::kGetDisplayMedia,
        audio_selection_preferred);
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(DelegatedSourceListAudioTest, AudioLabelsWithFeatureDisabled) {
  SetupAudioSelectionTest(/*audio_selection_preferred=*/false,
                          /*enable_feature=*/false);

  // Screen delegated button text when feature is disabled
  if (test_api_.AudioSupported(DesktopMediaList::Type::kScreen)) {
    test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
    EXPECT_FALSE(test_api_.IsAudioSharingApprovedByUser());
    EXPECT_EQ(
        test_api_.GetDelegatedButtonText(),
        l10n_util::GetStringUTF16(
            IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_SCREEN_BUTTON));

    test_api_.SetAudioSharingApprovedByUser(true);
    EXPECT_TRUE(test_api_.IsAudioSharingApprovedByUser());
    // Since the feature is disabled, the button label is not updated
    // dynamically.
    EXPECT_EQ(
        test_api_.GetDelegatedButtonText(),
        l10n_util::GetStringUTF16(
            IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_SCREEN_BUTTON));
  }

  // Window delegated button text when feature is disabled
  if (test_api_.AudioSupported(DesktopMediaList::Type::kWindow)) {
    test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
    EXPECT_FALSE(test_api_.IsAudioSharingApprovedByUser());
    EXPECT_EQ(
        test_api_.GetDelegatedButtonText(),
        l10n_util::GetStringUTF16(
            IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_WINDOW_BUTTON));

    test_api_.SetAudioSharingApprovedByUser(true);
    EXPECT_TRUE(test_api_.IsAudioSharingApprovedByUser());
    // Since the feature is disabled, the button label is not updated
    // dynamically.
    EXPECT_EQ(
        test_api_.GetDelegatedButtonText(),
        l10n_util::GetStringUTF16(
            IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_WINDOW_BUTTON));
  }
}

TEST_F(DelegatedSourceListAudioTest, AudioSelectionPreferredDynamicButtonText) {
  SetupAudioSelectionTest(/*audio_selection_preferred=*/true);

  // Switch to Screen. By default, with audio_selection_preferred, the audio
  // toggle is check-enabled.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  EXPECT_TRUE(test_api_.IsAudioSharingApprovedByUser());
  EXPECT_EQ(
      test_api_.GetDelegatedButtonText(),
      l10n_util::GetStringUTF16(
          IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_SCREEN_BUTTON_WITH_AUDIO));

  // Disable audio sharing. The button text should change to "Choose a screen".
  test_api_.SetAudioSharingApprovedByUser(false);
  EXPECT_FALSE(test_api_.IsAudioSharingApprovedByUser());
  EXPECT_EQ(test_api_.GetDelegatedButtonText(),
            l10n_util::GetStringUTF16(
                IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_SCREEN_BUTTON));

  // Switch to Window. By default, the audio toggle is also check-enabled.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kWindow);
  EXPECT_TRUE(test_api_.IsAudioSharingApprovedByUser());
  EXPECT_EQ(
      test_api_.GetDelegatedButtonText(),
      l10n_util::GetStringUTF16(
          IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_WINDOW_BUTTON_WITH_AUDIO));

  // Disable audio sharing. The button text should change to "Choose a window".
  test_api_.SetAudioSharingApprovedByUser(false);
  EXPECT_FALSE(test_api_.IsAudioSharingApprovedByUser());
  EXPECT_EQ(test_api_.GetDelegatedButtonText(),
            l10n_util::GetStringUTF16(
                IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_WINDOW_BUTTON));
}

TEST_F(DelegatedSourceListAudioTest, NoAudioSelectionDynamicButtonText) {
  SetupAudioSelectionTest(/*audio_selection_preferred=*/false);

  // Switch to Screen. With audio_selection_preferred=false, the audio toggle is
  // OFF by default.
  test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);
  EXPECT_FALSE(test_api_.IsAudioSharingApprovedByUser());
  EXPECT_EQ(test_api_.GetDelegatedButtonText(),
            l10n_util::GetStringUTF16(
                IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_SCREEN_BUTTON));

  // Enable audio sharing. The button text should change to "Choose a screen
  // with audio".
  test_api_.SetAudioSharingApprovedByUser(true);
  EXPECT_TRUE(test_api_.IsAudioSharingApprovedByUser());
  EXPECT_EQ(
      test_api_.GetDelegatedButtonText(),
      l10n_util::GetStringUTF16(
          IDS_DESKTOP_MEDIA_PICKER_DELEGATED_SOURCE_LIST_SCREEN_BUTTON_WITH_AUDIO));
}

class DesktopMediaPickerAudioPermissionTest
    : public views::DesktopMediaPickerViewsTestBase {
 public:
  DesktopMediaPickerAudioPermissionTest()
      : DesktopMediaPickerViewsTestBase({DesktopMediaList::Type::kScreen}) {}
  ~DesktopMediaPickerAudioPermissionTest() override = default;

  void SetUp() override {
    DesktopMediaPickerViewsTestBase::SetUp();
    if (!media::IsMacCatapSystemLoopbackCaptureSupported()) {
      GTEST_SKIP() << "AudioCapturePermissionChecker only created if Catap "
                      "loopback capture is supported.";
    }

    fake_audio_permission_checker_ = last_created_fake_checker_;

    test_api_.SelectTabForSourceType(DesktopMediaList::Type::kScreen);

    pane_ = test_api_.GetActivePane();
    ASSERT_TRUE(pane_);
  }

  void TearDown() override {
    fake_audio_permission_checker_ = nullptr;
    pane_ = nullptr;
    DesktopMediaPickerViewsTestBase::TearDown();
  }

  void AudioSharingApprovedByUserUpdate() {
    GetPickerDialogView()->OnAudioSharingApprovedByUserUpdate();
  }

  void TriggerOnAudioPermissionUpdate() {
    GetPickerDialogView()->OnAudioPermissionUpdate();
  }

 protected:
  raw_ptr<DesktopMediaPaneView> pane_ = nullptr;
  raw_ptr<views::FakeAudioCapturePermissionChecker, DanglingUntriaged>
      fake_audio_permission_checker_ = nullptr;
};

TEST_F(DesktopMediaPickerAudioPermissionTest,
       OnTriggerUnknownPermissionAndAudioApproved) {
  fake_audio_permission_checker_->SetState(
      AudioCapturePermissionChecker::State::kUnknown);
  pane_->SetAudioSharingApprovedByUser(true);  // Ensure audio is approved

  // Call the method under test.
  AudioSharingApprovedByUserUpdate();

  EXPECT_TRUE(fake_audio_permission_checker_->run_check_called());
  EXPECT_FALSE(pane_->IsAudioWarningVisible());
}

TEST_F(DesktopMediaPickerAudioPermissionTest,
       OnTriggerDeniedPermissionAndAudioApproved) {
  fake_audio_permission_checker_->SetState(
      AudioCapturePermissionChecker::State::kDenied);
  pane_->SetAudioSharingApprovedByUser(true);  // Ensure audio is approved

  // Call the method under test.
  AudioSharingApprovedByUserUpdate();

  EXPECT_FALSE(fake_audio_permission_checker_->run_check_called());
  EXPECT_TRUE(pane_->IsAudioWarningVisible());
}

TEST_F(DesktopMediaPickerAudioPermissionTest,
       OnTriggerGrantedPermissionAndAudioApproved) {
  fake_audio_permission_checker_->SetState(
      AudioCapturePermissionChecker::State::kGranted);
  pane_->SetAudioSharingApprovedByUser(true);

  // Call the method under test.
  AudioSharingApprovedByUserUpdate();

  EXPECT_FALSE(fake_audio_permission_checker_->run_check_called());
  EXPECT_FALSE(pane_->IsAudioWarningVisible());
}

TEST_F(DesktopMediaPickerAudioPermissionTest,
       OnTriggerDeniedPermissionAndAudioNotApproved) {
  fake_audio_permission_checker_->SetState(
      AudioCapturePermissionChecker::State::kDenied);
  pane_->SetAudioSharingApprovedByUser(false);

  // Call the method under test.
  AudioSharingApprovedByUserUpdate();

  EXPECT_FALSE(fake_audio_permission_checker_->run_check_called());
  EXPECT_FALSE(pane_->IsAudioWarningVisible());
}

TEST_F(DesktopMediaPickerAudioPermissionTest,
       OnUpdateGrantedPermissionAndAudioApproved) {
  fake_audio_permission_checker_->SetState(
      AudioCapturePermissionChecker::State::kGranted);
  pane_->SetAudioSharingApprovedByUser(true);

  // Call the method under test.
  TriggerOnAudioPermissionUpdate();

  EXPECT_FALSE(pane_->IsAudioWarningVisible());
}

TEST_F(DesktopMediaPickerAudioPermissionTest,
       OnUpdateDeniedPermissionAndAudioApproved) {
  fake_audio_permission_checker_->SetState(
      AudioCapturePermissionChecker::State::kDenied);
  pane_->SetAudioSharingApprovedByUser(true);

  // Call the method under test.
  TriggerOnAudioPermissionUpdate();

  EXPECT_TRUE(pane_->IsAudioWarningVisible());
}

TEST_F(DesktopMediaPickerAudioPermissionTest,
       OnUpdateDeniedPermissionAndAudioNotApproved) {
  fake_audio_permission_checker_->SetState(
      AudioCapturePermissionChecker::State::kDenied);
  pane_->SetAudioSharingApprovedByUser(false);

  // Call the method under test.
  TriggerOnAudioPermissionUpdate();

  EXPECT_FALSE(pane_->IsAudioWarningVisible());
}

class DesktopMediaPickerForceAudioOnPermissionTest
    : public DesktopMediaPickerAudioPermissionTest {
 public:
  void MaybeCreatePickerViews() override {
    CreatePickerViews(/*request_audio=*/true,
                      /*screen_exclude_system_audio=*/false,
                      blink::mojom::WindowAudioPreference::kExclude,
                      blink::mojom::PreferredDisplaySurface::NO_PREFERENCE,
                      DesktopMediaPicker::Params::RequestSource::kCast,
                      /*audio_selection_preferred=*/false,
                      /*suppress_local_audio_playback=*/false,
                      /*restrict_own_audio=*/false,
                      /*force_audio_on=*/true);
  }
};

TEST_F(DesktopMediaPickerForceAudioOnPermissionTest,
       RunsAudioPermissionCheckWithoutAudioToggle) {
  EXPECT_FALSE(test_api_.HasAudioShareControl());
  EXPECT_EQ(pane_->GetAudioToggleButtonForTesting(), nullptr);
  EXPECT_TRUE(fake_audio_permission_checker_->run_check_called());
  EXPECT_FALSE(pane_->IsAudioWarningVisible());
}

TEST_F(DesktopMediaPickerForceAudioOnPermissionTest,
       ShowsAndDismissesAudioWarningWhenPermissionDenied) {
  fake_audio_permission_checker_->SetState(
      AudioCapturePermissionChecker::State::kDenied);

  TriggerOnAudioPermissionUpdate();
  EXPECT_TRUE(pane_->IsAudioWarningVisible());

  pane_->CancelAudioSharingForTesting();
  EXPECT_FALSE(pane_->IsAudioWarningVisible());

  // Subsequent permission updates must not re-show a dismissed warning.
  TriggerOnAudioPermissionUpdate();
  EXPECT_FALSE(pane_->IsAudioWarningVisible());
}

TEST_F(DesktopMediaPickerForceAudioOnPermissionTest,
       HidesAudioWarningWhenPermissionGranted) {
  fake_audio_permission_checker_->SetState(
      AudioCapturePermissionChecker::State::kGranted);

  TriggerOnAudioPermissionUpdate();
  EXPECT_FALSE(pane_->IsAudioWarningVisible());
}

class DesktopMediaPickerForceAudioOnUnsupportedAudioPermissionTest
    : public DesktopMediaPickerAudioPermissionTest {
 public:
  void MaybeCreatePickerViews() override {
    DesktopMediaPickerController::SetSystemAudioCaptureSupportedForTesting(
        false);
    CreatePickerViews(/*request_audio=*/true,
                      /*screen_exclude_system_audio=*/false,
                      blink::mojom::WindowAudioPreference::kExclude,
                      blink::mojom::PreferredDisplaySurface::NO_PREFERENCE,
                      DesktopMediaPicker::Params::RequestSource::kCast,
                      /*audio_selection_preferred=*/false,
                      /*suppress_local_audio_playback=*/false,
                      /*restrict_own_audio=*/false,
                      /*force_audio_on=*/true);
  }

  void TearDown() override {
    DesktopMediaPickerAudioPermissionTest::TearDown();
    DesktopMediaPickerController::SetSystemAudioCaptureSupportedForTesting(
        std::nullopt);
  }
};

TEST_F(DesktopMediaPickerForceAudioOnUnsupportedAudioPermissionTest,
       SkipsAudioPermissionCheckWhenSystemAudioUnsupported) {
  EXPECT_FALSE(fake_audio_permission_checker_->run_check_called());

  fake_audio_permission_checker_->SetState(
      AudioCapturePermissionChecker::State::kDenied);
  TriggerOnAudioPermissionUpdate();
  EXPECT_FALSE(pane_->IsAudioWarningVisible());
}

#endif  // BUILDFLAG(IS_MAC)
