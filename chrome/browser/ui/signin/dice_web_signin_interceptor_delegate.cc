// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/signin/dice_web_signin_interceptor_delegate.h"

#include <memory>
#include <string_view>

#include "base/cancelable_callback.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/signin/account_preview_utils.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/webui/signin/signin_utils.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_auth_util.h"

namespace {

class ForcedProfileSwitchInterceptionHandle
    : public ScopedWebSigninInterceptionBubbleHandle {
 public:
  explicit ForcedProfileSwitchInterceptionHandle(
      base::OnceCallback<void(SigninInterceptionResult)> callback) {
    CHECK(callback, base::NotFatalUntil::M162);
    cancelable_callback_.Reset(std::move(callback));
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(cancelable_callback_.callback(),
                                  SigninInterceptionResult::kAccepted));
  }
  ~ForcedProfileSwitchInterceptionHandle() override = default;

 private:
  base::CancelableOnceCallback<void(SigninInterceptionResult)>
      cancelable_callback_;
};

class OidcEnterpriseSigninInterceptionHandle
    : public ScopedWebSigninInterceptionBubbleHandle {
 public:
  OidcEnterpriseSigninInterceptionHandle(
      BrowserWindowInterface* browser,
      const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
      signin::SigninChoiceWithConfirmAndRetryCallback callback,
      base::OnceClosure dialog_closed_closure,
      base::RepeatingClosure retry_callback)
      : browser_(browser ? browser->GetWeakPtr() : nullptr),
        bubble_parameters_(bubble_parameters),
        callback_(std::move(callback)) {
    CHECK(browser_, base::NotFatalUntil::M162);
    CHECK(callback_, base::NotFatalUntil::M162);
    CHECK(bubble_parameters.interception_type ==
          WebSigninInterceptor::SigninInterceptionType::kEnterpriseOIDC);
    SigninViewController::From(browser_.get())
        ->ShowModalManagedUserNoticeDialog(
            std::make_unique<signin::EnterpriseProfileCreationDialogParams>(
                bubble_parameters.intercepted_account,
                /*is_OIDC_account=*/true,
                /*user_already_signed_in=*/false,
                /*profile_creation_required_by_policy=*/true,
                /*show_link_data_option=*/false,
                /*process_user_choice_callback=*/
                base::BindOnce(&OidcEnterpriseSigninInterceptionHandle::
                                   OnEnterpriseInterceptionUserChoice,
                               weak_ptr_factory_.GetWeakPtr()),
                /*done_callback=*/
                base::BindOnce(
                    &SigninViewController::CloseModalSignin,
                    SigninViewController::From(browser_.get())->AsWeakPtr())
                    .Then(std::move(dialog_closed_closure)),
                /*retry_callback=*/std::move(retry_callback)));
  }

  ~OidcEnterpriseSigninInterceptionHandle() override {
    if (browser_) {
      SigninViewController::From(browser_.get())->CloseModalSignin();
    }
    if (callback_) {
      DiceWebSigninInterceptorDelegate::RecordInterceptionResult(
          bubble_parameters_, browser_->GetProfile(),
          SigninInterceptionResult::kDeclined);
      std::move(callback_).Run(signin::SIGNIN_CHOICE_CANCEL, base::DoNothing(),
                               base::DoNothing());
    }
  }

 private:
  void OnEnterpriseInterceptionUserChoice(
      signin::SigninChoice result,
      signin::SigninChoiceOperationDoneCallback done_callback,
      signin::SigninChoiceOperationRetryCallback retry_callback) {
    SigninInterceptionResult interception_result =
        SigninInterceptionResult::kDeclined;
    switch (result) {
      case signin::SIGNIN_CHOICE_NEW_PROFILE:
        interception_result = SigninInterceptionResult::kAccepted;
        break;
      case signin::SIGNIN_CHOICE_CANCEL:
        interception_result = SigninInterceptionResult::kDeclined;
        break;
      case signin::SIGNIN_CHOICE_CONTINUE:
      case signin::SIGNIN_CHOICE_SIZE:
      default:
        NOTREACHED();
    }
    DiceWebSigninInterceptorDelegate::RecordInterceptionResult(
        bubble_parameters_, browser_->GetProfile(), interception_result);
    std::move(callback_).Run(result, std::move(done_callback),
                             std::move(retry_callback));
  }

  base::WeakPtr<BrowserWindowInterface> browser_;
  WebSigninInterceptor::Delegate::BubbleParameters bubble_parameters_;
  signin::SigninChoiceWithConfirmAndRetryCallback callback_;
  base::WeakPtrFactory<OidcEnterpriseSigninInterceptionHandle>
      weak_ptr_factory_{this};
};

