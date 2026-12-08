// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_one_origin_view.h"

#include <array>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "base/containers/to_vector.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_base_view.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_style.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/features.h"
#include "components/permissions/permission_decision.h"
#include "components/permissions/permission_prompt_decision.h"
#include "components/permissions/permission_request_data.h"
#include "components/permissions/permission_request_enums.h"
#include "components/permissions/permission_util.h"
#include "components/permissions/request_type.h"
#include "components/permissions/resolvers/geolocation_permission_resolver.h"
#include "components/permissions/resolvers/permission_prompt_options.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_variant.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/range/range.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/controls/theme_tracking_image_view.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_client_view.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "base/test/test_future.h"
#include "components/media_effects/test/fake_audio_service.h"
#include "components/media_effects/test/fake_video_capture_service.h"
#include "components/media_effects/test/scoped_media_device_info.h"
#endif

using PermissionPromptBubbleOneOriginViewTest = ChromeViewsTestBase;

namespace {

class TestDelegate : public permissions::PermissionPrompt::Delegate {
 public:
  TestDelegate(
      const GURL& origin,
      const std::vector<permissions::RequestType> request_types,
      const std::vector<std::string> requested_audio_capture_device_ids,
      const std::vector<std::string> requested_video_capture_device_ids) {
    requests_ = base::ToVector(
        request_types,
        [&](auto& request_type)
            -> std::unique_ptr<permissions::PermissionRequest> {
          return std::make_unique<permissions::MockPermissionRequest>(
              origin, request_type, requested_audio_capture_device_ids,
              requested_video_capture_device_ids);
        });
    InitializeRawRequests();
  }

  explicit TestDelegate(
      const GURL& origin,
      const std::vector<permissions::RequestType> request_types) {
    requests_ = base::ToVector(
        request_types,
        [&](auto& request_type)
            -> std::unique_ptr<permissions::PermissionRequest> {
          return std::make_unique<permissions::MockPermissionRequest>(
              origin, request_type);
        });
    InitializeRawRequests();
  }

  TestDelegate(const GURL& origin,
               permissions::RequestType request_type,
               std::optional<permissions::GeolocationPromptType>
                   geolocation_prompt_type) {
    requests_.push_back(std::make_unique<permissions::MockPermissionRequest>(
        origin, request_type,
        permissions::PermissionRequestGestureType::GESTURE,
        geolocation_prompt_type));
    InitializeRawRequests();
  }

  explicit TestDelegate(
      std::vector<std::unique_ptr<permissions::PermissionRequest>> requests)
      : requests_(std::move(requests)) {
    InitializeRawRequests();
  }

  void InitializeRawRequests() {
    raw_requests_ = base::ToVector(
        requests_,
        [](const auto& request) -> raw_ptr<permissions::PermissionRequest> {
          return request.get();
        });
  }

  const std::vector<std::unique_ptr<permissions::PermissionRequest>>& Requests()
      const override {
    return requests_;
  }

  GURL GetRequestingOrigin() const override {
    return raw_requests_.front()->requesting_origin();
  }

  GURL GetEmbeddingOrigin() const override {
    return GURL("https://embedder.example.com");
  }

  void Accept(const PromptOptions& prompt_options) override {
    last_action_ = permissions::PermissionAction::GRANTED;
    last_prompt_options_ = prompt_options;
  }
  void AcceptThisTime(const PromptOptions& prompt_options) override {
    last_action_ = permissions::PermissionAction::GRANTED_ONCE;
    last_prompt_options_ = prompt_options;
  }
  void Deny(const PromptOptions& prompt_options) override {
    last_action_ = permissions::PermissionAction::DENIED;
    last_prompt_options_ = prompt_options;
  }
  void Dismiss(const PromptOptions& prompt_options) override {
    last_action_ = permissions::PermissionAction::DISMISSED;
    last_prompt_options_ = prompt_options;
  }
  void Ignore(const PromptOptions& prompt_options) override {}
  GeolocationAccuracy GetInitialGeolocationAccuracySelection() const override {
    return initial_geolocation_accuracy_;
  }
  void SetInitialGeolocationAccuracySelection(GeolocationAccuracy accuracy) {
    initial_geolocation_accuracy_ = accuracy;
  }
  std::optional<permissions::GeolocationPromptType> GetGeolocationPromptType()
      const override {
    return std::nullopt;
  }
  const PromptOptions& last_prompt_options() const {
    return last_prompt_options_;
  }
  std::optional<permissions::PermissionAction> last_action() const {
    return last_action_;
  }
  void FinalizeCurrentRequests() override {}
  void OpenHelpCenterLink(const ui::Event& event) override {}
  void PreIgnoreQuietPrompt() override {}
  void SetManageClicked() override {}
  void SetLearnMoreClicked() override {}
  void SetHatsShownCallback(base::OnceCallback<void()> callback) override {}
  void SwitchToLoudPrompt() override {}

  bool WasCurrentRequestAlreadyDisplayed() override { return false; }
  bool ShouldDropCurrentRequestIfCannotShowQuietly() const override {
    return false;
  }
  bool ShouldCurrentRequestUseQuietUI() const override { return false; }
  std::optional<permissions::PermissionUiSelector::QuietUiReason>
  ReasonForUsingQuietUi() const override {
    return std::nullopt;
  }
  void SetDismissOnTabClose() override {}
  void SetPromptShown() override {}
  void SetDecisionTime() override {}
  bool RecreateView() override { return false; }
  const permissions::PermissionPrompt* GetCurrentPrompt() const override {
    return nullptr;
  }

  base::WeakPtr<permissions::PermissionPrompt::Delegate> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }

  content::WebContents* GetAssociatedWebContents() override { return nullptr; }

 private:
  std::vector<std::unique_ptr<permissions::PermissionRequest>> requests_;
  std::vector<raw_ptr<permissions::PermissionRequest>> raw_requests_;
  GeolocationAccuracy initial_geolocation_accuracy_ =
      GeolocationAccuracy::kPrecise;
  PromptOptions last_prompt_options_ = std::monostate();
  std::optional<permissions::PermissionAction> last_action_;
  base::WeakPtrFactory<TestDelegate> weak_factory_{this};
};

std::unique_ptr<PermissionPromptBubbleOneOriginView> CreateBubble(
    TestDelegate* delegate) {
  return std::make_unique<PermissionPromptBubbleOneOriginView>(
      nullptr, delegate->GetWeakPtr(),
      PermissionPromptStyle::kBubbleOnly);
}

}  // namespace

TEST_F(PermissionPromptBubbleOneOriginViewTest,
       AccessibleTitleMentionsOriginAndPermissions) {
  TestDelegate delegate(GURL("https://test.origin"),
                        {permissions::RequestType::kMicStream,
                         permissions::RequestType::kCameraStream});
  auto bubble = CreateBubble(&delegate);

  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "microphone",
                      base::UTF16ToUTF8(bubble->GetAccessibleWindowTitle()));
  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "camera",
                      base::UTF16ToUTF8(bubble->GetAccessibleWindowTitle()));
  // The scheme is not included.
  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "test.origin",
                      base::UTF16ToUTF8(bubble->GetAccessibleWindowTitle()));
}

