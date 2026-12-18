// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate_android.h"

#include <utility>

#include "base/android/jni_android.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/notimplemented.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/grit/generated_resources.h"
#include "components/enterprise/connectors/core/content_analysis_delegate_base.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/window_android.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/range/range.h"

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
    NOTIMPLEMENTED();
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

  NOTIMPLEMENTED();
  if (!java_bridge_) {
    return;
  }

  Layout();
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
  if (visibility != content::Visibility::VISIBLE || !IsDialogShowing() ||
      java_bridge_) {
    return;
  }
  // The tab is shown before `TabModalLifetimeHandler` learns about the tab
  // switch and dismisses all tab-modal dialogs with `TAB_SWITCHED`, so showing
  // the dialog synchronously here would get it dismissed right away. Post the
  // task so it runs once the Java tab switching logic is done.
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

  NOTIMPLEMENTED();
}

void ContentAnalysisDialogDelegateAndroid::CancelDialogForTesting() {
  CHECK_IS_TEST();
  if (!java_bridge_) {
    // The dialog is hidden (ex: its tab is in the background), so there is no
    // Java dialog to dismiss. Close it as if the platform had dismissed it.
    RunCloseCallback(CloseReason::kCancelled);
    return;
  }
  NOTIMPLEMENTED();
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
  NOTIMPLEMENTED();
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
  NOTIMPLEMENTED();
}

std::optional<std::u16string>
ContentAnalysisDialogDelegateAndroid::GetJustification() {
  if (ShouldShowJustification()) {
    return justification_;
  }
  return std::nullopt;
}

void ContentAnalysisDialogDelegateAndroid::OnDismissed(
    int32_t dismissal_cause) {
  NOTIMPLEMENTED();
}

void ContentAnalysisDialogDelegateAndroid::OnJustificationChanged(
    std::u16string justification) {
  justification_ = std::move(justification);
  NOTIMPLEMENTED();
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