class ForcedEnterpriseSigninInterceptionHandle
    : public ScopedWebSigninInterceptionBubbleHandle {
 public:
  ForcedEnterpriseSigninInterceptionHandle(
      BrowserWindowInterface* browser,
      const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
      base::OnceCallback<void(SigninInterceptionResult)> callback)
      : browser_(CHECK_DEREF(browser).GetWeakPtr()),
        profile_(CHECK_DEREF(browser->GetProfile())),
        bubble_parameters_(bubble_parameters),
        profile_creation_required_by_policy_(
            bubble_parameters.interception_type ==
            WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced),
        show_link_data_option_(bubble_parameters.show_link_data_option),
        callback_(std::move(callback)) {
    CHECK(callback_, base::NotFatalUntil::M162);
    SigninViewController::From(browser_.get())
        ->ShowModalManagedUserNoticeDialog(
            std::make_unique<signin::EnterpriseProfileCreationDialogParams>(
                bubble_parameters.intercepted_account,
                /*is_OIDC_account=*/bubble_parameters.interception_type ==
                    WebSigninInterceptor::SigninInterceptionType::
                        kEnterpriseOIDC,
                /*user_already_signed_in=*/false,
                profile_creation_required_by_policy_, show_link_data_option_,
                /*process_user_choice_callback=*/
                base::BindOnce(&ForcedEnterpriseSigninInterceptionHandle::
                                   OnEnterpriseInterceptionDialogClosed,
                               weak_ptr_factory_.GetWeakPtr()),
                base::BindOnce(
                    &SigninViewController::CloseModalSignin,
                    SigninViewController::From(browser_.get())->AsWeakPtr())));
  }

  ~ForcedEnterpriseSigninInterceptionHandle() override {
    if (callback_ && callback_.IsCancelled()) {
      // The interceptor cancelled the callback during teardown (`Reset()` or
      // profile destruction); close any open modal without logging a synthetic
      // user decline.
      weak_ptr_factory_.InvalidateWeakPtrs();
      callback_.Reset();
    }
    if (browser_) {
      SigninViewController::From(browser_.get())->CloseModalSignin();
    }
    if (callback_) {
      DiceWebSigninInterceptorDelegate::RecordInterceptionResult(
          bubble_parameters_, &profile_.get(),
          SigninInterceptionResult::kDeclined);
      std::move(callback_).Run(SigninInterceptionResult::kDeclined);
    }
  }

 private:
  void OnEnterpriseInterceptionDialogClosed(signin::SigninChoice result) {
    if (!callback_ || callback_.IsCancelled()) {
      callback_.Reset();
      return;
    }
    SigninInterceptionResult interception_result =
        SigninInterceptionResult::kDeclined;
    switch (result) {
      case signin::SIGNIN_CHOICE_NEW_PROFILE:
        interception_result = SigninInterceptionResult::kAccepted;
        break;
      case signin::SIGNIN_CHOICE_CONTINUE:
        CHECK(!profile_creation_required_by_policy_ || show_link_data_option_,
              base::NotFatalUntil::M162);
        interception_result =
            SigninInterceptionResult::kAcceptedWithExistingProfile;
        break;
      case signin::SIGNIN_CHOICE_CANCEL:
        interception_result = SigninInterceptionResult::kDeclined;
        break;
      case signin::SIGNIN_CHOICE_SIZE:
      default:
        NOTREACHED();
    }
    DiceWebSigninInterceptorDelegate::RecordInterceptionResult(
        bubble_parameters_, &profile_.get(), interception_result);
    std::move(callback_).Run(interception_result);
  }

  base::WeakPtr<BrowserWindowInterface> browser_;
  const raw_ref<Profile> profile_;
  WebSigninInterceptor::Delegate::BubbleParameters bubble_parameters_;
  const bool profile_creation_required_by_policy_;
  const bool show_link_data_option_;
  base::OnceCallback<void(SigninInterceptionResult)> callback_;
  base::WeakPtrFactory<ForcedEnterpriseSigninInterceptionHandle>
      weak_ptr_factory_{this};
};

