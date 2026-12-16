// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIGNIN_SIGNIN_VIEW_CONTROLLER_DELEGATE_H_
#define CHROME_BROWSER_UI_SIGNIN_SIGNIN_VIEW_CONTROLLER_DELEGATE_H_

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "build/build_config.h"
#include "chrome/browser/ui/signin/chrome_signout_confirmation_prompt.h"
#include "chrome/browser/ui/webui/signin/history_sync_optin_helper.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/browser/ui/webui/signin/signin_utils.h"
#include "components/signin/public/base/signin_buildflags.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/ui/webui/signin/profile_customization_handler.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

class BrowserWindowInterface;
class SigninUIError;

namespace content {
class WebContents;
}

// Interface to the platform-specific managers of the Signin and Sync
// confirmation tab-modal dialogs. This and its platform-specific
// implementations are responsible for actually creating and owning the dialogs,
// as well as managing the navigation inside them.
// Subclasses are responsible for deleting themselves when the window they're
// managing closes.
// TODO(crbug.com/40209493): rename to SigninModalDialogDelegate.
class SigninViewControllerDelegate {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Called when a dialog controlled by this SigninViewControllerDelegate is
    // closed.
    virtual void OnModalDialogClosed() = 0;
  };

  SigninViewControllerDelegate(const SigninViewControllerDelegate&) = delete;
  SigninViewControllerDelegate& operator=(const SigninViewControllerDelegate&) =
      delete;

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // Returns a platform-specific SigninViewControllerDelegate instance that
  // displays the modal history sync opt in dialog. The returned object should
  // delete itself when the window it's managing is closed.
  static SigninViewControllerDelegate* CreateSyncHistoryOptInDelegate(
      BrowserWindowInterface* browser,
      bool should_close_modal_dialog,
      HistorySyncOptinLaunchContext launch_context,
      HistorySyncOptinHelper::FlowCompletedCallback callback);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if !BUILDFLAG(IS_CHROMEOS)
  // Returns a platform-specific SigninViewControllerDelegate instance that
  // displays the modal sign in error dialog. The returned object should delete
  // itself when the window it's managing is closed.
  static SigninViewControllerDelegate* CreateSigninErrorDelegate(
      BrowserWindowInterface* browser,
      const SigninUIError& error);
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Returns a platform-specific SigninViewControllerDelegate instance that
  // displays the profile customization modal dialog. The returned object should
  // delete itself when the window it's managing is closed.
  // `style` selects the version of the page (see `ProfileCustomizationStyle`).
  // If `show_supervised_user_iph` is true, shows to supervised users the
  // Supervised User Profile IPH at the end of the profile customization.
  // If `show_profile_switch_iph` is true, attempts to show the Profile Switch
  // IPH at the end of the profile customization.
  // If `completion_callback` is non-null, it is invoked with the customization
  // result (e.g. to record metrics) just before the dialog closes itself and
  // attempts to show any requested IPHs.
  // TODO(crbug.com/40241939): Consider forwarding a required
  // `completion_callback` directly to `ProfileCustomizationUI::Initialize()`
  // and moving modal closing and IPH handling to the callers.
  static SigninViewControllerDelegate* CreateProfileCustomizationDelegate(
      BrowserWindowInterface* browser,
      ProfileCustomizationStyle style,
      bool show_supervised_user_iph = false,
      bool show_profile_switch_iph = false,
      base::OnceCallback<void(ProfileCustomizationHandler::CustomizationResult)>
          completion_callback = base::NullCallback());

  // Returns a platform-specific SigninViewControllerDelegate instance that
  // displays the signout confirmation dialog. The returned object should delete
  // itself when the window it's managing is closed.
  static SigninViewControllerDelegate* CreateSignoutConfirmationDelegate(
      BrowserWindowInterface* browser,
      ChromeSignoutConfirmationPromptVariant variant,
      size_t unsynced_data_count,
      SignoutConfirmationCallback callback);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // Returns a platform-specific SigninViewContolllerDelegate instance that
  // displays the managed user notice modal dialog. The returned object
  // should delete itself when the window it's managing is closed.
  static SigninViewControllerDelegate* CreateManagedUserNoticeDelegate(
      BrowserWindowInterface& browser,
      std::unique_ptr<signin::EnterpriseProfileCreationDialogParams>
          create_param);
#endif

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Closes the sign-in dialog. Note that this method may destroy this object,
  // so the caller should no longer use this object after calling this method.
  virtual void CloseModalSignin() = 0;

  // This will be called by the base class to request a resize of the native
  // view hosting the content to |height|. |height| is the total height of the
  // content, in pixels.
  virtual void ResizeNativeView(int height) = 0;

  // Returns the web contents of the modal dialog.
  virtual content::WebContents* GetWebContents() = 0;

  // Overrides currently displayed WebContents with |web_contents|.
  virtual void SetWebContents(content::WebContents* web_contents) = 0;

 protected:
  SigninViewControllerDelegate();
  virtual ~SigninViewControllerDelegate();

  void NotifyModalDialogClosed();

 private:
  base::ObserverList<Observer, true> observer_list_;
};

#endif  // CHROME_BROWSER_UI_SIGNIN_SIGNIN_VIEW_CONTROLLER_DELEGATE_H_
