// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate.h"

#include <algorithm>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/notreached.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/strings/grit/components_strings.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/web_modal/web_contents_modal_dialog_manager_delegate.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/color_utils.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/bounds_animator.h"
#include "ui/views/border.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/controls/textarea/textarea.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/layout/table_layout_view.h"
#include "ui/views/window/non_client_view.h"

namespace enterprise_connectors {

namespace {

constexpr base::TimeDelta kResizeAnimationDuration = base::Milliseconds(100);

constexpr gfx::Insets kSideImageInsets(8);

constexpr int kLineHeight = 20;
constexpr int kSideImageSize = 24;
constexpr int kPaddingBeforeBypassJustification = 16;
constexpr int kMessageAndIconRowLeadingPadding = 32;
constexpr int kMessageAndIconRowTrailingPadding = 48;
constexpr int kSideIconBetweenChildSpacing = 16;
constexpr int kContentsBottomPadding = 10;
constexpr int kExtraSpaceAboveButtons = 16;
constexpr int kSideIconColumnWidth = kMessageAndIconRowLeadingPadding +
                                     kSideImageInsets.width() + kSideImageSize +
                                     kSideIconBetweenChildSpacing;

// Padding around a message in a scroll view, so the focus ring, which is drawn
// inside the scroll view, doesn't touch the text: the ring's inset and
// thickness, plus a gap of the same thickness.
constexpr int kMessagePadding =
    static_cast<int>(3 * views::FocusRing::kDefaultHaloThickness);

// The fewest lines of a scrolling message to keep visible when the dialog is
// shortened to fit in the browser window.
constexpr int kMinVisibleMessageLines = 3;

int GetMaxMessageHeight() {
  return views::LayoutProvider::Get()->GetDistanceMetric(
      views::DISTANCE_MODAL_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT);
}

}  // namespace

// static
std::unique_ptr<ContentAnalysisDialogDelegateBase>
ContentAnalysisDialogDelegateBase::Create(
    ContentAnalysisDelegateBase* delegate,
    content::WebContents::Getter web_contents_getter,
    bool is_cloud,
    DeepScanAccessPoint access_point,
    int files_count,
    FinalContentAnalysisResult final_result) {
  return std::make_unique<ContentAnalysisDialogDelegate>(
      delegate, std::move(web_contents_getter), is_cloud, access_point,
      files_count, final_result);
}

ContentAnalysisDialogDelegate::ContentAnalysisDialogDelegate(
    ContentAnalysisDelegateBase* delegate,
    content::WebContents::Getter web_contents_getter,
    bool is_cloud,
    DeepScanAccessPoint access_point,
    int files_count,
    FinalContentAnalysisResult final_result)
    : ContentAnalysisDialogDelegateBase(delegate,
                                        std::move(web_contents_getter),
                                        is_cloud,
                                        access_point,
                                        files_count,
                                        final_result) {
  set_fixed_width(views::LayoutProvider::Get()->GetDistanceMetric(
      views::DISTANCE_MODAL_DIALOG_PREFERRED_WIDTH));
  SetOwnershipOfNewWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);

  SetupButtons();

  if (is_warning() && bypass_requires_justification()) {
    bypass_justification_text_length_->SetEnabledColor(
        bypass_justification_text_length_->GetColorProvider()->GetColor(
            ui::kColorAlertHighSeverity));
  }
}

ContentAnalysisDialogDelegate::~ContentAnalysisDialogDelegate() {
  if (bypass_justification_) {
    bypass_justification_->SetController(nullptr);
  }
  Shutdown();
  widget_.reset();
}

bool ContentAnalysisDialogDelegate::CanShowDialog() {
  // A null `WebContentsModalDialogManager` indicates that `web_contents`
  // doesn't correspond to a browser tab (ex: an extension background page
  // reading the clipboard), so no tab-modal dialog can be shown.
  content::WebContents* web_contents = web_contents_getter().Run();
  return web_contents &&
         web_modal::WebContentsModalDialogManager::FromWebContents(
             web_contents);
}

