// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_task_permission_dialog.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/grit/generated_resources.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/elide_url.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/gfx/text_elider.h"
#include "url/origin.h"

namespace agents {

namespace {

AgentTaskPermissionPromptCallback& GetPermissionPromptCallbackOverride() {
  static base::NoDestructor<AgentTaskPermissionPromptCallback> callback;
  return *callback;
}

// Owns the callback and runs it at most once, whichever way the dialog ends.
class AgentTaskPermissionDialogDelegate : public ui::DialogModelDelegate {
 public:
  AgentTaskPermissionDialogDelegate(
      AgentTaskPermissionCallback callback,
      base::flat_set<tabs::TabHandle> allowed_read_tabs,
      base::flat_set<tabs::TabHandle> allowed_write_tabs)
      : callback_(std::move(callback)),
        allowed_read_tabs_(std::move(allowed_read_tabs)),
        allowed_write_tabs_(std::move(allowed_write_tabs)) {}
  AgentTaskPermissionDialogDelegate(const AgentTaskPermissionDialogDelegate&) =
      delete;
  AgentTaskPermissionDialogDelegate& operator=(
      const AgentTaskPermissionDialogDelegate&) = delete;
  ~AgentTaskPermissionDialogDelegate() override {
    Resolve(AgentTaskPermissionDecision::kDismissed);
  }

  void Resolve(AgentTaskPermissionDecision decision) {
    if (!callback_) {
      return;
    }
    AgentTaskPermissionResult result;
    result.decision = decision;
    if (decision == AgentTaskPermissionDecision::kAllowed) {
      result.allowed_read_tabs = std::move(allowed_read_tabs_);
      result.allowed_write_tabs = std::move(allowed_write_tabs_);
    }
    std::move(callback_).Run(std::move(result));
  }

