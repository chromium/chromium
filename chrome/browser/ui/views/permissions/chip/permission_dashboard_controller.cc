// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/permissions/chip/permission_dashboard_controller.h"

#include <memory>
#include <string>

#include "base/check.h"
#include "base/time/time.h"
#include "chrome/browser/ui/content_settings/content_setting_image_model.h"
#include "chrome/browser/ui/content_settings/content_setting_image_model_states.h"
#include "chrome/browser/ui/content_settings/content_setting_image_view_delegate.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/views/content_setting_bubble_contents.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_specification.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view.h"
#include "chrome/browser/ui/views/permissions/chip/chip_controller.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_interface.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_view.h"
#include "chrome/browser/ui/views/permissions/chip/permission_dashboard_interface.h"
#include "chrome/browser/ui/views/permissions/chip/permission_prompt_chip_model.h"
#include "chrome/grit/generated_resources.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/permissions/permission_indicators_tab_data.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/permission_uma_util.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_distiller/core/url_constants.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/animation/animation.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"

namespace {

// Holds a `PermissionIndicatorsTabData` on non-tab `WebContents` (such as the
// Contextual Tasks side panel) so that per-`WebContents` verbose indicator
// state is preserved when a shared location bar switches between `WebContents`.
class FallbackPermissionIndicatorsTabData
    : public content::WebContentsUserData<FallbackPermissionIndicatorsTabData> {
 public:
  ~FallbackPermissionIndicatorsTabData() override = default;

  permissions::PermissionIndicatorsTabData* data() { return &data_; }

 private:
  friend class content::WebContentsUserData<
      FallbackPermissionIndicatorsTabData>;
  explicit FallbackPermissionIndicatorsTabData(
      content::WebContents* web_contents)
      : content::WebContentsUserData<FallbackPermissionIndicatorsTabData>(
            *web_contents),
        data_(web_contents) {}

  permissions::PermissionIndicatorsTabData data_;
  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(FallbackPermissionIndicatorsTabData);

// This method updates indicators' visibility set in
// `PageSpecificContentSettings`.
void UpdateIndicatorsVisibilityFlags(LocationBar* location_bar) {
  if (!location_bar->GetWebContents()) {
    return;
  }

  content_settings::PageSpecificContentSettings* pscs =
      content_settings::PageSpecificContentSettings::GetForFrame(
          location_bar->GetWebContents()->GetPrimaryMainFrame());

  if (!pscs) {
    return;
  }

  if (pscs->GetMicrophoneCameraState().Has(
          content_settings::PageSpecificContentSettings::kCameraAccessed)) {
    pscs->OnPermissionIndicatorShown(ContentSettingsType::MEDIASTREAM_CAMERA);
  } else {
    pscs->OnPermissionIndicatorHidden(ContentSettingsType::MEDIASTREAM_CAMERA);
  }

  if (pscs->GetMicrophoneCameraState().Has(
          content_settings::PageSpecificContentSettings::kMicrophoneAccessed)) {
    pscs->OnPermissionIndicatorShown(ContentSettingsType::MEDIASTREAM_MIC);
  } else {
    pscs->OnPermissionIndicatorHidden(ContentSettingsType::MEDIASTREAM_MIC);
  }

  bool should_show_sensors =
      (pscs->active_available_sensors() > 0) ||
      (pscs->IsContentBlocked(ContentSettingsType::SENSORS) &&
       pscs->is_any_requested_sensor_available());
  if (should_show_sensors) {
    pscs->OnPermissionIndicatorShown(ContentSettingsType::SENSORS);
  } else {
    pscs->OnPermissionIndicatorHidden(ContentSettingsType::SENSORS);
  }
}

// Returns `true` if there is misalignment in Camera & Mic usage and displayed
// indicators.
bool ShouldExpandChipIndicator(
    content_settings::PageSpecificContentSettings* pscs) {
  if (pscs->GetMicrophoneCameraState().Has(
          content_settings::PageSpecificContentSettings::kCameraAccessed) &&
      pscs->GetMicrophoneCameraState().Has(
          content_settings::PageSpecificContentSettings::kMicrophoneAccessed) &&
      pscs->IsIndicatorVisible(ContentSettingsType::MEDIASTREAM_CAMERA) &&
      pscs->IsIndicatorVisible(ContentSettingsType::MEDIASTREAM_MIC)) {
    return false;
  }

  if (pscs->GetMicrophoneCameraState().Has(
          content_settings::PageSpecificContentSettings::kCameraAccessed) &&
      pscs->IsIndicatorVisible(ContentSettingsType::MEDIASTREAM_CAMERA)) {
    return false;
  }

  if (pscs->GetMicrophoneCameraState().Has(
          content_settings::PageSpecificContentSettings::kMicrophoneAccessed) &&
      pscs->IsIndicatorVisible(ContentSettingsType::MEDIASTREAM_MIC)) {
    return false;
  }

  if (pscs->active_available_sensors() > 0 &&
      pscs->IsIndicatorVisible(ContentSettingsType::SENSORS)) {
    return false;
  }

  return true;
}

permissions::PermissionIndicatorsTabData::IndicatorsType GetIndicatorsType(
    const ContentSettingImageModel* indicator_model) {
  switch (indicator_model->image_type()) {
    case ContentSettingImageModel::ImageType::kSensors:
      return indicator_model->is_blocked()
                 ? permissions::PermissionIndicatorsTabData::IndicatorsType::
                       kSensorsBlocked
                 : permissions::PermissionIndicatorsTabData::IndicatorsType::
                       kSensors;
    case ContentSettingImageModel::ImageType::kMediaStream:
      return indicator_model->is_blocked()
                 ? permissions::PermissionIndicatorsTabData::IndicatorsType::
                       kMediaStreamBlocked
                 : permissions::PermissionIndicatorsTabData::IndicatorsType::
                       kMediaStream;
    default:
      NOTREACHED();
  }
}

void RecordIndicators(ContentSettingImageModel* indicator_model,
                      content_settings::PageSpecificContentSettings* pscs,
                      bool clicked) {
  std::set<ContentSettingsType> permissions;
  if (pscs->GetMicrophoneCameraState().Has(
          content_settings::PageSpecificContentSettings::kCameraAccessed)) {
    permissions.insert(ContentSettingsType::MEDIASTREAM_CAMERA);
  }
  if (pscs->GetMicrophoneCameraState().Has(
          content_settings::PageSpecificContentSettings::kMicrophoneAccessed)) {
    permissions.insert(ContentSettingsType::MEDIASTREAM_MIC);
  }
  if ((pscs->active_available_sensors() > 0) ||
      (pscs->IsContentBlocked(ContentSettingsType::SENSORS) &&
       pscs->is_any_requested_sensor_available())) {
    permissions.insert(ContentSettingsType::SENSORS);
  }

  permissions::PermissionUmaUtil::RecordActivityIndicator(
      permissions, indicator_model->is_blocked(),
      indicator_model->blocked_on_system_level(), clicked);
}

// If permission request chip is visible, the indicator's verbose state (the
// expand animation) should be suppressed.
bool SuppressVerboseState(ChipController* request_chip_controller) {
  if (!request_chip_controller->IsPermissionPromptChipVisible()) {
    return false;
  }

  PermissionPromptChipModel* prompt_model =
      request_chip_controller->permission_prompt_model();

  if (!prompt_model) {
    return false;
  }

  ContentSettingsType prompt_type = prompt_model->content_settings_type();

  // If currently displayed permission request chip is not for media
  // or sensor permissions, the expand animation should be suppressed.
  if (prompt_type != ContentSettingsType::MEDIASTREAM_CAMERA &&
      prompt_type != ContentSettingsType::MEDIASTREAM_MIC &&
      prompt_type != ContentSettingsType::SENSORS) {
    return true;
  }

  std::optional<permissions::PermissionRequestManager*> prm =
      request_chip_controller->active_permission_request_manager();

  // If there are pending permission requests in `PermissionRequestManager`,
  // then the expand animation should be suppressed.
  return prm.has_value() && prm.value()->has_pending_requests();
}

// Highlights the indicator chip while `bubble` is showing. If the location bar
// has its own element context (e.g. a WebUI toolbar in the side panel), look
// the chip up there. Otherwise, the ID would be resolved in the browser
// window's context and could highlight the main toolbar's indicator chip.
void HighlightIndicatorChip(views::BubbleDialogDelegate& bubble,
                            const LocationBar& location_bar) {
  if (ui::ElementContext context = location_bar.GetElementContext()) {
    bubble.SetHighlightedElement(PermissionChipView::kIndicatorChipElementId,
                                 context);
  } else {
    bubble.SetHighlightedElement(PermissionChipView::kIndicatorChipElementId);
  }
}
}  // namespace

PermissionDashboardController::PermissionDashboardController(
    LocationBar* location_bar,
    ContentSettingImageViewDelegate* content_settings_image_delegate,
    PermissionDashboardInterface* permission_dashboard)
    : location_bar_(location_bar),
      content_setting_image_delegate_(content_settings_image_delegate),
      permission_dashboard_(permission_dashboard) {
  request_chip_controller_ = std::make_unique<ChipController>(
      location_bar, content_setting_image_delegate_,
      permission_dashboard_->GetRequestChip(), permission_dashboard_, this);
  observation_.Observe(permission_dashboard_->GetIndicatorChip());

  permission_dashboard->GetIndicatorChip()->SetPressedCallback(
      base::BindRepeating(
          &PermissionDashboardController::OnIndicatorsChipButtonPressed,
          weak_factory_.GetWeakPtr()));
  permission_dashboard->SetVisible(false);
}

PermissionDashboardController::~PermissionDashboardController() = default;

bool PermissionDashboardController::Update(
    ContentSettingImageModel* indicator_model) {
  CHECK(indicator_model);

  indicator_model->Update(
      content_setting_image_delegate_->ShouldHideContentSettingImage()
          ? nullptr
          : location_bar_->GetWebContents());

  PermissionChipInterface* indicator_chip =
      permission_dashboard_->GetIndicatorChip();

  // This method can be called multiple times. If the indicator's model is not
  // visible, then we need to hide the indicators. It can happen in two
  // scenarios:
  // 1. The indicator's model is not visible, but the chip is visible. In this
  // case we need to hide the indicators.
  // 2. The indicator's model is not visible, and the chip is not visible. In
  // this case we can return early.
  if (!indicator_model->is_visible()) {
    if (!indicator_chip->GetVisible()) {
      return false;
    }

    // When `WebContents` is nullptr, `indicator_model->is_visible()` is always
    // false.
    if (!location_bar_->GetWebContents()) {
      HideIndicators();
      return true;
    }

    // In case `GetPrimaryMainFrame()` changed, we should immediately hide
    // indicators without the collapse animation.
    bool same_frame =
        main_frame_id_ ==
        location_bar_->GetWebContents()->GetPrimaryMainFrame()->GetGlobalId();

    if (is_verbose_ && same_frame) {
      // At first show the collapse animation and then hide indicators.
      Collapse(/*hide=*/true);
    } else {
      HideIndicators();
    }

    return true;
  }

  content_setting_image_model_ = indicator_model;
  // Save the currently displayed frame id to avoid unnecessary animation if the
  // main frame gets changed.
  main_frame_id_ =
      location_bar_->GetWebContents()->GetPrimaryMainFrame()->GetGlobalId();
  permission_dashboard_->SetVisible(true);

  // Always update the icon and the message as they may change based on used
  // permissions.
  indicator_chip->SetChipIcon(indicator_model->icon());
  indicator_chip->SetMessage(GetIndicatorTitle(indicator_model));

  blocked_on_system_level_ = indicator_model->blocked_on_system_level();
  if (indicator_model->is_blocked()) {
    indicator_chip->SetTheme(
        indicator_model->blocked_on_system_level()
            ? PermissionChipTheme::kOnSystemBlockedActivityIndicator
            : PermissionChipTheme::kBlockedActivityIndicator);
  } else {
    indicator_chip->SetTheme(PermissionChipTheme::kInUseActivityIndicator);
  }

  if (request_chip_controller_->is_confirmation_showing()) {
    request_chip_controller_->ResetPermissionPromptChip();
  }

  content_settings::PageSpecificContentSettings* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          location_bar_->GetWebContents()->GetPrimaryMainFrame());

