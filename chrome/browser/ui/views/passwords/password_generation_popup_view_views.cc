// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/passwords/password_generation_popup_view_views.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/strings/string_util.h"
#include "chrome/browser/ui/passwords/password_generation_popup_controller.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/passwords/views_utils.h"
#include "chrome/grit/generated_resources.h"
#include "components/password_manager/core/browser/password_string.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/separator.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"

namespace {

// The max width prevents the popup from growing too much when the password
// field is too long.
constexpr int kPasswordGenerationMaxWidth = 480;

// The default icon size used in the password generation drop down.
constexpr int kIconSize = 16;

// Adds space between child views. The `view`'s LayoutManager  must be a
// BoxLayout.
void AddSpacerWithSize(int spacer_width, bool resize, views::View* view) {
  auto spacer = std::make_unique<views::View>();
  spacer->SetPreferredSize(gfx::Size(spacer_width, /*height=*/1));
  static_cast<views::BoxLayout*>(view->GetLayoutManager())
      ->SetFlexForView(view->AddChildView(std::move(spacer)),
                       /*flex=*/resize ? 1 : 0,
                       /*use_min_size=*/true);
}

// Creates row with Password Manager key icon and title for the
// `kPasswordGenerationExperiment` with `kNudgePassword` variation.
std::unique_ptr<views::View> CreatePasswordLabelWithIcon() {
  auto view = std::make_unique<views::View>();
  view->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal));

  view->AddChildView(
      std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
          GooglePasswordManagerVectorIcon(), ui::kColorIcon, kIconSize)));

  AddSpacerWithSize(autofill::PopupBaseView::ArrowHorizontalMargin(),
                    /*resize=*/false, view.get());

  auto* label = view->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringFUTF16(
          IDS_PASSWORD_GENERATION_NUDGE_TITLE,
          l10n_util::GetStringUTF16(
              IDS_PASSWORD_BUBBLES_PASSWORD_MANAGER_LINK_TEXT_SYNCED_TO_ACCOUNT)),
      views::style::CONTEXT_DIALOG_TITLE, views::style::STYLE_PRIMARY));
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetMultiLine(true);
  label->SetMaximumWidth(kPasswordGenerationMaxWidth);
  label->GetViewAccessibility().SetRole(ax::mojom::Role::kHeading);

  return view;
}

// Creates row with two buttons aligned to the right. First button is a cancel
// button that dismisses the generation flow and the second one is an accept
// button that fills the password suggestion and dismisses the popup.
class NudgePasswordButtons : public views::View {
  METADATA_HEADER(NudgePasswordButtons, views::View)

