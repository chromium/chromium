// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/colocation/colocation_proof_service.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/lazy_thread_pool_task_runner.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/time/clock.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "chrome/browser/browser_actuator/colocation/colocation_proof_keychain_store_mac.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/common/pref_names.h"
#include "components/browser_actuator/colocation/colocation_proof_builder.h"
#include "components/browser_actuator/colocation/colocation_time_source.h"
#include "components/network_time/network_time_tracker.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/local_device_info_provider.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"

namespace browser_actuator {
namespace {

constexpr base::TimeDelta kRefreshInterval = base::Hours(24);
constexpr base::TimeDelta kRetryInterval = base::Hours(1);

// One sequence for all `ColocationProofService` instances. Queued Keychain
// tasks outlive the service that posted them, so with a sequence per instance
// a reloaded profile's write or delete could run out of order with an older
// instance's write.
base::LazyThreadPoolSequencedTaskRunner g_keychain_task_runner =
    LAZY_THREAD_POOL_SEQUENCED_TASK_RUNNER_INITIALIZER(
        base::TaskTraits({base::MayBlock(), base::TaskPriority::BEST_EFFORT,
                          base::TaskShutdownBehavior::BLOCK_SHUTDOWN}));

base::span<const uint8_t> GetPublishedKeyset(
    const syncer::DeviceInfo& device_info) {
  const std::optional<syncer::DeviceInfo::BrowserActuatorInfo>& info =
      device_info.browser_actuator_info();
  if (!info.has_value()) {
    return {};
  }
  return info->colocation_serialized_tink_keyset;
}

bool WriteProof(const std::string& account,
                const std::string& serialized_proof) {
  return WriteColocationProofToKeychain(account,
                                        base::as_byte_span(serialized_proof));
}

bool DeleteProof(const std::string& account) {
  return DeleteColocationProofFromKeychain(account);
}

}  // namespace

class ColocationProofService::NetworkTimeObserverImpl
    : public network_time::NetworkTimeTracker::NetworkTimeObserver {
 public:
  NetworkTimeObserverImpl(network_time::NetworkTimeTracker* tracker,
                          ColocationProofService* service)
      : NetworkTimeObserver(tracker), service_(service) {}
  ~NetworkTimeObserverImpl() override = default;

  void OnNetworkTimeChanged(
      network_time::TimeTracker::TimeTrackerState state) override {
    // `NetworkTimeTracker` only notifies when network time is available.
    service_->OnNetworkTimeAvailable();
  }

  void OnNetworkTimeTrackerDestroyed(
      network_time::NetworkTimeTracker* tracker) override {
    NetworkTimeObserver::OnNetworkTimeTrackerDestroyed(tracker);
    service_->OnNetworkTimeTrackerDestroyed();
  }

 private:
  const raw_ptr<ColocationProofService> service_;
};

ColocationProofService::DeviceKeyState::DeviceKeyState(
    std::string guid,
    std::vector<uint8_t> public_keyset)
    : guid(std::move(guid)), public_keyset(std::move(public_keyset)) {}

ColocationProofService::DeviceKeyState::DeviceKeyState(const DeviceKeyState&) =
    default;

ColocationProofService::DeviceKeyState&
ColocationProofService::DeviceKeyState::operator=(const DeviceKeyState&) =
    default;

ColocationProofService::DeviceKeyState::DeviceKeyState(
    DeviceKeyState&&) noexcept = default;

ColocationProofService::DeviceKeyState&
ColocationProofService::DeviceKeyState::operator=(DeviceKeyState&&) noexcept =
    default;

ColocationProofService::DeviceKeyState::~DeviceKeyState() = default;

ColocationProofService::ColocationProofService(
    std::string keychain_account,
    base::FilePath profile_path,
    PrefService* profile_prefs,
    ProfileManager* profile_manager,
    signin::IdentityManager* identity_manager,
    syncer::DeviceInfoSyncService* device_info_sync_service,
    network_time::NetworkTimeTracker* network_time_tracker,
    std::unique_ptr<ColocationProofSigner> signer,
    const base::Clock* clock,
    const base::TickClock* tick_clock)
    : keychain_account_(std::move(keychain_account)),
      profile_path_(std::move(profile_path)),
      profile_prefs_(profile_prefs),
      identity_manager_(identity_manager),
      device_info_sync_service_(device_info_sync_service),
      network_time_tracker_(network_time_tracker),
      signer_(std::move(signer)),
      clock_(clock),
      refresh_timer_(clock, tick_clock) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!keychain_account_.empty());
  CHECK(profile_prefs_);
  CHECK(profile_manager);
  CHECK(identity_manager_);
  CHECK(device_info_sync_service_);
  CHECK(signer_);
  CHECK(clock_);
  CHECK(tick_clock);

  // `base::Unretained()` is safe: the registrar is a member, and `Shutdown()`
  // resets it.
  pref_change_registrar_.Init(profile_prefs_);
  pref_change_registrar_.Add(
      prefs::kForceEphemeralProfiles,
      base::BindRepeating(&ColocationProofService::StartWriteOrScheduleRetry,
                          base::Unretained(this)));
  profile_manager_observation_.Observe(profile_manager);
  profile_attributes_storage_observation_.Observe(
      &profile_manager->GetProfileAttributesStorage());

  identity_manager_observation_.Observe(identity_manager_);

  // The tracker is destroyed before profile services at shutdown. Observing it
  // lets `OnNetworkTimeTrackerDestroyed()` clear the pointer.
  if (network_time_tracker_) {
    network_time_observer_ =
        std::make_unique<NetworkTimeObserverImpl>(network_time_tracker_, this);
  }

  if (syncer::DeviceInfoTracker* tracker =
          device_info_sync_service_->GetDeviceInfoTracker()) {
    device_info_observation_.Observe(tracker);
  }

  syncer::LocalDeviceInfoProvider* local_provider =
      device_info_sync_service_->GetLocalDeviceInfoProvider();
  CHECK(local_provider);
  if (!identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    DeleteProofAndKey();
  } else if (EnsureEligibleOrDelete()) {
    if (local_provider->GetLocalDeviceInfo()) {
      StartWriteOrScheduleRetry();
    } else {
      EnsureLocalDeviceInfoSubscription();
    }
  }
}