  // Clear ignored state before showing the chip so `View::SetVisible(true)`
  // does not see `!IsAccessibilityFocusable()` and spuriously advance focus.
  indicator_chip->SetAccessibilityIgnored(false);
  indicator_chip->SetVisible(true);

  if (ShouldExpandChipIndicator(content_settings)) {
    is_verbose_ = false;
    if (SuppressVerboseState(request_chip_controller())) {
      // Permission request chip is visible it was drawn without a divider.
      // The divider will be automatically added because of the
      // ChildVisibilityChanged observer.
    } else {
      // Suppress LHS indicator's verbose animation if it was already displayed.
      // Blocked on the system level is an error case and should always be
      // animated.
      const permissions::PermissionIndicatorsTabData*
          permission_indicators_tab_data = GetPermissionIndicatorsTabData();
      const permissions::PermissionIndicatorsTabData::IndicatorsType type =
          GetIndicatorsType(indicator_model);
      if (permission_indicators_tab_data &&
          permission_indicators_tab_data->IsVerboseIndicatorAllowed(type)) {
        indicator_chip->ResetAnimation(
            PermissionChipInterface::AnimationState::kCollapsed);
        indicator_chip->AnimateExpand(
            gfx::Animation::RichAnimationDuration(base::Milliseconds(350)));
      }
    }
  }