 private:
  AgentTaskPermissionCallback callback_;
  base::flat_set<tabs::TabHandle> allowed_read_tabs_;
  base::flat_set<tabs::TabHandle> allowed_write_tabs_;
};

std::u16string Truncate(std::u16string_view text, size_t max_length) {
  return gfx::TruncateString(
      base::CollapseWhitespace(text, /*trim_sequences_with_line_breaks=*/false),
      max_length, gfx::WORD_BREAK);
}

// Returns one "title (origin)" line per tab.
std::u16string FormatTabs(const std::vector<AgentTaskPermissionTab>& tabs) {
  std::vector<std::u16string> lines;
  lines.reserve(tabs.size());
  for (const AgentTaskPermissionTab& tab : tabs) {
    lines.push_back(l10n_util::GetStringFUTF16(
        IDS_AGENTS_TASK_PERMISSION_TAB_ENTRY,
        Truncate(tab.title, kMaxTabTitleLength),
        url_formatter::FormatOriginForSecurityDisplay(tab.origin)));
  }
  return base::JoinString(lines, u"\n");
}

std::u16string FormatOrigins(const std::vector<url::Origin>& origins) {
  std::vector<std::u16string> lines;
  lines.reserve(origins.size());
  for (const url::Origin& origin : origins) {
    lines.push_back(url_formatter::FormatOriginForSecurityDisplay(origin));
  }
  return base::JoinString(lines, u"\n");
}

}  // namespace

std::unique_ptr<ui::DialogModel> CreateAgentTaskPermissionDialogModel(
    AgentTaskPermissionRequest request,
    AgentTaskPermissionCallback callback) {
  base::flat_set<tabs::TabHandle> allowed_read_tabs;
  for (const AgentTaskPermissionTab& tab : request.read_tabs) {
    allowed_read_tabs.insert(tab.handle);
  }
  base::flat_set<tabs::TabHandle> allowed_write_tabs;
  for (const AgentTaskPermissionTab& tab : request.write_tabs) {
    allowed_write_tabs.insert(tab.handle);
  }
  auto delegate = std::make_unique<AgentTaskPermissionDialogDelegate>(
      std::move(callback), std::move(allowed_read_tabs),
      std::move(allowed_write_tabs));
  // The model owns both the delegate and the callbacks bound to it.
  AgentTaskPermissionDialogDelegate* const delegate_ptr = delegate.get();
  auto resolve_with = [delegate_ptr](AgentTaskPermissionDecision decision) {
    return base::BindOnce(&AgentTaskPermissionDialogDelegate::Resolve,
                          base::Unretained(delegate_ptr), decision);
  };

  ui::DialogModel::Builder builder(std::move(delegate));
  builder.SetInternalName("AgentTaskPermissionDialog")
      .SetTitle(l10n_util::GetStringFUTF16(
          IDS_AGENTS_TASK_PERMISSION_TITLE,
          Truncate(request.agent_title, kMaxAgentTitleLength)));
  if (!request.agent_icon.IsEmpty()) {
    builder.SetIcon(request.agent_icon);
  }

  builder.AddParagraph(
      ui::DialogModelLabel(Truncate(request.task_title, kMaxTaskTitleLength)),
      l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_TASK_HEADER));
  if (!request.task_description.empty()) {
    builder.AddParagraph(ui::DialogModelLabel(
        Truncate(request.task_description, kMaxTaskDescriptionLength)));
  }
  if (!request.write_tabs.empty()) {
    builder.AddParagraph(ui::DialogModelLabel(FormatTabs(request.write_tabs)),
                         l10n_util::GetStringUTF16(
                             IDS_AGENTS_TASK_PERMISSION_WRITE_TABS_HEADER));
  }
  if (!request.read_tabs.empty()) {
    builder.AddParagraph(
        ui::DialogModelLabel(FormatTabs(request.read_tabs)),
        l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_READ_TABS_HEADER));
  }
  if (!request.allowed_origins.empty()) {
    builder.AddParagraph(
        ui::DialogModelLabel(FormatOrigins(request.allowed_origins)),
        l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_ORIGINS_HEADER));
  }
  builder.AddParagraph(ui::DialogModelLabel(
      l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_FOOTNOTE)));

  builder
      .AddOkButton(
          resolve_with(AgentTaskPermissionDecision::kAllowed),
          ui::DialogModel::Button::Params().SetLabel(
              l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_ALLOW)))
      .AddCancelButton(
          resolve_with(AgentTaskPermissionDecision::kDenied),
          ui::DialogModel::Button::Params().SetLabel(
              l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_DENY)))
      .OverrideDefaultButton(ui::mojom::DialogButton::kCancel)
      .SetEnableInputProtection(true)
      .SetCloseActionCallback(
          resolve_with(AgentTaskPermissionDecision::kDismissed))
      // Fail closed if the dialog goes away without a choice, e.g. when its
      // window closes.
      .SetDialogDestroyingCallback(
          resolve_with(AgentTaskPermissionDecision::kDismissed));
  return builder.Build();
}

void ShowAgentTaskPermissionDialog(BrowserWindowInterface& browser,
                                   AgentTaskPermissionRequest request,
                                   AgentTaskPermissionCallback callback) {
  if (AgentTaskPermissionPromptCallback& override_callback =
          GetPermissionPromptCallbackOverride();
      override_callback) {
    override_callback.Run(std::move(request), std::move(callback));
    return;
  }
  constrained_window::ShowBrowserModal(
      CreateAgentTaskPermissionDialogModel(std::move(request),
                                           std::move(callback)),
      browser.GetWindow()->GetNativeWindow());
}

base::AutoReset<AgentTaskPermissionPromptCallback>
SetPermissionPromptCallbackForTesting(
    AgentTaskPermissionPromptCallback callback) {
  return base::AutoReset<AgentTaskPermissionPromptCallback>(
      &GetPermissionPromptCallbackOverride(), std::move(callback));
}

}  // namespace agents
