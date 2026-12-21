// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/glic_split_button_delegate.h"

#include <optional>
#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/browser_ui/activity_list_bubble/glic_activity_list_bubble_controller.h"
#include "chrome/browser/glic/browser_ui/activity_list_bubble/glic_activity_row_view_model.h"
#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_controller.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_ui_state.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/actor/core/task_id.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/glic/android/jni_headers/GlicActivityRowData_jni.h"
#include "chrome/browser/glic/android/jni_headers/GlicSplitButtonDelegateBridge_jni.h"

namespace glic {

using jni_zero::AttachCurrentThread;

// C++ implementation of GlicSplitButtonDelegate for Android.
// Acts as JNI bridge to forward C++ split button requests to Java's
// GlicSplitButtonDelegateBridge.
class GlicSplitButtonDelegateAndroid : public GlicSplitButtonDelegate {
 public:
  GlicSplitButtonDelegateAndroid(
      BrowserWindowInterface& browser,
      base::WeakPtr<GlicNudgeController> controller,
      const jni_zero::ScopedJavaGlobalRef<JGlicSplitButtonDelegateBridge>&
          j_delegate)
      : activity_hub_enabled_(GetGlicProviderSpec(browser.GetProfile())
                                  .SupportsFeature(GlicFeature::kActivityHub)),
        controller_(controller),
        j_delegate_(j_delegate) {
    CHECK(controller_);
    controller_->SetHorizontalTabsDelegate(this);
    if (auto* split_controller = GlicSplitButtonController::From(&browser)) {
      split_controller_ = split_controller->GetWeakPtr();
    }
    if (auto* bubble_controller =
            GlicActivityListBubbleController::From(&browser)) {
      bubble_controller_ = bubble_controller->GetWeakPtr();
    }
  }

  GlicSplitButtonDelegateAndroid(const GlicSplitButtonDelegateAndroid&) =
      delete;
  GlicSplitButtonDelegateAndroid& operator=(
      const GlicSplitButtonDelegateAndroid&) = delete;
  ~GlicSplitButtonDelegateAndroid() override {
    if (controller_) {
      controller_->SetHorizontalTabsDelegate(nullptr);
    }
  }

  // GlicSplitButtonDelegate:
  void OnTriggerGlicNudgeUI(NudgeParams params) override {
    Java_GlicSplitButtonDelegateBridge_onTriggerGlicNudgeUi(
        AttachCurrentThread(), j_delegate_, params.label,
        params.anchored_message_text, params.prompt_suggestion.value_or(""));
  }

  void OnHideGlicNudgeUI() override {
    Java_GlicSplitButtonDelegateBridge_onHideGlicNudgeUi(AttachCurrentThread(),
                                                         j_delegate_);
  }

  bool GetIsShowingGlicNudge() override {
    return Java_GlicSplitButtonDelegateBridge_getIsShowingGlicNudge(
        AttachCurrentThread(), j_delegate_);
  }

  void ShowGlicSecondaryButton() override {
    Java_GlicSplitButtonDelegateBridge_showGlicActorTaskIcon(
        AttachCurrentThread(), j_delegate_);
  }

  void HideGlicSecondaryButton() override {
    Java_GlicSplitButtonDelegateBridge_hideGlicActorTaskIcon(
        AttachCurrentThread(), j_delegate_);
  }

  bool GetIsShowingGlicSecondaryNudge() override {
    return Java_GlicSplitButtonDelegateBridge_getIsShowingGlicActorTaskIconNudge(
        AttachCurrentThread(), j_delegate_);
  }

  void SetGlicSecondaryNudgeLabel(const std::u16string& nudge_label) override {
    Java_GlicSplitButtonDelegateBridge_setGlicActorNudgeLabel(
        AttachCurrentThread(), j_delegate_, nudge_label);
  }

  void TriggerGlicSecondaryNudge(const std::u16string& nudge_label) override {
    Java_GlicSplitButtonDelegateBridge_triggerGlicActorNudge(
        AttachCurrentThread(), j_delegate_, nudge_label);
  }

  void SetGlicSecondaryButtonPressedState(bool pressed) override {
    Java_GlicSplitButtonDelegateBridge_setGlicActorNudgePressedState(
        AttachCurrentThread(), j_delegate_, pressed);
  }

  void UpdateGlicSplitButtonUi(const GlicSplitButtonUiState& state) override {
    Java_GlicSplitButtonDelegateBridge_updateSplitButtonUi(
        AttachCurrentThread(), j_delegate_, state.secondary_action,
        state.secondary_icon, state.secondary_label);
  }

