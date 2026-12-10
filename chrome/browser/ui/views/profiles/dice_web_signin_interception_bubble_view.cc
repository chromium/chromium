// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/profiles/dice_web_signin_interception_bubble_view.h"

#include <memory>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/web_signin_interceptor.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/dice_web_signin_interceptor_delegate.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/webui/signin/dice_web_signin_intercept_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_delegate_options.h"
#endif  // BUILDFLAG(IS_MAC)

namespace {
// This is not the real height of the bubble, it is used only to initialize the
// view and the real height is sent by DiceWebSigninInterceptHandler and set on
// SetHeightAndShowWidget().
constexpr int kInterceptionBubbleBaseHeight = 500;
constexpr int kInterceptionBubbleWidth = 290;
constexpr int kInterceptionChromeSigninBubbleWidth = 320;

AvatarToolbarButtonInterface* GetAvatarToolbarButtonInterface(
    const BrowserWindowInterface& browser) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(&browser);
  // WebUI Browser does not use BrowserView.
  // TODO(webium): make a framework-agnostic way to get the avatar button.
  if (!browser_view) {
    return nullptr;
  }

  return browser_view->toolbar_button_provider()
      ->GetAvatarToolbarButtonInterface();
}

std::u16string InterceptionTypeToIdentityPillText(
    WebSigninInterceptor::SigninInterceptionType interception_type) {
  switch (interception_type) {
    case WebSigninInterceptor::SigninInterceptionType::kProfileSwitch:
      return l10n_util::GetStringUTF16(
          IDS_SIGNIN_DICE_WEB_INTERCEPT_AVATAR_BUTTON_SWITCH_PROFILE_TEXT);
    case WebSigninInterceptor::SigninInterceptionType::kChromeSignin:
    case WebSigninInterceptor::SigninInterceptionType::
        kChromeSigninNonIntercept:
      return l10n_util::GetStringUTF16(
          IDS_AVATAR_BUTTON_INTERCEPT_BUBBLE_CHROME_SIGNIN_TEXT);
    case WebSigninInterceptor::SigninInterceptionType::kMultiUser:
    case WebSigninInterceptor::SigninInterceptionType::kEnterprise:
      return l10n_util::GetStringUTF16(
          IDS_SIGNIN_DICE_WEB_INTERCEPT_AVATAR_BUTTON_SEPARATE_BROWSING_TEXT);
    case WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced:
    case WebSigninInterceptor::SigninInterceptionType::
        kEnterpriseAcceptManagement:
    case WebSigninInterceptor::SigninInterceptionType::kEnterpriseOIDC:
    case WebSigninInterceptor::SigninInterceptionType::kProfileSwitchForced:
      // These intercept type do not show a bubble and should not need to change
      // the identity pill text.
      NOTREACHED();
  }
}

std::optional<std::u16string> InteractionTypeToIdentityPillAccessibilityLabel(
    WebSigninInterceptor::SigninInterceptionType interception_type) {
  switch (interception_type) {
    case WebSigninInterceptor::SigninInterceptionType::kChromeSignin:
    case WebSigninInterceptor::SigninInterceptionType::
        kChromeSigninNonIntercept:
      return l10n_util::GetStringUTF16(
          IDS_AVATAR_BUTTON_INTERCEPT_BUBBLE_CHROME_SIGNIN_ACCESSIBILITY_LABEL);
    case WebSigninInterceptor::SigninInterceptionType::kProfileSwitch:
    case WebSigninInterceptor::SigninInterceptionType::kMultiUser:
    case WebSigninInterceptor::SigninInterceptionType::kEnterprise:
      return std::nullopt;
    case WebSigninInterceptor::SigninInterceptionType::kEnterpriseForced:
    case WebSigninInterceptor::SigninInterceptionType::
        kEnterpriseAcceptManagement:
    case WebSigninInterceptor::SigninInterceptionType::kEnterpriseOIDC:
    case WebSigninInterceptor::SigninInterceptionType::kProfileSwitchForced:
      // These intercept type do not show a bubble and should not need to change
      // the identity pill text.
      NOTREACHED();
  }
}