void ContentAnalysisDialogDelegate::ShowDialog(CloseCallback on_closed) {
  CHECK(!widget_);
  content::WebContents* web_contents = web_contents_getter().Run();
  CHECK(web_contents);
  web_contents = constrained_window::GetTopLevelWebContents(web_contents);
  widget_ = base::WrapUnique(
      constrained_window::CreateWebModalDialogViews(this, web_contents));
  CHECK_EQ(widget_->ownership(), views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget_->MakeCloseSynchronous(
      base::BindOnce(&ContentAnalysisDialogDelegate::OnWidgetClosed,
                     weak_ptr_factory_.GetWeakPtr(), std::move(on_closed)));
  // Fit the dialog to the browser window before showing it so it opens at its
  // final size instead of resizing after becoming visible.
  FitDialogToWindow(/*update_position=*/false);
  constrained_window::ShowModalDialog(widget_->GetNativeWindow(), web_contents);
  widget_->Activate();
}

bool ContentAnalysisDialogDelegate::IsDialogShowing() const {
  return !!widget_;
}

void ContentAnalysisDialogDelegate::CancelDialogForTesting() {
  CancelDialog();
}

void ContentAnalysisDialogDelegate::AcceptDialogForTesting() {
  AcceptDialog();
}

void ContentAnalysisDialogDelegate::SetJustificationForTesting(
    const std::u16string& text) {
  CHECK(bypass_justification_);
  bypass_justification_->SetText(std::u16string());
  if (text.empty()) {
    ContentsChanged(bypass_justification_, text);
  } else {
    bypass_justification_->InsertOrReplaceText(text);
  }
}

void ContentAnalysisDialogDelegate::OnWidgetClosed(
    CloseCallback on_closed,
    views::Widget::ClosedReason reason) {
  CloseReason close_reason;
  switch (reason) {
    case views::Widget::ClosedReason::kAcceptButtonClicked:
      close_reason = CloseReason::kAccepted;
      break;
    case views::Widget::ClosedReason::kCancelButtonClicked:
      close_reason = CloseReason::kCancelled;
      break;
    default:
      close_reason = CloseReason::kOther;
      break;
  }

  // Running `on_closed` may delete `this`, so nothing should be done after.
  std::move(on_closed).Run(close_reason);
}

std::u16string ContentAnalysisDialogDelegate::GetWindowTitle() const {
  return std::u16string();
}

bool ContentAnalysisDialogDelegate::ShouldShowCloseButton() const {
  return false;
}

ui::mojom::ModalType ContentAnalysisDialogDelegate::GetModalType() const {
  return ui::mojom::ModalType::kChild;
}

views::View* ContentAnalysisDialogDelegate::GetContentsView() {
  if (!contents_view_) {
    DVLOG(1) << __func__ << ": first time";
    contents_view_ = new views::BoxLayoutView();  // Owned by caller.
    contents_view_->SetOrientation(views::BoxLayout::Orientation::kVertical);
    // Padding to distance the top image from the icon and message.
    contents_view_->SetBetweenChildSpacing(16);

    // padding to distance the message from the button(s).  When doing a cloud
    // based analysis, a top image is added to the view and the top padding
    // looks fine.  When not doing a cloud-based analysis set the top padding
    // to make things look nice.
    const bool scrollable_message =
        base::FeatureList::IsEnabled(kEnterpriseCustomMessageImprovements);
    // With the feature, add more space above the buttons, matching the extra
    // space above the primary button on the enterprise warn and block pages.
    const int bottom_padding =
        scrollable_message ? kContentsBottomPadding + kExtraSpaceAboveButtons
                           : kContentsBottomPadding;
    contents_view_->SetInsideBorderInsets(
        gfx::Insets::TLBR(is_cloud() ? 0 : 24, 0, bottom_padding, 0));

    // Add the top image for cloud-based analysis.
    if (is_cloud()) {
      image_ = contents_view_->AddChildView(
          std::make_unique<ContentAnalysisTopImageView>(this));
    }

    // Create message area layout.
    contents_layout_ = contents_view_->AddChildView(
        std::make_unique<views::TableLayoutView>());
    contents_layout_
        ->AddPaddingColumn(views::TableLayout::kFixedSize,
                           kMessageAndIconRowLeadingPadding)
        .AddColumn(views::LayoutAlignment::kStart,
                   views::LayoutAlignment::kStart,
                   views::TableLayout::kFixedSize,
                   views::TableLayout::ColumnSize::kUsePreferred, 0, 0)
        .AddPaddingColumn(views::TableLayout::kFixedSize,
                          kSideIconBetweenChildSpacing)
        .AddColumn(views::LayoutAlignment::kStretch,
                   views::LayoutAlignment::kStretch, 1.0f,
                   views::TableLayout::ColumnSize::kUsePreferred, 0, 0)
        .AddPaddingColumn(views::TableLayout::kFixedSize,
                          kMessageAndIconRowTrailingPadding)
        // There is initially only 1 row in the table for the side icon and
        // message. Rows are added later when other elements are needed.
        .AddRows(1, views::TableLayout::kFixedSize);

    // Add the side icon.
    contents_layout_->AddChildView(CreateSideIcon());

    // Add the message.
    if (scrollable_message) {
      // Put the message in a scroll view, so a long custom message scrolls
      // instead of making the dialog taller than the browser window.
      message_scroll_view_ =
          contents_layout_->AddChildView(std::make_unique<views::ScrollView>());
      message_scroll_view_->ClipHeightTo(0, GetMaxMessageHeight());
      // Fade out the message where there's more text.
      message_scroll_view_->SetOverflowGradientMask(
          views::ScrollView::GradientDirection::kVertical);
      // Show the focus ring whenever the scroll view has focus. The overflow
      // gradient mask clips anything drawn outside the scroll view, so draw
      // the ring inside its bounds.
      views::FocusRing* focus_ring =
          views::FocusRing::Get(message_scroll_view_);
      focus_ring->SetHasFocusPredicate(base::BindRepeating(
          [](const views::View* view) { return view->HasFocus(); }));
      focus_ring->SetHaloInset(views::FocusRing::kDefaultHaloThickness);
      message_ = message_scroll_view_->SetContents(
          std::make_unique<views::StyledLabel>());
      message_->SetBorder(
          views::CreateEmptyBorder(gfx::Insets(kMessagePadding)));
    } else {
      message_ = contents_layout_->AddChildView(
          std::make_unique<views::StyledLabel>());
    }
    message_->SetText(GetDialogMessage());
    message_->SetLineHeight(kLineHeight);
    message_->SizeToFit(GetMessageWidth());
    message_->SetHorizontalAlignment(gfx::ALIGN_LEFT);

    if (!is_pending()) {
      UpdateDialogAppearance();
    }
    UpdateMessageScrollViewFocus();
  }

  return contents_view_;
}

int ContentAnalysisDialogDelegate::GetTopImageId() const {
  if (color_utils::IsDark(contents_view_->GetColorProvider()->GetColor(
          ui::kColorDialogBackground))) {
    switch (dialog_state()) {
      case State::PENDING:
        return IDR_UPLOAD_SCANNING_DARK;
      case State::SUCCESS:
        return IDR_UPLOAD_SUCCESS_DARK;
      case State::FAILURE:
      case State::FORCE_SAVE_TO_CLOUD:
        return IDR_UPLOAD_VIOLATION_DARK;
      case State::WARNING:
        return IDR_UPLOAD_WARNING_DARK;
    }
  } else {
    switch (dialog_state()) {
      case State::PENDING:
        return IDR_UPLOAD_SCANNING;
      case State::SUCCESS:
        return IDR_UPLOAD_SUCCESS;
      case State::FAILURE:
      case State::FORCE_SAVE_TO_CLOUD:
        return IDR_UPLOAD_VIOLATION;
      case State::WARNING:
        return IDR_UPLOAD_WARNING;
    }
  }
}

ui::ColorId ContentAnalysisDialogDelegate::GetSideImageLogoColor() const {
  CHECK(contents_view_, base::NotFatalUntil::M161);

  switch (dialog_state()) {
    case State::PENDING:
      // In the dialog's pending state, the side image is just an enterprise
      // logo surrounded by a throbber, so we use the throbber color for it.
      return ui::kColorThrobber;
    case State::SUCCESS:
    case State::FAILURE:
    case State::WARNING:
    case State::FORCE_SAVE_TO_CLOUD:
      // In a result state, the side image is a circle colored with the result's
      // color and an enterprise logo in front of it, so the logo should have
      // the same color as the dialog's overall background.
      return ui::kColorDialogBackground;
  }
}

ui::ColorId ContentAnalysisDialogDelegate::GetSideImageBackgroundColor() const {
  CHECK(is_result(), base::NotFatalUntil::M161);
  CHECK(contents_view_, base::NotFatalUntil::M161);

  switch (dialog_state()) {
    case State::PENDING:
      NOTREACHED();
    case State::SUCCESS:
      return ui::kColorAccent;
    case State::FAILURE:
    case State::FORCE_SAVE_TO_CLOUD:
      return ui::kColorAlertHighSeverity;
    case State::WARNING:
      return ui::kColorAlertMediumSeverityIcon;
  }
}

bool ContentAnalysisDialogDelegate::is_result() const {
  return !is_pending();
}

void ContentAnalysisDialogDelegate::ContentsChanged(
    views::Textfield* sender,
    const std::u16string& new_contents) {
  if (bypass_justification_text_length_) {
    bypass_justification_text_length_->SetText(
        GetBypassJustificationLengthLabel(new_contents.size()));
  }

  if (!IsBypassJustificationLengthValid(new_contents.size())) {
    DialogDelegate::SetButtonEnabled(ui::mojom::DialogButton::kOk, false);
    if (bypass_justification_text_length_) {
      bypass_justification_text_length_->SetEnabledColor(
          bypass_justification_text_length_->GetColorProvider()->GetColor(
              ui::kColorAlertHighSeverity));
    }
  } else {
    DialogDelegate::SetButtonEnabled(ui::mojom::DialogButton::kOk, true);
    if (bypass_justification_text_length_ && justification_text_label_) {
      bypass_justification_text_length_->SetEnabledColor(
          justification_text_label_->GetEnabledColor());
    }
  }
}

void ContentAnalysisDialogDelegate::UpdateDialogAppearance() {
  CHECK(is_result(), base::NotFatalUntil::M161);

  // With kEnterpriseCustomMessageImprovements, every message, long or short,
  // is in `message_scroll_view_` and takes this path: the dialog switches to
  // the large width if the message would scroll, then is fit to the browser
  // window at its new preferred size.
  if (message_scroll_view_) {
    // Update the views for the verdict.
    UpdateViews();

    // Tell the framework the views changed.
    DialogDelegate::DialogModelChanged();
    contents_view_->InvalidateLayout();

    // Fit width and height last: preferred size includes the button row, which
    // DialogModelChanged() updates for the verdict (a success verdict removes
    // it).
    FitDialogToWindow();
    return;
  }

  // With the feature disabled, the dialog keeps its previous behavior: it only
  // grows, with an animation. Remove this and Resize() with the feature.
  int height_before = contents_view_->GetPreferredSize().height();

  UpdateViews();

  // Resize the dialog's height. This is needed since the text might take more
  // lines after changing.
  int height_after = contents_view_->GetHeightForWidth(contents_view_->width());

  int height_to_add = std::max(height_after - height_before, 0);
  if (height_to_add > 0 && GetWidget()) {
    Resize(height_to_add);
  }

  // Update the dialog.
  DialogDelegate::DialogModelChanged();
  contents_view_->InvalidateLayout();
}

void ContentAnalysisDialogDelegate::Shutdown() {
  contents_view_ = nullptr;
  image_ = nullptr;
  side_icon_image_ = nullptr;
  side_icon_spinner_ = nullptr;
  message_ = nullptr;
  message_scroll_view_ = nullptr;
  learn_more_link_ = nullptr;
  justification_text_label_ = nullptr;
  bypass_justification_ = nullptr;
  bypass_justification_text_length_ = nullptr;
  contents_layout_ = nullptr;
  bounds_animator_.reset();
  ContentAnalysisDialogDelegateBase::Shutdown();
}

std::optional<std::u16string>
ContentAnalysisDialogDelegate::GetJustification() {
  if (delegate_base()->BypassRequiresJustification() && bypass_justification_) {
    return std::u16string(bypass_justification_->GetText());
  }
  return std::nullopt;
}

void ContentAnalysisDialogDelegate::SetupButtons() {
  if (is_warning()) {
    // Include the Ok and Cancel buttons if there is a bypassable warning.
    DialogDelegate::SetButtons(
        static_cast<int>(ui::mojom::DialogButton::kCancel) |
        static_cast<int>(ui::mojom::DialogButton::kOk));
    DialogDelegate::SetDefaultButton(
        static_cast<int>(ui::mojom::DialogButton::kCancel));

    DialogDelegate::SetButtonLabel(ui::mojom::DialogButton::kCancel,
                                   GetCancelButtonText());

    DialogDelegate::SetButtonLabel(
        ui::mojom::DialogButton::kOk,
        l10n_util::GetStringUTF16(IDS_DEEP_SCANNING_DIALOG_PROCEED_BUTTON));

    if (delegate_base()->BypassRequiresJustification()) {
      DialogDelegate::SetButtonEnabled(ui::mojom::DialogButton::kOk, false);
    }
  } else if (is_failure() || is_pending()) {
    // Include the Cancel button when the scan is pending or failing.
    DialogDelegate::SetButtons(
        static_cast<int>(ui::mojom::DialogButton::kCancel));
    DialogDelegate::SetDefaultButton(
        static_cast<int>(ui::mojom::DialogButton::kNone));

    DialogDelegate::SetButtonLabel(ui::mojom::DialogButton::kCancel,
                                   GetCancelButtonText());
  } else if (is_force_save_to_cloud()) {
    DialogDelegate::SetButtons(
        static_cast<int>(ui::mojom::DialogButton::kCancel) |
        static_cast<int>(ui::mojom::DialogButton::kOk));
    DialogDelegate::SetDefaultButton(
        static_cast<int>(ui::mojom::DialogButton::kOk));

    // Do not allow overrides, since this option only applies to downloads.
    SetButtonLabel(ui::mojom::DialogButton::kCancel,
                   l10n_util::GetStringUTF16(
                       IDS_DEEP_SCANNING_DIALOG_DOWNLOADS_DISCARD_FILE_BUTTON));

    SetButtonLabel(ui::mojom::DialogButton::kOk,
                   l10n_util::GetStringUTF16(
                       IDS_DEEP_SCANNING_DIALOG_SAVE_TO_CLOUD_STORAGE_LABEL));
  } else {
    // Include no buttons otherwise.
    DialogDelegate::SetButtons(
        static_cast<int>(ui::mojom::DialogButton::kNone));
  }
}

views::ImageView* ContentAnalysisDialogDelegate::GetTopImageForTesting() const {
  return image_;
}

views::Throbber* ContentAnalysisDialogDelegate::GetSideIconSpinnerForTesting()
    const {
  return side_icon_spinner_;
}

views::StyledLabel* ContentAnalysisDialogDelegate::GetMessageForTesting()
    const {
  return message_;
}

views::ScrollView*
ContentAnalysisDialogDelegate::GetMessageScrollViewForTesting() const {
  return message_scroll_view_;
}

views::Link* ContentAnalysisDialogDelegate::GetLearnMoreLinkForTesting() const {
  return learn_more_link_;
}

views::Label*
ContentAnalysisDialogDelegate::GetBypassJustificationLabelForTesting() const {
  return justification_text_label_;
}

views::Textarea*
ContentAnalysisDialogDelegate::GetBypassJustificationTextareaForTesting()
    const {
  return bypass_justification_;
}

views::Label*
ContentAnalysisDialogDelegate::GetJustificationTextLengthForTesting() const {
  return bypass_justification_text_length_;
}

void ContentAnalysisDialogDelegate::UpdateViews() {
  CHECK(contents_view_, base::NotFatalUntil::M161);

  // Update the style of the dialog to reflect the new state.
  if (image_) {
    image_->Update();
  }

  side_icon_image_->Update();

  // There isn't always a spinner, for instance when the dialog is started in a
  // state other than the "pending" state.
  if (side_icon_spinner_ && is_result()) {
    auto spinner = side_icon_spinner_.ExtractAsDangling();
    // unique_ptr to spinner is returned from RemoveChildViewT and deleted
    spinner->parent()->RemoveChildViewT(spinner);
  }

  // Update the buttons.
  SetupButtons();

  // Update the message's text, and send an alert for screen readers since the
  // text changed.
  UpdateDialogMessage(GetDialogMessage());

  // Add bypass justification views when required on warning verdicts. The order
  // of the helper functions needs to be preserved for them to appear in the
  // correct order.
  if (is_warning() && bypass_requires_justification()) {
    AddJustificationTextLabelToDialog();
    AddJustificationTextAreaToDialog();
    AddJustificationTextLengthToDialog();
  }
}

void ContentAnalysisDialogDelegate::Resize(int height_to_add) {
  // Only resize if the dialog is updated to show a result.
  CHECK(is_result(), base::NotFatalUntil::M161);
  views::Widget* widget = GetWidget();
  CHECK(widget, base::NotFatalUntil::M161);

  gfx::Rect dialog_rect = widget->GetContentsView()->GetContentsBounds();
  int new_height = dialog_rect.height();

  // Remove the button row's height if it's removed in the success case.
  if (is_success()) {
    CHECK(contents_view_->parent(), base::NotFatalUntil::M161);
    CHECK_EQ(contents_view_->parent()->children().size(), 2ul,
             base::NotFatalUntil::M161);
    CHECK_EQ(contents_view_->parent()->children()[0], contents_view_,
             base::NotFatalUntil::M161);

    views::View* button_row_view = contents_view_->parent()->children()[1];
    new_height -= button_row_view->GetContentsBounds().height();
  }

  // Apply the message lines delta.
  new_height += height_to_add;
  dialog_rect.set_height(new_height);

  // Setup the animation.
  bounds_animator_ =
      std::make_unique<views::BoundsAnimator>(widget->GetRootView());
  bounds_animator_->SetAnimationDuration(kResizeAnimationDuration);

  CHECK(widget->GetRootView(), base::NotFatalUntil::M161);
  views::View* view_to_resize = widget->GetRootView()->children()[0];

  // Start the animation.
  bounds_animator_->AnimateViewTo(view_to_resize, dialog_rect);

  // Change the widget's size.
  gfx::Size new_size = view_to_resize->size();
  new_size.set_height(new_height);
  widget->SetSize(new_size);
}

void ContentAnalysisDialogDelegate::AddLinksToDialogMessage() {
  if (!has_custom_message_ranges()) {
    return;
  }
  content::WebContents* web_contents = web_contents_getter().Run();
  if (!web_contents) {
    return;
  }

  std::vector<std::pair<gfx::Range, GURL>> ranges =
      *(delegate_base()->GetCustomRuleMessageRanges());
  for (const auto& range : ranges) {
    if (!range.second.is_valid()) {
      continue;
    }
    message_->AddStyleRange(
        gfx::Range(range.first.start(), range.first.end()),
        views::StyledLabel::RangeStyleInfo::CreateForLink(base::BindRepeating(
            [](base::WeakPtr<content::WebContents> web_contents, GURL url,
               const ui::Event& event) {
              if (!web_contents) {
                return;
              }
              web_contents->OpenURL(
                  content::OpenURLParams::CreateBrowserInitiated(
                      url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                      ui::PAGE_TRANSITION_LINK),
                  /*navigation_handle_callback=*/{});
            },
            web_contents->GetWeakPtr(), range.second)));
  }
}

void ContentAnalysisDialogDelegate::UpdateDialogMessage(
    std::u16string new_message) {
  if ((is_failure() || is_warning() || is_force_save_to_cloud()) &&
      has_custom_message()) {
    message_->SetText(new_message);
    AddLinksToDialogMessage();
    message_->GetViewAccessibility().AnnounceText(std::move(new_message));
    if (has_learn_more_url()) {
      AddLearnMoreLinkToDialog();
    }
  } else {
    message_->SetText(new_message);
    message_->GetViewAccessibility().AnnounceText(std::move(new_message));

    // Add a "Learn More" link for warnings/failures when one is provided.
    if ((is_failure() || is_warning() || is_force_save_to_cloud()) &&
        has_learn_more_url()) {
      AddLearnMoreLinkToDialog();
    }
  }
  UpdateMessageScrollViewFocus();
}

int ContentAnalysisDialogDelegate::GetMessageWidth() const {
  return fixed_width() - kSideIconColumnWidth -
         kMessageAndIconRowTrailingPadding;
}

bool ContentAnalysisDialogDelegate::UseLargeWidthIfMessageOverflows(
    int max_dialog_width) {
  const int large_width = views::LayoutProvider::Get()->GetDistanceMetric(
      views::DISTANCE_LARGE_MODAL_DIALOG_PREFERRED_WIDTH);
  // Use the large width if the message would scroll at the normal width and
  // the browser window is wide enough to fit it.
  if (fixed_width() >= large_width || large_width > max_dialog_width ||
      !MessageOverflows()) {
    return false;
  }
  set_fixed_width(large_width);
  message_->SizeToFit(GetMessageWidth());
  contents_view_->InvalidateLayout();
  return true;
}

web_modal::WebContentsModalDialogHost*
ContentAnalysisDialogDelegate::GetDialogHost() const {
  content::WebContents* web_contents = web_contents_getter().Run();
  if (!web_contents) {
    return nullptr;
  }
  web_contents = constrained_window::GetTopLevelWebContents(web_contents);
  auto* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents);
  if (!manager || !manager->delegate()) {
    return nullptr;
  }
  return manager->delegate()->GetWebContentsModalDialogHost(web_contents);
}