  UpdateIndicatorsVisibilityFlags(location_bar_);

  // Set the tooltip and accessible name regardless of
  // `ShouldNotifyAccessibility()` so task or tab switches on shared WebUI chips
  // always reflect the active `WebContents`'s indicator rather than retaining a
  // previous page's label or falling back to a generic short title (e.g. "Not
  // allowed").
  indicator_chip->SetTooltipText(indicator_model->get_tooltip());
  const std::u16string name =
      indicator_model->AccessibilityAnnouncementStringId()
          ? l10n_util::GetStringUTF16(
                indicator_model->AccessibilityAnnouncementStringId())
          : std::u16string();
  if (!name.empty()) {
    indicator_chip->SetAccessibilityName(name);
  }

  content::WebContents* web_contents = location_bar_->GetWebContents();
  if (indicator_model->ShouldNotifyAccessibility(web_contents)) {
    ContentSettingImageModelStates* states =
        ContentSettingImageModelStates::Get(web_contents);
    if (!states->IconShownRecorded(indicator_model->image_type())) {
      RecordIndicators(indicator_model, content_settings, /*clicked=*/false);
      states->SetIconShownRecorded(indicator_model->image_type(), true);
    }

    if (location_bar_->CanAnnounceAlert()) {
      indicator_chip->AnnounceAlert(
          location_bar_->ShouldAnnounceAddressBarHint()
              ? l10n_util::GetStringFUTF16(
                    IDS_A11Y_INDICATORS_ANNOUNCEMENT, name,
                    l10n_util::GetStringUTF16(IDS_A11Y_OMNIBOX_CHIP_HINT))
              : name);
      indicator_model->AccessibilityWasNotified(web_contents);
    }
  }