GURL GetURLForInterceptionType(bool is_chrome_signin) {
  return is_chrome_signin
             ? GURL(chrome::kChromeUIDiceWebSigninInterceptChromeSigninURL)
             : GURL(chrome::kChromeUIDiceWebSigninInterceptURL);
}

int GetBubbleFixedWidthForInterceptionType(bool is_chrome_signin) {
  return is_chrome_signin ? kInterceptionChromeSigninBubbleWidth
                          : kInterceptionBubbleWidth;
}

void RecordMetricsChromeSigninInterceptStarted() {
  auto access_point = signin_metrics::AccessPoint::kChromeSigninInterceptBubble;
  RecordSigninImpressionUserActionForAccessPoint(access_point);
  signin_metrics::LogSignInOffered(
      access_point, signin_metrics::PromoAction::PROMO_ACTION_WITH_DEFAULT);
}

std::string_view GetChromeSigninReactionString(
    SigninInterceptionResult result) {
  switch (result) {
    case SigninInterceptionResult::kAccepted:
      return "Accepted";
    case SigninInterceptionResult::kDeclined:
      return "Declined";
    case SigninInterceptionResult::kDismissed:
      return "Dismissed";
    case SigninInterceptionResult::kAcceptedWithExistingProfile:
    case SigninInterceptionResult::kIgnored:
    case SigninInterceptionResult::kNotDisplayed:
      NOTREACHED() << "These results should not be recorded or not "
                      "expected for the Chrome Signin Bubble.";
  }
}

void RecordChromeSigninInterceptResult(
    WebSigninInterceptor::SigninInterceptionType interception_type,
    base::TimeTicks start_time,
    SigninInterceptionResult result) {
  CHECK_NE(start_time, base::TimeTicks());
  std::string_view reaction = GetChromeSigninReactionString(result);
  std::string reaction_time_histogram_name = base::StrCat(
      {"Signin.Intercept",
       DiceWebSigninInterceptorDelegate::GetHistogramSuffix(interception_type),
       ".ResponseTime", reaction});

  base::UmaHistogramMediumTimes(reaction_time_histogram_name,
                                base::TimeTicks::Now() - start_time);

  // Only record user action on successful signin inputs for the intercept
  // bubble.
  if (result == SigninInterceptionResult::kAccepted &&
      interception_type ==
          WebSigninInterceptor::SigninInterceptionType::kChromeSignin) {
    RecordSigninUserActionForAccessPoint(
        signin_metrics::AccessPoint::kChromeSigninInterceptBubble);
  }
}

void RecordDismissReason(
    WebSigninInterceptor::SigninInterceptionType interception_type,
    SigninInterceptionDismissReason reason) {
  // Only those types show a bubble that would be dismissible.
  CHECK(interception_type ==
            WebSigninInterceptor::SigninInterceptionType::kChromeSignin ||
        interception_type == WebSigninInterceptor::SigninInterceptionType::
                                 kChromeSigninNonIntercept ||
        interception_type ==
            WebSigninInterceptor::SigninInterceptionType::kEnterprise ||
        interception_type ==
            WebSigninInterceptor::SigninInterceptionType::kMultiUser ||
        interception_type ==
            WebSigninInterceptor::SigninInterceptionType::kProfileSwitch)
      << "interception_type of value \"" << static_cast<int>(interception_type)
      << "\" is not expected to have a dismiss value recorded.";

  static const char kBaseHistogramName[] =
      "Signin.Intercept.BubbleDismissReason";
  base::UmaHistogramEnumeration(kBaseHistogramName, reason);

  std::string type_histogram_name = base::StrCat(
      {kBaseHistogramName, DiceWebSigninInterceptorDelegate::GetHistogramSuffix(
                               interception_type)});
  base::UmaHistogramEnumeration(type_histogram_name, reason);
}

}  // namespace

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(DiceWebSigninInterceptionBubbleView,
                                      kDiceWebSigninInterceptionBubble);