 public:
  explicit NudgePasswordButtons(
      base::WeakPtr<PasswordGenerationPopupController> controller)
      : controller_(controller) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal));
    layout->set_main_axis_alignment(views::BoxLayout::MainAxisAlignment::kEnd);

    const std::u16string cancel_button_label =
        l10n_util::GetStringUTF16(IDS_PASSWORD_GENERATION_NUDGE_CANCEL_BUTTON);
    auto cancel_button = std::make_unique<views::MdTextButton>(
        base::BindRepeating(&NudgePasswordButtons::CancelButtonPressed,
                            base::Unretained(this)),
        cancel_button_label);
    cancel_button_has_focus_ = controller->cancel_button_selected();
    cancel_button->GetViewAccessibility().SetRole(
        ax::mojom::Role::kListBoxOption);
    cancel_button->GetViewAccessibility().SetName(cancel_button_label);
    cancel_button->GetViewAccessibility().SetIsSelected(
        cancel_button_has_focus_);
    cancel_button_ = AddChildView(std::move(cancel_button));

    AddSpacerWithSize(autofill::PopupBaseView::ArrowHorizontalMargin(),
                      /*resize=*/false, this);

    const std::u16string accept_button_label = controller_->SuggestedText();
    auto accept_button = std::make_unique<views::MdTextButton>(
        base::BindRepeating(&NudgePasswordButtons::AcceptButtonPressed,
                            base::Unretained(this)),
        accept_button_label);
    accept_button_has_focus_ = controller->accept_button_selected();
    accept_button->SetStyle(ui::ButtonStyle::kProminent);
    accept_button->GetViewAccessibility().SetRole(
        ax::mojom::Role::kListBoxOption);
    accept_button->GetViewAccessibility().SetName(base::JoinString(
        {accept_button_label, controller_->password().secure_value()}, u" "));
    accept_button->GetViewAccessibility().SetDescription(
        l10n_util::GetStringFUTF16(
            IDS_PASSWORD_GENERATION_PROMPT_GOOGLE_PASSWORD_MANAGER,
            l10n_util::GetStringUTF16(
                IDS_PASSWORD_BUBBLES_PASSWORD_MANAGER_LINK_TEXT_SYNCED_TO_ACCOUNT),
            controller_->GetPrimaryAccountEmail()));
    accept_button->GetViewAccessibility().SetIsSelected(
        accept_button_has_focus_);
    accept_button_ = AddChildView(std::move(accept_button));

    // Set up custom focus predicates for buttons as the default ones check if
    // they actually have focus, which won't be happening since the parent
    // widget (of the popup view) is not activatable.
    views::FocusRing::Get(accept_button_)
        ->SetHasFocusPredicate(base::BindRepeating(
            [](const NudgePasswordButtons* buttons, const views::View* view) {
              return buttons->accept_button_has_focus_;
            },
            base::Unretained(this)));
    views::FocusRing::Get(cancel_button_)
        ->SetHasFocusPredicate(base::BindRepeating(
            [](const NudgePasswordButtons* buttons, const views::View* view) {
              return buttons->cancel_button_has_focus_;
            },
            base::Unretained(this)));
  }

  void UpdateFocus(bool accept_button_focused) {
    accept_button_has_focus_ = accept_button_focused;
    cancel_button_has_focus_ = !accept_button_focused;
    accept_button_->GetViewAccessibility().SetIsSelected(
        accept_button_has_focus_);
    cancel_button_->GetViewAccessibility().SetIsSelected(
        cancel_button_has_focus_);
    views::FocusRing::Get(accept_button_)->Refresh();
    views::FocusRing::Get(cancel_button_)->Refresh();
  }

  void UpdateGeneratedPassword() {
    if (!controller_) {
      return;
    }
    const std::u16string accept_button_label = controller_->SuggestedText();
    accept_button_->GetViewAccessibility().SetName(base::JoinString(
        {accept_button_label, controller_->password().secure_value()}, u" "));
  }

  void reset_controller() {
    controller_ = nullptr;
    if (accept_button_) {
      accept_button_->GetViewAccessibility().RemoveName();
      accept_button_->GetViewAccessibility().RemoveDescription();
    }
    if (cancel_button_) {
      cancel_button_->GetViewAccessibility().RemoveName();
    }
  }

  views::View* GetAcceptButton() { return accept_button_; }
  views::View* GetCancelButton() { return cancel_button_; }

 private:
  void CancelButtonPressed() {
    if (controller_) {
      controller_->PasswordRejected();
    }
  }
  void AcceptButtonPressed() {
    if (controller_) {
      controller_->PasswordAccepted();
    }
  }

  base::WeakPtr<PasswordGenerationPopupController> controller_ = nullptr;
  raw_ptr<views::View> accept_button_ = nullptr;
  raw_ptr<views::View> cancel_button_ = nullptr;
  bool accept_button_has_focus_ = false;
  bool cancel_button_has_focus_ = false;
};

BEGIN_METADATA(NudgePasswordButtons)
END_METADATA

// Creates custom password generation view with key icon, title and two buttons
// for `kNudgePassword` variant of `kPasswordGenerationExperiment`.
std::unique_ptr<views::View> CreateNudgePasswordView(
    base::WeakPtr<PasswordGenerationPopupController> controller) {
  auto nudge_password_view = std::make_unique<views::View>();

  auto* layout =
      nudge_password_view->SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kVertical));
  layout->set_between_child_spacing(
      ChromeLayoutProvider::Get()->GetDistanceMetric(
          DISTANCE_UNRELATED_CONTROL_VERTICAL_LARGE));

  nudge_password_view->AddChildView(CreatePasswordLabelWithIcon());

  nudge_password_view->AddChildView(CreateGooglePasswordManagerLabel(
      /*text_message_id=*/
      IDS_PASSWORD_GENERATION_PROMPT_GOOGLE_PASSWORD_MANAGER,
      /*link_message_id=*/
      IDS_PASSWORD_BUBBLES_PASSWORD_MANAGER_LINK_TEXT_SYNCED_TO_ACCOUNT,
      controller->GetPrimaryAccountEmail()));

  return nudge_password_view;
}

}  // namespace

