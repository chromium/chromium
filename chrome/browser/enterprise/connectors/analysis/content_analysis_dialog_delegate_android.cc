// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate_android.h"

#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/grit/generated_resources.h"
#include "components/enterprise/connectors/core/content_analysis_delegate_base.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/modal_dialog_wrapper.h"
#include "ui/android/window_android.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/range/range.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/enterprise/connectors/analysis/android/jni_headers/ContentAnalysisDialogBridge_jni.h"

namespace enterprise_connectors {

// static
std::unique_ptr<ContentAnalysisDialogDelegateBase>
ContentAnalysisDialogDelegateBase::Create(
    ContentAnalysisDelegateBase* delegate,
    content::WebContents::Getter web_contents_getter,
    bool is_cloud,
    DeepScanAccessPoint access_point,
    int files_count,
    FinalContentAnalysisResult final_result) {
  return std::make_unique<ContentAnalysisDialogDelegateAndroid>(
      delegate, std::move(web_contents_getter), is_cloud, access_point,
      files_count, final_result);
}

ContentAnalysisDialogDelegateAndroid::ContentAnalysisDialogDelegateAndroid(
    ContentAnalysisDelegateBase* delegate,
    content::WebContents::Getter web_contents_getter,
    bool is_cloud,
    DeepScanAccessPoint access_point,
    int files_count,
    FinalContentAnalysisResult final_result)
    : ContentAnalysisDialogDelegateBase(delegate,
                                        std::move(web_contents_getter),
                                        is_cloud,
                                        access_point,
                                        files_count,
                                        final_result) {}

ContentAnalysisDialogDelegateAndroid::~ContentAnalysisDialogDelegateAndroid() {
  if (java_bridge_) {
    // Releases the Java side's native callbacks before dismissing the dialog,
    // so no callback reaches `this` during destruction.
    Java_ContentAnalysisDialogBridge_destroy(
        base::android::AttachCurrentThread(), java_bridge_);
  }
}

bool ContentAnalysisDialogDelegateAndroid::CanShowDialog() {
  // A tab-modal dialog can only be shown on top of a real browser tab, in a
  // window with a `ModalDialogManager` and an Android `Context`.
  content::WebContents* web_contents = web_contents_getter().Run();
  if (!web_contents || !TabAndroid::FromWebContents(web_contents)) {
    return false;
  }
  ui::WindowAndroid* window = web_contents->GetTopLevelNativeWindow();
  return window && window->GetModalDialogManagerBridge() &&
         window->GetContext();
}

void ContentAnalysisDialogDelegateAndroid::ShowDialog(CloseCallback on_closed) {
  CHECK(!IsDialogShowing());
  CHECK(!java_bridge_);
  content::WebContents* web_contents = web_contents_getter().Run();
  CHECK(web_contents);
  on_closed_ = std::move(on_closed);
  Observe(web_contents);
  MaybeReshowDialog();
}

void ContentAnalysisDialogDelegateAndroid::CreateAndShowJavaDialog(
    content::WebContents* web_contents) {
  CHECK(!java_bridge_);
  ui::WindowAndroid* window = web_contents->GetTopLevelNativeWindow();
  if (!window || !window->GetModalDialogManagerBridge()) {
    return;
  }
  base::android::ScopedJavaLocalRef<jobject> context = window->GetContext();
  if (!context) {
    return;
  }

  JNIEnv* env = base::android::AttachCurrentThread();
  java_bridge_ = Java_ContentAnalysisDialogBridge_Constructor(
      env, window->GetJavaObject(), context,
      base::BindOnce(&ContentAnalysisDialogDelegateAndroid::OnDismissed,
                     weak_ptr_factory_.GetWeakPtr()),
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroid::OnJustificationChanged,
          weak_ptr_factory_.GetWeakPtr()),
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroid::OnMessageLinkClicked,
          weak_ptr_factory_.GetWeakPtr()),
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroid::OnLearnMoreLinkClicked,
          weak_ptr_factory_.GetWeakPtr()));
  CHECK(java_bridge_);

  Layout();
  if (!justification_.empty()) {
    // Restore the text the user typed in a previous Java dialog. This goes
    // through Java's `TextWatcher`, which re-pushes the length label and
    // buttons for the restored text.
    Java_ContentAnalysisDialogBridge_setJustificationText(env, java_bridge_,
                                                          justification_);
  }
  Java_ContentAnalysisDialogBridge_show(env, java_bridge_);
}