DiceWebSigninInterceptionBubbleView::~DiceWebSigninInterceptionBubbleView() {
  // Cancel if the bubble is destroyed without user interaction.
  if (callback_) {
    RecordInterceptionResult(bubble_parameters_, profile_,
                             SigninInterceptionResult::kIgnored);
    // The callback may synchronously delete a handle, which would attempt to
    // close this bubble while it is being destroyed. Invalidate the handles now
    // to prevent this.
    weak_factory_.InvalidateWeakPtrs();
    std::move(callback_).Run(SigninInterceptionResult::kIgnored);
  }
}

// static
base::WeakPtr<DiceWebSigninInterceptionBubbleView>
DiceWebSigninInterceptionBubbleView::CreateBubble(
    BrowserWindowInterface* browser,
    views::BubbleAnchor anchor,
    const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
    base::OnceCallback<void(SigninInterceptionResult)> callback,
    base::ScopedClosureRunner keep_visible) {
  auto interception_bubble =
      base::WrapUnique(new DiceWebSigninInterceptionBubbleView(
          browser, anchor, bubble_parameters, std::move(callback),
          std::move(keep_visible)));
  base::WeakPtr<DiceWebSigninInterceptionBubbleView> bubble_weak_ptr =
      interception_bubble->weak_factory_.GetWeakPtr();
  // The widget is owned by the views system and shown after the view is loaded
  // and the final height of the bubble is sent from
  // DiceWebSigninInterceptHandler.
  views::BubbleDialogDelegateView::CreateBubble(std::move(interception_bubble));

  return bubble_weak_ptr;
}

void DiceWebSigninInterceptionBubbleView::Close() {
  clear_avatar_button_effects_callback_.RunAndReset();
  views::Widget* widget = GetWidget();
  if (!widget) {
    return;
  }
  widget->CloseWithReason(
      GetAccepted() ? views::Widget::ClosedReason::kAcceptButtonClicked
                    : views::Widget::ClosedReason::kCancelButtonClicked);
}

// static
void DiceWebSigninInterceptionBubbleView::RecordInterceptionResult(
    const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
    Profile* profile,
    SigninInterceptionResult result) {
  DiceWebSigninInterceptorDelegate::RecordInterceptionResult(bubble_parameters,
                                                             profile, result);
}

// static
void DiceWebSigninInterceptionBubbleView::RecordInterceptionDismissed(
    const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
    Profile* profile,
    SigninInterceptionDismissReason reason) {
  RecordDismissReason(bubble_parameters.interception_type, reason);
  RecordInterceptionResult(bubble_parameters, profile,
                           SigninInterceptionResult::kDismissed);
}

bool DiceWebSigninInterceptionBubbleView::GetAccepted() const {
  return accepted_;
}

void DiceWebSigninInterceptionBubbleView::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  // The user is signed in to Chrome, the signin bubble is not needed anymore.
  if (IsChromeSignin() &&
      event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
          signin::PrimaryAccountChangeEvent::Type::kSet) {
    Dismiss(SigninInterceptionDismissReason::kUserNotEligible);
  }
}

void DiceWebSigninInterceptionBubbleView::OnExtendedAccountInfoRemoved(
    const AccountInfo& info) {
  // The account has been removed from Chrome, the bubble is not needed anymore.
  if (info.GetAccountId() ==
      bubble_parameters_.intercepted_account.GetAccountId()) {
    Dismiss(SigninInterceptionDismissReason::kUserNotEligible);
  }
}

content::WebContents* DiceWebSigninInterceptionBubbleView::AddNewContents(
    content::WebContents* source,
    std::unique_ptr<content::WebContents> new_contents,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    bool* was_blocked) {
  // Allows the Signin Interception bubble to open links in a new tab.
  if (browser_) {
    chrome::AddWebContents(browser_.get(), source, std::move(new_contents),
                           target_url, disposition, window_features);
  }
  return nullptr;
}

