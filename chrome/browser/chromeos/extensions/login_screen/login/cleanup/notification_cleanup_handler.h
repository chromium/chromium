// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CHROMEOS_EXTENSIONS_LOGIN_SCREEN_LOGIN_CLEANUP_NOTIFICATION_CLEANUP_HANDLER_H_
#define CHROME_BROWSER_CHROMEOS_EXTENSIONS_LOGIN_SCREEN_LOGIN_CLEANUP_NOTIFICATION_CLEANUP_HANDLER_H_

#include "chrome/browser/chromeos/extensions/login_screen/login/cleanup/cleanup_handler.h"

namespace chromeos {

// A cleanup handler which removes all displayed notifications associated with
// the cleaned-up profile from the message center.
class NotificationCleanupHandler : public CleanupHandler {
 public:
  NotificationCleanupHandler();
  ~NotificationCleanupHandler() override;

  // CleanupHandler:
  void Cleanup(const AccountId& account_id,
               CleanupHandlerCallback callback) override;
};

}  // namespace chromeos

#endif  // CHROME_BROWSER_CHROMEOS_EXTENSIONS_LOGIN_SCREEN_LOGIN_CLEANUP_NOTIFICATION_CLEANUP_HANDLER_H_