  return true;
}

void PermissionDashboardController::DoNotCollapseForTesting() {
  do_no_collapse_for_testing_ = true;
  content_settings::PageSpecificContentSettings::
      SetIgnoreBlockedMediaIndicatorTimerForTesting(true);
}

void PermissionDashboardController::OnChipVisibilityChanged(bool is_visible) {}

void PermissionDashboardController::OnExpandAnimationEnded() {
  if (!location_bar_->GetWebContents()) {
    HideIndicators();
    return;
  }

  is_verbose_ = true;

  UpdateIndicatorsVisibilityFlags(location_bar_);

  StartCollapseTimer();
}

void PermissionDashboardController::OnCollapseAnimationEnded() {
  if (!location_bar_->GetWebContents()) {
    HideIndicators();
    return;
  }

  permissions::PermissionIndicatorsTabData* permission_indicators_tab_data =
      GetPermissionIndicatorsTabData();

  if (permission_indicators_tab_data && content_setting_image_model_) {
    permissions::PermissionIndicatorsTabData::IndicatorsType type =
        GetIndicatorsType(content_setting_image_model_);
    permission_indicators_tab_data->SetVerboseIndicatorDisplayed(type);
  }

  is_verbose_ = false;
  content_settings::PageSpecificContentSettings* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          location_bar_->GetWebContents()->GetPrimaryMainFrame());
  if (!content_settings || !content_settings->IsAnyIndicatorVisible(
                               {ContentSettingsType::MEDIASTREAM_CAMERA,
                                ContentSettingsType::MEDIASTREAM_MIC,
                                ContentSettingsType::SENSORS})) {
    HideIndicators();
  }
}

