// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/password_manager/notification_cards/passkey_unlock_promo.h"

#include "base/feature_list.h"
#include "chrome/browser/ui/webui/password_manager/notification_card.h"
#include "chrome/browser/webauthn/passkey_unlock_manager.h"
#include "chrome/grit/generated_resources.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/sync/service/sync_service.h"
#include "device/fido/public/features.h"
#include "ui/base/l10n/l10n_util.h"

PasskeyUnlockPromo::PasskeyUnlockPromo(
    webauthn::PasskeyUnlockManager* passkey_unlock_manager,
    syncer::SyncService* sync_service)
    : passkey_unlock_manager_(passkey_unlock_manager),
      sync_service_(sync_service) {}

PasskeyUnlockPromo::~PasskeyUnlockPromo() = default;

std::string PasskeyUnlockPromo::GetCardID() const {
  return password_manager::kPasskeyUnlockPromoId;
}

password_manager::NotificationCardType
PasskeyUnlockPromo::GetNotificationCardType() const {
  return password_manager::NotificationCardType::kPasskeyUnlock;
}

bool PasskeyUnlockPromo::ShouldShowCard(
    const password_manager::NotificationCardPrefState& pref_state) const {
  if (base::FeatureList::IsEnabled(device::kPasskeyUnlockIdentityErrorUi)) {
    if (!sync_service_ ||
        sync_service_->GetUserActionableError() !=
            syncer::SyncService::UserActionableError::kPasskeysLocked) {
      return false;
    }
  } else if (!passkey_unlock_manager_ ||
             !passkey_unlock_manager_->ShouldDisplayErrorUi()) {
    return false;
  }

  // Check the feature before the dismissal state. Only users with the feature
  // enabled can dismiss the card, so checking the dismissal state first would
  // stop activating the field trial for them but not for the control group.
  if (!base::FeatureList::IsEnabled(
          password_manager::features::kPasskeyUnlockPromo)) {
    return false;
  }

  return !pref_state.was_dismissed;
}

std::u16string PasskeyUnlockPromo::GetTitle() const {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_UI_PASSKEYS_UNLOCK_PROMO_CARD_TITLE);
}

std::u16string PasskeyUnlockPromo::GetDescription() const {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_UI_PASSKEYS_UNLOCK_PROMO_CARD_DESCRIPTION);
}

std::u16string PasskeyUnlockPromo::GetActionButtonText() const {
  return l10n_util::GetStringUTF16(
      IDS_PASSWORD_MANAGER_UI_PASSKEYS_UNLOCK_PROMO_CARD_ACTION);
}
