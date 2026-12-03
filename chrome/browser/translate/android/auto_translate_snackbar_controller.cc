// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/translate/android/auto_translate_snackbar_controller.h"

#include <memory>
#include <string>
#include <utility>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "components/translate/core/browser/translate_manager.h"
#include "components/translate/core/browser/translate_metrics_logger.h"
#include "components/translate/core/common/translate_metrics.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/translate/android/jni_headers/AutoTranslateSnackbarController_jni.h"

namespace translate {

namespace {

// Default implementation of the AutoTranslateSnackbarController::Bridge
// interface, which just calls the appropriate Java methods in each case.
class BridgeImpl : public AutoTranslateSnackbarController::Bridge {
 public:
  ~BridgeImpl() override;

  bool CreateAutoTranslateSnackbarController(
      JNIEnv* env,
      content::WebContents* web_contents,
      AutoTranslateSnackbarController* native_auto_translate_snackbar)
      override {
    CHECK(!java_auto_translate_snackbar_controller_);
    java_auto_translate_snackbar_controller_ =
        Java_AutoTranslateSnackbarController_create(
            env, web_contents,
            jni_zero::MakeRaw(native_auto_translate_snackbar));
    return static_cast<bool>(java_auto_translate_snackbar_controller_);
  }

  void ShowSnackbar(JNIEnv* env, std::string target_language) override {
    if (!CanShowSnackbar()) {
      return;
    }
    // Set `is_showing_` before the JNI call, as showing the snackbar can
    // synchronously dismiss an existing snackbar and destroy `this` (or
    // synchronously dismiss this snackbar via `WasDismissed()`).
    is_showing_ = true;
    jni_zero::ScopedJavaLocalRef<jobject> controller(
        java_auto_translate_snackbar_controller_);
    Java_AutoTranslateSnackbarController_show(env, controller,
                                              std::move(target_language));
  }

  bool CanShowSnackbar() override {
    return bool(java_auto_translate_snackbar_controller_);
  }

  void WasDismissed() override {
    is_showing_ = false;
    if (java_auto_translate_snackbar_controller_) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      Java_AutoTranslateSnackbarController_clearNativePtr(
          env, java_auto_translate_snackbar_controller_);
      java_auto_translate_snackbar_controller_.Reset();
    }
  }

  bool IsSnackbarShowing() override { return is_showing_; }

  void DismissSnackbar(JNIEnv* env) override {
    if (!CanShowSnackbar()) {
      return;
    }
    Java_AutoTranslateSnackbarController_dismiss(
        env, java_auto_translate_snackbar_controller_);
    WasDismissed();
  }

 private:
  jni_zero::ScopedJavaGlobalRef<jobject>
      java_auto_translate_snackbar_controller_;
  bool is_showing_ = false;
};

BridgeImpl::~BridgeImpl() {
  WasDismissed();
}

}  // namespace

AutoTranslateSnackbarController::Bridge::~Bridge() = default;

AutoTranslateSnackbarController::AutoTranslateSnackbarController(
    content::WebContents* web_contents,
    const base::WeakPtr<TranslateManager>& translate_manager,
    std::unique_ptr<Bridge> bridge)
    : web_contents_(web_contents),
      translate_manager_(translate_manager),
      bridge_(std::move(bridge)) {}

AutoTranslateSnackbarController::AutoTranslateSnackbarController(
    content::WebContents* web_contents,
    const base::WeakPtr<TranslateManager>& translate_manager)
    : AutoTranslateSnackbarController(web_contents,
                                      translate_manager,
                                      std::make_unique<BridgeImpl>()) {}

AutoTranslateSnackbarController::~AutoTranslateSnackbarController() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  has_pending_show_ = false;
  JNIEnv* env = jni_zero::AttachCurrentThread();
  bridge_->DismissSnackbar(env);
}

void AutoTranslateSnackbarController::ShowSnackbar(
    const std::string& target_language) {
  // Cancel any previously queued show request so only the latest target
  // language is displayed.
  weak_ptr_factory_.InvalidateWeakPtrs();
  has_pending_show_ = true;

  // Defer pushing onto Android's SnackbarManager to a separate UI task.
  // SnackbarManager.showSnackbar() can synchronously evict an UndoBarController
  // snackbar and commit a pending tab closure, destroying WebContents (along
  // with ChromeTranslateClient and TranslateManager) while ShowTranslateUI() is
  // still on the stack.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&AutoTranslateSnackbarController::ShowSnackbarInternal,
                     weak_ptr_factory_.GetWeakPtr(), target_language));
}

void AutoTranslateSnackbarController::ShowSnackbarInternal(
    std::string target_language) {
  has_pending_show_ = false;
  if (web_contents_ &&
      web_contents_->GetVisibility() == content::Visibility::HIDDEN) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  if (bridge_->IsSnackbarShowing()) {
    bridge_->DismissSnackbar(env);
  }
  // If this is the first time ShowSnackbar has been called, a previous
  // snackbar was dismissed, or the Java AutoTranslateSnackbar failed to be
  // created last time, create it.
  if (!bridge_->CanShowSnackbar() &&
      !bridge_->CreateAutoTranslateSnackbarController(env, web_contents_,
                                                      this)) {
    // The Java AutoTranslateSnackbar failed to create, such as
    // when the activity is being destroyed, so there is no Snackbar to show.
    return;
  }
  // Do not access `this` after this call; showing the snackbar can
  // synchronously destroy WebContents.
  bridge_->ShowSnackbar(env, std::move(target_language));
}

bool AutoTranslateSnackbarController::IsShowing() {
  return has_pending_show_ || bridge_->IsSnackbarShowing();
}

void AutoTranslateSnackbarController::OnDismissNoAction() {
  bridge_->WasDismissed();
}

void AutoTranslateSnackbarController::OnUndoActionPressed(
    std::string target_language) {
  weak_ptr_factory_.InvalidateWeakPtrs();
  has_pending_show_ = false;
  bridge_->WasDismissed();
  if (!translate_manager_) {
    return;
  }
  ReportCompactInfobarEvent(InfobarEvent::INFOBAR_REVERT);
  translate_manager_->GetActiveTranslateMetricsLogger()->LogUIInteraction(
      UIInteraction::kRevert);
  translate_manager_->RevertTranslation();
  translate_manager_->ShowTranslateUI(/* source_code */ std::nullopt,
                                      target_language,
                                      /* auto_translate */ false,
                                      /* triggered_from_menu */ false);
}

void AutoTranslateSnackbarController::NativeDismissSnackbar() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  has_pending_show_ = false;
  JNIEnv* env = jni_zero::AttachCurrentThread();
  bridge_->DismissSnackbar(env);
}

}  // namespace translate

DEFINE_JNI(AutoTranslateSnackbarController)
