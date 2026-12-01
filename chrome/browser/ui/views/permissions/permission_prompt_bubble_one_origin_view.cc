// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_one_origin_view.h"

#include <algorithm>
#include <memory>

#include "base/feature_list.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/extensions/extension_ui_util.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/url_identity.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/grit/generated_resources.h"
#include "components/content_settings/core/common/features.h"
#include "components/media_effects/media_device_info.h"
#include "components/permissions/permission_request.h"
#include "components/permissions/permission_request_enums.h"
#include "components/permissions/permission_uma_util.h"
#include "components/permissions/permission_util.h"
#include "components/permissions/request_type.h"
#include "components/strings/grit/components_strings.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/web_contents.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/events/event.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/cascading_property.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/theme_tracking_image_view.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace {

constexpr int kAccuracyRowVerticalPadding = 4;
constexpr int kAccuracyIconTrailingPadding = 12;

class AccuracyOptionRow : public views::FlexLayoutView {
  METADATA_HEADER(AccuracyOptionRow, views::FlexLayoutView)
 public:
  AccuracyOptionRow(const ui::ImageModel& light_icon_model,
                    const ui::ImageModel& dark_icon_model,
                    int title_id,
                    int description_id,
                    int group_id,
                    int pos_in_set,
                    int set_size) {
    GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
    GetViewAccessibility().SetName(
        u"", ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
    SetOrientation(views::LayoutOrientation::kHorizontal);
    SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
    SetProperty(views::kMarginsKey,
                gfx::Insets::VH(kAccuracyRowVerticalPadding, 0));

    auto* icon = AddChildView(std::make_unique<views::ThemeTrackingImageView>(
        light_icon_model, dark_icon_model, ui::kColorBubbleBackground));
    icon->SetCornerRadius(views::LayoutProvider::Get()->GetCornerRadiusMetric(
        views::Emphasis::kHigh));
    icon->SetCanProcessEventsWithinSubtree(false);
    icon->SetProperty(views::kMarginsKey,
                      gfx::Insets::TLBR(0, 0, 0, kAccuracyIconTrailingPadding));

    auto* text_col = AddChildView(std::make_unique<views::FlexLayoutView>());
    text_col->SetCanProcessEventsWithinSubtree(false);
    text_col->SetOrientation(views::LayoutOrientation::kVertical);
    text_col->SetMainAxisAlignment(views::LayoutAlignment::kCenter);
    text_col->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                 views::MinimumFlexSizeRule::kScaleToZero,
                                 views::MaximumFlexSizeRule::kUnbounded)
            .WithWeight(1));

    auto* title_label = text_col->AddChildView(std::make_unique<views::Label>(
        l10n_util::GetStringUTF16(title_id), views::style::CONTEXT_LABEL,
        views::style::STYLE_BODY_3_EMPHASIS));
    title_label->SetHorizontalAlignment(gfx::HorizontalAlignment::ALIGN_LEFT);
    title_label->SetMultiLine(true);
    title_label->GetViewAccessibility().SetIsIgnored(true);

    auto* desc_label = text_col->AddChildView(std::make_unique<views::Label>(
        l10n_util::GetStringUTF16(description_id), views::style::CONTEXT_LABEL,
        views::style::STYLE_BODY_4));
    desc_label->SetEnabledColor(ui::kColorLabelForegroundSecondary);
    desc_label->SetHorizontalAlignment(gfx::HorizontalAlignment::ALIGN_LEFT);
    desc_label->SetMultiLine(true);
    desc_label->GetViewAccessibility().SetIsIgnored(true);

