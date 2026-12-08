// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_PASSWORDS_PASSWORD_GENERATION_POPUP_CONTROLLER_H_
#define CHROME_BROWSER_UI_PASSWORDS_PASSWORD_GENERATION_POPUP_CONTROLLER_H_

#include <string>

#include "chrome/browser/ui/autofill/autofill_popup_view_delegate.h"

namespace password_manager {
class PasswordString;
}

class PasswordGenerationPopupController
    : public autofill::AutofillPopupViewDelegate {
 public:
  enum GenerationUIState {
    // Generated password is offered in the popup but not filled yet.
    kOfferGeneration,
    // The generated password was accepted.
    kEditGeneratedPassword,
  };

  // Called by the view when the password was accepted.
  virtual void PasswordAccepted() = 0;

  // Called by the view when the password was rejected.
  virtual void PasswordRejected() = 0;

  // Starts the time measurement that prevents accepting the generated password
  // too early. If the time measurement is already ongoing or has been made,
  // this method is a no-op.
  virtual void OnPopupPainted() = 0;

  // Returns the email of current primary account. Returns empty string if no
  // account is signed in.
  virtual std::u16string GetPrimaryAccountEmail() = 0;

  // Accessors
  virtual GenerationUIState state() const = 0;
  virtual bool accept_button_selected() const = 0;
  virtual bool cancel_button_selected() const = 0;
  virtual const password_manager::PasswordString& password() const = 0;

  // Translated strings
  virtual std::u16string SuggestedText() const = 0;
  virtual const std::u16string& HelpText() const = 0;

 protected:
  ~PasswordGenerationPopupController() override = default;
};

#endif  // CHROME_BROWSER_UI_PASSWORDS_PASSWORD_GENERATION_POPUP_CONTROLLER_H_
