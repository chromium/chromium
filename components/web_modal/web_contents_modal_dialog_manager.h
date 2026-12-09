// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEB_MODAL_WEB_CONTENTS_MODAL_DIALOG_MANAGER_H_
#define COMPONENTS_WEB_MODAL_WEB_CONTENTS_MODAL_DIALOG_MANAGER_H_

#include <memory>

#include "base/containers/circular_deque.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "build/build_config.h"
#include "components/web_modal/single_web_contents_dialog_manager.h"
#include "components/web_modal/web_modal_export.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "ui/gfx/native_ui_types.h"

namespace content {
enum class Visibility;
}  // namespace content

namespace web_modal {

class WebContentsModalDialogManagerDelegate;

// Per-WebContents class to manage WebContents-modal dialogs.
class WEB_MODAL_EXPORT WebContentsModalDialogManager
    : public SingleWebContentsDialogManagerDelegate,
      public content::WebContentsObserver,
      public content::WebContentsUserData<WebContentsModalDialogManager> {
 public:
  // Observes when web modal dialog is about to close as a result of a page
  // navigation.
  class Observer : public base::CheckedObserver {
   public:
    Observer(const Observer&) = delete;
    Observer& operator=(const Observer&) = delete;

    // Called when the web modal is closing due to host web contents navigation.
    virtual void OnWillCloseOnNavigation() {}

    // Called when ShowDialogWithManager() is called.
    virtual void OnWillShow() {}

   protected:
    Observer() = default;
  };

  WebContentsModalDialogManager(const WebContentsModalDialogManager&) = delete;
  WebContentsModalDialogManager& operator=(
      const WebContentsModalDialogManager&) = delete;

  ~WebContentsModalDialogManager() override;

  WebContentsModalDialogManagerDelegate* delegate() const { return delegate_; }
  void SetDelegate(WebContentsModalDialogManagerDelegate* d);

  // Allow clients to supply their own native dialog manager. Suitable for
  // bubble clients.
  void ShowDialogWithManager(
      gfx::NativeWindow dialog,
      std::unique_ptr<SingleWebContentsDialogManager> manager);

  // Returns true if any dialogs are active and not closed.
  bool IsDialogActive() const;

  // Focus the topmost modal dialog.  IsDialogActive() must be true when calling
  // this function.
  void FocusTopmostDialog() const;

  // Updates all child dialog's position to use the latest delegate host.
  void UpdateDialogHost();

  // Manages observer for when dialogs are closed as a result of page
  // navigation.
  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // SingleWebContentsDialogManagerDelegate:
  content::WebContents* GetWebContents() const override;
  void WillClose(gfx::NativeWindow dialog) override;

  // For testing.
  class TestApi {
   public:
    explicit TestApi(WebContentsModalDialogManager* manager)
        : manager_(manager) {}

    TestApi(const TestApi&) = delete;
    TestApi& operator=(const TestApi&) = delete;

    void CloseAllDialogs() { manager_->CloseAllDialogs(); }
    void WebContentsVisibilityChanged(content::Visibility visibility) {
      manager_->OnVisibilityChanged(visibility);
    }

   private:
    raw_ptr<WebContentsModalDialogManager> manager_;
  };

  // Closes all WebContentsModalDialogs.
  void CloseAllDialogs();

 private:
  explicit WebContentsModalDialogManager(content::WebContents* web_contents);
  friend class content::WebContentsUserData<WebContentsModalDialogManager>;

  struct DialogState {
    DialogState(gfx::NativeWindow dialog,
                std::unique_ptr<SingleWebContentsDialogManager> manager,
                bool needs_host_update);
    DialogState(DialogState&& state);
    ~DialogState();

    gfx::NativeWindow dialog;
    std::unique_ptr<SingleWebContentsDialogManager> manager;
    // True if `manager->HostChanged()` still needs to be called for the
    // current delegate/host.
    bool needs_host_update;
  };

  enum class PendingVisibilityAction {
    kNone,
    kShow,
    kHide,
  };

  // Blocks/unblocks interaction with renderer process.
  void BlockWebContentsInteraction(bool blocked);

  bool IsWebContentsVisible() const;

  // Non-reentrantly drives `child_dialogs_` and blocking/visibility state to
  // match the current desired state. Re-entrant calls return immediately and
  // are picked up on the next iteration of the active loop.
  void Reconcile();

  // Overridden from content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidGetIgnoredUIEvent() override;
  void OnVisibilityChanged(content::Visibility visibility) override;
  void WebContentsDestroyed() override;

  // Delegate for notifying our owner about stuff. Not owned by us.
  raw_ptr<WebContentsModalDialogManagerDelegate> delegate_ = nullptr;

  // All active dialogs.
  base::circular_deque<DialogState> child_dialogs_;

  // The WebContents' visibility.
  content::Visibility web_contents_visibility_;

  // True while CloseAllDialogs() is draining dialogs (e.g. on cross-site
  // navigation or WebContents destruction).
  bool closing_all_dialogs_ = false;

  // Pending visibility action to apply to `child_dialogs_.front()` in
  // `Reconcile()`.
  PendingVisibilityAction pending_visibility_action_ =
      PendingVisibilityAction::kNone;

  // Tracks whether WebContents interaction is currently blocked, and whether
  // the current `delegate_` still needs `SetWebContentsBlocked(..., true)`.
  bool is_web_contents_blocked_ = false;
  bool delegate_needs_block_sync_ = false;

  // True while `Reconcile()` is actively executing on the stack.
  bool is_reconciling_ = false;

  // Optional closure to re-enable input events, if we're ignored them.
  std::optional<content::WebContents::ScopedIgnoreInputEvents>
      scoped_ignore_input_events_;

  base::ObserverList<Observer> observer_list_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();

  base::WeakPtrFactory<WebContentsModalDialogManager> weak_factory_{this};
};

}  // namespace web_modal

#endif  // COMPONENTS_WEB_MODAL_WEB_CONTENTS_MODAL_DIALOG_MANAGER_H_