DiceWebSigninInterceptionBubbleView::DiceWebSigninInterceptionBubbleView(
    BrowserWindowInterface* browser,
    views::BubbleAnchor anchor,
    const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
    base::OnceCallback<void(SigninInterceptionResult)> callback,
    base::ScopedClosureRunner keep_visible)
    : views::BubbleDialogDelegateView(
          anchor.IsNull() ? views::BubbleAnchor(
                                BrowserView::GetBrowserViewForBrowser(browser))
                          : anchor,
          anchor.IsNull() ? views::BubbleBorder::FLOAT
                          : views::BubbleBorder::TOP_RIGHT),
      profile_keep_alive_(
          browser->GetProfile(),
          ProfileKeepAliveOrigin::kDiceWebSigninInterceptionBubble),
      browser_(browser->GetWeakPtr()),
      profile_(browser->GetProfile()),
      bubble_parameters_(bubble_parameters),
      callback_(std::move(callback)),
      keep_visible_(std::move(keep_visible)) {
  CHECK(browser_, base::NotFatalUntil::M162);
  CHECK(callback_);
  set_close_on_deactivate(false);

  // Create the web view in the native bubble.
  std::unique_ptr<views::WebView> web_view =
      std::make_unique<views::WebView>(browser->GetProfile());
  web_view->LoadInitialURL(GetURLForInterceptionType(IsChromeSignin()));
  web_view->GetWebContents()->SetDelegate(this);
#if BUILDFLAG(IS_MAC)
  ChromeRenderWidgetHostViewMacDelegateOptions::Set(
      web_view->GetWebContents(),
      ChromeRenderWidgetHostViewMacDelegateOptions::BrowserUIDefaults());
#endif  // BUILDFLAG(IS_MAC)
  web_view->SetPreferredSize(
      gfx::Size(GetBubbleFixedWidthForInterceptionType(IsChromeSignin()),
                kInterceptionBubbleBaseHeight));
  web_view->SetProperty(views::kElementIdentifierKey,
                        kDiceWebSigninInterceptionBubble);
  DiceWebSigninInterceptUI* web_ui = web_view->GetWebContents()
                                         ->GetWebUI()
                                         ->GetController()
                                         ->GetAs<DiceWebSigninInterceptUI>();
  SetInitiallyFocusedView(web_view.get());
  CHECK(web_ui, base::NotFatalUntil::M162);
  // Unretained is fine because this outlives the inner web UI.
  web_ui->Initialize(
      bubble_parameters,
      base::BindOnce(
          &DiceWebSigninInterceptionBubbleView::SetHeightAndShowWidget,
          base::Unretained(this)),
      base::BindOnce(&DiceWebSigninInterceptionBubbleView::OnWebUIUserChoice,
                     base::Unretained(this)));
  web_view_ = web_view.get();
  AddChildView(std::move(web_view));

  set_margins(gfx::Insets());
  SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  SetLayoutManager(std::make_unique<views::FillLayout>());

  identity_manager_observation_.Observe(
      IdentityManagerFactory::GetForProfile(profile_));
}

void DiceWebSigninInterceptionBubbleView::SetHeightAndShowWidget(int height) {
  if (!GetWidget() || GetWidget()->IsClosed()) {
    return;
  }
  web_view_->SetPreferredSize(gfx::Size(
      GetBubbleFixedWidthForInterceptionType(IsChromeSignin()), height));
  GetWidget()->SetSize(GetWidget()->non_client_view()->GetPreferredSize());
  GetWidget()->Show();

  // Explicitly add corners to the inner web view to match the bubble corners.
  // This has to be done since we removed the margins of the bubble view,
  // which would create an overlap of the web view on top of the bubble empty
  // corners.
  web_view_->holder()->SetNativeViewCornerRadii(
      gfx::RoundedCornersF(GetCornerRadius()));

  ApplyAvatarButtonEffects();

  if (IsChromeSignin()) {
    chrome_signin_bubble_shown_time_ = base::TimeTicks::Now();
    if (bubble_parameters_.interception_type ==
        WebSigninInterceptor::SigninInterceptionType::kChromeSignin) {
      RecordMetricsChromeSigninInterceptStarted();
    }
  }
}

