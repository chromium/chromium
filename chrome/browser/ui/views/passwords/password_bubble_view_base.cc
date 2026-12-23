// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/passwords/password_bubble_view_base.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/not_fatal_until.h"
#include "base/notreached.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/passwords/passwords_model_delegate.h"
#include "chrome/browser/ui/views/accessibility/theme_tracking_non_accessible_image_view.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/passwords/manage_passwords_view.h"
#include "chrome/browser/ui/views/passwords/move_to_account_store_bubble_view.h"
#include "chrome/browser/ui/views/passwords/password_add_username_view.h"
#include "chrome/browser/ui/views/passwords/password_auto_sign_in_view.h"
#include "chrome/browser/ui/views/passwords/password_change/successful_password_change_view.h"
#include "chrome/browser/ui/views/passwords/password_save_update_view.h"
#include "chrome/browser/ui/views/passwords/post_save_compromised_bubble_view.h"
#include "chrome/browser/ui/views/passwords/shared_passwords_notification_view.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions_container.h"
#include "chrome/browser/ui/views/webauthn/passkey_deleted_confirmation_view.h"
#include "chrome/browser/ui/views/webauthn/passkey_not_accepted_bubble_view.h"
#include "chrome/browser/ui/views/webauthn/passkey_saved_confirmation_view.h"
#include "chrome/browser/ui/views/webauthn/passkey_updated_confirmation_view.h"
#include "chrome/browser/ui/views/webauthn/passkey_upgrade_bubble_view.h"
#include "components/password_manager/core/common/password_manager_ui.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "ui/base/metadata/metadata_impl_macros.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#endif

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/ui/views/passwords/password_relaunch_chrome_view.h"
#endif

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/views/passwords/biometric_authentication_confirmation_bubble_view.h"
#include "chrome/browser/ui/views/passwords/biometric_authentication_for_filling_bubble_view.h"
#endif

// static
PasswordBubbleViewBase* PasswordBubbleViewBase::g_manage_passwords_bubble_ =
    nullptr;

// static
void PasswordBubbleViewBase::ShowBubble(content::WebContents* web_contents,
                                        DisplayReason reason) {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  if (!browser) {
    return;
  }
  CHECK(!g_manage_passwords_bubble_, base::NotFatalUntil::M162);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Close any non-`BubbleManager` cross-device sign-in QR bubble in this
  // browser window (such as avatar-anchored or bookmark-save bubbles) and flush
  // any deferred `kLostFocus` anchor cleanup before opening a password bubble
  // so they cannot overlap and a closing QR bubble does not clobber
  // `kActionShowPasswordsBubbleOrPage`.
  CloseCrossDeviceSigninQrBubble(browser);
#endif

  auto* button_provider = ToolbarButtonProvider::From(browser);
  if (!button_provider) {
    // TODO(crbug.com/520672542): Support password bubble in WebUI Browser.
    return;
  }
  views::BubbleAnchor anchor =
      button_provider->GetBubbleAnchor(kActionShowPasswordsBubbleOrPage);

  PasswordBubbleViewBase* bubble = CreateBubble(web_contents, anchor, reason);
  CHECK(bubble, base::NotFatalUntil::M162);
  CHECK_EQ(bubble, g_manage_passwords_bubble_, base::NotFatalUntil::M162);
  // TODO(crbug.com/40218026): In non-DCHECK mode we could fall through here and
  // hard-crash if we requested a bubble and were in the wrong state. In the
  // meantime we will abort if we did not create a bubble.
  if (!g_manage_passwords_bubble_) {
    return;
  }

  // Handle anchors for icon highlighting. If the anchor is highlightable
  // (e.g. a button), it will automatically be used as the
  // highlighted button by BubbleDialogDelegate. If not, we set the page action
  // icon as the highlighted button here.
  if (!bubble_anchor_util::IsHighlightable(anchor)) {
    g_manage_passwords_bubble_->SetHighlightedElement(
        kPasswordsOmniboxKeyIconElementId);
  }

  views::BubbleDialogDelegateView::CreateBubble(g_manage_passwords_bubble_);

  g_manage_passwords_bubble_->ShowForReason(reason);
  g_manage_passwords_bubble_->RegisterWindowClosingCallback(base::BindOnce(
      [](PasswordBubbleViewBase* closing_bubble) {
        if (closing_bubble == g_manage_passwords_bubble_) {
          g_manage_passwords_bubble_ = nullptr;
        }
      },
      bubble));

  if (BrowserActions::From(browser)->root_action_item()) {
    if (auto* passwords_action_item = actions::ActionManager::Get().FindAction(
            kActionShowPasswordsBubbleOrPage,
            BrowserActions::From(browser)->root_action_item())) {
      bool should_suppress_next_button_trigger =
          g_manage_passwords_bubble_->ShouldCloseOnDeactivate();
      passwords_action_item->SetIsShowingBubble(
          should_suppress_next_button_trigger);
    }
  }
}

