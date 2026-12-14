// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/tab_context_item_uploader.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/field_trial_params.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "base/uuid.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/tab_context_sync_service.h"
#include "components/sync_tab_context/upload_outcome.h"
#include "google_apis/gaia/gaia_id.h"

namespace actor {

namespace {

constexpr int kDefaultMaxPayloadBytes = 1024 * 1024;
constexpr base::TimeDelta kDefaultUploadTimeout = base::Seconds(10);

base::TimeDelta GetUploadTimeout() {
  const base::TimeDelta configured = kActorTabContextUploadTimeout.Get();
  return configured.is_positive() && !configured.is_inf()
             ? configured
             : kDefaultUploadTimeout;
}

}  // namespace

BASE_FEATURE(kActorTabContextUpload, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int,
                   kActorTabContextMaxPayloadBytes,
                   &kActorTabContextUpload,
                   kDefaultMaxPayloadBytes);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kActorTabContextUploadTimeout,
                   &kActorTabContextUpload,
                   kDefaultUploadTimeout);

class TabContextItemUploader::IdentityObserver final
    : public signin::IdentityManager::Observer {
 public:
  IdentityObserver(TabContextItemUploader& owner,
                   signin::IdentityManager* identity_manager)
      : owner_(owner) {
    observation_.Observe(identity_manager);
  }
  ~IdentityObserver() override = default;

  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) !=
        signin::PrimaryAccountChangeEvent::Type::kNone) {
      owner_->OnPrimaryAccountChanged();
    }
  }

  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    observation_.Reset();
    owner_->OnIdentityManagerShutdown();
  }

 private:
  const raw_ref<TabContextItemUploader> owner_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      observation_{this};
};

struct TabContextItemUploader::InFlightUpload {
  sync_tab_context::ContainerId container_id;
  std::string item_id;
  std::string obfuscated_gaia_id;
  uint64_t account_epoch = 0;
  UploadCallback callback;
  base::OneShotTimer timeout_timer;
};

TabContextItemUploader::Container::Container(
    sync_tab_context::ContainerId id,
    std::string obfuscated_gaia_id,
    uint64_t account_epoch,
    base::UnguessableToken uploader_token,
    bool is_ephemeral)
    : id_(std::move(id)),
      obfuscated_gaia_id_(std::move(obfuscated_gaia_id)),
      account_epoch_(account_epoch),
      uploader_token_(uploader_token),
      is_ephemeral_(is_ephemeral) {}

TabContextItemUploader::Container::Container(const Container&) = default;
TabContextItemUploader::Container& TabContextItemUploader::Container::operator=(
    const Container&) = default;
TabContextItemUploader::Container::Container(Container&&) noexcept = default;
TabContextItemUploader::Container& TabContextItemUploader::Container::operator=(
    Container&&) noexcept = default;
TabContextItemUploader::Container::~Container() = default;

TabContextItemUploader::TabContextItemUploader(
    sync_tab_context::TabContextSyncService* tab_context_sync_service,
    signin::IdentityManager* identity_manager)
    : tab_context_sync_service_(tab_context_sync_service),
      identity_manager_(identity_manager) {
  if (identity_manager_) {
    identity_observer_ =
        std::make_unique<IdentityObserver>(*this, identity_manager_);
  }
}

TabContextItemUploader::~TabContextItemUploader() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
bool TabContextItemUploader::IsFeatureEnabled() {
  return base::FeatureList::IsEnabled(syncer::kSyncEncryptedTabContext) &&
         base::FeatureList::IsEnabled(kActorTabContextUpload);
}

// static
size_t TabContextItemUploader::GetMaxPayloadBytes() {
  const int configured = kActorTabContextMaxPayloadBytes.Get();
  return static_cast<size_t>(configured > 0 ? configured
                                            : kDefaultMaxPayloadBytes);
}

bool TabContextItemUploader::CanUpload() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return IsAvailable() && !GetPrimaryObfuscatedGaiaId().empty();
}

base::expected<TabContextItemUploader::Container, TabContextUploadError>
TabContextItemUploader::CreateContainer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsAvailable()) {
    return base::unexpected(TabContextUploadError::kUnavailable);
  }
  const std::string obfuscated_gaia_id = GetPrimaryObfuscatedGaiaId();
  if (obfuscated_gaia_id.empty()) {
    return base::unexpected(TabContextUploadError::kUnavailable);
  }

  // TODO(b/594878715): Replace this two-call fallback heuristic once
  // `TabContextSyncService` exposes container ephemeral status / actual
  // ephemeral key expiration directly.
  bool is_ephemeral = false;
  std::optional<sync_tab_context::ContainerId> container_id =
      tab_context_sync_service_->CreateContainer();
  if (!container_id.has_value()) {
    is_ephemeral = true;
    container_id = tab_context_sync_service_
                       ->CreateContainerPossiblyUnencryptedEphemeral();
  }
  if (!container_id.has_value() || !container_id->value().is_valid()) {
    return base::unexpected(TabContextUploadError::kContainerCreationFailed);
  }
  return Container(std::move(*container_id), obfuscated_gaia_id, account_epoch_,
                   uploader_token_, is_ephemeral);
}