ColocationProofService::~ColocationProofService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void ColocationProofService::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Leave any stored Keychain proof in place so it stays readable while Chrome
  // is closed.
  refresh_timer_.Stop();
  network_time_observer_.reset();
  network_time_tracker_ = nullptr;
  local_device_info_ready_subscription_ = {};
  pref_change_registrar_.Reset();
  profile_attributes_storage_observation_.Reset();
  profile_manager_observation_.Reset();
  identity_manager_observation_.Reset();
  profile_prefs_ = nullptr;
  identity_manager_ = nullptr;
  device_info_observation_.Reset();
  device_info_sync_service_ = nullptr;
  signing_state_.reset();
  writing_state_.reset();
  retry_keychain_delete_ = false;
  weak_ptr_factory_.InvalidateWeakPtrs();
  // The signer may hold pointers to other profile services, which shut down
  // before this service is destroyed.
  signer_.reset();
}

void ColocationProofService::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin)) {
    case signin::PrimaryAccountChangeEvent::Type::kSet:
      UpdateProofForEligibility();
      break;
    case signin::PrimaryAccountChangeEvent::Type::kCleared:
      local_device_info_ready_subscription_ = {};
      RetireLocalDeviceInfoAndDeleteKey();
      break;
    case signin::PrimaryAccountChangeEvent::Type::kNone:
      break;
  }
}

void ColocationProofService::OnErrorStateOfRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info,
    const GoogleServiceAuthError& error,
    signin_metrics::SourceForRefreshTokenOperation token_operation_source) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!identity_manager_ ||
      account_info.account_id != identity_manager_->GetPrimaryAccountId(
                                     signin::ConsentLevel::kSignin)) {
    return;
  }
  UpdateProofForEligibility();
}

void ColocationProofService::OnRefreshTokensLoaded() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  UpdateProofForEligibility();
}

void ColocationProofService::UpdateProofForEligibility() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!EnsureEligibleOrDelete()) {
    return;
  }
  const syncer::DeviceInfo* local = GetUsableLocalDeviceInfo();
  if (!local) {
    return;
  }
  base::span<const uint8_t> published = GetPublishedKeyset(*local);
  if (!published.empty()) {
    const DeviceKeyState current(local->guid(), base::ToVector(published));
    const DeviceKeyState* target = GetTargetState();
    if (target && *target == current) {
      return;
    }
  }
  StartWriteOrScheduleRetry();
}

