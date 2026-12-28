// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/send_tab_to_self/entry_point_display_reason.h"

#include "base/types/optional_ref.h"
#include "build/build_config.h"
#include "components/prefs/pref_service.h"
#include "components/send_tab_to_self/send_tab_to_self_entry.h"
#include "components/send_tab_to_self/send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_service_utils.h"
#include "url/gurl.h"

namespace send_tab_to_self {

namespace {

bool IsSigninPossible(syncer::SyncService* sync_service,
                      PrefService* pref_service) {
#if BUILDFLAG(IS_CHROMEOS)
  // In-browser sign-in is not supported on ChromeOS because accounts are
  // managed at the OS level. Sessions without a Gaia account (such as Managed
  // Guest Sessions and kiosk sessions) cannot sign in via a browser promo.
  return false;
#else
  const bool signin_allowed = pref_service->GetBoolean(prefs::kSigninAllowed);
  if (!signin_allowed) {
    return false;
  }

  const bool disabled_by_policy = sync_service->HasDisableReason(
      syncer::SyncService::DISABLE_REASON_ENTERPRISE_POLICY);
  if (disabled_by_policy || sync_service->IsLocalSyncEnabled()) {
    return false;
  }

  return true;
#endif  // BUILDFLAG(IS_CHROMEOS)
}

bool ShouldOfferReauth(syncer::SyncService* sync_service,
                       PrefService* pref_service) {
#if !BUILDFLAG(ENABLE_DICE_SUPPORT)
  return false;
#else
  return IsSigninPossible(sync_service, pref_service) &&
         sync_service->GetTransportState() ==
             syncer::SyncService::TransportState::PAUSED;
#endif
}

}  // namespace

namespace internal {

std::optional<EntryPointDisplayReason> GetEntryPointDisplayReason(
    base::optional_ref<const GURL> url_to_share,
    syncer::SyncService* sync_service,
    SendTabToSelfModel* send_tab_to_self_model,
    PrefService* pref_service) {
  if (url_to_share.has_value() &&
      !SendTabToSelfEntry::IsValidUrl(*url_to_share)) {
    return std::nullopt;
  }

  if (!send_tab_to_self_model || !sync_service) {
    // Send-tab-to-self can't work properly, don't show the entry point.
    return std::nullopt;
  }

  if (sync_service->GetAccountInfo().IsEmpty()) {
    return IsSigninPossible(sync_service, pref_service)
               ? std::make_optional(EntryPointDisplayReason::kOfferSignIn)
               : std::nullopt;
  }

  if (ShouldOfferReauth(sync_service, pref_service)) {
    return EntryPointDisplayReason::kOfferReauth;
  }

  if (syncer::HasUserActionableErrorBlockingSync(*sync_service)) {
    return std::nullopt;
  }

  if (!send_tab_to_self_model->IsReady()) {
    return std::nullopt;
  }

  if (!send_tab_to_self_model->HasValidTargetDevice()) {
    return EntryPointDisplayReason::kInformNoTargetDevice;
  }

  return EntryPointDisplayReason::kOfferFeature;
}

}  // namespace internal

}  // namespace send_tab_to_self