TEST_F(PermissionPromptBubbleOneOriginViewTest,
       AccessibleTitleDoesNotMentionTooManyPermissions) {
  TestDelegate delegate(GURL(), {permissions::RequestType::kGeolocation,
                                 permissions::RequestType::kNotifications,
                                 permissions::RequestType::kMicStream,
                                 permissions::RequestType::kCameraStream});
  auto bubble = CreateBubble(&delegate);

  const auto title = base::UTF16ToUTF8(bubble->GetAccessibleWindowTitle());
  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "location", title);
  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "notifications", title);
  EXPECT_PRED_FORMAT2(::testing::IsNotSubstring, "microphone", title);
  EXPECT_PRED_FORMAT2(::testing::IsNotSubstring, "camera", title);
}

TEST_F(PermissionPromptBubbleOneOriginViewTest,
       AccessibleTitleFileSchemeMentionsThisFile) {
  TestDelegate delegate(GURL("file:///tmp/index.html"),
                        {permissions::RequestType::kMicStream});
  auto bubble = CreateBubble(&delegate);

  EXPECT_PRED_FORMAT2(::testing::IsSubstring,
                      base::UTF16ToUTF8(l10n_util::GetStringUTF16(
                          IDS_PERMISSIONS_BUBBLE_PROMPT_THIS_FILE)),
                      base::UTF16ToUTF8(bubble->GetAccessibleWindowTitle()));
}

TEST_F(PermissionPromptBubbleOneOriginViewTest,
       AccessibleTitleIncludesOnlyVisiblePermissions) {
  TestDelegate delegate(GURL(), {permissions::RequestType::kMicStream,
                                 permissions::RequestType::kCameraStream,
                                 permissions::RequestType::kCameraPanTiltZoom});
  auto bubble = CreateBubble(&delegate);

  const auto title = base::UTF16ToUTF8(bubble->GetAccessibleWindowTitle());
  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "microphone", title);
  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "move your camera", title);
  EXPECT_PRED_FORMAT2(::testing::IsNotSubstring, "use your camera", title);
}

TEST_F(PermissionPromptBubbleOneOriginViewTest,
       StorageAccessExtraTextWrapsLongOriginWithoutTruncation) {
  constexpr std::u16string_view kRequestingDomain =
      u"accountsgooglecomsecuresigninverificationgatewayportalmailhelps.com";
  constexpr std::u16string_view kTld = u".com";
  TestDelegate delegate(GURL("https://" + base::UTF16ToUTF8(kRequestingDomain)),
                        {permissions::RequestType::kStorageAccess});
  auto bubble = CreateBubble(&delegate);

  const int width = views::LayoutProvider::Get()->GetDistanceMetric(
      views::DISTANCE_BUBBLE_PREFERRED_WIDTH);
  bubble->SetBounds(0, 0, width, bubble->GetHeightForWidth(width));
  views::test::RunScheduledLayout(bubble.get());

  auto* extra_text_label = views::AsViewClass<views::Label>(
      bubble->GetViewByID(permissions::PermissionPromptViewID::
                              VIEW_ID_PERMISSION_PROMPT_EXTRA_TEXT));
  ASSERT_NE(extra_text_label, nullptr);
  ASSERT_GT(extra_text_label->width(), 0);
  EXPECT_TRUE(extra_text_label->GetAllowCharacterBreak());
  extra_text_label->GetHeightForWidth(extra_text_label->width());
  EXPECT_GT(extra_text_label->GetRequiredLines(), 1u);
  EXPECT_FALSE(extra_text_label->IsDisplayTextTruncated());

  const std::u16string_view text = extra_text_label->GetText();
  size_t match_count = 0;
  for (size_t pos = text.find(kRequestingDomain);
       pos != std::u16string_view::npos;
       pos = text.find(kRequestingDomain, pos + kRequestingDomain.size())) {
    ++match_count;
    const size_t tld_start = pos + kRequestingDomain.size() - kTld.size();
    EXPECT_FALSE(
        extra_text_label
            ->GetSubstringBounds(gfx::Range(tld_start, tld_start + kTld.size()))
            .empty());
  }
  EXPECT_GE(match_count, 1u);
}

#if !BUILDFLAG(IS_CHROMEOS)

namespace {

constexpr char kCameraId[] = "camera_id";
constexpr char kCameraName[] = "camera_name";
constexpr char kCameraId2[] = "camera_id_2";
constexpr char kCameraName2[] = "camera_name_2";

constexpr char kMicId[] = "mic_id";
constexpr char kMicName[] = "mic_name";
constexpr char kGroupId[] = "group_id";
constexpr char kMicId2[] = "mic_id_2";
constexpr char kMicName2[] = "mic_name_2";
constexpr char kGroupId2[] = "group_id_2";

}  // namespace

// Takes care of all setup needed to initialize page info permission prompt one
// origin view (e.g. permission prompt delegate, ...), as well as media previews
// (e.g. audio service, video service, ...).
class PermissionPromptBubbleOneOriginViewTestMediaPreview
    : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    anchor_widget_->SetContentsView(std::make_unique<views::View>());
    anchor_widget_->Show();

    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(GURL("http://a.com"));
    native_view_host_ = anchor_widget_->GetContentsView()->AddChildView(
        std::make_unique<views::NativeViewHost>());
    native_view_host_->Attach(web_contents_->GetNativeView());

    base::test::TestFuture<void> mic_infos, camera_infos;
    audio_service_.SetOnRepliedWithInputDeviceDescriptionsCallback(
        mic_infos.GetCallback());
    video_service_.SetOnRepliedWithSourceInfosCallback(
        camera_infos.GetCallback());

    media_device_info_.emplace();

    ASSERT_TRUE(mic_infos.WaitAndClear());
    ASSERT_TRUE(camera_infos.WaitAndClear());
  }

  void InitializePermissionPrompt(
      const std::vector<permissions::RequestType>& request_types,
      const std::vector<std::string>& requested_audio_capture_device_ids =
          {kMicId},
      const std::vector<std::string>& requested_video_capture_device_ids = {
          kCameraId}) {
    test_delegate_.emplace(GURL("https://test.origin"), request_types,
                           requested_audio_capture_device_ids,
                           requested_video_capture_device_ids);
    permission_prompt_ = std::make_unique<PermissionPromptBubbleOneOriginView>(
        web_contents_.get(), test_delegate_->GetWeakPtr(),
        PermissionPromptStyle::kBubbleOnly);
  }

  void TearDown() override {
    permission_prompt_.reset();
    test_delegate_.reset();
    if (native_view_host_) {
      native_view_host_->Detach();
      native_view_host_ = nullptr;
    }
    web_contents_.reset();
    anchor_widget_.reset();
    media_device_info_.reset();
    ChromeViewsTestBase::TearDown();
  }

  std::u16string GetExpectedCameraLabelText(size_t devices) {
    return l10n_util::GetStringFUTF16(
        IDS_MEDIA_CAPTURE_VIDEO_ONLY_PERMISSION_FRAGMENT_WITH_COUNT,
        base::NumberToString16(devices));
  }

  std::u16string GetExpectedPTZCameraLabelText(size_t devices) {
    return l10n_util::GetStringFUTF16(
        IDS_MEDIA_CAPTURE_CAMERA_PAN_TILT_ZOOM_PERMISSION_FRAGMENT_WITH_COUNT,
        base::NumberToString16(devices));
  }

  std::u16string GetExpectedMicLabelText(size_t devices) {
    return l10n_util::GetStringFUTF16(
        IDS_MEDIA_CAPTURE_AUDIO_ONLY_PERMISSION_FRAGMENT_WITH_COUNT,
        base::NumberToString16(devices));
  }

  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<views::Widget> anchor_widget_;
  raw_ptr<views::NativeViewHost> native_view_host_ = nullptr;
  std::unique_ptr<content::WebContents> web_contents_;
  media_effects::ScopedFakeAudioService audio_service_;
  media_effects::ScopedFakeVideoCaptureService video_service_;
  std::optional<media_effects::ScopedMediaDeviceInfo> media_device_info_;

  std::optional<TestDelegate> test_delegate_;
  std::unique_ptr<PermissionPromptBubbleOneOriginView> permission_prompt_;
};

