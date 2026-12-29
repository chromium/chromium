// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_JAVASCRIPT_DIALOGS_ANDROID_TAB_MODAL_DIALOG_VIEW_ANDROID_H_
#define COMPONENTS_JAVASCRIPT_DIALOGS_ANDROID_TAB_MODAL_DIALOG_VIEW_ANDROID_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "components/javascript_dialogs/android/jni_headers/JavascriptTabModalDialog_shared_jni.h"
#include "components/javascript_dialogs/tab_modal_dialog_view.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "third_party/jni_zero/jni_zero.h"

namespace javascript_dialogs {

// An Android version of a JavaScript dialog that automatically dismisses itself
// when the user switches away to a different tab, used for WebContentses that
// are browser tabs.
class TabModalDialogViewAndroid : public TabModalDialogView {
 public:
  TabModalDialogViewAndroid(const TabModalDialogViewAndroid&) = delete;
  TabModalDialogViewAndroid& operator=(const TabModalDialogViewAndroid&) =
      delete;

  ~TabModalDialogViewAndroid() override;

  static base::WeakPtr<TabModalDialogViewAndroid> Create(
      content::WebContents* parent_web_contents,
      content::WebContents* alerting_web_contents,
      const std::u16string& title,
      content::JavaScriptDialogType dialog_type,
      const std::u16string& message_text,
      const std::u16string& default_prompt_text,
      content::JavaScriptDialogManager::DialogClosedCallback
          callback_on_button_clicked,
      base::OnceClosure callback_on_cancelled);

  // TabModalDialogView:
  void CloseDialogWithoutCallback() override;
  std::u16string GetUserInput() override;

  void Accept(JNIEnv* env, jni_zero::JavaRef<jstring> prompt);
  void Cancel(bool button_clicked);

 private:
  TabModalDialogViewAndroid(
      content::WebContents* parent_web_contents,
      content::WebContents* alerting_web_contents,
      const std::u16string& title,
      content::JavaScriptDialogType dialog_type,
      const std::u16string& message_text,
      const std::u16string& default_prompt_text,
      content::JavaScriptDialogManager::DialogClosedCallback
          callback_on_button_clicked,
      base::OnceClosure callback_on_cancelled);

  void Show();

  std::unique_ptr<TabModalDialogViewAndroid> dialog_;
  jni_zero::ScopedJavaGlobalRef<JJavascriptTabModalDialog> dialog_jobject_;
  jni_zero::ScopedJavaGlobalWeakRef<JWindowAndroid> jwindow_weak_ref_;

  content::JavaScriptDialogManager::DialogClosedCallback
      callback_on_button_clicked_;
  base::OnceClosure callback_on_cancelled_;

  base::WeakPtrFactory<TabModalDialogViewAndroid> weak_factory_{this};
};

}  // namespace javascript_dialogs

#endif  // COMPONENTS_JAVASCRIPT_DIALOGS_ANDROID_TAB_MODAL_DIALOG_VIEW_ANDROID_H_