    auto radio_button =
        std::make_unique<views::RadioButton>(std::u16string(), group_id);
    radio_button->GetViewAccessibility().SetName(
        l10n_util::GetStringUTF16(title_id));
    radio_button->GetViewAccessibility().SetDescription(
        l10n_util::GetStringUTF16(description_id));
    radio_button->GetViewAccessibility().SetPosInSet(pos_in_set);
    radio_button->GetViewAccessibility().SetSetSize(set_size);
    radio_button->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification().WithAlignment(views::LayoutAlignment::kEnd));
    radio_button_ = AddChildView(std::move(radio_button));
  }

  views::RadioButton* radio_button() const { return radio_button_; }

  // views::View:
  bool OnMousePressed(const ui::MouseEvent& event) override {
    return event.IsOnlyLeftMouseButton();
  }

  void OnMouseReleased(const ui::MouseEvent& event) override {
    if (event.IsOnlyLeftMouseButton() && HitTestPoint(event.location())) {
      SelectRadioButton();
    }
  }

  void OnGestureEvent(ui::GestureEvent* event) override {
    if (event->type() == ui::EventType::kGestureTap) {
      SelectRadioButton();
      event->SetHandled();
    }
  }

 private:
  void SelectRadioButton() {
    radio_button_->SetChecked(true);
    radio_button_->RequestFocusFromEvent();
  }

  raw_ptr<views::RadioButton> radio_button_ = nullptr;
};

BEGIN_METADATA(AccuracyOptionRow)
END_METADATA

std::u16string GetAccessibleWindowTitleInternal(
    const std::u16string display_name,
    std::vector<permissions::PermissionRequest*> visible_requests) {
  // Generate one of:
  //   $origin wants to: $permission
  //   $origin wants to: $permission and $permission
  //   $origin wants to: $permission, $permission, and more
  // where $permission is the permission's text fragment, a verb phrase
  // describing what the permission is, like:
  //   "Download multiple files"
  //   "Use your camera"
  //
  // There are three separate internationalized messages used, one for each
  // format of title, to provide for accurate i18n. See
  // https://crbug.com/41143728 for more details.

  CHECK(!visible_requests.empty(), base::NotFatalUntil::M162);

  if (visible_requests.size() == 1) {
    return l10n_util::GetStringFUTF16(
        IDS_PERMISSIONS_BUBBLE_PROMPT_ACCESSIBLE_TITLE_ONE_PERM, display_name,
        visible_requests[0]->GetMessageTextFragment());
  }

  int template_id =
      visible_requests.size() == 2
          ? IDS_PERMISSIONS_BUBBLE_PROMPT_ACCESSIBLE_TITLE_TWO_PERMS
          : IDS_PERMISSIONS_BUBBLE_PROMPT_ACCESSIBLE_TITLE_TWO_PERMS_MORE;
  return l10n_util::GetStringFUTF16(
      template_id, display_name, visible_requests[0]->GetMessageTextFragment(),
      visible_requests[1]->GetMessageTextFragment());
}

bool ShouldShowRequest(permissions::PermissionPrompt::Delegate& delegate,
                       permissions::RequestType type) {
  if (type == permissions::RequestType::kCameraStream) {
    // Hide camera request if camera PTZ request is present as well.
    return !std::ranges::contains(
        delegate.Requests(), permissions::RequestType::kCameraPanTiltZoom,
        &permissions::PermissionRequest::request_type);
  }
  return true;
}

std::vector<permissions::PermissionRequest*> GetVisibleRequests(
    permissions::PermissionPrompt::Delegate& delegate) {
  std::vector<permissions::PermissionRequest*> visible_requests;
  for (const auto& request : delegate.Requests()) {
    if (ShouldShowRequest(delegate, request->request_type())) {
      visible_requests.push_back(request.get());
    }
  }
  return visible_requests;
}

// Get extra information to display for the permission, if any.
std::optional<std::u16string> GetExtraText(
    permissions::PermissionPrompt::Delegate& delegate) {
  switch (delegate.Requests()[0]->request_type()) {
    case permissions::RequestType::kStorageAccess:
      return l10n_util::GetStringFUTF16(
          IDS_STORAGE_ACCESS_PERMISSION_EXPLANATION,
          url_formatter::FormatUrlForSecurityDisplay(
              delegate.GetRequestingOrigin(),
              url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC),
          url_formatter::FormatUrlForSecurityDisplay(
              delegate.GetEmbeddingOrigin(),
              url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC));
    default:
      return std::nullopt;
  }
}