// Verify the device counter as well as the tooltip for the mic permission
// label.
TEST_F(PermissionPromptBubbleOneOriginViewTestMediaPreview,
       MediaPreviewMicOnly) {
  InitializePermissionPrompt({permissions::RequestType::kMicStream});
  ASSERT_TRUE(permission_prompt_->GetMediaPreviewsForTesting());
  ASSERT_FALSE(permission_prompt_->GetCameraPermissionLabelForTesting());
  ASSERT_FALSE(permission_prompt_->GetPtzCameraPermissionLabelForTesting());
  auto mic_label = permission_prompt_->GetMicPermissionLabelForTesting();
  ASSERT_TRUE(mic_label);

  EXPECT_EQ(mic_label->GetText(), GetExpectedMicLabelText(0));
  // TODO(crbug.com/379818902): Fix this test. This is the correct version of
  // `GetTooltipText` to use, however, it would fail if calls that method.
  // EXPECT_EQ(mic_label->GetRenderedTooltipText(gfx::Point()),
  // std::u16string());

  ASSERT_TRUE(
      audio_service_.AddFakeInputDeviceBlocking({kMicName, kMicId, kGroupId}));
  EXPECT_EQ(mic_label->GetText(), GetExpectedMicLabelText(1));
  EXPECT_EQ(mic_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(std::string(kMicName)));

  ASSERT_TRUE(audio_service_.AddFakeInputDeviceBlocking(
      {kMicName2, kMicId2, kGroupId2}));
  EXPECT_EQ(mic_label->GetText(), GetExpectedMicLabelText(2));
  EXPECT_EQ(mic_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(kMicName + std::string("\n") + kMicName2));

  ASSERT_TRUE(audio_service_.RemoveFakeInputDeviceBlocking(kMicId));
  EXPECT_EQ(mic_label->GetText(), GetExpectedMicLabelText(1));
  EXPECT_EQ(mic_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(std::string(kMicName2)));

  permission_prompt_->RunButtonCallback(static_cast<int>(
      PermissionPromptBubbleBaseView::PermissionDialogButton::kAccept));
}

// Verify the device counter as well as the tooltip for the camera permission
// label.
TEST_F(PermissionPromptBubbleOneOriginViewTestMediaPreview,
       MediaPreviewCameraOnly) {
  InitializePermissionPrompt({permissions::RequestType::kCameraStream});
  ASSERT_TRUE(permission_prompt_->GetMediaPreviewsForTesting());
  auto camera_label = permission_prompt_->GetCameraPermissionLabelForTesting();
  ASSERT_TRUE(camera_label);
  ASSERT_FALSE(permission_prompt_->GetPtzCameraPermissionLabelForTesting());
  ASSERT_FALSE(permission_prompt_->GetMicPermissionLabelForTesting());

  EXPECT_EQ(camera_label->GetText(), GetExpectedCameraLabelText(0));
  // TODO(crbug.com/379818902): Fix this test. This is the correct version of
  // `GetTooltipText` to use, however, it would fail if calls that method.
  // EXPECT_EQ(camera_label->GetRenderedTooltipText(gfx::Point()),
  // std::u16string());

  ASSERT_TRUE(video_service_.AddFakeCameraBlocking({kCameraName, kCameraId}));
  EXPECT_EQ(camera_label->GetText(), GetExpectedCameraLabelText(1));
  EXPECT_EQ(camera_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(std::string(kCameraName)));

  ASSERT_TRUE(video_service_.AddFakeCameraBlocking({kCameraName2, kCameraId2}));
  EXPECT_EQ(camera_label->GetText(), GetExpectedCameraLabelText(2));
  EXPECT_EQ(camera_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(kCameraName + std::string("\n") + kCameraName2));

  ASSERT_TRUE(video_service_.RemoveFakeCameraBlocking(kCameraId2));
  EXPECT_EQ(camera_label->GetText(), GetExpectedCameraLabelText(1));
  EXPECT_EQ(camera_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(std::string(kCameraName)));
}

// Verify the device counter as well as the tooltip for the ptz camera
// permission label.
TEST_F(PermissionPromptBubbleOneOriginViewTestMediaPreview,
       MediaPreviewPTZCameraOnly) {
  InitializePermissionPrompt({permissions::RequestType::kCameraPanTiltZoom});
  ASSERT_TRUE(permission_prompt_->GetMediaPreviewsForTesting());
  ASSERT_FALSE(permission_prompt_->GetCameraPermissionLabelForTesting());
  auto ptz_camera_label =
      permission_prompt_->GetPtzCameraPermissionLabelForTesting();
  ASSERT_TRUE(ptz_camera_label);
  ASSERT_FALSE(permission_prompt_->GetMicPermissionLabelForTesting());

  EXPECT_EQ(ptz_camera_label->GetText(), GetExpectedPTZCameraLabelText(0));
  // TODO(crbug.com/379818902): Fix this test. This is the correct version of
  // `GetTooltipText` to use, however, it would fail if calls that method.
  // EXPECT_EQ(ptz_camera_label->GetRenderedTooltipText(gfx::Point()),
  // std::u16string());

  ASSERT_TRUE(video_service_.AddFakeCameraBlocking({kCameraName, kCameraId}));
  EXPECT_EQ(ptz_camera_label->GetText(), GetExpectedPTZCameraLabelText(1));
  EXPECT_EQ(ptz_camera_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(std::string(kCameraName)));

  ASSERT_TRUE(video_service_.AddFakeCameraBlocking({kCameraName2, kCameraId2}));
  EXPECT_EQ(ptz_camera_label->GetText(), GetExpectedPTZCameraLabelText(2));
  EXPECT_EQ(ptz_camera_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(kCameraName + std::string("\n") + kCameraName2));

  ASSERT_TRUE(video_service_.RemoveFakeCameraBlocking(kCameraId2));
  EXPECT_EQ(ptz_camera_label->GetText(), GetExpectedPTZCameraLabelText(1));
  EXPECT_EQ(ptz_camera_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(std::string(kCameraName)));
}

