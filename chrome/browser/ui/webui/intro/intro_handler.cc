// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/intro/intro_handler.h"

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/values.h"
#include "chrome/browser/ui/webui/intro/intro_ui.h"
#include "chrome/browser/ui/webui/intro/policy_store_observer.h"
#include "content/public/browser/web_ui.h"

IntroHandler::IntroHandler(
    base::RepeatingCallback<void(IntroChoice)> intro_callback,
    base::OnceCallback<void(DefaultBrowserChoice)> default_browser_callback,
    bool is_device_managed)
    : intro_callback_(std::move(intro_callback)),
      default_browser_callback_(std::move(default_browser_callback)),
      is_device_managed_(is_device_managed) {
  CHECK(intro_callback_, base::NotFatalUntil::M162);
  CHECK(default_browser_callback_, base::NotFatalUntil::M162);
}

IntroHandler::~IntroHandler() = default;

void IntroHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "continueWithoutAccount",
      base::BindRepeating(&IntroHandler::HandleContinueWithoutAccount,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "continueWithAccount",
      base::BindRepeating(&IntroHandler::HandleContinueWithAccount,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "initializeMainView",
      base::BindRepeating(&IntroHandler::HandleInitializeMainView,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setAsDefaultBrowser",
      base::BindRepeating(&IntroHandler::HandleSetAsDefaultBrowser,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getCanPinToTaskbar",
      base::BindRepeating(&IntroHandler::HandleGetCanPinToTaskbar,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "skipDefaultBrowser",
      base::BindRepeating(&IntroHandler::HandleSkipDefaultBrowser,
                          base::Unretained(this)));
}

void IntroHandler::OnJavascriptDisallowed() {
  policy_store_observer_.reset();
}

void IntroHandler::HandleContinueWithAccount(const base::ListValue& args) {
  CHECK(args.empty());
  intro_callback_.Run(IntroChoice::kContinueWithAccount);
}

void IntroHandler::HandleContinueWithoutAccount(const base::ListValue& args) {
  CHECK(args.empty());
  intro_callback_.Run(IntroChoice::kContinueWithoutAccount);
}

void IntroHandler::ResetIntroButtons() {
  if (IsJavascriptAllowed()) {
    FireWebUIListener("reset-intro-buttons");
  }
}

void IntroHandler::HandleInitializeMainView(const base::ListValue& args) {
  CHECK(args.empty());
  AllowJavascript();
  if (is_device_managed_ && !policy_store_observer_) {
    policy_store_observer_ = std::make_unique<PolicyStoreObserver>(
        base::BindOnce(&IntroHandler::FireManagedDisclaimerUpdate,
                       base::Unretained(this)));
  }
}

void IntroHandler::HandleSetAsDefaultBrowser(const base::ListValue& args) {
  CHECK(args.empty());
  if (default_browser_callback_) {
    std::move(default_browser_callback_)
        .Run(DefaultBrowserChoice::kClickSetAsDefault);
  }
}

void IntroHandler::HandleGetCanPinToTaskbar(const base::ListValue& args) {
  if (args.size() != 1 || !args[0].is_string()) {
    return;
  }

  AllowJavascript();
  ResolveJavascriptCallback(args[0].GetString(),
                            base::Value(can_pin_to_taskbar_));
}

void IntroHandler::HandleSkipDefaultBrowser(const base::ListValue& args) {
  CHECK(args.empty());
  if (default_browser_callback_) {
    std::move(default_browser_callback_).Run(DefaultBrowserChoice::kSkip);
  }
}

void IntroHandler::ResetDefaultBrowserButtons() {
  if (IsJavascriptAllowed()) {
    FireWebUIListener("reset-default-browser-buttons");
  }
}

void IntroHandler::SetCanPinToTaskbar() {
  if (can_pin_to_taskbar_) {
    return;
  }
  can_pin_to_taskbar_ = true;
  if (IsJavascriptAllowed()) {
    FireWebUIListener("can-pin-to-taskbar");
  }
}

void IntroHandler::FireManagedDisclaimerUpdate(std::string disclaimer) {
  CHECK(is_device_managed_, base::NotFatalUntil::M162);
  if (IsJavascriptAllowed()) {
    FireWebUIListener("managed-device-disclaimer-updated",
                      base::Value(std::move(disclaimer)));
  }
}
