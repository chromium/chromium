// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_install_dialog.h"

#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "components/constrained_window/constrained_window_views.h"
#include "extensions/browser/extension_install_prompt_client.h"
#include "extensions/browser/install_prompt_data.h"
#include "extensions/common/extension.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/color/color_id.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/text_elider.h"
#include "ui/views/background.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/vector_icons.h"
#include "ui/views/view.h"

namespace agents {

namespace {

constexpr int kBannerIconSize = 32;
constexpr int kBannerSeparatorIconSize = 16;
constexpr int kBannerCornerRadius = 12;
constexpr int kBannerPaddingVertical = 24;
constexpr int kBannerPaddingHorizontal = 16;
constexpr int kBannerChildSpacing = 16;

// Owns the install prompt data and callback, ensuring the observer and
// DoneCallback are notified exactly once regardless of how the dialog closes.
class AgentInstallDialogDelegate : public ui::DialogModelDelegate {
 public:
  AgentInstallDialogDelegate(
      extensions::ExtensionInstallPromptClient::DoneCallback done_callback,
      std::unique_ptr<extensions::InstallPromptData> prompt)
      : done_callback_(std::move(done_callback)), prompt_(std::move(prompt)) {
    CHECK(done_callback_);
    CHECK(prompt_);
  }
  AgentInstallDialogDelegate(const AgentInstallDialogDelegate&) = delete;
  AgentInstallDialogDelegate& operator=(const AgentInstallDialogDelegate&) =
      delete;
  ~AgentInstallDialogDelegate() override {
    if (done_callback_) {
      Cancel();
    }
  }

  void Accept() {
    if (!done_callback_) {
      return;
    }
    prompt_->OnDialogAccepted();
    std::move(done_callback_)
        .Run(extensions::ExtensionInstallPromptClient::DoneCallbackPayload(
            extensions::ExtensionInstallPromptClient::Result::ACCEPTED));
  }

  void Cancel() {
    if (!done_callback_) {
      return;
    }
    prompt_->OnDialogCanceled();
    std::move(done_callback_)
        .Run(extensions::ExtensionInstallPromptClient::DoneCallbackPayload(
            extensions::ExtensionInstallPromptClient::Result::USER_CANCELED));
  }

 private:
  extensions::ExtensionInstallPromptClient::DoneCallback done_callback_;
  std::unique_ptr<extensions::InstallPromptData> prompt_;
};

ui::ImageModel GetAgentIcon(const extensions::InstallPromptData& prompt) {
  if (!prompt.icon().IsEmpty()) {
    return ui::ImageModel::FromImage(prompt.icon());
  }
  return Agent::GetPlaceholderIcon();
}

// Builds a hero banner displaying `<Agent icon> × <Chrome logo>`.
std::unique_ptr<views::View> CreateHeroBannerView(
    const ui::ImageModel& agent_icon) {
  auto banner = std::make_unique<views::BoxLayoutView>();
  banner->SetOrientation(views::BoxLayout::Orientation::kHorizontal);
  banner->SetMainAxisAlignment(views::BoxLayout::MainAxisAlignment::kCenter);
  banner->SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kCenter);
  banner->SetInsideBorderInsets(
      gfx::Insets::VH(kBannerPaddingVertical, kBannerPaddingHorizontal));
  banner->SetBetweenChildSpacing(kBannerChildSpacing);
  banner->SetBackground(views::CreateRoundedRectBackground(
      ui::kColorSysSurfaceContainerHigh, kBannerCornerRadius));

  auto agent_image = std::make_unique<views::ImageView>(agent_icon);
  agent_image->SetImageSize(gfx::Size(kBannerIconSize, kBannerIconSize));
  banner->AddChildView(std::move(agent_image));

  auto separator =
      std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
          views::kCloseIcon, ui::kColorSysOnSurfaceSubtle,
          kBannerSeparatorIconSize));
  banner->AddChildView(std::move(separator));

  auto chrome_image = std::make_unique<views::ImageView>(
      ui::ImageModel::FromResourceId(IDR_PRODUCT_LOGO_32));
  chrome_image->SetImageSize(gfx::Size(kBannerIconSize, kBannerIconSize));
  banner->AddChildView(std::move(chrome_image));

  return banner;
}

}  // namespace

