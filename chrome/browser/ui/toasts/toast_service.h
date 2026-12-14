// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TOASTS_TOAST_SERVICE_H_
#define CHROME_BROWSER_UI_TOASTS_TOAST_SERVICE_H_

#include <memory>

#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
class ToastRegistry;

// The ToastService serves as the centralized location for all features to
// register its toast.
// Owns the registry; BrowserWindowFeatures separately owns the ToastController
// that uses it.
class ToastService {
 public:
  DECLARE_USER_DATA(ToastService);

  explicit ToastService(BrowserWindowInterface* browser_window_interface);
  ~ToastService();

  // Returns the service for `browser`, or null if it does not have one
  // (toasts are only supported for normal, app, pop-up, and app pop-up
  // windows).
  static ToastService* From(BrowserWindowInterface* browser);

  const ToastRegistry* toast_registry() { return toast_registry_.get(); }

 private:
  ui::ScopedUnownedUserData<ToastService> scoped_unowned_user_data_;

  void RegisterToasts();
  std::unique_ptr<ToastRegistry> toast_registry_;
};

#endif  // CHROME_BROWSER_UI_TOASTS_TOAST_SERVICE_H_
