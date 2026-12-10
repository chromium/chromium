// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/time/default_clock.h"
#include "base/types/optional_ref.h"
#include "components/history/core/browser/history_service.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/send_tab_to_self_bridge.h"
#include "components/send_tab_to_self/send_tab_to_self_model.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/report_unrecoverable_error.h"
#include "components/sync/model/client_tag_based_data_type_processor.h"
#include "components/sync/model/data_type_store.h"
#include "components/sync/service/sync_service.h"
#include "components/sync_device_info/device_info_tracker.h"

namespace send_tab_to_self {

SendTabToSelfSyncService::SendTabToSelfSyncService() : pref_service_(nullptr) {}

SendTabToSelfSyncService::SendTabToSelfSyncService(
    version_info::Channel channel,
    syncer::OnceDataTypeStoreFactory create_store_callback,
    history::HistoryService* history_service,
    PrefService* pref_service,
    syncer::DeviceInfoTracker* device_info_tracker,
    sync_sessions::SessionSyncService* session_sync_service)
    : bridge_(std::make_unique<send_tab_to_self::SendTabToSelfBridge>(
          std::make_unique<syncer::ClientTagBasedDataTypeProcessor>(
              syncer::SEND_TAB_TO_SELF,
              base::BindRepeating(&syncer::ReportUnrecoverableError, channel)),
          base::DefaultClock::GetInstance(),
          std::move(create_store_callback),
          history_service,
          device_info_tracker,
          session_sync_service,
          pref_service)),
      pref_service_(pref_service) {
  model_observation_.Observe(bridge_.get());
}

SendTabToSelfSyncService::~SendTabToSelfSyncService() = default;

void SendTabToSelfSyncService::Shutdown() {
  model_observation_.Reset();
  bridge_.reset();
}

void SendTabToSelfSyncService::OnSyncServiceInitialized(
    syncer::SyncService* sync_service) {
  sync_service_ = sync_service;
  sync_service_observation_.Observe(sync_service);
}

std::optional<EntryPointDisplayReason>
SendTabToSelfSyncService::GetEntryPointDisplayReason(
    base::optional_ref<const GURL> url_to_share) {
  // `sync_service_` can be null in any of these cases. In all of them the
  // handling is correct because sync is not available (Yet? Anymore?).
  //   a) OnSyncServiceInitialized() didn't get called yet.
  //   b) OnSyncShutdown() already got called.
  //   c) This is a test that didn't fake the SyncService.
  //   d) Sync got disabled by command-line flag.
  // `bridge_` might be null for fake subclasses that invoked the default
  // constructor.
  return internal::GetEntryPointDisplayReason(url_to_share, sync_service_,
                                              bridge_.get(), pref_service_);
}

SendTabToSelfModel* SendTabToSelfSyncService::GetSendTabToSelfModel() {
  return bridge_.get();
}

base::WeakPtr<syncer::DataTypeControllerDelegate>
SendTabToSelfSyncService::GetControllerDelegate() {
  return bridge_->change_processor()->GetControllerDelegate();
}

void SendTabToSelfSyncService::OnSyncShutdown(syncer::SyncService*) {
  sync_service_observation_.Reset();
  sync_service_ = nullptr;
}

void SendTabToSelfSyncService::OnEntryAddedLocally(
    const SendTabToSelfEntry* entry) {
  if (sync_service_) {
    // Request immediate sync engine startup in case it is currently deferred
    // (e.g. on a cold start without tab creation, such as Android Direct
    // Share), so the outgoing entry can commit before the commit timeout.
    sync_service_->OnDataTypeRequestsSyncStartup(syncer::SEND_TAB_TO_SELF);
  }
}

}  // namespace send_tab_to_self