// Verify the device counter as well as the tooltip for both the camera and the
// mic permission labels.
TEST_F(PermissionPromptBubbleOneOriginViewTestMediaPreview,
       MediaPreviewCameraAndMic) {
  InitializePermissionPrompt({permissions::RequestType::kMicStream,
                              permissions::RequestType::kCameraStream});
  ASSERT_TRUE(permission_prompt_->GetMediaPreviewsForTesting());
  auto camera_label = permission_prompt_->GetCameraPermissionLabelForTesting();
  ASSERT_TRUE(camera_label);
  auto mic_label = permission_prompt_->GetMicPermissionLabelForTesting();
  ASSERT_TRUE(mic_label);
  ASSERT_FALSE(permission_prompt_->GetPtzCameraPermissionLabelForTesting());

  EXPECT_EQ(camera_label->GetText(), GetExpectedCameraLabelText(0));
  // TODO(crbug.com/379818902): Fix this test. This is the correct version of
  // `GetTooltipText` to use, however, the test would fail if it does call that
  // method.
  // EXPECT_EQ(camera_label->GetRenderedTooltipText(gfx::Point()),
  // std::u16string());
  EXPECT_EQ(mic_label->GetText(), GetExpectedMicLabelText(0));
  // EXPECT_EQ(mic_label->GetRenderedTooltipText(gfx::Point()),
  // std::u16string());

  ASSERT_TRUE(video_service_.AddFakeCameraBlocking({kCameraName, kCameraId}));
  ASSERT_TRUE(video_service_.AddFakeCameraBlocking({kCameraName2, kCameraId2}));
  ASSERT_TRUE(
      audio_service_.AddFakeInputDeviceBlocking({kMicName, kMicId, kGroupId}));
  ASSERT_TRUE(audio_service_.AddFakeInputDeviceBlocking(
      {kMicName2, kMicId2, kGroupId2}));

  EXPECT_EQ(camera_label->GetText(), GetExpectedCameraLabelText(2));
  EXPECT_EQ(camera_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(kCameraName + std::string("\n") + kCameraName2));
  EXPECT_EQ(mic_label->GetText(), GetExpectedMicLabelText(2));
  EXPECT_EQ(mic_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(kMicName + std::string("\n") + kMicName2));

  ASSERT_TRUE(video_service_.RemoveFakeCameraBlocking(kCameraId));
  ASSERT_TRUE(audio_service_.RemoveFakeInputDeviceBlocking(kMicId));
  ASSERT_TRUE(video_service_.RemoveFakeCameraBlocking(kCameraId2));

  EXPECT_EQ(camera_label->GetText(), GetExpectedCameraLabelText(0));
  // TODO(crbug.com/379818902): Fix this test. This is the correct version of
  // `GetTooltipText` to use, however, it would fail if it calls that method.
  // EXPECT_EQ(camera_label->GetRenderedTooltipText(gfx::Point()),
  // std::u16string());
  EXPECT_EQ(mic_label->GetText(), GetExpectedMicLabelText(1));
  EXPECT_EQ(mic_label->GetRenderedTooltipText(gfx::Point()),
            base::UTF8ToUTF16(std::string(kMicName2)));

  permission_prompt_->RunButtonCallback(static_cast<int>(
      PermissionPromptBubbleBaseView::PermissionDialogButton::kAccept));
}

// Verify there is no preview created when there is no camera or mic permissions
// requested.
TEST_F(PermissionPromptBubbleOneOriginViewTestMediaPreview,
       MediaPreviewNoCameraOrMic) {
  InitializePermissionPrompt({permissions::RequestType::kGeolocation});
  ASSERT_FALSE(permission_prompt_->GetMediaPreviewsForTesting());
  ASSERT_FALSE(permission_prompt_->GetCameraPermissionLabelForTesting());
  ASSERT_FALSE(permission_prompt_->GetPtzCameraPermissionLabelForTesting());
  ASSERT_FALSE(permission_prompt_->GetMicPermissionLabelForTesting());
}

// Verify there is no preview created in PermissionPromptBubbleOneOriginView
// when requested device ID lists are empty.
TEST_F(PermissionPromptBubbleOneOriginViewTestMediaPreview,
       MediaPreviewEmptyDeviceIds) {
  InitializePermissionPrompt(
      {permissions::RequestType::kMicStream,
       permissions::RequestType::kCameraStream},
      /*requested_audio_capture_device_ids=*/{},
      /*requested_video_capture_device_ids=*/{});
  EXPECT_FALSE(permission_prompt_->GetMediaPreviewsForTesting());
}

namespace {

class TestMediaPreviewPromptView : public PermissionPromptBaseView {
 public:
  TestMediaPreviewPromptView(
      content::WebContents* web_contents,
      base::WeakPtr<permissions::PermissionPrompt::Delegate> delegate)
      : PermissionPromptBaseView(web_contents, delegate) {}
  ~TestMediaPreviewPromptView() override = default;

  using PermissionPromptBaseView::MaybeAddMediaPreview;
  using PermissionPromptBaseView::ResetMediaPreview;
  using PermissionPromptBaseView::UpdateMediaDevicePreferenceRanking;

  // PermissionPromptBaseView:
  void RunButtonCallback(int button_view_id) override {}
};

}  // namespace

// Verify that PermissionPromptBaseView::MaybeAddMediaPreview can create a
// preview when `allow_empty_device_ids` is true, and that `ResetMediaPreview`
// clears it.
TEST_F(PermissionPromptBubbleOneOriginViewTestMediaPreview,
       BaseViewMediaPreviewAllowsEmptyDeviceIdsAndReset) {
  test_delegate_.emplace(
      GURL("https://test.origin"),
      std::vector<permissions::RequestType>{
          permissions::RequestType::kMicStream,
          permissions::RequestType::kCameraStream},
      /*requested_audio_capture_device_ids=*/std::vector<std::string>{},
      /*requested_video_capture_device_ids=*/std::vector<std::string>{});

  TestMediaPreviewPromptView prompt(web_contents_.get(),
                                    test_delegate_->GetWeakPtr());
  EXPECT_FALSE(
      prompt.MaybeAddMediaPreview(/*index=*/0, /*allow_empty_device_ids=*/false));
  EXPECT_FALSE(prompt.GetMediaPreviewsForTesting());

  EXPECT_TRUE(
      prompt.MaybeAddMediaPreview(/*index=*/0, /*allow_empty_device_ids=*/true));
  ASSERT_TRUE(prompt.GetMediaPreviewsForTesting());
  EXPECT_EQ(prompt.GetMediaPreviewsForTesting()->GetViewTypeForTesting(),
            MediaCoordinator::ViewType::kBoth);

  prompt.UpdateMediaDevicePreferenceRanking();
  prompt.ResetMediaPreview();
  EXPECT_FALSE(prompt.GetMediaPreviewsForTesting());
}

#endif