void PermissionDashboardController::OnMousePressed() {
  page_info_bubble_suppressor_.OnMousePressed();
}

bool PermissionDashboardController::SuppressVerboseIndicator() {
  if (collapse_timer_.IsRunning()) {
    collapse_timer_.FireNow();
    return true;
  }

  return false;
}

bool PermissionDashboardController::IsPermissionPromptChipVisible() const {
  return request_chip_controller_ &&
         request_chip_controller_->IsPermissionPromptChipVisible();
}

void PermissionDashboardController::StartCollapseTimer() {
  if (do_no_collapse_for_testing_) {
    return;
  }

  collapse_timer_.Start(FROM_HERE, base::Seconds(4),
                        base::BindOnce(&PermissionDashboardController::Collapse,
                                       weak_factory_.GetWeakPtr(),
                                       /*hide=*/false));
}

void PermissionDashboardController::Collapse(bool hide) {
  if (do_no_collapse_for_testing_ && !hide) {
    return;
  }
  if (hide) {
    UpdateIndicatorsVisibilityFlags(location_bar_);
  }
  if (!permission_dashboard_->GetIndicatorChip()->IsAnimating()) {
    permission_dashboard_->GetIndicatorChip()->AnimateCollapse(
        gfx::Animation::RichAnimationDuration(base::Milliseconds(250)));
  }
}

void PermissionDashboardController::HideIndicators() {
  collapse_timer_.Stop();
  permission_dashboard_->GetIndicatorChip()->ResetAnimation(
      PermissionChipInterface::AnimationState::kCollapsed);
  is_verbose_ = false;
  permission_dashboard_->GetIndicatorChip()->SetAccessibilityName(
      std::u16string());
  permission_dashboard_->GetIndicatorChip()->SetAccessibilityIgnored(true);
  permission_dashboard_->GetIndicatorChip()->SetVisible(false);
  content_setting_image_model_ = nullptr;

  // This method hides the indicator chip. If the request chip is not visible,
  // then hide the parent permission_dashboard_ view as well.
  if (!permission_dashboard_->GetRequestChip()->GetVisible()) {
    permission_dashboard_->SetVisible(false);
  }

  // If blocked on the system level, then the indicators will not be shown as
  // blocked in PSCS. Reset them manually.
  if (blocked_on_system_level_ && location_bar_->GetWebContents()) {
    content_settings::PageSpecificContentSettings* pscs =
        content_settings::PageSpecificContentSettings::GetForFrame(
            location_bar_->GetWebContents()->GetPrimaryMainFrame());
    if (!pscs) {
      return;
    }

    if (pscs->GetMicrophoneCameraState().Has(
            content_settings::PageSpecificContentSettings::kCameraAccessed)) {
      pscs->OnPermissionIndicatorHidden(
          ContentSettingsType::MEDIASTREAM_CAMERA);
      pscs->ResetMediaBlockedState(ContentSettingsType::MEDIASTREAM_CAMERA,
                                   /*update_indicators=*/false);
    }

    if (pscs->GetMicrophoneCameraState().Has(
            content_settings::PageSpecificContentSettings::
                kMicrophoneAccessed)) {
      pscs->OnPermissionIndicatorHidden(ContentSettingsType::MEDIASTREAM_MIC);
      pscs->ResetMediaBlockedState(ContentSettingsType::MEDIASTREAM_MIC,
                                   /*update_indicators=*/false);
    }
  }

  UpdateIndicatorsVisibilityFlags(location_bar_);
}

