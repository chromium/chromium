// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/colored_dialog_example.h"

#include <memory>
#include <string_view>
#include <utility>

#include "base/containers/adapters.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/vector_icons.h"
#include "ui/views/widget/widget.h"

namespace views::examples {

class ThemeTrackingCheckbox : public views::Checkbox {
  METADATA_HEADER(ThemeTrackingCheckbox, views::Checkbox)

 public:
  explicit ThemeTrackingCheckbox(const std::u16string& label)
      : Checkbox(label,
                 base::BindRepeating(&ThemeTrackingCheckbox::ButtonPressed,
                                     base::Unretained(this))) {}
  ThemeTrackingCheckbox(const ThemeTrackingCheckbox&) = delete;
  ThemeTrackingCheckbox& operator=(const ThemeTrackingCheckbox&) = delete;
  ~ThemeTrackingCheckbox() override = default;

  // views::Checkbox
  void OnThemeChanged() override {
    views::Checkbox::OnThemeChanged();
    SetChecked(GetNativeTheme()->preferred_color_scheme() ==
               ui::NativeTheme::PreferredColorScheme::kDark);
  }

  void ButtonPressed() {
    GetNativeTheme()->set_preferred_color_scheme(
        GetChecked() ? ui::NativeTheme::PreferredColorScheme::kDark
                     : ui::NativeTheme::PreferredColorScheme::kLight);
    GetNativeTheme()->NotifyOnNativeThemeUpdated();
  }
};

BEGIN_METADATA(ThemeTrackingCheckbox)
END_METADATA

ColoredDialog::ColoredDialog(AcceptCallback accept_callback) {
  Builder<DialogDelegateView>(this)
      .SetAcceptCallback(base::BindOnce(
          [](ColoredDialog* dialog, AcceptCallback callback) {
            std::move(callback).Run(dialog->textfield_->GetText());
          },
          base::Unretained(this), std::move(accept_callback)))
      .SetModalType(ui::mojom::ModalType::kWindow)
      .SetTitle(l10n_util::GetStringUTF16(IDS_COLORED_DIALOG_TITLE))
      .SetShowCloseButton(false)
      .SetUseDefaultFillLayout(true)
      .set_margins(LayoutProvider::Get()->GetDialogInsetsForContentType(
          DialogContentType::kControl, DialogContentType::kControl))
      .SetButtonLabel(
          ui::mojom::DialogButton::kOk,
          l10n_util::GetStringUTF16(IDS_COLORED_DIALOG_SUBMIT_BUTTON))
      .SetButtonEnabled(ui::mojom::DialogButton::kOk, false)
      .AddChild(Builder<Textfield>()
                    .CopyAddressTo(&textfield_)
                    .SetPlaceholderText(l10n_util::GetStringUTF16(
                        IDS_COLORED_DIALOG_TEXTFIELD_PLACEHOLDER))
                    .SetAccessibleName(l10n_util::GetStringUTF16(
                        IDS_COLORED_DIALOG_TEXTFIELD_AX_LABEL)))
      .BuildChildren();

  text_changed_subscription_ =
      textfield_->AddTextChangedCallback(base::BindRepeating(
          &ColoredDialog::OnTextChanged, base::Unretained(this)));
}

ColoredDialog::~ColoredDialog() = default;

void ColoredDialog::OnTextChanged() {
  // SetButtonEnabled() also notifies the dialog that its model changed.
  SetButtonEnabled(ui::mojom::DialogButton::kOk,
                   !textfield_->GetText().empty());
}

BEGIN_METADATA(ColoredDialog)
END_METADATA

ColoredDialogExample::ColoredDialogExample() = default;

ColoredDialogExample::~ColoredDialogExample() = default;

void ColoredDialogExample::CreateExampleView(views::View* container) {
  Builder<View>(container)
      .AddChild(
          CreateExampleLayout()
              .SetBetweenChildSpacing(LayoutProvider::Get()->GetDistanceMetric(
                  DISTANCE_UNRELATED_CONTROL_VERTICAL))
              .AddChildren(
                  Builder<View>(std::make_unique<ThemeTrackingCheckbox>(
                      l10n_util::GetStringUTF16(
                          IDS_COLORED_DIALOG_CHOOSER_CHECKBOX))),
                  // MdTextButton recolors a vector icon to match its text
                  // color whenever the theme changes.
                  Builder<MdTextButton>()
                      .SetText(l10n_util::GetStringUTF16(
                          IDS_COLORED_DIALOG_CHOOSER_BUTTON))
                      .SetCallback(base::BindRepeating(
                          &ColoredDialogExample::ButtonPressed,
                          base::Unretained(this)))
                      .SetImageModel(Button::STATE_NORMAL,
                                     ui::ImageModel::FromVectorIcon(
                                         features::IsRoundedIconsEnabled()
                                             ? kInfoIcon
                                             : views::kInfoOldIcon)),
                  Builder<Label>()
                      .CopyAddressTo(&confirmation_label_)
                      .SetVisible(false)))
      .BuildChildren();
}

void ColoredDialogExample::ButtonPressed() {
  // Create the colored dialog.
  views::Widget* widget = DialogDelegate::CreateDialogWidget(
      new ColoredDialog(base::BindOnce(&ColoredDialogExample::OnFeedbackSubmit,
                                       base::Unretained(this))),
      gfx::NativeWindow(), example_view()->GetWidget()->GetNativeView());
  widget->Show();
}

void ColoredDialogExample::OnFeedbackSubmit(std::u16string_view text) {
  constexpr base::TimeDelta kConfirmationDuration = base::Seconds(3);

  confirmation_label_->SetText(l10n_util::GetStringFUTF16(
      IDS_COLORED_DIALOG_CHOOSER_CONFIRM_LABEL, std::u16string(text)));
  confirmation_label_->SetVisible(true);

  confirmation_timer_.Start(
      FROM_HERE, kConfirmationDuration,
      base::BindOnce([](views::View* view) { view->SetVisible(false); },
                     confirmation_label_));
}

}  // namespace views::examples