// Class that shows the generated password and associated UI (currently an
// explanatory text).
class PasswordGenerationPopupViewViews::GeneratedPasswordBox
    : public views::View {
  METADATA_HEADER(GeneratedPasswordBox, views::View)

 public:
  GeneratedPasswordBox() {
    GetViewAccessibility().SetRole(ax::mojom::Role::kListBoxOption);
    UpdateAccessibleNameAndDescription();
  }
  ~GeneratedPasswordBox() override = default;

  // Fills the view with strings provided by |controller|.
  void Init(base::WeakPtr<PasswordGenerationPopupController> controller);

  void UpdateGeneratedPassword(std::u16string_view password) {
    password_label_->SetText(password);
  }

  void reset_controller() {
    controller_ = nullptr;
    UpdateAccessibleNameAndDescription();
  }

 private:
  void UpdateAccessibleNameAndDescription() {
    if (!controller_) {
      GetViewAccessibility().RemoveName();
      GetViewAccessibility().RemoveDescription();
      return;
    }

    GetViewAccessibility().SetName(base::JoinString(
        {controller_->SuggestedText(), controller_->password().secure_value()},
        u" "));
    GetViewAccessibility().SetDescription(l10n_util::GetStringFUTF16(
        IDS_PASSWORD_GENERATION_PROMPT_GOOGLE_PASSWORD_MANAGER,
        l10n_util::GetStringUTF16(
            IDS_PASSWORD_BUBBLES_PASSWORD_MANAGER_LINK_TEXT_SYNCED_TO_ACCOUNT),
        controller_->GetPrimaryAccountEmail()));
  }

  raw_ptr<views::Label> password_label_ = nullptr;
  base::WeakPtr<PasswordGenerationPopupController> controller_ = nullptr;
};

void PasswordGenerationPopupViewViews::GeneratedPasswordBox::Init(
    base::WeakPtr<PasswordGenerationPopupController> controller) {
  // Make sure we only receive enter/exit events when the mouse enters the whole
  // view, even if it is entering/exiting a child view. This is needed to
  // prevent the background highlight of the password box disappearing when
  // entering the key icon view (see crbug.com/40248414).
  SetNotifyEnterExitOnChild(true);

  controller_ = controller;
  auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal));
  layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);
  AddChildView(
      std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
          GooglePasswordManagerVectorIcon(), ui::kColorIcon, kIconSize)));
  AddSpacerWithSize(PopupBaseView::ArrowHorizontalMargin(),
                    /*resize=*/false, this);

  AddChildView(std::make_unique<views::Label>(
      controller_->SuggestedText(), views::style::CONTEXT_DIALOG_BODY_TEXT,
      controller_->state() ==
              PasswordGenerationPopupController::kOfferGeneration
          ? views::style::STYLE_PRIMARY
          : views::style::STYLE_SECONDARY));

  AddSpacerWithSize(
      ChromeLayoutProvider::Get()->GetDistanceMetric(
          DISTANCE_BETWEEN_PRIMARY_AND_SECONDARY_LABELS_HORIZONTAL),
      /*resize=*/true, this);

  CHECK(!password_label_, base::NotFatalUntil::M162);
  password_label_ = AddChildView(
      std::make_unique<views::Label>(controller_->password().secure_value(),
                                     views::style::CONTEXT_DIALOG_BODY_TEXT,
                                     views::style::STYLE_SECONDARY_MONOSPACED));
  layout->SetFlexForView(password_label_, 1);
  UpdateAccessibleNameAndDescription();
}

BEGIN_METADATA(PasswordGenerationPopupViewViews, GeneratedPasswordBox)
END_METADATA

