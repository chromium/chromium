// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_CONFIRMATION_BUBBLE_H_
#define CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_CONFIRMATION_BUBBLE_H_

#include <memory>

#include "base/functional/callback_helpers.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/widget/widget.h"

class AccountInfo;
class AvatarToolbarButtonInterface;
class Profile;
struct CoreAccountInfo;

namespace signin {
class IdentityManager;
}  // namespace signin

DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubbleIllustrationElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubblePrimaryBodyElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubbleSecondaryBodyElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingConfirmationBubbleActionButtonElementId);

// Creates the Smart Account Switching post-switch confirmation bubble widget
// for `account` in `profile`, adapting copy, pill styling, and (for the
// new-profile arm) the header illustration showing `previous_account`'s source
// profile alongside `profile`. Expands `avatar_button` into a pill for the
// bubble's lifetime (dismissing the bubble on pill click), holds `keep_visible`
// so an overflowed avatar button stays visible while anchored to `anchor`
// (which must be non-null), and auto-closes if `account` stops being the valid
// primary account in `identity_manager`. `on_close` is invoked synchronously on
// widget close. Implemented in
// chrome/browser/ui/views/profiles/account_switching_confirmation_bubble_views.cc.
std::unique_ptr<views::Widget> CreateAccountSwitchingConfirmationBubble(
    Profile& profile,
    signin::IdentityManager& identity_manager,
    AvatarToolbarButtonInterface& avatar_button,
    views::BubbleAnchor anchor,
    base::ScopedClosureRunner keep_visible,
    const CoreAccountInfo& account,
    const AccountInfo& previous_account,
    views::Widget::ClosedCallback on_close);

#endif  // CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_CONFIRMATION_BUBBLE_H_