class PermissionPromptBubbleOneOriginViewTestGeolocation
    : public ChromeViewsTestBase {
 public:
  PermissionPromptBubbleOneOriginViewTestGeolocation() {
    feature_list_.InitAndEnableFeature(
        content_settings::features::kApproximateGeolocationPermission);
  }

 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    anchor_widget_->SetContentsView(std::make_unique<views::View>());
    anchor_widget_->SetBounds(gfx::Rect(0, 0, 800, 600));
    anchor_widget_->Show();

    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(GURL("https://test.origin"));
    native_view_host_ = anchor_widget_->GetContentsView()->AddChildView(
        std::make_unique<views::NativeViewHost>());
    native_view_host_->Attach(web_contents_->GetNativeView());
    native_view_host_->SetBoundsRect(gfx::Rect(0, 0, 800, 600));
  }

  void TearDown() override {
    CloseBubble();
    test_delegate_.reset();
    if (native_view_host_) {
      native_view_host_->Detach();
      native_view_host_ = nullptr;
    }
    web_contents_.reset();
    anchor_widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  void CloseBubble() {
    if (bubble_tracker_.view()) {
      bubble_tracker_.view()->GetWidget()->CloseNow();
    }
  }

  PermissionPromptBubbleOneOriginView* ShowBubbleForDelegate() {
    CloseBubble();
    auto* bubble = new PermissionPromptBubbleOneOriginView(
        web_contents_.get(), test_delegate_->GetWeakPtr(),
        PermissionPromptStyle::kBubbleOnly);
    bubble->set_parent_window(anchor_widget_->GetNativeView());
    views::BubbleDialogDelegateView::CreateBubble(bubble);
    bubble->GetWidget()->Show();
    bubble->GetDialogClientView()->ResetViewShownTimeStampForTesting();
    bubble_tracker_.SetView(bubble);
    return bubble;
  }

  PermissionPromptBubbleOneOriginView* InitializePermissionPrompt(
      const std::vector<permissions::RequestType>& request_types,
      GeolocationAccuracy initial_accuracy = GeolocationAccuracy::kPrecise) {
    test_delegate_.emplace(GURL("https://test.origin"), request_types);
    test_delegate_->SetInitialGeolocationAccuracySelection(initial_accuracy);
    return ShowBubbleForDelegate();
  }

  PermissionPromptBubbleOneOriginView* InitializeGeolocationPromptWithType(
      std::optional<permissions::GeolocationPromptType> prompt_type,
      GeolocationAccuracy initial_accuracy = GeolocationAccuracy::kPrecise) {
    test_delegate_.emplace(GURL("https://test.origin"),
                           permissions::RequestType::kGeolocation, prompt_type);
    test_delegate_->SetInitialGeolocationAccuracySelection(initial_accuracy);
    return ShowBubbleForDelegate();
  }

  template <typename T>
  T* FindDirectChildOfType(views::View* parent) {
    for (views::View* child : parent->children()) {
      if (auto* typed = views::AsViewClass<T>(child)) {
        return typed;
      }
    }
    return nullptr;
  }

  void ExpectSelectorHidden(PermissionPromptBubbleOneOriginView* bubble) {
    EXPECT_EQ(bubble->GetPreciseRadioButtonForTesting(), nullptr);
    EXPECT_EQ(bubble->GetApproximateRadioButtonForTesting(), nullptr);
    EXPECT_TRUE(
        std::holds_alternative<std::monostate>(bubble->GetPromptOptions()));
  }

  void ExpectLastDecision(permissions::PermissionAction expected_action,
                          GeolocationAccuracy expected_accuracy) {
    EXPECT_EQ(test_delegate_->last_action(), expected_action);
    ASSERT_TRUE(std::holds_alternative<GeolocationPromptOptions>(
        test_delegate_->last_prompt_options()));
    EXPECT_EQ(std::get<GeolocationPromptOptions>(
                  test_delegate_->last_prompt_options())
                  .selected_accuracy,
              expected_accuracy);
  }

  base::test::ScopedFeatureList feature_list_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<views::Widget> anchor_widget_;
  raw_ptr<views::NativeViewHost> native_view_host_ = nullptr;
  std::unique_ptr<content::WebContents> web_contents_;
  std::optional<TestDelegate> test_delegate_;
  views::ViewTracker bubble_tracker_;
};