PasswordGenerationPopupViewViews::PasswordGenerationPopupViewViews(
    base::WeakPtr<PasswordGenerationPopupController> controller,
    views::Widget* parent_widget)
    : PopupBaseView(controller, parent_widget), controller_(controller) {
  CreateLayoutAndChildren();

  // TODO(crbug.com/40885943): kListBox is used for the same reason as in
  // `autofill::PopupViewViews`. See crrev.com/c/2545285 for details.
  // Consider using a more appropriate role (e.g. kMenuListPopup or similar).
  GetViewAccessibility().SetRole(ax::mojom::Role::kListBox);
  UpdateInvisibleAccessibleState();
  UpdateExpandedCollapsedAccessibleState();
}

PasswordGenerationPopupViewViews::~PasswordGenerationPopupViewViews() = default;

bool PasswordGenerationPopupViewViews::Show() {
  return DoShow();
}

void PasswordGenerationPopupViewViews::Hide() {
  // The controller is no longer valid after it hides us.
  controller_ = nullptr;
  // Update of accessibility state is done in Hide() only as the
  // accessibility state depends on the validity of the controller, since here
  // we are explicitly setting the value of controller as null there is need to
  // explicitly update the accessible state as well. Show() is getting
  // called during the creation of the view only and hence controller will
  // always be non null there, so there is no need to update the accessible
  // state there.
  UpdateExpandedCollapsedAccessibleState();
  UpdateInvisibleAccessibleState();
  if (password_view_) {
    password_view_->reset_controller();
  }
  if (nudge_password_buttons_view_) {
    static_cast<NudgePasswordButtons*>(nudge_password_buttons_view_)
        ->reset_controller();
  }

  DoHide();
}

void PasswordGenerationPopupViewViews::UpdateState() {
  password_view_ = nullptr;
  nudge_password_buttons_view_ = nullptr;
  RemoveAllChildViews();
  CreateLayoutAndChildren();
}

void PasswordGenerationPopupViewViews::UpdateGeneratedPasswordValue() {
  if (password_view_) {
    password_view_->UpdateGeneratedPassword(
        controller_->password().secure_value());
  }
  if (nudge_password_buttons_view_) {
    static_cast<NudgePasswordButtons*>(nudge_password_buttons_view_)
        ->UpdateGeneratedPassword();
  }
  DeprecatedLayoutImmediately();
}

bool PasswordGenerationPopupViewViews::UpdateBoundsAndRedrawPopup() {
  return DoUpdateBoundsAndRedrawPopup();
}

void PasswordGenerationPopupViewViews::ButtonSelectionUpdated() {
  if (!GetWidget() || !nudge_password_buttons_view_) {
    return;
  }

  auto* nudge_password_buttons =
      static_cast<NudgePasswordButtons*>(nudge_password_buttons_view_);
  views::ViewTracker nudge_buttons_tracker(nudge_password_buttons);

  if (controller_->accept_button_selected()) {
    NotifyAXSelection(*nudge_password_buttons->GetAcceptButton());
  } else if (controller_->cancel_button_selected()) {
    NotifyAXSelection(*nudge_password_buttons->GetCancelButton());
  }

  // Ensure the buttons were not destroyed during the NotifyAXSelection call.
  if (!nudge_buttons_tracker.view()) {
    return;
  }

  nudge_password_buttons->UpdateFocus(controller_->accept_button_selected());
}

