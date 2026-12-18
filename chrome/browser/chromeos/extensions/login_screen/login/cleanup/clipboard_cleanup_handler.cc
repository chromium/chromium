// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chromeos/extensions/login_screen/login/cleanup/clipboard_cleanup_handler.h"

#include <optional>
#include <utility>

#include "ash/public/cpp/login_screen.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"

namespace chromeos {

ClipboardCleanupHandler::ClipboardCleanupHandler() = default;

ClipboardCleanupHandler::~ClipboardCleanupHandler() = default;

void ClipboardCleanupHandler::Cleanup(const AccountId& account_id,
                                      CleanupHandlerCallback callback) {
  // ChromeOS has one copy/paste clipboard per UI thread, except while
  // `ash::LockScreen` temporarily detaches the session clipboard while locked.
  if (auto* login_screen = ash::LoginScreen::Get()) {
    login_screen->ClearClipboard();
  } else {
    ui::Clipboard::GetForCurrentThread()->Clear(
        ui::ClipboardBuffer::kCopyPaste);
  }
  std::move(callback).Run(std::nullopt);
}

}  // namespace chromeos