void ContentAnalysisDialogDelegate::FitDialogToWindow(bool update_position) {
  views::Widget* widget = GetWidget();
  if (!message_scroll_view_ || !widget) {
    return;
  }
  web_modal::WebContentsModalDialogHost* host = GetDialogHost();
  if (!host) {
    return;
  }

  // Match constrained_window::UpdateWebContentsModalDialogPosition(), which
  // enlarges the host's max height by the top frame inset because the dialog is
  // shifted up by that amount.
  gfx::Size max_dialog_size = host->GetMaximumDialogSize();
  if (widget->non_client_view() && widget->non_client_view()->frame_view()) {
    max_dialog_size.Enlarge(
        0, widget->non_client_view()->frame_view()->GetInsets().top());
  }

  auto clamp_message_height = [&]() {
    // Lower the message's max height by however much the dialog is taller than
    // the browser window allows, keeping a few lines of the message visible.
    message_scroll_view_->ClipHeightTo(0, GetMaxMessageHeight());
    const int excess_height =
        widget->GetRootView()->GetPreferredSize({}).height() -
        max_dialog_size.height();
    if (excess_height > 0) {
      const int message_height =
          std::min(message_->GetHeightForWidth(GetMessageWidth()),
                   GetMaxMessageHeight());
      const int min_height =
          kMinVisibleMessageLines * kLineHeight + 2 * kMessagePadding;
      message_scroll_view_->ClipHeightTo(
          0, std::max(message_height - excess_height, min_height));
    }
  };

  clamp_message_height();
  if (is_result() && UseLargeWidthIfMessageOverflows(max_dialog_size.width())) {
    // Widening the dialog lets the message wrap onto fewer lines, so recompute
    // the scroll view's max height at the new width.
    clamp_message_height();
  }

  // Whether the message overflows, and so whether the scroll view is focusable,
  // depends on the width and max height set above.
  UpdateMessageScrollViewFocus();
  if (update_position) {
    constrained_window::UpdateWebContentsModalDialogPosition(widget, host);
  }
}