void PasswordGenerationPopupViewViews::CreateLayoutAndChildren() {
  SetBackground(views::CreateSolidBackground(ui::kColorDropdownBackground));

  views::BoxLayout* box_layout =
      SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kVertical));
  box_layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kStretch);

  const ChromeLayoutProvider* provider = ChromeLayoutProvider::Get();
  const int kVerticalPadding =
      provider->GetDistanceMetric(DISTANCE_TOAST_LABEL_VERTICAL);
  const int kHorizontalMargin =
      provider->GetDistanceMetric(views::DISTANCE_UNRELATED_CONTROL_HORIZONTAL);

  if (controller_->state() ==
      PasswordGenerationPopupController::kOfferGeneration) {
    auto nudge_password_view = CreateNudgePasswordView(controller_);
    nudge_password_buttons_view_ = nudge_password_view->AddChildView(
        std::make_unique<NudgePasswordButtons>(controller_));
    nudge_password_view->SetBorder(views::CreateEmptyBorder(
        gfx::Insets::VH(kVerticalPadding, kHorizontalMargin)));
    AddChildView(std::move(nudge_password_view));
    return;
  }

  auto password_view = std::make_unique<GeneratedPasswordBox>();
  password_view->SetBorder(views::CreateEmptyBorder(
      gfx::Insets::VH(kVerticalPadding, kHorizontalMargin)));
  password_view->Init(controller_);
  password_view_ = AddChildView(std::move(password_view));

  AddChildView(views::Builder<views::Separator>()
                   .SetOrientation(views::Separator::Orientation::kHorizontal)
                   .SetColorId(ui::kColorMenuSeparator)
                   .Build());

  views::Label* help_label = AddChildView(CreateGooglePasswordManagerLabel(
      /*text_message_id=*/
      IDS_PASSWORD_GENERATION_PROMPT_GOOGLE_PASSWORD_MANAGER,
      /*link_message_id=*/
      IDS_PASSWORD_BUBBLES_PASSWORD_MANAGER_LINK_TEXT_SYNCED_TO_ACCOUNT,
      controller_->GetPrimaryAccountEmail()));

  help_label->SetBorder(views::CreateEmptyBorder(
      gfx::Insets::VH(kVerticalPadding, kHorizontalMargin)));
}

void PasswordGenerationPopupViewViews::UpdateInvisibleAccessibleState() {
  GetViewAccessibility().SetIsInvisible(!controller_ ? true : false);
}

void PasswordGenerationPopupViewViews::
    UpdateExpandedCollapsedAccessibleState() {
  if (controller_) {
    GetViewAccessibility().SetIsExpanded();
  } else {
    GetViewAccessibility().SetIsCollapsed();
  }
  GetViewAccessibility().SetIsInvisible(!controller_);
}

void PasswordGenerationPopupViewViews::OnPaint(gfx::Canvas* canvas) {
  views::View::OnPaint(canvas);
  if (controller_) {
    controller_->OnPopupPainted();
  }
}

gfx::Size PasswordGenerationPopupViewViews::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  if (controller_->state() ==
      PasswordGenerationPopupController::kOfferGeneration) {
    int width =
        std::min(views::View::CalculatePreferredSize(available_size).width(),
                 kPasswordGenerationMaxWidth);
    return gfx::Size(
        width, GetLayoutManager()->GetPreferredHeightForWidth(this, width));
  }

  int width =
      std::max(password_view_->GetPreferredSize().width(),
               gfx::ToEnclosingRect(controller_->element_bounds()).width());
  width = std::min(width, kPasswordGenerationMaxWidth);
  return gfx::Size(width,
                   GetLayoutManager()->GetPreferredHeightForWidth(this, width));
}

PasswordGenerationPopupView* PasswordGenerationPopupView::Create(
    base::WeakPtr<PasswordGenerationPopupController> controller) {
  if (!controller->container_view()) {
    return nullptr;
  }

  views::Widget* observing_widget =
      views::Widget::GetTopLevelWidgetForNativeView(
          controller->container_view());

  return new PasswordGenerationPopupViewViews(controller, observing_widget);
}

const views::ViewAccessibility&
PasswordGenerationPopupViewViews::GetPasswordViewViewAccessibilityForTest() {
  return password_view_->GetViewAccessibility();
}

const views::ViewAccessibility&
PasswordGenerationPopupViewViews::GetAcceptButtonViewAccessibilityForTest() {
  return static_cast<NudgePasswordButtons*>(nudge_password_buttons_view_)
      ->GetAcceptButton()
      ->GetViewAccessibility();
}

const views::ViewAccessibility&
PasswordGenerationPopupViewViews::GetCancelButtonViewAccessibilityForTest() {
  return static_cast<NudgePasswordButtons*>(nudge_password_buttons_view_)
      ->GetCancelButton()
      ->GetViewAccessibility();
}

BEGIN_METADATA(PasswordGenerationPopupViewViews)
END_METADATA
