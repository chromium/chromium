// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_EDIT_DIALOG_ANDROID_PASSWORD_EDIT_DIALOG_BRIDGE_H_
#define CHROME_BROWSER_PASSWORD_EDIT_DIALOG_ANDROID_PASSWORD_EDIT_DIALOG_BRIDGE_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/password_edit_dialog/android/jni_headers/PasswordEditDialogBridge_shared_jni.h"
#include "chrome/browser/password_edit_dialog/android/password_edit_dialog_bridge_delegate.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}  // namespace content

// The bridge to invoke password edit dialog in Java from native password
// manager code.
// The native code owns the lifetime of the bridge.
// PasswordEditDialogBridge::Create() creates an instance of the bridge. It can
// return nullptr when WebContents is not attached to any window. Show()
// displays the dialog on the screen.
//
// OnDialogAccepted callback is called when the user accepts saving the
// presented password (by tapping Update button). The callback parameters denote
// the username and the password that are going to be saved. The dialog will be
// dismissed after this callback, feature code shouldn't call Dismiss from
// callback implementation to dismiss the dialog.
//
// OnDialogDismissed callback is called when the dialog is dismissed either from
// user interactions or from the call to Dismiss() method. The implementation of
// this callback should destroy the dialog bridge instance.
//
// Here is how typically dialog bridge is created:
//   m_dialog_bridge = PasswordEditDialogBridge::Create(web_contents,
//       base::BindOnce(&OnDialogAccepted),base::BindOnce(&OnDialogDismissed));
//   if (m_dialog_bridge) m_dialog_bridge->ShowUpdatePasswordDialog(...);
//
// The owning class should dismiss displayed dialog during its own destruction:
//   if (m_dialog_bridge) m_dialog_bridge->Dismiss();
//
// Dialog bridge instance should be destroyed in OnDialogDismissed callback:
//   void OnDialogDismissed() {
//     m_dialog_bridge.reset();
//   }
//
// The PasswordEditDialog is the interface created to facilitate mocking in
// tests. PasswordEditDialogBridge contains the implementation.
class PasswordEditDialog {
 public:
  using DialogAcceptedCallback =
      base::OnceCallback<void(const std::u16string&, const std::u16string&)>;
  using DialogDismissedCallback = base::OnceCallback<void(bool)>;

  virtual ~PasswordEditDialog();

  // Calls Java side of the bridge to display password edit modal dialog.
  virtual void ShowPasswordEditDialog(
      const std::vector<std::u16string>& usernames,
      const std::u16string& username,
      const std::u16string& password,
      const std::optional<std::string>& account_email,
      bool is_saving_blocked_by_trusted_vault_error) = 0;

  // Dismisses displayed dialog. The owner of PasswordEditDialogBridge should
  // call this function to correctly dismiss and destroy the dialog. The object
  // can be safely destroyed after dismiss callback is executed.
  virtual void Dismiss() = 0;
};

class PasswordEditDialogBridge : public PasswordEditDialog {
 public:
  ~PasswordEditDialogBridge() override;

  // Creates and returns an instance of PasswordEditDialogBridge and
  // corresponding Java counterpart.
  // Returns nullptr if |web_contents| is not attached to a window.
  static std::unique_ptr<PasswordEditDialog> Create(
      content::WebContents* web_contents,
      PasswordEditDialogBridgeDelegate* delegate);

  // Disallow copy and assign.
  PasswordEditDialogBridge(const PasswordEditDialogBridge&) = delete;
  PasswordEditDialogBridge& operator=(const PasswordEditDialogBridge&) = delete;

  // Calls Java side of the bridge to display password edit modal dialog.
  void ShowPasswordEditDialog(
      const std::vector<std::u16string>& usernames,
      const std::u16string& username,
      const std::u16string& password,
      const std::optional<std::string>& account_email,
      bool is_saving_blocked_by_trusted_vault_error) override;

  // Dismisses displayed dialog. The owner of PasswordEditDialogBridge should
  // call this function to correctly dismiss and destroy the dialog. The object
  // can be safely destroyed after dismiss callback is executed.
  void Dismiss() override;

  // Called from Java to indicate that the user tapped the positive button with
  // |username| and
  // |password| which are going to be saved.
  void OnDialogAccepted(const std::u16string& username,
                        const std::u16string& password);

  // Called from Java when the modal dialog is dismissed.
  void OnDialogDismissed(bool dialogAccepted);

  // Called from Java to identify whether the credential to be saved/updated
  // will be saved/updated in the account storage.
  bool IsUsingAccountStorage(const std::u16string& username);

 private:
  PasswordEditDialogBridge(jni_zero::JavaRef<JWindowAndroid> jwindow_android,
                           PasswordEditDialogBridgeDelegate* delegate);

  jni_zero::ScopedJavaGlobalRef<JPasswordEditDialogBridge>
      java_password_dialog_;
  raw_ptr<PasswordEditDialogBridgeDelegate> delegate_;
};

#endif  // CHROME_BROWSER_PASSWORD_EDIT_DIALOG_ANDROID_PASSWORD_EDIT_DIALOG_BRIDGE_H_
