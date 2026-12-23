// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_DIALOG_DELEGATE_ANDROID_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_DIALOG_DELEGATE_ANDROID_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/enterprise/connectors/analysis/android/jni_headers/ContentAnalysisDialogBridge_shared_jni.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate_base.h"
#include "components/enterprise/connectors/core/common.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/modal_dialog_wrapper.h"
#include "url/gurl.h"

namespace content {
class NavigationHandle;
}  // namespace content

namespace enterprise_connectors {

// Android implementation of `ContentAnalysisDialogDelegateBase`. The dialog UI
// is implemented in Java by `ContentAnalysisDialogBridge`, which shows a
// tab-modal dialog through the window's `ModalDialogManager`. This class
// pushes the platform-neutral dialog state computed by the base class to Java,
// and forwards user interactions back to the controller.
//
// Android's `ModalDialogManager` is scoped to the activity rather than to the
// tab, so it dismisses the Java dialog whenever its tab is switched away from.
// When this occurs, this class does extra work to not notify the controller
// and maintain the same semantics as the desktop dialog: distinguish non-user
// dismissals and re-create the dialog once the tab is visible again.
// Dismissals caused by a navigation starting in the tab are kept hidden until
// either the navigation commits (and the controller closes the dialog from
// `PrimaryPageChanged()`) or finishes without committing (in which case
// `DidFinishNavigation()` re-creates the dialog).
class ContentAnalysisDialogDelegateAndroid
    : public ContentAnalysisDialogDelegateBase,
      public content::WebContentsObserver {
 public:
  ContentAnalysisDialogDelegateAndroid(
      ContentAnalysisDelegateBase* delegate,
      content::WebContents::Getter web_contents_getter,
      bool is_cloud,
      DeepScanAccessPoint access_point,
      int files_count,
      FinalContentAnalysisResult final_result);

  ContentAnalysisDialogDelegateAndroid(
      const ContentAnalysisDialogDelegateAndroid&) = delete;
  ContentAnalysisDialogDelegateAndroid& operator=(
      const ContentAnalysisDialogDelegateAndroid&) = delete;
  ~ContentAnalysisDialogDelegateAndroid() override;

  // ContentAnalysisDialogDelegateBase:
  bool CanShowDialog() override;
  void ShowDialog(CloseCallback on_closed) override;
  bool IsDialogShowing() const override;
  void UpdateDialogAppearance() override;
  void CancelDialogForTesting() override;
  void AcceptDialogForTesting() override;
  void SetJustificationForTesting(const std::u16string& text) override;
  std::optional<std::u16string> GetJustification() override;

  // Returns the Java dialog, which is null while the dialog is hidden.
  jni_zero::JavaRef<JContentAnalysisDialogBridge> java_bridge_for_testing()
      const {
    return java_bridge_;
  }

 protected:
  // Buttons of the dialog. An empty text means the button isn't shown.
  struct DialogButtons {
    // Leftmost, filled button, shown in every state that has buttons. Cancels
    // the scan, or declines to bypass its verdict.
    std::u16string cancel_text;
    // Button bypassing a warning or saving to the cloud, shown to the right of
    // the cancel button in the states that can be accepted.
    std::u16string accept_text;
    bool accept_enabled = false;
  };

  std::u16string GetDialogTitle() const;
  std::u16string GetAndroidDialogMessage() const;
  DialogButtons GetDialogButtons() const;

  // Called from Java when the dialog has been dismissed. This may delete
  // `this`.
  void OnDismissed(ui::ModalDialogWrapper::DismissalCause dismissal_cause);

  // Shows the dialog if it is hidden (including from the start, see
  // `ShowDialog()`) and its tab is visible. Virtual for testing.
  virtual void MaybeReshowDialog();

 private:
  // content::WebContentsObserver:
  void OnVisibilityChanged(content::Visibility visibility) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

  // Called from Java whenever the bypass justification text changes.
  void OnJustificationChanged(std::u16string justification);

  // Called from Java when the link at `index` in the dialog message is clicked.
  void OnMessageLinkClicked(int32_t index);

  // Called from Java when the "Learn more" link is clicked.
  void OnLearnMoreLinkClicked();

  // Creates a Java dialog on top of `web_contents`, lays it out for the
  // current state and shows it.
  void CreateAndShowJavaDialog(content::WebContents* web_contents);

  // Lays out the Java dialog for the current `dialog_state()`.
  void Layout();

  // Posts `MaybeReshowDialog()` to the UI thread if the logical dialog is open
  // and currently has no Java dialog.
  void PostMaybeReshowDialog();

  // Runs `on_closed_` with `reason`. This may delete `this`.
  void RunCloseCallback(CloseReason reason);

  // True if the bypass justification UI should currently be shown.
  bool ShouldShowJustification() const;

  // Java counterpart. Non-null exactly while a Java dialog is registered with
  // a `ModalDialogManager`, i.e. is showing or queued to be shown.
  jni_zero::ScopedJavaGlobalRef<JContentAnalysisDialogBridge> java_bridge_;

  // Run once when the dialog is closed. Non-null once `ShowDialog()` has been
  // called, including while the dialog is hidden, so the controller sees the
  // same lifecycle as on desktop.
  CloseCallback on_closed_;

  // Latest bypass justification text entered by the user. Kept here so it
  // survives the Java dialog being re-created.
  std::u16string justification_;

  // URLs of the links currently shown in the dialog message, indexed in the
  // same order as the link ranges pushed to Java.
  std::vector<GURL> message_link_urls_;

  base::WeakPtrFactory<ContentAnalysisDialogDelegateAndroid> weak_ptr_factory_{
      this};
};

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_DIALOG_DELEGATE_ANDROID_H_