void PermissionDashboardController::ShowBubble() {
  content::WebContents* web_contents = location_bar_->GetWebContents();
  if (web_contents && !page_info_bubble_suppressor_.IsShowing()) {
    std::unique_ptr<ContentSettingBubbleModel> bubble_model =
        content_setting_image_model_->CreateBubbleModel(
            content_setting_image_delegate_
                ->GetContentSettingBubbleModelDelegate(),
            web_contents);
    if (!bubble_model) {
      // The state backing the indicator is gone; dismiss the stale indicator
      // rather than showing an empty bubble.
      HideIndicators();
      return;
    }
    views::BubbleAnchor anchor =
        permission_dashboard_->GetIndicatorChip()->GetAnchor();
    if (anchor.IsNull()) {
      return;
    }
    ContentSettingBubbleContents* bubble_view_ =
        new ContentSettingBubbleContents(std::move(bubble_model), web_contents,
                                         anchor, views::BubbleBorder::TOP_LEFT);
    HighlightIndicatorChip(*bubble_view_, *location_bar_);
    views::Widget* bubble_widget =
        views::BubbleDialogDelegateView::CreateBubble(bubble_view_);
    bubble_widget->Show();
    content_setting_image_delegate_->OnContentSettingImageBubbleShown(
        content_setting_image_model_->image_type());
  }
}

void PermissionDashboardController::ShowPageInfoDialog(
    bool is_pointer_interaction) {
  content::WebContents* contents = location_bar_->GetWebContents();
  if (!contents) {
    return;
  }

  content::NavigationEntry* entry = contents->GetController().GetVisibleEntry();
  if (entry->IsInitialEntry()) {
    return;
  }

  // If PageInfo already opened, close it and return.
  // Under a normal mouse click flow the PageInfo dialog will be closed on a
  // focus lost event. But tests and maybe some UI automation tools have
  // different mouse click event propagation flow. In other words the mouse
  // click listener will be called before the PageInfo dialog receives a focus
  // change event. Hence the dialog will not be closed on time.
  if (page_info_bubble_suppressor_.IsShowing()) {
    page_info_bubble_suppressor_.Close(
        views::Widget::ClosedReason::kUnspecified);
    return;
  }

  if (page_info_bubble_suppressor_.ShouldSuppressBubbleShow(
          is_pointer_interaction)) {
    return;
  }

  views::BubbleAnchor anchor = permission_dashboard_->GetAnchor();
  if (anchor.IsNull()) {
    return;
  }

  std::unique_ptr<PageInfoBubbleSpecification> specification =
      PageInfoBubbleSpecification::Builder(anchor,
                                           contents->GetTopLevelNativeWindow(),
                                           contents, entry->GetVirtualURL())
          .Build();
  location_bar_->ConfigurePageInfoBubbleSpecification(*specification);

  views::BubbleDialogDelegateView* const bubble =
      PageInfoBubbleView::CreatePageInfoBubble(std::move(specification));
  HighlightIndicatorChip(*bubble, *location_bar_);
  bubble->GetWidget()->Show();
  page_info_bubble_suppressor_.Observe(bubble->GetWidget());
}

void PermissionDashboardController::OnIndicatorsChipButtonPressed(
    bool is_pointer_interaction) {
  content::WebContents* contents = location_bar_->GetWebContents();
  if (!contents) {
    return;
  }

  content::NavigationEntry* entry = contents->GetController().GetVisibleEntry();
  if (entry->IsInitialEntry()) {
    return;
  }

  GURL url = entry->GetVirtualURL();

  if (PageInfo::IsFileOrInternalPage(url) ||
      url.SchemeIs(content_settings::kExtensionScheme) ||
      url.SchemeIs(web_distiller::kWebDistillerScheme)) {
    ShowBubble();
  } else {
    ShowPageInfoDialog(is_pointer_interaction);
  }

  if (content_setting_image_model_) {
    content_settings::PageSpecificContentSettings* pscs =
        content_settings::PageSpecificContentSettings::GetForFrame(
            location_bar_->GetWebContents()->GetPrimaryMainFrame());
    if (!pscs) {
      return;
    }

    RecordIndicators(content_setting_image_model_, pscs, /*clicked=*/true);
  }
}

std::u16string PermissionDashboardController::GetIndicatorTitle(
    ContentSettingImageModel* model) {
  switch (model->image_type()) {
    case ContentSettingImageModel::ImageType::kSensors:
      return GetSensorsIndicatorTitle(model);
    case ContentSettingImageModel::ImageType::kMediaStream:
      return GetMediaStreamIndicatorTitle(model);
    default:
      DUMP_WILL_BE_NOTREACHED();
      return std::u16string();
  }
}