void ColocationProofService::OnDeviceInfoChange() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const syncer::DeviceInfo* local = GetLocalDeviceInfo();
  if (!local) {
    OnLocalDeviceInfoCleared();
    return;
  }
  if (!EnsureEligibleOrDelete()) {
    return;
  }
  if (local->guid().empty()) {
    HandleMissingLocalDeviceInfo();
    return;
  }
  if (local->guid() == retired_client_id_) {
    return;
  }
  retired_client_id_.clear();
  local_device_info_ready_subscription_ = {};
  base::span<const uint8_t> published = GetPublishedKeyset(*local);
  if (published.empty()) {
    retired_keyset_.clear();
    StartWriteOrScheduleRetry();
    return;
  }
  if (!retired_keyset_.empty() && published == base::span(retired_keyset_)) {
    return;
  }
  retired_keyset_.clear();
  const DeviceKeyState current(local->guid(), base::ToVector(published));
  const DeviceKeyState* target = GetTargetState();
  if (target && *target == current) {
    return;
  }
  StartWriteOrScheduleRetry();
}

void ColocationProofService::OnLocalDeviceInfoCleared() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  retired_client_id_.clear();
  if (!EnsureEligibleOrDelete()) {
    return;
  }
  HandleMissingLocalDeviceInfo();
  EnsureLocalDeviceInfoSubscription();
}

void ColocationProofService::HandleMissingLocalDeviceInfo() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // A pending sign was for device info that is gone. Drop it so the next
  // change is not compared against it.
  if (signing_state_) {
    ++sign_generation_;
    signing_state_.reset();
    // The dropped sign would have re-armed the timer.
    ScheduleRefresh(kRetryInterval);
  }
}

void ColocationProofService::OnProfileIsOmittedChanged(
    const base::FilePath& profile_path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (profile_path == profile_path_) {
    StartWriteOrScheduleRetry();
  }
}

void ColocationProofService::OnProfileManagerDestroying() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Shut down before `ProfileManager` tears down `ProfileAttributesStorage`,
  // so later events cannot write a proof for a still-omitted profile.
  Shutdown();
}

bool ColocationProofService::IsRefreshTimerRunningForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return refresh_timer_.IsRunning();
}

void ColocationProofService::PostKeychainTaskForTesting(
    base::OnceClosure task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  g_keychain_task_runner.Get()->PostTask(FROM_HERE, std::move(task));
}

void ColocationProofService::OnRefreshTimerFired() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  StartWriteOrScheduleRetry();
}

void ColocationProofService::ScheduleRefresh(base::TimeDelta delay) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  refresh_timer_.Start(
      FROM_HERE, clock_->Now() + delay,
      base::BindOnce(&ColocationProofService::OnRefreshTimerFired,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ColocationProofService::OnNetworkTimeAvailable() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!waiting_for_network_time_) {
    return;
  }
  StartWriteOrScheduleRetry();
}

void ColocationProofService::OnNetworkTimeTrackerDestroyed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  network_time_tracker_ = nullptr;
}

ColocationProofService::ProofEligibility
ColocationProofService::GetProofEligibility() {
  if (IsProfileDirectoryMarkedForDeletion(profile_path_) ||
      !identity_manager_ ||
      !identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin) ||
      !profile_prefs_ ||
      profile_prefs_->GetBoolean(prefs::kForceEphemeralProfiles)) {
    return ProofEligibility::kIneligible;
  }
  ProfileAttributesStorage* storage =
      profile_attributes_storage_observation_.GetSource();
  if (!storage) {
    return ProofEligibility::kIneligible;
  }
  // A profile created from the profile picker stays omitted until its setup
  // finishes.
  const ProfileAttributesEntry* entry =
      storage->GetProfileAttributesWithPath(profile_path_);
  if (entry && entry->IsOmitted()) {
    return ProofEligibility::kIneligible;
  }
  if (!identity_manager_->AreRefreshTokensLoaded()) {
    return ProofEligibility::kPendingRefreshTokens;
  }
  const CoreAccountId primary_account_id =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  if (primary_account_id.empty() ||
      identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account_id)) {
    return ProofEligibility::kIneligible;
  }
  return ProofEligibility::kAllowed;
}

bool ColocationProofService::EnsureEligibleOrDelete() {
  switch (GetProofEligibility()) {
    case ProofEligibility::kAllowed:
      return true;
    case ProofEligibility::kPendingRefreshTokens:
      // Wait for `OnRefreshTokensLoaded()` before writing or deleting.
      return false;
    case ProofEligibility::kIneligible:
      DeleteProofFromKeychain();
      return false;
  }
}

const syncer::DeviceInfo* ColocationProofService::GetLocalDeviceInfo() const {
  if (!device_info_sync_service_) {
    return nullptr;
  }
  const syncer::LocalDeviceInfoProvider* provider =
      device_info_sync_service_->GetLocalDeviceInfoProvider();
  return provider ? provider->GetLocalDeviceInfo() : nullptr;
}