bool ContentAnalysisDialogDelegate::MessageOverflows() const {
  return message_scroll_view_ &&
         message_->GetHeightForWidth(GetMessageWidth()) >
             message_scroll_view_->GetMaxHeight();
}

void ContentAnalysisDialogDelegate::UpdateMessageScrollViewFocus() {
  if (!message_scroll_view_) {
    return;
  }

  // A message that fits isn't focusable, and screen readers read the label.
  if (!MessageOverflows()) {
    message_scroll_view_->SetFocusBehavior(views::View::FocusBehavior::NEVER);
    message_scroll_view_->GetViewAccessibility().RemoveName();
    message_->GetViewAccessibility().SetIsIgnored(false);
    return;
  }

  // A message that overflows can be focused to scroll it with the keyboard.
  // Views drops non-focusable children of a focusable view from the
  // accessibility tree, so the scroll view takes the message as its name. The
  // label is ignored so screen readers that keep it (ChromeOS) don't read the
  // message twice.
  message_scroll_view_->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  message_scroll_view_->GetViewAccessibility().SetName(*message_);
  message_->GetViewAccessibility().SetIsIgnored(true);
}

void ContentAnalysisDialogDelegate::AddLearnMoreLinkToDialog() {
  CHECK(contents_view_, base::NotFatalUntil::M161);
  CHECK(contents_layout_, base::NotFatalUntil::M161);
  CHECK(is_warning() || is_failure() || is_force_save_to_cloud(),
        base::NotFatalUntil::M161);

  // There is only ever up to one link in the dialog, so return early instead of
  // adding another one.
  if (learn_more_link_) {
    return;
  }

  // Add a row for the new element, and add an empty view to skip the first
  // column.
  contents_layout_->AddRows(1, views::TableLayout::kFixedSize);
  contents_layout_->AddChildView(std::make_unique<views::View>());

  // Since `learn_more_link_` is not as wide as the column it's a part of,
  // instead of being added directly to it, it has a parent with a BoxLayout so
  // that its width corresponds to its own text size instead of the full column
  // width.
  views::View* learn_more_column =
      contents_layout_->AddChildView(std::make_unique<views::View>());
  learn_more_column->SetLayoutManager(std::make_unique<views::BoxLayout>());

  learn_more_link_ = learn_more_column->AddChildView(
      std::make_unique<views::Link>(l10n_util::GetStringUTF16(
          IDS_DEEP_SCANNING_DIALOG_CUSTOM_MESSAGE_LEARN_MORE_LINK)));
  learn_more_link_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  learn_more_link_->SetCallback(base::BindRepeating(
      &ContentAnalysisDialogDelegate::LearnMoreLinkClickedCallback,
      base::Unretained(this)));
}