  void ShowActivityListBubble() override {
    if (!bubble_controller_) {
      return;
    }
    std::vector<GlicActivityRowViewModel> rows =
        bubble_controller_->CreateRowViewModels();

    constexpr int kNoTaskId = -1;
    JNIEnv* env = AttachCurrentThread();
    std::vector<jni_zero::ScopedJavaLocalRef<JGlicActivityRowData>> j_rows;
    j_rows.reserve(rows.size());
    for (const auto& row : rows) {
      const bool has_task_id = row.task_id.has_value();
      const bool has_conversation_id =
          row.conversation_id.has_value() && !row.conversation_id->empty();
      if (!has_task_id && !has_conversation_id) {
        continue;
      }
      j_rows.push_back(Java_GlicActivityRowData_Constructor(
          env, has_task_id ? row.task_id->value() : kNoTaskId,
          has_conversation_id ? row.conversation_id : std::nullopt, row.title,
          row.subtitle, row.icon, row.is_enabled, row.has_tab, row.needs_review,
          row.is_highlighted, row.tab_id));
    }
    if (j_rows.empty()) {
      return;
    }
    Java_GlicSplitButtonDelegateBridge_showActivityListBubble(env, j_delegate_,
                                                              j_rows);
    // All rows may be skipped, in which case the bubble is not shown.
    if (IsActivityListBubbleShowing()) {
      bubble_controller_->OnBubbleShown();
    }
  }

  void CloseActivityListBubble() override {
    Java_GlicSplitButtonDelegateBridge_closeActorTaskListBubble(
        AttachCurrentThread(), j_delegate_);
  }

  bool IsActivityListBubbleShowing() override {
    return Java_GlicSplitButtonDelegateBridge_isActorTaskListBubbleShowing(
        AttachCurrentThread(), j_delegate_);
  }

  void SetGlicShowState(bool show) override {
    Java_GlicSplitButtonDelegateBridge_setGlicShowState(AttachCurrentThread(),
                                                        j_delegate_, show);
  }

  void SetGlicPanelIsOpen(bool open) override {
    Java_GlicSplitButtonDelegateBridge_setGlicPanelIsOpen(AttachCurrentThread(),
                                                          j_delegate_, open);
  }

  // Methods invoked from Java GlicSplitButtonDelegateBridge via JNI:
  void OnNudgeActivity(GlicNudgeActivity activity) {
    if (controller_) {
      controller_->OnNudgeActivity(activity);
    }
  }

  void OnTaskRowClicked(int task_id) {
    if (bubble_controller_) {
      bubble_controller_->OnTaskRowClicked(actor::TaskId(task_id));
    }
  }

  void OnConversationRowClicked(const std::string& conversation_id) {
    if (bubble_controller_) {
      bubble_controller_->OnConversationRowClicked(conversation_id);
    }
  }

  void OnGlicActorButtonClicked() {
    if (activity_hub_enabled_ && split_controller_) {
      split_controller_->OnSecondaryButtonClicked();
    } else if (bubble_controller_) {
      bubble_controller_->ShowBubble();
    }
  }

  void OnActorTaskListBubbleDismissed() {
    if (bubble_controller_) {
      bubble_controller_->OnBubbleDestroyed();
    }
  }

  void Destroy() { delete this; }

 private:
  // Whether the Activity Hub is enabled for the browser's profile. A profile's
  // provider doesn't change, so this is computed once.
  const bool activity_hub_enabled_;
  base::WeakPtr<GlicNudgeController> controller_;
  base::WeakPtr<GlicSplitButtonController> split_controller_;
  base::WeakPtr<GlicActivityListBubbleController> bubble_controller_;
  jni_zero::ScopedJavaGlobalRef<JGlicSplitButtonDelegateBridge> j_delegate_;
};

static int64_t JNI_GlicSplitButtonDelegateBridge_Create(
    JNIEnv* env,
    BrowserWindowInterface* browser,
    jni_zero::JavaRef<JGlicSplitButtonDelegateBridge> j_delegate) {
  if (!browser) {
    return 0l;
  }
  GlicNudgeController* glic_nudge_controller =
      GlicNudgeController::From(browser);
  if (!glic_nudge_controller) {
    // TODO(crbug.com/484037810): CHECK instead.
    return 0l;
  }
  return reinterpret_cast<int64_t>(new GlicSplitButtonDelegateAndroid(
      *browser, glic_nudge_controller->GetWeakPtr(),
      jni_zero::ScopedJavaGlobalRef<JGlicSplitButtonDelegateBridge>(
          j_delegate)));
}

DEFINE_JNI(GlicSplitButtonDelegateBridge)

}  // namespace glic
