// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webauth/virtual_authenticator.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/numerics/clamped_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/uuid.h"
#include "crypto/hash.h"
#include "device/fido/large_blob_compression.h"
#include "device/fido/public/features.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public/public_key_credential_rp_entity.h"
#include "device/fido/public/public_key_credential_user_entity.h"
#include "device/fido/virtual_ctap2_device.h"
#include "device/fido/virtual_fido_device.h"
#include "device/fido/virtual_u2f_device.h"

namespace content {

VirtualAuthenticator::Options::Options() = default;
VirtualAuthenticator::Options::~Options() = default;

VirtualAuthenticator::VirtualAuthenticator(const Options& options)
    : protocol_(options.protocol),
      ctap2_version_(options.ctap2_version),
      attachment_(options.attachment),
      has_resident_key_(options.has_resident_key),
      has_user_verification_(options.has_user_verification),
      has_large_blob_(options.has_large_blob),
      has_cred_blob_(options.has_cred_blob),
      has_min_pin_length_(options.has_min_pin_length),
      has_prf_(options.has_prf),
      has_hmac_secret_(options.has_hmac_secret),
      has_hmac_secret_mc_(options.has_hmac_secret_mc),
      has_cmtg_key_(options.has_cmtg_key),
      unique_id_(base::Uuid::GenerateRandomV4().AsLowercaseString()),
      state_(base::MakeRefCounted<device::VirtualFidoDevice::State>()) {
  CHECK_GE(options.maximum_credential_count_per_rp_and_user, 1u);
  state_->transport = options.transport;
  // If the authenticator has user verification, simulate having set it up
  // already.
  state_->fingerprints_enrolled = has_user_verification_;
  state_->default_backup_eligibility = options.default_backup_eligibility;
  state_->default_backup_state = options.default_backup_state;
  state_->maximum_credential_count_per_rp_and_user =
      options.maximum_credential_count_per_rp_and_user;
  observation_.Observe(state_.get());
  SetUserPresence(true);
}

VirtualAuthenticator::~VirtualAuthenticator() {
  for (Observer& observer : observers_) {
    observer.OnAuthenticatorWillBeDestroyed(this);
  }
}

std::vector<device::VirtualFidoDevice::Credential>
VirtualAuthenticator::GetRegistrations() {
  return state_->GetAllRegistrations();
}

device::VirtualFidoDevice::RegistrationData*
VirtualAuthenticator::FindRegistration(base::span<const uint8_t> key_handle) {
  return state_->FindRegistration(key_handle);
}

bool VirtualAuthenticator::AddRegistration(
    std::vector<uint8_t> key_handle,
    const std::string& rp_id,
    base::span<const uint8_t> private_key,
    std::optional<uint32_t> counter) {
  std::optional<std::unique_ptr<device::VirtualFidoDevice::PrivateKey>>
      fido_private_key =
          device::VirtualFidoDevice::PrivateKey::FromPKCS8(private_key);
  if (!fido_private_key) {
    return false;
  }

  device::VirtualFidoDevice::RegistrationData registration(
      std::move(*fido_private_key), crypto::hash::Sha256(rp_id), counter);
  registration.rp = device::PublicKeyCredentialRpEntity(rp_id);
  return state_->InjectRegistration(key_handle, std::move(registration));
}

bool VirtualAuthenticator::AddResidentRegistration(
    std::vector<uint8_t> key_handle,
    std::string rp_id,
    base::span<const uint8_t> private_key,
    std::optional<uint32_t> counter,
    std::vector<uint8_t> user_handle,
    std::optional<std::string> user_name,
    std::optional<std::string> user_display_name) {
  std::optional<std::unique_ptr<device::VirtualFidoDevice::PrivateKey>>
      fido_private_key =
          device::VirtualFidoDevice::PrivateKey::FromPKCS8(private_key);
  if (!fido_private_key) {
    return false;
  }

  return state_->InjectResidentKey(
      std::move(key_handle),
      device::PublicKeyCredentialRpEntity(std::move(rp_id)),
      device::PublicKeyCredentialUserEntity(std::move(user_handle),
                                            std::move(user_name),
                                            std::move(user_display_name)),
      counter, std::move(*fido_private_key));
}

void VirtualAuthenticator::ClearRegistrations() {
  std::vector<std::vector<uint8_t>> erased_ids;
  for (const auto& [cred_id, registration] : state_->GetAllRegistrations()) {
    erased_ids.push_back(base::ToVector(cred_id));
  }
  state_->ClearRegistrations();
  for (const auto& cred_id : erased_ids) {
    state_->NotifyCredentialDeleted(cred_id);
  }
}

bool VirtualAuthenticator::RemoveRegistration(
    const std::vector<uint8_t>& key_handle) {
  bool removed = state_->EraseRegistration(key_handle);
  if (removed) {
    state_->NotifyCredentialDeleted(key_handle);
  }
  return removed;
}

void VirtualAuthenticator::SignalUnknownCredential(
    std::string_view relying_party_id,
    base::span<const uint8_t> credential_id) {
  if (auto it = state_->non_resident_registrations.find(credential_id);
      it != state_->non_resident_registrations.end() && it->second.rp &&
      it->second.rp->id == relying_party_id) {
    std::vector<uint8_t> erased_id = it->first;
    state_->non_resident_registrations.erase(it);
    state_->NotifyCredentialDeleted(erased_id);
    return;
  }

  for (auto it = state_->resident_registrations.begin();
       it != state_->resident_registrations.end(); ++it) {
    auto& entries = it->second;
    if (entries.empty()) {
      continue;
    }
    const auto& [most_recent_id, most_recent_data] = entries.back();
    if (most_recent_data.rp && most_recent_data.rp->id == relying_party_id &&
        std::ranges::equal(most_recent_id, credential_id)) {
      std::vector<std::vector<uint8_t>> erased_ids;
      erased_ids.reserve(entries.size());
      for (auto& [id, data] : entries) {
        erased_ids.push_back(std::move(id));
      }
      state_->resident_registrations.erase(it);
      for (const auto& id : erased_ids) {
        state_->NotifyCredentialDeleted(id);
      }
      return;
    }
  }
}

void VirtualAuthenticator::SignalAllAcceptedCredentials(
    std::string_view relying_party_id,
    base::span<const uint8_t> user_id,
    base::span<const std::vector<uint8_t>> all_accepted_credential_ids) {
  auto is_accepted = [&](base::span<const uint8_t> cred_id) {
    return std::ranges::any_of(
        all_accepted_credential_ids,
        [cred_id](const std::vector<uint8_t>& accepted_id) {
          return std::ranges::equal(accepted_id, cred_id);
        });
  };

  std::vector<std::vector<uint8_t>> erased_ids;
  for (auto it = state_->non_resident_registrations.begin();
       it != state_->non_resident_registrations.end();) {
    const auto& [cred_id, registration] = *it;
    if (registration.user && registration.rp &&
        registration.rp->id == relying_party_id &&
        std::ranges::equal(registration.user->id, user_id) &&
        !is_accepted(cred_id)) {
      erased_ids.push_back(cred_id);
      it = state_->non_resident_registrations.erase(it);
    } else {
      ++it;
    }
  }

  if (auto it = state_->resident_registrations.find(
          {crypto::hash::Sha256(relying_party_id), base::ToVector(user_id)});
      it != state_->resident_registrations.end()) {
    auto& entries = it->second;
    std::optional<size_t> matched_index;
    for (size_t i = entries.size(); i > 0; --i) {
      if (is_accepted(entries[i - 1].first)) {
        matched_index = i - 1;
        break;
      }
    }
    if (matched_index.has_value()) {
      for (size_t i = 0; i < entries.size(); ++i) {
        if (i != *matched_index) {
          erased_ids.push_back(std::move(entries[i].first));
        }
      }
      device::VirtualFidoDevice::State::ResidentCredentialEntry matched =
          std::move(entries[*matched_index]);
      entries.clear();
      entries.push_back(std::move(matched));
    } else {
      for (auto& [cred_id, registration] : entries) {
        erased_ids.push_back(std::move(cred_id));
      }
      state_->resident_registrations.erase(it);
    }
  }

  for (const auto& id : erased_ids) {
    state_->NotifyCredentialDeleted(id);
  }
}

void VirtualAuthenticator::UpdateUserDetails(std::string_view relying_party_id,
                                             base::span<const uint8_t> user_id,
                                             std::string_view name,
                                             std::string_view display_name) {
  for (auto& [cred_id, registration] : state_->GetAllRegistrations()) {
    if (registration->user && registration->rp &&
        registration->rp->id == relying_party_id &&
        registration->user->id == user_id) {
      registration->user->name = name;
      registration->user->display_name = display_name;
      state_->NotifyCredentialUpdated(std::make_pair(cred_id, registration));
    }
  }
}

void VirtualAuthenticator::SetUserPresence(bool is_user_present) {
  is_user_present_ = is_user_present;
  state_->simulate_press_callback = base::BindRepeating(
      [](bool is_user_present, device::VirtualFidoDevice* device) {
        return is_user_present;
      },
      is_user_present);
}

void VirtualAuthenticator::SetSignatureCounter(
    base::span<const uint8_t> key_handle,
    std::optional<uint32_t> counter) {
  if (device::VirtualFidoDevice::RegistrationData* registration =
          state_->FindRegistration(key_handle)) {
    registration->counter = counter;
  }
}

std::unique_ptr<device::VirtualFidoDevice>
VirtualAuthenticator::ConstructDevice() {
  switch (protocol_) {
    case device::ProtocolVersion::kU2f:
      return std::make_unique<device::VirtualU2fDevice>(state_);
    case device::ProtocolVersion::kCtap2: {
      device::VirtualCtap2Device::Config config;
      switch (ctap2_version_) {
        case device::Ctap2Version::kCtap2_0:
          config.ctap2_versions = {std::begin(device::kCtap2Versions2_0),
                                   std::end(device::kCtap2Versions2_0)};
          break;
        case device::Ctap2Version::kCtap2_1:
          config.ctap2_versions = {std::begin(device::kCtap2Versions2_1),
                                   std::end(device::kCtap2Versions2_1)};
          break;
        case device::Ctap2Version::kCtap2_2:
          config.ctap2_versions = {std::begin(device::kCtap2Versions2_2),
                                   std::end(device::kCtap2Versions2_2)};
          break;
      }
      config.resident_key_support = has_resident_key_;
      config.resident_credential_storage = std::max<uint32_t>(
          10,
          base::ClampMul(base::saturated_cast<uint32_t>(
                             state_->maximum_credential_count_per_rp_and_user),
                         3u));
      config.large_blob_support = has_large_blob_;
      config.cred_protect_support = config.cred_blob_support = has_cred_blob_;
      config.min_pin_length_extension_support = has_min_pin_length_;
      if (has_prf_) {
        config.prf_support = true;
        // This is required when `prf_support` is set.
        config.internal_account_chooser = true;
      }
      if (has_hmac_secret_) {
        config.hmac_secret_support = true;
      }
      if (has_hmac_secret_mc_) {
        config.hmac_secret_support = true;
        config.hmac_secret_mc_support = true;
      }

      if (
          // Writing a large blob requires obtaining a PinUvAuthToken with
          // permissions if the authenticator is protected by user verification.
          (has_large_blob_ && has_user_verification_) ||
          // prf, hmac-secret, and hmac-secret-mc support always requires PIN
          // support because the exchange is encrypted.
          has_prf_ || has_hmac_secret_ || has_hmac_secret_mc_) {
        config.pin_uv_auth_token_support = true;
      }
      config.internal_uv_support = has_user_verification_;
      config.cmtg_key_support = has_cmtg_key_;
      config.is_platform_authenticator =
          attachment_ == device::AuthenticatorAttachment::kPlatform;
      config.user_verification_succeeds = is_user_verified_;
      config.advertised_algorithms = {
          device::CoseAlgorithmIdentifier::kEdDSA,
          device::CoseAlgorithmIdentifier::kEs256,
          device::CoseAlgorithmIdentifier::kEs384,
          device::CoseAlgorithmIdentifier::kMlDsa44,
          device::CoseAlgorithmIdentifier::kMlDsa65,
          device::CoseAlgorithmIdentifier::kMlDsa87,
          device::CoseAlgorithmIdentifier::kRs256,
      };
      return std::make_unique<device::VirtualCtap2Device>(state_, config);
    }
    default:
      NOTREACHED();
  }
}

void VirtualAuthenticator::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void VirtualAuthenticator::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

bool VirtualAuthenticator::HasObserversForTest() {
  return !observers_.empty();
}

void VirtualAuthenticator::SetBackupEligibility(
    const std::vector<uint8_t>& key_handle,
    bool backup_eligibility) {
  state_->FindRegistration(key_handle)->backup_eligible = backup_eligibility;
}

void VirtualAuthenticator::SetBackupState(
    const std::vector<uint8_t>& key_handle,
    bool backup_state) {
  state_->FindRegistration(key_handle)->backup_state = backup_state;
}

void VirtualAuthenticator::GetLargeBlob(const std::vector<uint8_t>& key_handle,
                                        GetLargeBlobCallback callback) {
  device::VirtualFidoDevice::RegistrationData* registration =
      state_->FindRegistration(key_handle);
  if (!registration) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  std::optional<device::LargeBlob> blob = state_->GetLargeBlob(*registration);
  if (!blob || blob->original_size > device::kMaxLargeBlobReadSize) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  if (base::FeatureList::IsEnabled(device::kWebAuthnLargeBlobRustCompression)) {
    std::move(callback).Run(device::InflateLargeBlobSync(*blob));
    return;
  }
  device::InflateLargeBlobWithDataDecoder(*blob, data_decoder_,
                                          std::move(callback));
}

void VirtualAuthenticator::SetLargeBlob(const std::vector<uint8_t>& key_handle,
                                        const std::vector<uint8_t>& blob,
                                        SetLargeBlobCallback callback) {
  if (base::FeatureList::IsEnabled(device::kWebAuthnLargeBlobRustCompression)) {
    OnLargeBlobCompressed(key_handle, blob.size(), std::move(callback),
                          device::DeflateLargeBlobSync(blob));
    return;
  }
  device::DeflateLargeBlobWithDataDecoder(
      blob, data_decoder_,
      base::BindOnce(&VirtualAuthenticator::OnLargeBlobCompressed,
                     weak_factory_.GetWeakPtr(), key_handle, blob.size(),
                     std::move(callback)));
}

void VirtualAuthenticator::OnCredentialCreated(
    const device::VirtualFidoDevice::Credential& credential) {
  for (Observer& observer : observers_) {
    observer.OnCredentialCreated(this, credential);
  }
}

void VirtualAuthenticator::OnCredentialDeleted(
    base::span<const uint8_t> credential_id) {
  for (Observer& observer : observers_) {
    observer.OnCredentialDeleted(this, credential_id);
  }
}

void VirtualAuthenticator::OnCredentialUpdated(
    const device::VirtualFidoDevice::Credential& credential) {
  for (Observer& observer : observers_) {
    observer.OnCredentialUpdated(this, credential);
  }
}

void VirtualAuthenticator::OnAssertion(
    const device::VirtualFidoDevice::Credential& credential) {
  for (Observer& observer : observers_) {
    observer.OnAssertion(this, credential);
  }
}

void VirtualAuthenticator::OnLargeBlobCompressed(
    base::span<const uint8_t> key_handle,
    uint64_t original_size,
    SetLargeBlobCallback callback,
    std::optional<std::vector<uint8_t>> result) {
  device::VirtualFidoDevice::RegistrationData* registration =
      state_->FindRegistration(key_handle);
  if (!registration) {
    std::move(callback).Run(false);
    return;
  }
  if (result.has_value()) {
    state_->InjectLargeBlob(
        registration, device::LargeBlob(*std::move(result), original_size));
    std::move(callback).Run(true);
  } else {
    std::move(callback).Run(false);
  }
}

bool VirtualAuthenticator::AddCmtgKey(
    base::span<const uint8_t> key_handle,
    std::unique_ptr<device::VirtualFidoDevice::PrivateKey> cmtg_key) {
  device::VirtualFidoDevice::RegistrationData* registration =
      state_->FindRegistration(key_handle);
  if (!registration) {
    return false;
  }
  if (!cmtg_key) {
    return false;
  }
  registration->cmtg_keys.push_back(std::move(cmtg_key));
  return true;
}

bool VirtualAuthenticator::SetSelectedCmtgKeyIndex(
    base::span<const uint8_t> key_handle,
    size_t index) {
  device::VirtualFidoDevice::RegistrationData* registration =
      state_->FindRegistration(key_handle);
  if (!registration) {
    return false;
  }
  registration->selected_cmtg_key_index = index;
  return true;
}

bool VirtualAuthenticator::SetGenerateCmtgKeyOnNextOperation(
    base::span<const uint8_t> key_handle,
    bool generate) {
  device::VirtualFidoDevice::RegistrationData* registration =
      state_->FindRegistration(key_handle);
  if (!registration) {
    return false;
  }
  registration->generate_cmtg_key_on_next_operation = generate;
  return true;
}

}  // namespace content