const syncer::DeviceInfo* ColocationProofService::GetUsableLocalDeviceInfo() {
  const syncer::DeviceInfo* local = GetLocalDeviceInfo();
  if (!local) {
    retired_client_id_.clear();
    if (GetProofEligibility() == ProofEligibility::kAllowed) {
      EnsureLocalDeviceInfoSubscription();
    }
    return nullptr;
  }
  if (local->guid().empty() || local->guid() == retired_client_id_) {
    return nullptr;
  }
  retired_client_id_.clear();
  local_device_info_ready_subscription_ = {};
  return local;
}

const ColocationProofService::DeviceKeyState*
ColocationProofService::GetTargetState() const {
  if (signing_state_) {
    return &*signing_state_;
  }
  if (writing_state_) {
    return &*writing_state_;
  }
  return last_written_state_ ? &*last_written_state_ : nullptr;
}

void ColocationProofService::EnsureLocalDeviceInfoSubscription() {
  if (!device_info_sync_service_ || local_device_info_ready_subscription_) {
    return;
  }
  syncer::LocalDeviceInfoProvider* local_provider =
      device_info_sync_service_->GetLocalDeviceInfoProvider();
  if (local_provider && !local_provider->GetLocalDeviceInfo()) {
    local_device_info_ready_subscription_ =
        local_provider->RegisterOnInitializedCallback(
            base::BindRepeating(&ColocationProofService::OnLocalDeviceInfoReady,
                                weak_ptr_factory_.GetWeakPtr()));
  }
}

void ColocationProofService::CancelPendingSignAndRefresh() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++sign_generation_;
  signing_state_.reset();
  refresh_timer_.Stop();
}

void ColocationProofService::DeleteProofFromKeychain() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CancelPendingSignAndRefresh();
  writing_state_.reset();
  last_written_state_.reset();
  waiting_for_network_time_ = false;
  if (!may_have_keychain_proof_) {
    return;
  }
  may_have_keychain_proof_ = false;
  retry_keychain_delete_ = false;
  const uint64_t keychain_op_generation = ++keychain_op_generation_;
  last_delete_generation_ = keychain_op_generation;
  g_keychain_task_runner.Get()->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&DeleteProof, keychain_account_),
      base::BindOnce(&ColocationProofService::OnKeychainDeleteComplete,
                     weak_ptr_factory_.GetWeakPtr(), keychain_op_generation));
}

void ColocationProofService::DeleteProofAndKey() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DeleteProofFromKeychain();
  if (signer_) {
    signer_->DeleteKey();
  }
}

void ColocationProofService::RetireLocalDeviceInfoAndDeleteKey() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const syncer::DeviceInfo* local = GetLocalDeviceInfo();
  if (local && !local->guid().empty()) {
    retired_client_id_ = local->guid();
    base::span<const uint8_t> published = GetPublishedKeyset(*local);
    if (!published.empty()) {
      retired_keyset_ = base::ToVector(published);
    } else if (const DeviceKeyState* target = GetTargetState()) {
      retired_keyset_ = target->public_keyset;
    }
  } else {
    retired_client_id_.clear();
    if (const DeviceKeyState* target = GetTargetState()) {
      retired_keyset_ = target->public_keyset;
    }
  }
  DeleteProofAndKey();
  if (!GetLocalDeviceInfo()) {
    retired_client_id_.clear();
  }
}

void ColocationProofService::OnLocalDeviceInfoReady() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  local_device_info_ready_subscription_ = {};
  OnDeviceInfoChange();
}

bool ColocationProofService::StartWrite() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const syncer::DeviceInfo* local = GetUsableLocalDeviceInfo();
  if (!local) {
    return false;
  }
  base::span<const uint8_t> published_span = GetPublishedKeyset(*local);
  if (!retired_keyset_.empty() &&
      published_span == base::span(retired_keyset_)) {
    return false;
  }
  retired_keyset_.clear();
  if (published_span.empty()) {
    if (signing_state_) {
      ++sign_generation_;
      signing_state_.reset();
    }
    // `EnsureKeyPublished()` may synchronously notify `OnDeviceInfoChange()`,
    // which starts signing and may even finish signing synchronously before
    // returning. Any sign started during that re-entrant call advances
    // `sign_generation_`.
    const uint64_t generation_before_publish = sign_generation_;
    signer_->EnsureKeyPublished();
    return sign_generation_ != generation_before_publish;
  }

  std::string guid = local->guid();
  std::vector<uint8_t> published = base::ToVector(published_span);

  const ColocationProofTime proof_time =
      GetColocationProofTime(network_time_tracker_, clock_);
  const int64_t seconds = proof_time.time.ToTimeT();
  // Set before signing: network time can arrive while this write is pending.
  waiting_for_network_time_ = !proof_time.used_network_time;
  const std::array<uint8_t, kColocationProofPayloadSize> payload =
      ColocationProofPayload(seconds);

  const uint64_t sign_generation = ++sign_generation_;
  signing_state_.emplace(guid, published);

  signer_->Sign(payload,
                base::BindOnce(&ColocationProofService::OnPayloadSigned,
                               weak_ptr_factory_.GetWeakPtr(), sign_generation,
                               std::move(guid), std::move(published), seconds));
  return true;
}

