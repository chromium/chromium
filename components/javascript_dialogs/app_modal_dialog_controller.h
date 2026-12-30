// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_JAVASCRIPT_DIALOGS_APP_MODAL_DIALOG_CONTROLLER_H_
#define COMPONENTS_JAVASCRIPT_DIALOGS_APP_MODAL_DIALOG_CONTROLLER_H_

#include <map>
#include <memory>
#include <optional>

#include "base/compiler_specific.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"

namespace javascript_dialogs {

class AppModalDialogView;

// Extra data for JavaScript dialogs to add Chrome-only features.
class ChromeJavaScriptDialogExtraData {
 public:
  ChromeJavaScriptDialogExtraData();

  // True if the user has already seen a JavaScript dialog from the WebContents.
  bool has_already_shown_a_dialog_ = false;

  // True if the user has decided to block future JavaScript dialogs.
  bool suppress_javascript_messages_ = false;
};

// A controller + model class for JavaScript alert, confirm, prompt, and
// onbeforeunload dialog boxes.
class AppModalDialogController : public content::WebContentsObserver {
 public:
  using ExtraDataMap = std::map<void*, ChromeJavaScriptDialogExtraData>;

  // `extra_data_map` must outlive the controller.
  AppModalDialogController(
      content::WebContents* web_contents,
      ExtraDataMap* extra_data_map,
      const std::u16string& title,
      content::JavaScriptDialogType javascript_dialog_type,
      const std::u16string& message_text,
      const std::u16string& default_prompt_text,
      bool display_suppress_checkbox,
      bool is_before_unload_dialog,
      bool is_reload,
      content::JavaScriptDialogManager::DialogClosedCallback callback);

  AppModalDialogController(const AppModalDialogController&) = delete;
  AppModalDialogController& operator=(const AppModalDialogController&) = delete;

  ~AppModalDialogController() override;

  // Called by the AppModalDialogQueue to show this dialog. Transfers ownership
  // of the object to the function. Can be overridden for tests.
  virtual void ShowModalDialog(
      std::unique_ptr<AppModalDialogController> controller);

  // Called by the AppModalDialogQueue to activate the dialog.
  void ActivateModalDialog();

  // Closes the dialog if it is showing.
  // TODO(crbug.com/597339904): The only public callers of this are tests. Make
  // it private.
  void CloseModalDialog();

  // Returns true if the dialog is still valid. As dialogs are created they are
  // added to the AppModalDialogQueue. When the current modal dialog finishes
  // and it's time to show the next dialog in the queue IsValid is invoked.
  // If IsValid returns false the dialog is deleted and not shown.
  bool IsValid();

  // Invalidates the dialog, therefore causing it to not be shown when its turn
  // to be shown comes around. If the dialog is already shown, it also tells the
  // view to close it.
  //
  // WARNING: This runs the dialog's closed callback, which can synchronously
  // re-enter the dialog queue and destroy `this` (see the implementation).
  // Callers must not touch this object after calling this method unless they
  // hold a weak pointer to it, see `GetWeakPtr()`.
  void Invalidate();

  // Callbacks from `AppModalDialogView` when the user accepts or cancels the
  // dialog.
  //
  // When the dialog is owned by a view, it should call `OnAccept()`,
  // `OnCancel()` or `OnClose()` before deleting the dialog. Callers other than
  // the view can call `Invalidate()` to force the dialog to be dismissed; the
  // view then calls one of these functions to finish the lifecycle.
  void OnCancel(bool suppress_js_messages);
  void OnAccept(const std::u16string& prompt_text, bool suppress_js_messages);

  // Called by `AppModalDialogView` when the dialog is closed without an
  // explicit user choice, such as when the window is closed by the OS.
  void OnClose();

  // Used only for testing. The dialog will use the given text when notifying
  // its delegate instead of whatever the UI reports.
  void SetOverridePromptText(const std::u16string& prompt_text);

  // Accessors.
  std::u16string title() const { return title_; }
  AppModalDialogView* view() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return view_;
  }
  content::JavaScriptDialogType javascript_dialog_type() const {
    return javascript_dialog_type_;
  }
  std::u16string message_text() const { return message_text_; }
  std::u16string default_prompt_text() const { return default_prompt_text_; }
  bool display_suppress_checkbox() const { return display_suppress_checkbox_; }
  bool is_before_unload_dialog() const { return is_before_unload_dialog_; }
  bool is_reload() const { return is_reload_; }

  // Weak pointers are invalidated at the start of the destructor, before
  // `CompleteDialog()` runs.
  base::WeakPtr<AppModalDialogController> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // content::WebContentsObserver overrides:
  void WebContentsDestroyed() final;

 protected:
  // Completes dialog handling, shows next modal dialog from the queue.
  void CompleteDialog();

  // The toolkit-specific implementation of the app modal dialog box. When
  // non-null, |view_| owns |this|.
  // TODO(crbug.com/597339904): Make this private and guard it with
  // `sequence_checker_`. Let tests override the `AppModalViewFactory` instead.
  raw_ptr<AppModalDialogView> view_ = nullptr;

 private:
  // Notifies the delegate with the result of the dialog.
  void NotifyDelegate(bool success,
                      const std::u16string& prompt_text,
                      bool suppress_js_messages)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  void CallDialogClosedCallback(bool success, const std::u16string& prompt_text)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);

  // The title of the dialog.
  const std::u16string title_;

  // False if the dialog should no longer be shown, e.g. because the underlying
  // tab navigated away while the dialog was queued.
  bool valid_ GUARDED_BY_CONTEXT(sequence_checker_) = true;

  // Blocks input events (including drag-and-drop) to the dialog's WebContents
  // while the app-modal dialog is showing.
  std::optional<content::WebContents::ScopedIgnoreInputEvents>
      scoped_ignore_input_events_ GUARDED_BY_CONTEXT(sequence_checker_);

  // A map of extra Chrome-only data associated with the delegate_. Can be
  // inspected via |extra_data_map_[web_contents_]|.
  // TODO(crbug.com/597339904): Remove `LeakedDanglingUntriaged`. The
  // pointed-to-object is owned by `AppModalDialogManager`, a leaked global
  // singleton.
  raw_ptr<ExtraDataMap, LeakedDanglingUntriaged> extra_data_map_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Information about the message box is held in the following variables.
  const content::JavaScriptDialogType javascript_dialog_type_;
  const std::u16string message_text_;
  const std::u16string default_prompt_text_;
  const bool display_suppress_checkbox_;
  const bool is_before_unload_dialog_;
  const bool is_reload_;

  content::JavaScriptDialogManager::DialogClosedCallback callback_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Used only for testing. Specifies alternative prompt text that should be
  // used when notifying the delegate.
  std::optional<std::u16string> override_prompt_text_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::WeakPtrFactory<AppModalDialogController> weak_ptr_factory_{this};
};

// An interface to observe that a modal dialog is shown.
class AppModalDialogObserver {
 public:
  AppModalDialogObserver();

  AppModalDialogObserver(const AppModalDialogObserver&) = delete;
  AppModalDialogObserver& operator=(const AppModalDialogObserver&) = delete;

  virtual ~AppModalDialogObserver();

  // Called when the modal dialog is shown.
  virtual void Notify(AppModalDialogController* dialog) = 0;
};

}  // namespace javascript_dialogs

#endif  // COMPONENTS_JAVASCRIPT_DIALOGS_APP_MODAL_DIALOG_CONTROLLER_H_