// static
PasswordBubbleViewBase* PasswordBubbleViewBase::CreateBubble(
    content::WebContents* web_contents,
    views::BubbleAnchor anchor_view,
    DisplayReason reason) {
  PasswordBubbleViewBase* view = nullptr;
  base::WeakPtr<PasswordsModelDelegate> delegate =
      PasswordsModelDelegateFromWebContents(web_contents);
  password_manager::ui::State model_state = delegate->GetState();
  if (model_state == password_manager::ui::MANAGE_STATE) {
    view = new ManagePasswordsView(web_contents, anchor_view);
  } else if (model_state == password_manager::ui::AUTO_SIGNIN_STATE) {
    view = new PasswordAutoSignInView(web_contents, anchor_view);
  } else if (model_state == password_manager::ui::SAVE_CONFIRMATION_STATE ||
             model_state == password_manager::ui::UPDATE_CONFIRMATION_STATE) {
    view = new ManagePasswordsView(web_contents, anchor_view);
  } else if (model_state ==
                 password_manager::ui::PENDING_PASSWORD_UPDATE_STATE ||
             model_state == password_manager::ui::PENDING_PASSWORD_STATE) {
    view = new PasswordSaveUpdateView(web_contents, anchor_view, reason);
  } else if (model_state ==
                 password_manager::ui::MOVE_CREDENTIAL_AFTER_LOG_IN_STATE ||
             model_state == password_manager::ui::
                                MOVE_CREDENTIAL_FROM_MANAGE_BUBBLE_STATE) {
    view = new MoveToAccountStoreBubbleView(web_contents, anchor_view);
  } else if (model_state == password_manager::ui::PASSWORD_UPDATED_SAFE_STATE ||
             model_state ==
                 password_manager::ui::PASSWORD_UPDATED_MORE_TO_FIX) {
    view = new PostSaveCompromisedBubbleView(web_contents, anchor_view);
  } else if (model_state ==
             password_manager::ui::GENERATED_PASSWORD_CONFIRMATION_STATE) {
    view = new PasswordAddUsernameView(web_contents, anchor_view, reason);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  } else if (model_state ==
             password_manager::ui::BIOMETRIC_AUTHENTICATION_FOR_FILLING_STATE) {
    view = new BiometricAuthenticationForFillingBubbleView(
        web_contents, anchor_view,
        Profile::FromBrowserContext(web_contents->GetBrowserContext())
            ->GetPrefs(),
        reason);
  } else if (model_state == password_manager::ui::
                                BIOMETRIC_AUTHENTICATION_CONFIRMATION_STATE) {
    view = new BiometricAuthenticationConfirmationBubbleView(web_contents,
                                                             anchor_view);
#endif
  } else if (model_state ==
             password_manager::ui::NOTIFY_RECEIVED_SHARED_CREDENTIALS) {
    view = new SharedPasswordsNotificationView(web_contents, anchor_view);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  } else if (model_state == password_manager::ui::KEYCHAIN_ERROR_STATE) {
    view = new RelaunchChromeView(
        web_contents, anchor_view,
        Profile::FromBrowserContext(web_contents->GetBrowserContext())
            ->GetPrefs());
#endif
  } else if (model_state ==
             password_manager::ui::PASSKEY_SAVED_CONFIRMATION_STATE) {
    view = new PasskeySavedConfirmationView(web_contents, anchor_view,
                                            delegate->PasskeyRpId());
  } else if (model_state ==
             password_manager::ui::PASSKEY_DELETED_CONFIRMATION_STATE) {
    view =
        new PasskeyDeletedConfirmationView(web_contents, anchor_view, reason);
  } else if (model_state ==
             password_manager::ui::PASSKEY_UPDATED_CONFIRMATION_STATE) {
    view = new PasskeyUpdatedConfirmationView(web_contents, anchor_view, reason,
                                              delegate->PasskeyRpId());
  } else if (model_state == password_manager::ui::PASSKEY_NOT_ACCEPTED_STATE) {
    view = new PasskeyNotAcceptedBubbleView(web_contents, anchor_view, reason,
                                            delegate->PasskeyRpId());
  } else if (model_state == password_manager::ui::PASSKEY_UPGRADE_STATE) {
    view = new PasskeyUpgradeBubbleView(web_contents, anchor_view, reason,
                                        delegate->PasskeyRpId());
  } else if (model_state == password_manager::ui::PASSWORD_CHANGE_STATE) {
    view = new SuccessfulPasswordChangeView(web_contents, anchor_view);
  } else {
    NOTREACHED() << model_state;
  }

  g_manage_passwords_bubble_ = view;
  return view;
}