void ColocationProofService::StartWriteOrScheduleRetry() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!EnsureEligibleOrDelete()) {
    return;
  }
  if (!StartWrite()) {
    // Invalidates any in-flight Keychain write from an earlier sign so its
    // reply does not replace this retry with a 24-hour refresh.
    ++sign_generation_;
    signing_state_.reset();
    if (retry_keychain_delete_) {
      DeleteProofFromKeychain();
      if (!GetLocalDeviceInfo()) {
        return;
      }
    }
    ScheduleRefresh(kRetryInterval);
  }
}

void ColocationProofService::OnPayloadSigned(
    uint64_t sign_generation,
    std::string guid,
    std::vector<uint8_t> published_at_start,
    int64_t seconds,
    std::optional<ColocationSignature> signature) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (sign_generation != sign_generation_) {
    return;
  }
  signing_state_.reset();
  if (!EnsureEligibleOrDelete()) {
    return;
  }

  if (!signature.has_value()) {
    if (retry_keychain_delete_) {
      DeleteProofFromKeychain();
    }
    ScheduleRefresh(kRetryInterval);
    return;
  }
  const syncer::DeviceInfo* local = GetLocalDeviceInfo();
  if (!local || local->guid() != guid ||
      signature->public_keyset != published_at_start ||
      GetPublishedKeyset(*local) != base::span(published_at_start)) {
    if (retry_keychain_delete_) {
      DeleteProofFromKeychain();
    }
    ScheduleRefresh(kRetryInterval);
    return;
  }

  std::string serialized_proof =
      SerializeColocationProofAsAny(signature->der_signature, seconds);
  may_have_keychain_proof_ = true;
  const uint64_t keychain_op_generation = ++keychain_op_generation_;
  writing_state_.emplace(guid, signature->public_keyset);

  g_keychain_task_runner.Get()->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&WriteProof, keychain_account_,
                     std::move(serialized_proof)),
      base::BindOnce(&ColocationProofService::OnKeychainWriteComplete,
                     weak_ptr_factory_.GetWeakPtr(), sign_generation,
                     keychain_op_generation,
                     DeviceKeyState(std::move(guid),
                                    std::move(signature->public_keyset))));
}

void ColocationProofService::OnKeychainWriteComplete(
    uint64_t sign_generation,
    uint64_t keychain_op_generation,
    DeviceKeyState written_state,
    bool wrote) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Writes and deletes run in order on one sequence and their replies arrive
  // in order, so a successful write newer than `last_delete_generation_` is
  // what the Keychain holds even when a newer write is still pending or fails.
  if (wrote && keychain_op_generation > last_delete_generation_) {
    last_written_state_ = std::move(written_state);
    retry_keychain_delete_ = false;
  }
  // Only the reply to the newest Keychain operation settles `writing_state_`.
  if (keychain_op_generation == keychain_op_generation_) {
    writing_state_.reset();
  }
  if (EnsureEligibleOrDelete() && sign_generation == sign_generation_) {
    // Only re-arm the timer if this write was not superseded or canceled.
    ScheduleRefresh(wrote ? kRefreshInterval : kRetryInterval);
  }
}

void ColocationProofService::OnKeychainDeleteComplete(
    uint64_t keychain_op_generation,
    bool deleted) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!deleted && keychain_op_generation == keychain_op_generation_) {
    may_have_keychain_proof_ = true;
    retry_keychain_delete_ = true;
    if (GetProofEligibility() != ProofEligibility::kAllowed ||
        (!signing_state_ && !refresh_timer_.IsRunning())) {
      ScheduleRefresh(kRetryInterval);
    }
  }
}

}  // namespace browser_actuator