bool ContentAnalysisDialogDelegateAndroid::IsDialogShowing() const {
  return !on_closed_.is_null();
}

void ContentAnalysisDialogDelegateAndroid::UpdateDialogAppearance() {
  // While hidden there is no Java dialog to update; the current state is laid
  // out when the dialog is shown again.
  if (!java_bridge_) {
    return;
  }
  Layout();
}

void ContentAnalysisDialogDelegateAndroid::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility != content::Visibility::VISIBLE) {
    return;
  }
  // The tab is shown before `TabModalLifetimeHandler` learns about the tab
  // switch and dismisses all tab-modal dialogs with `TAB_SWITCHED`, so showing
  // the dialog synchronously here would get it dismissed right away. Post the
  // task so it runs once the Java tab switching logic is done.
  PostMaybeReshowDialog();
}

void ContentAnalysisDialogDelegateAndroid::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument() ||
      navigation_handle->HasCommitted()) {
    return;
  }
  PostMaybeReshowDialog();
}

void ContentAnalysisDialogDelegateAndroid::PostMaybeReshowDialog() {
  if (!IsDialogShowing() || java_bridge_) {
    return;
  }
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(&ContentAnalysisDialogDelegateAndroid::MaybeReshowDialog,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ContentAnalysisDialogDelegateAndroid::MaybeReshowDialog() {
  if (!IsDialogShowing() || java_bridge_) {
    return;
  }
  // The activity-scoped `ModalDialogManager` would show the dialog on top of
  // whichever tab is in front rather than on top of `contents`, and the tab
  // may have been hidden again or have lost its window since the task was
  // posted. Like the desktop web-modal dialog, which is only shown once its
  // tab is visible, keep the dialog hidden until `OnVisibilityChanged()`
  // reports the tab as visible.
  content::WebContents* contents = web_contents_getter().Run();
  if (!contents || contents->GetVisibility() != content::Visibility::VISIBLE ||
      !CanShowDialog()) {
    return;
  }
  CreateAndShowJavaDialog(contents);
}

void ContentAnalysisDialogDelegateAndroid::RunCloseCallback(
    CloseReason reason) {
  Observe(nullptr);
  if (on_closed_) {
    // This may delete `this`, so nothing should be done after.
    std::move(on_closed_).Run(reason);
  }
}

std::u16string ContentAnalysisDialogDelegateAndroid::GetDialogTitle() const {
  if (access_point() != DeepScanAccessPoint::PASTE) {
    return std::u16string();
  }
  switch (dialog_state()) {
    case State::FAILURE:
      return l10n_util::GetStringUTF16(
          IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION);
    case State::WARNING:
      return l10n_util::GetStringUTF16(
          IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_WARN_TITLE);
    case State::PENDING:
    case State::SUCCESS:
    case State::FORCE_SAVE_TO_CLOUD:
      return std::u16string();
  }
}

std::u16string ContentAnalysisDialogDelegateAndroid::GetAndroidDialogMessage()
    const {
  if (is_pending()) {
    return l10n_util::GetStringUTF16(
        IDS_ENTERPRISE_CONTENT_ANALYSIS_PENDING_MESSAGE);
  }
  if (access_point() == DeepScanAccessPoint::PASTE && is_warning() &&
      !has_custom_message()) {
    return l10n_util::GetStringUTF16(
        IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_WARN_LABEL);
  }
  return GetDialogMessage();
}

ContentAnalysisDialogDelegateAndroid::DialogButtons
ContentAnalysisDialogDelegateAndroid::GetDialogButtons() const {
  switch (dialog_state()) {
    case State::PENDING:
      if (!base::FeatureList::IsEnabled(
              kEnablePendingDialogCancelButtonAndroid)) {
        return {};
      }
      return {.cancel_text = GetCancelButtonText()};
    case State::FAILURE:
      return {.cancel_text = GetCancelButtonText()};
    case State::SUCCESS:
      return {};
    case State::WARNING:
      return {
          .cancel_text = GetCancelButtonText(),
          .accept_text = l10n_util::GetStringUTF16(
              access_point() == DeepScanAccessPoint::PASTE
                  ? IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_WARN_CONTINUE_BUTTON
                  : IDS_DEEP_SCANNING_DIALOG_PROCEED_BUTTON),
          .accept_enabled =
              ShouldShowJustification()
                  ? IsBypassJustificationLengthValid(justification_.size())
                  : true};
    case State::FORCE_SAVE_TO_CLOUD:
      return {.cancel_text = l10n_util::GetStringUTF16(
                  IDS_DEEP_SCANNING_DIALOG_DOWNLOADS_DISCARD_FILE_BUTTON),
              .accept_text = l10n_util::GetStringUTF16(
                  IDS_DEEP_SCANNING_DIALOG_SAVE_TO_CLOUD_STORAGE_LABEL),
              .accept_enabled = true};
  }
}

void ContentAnalysisDialogDelegateAndroid::Layout() {
  CHECK(java_bridge_);
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_ContentAnalysisDialogBridge_setTitle(env, java_bridge_,
                                            GetDialogTitle());
  Java_ContentAnalysisDialogBridge_setState(env, java_bridge_, dialog_state());

  message_link_urls_.clear();
  std::vector<int32_t> link_starts;
  std::vector<int32_t> link_ends;

  // Admin-provided rule messages can contain links, which are only shown
  // alongside a custom message on warnings/failures.
  if ((is_failure() || is_warning() || is_force_save_to_cloud()) &&
      has_custom_message() && has_custom_message_ranges()) {
    const std::vector<std::pair<gfx::Range, GURL>> ranges =
        *delegate_base()->GetCustomRuleMessageRanges();
    for (const auto& [range, url] : ranges) {
      if (!url.is_valid()) {
        continue;
      }
      link_starts.push_back(static_cast<int32_t>(range.start()));
      link_ends.push_back(static_cast<int32_t>(range.end()));
      message_link_urls_.push_back(url);
    }
  }

  Java_ContentAnalysisDialogBridge_setMessage(
      env, java_bridge_, GetAndroidDialogMessage(), link_starts, link_ends);

  switch (dialog_state()) {
    case State::PENDING:
    case State::SUCCESS:
      break;
    case State::FAILURE:
    case State::FORCE_SAVE_TO_CLOUD:
      if (has_learn_more_url()) {
        Java_ContentAnalysisDialogBridge_setLearnMoreLink(
            env, java_bridge_,
            l10n_util::GetStringUTF16(
                IDS_DEEP_SCANNING_DIALOG_CUSTOM_MESSAGE_LEARN_MORE_LINK));
      }
      break;
    case State::WARNING:
      if (has_learn_more_url()) {
        Java_ContentAnalysisDialogBridge_setLearnMoreLink(
            env, java_bridge_,
            l10n_util::GetStringUTF16(
                IDS_DEEP_SCANNING_DIALOG_CUSTOM_MESSAGE_LEARN_MORE_LINK));
      }
      if (ShouldShowJustification()) {
        Java_ContentAnalysisDialogBridge_setJustification(
            env, java_bridge_, delegate_base()->GetBypassJustificationLabel());
        Java_ContentAnalysisDialogBridge_setJustificationLength(
            env, java_bridge_,
            GetBypassJustificationLengthLabel(justification_.size()),
            IsBypassJustificationLengthValid(justification_.size()));
      }
      break;
  }

  const DialogButtons buttons = GetDialogButtons();
  Java_ContentAnalysisDialogBridge_setButtons(
      env, java_bridge_, buttons.cancel_text, buttons.accept_text,
      buttons.accept_enabled);
}

void ContentAnalysisDialogDelegateAndroid::CancelDialogForTesting() {
  CHECK_IS_TEST();
  if (!java_bridge_) {
    // The dialog is hidden (ex: its tab is in the background), so there is no
    // Java dialog to dismiss. Close it as if the platform had dismissed it.
    RunCloseCallback(CloseReason::kCancelled);
    return;
  }
  // Dismissing the Java dialog synchronously calls `OnDismissed()`, which may
  // delete `this`, so nothing should be done after.
  Java_ContentAnalysisDialogBridge_dismiss(base::android::AttachCurrentThread(),
                                           java_bridge_);
}

void ContentAnalysisDialogDelegateAndroid::AcceptDialogForTesting() {
  CHECK_IS_TEST();
  if (!java_bridge_) {
    // See `CancelDialogForTesting()`. Run with the default action.
    RunCloseCallback(is_warning() || is_force_save_to_cloud()
                         ? CloseReason::kAccepted
                         : CloseReason::kCancelled);
    return;
  }
  // Accepting the Java dialog synchronously calls `OnDismissed()`, which may
  // delete `this`, so nothing should be done after.
  Java_ContentAnalysisDialogBridge_acceptForTesting(  // IN-TEST
      base::android::AttachCurrentThread(), java_bridge_);
}

void ContentAnalysisDialogDelegateAndroid::
    SetJustificationForTesting(  // IN-TEST
        const std::u16string& text) {
  CHECK_IS_TEST();
  if (!java_bridge_) {
    // The text is pushed to the Java dialog once it is shown (again).
    justification_ = text;
    return;
  }
  Java_ContentAnalysisDialogBridge_setJustificationText(
      base::android::AttachCurrentThread(), java_bridge_, text);
}

std::optional<std::u16string>
ContentAnalysisDialogDelegateAndroid::GetJustification() {
  if (ShouldShowJustification()) {
    return justification_;
  }
  return std::nullopt;
}

void ContentAnalysisDialogDelegateAndroid::OnDismissed(
    ui::ModalDialogWrapper::DismissalCause dismissal_cause) {
  // The Java bridge already destroyed its repeating callbacks and detached
  // `onDismissed` before invoking this; drop our reference since a new bridge
  // is created if the dialog needs to be shown again.
  java_bridge_.Reset();

  using DismissalCause = ui::ModalDialogWrapper::DismissalCause;
  switch (dismissal_cause) {
    case DismissalCause::POSITIVE_BUTTON_CLICKED:
      // The positive button is the accept button, which only exists in the
      // states below, see `GetDialogButtons()`. Never accept in another state.
      RunCloseCallback(is_warning() || is_force_save_to_cloud()
                           ? CloseReason::kAccepted
                           : CloseReason::kCancelled);
      return;

    case DismissalCause::NEGATIVE_BUTTON_CLICKED:
      // The negative button is the cancel button in every state.
      RunCloseCallback(CloseReason::kCancelled);
      return;

    case DismissalCause::TAB_SWITCHED:
    case DismissalCause::ACTIVITY_DESTROYED:
      // The activity-scoped `ModalDialogManager` dismissed the dialog because
      // its tab is no longer in front of the user, not because the user made a
      // decision. Keep the scan going and show the dialog again when the tab
      // is visible, like the desktop web-modal dialog which is merely hidden.
      return;

    case DismissalCause::NOT_ATTACHED_TO_WINDOW:
      // No guarantee the dialog will be shown again, so cancel rather than
      // leave it possibly dangling.  Post the task since this is reported from
      // inside the call that shows the dialog, and closing it may delete `this`
      // and the controller that is still in the middle of showing it.
      // Stop observing and invalidate existing weak pointers so neither
      // already-queued nor subsequent `MaybeReshowDialog()` tasks can recreate
      // the dialog before the posted close runs.
      Observe(nullptr);
      weak_ptr_factory_.InvalidateWeakPtrs();
      content::GetUIThreadTaskRunner({})->PostTask(
          FROM_HERE,
          base::BindOnce(
              &ContentAnalysisDialogDelegateAndroid::RunCloseCallback,
              weak_ptr_factory_.GetWeakPtr(), CloseReason::kCancelled));
      return;

    case DismissalCause::NAVIGATE:
      // `TabModalLifetimeHandler` dismisses the dialog as soon as a
      // cross-document navigation starts. Keep it hidden rather than re-showing
      // immediately so it does not briefly recreate (and request focus) before
      // `PrimaryPageChanged()` closes it on commit; if the navigation finishes
      // without committing (ex: a download), `DidFinishNavigation()` shows it
      // again.
      return;

    case DismissalCause::TAB_DESTROYED:
    case DismissalCause::WEB_CONTENTS_DESTROYED:
      // The tab is going away, so the user didn't make a decision. Like the
      // controller's `WebContentsDestroyed()` on desktop, close the dialog
      // without accepting or cancelling through the delegate.
      RunCloseCallback(CloseReason::kOther);
      return;

    case DismissalCause::UNKNOWN:
    case DismissalCause::ACTION_ON_CONTENT:
    case DismissalCause::DISMISSED_BY_NATIVE:
    case DismissalCause::NAVIGATE_BACK:
    case DismissalCause::TOUCH_OUTSIDE:
    case DismissalCause::NAVIGATE_BACK_OR_TOUCH_OUTSIDE:
    case DismissalCause::DIALOG_INTERACTION_DEFERRED:
    case DismissalCause::ACTION_ON_DIALOG_COMPLETED:
    case DismissalCause::ACTION_ON_DIALOG_NOT_POSSIBLE:
    case DismissalCause::CLIENT_TIMEOUT:
      break;
  }

  // Every other dismissal (back press, dismissal from native, etc.) is treated
  // as a cancellation, matching the desktop dialog where Esc and
  // `CancelDialogForTesting()` both cancel.
  RunCloseCallback(CloseReason::kCancelled);
}

void ContentAnalysisDialogDelegateAndroid::OnJustificationChanged(
    std::u16string justification) {
  justification_ = std::move(justification);
  if (!java_bridge_) {
    return;
  }
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_ContentAnalysisDialogBridge_setJustificationLength(
      env, java_bridge_,
      GetBypassJustificationLengthLabel(justification_.size()),
      IsBypassJustificationLengthValid(justification_.size()));
  Java_ContentAnalysisDialogBridge_setAcceptButtonEnabled(
      env, java_bridge_,
      IsBypassJustificationLengthValid(justification_.size()));
}

void ContentAnalysisDialogDelegateAndroid::OnMessageLinkClicked(int32_t index) {
  if (index < 0 || static_cast<size_t>(index) >= message_link_urls_.size()) {
    return;
  }
  content::WebContents* web_contents = web_contents_getter().Run();
  if (!web_contents) {
    return;
  }
  web_contents->OpenURL(content::OpenURLParams::CreateBrowserInitiated(
                            message_link_urls_[index],
                            ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                            ui::PAGE_TRANSITION_LINK),
                        /*navigation_handle_callback=*/{});
}

void ContentAnalysisDialogDelegateAndroid::OnLearnMoreLinkClicked() {
  if (delegate_base() && has_learn_more_url()) {
    OpenLearnMoreUrl();
  }
}

bool ContentAnalysisDialogDelegateAndroid::ShouldShowJustification() const {
  return delegate_base() && is_warning() && bypass_requires_justification();
}

}  // namespace enterprise_connectors

DEFINE_JNI(ContentAnalysisDialogBridge)
