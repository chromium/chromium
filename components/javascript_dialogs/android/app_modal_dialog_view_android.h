// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_JAVASCRIPT_DIALOGS_ANDROID_APP_MODAL_DIALOG_VIEW_ANDROID_H_
#define COMPONENTS_JAVASCRIPT_DIALOGS_ANDROID_APP_MODAL_DIALOG_VIEW_ANDROID_H_

#include <memory>
#include <string>

#include "components/javascript_dialogs/android/jni_headers/JavascriptAppModalDialog_shared_jni.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/native_ui_types.h"

namespace javascript_dialogs {

class AppModalDialogController;

class AppModalDialogViewAndroid : public AppModalDialogView {
 public:
  AppModalDialogViewAndroid(
      JNIEnv* env,
      std::unique_ptr<javascript_dialogs::AppModalDialogController> controller,
      gfx::NativeWindow parent);

  AppModalDialogViewAndroid(const AppModalDialogViewAndroid&) = delete;
  AppModalDialogViewAndroid& operator=(const AppModalDialogViewAndroid&) =
      delete;

  ~AppModalDialogViewAndroid() override;

  // AppModalDialogView:
  void ShowAppModalDialog() override;
  void ActivateAppModalDialog() override;
  void CloseAppModalDialog() override;
  void AcceptAppModalDialog() override;
  void CancelAppModalDialog() override;
  bool IsShowing() const override;

  // Called when java confirms or cancels the dialog.
  void DidAcceptAppModalDialog(const std::u16string& prompt_text,
                               bool suppress_js_dialogs);
  void DidCancelAppModalDialog(bool suppress_js_dialogs);

  const jni_zero::ScopedJavaGlobalRef<JJavascriptAppModalDialog>&
  GetDialogObject() const;

 private:
  std::unique_ptr<AppModalDialogController> controller_;
  jni_zero::ScopedJavaGlobalRef<JJavascriptAppModalDialog> dialog_jobject_;
  jni_zero::ScopedJavaGlobalWeakRef<JWindowAndroid> parent_jobject_weak_ref_;
};

}  // namespace javascript_dialogs

#endif  // COMPONENTS_JAVASCRIPT_DIALOGS_ANDROID_APP_MODAL_DIALOG_VIEW_ANDROID_H_