bool ShouldShowLocationPrecisionSelector(
    const permissions::PermissionRequest* request,
    const permissions::PermissionPrompt::Delegate* delegate) {
  return delegate && delegate->Requests().size() == 1u &&
         request->request_type() == permissions::RequestType::kGeolocation &&
         base::FeatureList::IsEnabled(
             content_settings::features::kApproximateGeolocationPermission) &&
         request->GetGeolocationPromptType() ==
             permissions::GeolocationPromptType::kApproximateOrPrecise;
}

}  // namespace

PermissionPromptBubbleOneOriginView::PermissionPromptBubbleOneOriginView(
    content::WebContents* web_contents,
    base::WeakPtr<permissions::PermissionPrompt::Delegate> delegate,
    PermissionPromptStyle prompt_style)
    : PermissionPromptBubbleBaseView(web_contents, delegate, prompt_style) {
  std::vector<permissions::PermissionRequest*> visible_requests =
      GetVisibleRequests(*delegate.get());

  SetAccessibleTitle(GetAccessibleWindowTitleInternal(
      GetUrlIdentityObject().name, visible_requests));

  size_t title_offset;
  SetTitle(l10n_util::GetStringFUTF16(IDS_PERMISSIONS_BUBBLE_PROMPT,
                                      GetUrlIdentityObject().name,
                                      &title_offset));
  // Calculate the range of $ORIGIN which should be bold. It will be used while
  // creating title label via `CreateTitleOriginLabel()`.
  SetTitleBoldedRanges(
      {{title_offset, title_offset + GetUrlIdentityObject().name.length()}});

  auto extra_text = GetExtraText(*delegate.get());
  if (extra_text.has_value()) {
    CreateExtraTextLabel(extra_text.value());
  }

  CreatePermissionButtons(GetAllowAlwaysText(visible_requests),
                          GetBlockText(visible_requests));

  for (std::size_t i = 0; i < visible_requests.size(); i++) {
    AddRequestLine(visible_requests[i], i);
  }

  MaybeAddMediaPreview(visible_requests.size());
}

PermissionPromptBubbleOneOriginView::~PermissionPromptBubbleOneOriginView() =
    default;

void PermissionPromptBubbleOneOriginView::RunButtonCallback(int button_id) {
#if !BUILDFLAG(IS_CHROMEOS)
  auto button = GetPermissionDialogButton(button_id);
  if (button == PermissionDialogButton::kAccept ||
      button == PermissionDialogButton::kAcceptOnce) {
    UpdateMediaDevicePreferenceRanking();
  }
#endif
  PermissionPromptBubbleBaseView::RunButtonCallback(button_id);
}

PromptOptions PermissionPromptBubbleOneOriginView::GetPromptOptions() const {
  if (precise_radio_button_ && approximate_radio_button_) {
    return GeolocationPromptOptions{.selected_accuracy =
                                        approximate_radio_button_->GetChecked()
                                            ? GeolocationAccuracy::kApproximate
                                            : GeolocationAccuracy::kPrecise};
  }
  return std::monostate();
}

