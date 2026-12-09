// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_sessions/session_data_type_controller.h"

#include <utility>

namespace sync_sessions {

// LINT.IfChange
SessionDataTypeController::SessionDataTypeController(
    syncer::SyncService* sync_service,
    PrefService* pref_service,
    std::unique_ptr<syncer::DataTypeControllerDelegate>
        delegate_for_full_sync_mode,
    std::unique_ptr<syncer::DataTypeControllerDelegate>
        delegate_for_transport_mode)
    : DataTypeController(syncer::SESSIONS,
                         std::move(delegate_for_full_sync_mode),
                         std::move(delegate_for_transport_mode)),
      helper_(syncer::SESSIONS,
              sync_service,
              pref_service,
              history::HistoryDataTypeControllerHelper::
                  AccountManagedStatusPolicy::kAllowAll) {}
// LINT.ThenChange(//components/sync_sessions/cross_device_tabs_service_impl.cc:SessionSyncPreconditions)

SessionDataTypeController::~SessionDataTypeController() = default;

// LINT.IfChange
syncer::DataTypeController::PreconditionState
SessionDataTypeController::GetPreconditionState(
    const PreconditionContext& context) const {
  DCHECK(CalledOnValidSequence());
  return helper_.GetPreconditionState(context);
}
// LINT.ThenChange(//components/sync_sessions/cross_device_tabs_service_impl.cc:SessionSyncPreconditions)

}  // namespace sync_sessions