void TabContextItemUploader::Upload(const Container& container,
                                    std::string payload,
                                    UploadCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(container.id_.value().is_valid());
  CHECK(!container.obfuscated_gaia_id_.empty());
  CHECK_EQ(container.uploader_token_, uploader_token_);
  CHECK(callback);

  if (!IsAvailable()) {
    PostResult(std::move(callback),
               base::unexpected(TabContextUploadError::kUnavailable));
    return;
  }

  if (!IsAccountUnchanged(container.obfuscated_gaia_id_,
                          container.account_epoch_)) {
    PostResult(std::move(callback),
               base::unexpected(TabContextUploadError::kAccountChanged));
    return;
  }

  if (payload.empty()) {
    PostResult(std::move(callback),
               base::unexpected(TabContextUploadError::kEmptyPayload));
    return;
  }

  if (payload.size() > GetMaxPayloadBytes()) {
    PostResult(std::move(callback),
               base::unexpected(TabContextUploadError::kPayloadTooLarge));
    return;
  }

  const uint64_t upload_id = next_upload_id_++;
  const std::string item_id =
      base::Uuid::GenerateRandomV4().AsLowercaseString();

  auto upload = std::make_unique<InFlightUpload>();
  upload->container_id = container.id_;
  upload->item_id = item_id;
  upload->obfuscated_gaia_id = container.obfuscated_gaia_id_;
  upload->account_epoch = container.account_epoch_;
  upload->callback = std::move(callback);
  upload->timeout_timer.Start(
      FROM_HERE, GetUploadTimeout(),
      base::BindOnce(&TabContextItemUploader::OnUploadTimedOut,
                     weak_ptr_factory_.GetWeakPtr(), upload_id));

  in_flight_uploads_.emplace(upload_id, std::move(upload));

  tab_context_sync_service_->UploadPageContext(
      container.id_, item_id, std::move(payload),
      base::BindOnce(&TabContextItemUploader::OnUploadComplete,
                     weak_ptr_factory_.GetWeakPtr(), upload_id));
}

bool TabContextItemUploader::IsAvailable() const {
  return tab_context_sync_service_ && identity_manager_ && IsFeatureEnabled();
}

std::string TabContextItemUploader::GetPrimaryObfuscatedGaiaId() const {
  if (!identity_manager_) {
    return std::string();
  }
  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  return primary_account.gaia.ToString();
}

bool TabContextItemUploader::IsAccountUnchanged(
    std::string_view expected_obfuscated_gaia_id,
    uint64_t expected_account_epoch) const {
  // Check both `account_epoch_` (catches clearing and re-signing into the same
  // account) and the current primary Gaia ID (catches an account change if
  // another `IdentityManager::Observer`, such as Sync failing pending commits,
  // runs before `IdentityObserver` is notified).
  return account_epoch_ == expected_account_epoch &&
         GetPrimaryObfuscatedGaiaId() == expected_obfuscated_gaia_id;
}

void TabContextItemUploader::OnPrimaryAccountChanged() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++account_epoch_;
}

void TabContextItemUploader::OnIdentityManagerShutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  identity_manager_ = nullptr;
  ++account_epoch_;
}

void TabContextItemUploader::PostResult(
    UploadCallback callback,
    base::expected<proto::TabContextItemRef, TabContextUploadError> result,
    std::optional<uint64_t> expected_account_epoch) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&TabContextItemUploader::DeliverPostedResult,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback),
                     std::move(result), expected_account_epoch));
}

void TabContextItemUploader::DeliverPostedResult(
    UploadCallback callback,
    base::expected<proto::TabContextItemRef, TabContextUploadError> result,
    std::optional<uint64_t> expected_account_epoch) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (result.has_value()) {
    CHECK(expected_account_epoch.has_value());
    if (!IsAccountUnchanged(result->obfuscated_gaia_id(),
                            *expected_account_epoch)) {
      result = base::unexpected(TabContextUploadError::kAccountChanged);
    }
  }
  std::move(callback).Run(std::move(result));
}

void TabContextItemUploader::OnUploadComplete(
    uint64_t upload_id,
    sync_tab_context::UploadOutcome outcome) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = in_flight_uploads_.find(upload_id);
  if (it == in_flight_uploads_.end()) {
    return;
  }

  std::unique_ptr<InFlightUpload> upload = std::move(it->second);
  in_flight_uploads_.erase(it);
  upload->timeout_timer.Stop();

  base::expected<proto::TabContextItemRef, TabContextUploadError> result =
      base::unexpected(TabContextUploadError::kUploadFailed);
  if (!IsAccountUnchanged(upload->obfuscated_gaia_id, upload->account_epoch)) {
    result = base::unexpected(TabContextUploadError::kAccountChanged);
  } else if (outcome == sync_tab_context::UploadOutcome::kSucceeded) {
    proto::TabContextItemRef ref;
    ref.set_encryption_scheme(
        proto::TabContextItemRef::ENCRYPTION_SCHEME_TAB_CONTEXT);
    ref.set_container_id(upload->container_id.value().AsLowercaseString());
    ref.set_item_id(upload->item_id);
    ref.set_obfuscated_gaia_id(upload->obfuscated_gaia_id);
    result = std::move(ref);
  }

  PostResult(std::move(upload->callback), std::move(result),
             upload->account_epoch);
}

void TabContextItemUploader::OnUploadTimedOut(uint64_t upload_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = in_flight_uploads_.find(upload_id);
  if (it == in_flight_uploads_.end()) {
    return;
  }

  std::unique_ptr<InFlightUpload> upload = std::move(it->second);
  in_flight_uploads_.erase(it);
  const TabContextUploadError error =
      !IsAccountUnchanged(upload->obfuscated_gaia_id, upload->account_epoch)
          ? TabContextUploadError::kAccountChanged
          : TabContextUploadError::kTimedOut;
  std::move(upload->callback).Run(base::unexpected(error));
}

}  // namespace actor