void PermissionPromptBubbleOneOriginView::AddRequestLine(
    const permissions::PermissionRequest* request,
    std::size_t index) {
  ChromeLayoutProvider* provider = ChromeLayoutProvider::Get();
  constexpr int kPermissionIconSize = 20;
  constexpr int kPermissionBodyTopMargin = 10;

  if (ShouldShowLocationPrecisionSelector(request, delegate().get())) {
    constexpr int kGeolocationAccuracyGroupId = 1;
    constexpr int kAccuracyIconSize = 40;
    constexpr int kAccuracyOptionCount = 2;

    auto* section_container =
        AddChildViewAt(std::make_unique<views::FlexLayoutView>(), index);
    section_container->SetOrientation(views::LayoutOrientation::kVertical);
    section_container->SetCrossAxisAlignment(views::LayoutAlignment::kStretch);
    section_container->SetInteriorMargin(gfx::Insets::VH(
        0, provider->GetDistanceMetric(DISTANCE_SUBSECTION_HORIZONTAL_INDENT)));
    if (index == 0u) {
      section_container->SetProperty(
          views::kMarginsKey, gfx::Insets().set_top(kPermissionBodyTopMargin));
    }

    auto* subtitle_row = section_container->AddChildView(
        std::make_unique<views::FlexLayoutView>());
    subtitle_row->SetOrientation(views::LayoutOrientation::kHorizontal);
    subtitle_row->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
    subtitle_row->SetProperty(
        views::kMarginsKey,
        gfx::Insets::TLBR(0, 0,
                          provider->GetDistanceMetric(
                              DISTANCE_RELATED_CONTROL_VERTICAL_SMALL),
                          0));

    auto* icon = subtitle_row->AddChildView(
        std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
            permissions::GetIconId(request->request_type()), ui::kColorIcon,
            kPermissionIconSize)));
    icon->SetProperty(
        views::kMarginsKey,
        gfx::Insets::TLBR(
            0, 0, 0,
            provider->GetDistanceMetric(
                DISTANCE_PERMISSION_PROMPT_HORIZONTAL_ICON_LABEL_PADDING)));

    auto* subtitle_label =
        subtitle_row->AddChildView(std::make_unique<views::Label>(
            request->GetMessageTextFragment(), views::style::CONTEXT_LABEL,
            views::style::STYLE_BODY_3));
    subtitle_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    subtitle_label->SetMultiLine(true);
    subtitle_label->SetEnabledColor(kColorPermissionPromptRequestText);
    subtitle_label->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                                 views::MaximumFlexSizeRule::kUnbounded,
                                 /*adjust_height_for_width=*/true));

    auto* radio_container = section_container->AddChildView(
        std::make_unique<views::FlexLayoutView>());
    radio_container->SetOrientation(views::LayoutOrientation::kVertical);
    radio_container->SetCrossAxisAlignment(views::LayoutAlignment::kStretch);
    views::SetCascadingRadioGroupView(radio_container,
                                      views::kCascadingRadioGroupView);
    radio_container->GetViewAccessibility().SetRole(
        ax::mojom::Role::kRadioGroup);
    radio_container->GetViewAccessibility().SetName(*subtitle_label);

    precise_radio_button_ =
        radio_container
            ->AddChildView(std::make_unique<AccuracyOptionRow>(
                ui::ImageModel::FromVectorIcon(kLocationPreciseCustomIcon,
                                               gfx::kPlaceholderColor,
                                               kAccuracyIconSize),
                ui::ImageModel::FromVectorIcon(kLocationPreciseDarkCustomIcon,
                                               gfx::kPlaceholderColor,
                                               kAccuracyIconSize),
                IDS_PERMISSION_ALLOW_PRECISE_GEO,
                IDS_PERMISSION_ALLOW_PRECISE_GEO_DESCRIPTION,
                kGeolocationAccuracyGroupId, /*pos_in_set=*/1,
                kAccuracyOptionCount))
            ->radio_button();
    approximate_radio_button_ =
        radio_container
            ->AddChildView(std::make_unique<AccuracyOptionRow>(
                ui::ImageModel::FromVectorIcon(kLocationApproximateCustomIcon,
                                               gfx::kPlaceholderColor,
                                               kAccuracyIconSize),
                ui::ImageModel::FromVectorIcon(
                    kLocationApproximateDarkCustomIcon, gfx::kPlaceholderColor,
                    kAccuracyIconSize),
                IDS_PERMISSION_ALLOW_APPROXIMATE_GEO,
                IDS_PERMISSION_ALLOW_APPROXIMATE_GEO_DESCRIPTION,
                kGeolocationAccuracyGroupId, /*pos_in_set=*/2,
                kAccuracyOptionCount))
            ->radio_button();

    if (delegate()->GetInitialGeolocationAccuracySelection() ==
        GeolocationAccuracy::kApproximate) {
      approximate_radio_button_->SetChecked(true);
    } else {
      precise_radio_button_->SetChecked(true);
    }
    return;
  }

  auto* line_container = AddChildViewAt(std::make_unique<views::View>(), index);
  line_container->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal,
      gfx::Insets::VH(0, provider->GetDistanceMetric(
                             DISTANCE_SUBSECTION_HORIZONTAL_INDENT)),
      provider->GetDistanceMetric(
          DISTANCE_PERMISSION_PROMPT_HORIZONTAL_ICON_LABEL_PADDING)));

  auto* icon = line_container->AddChildView(
      std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
          permissions::GetIconId(request->request_type()), ui::kColorIcon,
          kPermissionIconSize)));
  icon->SetVerticalAlignment(views::ImageView::Alignment::kCenter);

  auto* label = line_container->AddChildView(
      std::make_unique<views::Label>(request->GetMessageTextFragment()));
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetMultiLine(true);