std::u16string PermissionDashboardController::GetSensorsIndicatorTitle(
    ContentSettingImageModel* model) {
  if (model->is_blocked()) {
    return l10n_util::GetStringUTF16(IDS_SENSORS_BLOCKED);
  }
  return l10n_util::GetStringUTF16(IDS_SENSORS_IN_USE);
}

std::u16string PermissionDashboardController::GetMediaStreamIndicatorTitle(
    ContentSettingImageModel* model) {
  content_settings::PageSpecificContentSettings* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          location_bar_->GetWebContents()->GetPrimaryMainFrame());
  if (!content_settings) {
    return std::u16string();
  }

  content_settings::PageSpecificContentSettings::MicrophoneCameraState state =
      content_settings->GetMicrophoneCameraState();

  if (model->blocked_on_system_level()) {
    const bool camera_blocked =
        model->IsBlockedOnSystemLevel(ContentSettingsType::MEDIASTREAM_CAMERA);
    const bool mic_blocked =
        model->IsBlockedOnSystemLevel(ContentSettingsType::MEDIASTREAM_MIC);
    if (camera_blocked && mic_blocked) {
      return l10n_util::GetStringUTF16(IDS_CAMERA_MICROPHONE_CANNOT_ACCESS);
    }

    if (camera_blocked) {
      return l10n_util::GetStringUTF16(IDS_CAMERA_CANNOT_ACCESS);
    }

    if (mic_blocked) {
      return l10n_util::GetStringUTF16(IDS_MICROPHONE_CANNOT_ACCESS);
    }
  }

  if (model->is_blocked()) {
    if (state.Has(content_settings::PageSpecificContentSettings::
                      kMicrophoneAccessed) &&
        state.Has(
            content_settings::PageSpecificContentSettings::kCameraAccessed)) {
      return l10n_util::GetStringUTF16(IDS_MICROPHONE_CAMERA_NOT_ALLOWED);
    }

    if (state.Has(
            content_settings::PageSpecificContentSettings::kCameraAccessed)) {
      return l10n_util::GetStringUTF16(IDS_CAMERA_NOT_ALLOWED);
    }

    if (state.Has(content_settings::PageSpecificContentSettings::
                      kMicrophoneAccessed)) {
      return l10n_util::GetStringUTF16(IDS_MICROPHONE_NOT_ALLOWED);
    }

    DUMP_WILL_BE_NOTREACHED();
    return std::u16string();
  }

  if (state.Has(
          content_settings::PageSpecificContentSettings::kMicrophoneAccessed) &&
      state.Has(
          content_settings::PageSpecificContentSettings::kCameraAccessed)) {
    return l10n_util::GetStringUTF16(IDS_MICROPHONE_CAMERA_IN_USE);
  }
  if (state.Has(
          content_settings::PageSpecificContentSettings::kCameraAccessed)) {
    return l10n_util::GetStringUTF16(IDS_CAMERA_IN_USE);
  }
  if (state.Has(
          content_settings::PageSpecificContentSettings::kMicrophoneAccessed)) {
    return l10n_util::GetStringUTF16(IDS_MICROPHONE_IN_USE);
  }

  NOTREACHED();
}

permissions::PermissionIndicatorsTabData*
PermissionDashboardController::GetPermissionIndicatorsTabData() {
  content::WebContents* web_contents = location_bar_->GetWebContents();
  if (!web_contents) {
    return nullptr;
  }
  // For regular browser tabs, use the tab-scoped `PermissionIndicatorsTabData`
  // owned by `TabFeatures`.
  if (tabs::TabInterface* tab =
          tabs::TabInterface::MaybeGetFromContents(web_contents)) {
    return permissions::PermissionIndicatorsTabData::From(tab);
  }
  // Non-tab `WebContents` (e.g. side panels) do not have a `TabInterface`.
  // Attach `PermissionIndicatorsTabData` to the `WebContents` so indicator
  // state persists across task switches for the lifetime of that `WebContents`.
  return FallbackPermissionIndicatorsTabData::GetOrCreateForWebContents(
             web_contents)
      ->data();
}