bool ShouldShowAgentInstallDialog(const extensions::InstallPromptData& prompt) {
  return base::FeatureList::IsEnabled(features::kAgents) &&
         prompt.type() == extensions::InstallPromptData::INSTALL_PROMPT &&
         !prompt.requires_parent_permission() && prompt.extension() &&
         extensions::AgentInfo::IsAgent(*prompt.extension());
}

std::unique_ptr<ui::DialogModel> CreateAgentInstallDialogModel(
    extensions::ExtensionInstallPromptClient::DoneCallback done_callback,
    std::unique_ptr<extensions::InstallPromptData> prompt) {
  CHECK(prompt);
  CHECK(prompt->extension());

  const std::u16string agent_name =
      gfx::TruncateString(base::UTF8ToUTF16(prompt->extension()->name()),
                          kMaxAgentInstallNameLength, gfx::WORD_BREAK);
  const ui::ImageModel agent_icon = GetAgentIcon(*prompt);

  auto delegate = std::make_unique<AgentInstallDialogDelegate>(
      std::move(done_callback), std::move(prompt));
  // The DialogModel owns both `delegate` and the callbacks bound to it.
  AgentInstallDialogDelegate* const delegate_ptr = delegate.get();

  ui::DialogModel::Builder builder(std::move(delegate));
  builder.SetInternalName("AgentInstallDialog")
      .SetTitle(l10n_util::GetStringFUTF16(IDS_AGENTS_INSTALL_DIALOG_TITLE,
                                           agent_name))
      .SetIcon(agent_icon)
      .AddCustomField(
          std::make_unique<views::BubbleDialogModelHost::CustomView>(
              CreateHeroBannerView(agent_icon),
              views::BubbleDialogModelHost::FieldType::kControl))
      .AddParagraph(ui::DialogModelLabel(l10n_util::GetStringFUTF16(
          IDS_AGENTS_INSTALL_DIALOG_SUBTITLE, agent_name)))
      .AddParagraph(ui::DialogModelLabel(
          l10n_util::GetStringUTF16(IDS_AGENTS_INSTALL_DIALOG_BODY)))
      // TODO(crbug.com/593046030): Attach PictureInPictureInputProtector before
      // launch so an overlapping PiP window cannot clickjack Install.
      .AddOkButton(
          base::BindOnce(&AgentInstallDialogDelegate::Accept,
                         base::Unretained(delegate_ptr)),
          ui::DialogModel::Button::Params().SetLabel(
              l10n_util::GetStringUTF16(IDS_AGENTS_INSTALL_DIALOG_INSTALL)))
      .AddCancelButton(
          base::BindOnce(&AgentInstallDialogDelegate::Cancel,
                         base::Unretained(delegate_ptr)),
          ui::DialogModel::Button::Params().SetLabel(
              l10n_util::GetStringUTF16(IDS_AGENTS_INSTALL_DIALOG_CANCEL)))
      .OverrideDefaultButton(ui::mojom::DialogButton::kCancel)
      .SetCloseActionCallback(base::BindOnce(
          &AgentInstallDialogDelegate::Cancel, base::Unretained(delegate_ptr)))
      .SetDialogDestroyingCallback(base::BindOnce(
          &AgentInstallDialogDelegate::Cancel, base::Unretained(delegate_ptr)));
  return builder.Build();
}

views::Widget* ShowAgentInstallDialog(
    gfx::NativeWindow parent_window,
    extensions::ExtensionInstallPromptClient::DoneCallback done_callback,
    std::unique_ptr<extensions::InstallPromptData> prompt) {
  return constrained_window::ShowBrowserModal(
      CreateAgentInstallDialogModel(std::move(done_callback),
                                    std::move(prompt)),
      parent_window);
}

}  // namespace agents