#if !BUILDFLAG(IS_CHROMEOS)
  if (request->request_type() == permissions::RequestType::kMicStream) {
    mic_permission_label_ = label;
  } else if (request->request_type() ==
             permissions::RequestType::kCameraStream) {
    camera_permission_label_ = label;
  } else if (request->request_type() ==
             permissions::RequestType::kCameraPanTiltZoom) {
    ptz_camera_permission_label_ = label;
  }
#endif

  label->SetTextStyle(views::style::STYLE_BODY_3);
  label->SetEnabledColor(kColorPermissionPromptRequestText);

  if (index == 0u) {
    line_container->SetProperty(
        views::kMarginsKey, gfx::Insets().set_top(kPermissionBodyTopMargin));
  }
}

void PermissionPromptBubbleOneOriginView::MaybeAddMediaPreview(size_t index) {
#if !BUILDFLAG(IS_CHROMEOS)
  if (!camera_permission_label_ && !mic_permission_label_ &&
      !ptz_camera_permission_label_) {
    return;
  }

  if (!PermissionPromptBaseView::MaybeAddMediaPreview(index)) {
    return;
  }

  auto* cached_device_info = media_effects::MediaDeviceInfo::GetInstance();
  devices_observer_.Observe(cached_device_info);
  if (camera_permission_label_ || ptz_camera_permission_label_) {
    // Initialize camera label with the current number of cached video devices.
    OnVideoDevicesChanged(cached_device_info->GetVideoDeviceInfos());
  }
  if (mic_permission_label_) {
    // Initialize mic label with the current number of cached audio devices.
    OnAudioDevicesChanged(cached_device_info->GetAudioDeviceInfos());
  }
#endif
}

#if !BUILDFLAG(IS_CHROMEOS)
void PermissionPromptBubbleOneOriginView::OnAudioDevicesChanged(
    const std::optional<std::vector<media::AudioDeviceDescription>>&
        device_infos) {
  if (!mic_permission_label_ || !device_infos) {
    return;
  }

  const auto real_device_names =
      media_effects::GetRealAudioDeviceNames(device_infos.value());

  mic_permission_label_->SetText(l10n_util::GetStringFUTF16(
      IDS_MEDIA_CAPTURE_AUDIO_ONLY_PERMISSION_FRAGMENT_WITH_COUNT,
      base::NumberToString16(real_device_names.size())));

  mic_permission_label_->SetCustomTooltipText(
      base::UTF8ToUTF16(base::JoinString(real_device_names, "\n")));
}

void PermissionPromptBubbleOneOriginView::OnVideoDevicesChanged(
    const std::optional<std::vector<media::VideoCaptureDeviceInfo>>&
        device_infos) {
  bool have_any_camera_label =
      ptz_camera_permission_label_ || camera_permission_label_;
  if (!have_any_camera_label || !device_infos) {
    return;
  }

  auto camera_label = camera_permission_label_;
  auto message_id = IDS_MEDIA_CAPTURE_VIDEO_ONLY_PERMISSION_FRAGMENT_WITH_COUNT;
  if (ptz_camera_permission_label_) {
    camera_label = ptz_camera_permission_label_;
    message_id =
        IDS_MEDIA_CAPTURE_CAMERA_PAN_TILT_ZOOM_PERMISSION_FRAGMENT_WITH_COUNT;
  }

  const auto real_device_names =
      media_effects::GetRealVideoDeviceNames(device_infos.value());
  camera_label->SetText(l10n_util::GetStringFUTF16(
      message_id, base::NumberToString16(real_device_names.size())));
  camera_label->SetCustomTooltipText(
      base::UTF8ToUTF16(base::JoinString(real_device_names, "\n")));
}
#endif