// LINT.IfChange(AccountPreviewDelayDurationVariant)
std::string_view GetDelayDurationVariant(base::TimeDelta duration) {
  static constexpr char kShortDelayHistogramVariant[] = ".ShortDelay";
  static constexpr char kMediumDelayHistogramVariant[] = ".MediumDelay";
  static constexpr char kLongDelayHistogramVariant[] = ".LongDelay";

  if (duration < base::Milliseconds(300)) {
    return kShortDelayHistogramVariant;
  }
  if (duration < base::Milliseconds(600)) {
    return kMediumDelayHistogramVariant;
  }
  return kLongDelayHistogramVariant;
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/histograms.xml:AccountPreviewDelayDurationVariant)

// Mirrors the subtitle resolution in `DiceWebSigninInterceptHandler` to check
// whether `account_preview_preference` actually produces a personalized
// subtitle for the interception bubble (as opposed to containing only data
// types not used by the bubble), avoiding plumbing UI state back through the
// interception delegate callbacks.
bool IsInterceptBubblePersonalized(
    const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters) {
  if (!bubble_parameters.account_preview_preference.has_value()) {
    return false;
  }

  switch (bubble_parameters.interception_type) {
    case WebSigninInterceptor::SigninInterceptionType::kChromeSignin:
    case WebSigninInterceptor::SigninInterceptionType::
        kChromeSigninNonIntercept: {
      std::optional<std::string> subtitle =
          signin::GetAccountPreviewPromoSubtitle(
              *bubble_parameters.account_preview_preference);
      return subtitle.has_value() && !subtitle->empty();
    }
    case WebSigninInterceptor::SigninInterceptionType::kMultiUser: {
      std::optional<std::string> subtitle =
          signin::GetAccountPreviewProfileSeparationSubtitle(
              bubble_parameters.primary_account.GetGivenName().value_or(""),
              bubble_parameters.intercepted_account.GetEmail(),
              *bubble_parameters.account_preview_preference);
      return subtitle.has_value() && !subtitle->empty();
    }
    case WebSigninInterceptor::SigninInterceptionType::kProfileSwitch:
    case WebSigninInterceptor::SigninInterceptionType::kEnterprise:
    case WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced:
    case WebSigninInterceptor::SigninInterceptionType::
        kEnterpriseAcceptManagement:
    case WebSigninInterceptor::SigninInterceptionType::kProfileSwitchForced:
    case WebSigninInterceptor::SigninInterceptionType::kEnterpriseOIDC:
      NOTREACHED();
  }
}

}  // namespace

DiceWebSigninInterceptorDelegate::DiceWebSigninInterceptorDelegate() = default;

DiceWebSigninInterceptorDelegate::~DiceWebSigninInterceptorDelegate() = default;