// static
void PasswordBubbleViewBase::CloseCurrentBubble() {
  if (PasswordBubbleViewBase* bubble =
          std::exchange(g_manage_passwords_bubble_, nullptr)) {
    // It can be the case that a password bubble is being closed while another
    // password bubble is being opened. The metrics recorder can be shared
    // between them and it doesn't understand the sequence [open1, open2,
    // close1, close2]. Therefore, we reset the model early (before the bubble
    // destructor) to get the following sequence of events [open1, close1,
    // open2, close2].
    PasswordBubbleControllerBase* controller = bubble->GetController();
    CHECK(controller, base::NotFatalUntil::M162);
    controller->OnBubbleClosing();
    if (auto* const widget = bubble->GetWidget()) {
      widget->Close();
    }
  }
}

// static
void PasswordBubbleViewBase::ReleaseActionItemForReplacementBubble(
    const content::WebContents* web_contents) {
  if (!g_manage_passwords_bubble_ ||
      g_manage_passwords_bubble_->GetWebContents() != web_contents) {
    return;
  }
  g_manage_passwords_bubble_->handed_off_action_item_to_replacement_bubble_ =
      true;
  if (g_manage_passwords_bubble_->browser_ &&
      BrowserActions::From(g_manage_passwords_bubble_->browser_)
          ->root_action_item()) {
    if (auto* passwords_action_item = actions::ActionManager::Get().FindAction(
            kActionShowPasswordsBubbleOrPage,
            BrowserActions::From(g_manage_passwords_bubble_->browser_)
                ->root_action_item())) {
      passwords_action_item->SetIsShowingBubble(false);
    }
  }
}

// static
void PasswordBubbleViewBase::ActivateBubble() {
  CHECK(g_manage_passwords_bubble_, base::NotFatalUntil::M162);
  CHECK(g_manage_passwords_bubble_->GetWidget()->IsVisible(),
        base::NotFatalUntil::M162);
  g_manage_passwords_bubble_->GetWidget()->Activate();
}

const content::WebContents* PasswordBubbleViewBase::GetWebContents() const {
  const PasswordBubbleControllerBase* controller = GetController();
  CHECK(controller, base::NotFatalUntil::M162);
  return controller->GetWebContents();
}

