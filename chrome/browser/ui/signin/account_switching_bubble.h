// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_BUBBLE_H_
#define CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_BUBBLE_H_

#include <cstddef>
#include <memory>

#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "components/signin/core/browser/account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/widget/widget.h"

class AvatarToolbarButtonInterface;

namespace signin {
enum class AccountSwitchingPromoResult;
class IdentityManager;
}  // namespace signin

// Account and preview data displayed in the Desktop Smart Account Switching
// prompt bubble.
struct AccountSwitchingBubbleData {
  struct AccountData {
    AccountData();
    AccountData(const AccountData&);
    AccountData& operator=(const AccountData&);
    AccountData(AccountData&&) noexcept;
    AccountData& operator=(AccountData&&) noexcept;
    ~AccountData();

    AccountInfo account_info;
    size_t passwords_count = 0;
    size_t bookmarks_count = 0;
    size_t autofill_count = 0;
  };

  AccountSwitchingBubbleData();
  AccountSwitchingBubbleData(const AccountSwitchingBubbleData&);
  AccountSwitchingBubbleData& operator=(const AccountSwitchingBubbleData&);
  AccountSwitchingBubbleData(AccountSwitchingBubbleData&&) noexcept;
  AccountSwitchingBubbleData& operator=(AccountSwitchingBubbleData&&) noexcept;
  ~AccountSwitchingBubbleData();

  AccountData primary;
  AccountData target;
  signin::AccountPreviewDataService::AccountPreviewPreference target_preference;
};

DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleIntroDescriptionElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleArmDescriptionElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubblePrimaryHeaderElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleTargetHeaderElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleRecommendedTooltipElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryAccountNameElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetAccountNameElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryAccountEmailElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetAccountEmailElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryDeviceLabelElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetDeviceLabelElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryPasswordsCountElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryBookmarksCountElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubblePrimaryAutofillCountElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetPasswordsCountElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetBookmarksCountElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetAutofillCountElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleAcceptButtonElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleDeclineButtonElementId);

// Creates the widget for the Smart Account Switching prompt bubble offering to
// switch from `bubble_data.primary` to `bubble_data.target`, anchored to
// `anchor` (which must be non-null). Expands `avatar_button` to the "Change
// account?" or "Create profile?" explicit pill for the lifetime of the bubble
// (dismissing the bubble if the pill is clicked), and holds `keep_visible`
// until the bubble closes so an overflowed avatar button stays visible.
// `result_callback` is invoked once when the user acts on or closes the bubble.
// `on_close` is passed as the synchronous widget close callback. Implemented in
// chrome/browser/ui/views/profiles/account_switching_bubble_views.cc.
std::unique_ptr<views::Widget> CreateAccountSwitchingBubble(
    signin::IdentityManager& identity_manager,
    AvatarToolbarButtonInterface& avatar_button,
    views::BubbleAnchor anchor,
    base::ScopedClosureRunner keep_visible,
    const AccountSwitchingBubbleData& bubble_data,
    base::OnceCallback<void(signin::AccountSwitchingPromoResult)>
        result_callback,
    views::Widget::ClosedCallback on_close);

#endif  // CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_BUBBLE_H_
