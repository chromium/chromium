// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_MANUAL_FILLING_VIEW_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_MANUAL_FILLING_VIEW_ANDROID_H_

#include <jni.h>

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "chrome/android/features/keyboard_accessory/internal/jni/ManualFillingComponentBridge_shared_jni.h"
#include "chrome/browser/autofill/manual_filling_view_interface.h"
#include "chrome/browser/keyboard_accessory/android/accessory_sheet_data.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}  // namespace content

class ManualFillingController;

// This Android-specific implementation of the |ManualFillingViewInterface|
// is the native counterpart of the |PasswordAccessoryViewBridge| java class.
// It's owned by a ManualFillingController which is bound to an activity.
class ManualFillingViewAndroid : public ManualFillingViewInterface {
 public:
  // Builds the UI for the |controller|.
  ManualFillingViewAndroid(ManualFillingController* controller,
                           content::WebContents* web_contents);

  ManualFillingViewAndroid(const ManualFillingViewAndroid&) = delete;
  ManualFillingViewAndroid& operator=(const ManualFillingViewAndroid&) = delete;

  ~ManualFillingViewAndroid() override;

  // ManualFillingViewInterface:
  void OnItemsAvailable(autofill::AccessorySheetData data) override;
  void OnAccessoryActionAvailabilityChanged(
      ShouldShowAction shouldShowAction,
      autofill::AccessoryAction action) override;
  void CloseAccessorySheet() override;
  void SwapSheetWithKeyboard() override;
  void Show(
      WaitForKeyboard wait_for_keyboard,
      ShouldShowOnLargeFormFactor should_show_on_large_form_factor) override;
  void Hide() override;
  void ShowAccessorySheetTab(
      const autofill::AccessoryTabType& tab_type) override;
  void SetSelectedSuggestion(std::optional<int> suggestion_index) override;
  bool Navigate(autofill::NavigationAction action) override;
  bool AcceptFallback() override;
  // Called from Java via JNI:
  void OnFillingTriggered(JNIEnv* env,
                          autofill::AccessoryTabType tab_type,
                          jni_zero::JavaRef<JUserInfoField> j_user_info_field);
  void OnPasskeySelected(autofill::AccessoryTabType tab_type,
                         const std::vector<uint8_t>& passkey);
  void OnOptionSelected(autofill::AccessoryAction selected_action);
  void OnToggleChanged(autofill::AccessoryAction selected_action, bool enabled);
  void RequestAccessorySheet(autofill::AccessoryTabType tab_type);
  void OnViewDestroyed();

 private:
  jni_zero::ScopedJavaGlobalRef<JManualFillingComponentBridge>
  GetOrCreateJavaObject();

  scoped_refptr<base::SequencedTaskRunner> background_task_runner_ =
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::TaskPriority::BEST_EFFORT});

  // The controller provides data for this view and owns it.
  raw_ptr<ManualFillingController> controller_;

  // WebContents object that the controller and the bridge correspond to.
  raw_ptr<content::WebContents> web_contents_;

  // The corresponding java object. Use `GetOrCreateJavaObject()` to access.
  jni_zero::ScopedJavaGlobalRef<JManualFillingComponentBridge>
      java_object_internal_;
};

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_MANUAL_FILLING_VIEW_ANDROID_H_