class PermissionPromptBubbleOneOriginViewTestGeolocationDisabled
    : public PermissionPromptBubbleOneOriginViewTestGeolocation {
 public:
  PermissionPromptBubbleOneOriginViewTestGeolocationDisabled() {
    feature_list_.Reset();
    feature_list_.InitAndDisableFeature(
        content_settings::features::kApproximateGeolocationPermission);
  }
};

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocation,
       DefaultPreciseAndAccept) {
  auto* bubble = InitializeGeolocationPromptWithType(
      permissions::GeolocationPromptType::kApproximateOrPrecise);

  auto* precise_radio = bubble->GetPreciseRadioButtonForTesting();
  auto* approx_radio = bubble->GetApproximateRadioButtonForTesting();
  ASSERT_NE(precise_radio, nullptr);
  ASSERT_NE(approx_radio, nullptr);
  EXPECT_TRUE(precise_radio->GetChecked());
  EXPECT_FALSE(approx_radio->GetChecked());

  // Verify body top margin and subtitle styling match standard prompts.
  constexpr int kExpectedPermissionBodyTopMargin = 10;
  views::View* section_container = bubble->children()[0].get();
  ASSERT_NE(section_container, nullptr);
  const gfx::Insets* section_margins =
      section_container->GetProperty(views::kMarginsKey);
  ASSERT_NE(section_margins, nullptr);
  EXPECT_EQ(section_margins->top(), kExpectedPermissionBodyTopMargin);

  views::View* subtitle_row = section_container->children()[0].get();
  ASSERT_EQ(subtitle_row->children().size(), 2u);
  auto* subtitle_label =
      views::AsViewClass<views::Label>(subtitle_row->children()[1].get());
  ASSERT_NE(subtitle_label, nullptr);
  EXPECT_EQ(subtitle_label->GetText(),
            test_delegate_->Requests()[0]->GetMessageTextFragment());
  EXPECT_TRUE(subtitle_label->GetMultiLine());
  EXPECT_NE(subtitle_label->GetProperty(views::kFlexBehaviorKey), nullptr);
  EXPECT_EQ(subtitle_label->GetRequestedEnabledColor(),
            ui::ColorVariant(kColorPermissionPromptRequestText));

  PromptOptions options = bubble->GetPromptOptions();
  ASSERT_TRUE(std::holds_alternative<GeolocationPromptOptions>(options));
  EXPECT_EQ(std::get<GeolocationPromptOptions>(options).selected_accuracy,
            GeolocationAccuracy::kPrecise);

  bubble->RunButtonCallback(static_cast<int>(
      PermissionPromptBubbleBaseView::PermissionDialogButton::kAccept));
  ExpectLastDecision(permissions::PermissionAction::GRANTED,
                     GeolocationAccuracy::kPrecise);
}

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocation,
       InitialSelectionApproximate) {
  auto* bubble = InitializeGeolocationPromptWithType(
      permissions::GeolocationPromptType::kApproximateOrPrecise,
      GeolocationAccuracy::kApproximate);

  ASSERT_NE(bubble->GetPreciseRadioButtonForTesting(), nullptr);
  ASSERT_NE(bubble->GetApproximateRadioButtonForTesting(), nullptr);
  EXPECT_FALSE(bubble->GetPreciseRadioButtonForTesting()->GetChecked());
  EXPECT_TRUE(bubble->GetApproximateRadioButtonForTesting()->GetChecked());

  PromptOptions options = bubble->GetPromptOptions();
  ASSERT_TRUE(std::holds_alternative<GeolocationPromptOptions>(options));
  EXPECT_EQ(std::get<GeolocationPromptOptions>(options).selected_accuracy,
            GeolocationAccuracy::kApproximate);
}

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocation,
       MouseClickOnIconLabelsRowAndRadioIndicator) {
  auto* bubble = InitializeGeolocationPromptWithType(
      permissions::GeolocationPromptType::kApproximateOrPrecise);

  auto* precise_radio = bubble->GetPreciseRadioButtonForTesting();
  auto* approx_radio = bubble->GetApproximateRadioButtonForTesting();
  ASSERT_NE(precise_radio, nullptr);
  ASSERT_NE(approx_radio, nullptr);
  EXPECT_TRUE(precise_radio->GetCanProcessEventsWithinSubtree());
  EXPECT_TRUE(approx_radio->GetCanProcessEventsWithinSubtree());

  views::View* precise_row = precise_radio->parent();
  views::View* approx_row = approx_radio->parent();
  ASSERT_NE(precise_row, nullptr);
  ASSERT_NE(approx_row, nullptr);

  ui::test::EventGenerator generator(GetContext(),
                                     bubble->GetWidget()->GetNativeWindow());

  // Click the 40x40 icon of the Approximate row.
  constexpr gfx::Size kExpectedAccuracyIconSize(40, 40);
  auto* approx_icon = FindDirectChildOfType<views::ImageView>(approx_row);
  ASSERT_NE(approx_icon, nullptr);
  EXPECT_EQ(approx_icon->size(), kExpectedAccuracyIconSize);
  generator.MoveMouseTo(approx_icon->GetBoundsInScreen().CenterPoint());
  generator.ClickLeftButton();
  EXPECT_TRUE(approx_radio->GetChecked());
  EXPECT_FALSE(precise_radio->GetChecked());

  // Click the title label inside text_col of the Precise row.
  auto* precise_text_col =
      FindDirectChildOfType<views::FlexLayoutView>(precise_row);
  ASSERT_NE(precise_text_col, nullptr);
  ASSERT_EQ(precise_text_col->children().size(), 2u);
  generator.MoveMouseTo(
      precise_text_col->children()[0]->GetBoundsInScreen().CenterPoint());
  generator.ClickLeftButton();
  EXPECT_TRUE(precise_radio->GetChecked());
  EXPECT_FALSE(approx_radio->GetChecked());

  // Click the description label of the Approximate row.
  auto* approx_text_col =
      FindDirectChildOfType<views::FlexLayoutView>(approx_row);
  ASSERT_NE(approx_text_col, nullptr);
  ASSERT_EQ(approx_text_col->children().size(), 2u);
  generator.MoveMouseTo(
      approx_text_col->children()[1]->GetBoundsInScreen().CenterPoint());
  generator.ClickLeftButton();
  EXPECT_TRUE(approx_radio->GetChecked());
  EXPECT_FALSE(precise_radio->GetChecked());

  // Click directly on the Precise RadioButton indicator.
  generator.MoveMouseTo(precise_radio->GetBoundsInScreen().CenterPoint());
  generator.ClickLeftButton();
  EXPECT_TRUE(precise_radio->GetChecked());
  EXPECT_FALSE(approx_radio->GetChecked());

  // Click on the Approximate row background / bounds and directly on its radio.
  generator.MoveMouseTo(approx_row->GetBoundsInScreen().CenterPoint());
  generator.ClickLeftButton();
  EXPECT_TRUE(approx_radio->GetChecked());
  EXPECT_FALSE(precise_radio->GetChecked());

  generator.MoveMouseTo(approx_radio->GetBoundsInScreen().CenterPoint());
  generator.ClickLeftButton();
  EXPECT_TRUE(approx_radio->GetChecked());
  EXPECT_FALSE(precise_radio->GetChecked());

  // Pressing on a row and releasing outside its bounds cancels selection.
  generator.MoveMouseTo(precise_row->GetBoundsInScreen().CenterPoint());
  generator.PressLeftButton();
  generator.MoveMouseTo(approx_row->GetBoundsInScreen().CenterPoint());
  generator.ReleaseLeftButton();
  EXPECT_TRUE(approx_radio->GetChecked());
  EXPECT_FALSE(precise_radio->GetChecked());

#if !BUILDFLAG(IS_MAC)
  // Touch tap on the Precise row selects it, and tap on Approximate restores
  // Approximate before AcceptOnce.
  generator.GestureTapAt(precise_row->GetBoundsInScreen().CenterPoint());
  EXPECT_TRUE(precise_radio->GetChecked());
  EXPECT_FALSE(approx_radio->GetChecked());

  generator.GestureTapAt(approx_row->GetBoundsInScreen().CenterPoint());
  EXPECT_TRUE(approx_radio->GetChecked());
  EXPECT_FALSE(precise_radio->GetChecked());
#endif

  bubble->RunButtonCallback(static_cast<int>(
      PermissionPromptBubbleBaseView::PermissionDialogButton::kAcceptOnce));
  ExpectLastDecision(permissions::PermissionAction::GRANTED_ONCE,
                     GeolocationAccuracy::kApproximate);
}

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocation,
       KeyboardFocusTabArrowAndSpaceNavigation) {
  auto* bubble = InitializeGeolocationPromptWithType(
      permissions::GeolocationPromptType::kApproximateOrPrecise);

  auto* precise_radio = bubble->GetPreciseRadioButtonForTesting();
  auto* approx_radio = bubble->GetApproximateRadioButtonForTesting();
  ASSERT_NE(precise_radio, nullptr);
  ASSERT_NE(approx_radio, nullptr);
  // RadioButton uses PlatformStyle::kDefaultFocusBehavior (ACCESSIBLE_ONLY on
  // macOS), so check IsAccessibilityFocusable() instead of IsFocusable().
  EXPECT_TRUE(precise_radio->GetViewAccessibility().IsAccessibilityFocusable());
  EXPECT_TRUE(approx_radio->GetViewAccessibility().IsAccessibilityFocusable());

  views::FocusManager* focus_manager = bubble->GetFocusManager();
  ASSERT_NE(focus_manager, nullptr);
  focus_manager->SetKeyboardAccessible(true);

  // Tab traversal lands on the close button, then the checked radio button
  // only (skipping the unchecked radio button), then the "Allow while visiting
  // the site" button in GetExtraView().
  focus_manager->ClearFocus();
  focus_manager->AdvanceFocus(/*reverse=*/false);
  EXPECT_EQ(focus_manager->GetFocusedView(),
            bubble->GetBubbleFrameView()->close_button());
  focus_manager->AdvanceFocus(/*reverse=*/false);
  EXPECT_EQ(focus_manager->GetFocusedView(), precise_radio);

  views::View* allow_always_button =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          PermissionPromptBubbleBaseView::kAllowButtonElementId,
          views::ElementTrackerViews::GetContextForView(bubble));
  ASSERT_NE(allow_always_button, nullptr);
  focus_manager->AdvanceFocus(/*reverse=*/false);
  EXPECT_EQ(focus_manager->GetFocusedView(), allow_always_button);

  // Arrow keys toggle both selection and focus across the radio group.
  focus_manager->SetFocusedView(precise_radio);
  ui::test::EventGenerator generator(GetContext(),
                                     bubble->GetWidget()->GetNativeWindow());

  generator.PressKey(ui::VKEY_DOWN, ui::EF_NONE);
  EXPECT_EQ(focus_manager->GetFocusedView(), approx_radio);
  EXPECT_TRUE(approx_radio->GetChecked());
  EXPECT_FALSE(precise_radio->GetChecked());

  generator.PressKey(ui::VKEY_UP, ui::EF_NONE);
  EXPECT_EQ(focus_manager->GetFocusedView(), precise_radio);
  EXPECT_TRUE(precise_radio->GetChecked());
  EXPECT_FALSE(approx_radio->GetChecked());

  generator.PressKey(ui::VKEY_RIGHT, ui::EF_NONE);
  EXPECT_EQ(focus_manager->GetFocusedView(), approx_radio);
  EXPECT_TRUE(approx_radio->GetChecked());

  generator.PressKey(ui::VKEY_LEFT, ui::EF_NONE);
  EXPECT_EQ(focus_manager->GetFocusedView(), precise_radio);
  EXPECT_TRUE(precise_radio->GetChecked());

  // Clicking the sibling row while focused transfers focus so focus ring and
  // checked state remain aligned.
  auto* approx_icon =
      FindDirectChildOfType<views::ImageView>(approx_radio->parent());
  ASSERT_NE(approx_icon, nullptr);
  generator.MoveMouseTo(approx_icon->GetBoundsInScreen().CenterPoint());
  generator.ClickLeftButton();
  EXPECT_TRUE(approx_radio->GetChecked());
  EXPECT_EQ(focus_manager->GetFocusedView(), approx_radio);

  // Focusing an unchecked radio button via accessibility action keeps it
  // unchecked until Space activates it.
  ui::AXActionData focus_action;
  focus_action.action = ax::mojom::Action::kFocus;
  EXPECT_TRUE(precise_radio->HandleAccessibleAction(focus_action));
  EXPECT_EQ(focus_manager->GetFocusedView(), precise_radio);
  EXPECT_FALSE(precise_radio->GetChecked());
  EXPECT_TRUE(approx_radio->GetChecked());

  generator.PressAndReleaseKey(ui::VKEY_SPACE, ui::EF_NONE);
  EXPECT_TRUE(precise_radio->GetChecked());
  EXPECT_FALSE(approx_radio->GetChecked());
}

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocation,
       AccessibilityRolesNamesAndCheckedStates) {
  auto* bubble = InitializeGeolocationPromptWithType(
      permissions::GeolocationPromptType::kApproximateOrPrecise);

  auto* precise_radio = bubble->GetPreciseRadioButtonForTesting();
  auto* approx_radio = bubble->GetApproximateRadioButtonForTesting();
  ASSERT_NE(precise_radio, nullptr);
  ASSERT_NE(approx_radio, nullptr);

  views::View* precise_row = precise_radio->parent();
  views::View* approx_row = approx_radio->parent();
  views::View* radio_container = precise_row->parent();
  ASSERT_NE(radio_container, nullptr);

  ui::AXNodeData group_data;
  radio_container->GetViewAccessibility().GetAccessibleNodeData(&group_data);
  EXPECT_EQ(group_data.role, ax::mojom::Role::kRadioGroup);
  EXPECT_EQ(group_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            test_delegate_->Requests()[0]->GetMessageTextFragment());

  for (views::View* row : {precise_row, approx_row}) {
    ui::AXNodeData row_data;
    row->GetViewAccessibility().GetAccessibleNodeData(&row_data);
    EXPECT_EQ(row_data.role, ax::mojom::Role::kGroup);
    EXPECT_EQ(row_data.GetNameFrom(),
              ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
    EXPECT_EQ(row_data.GetDefaultActionVerb(),
              ax::mojom::DefaultActionVerb::kNone);
    EXPECT_FALSE(row_data.HasState(ax::mojom::State::kFocusable));
    EXPECT_FALSE(row_data.IsClickable());

    auto* text_col = FindDirectChildOfType<views::FlexLayoutView>(row);
    ASSERT_NE(text_col, nullptr);
    ASSERT_EQ(text_col->children().size(), 2u);
    EXPECT_TRUE(text_col->children()[0]->GetViewAccessibility().GetIsIgnored());
    EXPECT_TRUE(text_col->children()[1]->GetViewAccessibility().GetIsIgnored());
  }

  ui::AXNodeData precise_data;
  precise_radio->GetViewAccessibility().GetAccessibleNodeData(&precise_data);
  EXPECT_EQ(precise_data.role, ax::mojom::Role::kRadioButton);
  EXPECT_EQ(
      precise_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      l10n_util::GetStringUTF16(IDS_PERMISSION_ALLOW_PRECISE_GEO));
  EXPECT_EQ(
      precise_data.GetString16Attribute(
          ax::mojom::StringAttribute::kDescription),
      l10n_util::GetStringUTF16(IDS_PERMISSION_ALLOW_PRECISE_GEO_DESCRIPTION));
  EXPECT_EQ(precise_data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet),
            1);
  EXPECT_EQ(precise_data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize), 2);
  EXPECT_EQ(precise_data.GetCheckedState(), ax::mojom::CheckedState::kTrue);

  ui::AXNodeData approx_data;
  approx_radio->GetViewAccessibility().GetAccessibleNodeData(&approx_data);
  EXPECT_EQ(approx_data.role, ax::mojom::Role::kRadioButton);
  EXPECT_EQ(approx_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            l10n_util::GetStringUTF16(IDS_PERMISSION_ALLOW_APPROXIMATE_GEO));
  EXPECT_EQ(approx_data.GetString16Attribute(
                ax::mojom::StringAttribute::kDescription),
            l10n_util::GetStringUTF16(
                IDS_PERMISSION_ALLOW_APPROXIMATE_GEO_DESCRIPTION));
  EXPECT_EQ(approx_data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet), 2);
  EXPECT_EQ(approx_data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize), 2);
  EXPECT_EQ(approx_data.GetCheckedState(), ax::mojom::CheckedState::kFalse);

  approx_radio->SetChecked(true);
  ui::AXNodeData toggled_precise_data;
  ui::AXNodeData toggled_approx_data;
  precise_radio->GetViewAccessibility().GetAccessibleNodeData(
      &toggled_precise_data);
  approx_radio->GetViewAccessibility().GetAccessibleNodeData(
      &toggled_approx_data);
  EXPECT_EQ(toggled_precise_data.GetCheckedState(),
            ax::mojom::CheckedState::kFalse);
  EXPECT_EQ(toggled_approx_data.GetCheckedState(),
            ax::mojom::CheckedState::kTrue);
}

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocation,
       DenyAndClosingForwardSelectedAccuracy) {
  auto* bubble = InitializeGeolocationPromptWithType(
      permissions::GeolocationPromptType::kApproximateOrPrecise);
  ASSERT_NE(bubble->GetApproximateRadioButtonForTesting(), nullptr);
  bubble->GetApproximateRadioButtonForTesting()->SetChecked(true);

  bubble->RunButtonCallback(static_cast<int>(
      PermissionPromptBubbleBaseView::PermissionDialogButton::kDeny));
  ExpectLastDecision(permissions::PermissionAction::DENIED,
                     GeolocationAccuracy::kApproximate);

  bubble->ClosingPermission();
  ExpectLastDecision(permissions::PermissionAction::DISMISSED,
                     GeolocationAccuracy::kApproximate);
}

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocation,
       ApproximateOnlyPromptHidesSelectorAndAvoidsResolverCrash) {
  auto* bubble = InitializeGeolocationPromptWithType(
      permissions::GeolocationPromptType::kApproximateOnly);
  ExpectSelectorHidden(bubble);

  blink::mojom::PermissionDescriptor descriptor;
  descriptor.name = blink::mojom::PermissionName::GEOLOCATION_APPROXIMATE;
  permissions::GeolocationPermissionResolver resolver(descriptor);
  PermissionSetting result = resolver.ComputePermissionDecisionResult(
      GeolocationSetting{PermissionOption::kAsk, PermissionOption::kAsk},
      permissions::PermissionPromptDecision{
          .overall_decision = PermissionDecision::kAllow,
          .prompt_options = bubble->GetPromptOptions(),
          .is_final = true},
      permissions::GeolocationPromptType::kApproximateOnly);
  EXPECT_EQ(
      std::get<GeolocationSetting>(result),
      (GeolocationSetting{PermissionOption::kAllowed, PermissionOption::kAsk}));
}

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocation,
       UpgradeToPreciseNulloptAndMultiRequestHideSelector) {
  ExpectSelectorHidden(InitializeGeolocationPromptWithType(
      permissions::GeolocationPromptType::kUpgradeToPrecise));

  std::vector<std::unique_ptr<permissions::PermissionRequest>> nullopt_requests;
  nullopt_requests.push_back(
      std::make_unique<permissions::MockPermissionRequest>(
          std::make_unique<permissions::PermissionRequestData>(
              permissions::RequestType::kGeolocation, /*user_gesture=*/true,
              GURL("https://test.origin"))));
  ASSERT_EQ(nullopt_requests[0]->GetGeolocationPromptType(), std::nullopt);
  test_delegate_.emplace(std::move(nullopt_requests));
  ExpectSelectorHidden(ShowBubbleForDelegate());

  TestDelegate multi_delegate(GURL("https://test.origin"),
                              {permissions::RequestType::kGeolocation,
                               permissions::RequestType::kNotifications});
  auto multi_bubble = CreateBubble(&multi_delegate);
  ExpectSelectorHidden(multi_bubble.get());
}

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocation,
       AccuracyRowIconThemeCornerRadiusAndMultilineLabels) {
  auto* bubble = InitializeGeolocationPromptWithType(
      permissions::GeolocationPromptType::kApproximateOrPrecise);

  auto* precise_radio = bubble->GetPreciseRadioButtonForTesting();
  auto* approx_radio = bubble->GetApproximateRadioButtonForTesting();
  ASSERT_NE(precise_radio, nullptr);
  ASSERT_NE(approx_radio, nullptr);

  views::View* precise_row = precise_radio->parent();
  views::View* approx_row = approx_radio->parent();
  ASSERT_NE(precise_row, nullptr);
  ASSERT_NE(approx_row, nullptr);

  const int expected_corner_radius =
      views::LayoutProvider::Get()->GetCornerRadiusMetric(
          views::Emphasis::kHigh);
  for (views::View* row : {precise_row, approx_row}) {
    auto* icon = FindDirectChildOfType<views::ImageView>(row);
    ASSERT_NE(icon, nullptr);
    EXPECT_EQ(icon->GetCornerRadius(), expected_corner_radius);

    auto* text_col = FindDirectChildOfType<views::FlexLayoutView>(row);
    ASSERT_NE(text_col, nullptr);
    ASSERT_EQ(text_col->children().size(), 2u);
    auto* title_label =
        views::AsViewClass<views::Label>(text_col->children()[0].get());
    auto* desc_label =
        views::AsViewClass<views::Label>(text_col->children()[1].get());
    ASSERT_NE(title_label, nullptr);
    ASSERT_NE(desc_label, nullptr);
    EXPECT_TRUE(title_label->GetMultiLine());
    EXPECT_TRUE(desc_label->GetMultiLine());
    EXPECT_EQ(title_label->GetHorizontalAlignment(), gfx::ALIGN_LEFT);
    EXPECT_EQ(desc_label->GetHorizontalAlignment(), gfx::ALIGN_LEFT);

    ASSERT_GT(row->width(), 0);
    const int initial_row_height = row->GetHeightForWidth(row->width());
    desc_label->SetText(
        u"Long localized description text that exceeds the permission bubble "
        u"width and wraps cleanly onto multiple lines");
    EXPECT_GT(row->GetHeightForWidth(row->width()), initial_row_height);
  }

  auto* precise_icon =
      FindDirectChildOfType<views::ThemeTrackingImageView>(precise_row);
  auto* approx_icon =
      FindDirectChildOfType<views::ThemeTrackingImageView>(approx_row);
  ASSERT_NE(precise_icon, nullptr);
  ASSERT_NE(approx_icon, nullptr);

  constexpr int kExpectedAccuracyIconSize = 40;
  const ui::ImageModel expected_precise_light = ui::ImageModel::FromVectorIcon(
      kLocationPreciseCustomIcon, gfx::kPlaceholderColor,
      kExpectedAccuracyIconSize);
  const ui::ImageModel expected_precise_dark = ui::ImageModel::FromVectorIcon(
      kLocationPreciseDarkCustomIcon, gfx::kPlaceholderColor,
      kExpectedAccuracyIconSize);
  const ui::ImageModel expected_approx_light = ui::ImageModel::FromVectorIcon(
      kLocationApproximateCustomIcon, gfx::kPlaceholderColor,
      kExpectedAccuracyIconSize);
  const ui::ImageModel expected_approx_dark = ui::ImageModel::FromVectorIcon(
      kLocationApproximateDarkCustomIcon, gfx::kPlaceholderColor,
      kExpectedAccuracyIconSize);

  bubble->GetWidget()->SetColorModeOverride(
      ui::ColorProviderKey::ColorMode::kLight);
  bubble->GetWidget()->ThemeChanged();
  EXPECT_EQ(precise_icon->GetImageModel(), expected_precise_light);
  EXPECT_EQ(approx_icon->GetImageModel(), expected_approx_light);

  bubble->GetWidget()->SetColorModeOverride(
      ui::ColorProviderKey::ColorMode::kDark);
  bubble->GetWidget()->ThemeChanged();
  EXPECT_EQ(precise_icon->GetImageModel(), expected_precise_dark);
  EXPECT_EQ(approx_icon->GetImageModel(), expected_approx_dark);

  bubble->GetWidget()->SetColorModeOverride(
      ui::ColorProviderKey::ColorMode::kLight);
  bubble->GetWidget()->ThemeChanged();
  EXPECT_EQ(precise_icon->GetImageModel(), expected_precise_light);
  EXPECT_EQ(approx_icon->GetImageModel(), expected_approx_light);
}

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocation,
       NonGeolocationLayoutParity) {
  constexpr std::array kRequestTypes = {
      permissions::RequestType::kCameraStream,
      permissions::RequestType::kNotifications};
  std::array<gfx::Size, kRequestTypes.size()> enabled_sizes;
  for (size_t i = 0; i < kRequestTypes.size(); ++i) {
    auto* enabled_bubble = InitializePermissionPrompt({kRequestTypes[i]});
    ExpectSelectorHidden(enabled_bubble);
    enabled_sizes[i] = enabled_bubble->GetPreferredSize();
    CloseBubble();
  }

  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(
      content_settings::features::kApproximateGeolocationPermission);
  for (size_t i = 0; i < kRequestTypes.size(); ++i) {
    auto* disabled_bubble = InitializePermissionPrompt({kRequestTypes[i]});
    EXPECT_EQ(disabled_bubble->GetPreferredSize(), enabled_sizes[i]);
    CloseBubble();
  }
}

TEST_F(PermissionPromptBubbleOneOriginViewTestGeolocationDisabled,
       FeatureDisabledHidesSelector) {
  ExpectSelectorHidden(
      InitializePermissionPrompt({permissions::RequestType::kGeolocation}));
}
