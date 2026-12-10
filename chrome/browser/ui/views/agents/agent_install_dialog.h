// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_INSTALL_DIALOG_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_INSTALL_DIALOG_H_

#include <cstddef>
#include <memory>

#include "extensions/browser/extension_install_prompt_client.h"
#include "ui/gfx/native_ui_types.h"

namespace extensions {
class InstallPromptData;
}  // namespace extensions

namespace ui {
class DialogModel;
}  // namespace ui

namespace views {
class Widget;
}  // namespace views

namespace agents {

// Maximum length of the agent extension's name shown in the install dialog.
inline constexpr size_t kMaxAgentInstallNameLength = 50;

// Returns true when `prompt` is an initial install of an agent extension and
// the agents feature is enabled, so Chrome should show the custom agent
// install dialog instead of ExtensionInstallDialogView.
bool ShouldShowAgentInstallDialog(const extensions::InstallPromptData& prompt);

// Builds the window-modal install dialog for an agent extension.
// `done_callback` runs exactly once: with Result::ACCEPTED on Install, and with
// Result::USER_CANCELED on Cancel, close, or widget destruction. The matching
// InstallPromptData observer method (OnDialogAccepted / OnDialogCanceled) is
// notified before `done_callback` runs.
std::unique_ptr<ui::DialogModel> CreateAgentInstallDialogModel(
    extensions::ExtensionInstallPromptClient::DoneCallback done_callback,
    std::unique_ptr<extensions::InstallPromptData> prompt);

// Shows the dialog built by CreateAgentInstallDialogModel() as a window-modal
// dialog over `parent_window`.
views::Widget* ShowAgentInstallDialog(
    gfx::NativeWindow parent_window,
    extensions::ExtensionInstallPromptClient::DoneCallback done_callback,
    std::unique_ptr<extensions::InstallPromptData> prompt);

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_INSTALL_DIALOG_H_