bool DiceWebSigninInterceptorDelegate::IsSigninInterceptionSupported(
    const content::WebContents& web_contents) {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(&web_contents);
  // The profile creation flow has no browser.
  if (!browser) {
    return false;
  }
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  // WebUI Browser does not use BrowserView.
  // TODO(webium): make a framework-agnostic way to get the avatar button.
  if (!browser_view) {
    return false;
  }
  // Some browsers, such as web apps, don't have an avatar toolbar button to
  // anchor the bubble. Even if a web app has an avatar toolbar button, we
  // still don't support signin interception.
  if (web_app::AppBrowserController::IsWebApp(browser)) {
    return false;
  }
  if (browser_view->toolbar_button_provider()
          ->GetAvatarToolbarButtonInterface() != nullptr) {
    return true;
  }
  return browser->GetType() == BrowserWindowInterface::Type::TYPE_POPUP &&
         base::FeatureList::IsEnabled(
             switches::kSupportSigninInterceptionInPopups);
}

std::unique_ptr<ScopedWebSigninInterceptionBubbleHandle>
DiceWebSigninInterceptorDelegate::ShowSigninInterceptionBubble(
    content::WebContents* web_contents,
    const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
    base::OnceCallback<void(SigninInterceptionResult)> callback) {
  CHECK_NE(bubble_parameters.interception_type,
           WebSigninInterceptor::SigninInterceptionType::kEnterpriseOIDC);
  if (bubble_parameters.interception_type ==
      WebSigninInterceptor::SigninInterceptionType::kProfileSwitchForced) {
    return std::make_unique<ForcedProfileSwitchInterceptionHandle>(
        std::move(callback));
  }

  if (!web_contents) {
    std::move(callback).Run(SigninInterceptionResult::kNotDisplayed);
    return nullptr;
  }

  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  if (!browser) {
    std::move(callback).Run(SigninInterceptionResult::kNotDisplayed);
    return nullptr;
  }

  if (bubble_parameters.interception_type ==
          WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced ||
      bubble_parameters.interception_type ==
          WebSigninInterceptor::SigninInterceptionType::
              kEnterpriseAcceptManagement) {
    return std::make_unique<ForcedEnterpriseSigninInterceptionHandle>(
        browser, bubble_parameters, std::move(callback));
  }

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  if (!browser_view || !browser_view->toolbar_button_provider()
                            ->GetAvatarToolbarButtonInterface()) {
    std::move(callback).Run(SigninInterceptionResult::kNotDisplayed);
    return nullptr;
  }
  return SigninViewController::From(browser)->ShowSigninInterceptionBubble(
      bubble_parameters, std::move(callback));
}

std::unique_ptr<ScopedWebSigninInterceptionBubbleHandle>
DiceWebSigninInterceptorDelegate::ShowOidcInterceptionDialog(
    content::WebContents* web_contents,
    const DiceWebSigninInterceptorDelegate::BubbleParameters& bubble_parameters,
    signin::SigninChoiceWithConfirmAndRetryCallback callback,
    base::OnceClosure dialog_closed_closure,
    base::RepeatingClosure retry_callback) {
  CHECK_EQ(bubble_parameters.interception_type,
           WebSigninInterceptor::SigninInterceptionType::kEnterpriseOIDC);
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  return std::make_unique<OidcEnterpriseSigninInterceptionHandle>(
      browser, bubble_parameters, std::move(callback),
      std::move(dialog_closed_closure), std::move(retry_callback));
}

void DiceWebSigninInterceptorDelegate::ShowFirstRunExperienceInNewProfile(
    BrowserWindowInterface* browser,
    const CoreAccountId& account_id,
    WebSigninInterceptor::SigninInterceptionType interception_type) {
  SigninViewController::From(browser)
      ->ShowModalInterceptFirstRunExperienceDialog(
          account_id,
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience,
          {.is_forced_intercept = interception_type ==
                                  WebSigninInterceptor::SigninInterceptionType::
                                      kEnterpriseForced});
}

