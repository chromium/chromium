// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_PROFILES_SIGNIN_VIEW_CONTROLLER_DELEGATE_VIEWS_H_
#define CHROME_BROWSER_UI_VIEWS_PROFILES_SIGNIN_VIEW_CONTROLLER_DELEGATE_VIEWS_H_

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/ui/chrome_web_modal_dialog_manager_delegate.h"
#include "chrome/browser/ui/signin/signin_view_controller_delegate.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/browser/ui/webui/signin/signin_utils.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/views/controls/webview/web_contents_delegate_views.h"
#include "ui/views/view_observer.h"
#include "ui/views/window/dialog_delegate.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/ui/webui/signin/profile_customization_handler.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

class BrowserWindowInterface;
class GURL;
class SigninUIError;

namespace content {
class WebContents;
class WebContentsDelegate;
}  // namespace content

namespace views {
class WebView;
}

// Views implementation of SigninViewControllerDelegate. It's responsible for
// managing the Signin and Sync Confirmation tab-modal dialogs.
// Instances of this class delete themselves when the window they're managing
// closes (in the DeleteDelegate callback).
class SigninViewControllerDelegateViews
    : public views::DialogDelegateView,
      public SigninViewControllerDelegate,
      public views::WebContentsDelegateViews<SigninViewControllerDelegateViews>,
      public content::WebContentsObserver,
      public ChromeWebModalDialogManagerDelegate,
      public views::ViewObserver {
  METADATA_HEADER(SigninViewControllerDelegateViews, views::DialogDelegateView)

 public:
  SigninViewControllerDelegateViews(const SigninViewControllerDelegateViews&) =
      delete;
  SigninViewControllerDelegateViews& operator=(
      const SigninViewControllerDelegateViews&) = delete;

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  static std::unique_ptr<views::WebView> CreateHistorySyncOptInWebView(
      BrowserWindowInterface* browser,
      bool should_close_modal_dialog,
      HistorySyncOptinLaunchContext launch_context,
      HistorySyncOptinHelper::FlowCompletedCallback
          history_optin_completed_callback);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if !BUILDFLAG(IS_CHROMEOS)
  static std::unique_ptr<views::WebView> CreateSigninErrorWebView(
      BrowserWindowInterface* browser,
      const SigninUIError& error);
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  static std::unique_ptr<views::WebView> CreateProfileCustomizationWebView(
      BrowserWindowInterface* browser,
      ProfileCustomizationStyle style,
      bool show_supervised_user_iph = false,
      bool show_profile_switch_iph = false,
      base::OnceCallback<void(ProfileCustomizationHandler::CustomizationResult)>
          completion_callback = base::NullCallback());

  static std::unique_ptr<views::WebView> CreateSignoutConfirmationWebView(
      BrowserWindowInterface* browser,
      ChromeSignoutConfirmationPromptVariant variant,
      size_t unsynced_data_count,
      SignoutConfirmationCallback callback);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  static std::unique_ptr<views::WebView>
  CreateManagedUserNoticeConfirmationWebView(
      BrowserWindowInterface& browser,
      std::unique_ptr<signin::EnterpriseProfileCreationDialogParams>
          create_param);
#endif

  // views::DialogDelegateView:
  bool ShouldShowCloseButton() const override;

  // SigninViewControllerDelegate:
  void CloseModalSignin() override;
  void ResizeNativeView(int height) override;
  content::WebContents* GetWebContents() override;
  void SetWebContents(content::WebContents* web_contents) override;

  // content::WebContentsDelegate:
  bool HandleContextMenu(content::RenderFrameHost& render_frame_host,
                         const content::ContextMenuParams& params) override;
  content::WebContents* AddNewContents(
      content::WebContents* source,
      std::unique_ptr<content::WebContents> new_contents,
      const GURL& target_url,
      ui::mojom::WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      bool user_gesture,
      bool* was_blocked) override;

  // ChromeWebModalDialogManagerDelegate:
  web_modal::WebContentsModalDialogHost* GetWebContentsModalDialogHost(
      content::WebContents* web_contents) override;

  // views::ViewObserver:
  void OnViewAddedToWidget(views::View* observed_view) override;
  void OnViewIsDeleting(View* observed_view) override;

 private:
  friend SigninViewControllerDelegate;
  friend class SigninViewControllerDelegateViewsBrowserTest;

  // Creates and displays a constrained window containing |web_contents|. If
  // |wait_for_size| is true, the delegate will wait for ResizeNativeView() to
  // be called by the base class before displaying the constrained window.
  // If |animate_on_resize| is true, then the view will smoothly transition
  // between resizes.
  SigninViewControllerDelegateViews(
      std::unique_ptr<views::WebView> content_view,
      BrowserWindowInterface* browser,
      ui::mojom::ModalType dialog_modal_type,
      bool wait_for_size,
      bool should_show_close_button,
      bool animate_on_resize,
      bool delete_profile_on_cancel = false,
      base::ScopedClosureRunner on_closed_callback =
          base::ScopedClosureRunner(),
      bool allow_closing_by_pressing_escape = true);
  ~SigninViewControllerDelegateViews() override;

  // Creates a WebView for a dialog with the specified URL.
  static std::unique_ptr<views::WebView> CreateDialogWebView(
      BrowserWindowInterface* browser,
      const GURL& url,
      int dialog_height,
      std::optional<int> dialog_width);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // Deletes the ephemeral profile when cancelling the local profile creation
  // dialog.
  void DeleteProfileOnCancel();
#endif

  // Displays the modal dialog.
  void DisplayModal();

  void AttachToWebContents(content::WebContents* web_contents);
  void DetachFromWebContents();

  // If the widget is non-null, then it owns the
  // `SigninViewControllerDelegateViews` and the content view.
  raw_ptr<views::Widget> modal_signin_widget_ = nullptr;

  const raw_ptr<views::WebView> content_view_;
  const raw_ptr<BrowserWindowInterface> browser_;
  bool should_show_close_button_;
  base::ScopedClosureRunner on_closed_callback_;
  base::ScopedObservation<views::View, views::ViewObserver>
      content_view_observation_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_PROFILES_SIGNIN_VIEW_CONTROLLER_DELEGATE_VIEWS_H_