void ContentAnalysisDialogDelegate::AddJustificationTextLabelToDialog() {
  CHECK(contents_view_, base::NotFatalUntil::M161);
  CHECK(contents_layout_, base::NotFatalUntil::M161);
  CHECK(is_warning(), base::NotFatalUntil::M161);

  // There is only ever up to one justification section in the dialog, so return
  // early instead of adding another one.
  if (justification_text_label_) {
    return;
  }

  // Add a row for the new element, and add an empty view to skip the first
  // column.
  contents_layout_->AddRows(1, views::TableLayout::kFixedSize);
  contents_layout_->AddChildView(std::make_unique<views::View>());

  justification_text_label_ =
      contents_layout_->AddChildView(std::make_unique<views::Label>());
  justification_text_label_->SetText(
      delegate_base()->GetBypassJustificationLabel());
  justification_text_label_->SetBorder(views::CreateEmptyBorder(
      gfx::Insets::TLBR(kPaddingBeforeBypassJustification, 0, 0, 0)));
  justification_text_label_->SetLineHeight(kLineHeight);
  justification_text_label_->SetMultiLine(true);
  justification_text_label_->SetVerticalAlignment(gfx::ALIGN_MIDDLE);
  justification_text_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
}

void ContentAnalysisDialogDelegate::AddJustificationTextAreaToDialog() {
  CHECK(contents_view_, base::NotFatalUntil::M161);
  CHECK(contents_layout_, base::NotFatalUntil::M161);
  CHECK(justification_text_label_, base::NotFatalUntil::M161);
  CHECK(is_warning(), base::NotFatalUntil::M161);

  // There is only ever up to one justification text box in the dialog, so
  // return early instead of adding another one.
  if (bypass_justification_) {
    return;
  }

  // Add a row for the new element, and add an empty view to skip the first
  // column.
  contents_layout_->AddRows(1, views::TableLayout::kFixedSize);
  contents_layout_->AddChildView(std::make_unique<views::View>());

  bypass_justification_ =
      contents_layout_->AddChildView(std::make_unique<views::Textarea>());
  bypass_justification_->GetViewAccessibility().SetName(
      *justification_text_label_);
  bypass_justification_->SetController(this);
  if (!GetWidget()) {
    SetInitiallyFocusedView(bypass_justification_);
  } else {
    bypass_justification_->RequestFocus();
  }
}