PasswordBubbleViewBase::PasswordBubbleViewBase(
    content::WebContents* web_contents,
    views::BubbleAnchor anchor_view,
    bool easily_dismissable)
    : LocationBarBubbleDelegateView(anchor_view,
                                    web_contents,
                                    /*autosize=*/true) {
  SetShowCloseButton(true);
  set_fixed_width(views::LayoutProvider::Get()->GetDistanceMetric(
      views::DISTANCE_BUBBLE_PREFERRED_WIDTH));
  set_close_on_deactivate(easily_dismissable);

  // Unit tests can create password bubbles with bare TestWebContents that are
  // not attached to a tab, so only cache the browser when one exists.
  if (tabs::TabInterface* const tab =
          tabs::TabInterface::MaybeGetFromContents(web_contents)) {
    browser_ = tab->GetBrowserWindowInterface();
  }
}

PasswordBubbleViewBase::~PasswordBubbleViewBase() {
  CHECK(this != g_manage_passwords_bubble_);
  // It is possible in tests for `browser_` not to exist, and for a replacement
  // bubble to already be open on `browser_` before async widget destruction of
  // the previous bubble finishes.
  if (browser_ && !handed_off_action_item_to_replacement_bubble_ &&
      (!g_manage_passwords_bubble_ ||
       g_manage_passwords_bubble_->browser_ != browser_) &&
      BrowserActions::From(browser_)->root_action_item()) {
    if (auto* passwords_action_item = actions::ActionManager::Get().FindAction(
            kActionShowPasswordsBubbleOrPage,
            BrowserActions::From(browser_)->root_action_item())) {
      passwords_action_item->SetIsShowingBubble(false);
    }
  }
}

void PasswordBubbleViewBase::SetBubbleHeader(int light_image_id,
                                             int dark_image_id) {
  ui::ResourceBundle& bundle = ui::ResourceBundle::GetSharedInstance();
  auto image_view = std::make_unique<ThemeTrackingNonAccessibleImageView>(
      *bundle.GetImageSkiaNamed(light_image_id),
      *bundle.GetImageSkiaNamed(dark_image_id), background_color());

  gfx::Size preferred_size = image_view->GetPreferredSize();
  if (preferred_size.width()) {
    const float scale =
        static_cast<float>(ChromeLayoutProvider::Get()->GetDistanceMetric(
            views::DISTANCE_BUBBLE_PREFERRED_WIDTH)) /
        preferred_size.width();
    preferred_size = gfx::ScaleToRoundedSize(preferred_size, scale);
    image_view->SetImageSize(preferred_size);
  }
  SetHeaderView(std::move(image_view));
}

void PasswordBubbleViewBase::SetBubbleHeaderLottie(int lottie_image_id) {
  ui::ResourceBundle& bundle = ui::ResourceBundle::GetSharedInstance();
  auto image_view = std::make_unique<views::ImageView>(
      bundle.GetThemedLottieImageNamed(lottie_image_id));
  image_view->GetViewAccessibility().SetIsInvisible(true);

  gfx::Size preferred_size = image_view->GetPreferredSize();
  if (preferred_size.width()) {
    const float scale =
        static_cast<float>(ChromeLayoutProvider::Get()->GetDistanceMetric(
            views::DISTANCE_BUBBLE_PREFERRED_WIDTH)) /
        preferred_size.width();
    preferred_size = gfx::ScaleToRoundedSize(preferred_size, scale);
    image_view->SetImageSize(preferred_size);
  }
  SetHeaderView(std::move(image_view));
}

void PasswordBubbleViewBase::Init() {
  LocationBarBubbleDelegateView::Init();
  const PasswordBubbleControllerBase* controller = GetController();
  CHECK(controller, base::NotFatalUntil::M162);
  SetTitle(controller->GetTitle());
  SetShowTitle(!controller->GetTitle().empty());
}

void PasswordBubbleViewBase::OnMouseEntered(const ui::MouseEvent& event) {
  GetController()->OnMouseEntered();
}

void PasswordBubbleViewBase::OnMouseExited(const ui::MouseEvent& event) {
  GetController()->OnMouseExited();
}

BEGIN_METADATA(PasswordBubbleViewBase)
END_METADATA
