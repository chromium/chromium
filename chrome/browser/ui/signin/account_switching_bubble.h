// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_BUBBLE_H_
#define CHROME_BROWSER_UI_SIGNIN_ACCOUNT_SWITCHING_BUBBLE_H_

#include <cstddef>
#include <memory>

#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "components/signin/public/browser/account_preview/account_preview_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/sync/base/data_type.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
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
  AccountSwitchingBubbleData();
  AccountSwitchingBubbleData(const AccountSwitchingBubbleData&);
  AccountSwitchingBubbleData& operator=(const AccountSwitchingBubbleData&);
  AccountSwitchingBubbleData(AccountSwitchingBubbleData&&) noexcept;
  AccountSwitchingBubbleData& operator=(AccountSwitchingBubbleData&&) noexcept;
  ~AccountSwitchingBubbleData();

  AccountInfo primary_account;
  AccountInfo target_account;
  absl::flat_hash_map<syncer::DataType, size_t> target_counts;
  signin::AccountPreviewService::AccountPreviewPreference target_preference;
};

DECLARE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleDescriptionElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetAccountEmailElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(
    kAccountSwitchingBubbleTargetAccountCountsElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleFootnoteElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleAcceptButtonElementId);
DECLARE_ELEMENT_IDENTIFIER_VALUE(kAccountSwitchingBubbleDeclineButtonElementId);

// Creates the widget for the Smart Account Switching prompt bubble offering to
// switch from `bubble_data.primary_account` to `bubble_data.target_account`,
// anchored to `anchor` (which must be non-null). Expands `avatar_button` to the
// "Change account?" or "Create profile?" explicit pill for the lifetime of the
// bubble (dismissing the bubble if the pill is clicked), and holds
// `keep_visible` until the bubble closes so an overflowed avatar button stays
// visible. `result_callback` is invoked once when the user acts on or closes
// the bubble. `on_close` is passed as the synchronous widget close callback.
// Implemented in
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