void DiceWebSigninInterceptionBubbleView::OnWebUIUserChoice(
    SigninInterceptionUserChoice user_choice) {
  if (!callback_) {
    // This may be called multiple times, or after some other user action.
    // See https://crbug.com/401528621
    // Ignore repeated calls, as the callback has already been called and the
    // bubble is closing.
    return;
  }

  SigninInterceptionResult result;
  switch (user_choice) {
    case SigninInterceptionUserChoice::kAccept:
      result = SigninInterceptionResult::kAccepted;
      break;
    case SigninInterceptionUserChoice::kDecline:
      result = SigninInterceptionResult::kDeclined;
      break;
  }
  OnInterceptionResult(result);
}

void DiceWebSigninInterceptionBubbleView::OnInterceptionResult(
    SigninInterceptionResult result) {
  accepted_ = result == SigninInterceptionResult::kAccepted;

  // `chrome_signin_bubble_shown_time_` is set asynchronously (triggered by the
  // WebUI side). If the bubble is dismissed before it is fully initialized,
  // don't record the interception result. This is a rare case, but can happen
  // due to subtle race conditions, e.g. when the account is removed before
  // the bubble is fully initialized.
  if (IsChromeSignin() && !chrome_signin_bubble_shown_time_.is_null()) {
    RecordChromeSigninInterceptResult(bubble_parameters_.interception_type,
                                      chrome_signin_bubble_shown_time_, result);
  }

  RecordInterceptionResult(bubble_parameters_, profile_, result);

  clear_avatar_button_effects_callback_.RunAndReset();

  std::move(callback_).Run(result);
  if (!accepted_) {
    // Only close the dialog when the user declined. If the user accepted the
    // dialog displays a spinner until the handle is released.
    Close();
  }
}

content::WebContents*
DiceWebSigninInterceptionBubbleView::GetBubbleWebContentsForTesting() {
  return web_view_->GetWebContents();
}

bool DiceWebSigninInterceptionBubbleView::HandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  if (event.dom_key == ui::DomKey::ESCAPE) {
    Dismiss(SigninInterceptionDismissReason::kEscKey);
    return true;
  }

  return false;
}

void DiceWebSigninInterceptionBubbleView::Dismiss(
    SigninInterceptionDismissReason reason) {
  if (!callback_) {
    // The bubble may be dismissed multiple times, or dismissed after some other
    // user action. See https://crbug.com/401528621
    // Ignore repeated calls, as the callback has already been called and the
    // bubble is closing.
    return;
  }

  RecordDismissReason(bubble_parameters_.interception_type, reason);
  OnInterceptionResult(SigninInterceptionResult::kDismissed);
}

bool DiceWebSigninInterceptionBubbleView::IsChromeSignin() const {
  return bubble_parameters_.IsChromeSignin();
}

void DiceWebSigninInterceptionBubbleView::ApplyAvatarButtonEffects() {
  if (!browser_) {
    return;
  }
  AvatarToolbarButtonInterface* adapter =
      GetAvatarToolbarButtonInterface(*browser_);
  if (!adapter) {
    return;
  }

  std::optional<base::RepeatingCallback<void(bool)>>
      explicit_avatar_button_action = base::IgnoreArgs<
          bool>(base::BindRepeating(
          &DiceWebSigninInterceptionBubbleView::Dismiss,
          weak_factory_.GetWeakPtr(),
          /*reason=*/SigninInterceptionDismissReason::kIdentityPillPressed));

  // Adapt the identity pill, show the appropriate intercept text,
  // highlight the button as long as the text is shown and override the
  // button action (if needed).
  clear_avatar_button_effects_callback_ = adapter->SetExplicitButtonState(
      InterceptionTypeToIdentityPillText(bubble_parameters_.interception_type),
      InteractionTypeToIdentityPillAccessibilityLabel(
          bubble_parameters_.interception_type),
      std::move(explicit_avatar_button_action));
}

BEGIN_METADATA(DiceWebSigninInterceptionBubbleView)
ADD_READONLY_PROPERTY_METADATA(bool, Accepted)
END_METADATA