void ContentAnalysisDialogDelegate::AddJustificationTextLengthToDialog() {
  CHECK(contents_view_, base::NotFatalUntil::M161);
  CHECK(contents_layout_, base::NotFatalUntil::M161);
  CHECK(is_warning(), base::NotFatalUntil::M161);

  // There is only ever up to one justification text length indicator in the
  // dialog, so return early instead of adding another one.
  if (bypass_justification_text_length_) {
    return;
  }

  // Add a row for the new element, and add an empty view to skip the first
  // column.
  contents_layout_->AddRows(1, views::TableLayout::kFixedSize);
  contents_layout_->AddChildView(std::make_unique<views::View>());

  bypass_justification_text_length_ =
      contents_layout_->AddChildView(std::make_unique<views::Label>());
  bypass_justification_text_length_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  bypass_justification_text_length_->SetText(
      GetBypassJustificationLengthLabel(0));

  // Set the color to red initially because a 0 length message is invalid. Skip
  // this if the color provider is unavailable.
  if (bypass_justification_text_length_->GetColorProvider()) {
    bypass_justification_text_length_->SetEnabledColor(
        bypass_justification_text_length_->GetColorProvider()->GetColor(
            ui::kColorAlertHighSeverity));
  }
}

void ContentAnalysisDialogDelegate::LearnMoreLinkClickedCallback(
    const ui::Event& event) {
  OpenLearnMoreUrl();
}

std::unique_ptr<views::View> ContentAnalysisDialogDelegate::CreateSideIcon() {
  // The icon left of the text has the appearance of a blue "Enterprise" logo
  // with a spinner when the scan is pending.
  auto icon = std::make_unique<views::View>();
  icon->SetLayoutManager(std::make_unique<views::FillLayout>());
  side_icon_image_ = icon->AddChildView(
      std::make_unique<ContentAnalysisSideIconImageView>(this));

  // Add a spinner if the scan result is pending.
  if (is_pending()) {
    auto spinner = std::make_unique<ContentAnalysisSideIconSpinnerView>(this);
    spinner->Start();
    side_icon_spinner_ = icon->AddChildView(std::move(spinner));
  }

  return icon;
}

}  // namespace enterprise_connectors