void DiceWebSigninInterceptorDelegate::ShowSigninError(
    content::WebContents* web_contents,
    const SigninUIError& error) {
  if (!web_contents) {
    return;
  }

  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  if (!browser) {
    return;
  }

  SigninViewController::From(browser)->ShowModalSigninErrorDialog(error);
}

// static
std::string_view DiceWebSigninInterceptorDelegate::GetHistogramSuffix(
    WebSigninInterceptor::SigninInterceptionType interception_type) {
  switch (interception_type) {
    case WebSigninInterceptor::SigninInterceptionType::kEnterprise:
    case WebSigninInterceptor::SigninInterceptionType::
        kEnterpriseAcceptManagement:
      return ".Enterprise";
    case WebSigninInterceptor::SigninInterceptionType::kMultiUser:
      return ".MultiUser";
    case WebSigninInterceptor::SigninInterceptionType::kProfileSwitch:
    case WebSigninInterceptor::SigninInterceptionType::kProfileSwitchForced:
      return ".Switch";
    case WebSigninInterceptor::SigninInterceptionType::kChromeSignin:
      return ".ChromeSignin";
    case WebSigninInterceptor::SigninInterceptionType::
        kChromeSigninNonIntercept:
      return ".ChromeSigninNonIntercept";
    case WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced:
      return ".EnterpriseForced";
    case WebSigninInterceptor::SigninInterceptionType::kEnterpriseOIDC:
      return ".EnterpriseOIDC";
  }
}

// static
void DiceWebSigninInterceptorDelegate::RecordInterceptionResult(
    const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
    Profile* profile,
    SigninInterceptionResult result) {
  std::string histogram_base_name =
      base::StrCat({"Signin.InterceptResult",
                    GetHistogramSuffix(bubble_parameters.interception_type)});
  // Record aggregated histogram for each interception type.
  base::UmaHistogramEnumeration(histogram_base_name, result);

  // Record histogram for users with ClearOnExit set for the Chrome Signin
  // Bubble.
  if (bubble_parameters.IsChromeSignin() &&
      ChromeSigninClientFactory::GetForProfile(profile)
          ->AreSigninCookiesDeletedOnExit()) {
    base::UmaHistogramEnumeration(
        base::StrCat({histogram_base_name, ".CookiesDeletedOnExit"}), result);
  }

  // Record histogram sliced by Sync.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  std::string sync_suffix =
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSync)
          ? ".Sync"
          : ".NoSync";
  base::UmaHistogramEnumeration(
      base::StrCat({histogram_base_name, sync_suffix}), result);
  // Record Signin Pending status.
  if (signin_util::IsSigninPending(identity_manager)) {
    base::UmaHistogramEnumeration(
        base::StrCat({histogram_base_name, ".SigninPending"}), result);
  }

  // Record histograms sliced by account preview fetch delay and bubble
  // personalization. The unsuffixed base histogram (`histogram_base_name`) is
  // already recorded at the start of this function.
  if (bubble_parameters.IsChromeSignin() ||
      bubble_parameters.interception_type ==
          WebSigninInterceptor::SigninInterceptionType::kMultiUser) {
    std::string_view personalized_variant =
        IsInterceptBubblePersonalized(bubble_parameters) ? ".Personalized"
                                                         : ".NotPersonalized";
    base::UmaHistogramEnumeration(
        base::StrCat({histogram_base_name, personalized_variant}), result);

    if (bubble_parameters.account_preview_fetch_duration.has_value()) {
      std::string_view delay_variant = GetDelayDurationVariant(
          *bubble_parameters.account_preview_fetch_duration);
      base::UmaHistogramEnumeration(
          base::StrCat({histogram_base_name, delay_variant}), result);
      base::UmaHistogramEnumeration(
          base::StrCat(
              {histogram_base_name, delay_variant, personalized_variant}),
          result);
    }
  }
}
