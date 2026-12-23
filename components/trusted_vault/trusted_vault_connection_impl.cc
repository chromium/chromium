// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/trusted_vault_connection_impl.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/base64url.h"
#include "base/cancelable_callback.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/download_keys_response_handler.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/product_key_and_version.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/security_domain_service_client.h"
#include "components/trusted_vault/security_domain_service_client_impl.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_access_token_fetcher.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_crypto.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_request.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "google_apis/gaia/core_account_id.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "url/gurl.h"

namespace trusted_vault {

namespace {

TrustedVaultRequest::RecordFetchStatusCallback MakeFetchStatusCallback(
    std::optional<SecurityDomainId> security_domain_id,
    TrustedVaultURLFetchReasonForUMA reason) {
  return base::BindRepeating(&RecordTrustedVaultURLFetchResponse,
                             security_domain_id, reason);
}

// Returns security domain epoch if valid (>0) and nullopt otherwise.
std::optional<int> GetLastKeyVersionFromJoinSecurityDomainsResponse(
    const trusted_vault_pb::JoinSecurityDomainsResponse& response) {
  if (response.security_domain().current_epoch() > 0) {
    return response.security_domain().current_epoch();
  }
  return std::nullopt;
}

trusted_vault_pb::SharedMemberKey CreateSharedMemberKey(
    const TrustedVaultKeyAndVersion& trusted_vault_key_and_version,
    const SecureBoxPublicKey& public_key) {
  trusted_vault_pb::SharedMemberKey shared_member_key;
  shared_member_key.set_epoch(trusted_vault_key_and_version.version);

  const std::vector<uint8_t>& trusted_vault_key =
      trusted_vault_key_and_version.key;
  AssignBytesToProtoString(
      ComputeTrustedVaultWrappedKey(public_key, trusted_vault_key),
      shared_member_key.mutable_wrapped_key());
  AssignBytesToProtoString(ComputeMemberProof(public_key, trusted_vault_key),
                           shared_member_key.mutable_member_proof());
  return shared_member_key;
}

trusted_vault_pb::SharedMemberKey CreateSharedMemberKey(
    const MemberKeys& precomputed) {
  trusted_vault_pb::SharedMemberKey shared_member_key;
  shared_member_key.set_epoch(precomputed.version);

  AssignBytesToProtoString(precomputed.wrapped_key,
                           shared_member_key.mutable_wrapped_key());
  AssignBytesToProtoString(precomputed.proof,
                           shared_member_key.mutable_member_proof());
  return shared_member_key;
}

trusted_vault_pb::PhysicalDeviceMetadata::DeviceType
GetLocalPhysicalDeviceType() {
  // Note that some of the below are unreachable in practice as this code isn't
  // currently used or even built on all platforms.
#if BUILDFLAG(IS_CHROMEOS)
  return trusted_vault_pb::PhysicalDeviceMetadata::DEVICE_TYPE_CHROMEOS;
#elif BUILDFLAG(IS_LINUX)
  return trusted_vault_pb::PhysicalDeviceMetadata::DEVICE_TYPE_LINUX;
#elif BUILDFLAG(IS_ANDROID)
  return trusted_vault_pb::PhysicalDeviceMetadata::DEVICE_TYPE_ANDROID;
#elif BUILDFLAG(IS_IOS)
  return trusted_vault_pb::PhysicalDeviceMetadata::DEVICE_TYPE_IOS;
#elif BUILDFLAG(IS_MAC)
  return trusted_vault_pb::PhysicalDeviceMetadata::DEVICE_TYPE_MAC_OS;
#elif BUILDFLAG(IS_WIN)
  return trusted_vault_pb::PhysicalDeviceMetadata::DEVICE_TYPE_WINDOWS;
#elif BUILDFLAG(IS_FUCHSIA)
  // Not used in Fuchsia.
  return trusted_vault_pb::PhysicalDeviceMetadata::DEVICE_TYPE_UNKNOWN;
#else
#error Please handle your new device OS here.
#endif
}

const trusted_vault_pb::SecurityDomainMember::SecurityDomainMembership*
FindMembership(const trusted_vault_pb::SecurityDomainMember& member,
               std::string_view security_domain_path) {
  auto it = std::ranges::find_if(
      member.memberships(), [&security_domain_path](const auto& membership) {
        return membership.security_domain() == security_domain_path;
      });
  return it != member.memberships().end() ? &*it : nullptr;
}

const trusted_vault_pb::SharedMemberKey* FindKeyWithHighestEpoch(
    const google::protobuf::RepeatedPtrField<trusted_vault_pb::SharedMemberKey>&
        keys) {
  if (keys.empty()) {
    return nullptr;
  }
  return &*std::ranges::max_element(keys, {},
                                    &trusted_vault_pb::SharedMemberKey::epoch);
}

std::string GetSecurityDomainMemberName(const SecureBoxPublicKey& public_key) {
  return base::StrCat(
      {kSecurityDomainMemberNamePrefix,
       base::Base64UrlEncode(public_key.ExportToBytes(),
                             base::Base64UrlEncodePolicy::OMIT_PADDING)});
}

trusted_vault_pb::SecurityDomainMember CreateSecurityDomainMember(
    const SecureBoxPublicKey& public_key,
    AuthenticationFactorTypeAndRegistrationParams
        authentication_factor_type_and_registration_params) {
  trusted_vault_pb::SecurityDomainMember member;
  member.set_name(GetSecurityDomainMemberName(public_key));
  AssignBytesToProtoString(public_key.ExportToBytes(),
                           member.mutable_public_key());

  std::visit(
      absl::Overload{
          [&member](const LocalPhysicalDevice&) {
            member.set_member_type(trusted_vault_pb::SecurityDomainMember::
                                       MEMBER_TYPE_PHYSICAL_DEVICE);
            auto* member_metadata = member.mutable_member_metadata();
            auto* physical_device_metadata =
                member_metadata->mutable_physical_device_metadata();
            physical_device_metadata->set_device_type(
                GetLocalPhysicalDeviceType());
          },
          [&member](const LockScreenKnowledgeFactor&) {
            member.set_member_type(trusted_vault_pb::SecurityDomainMember::
                                       MEMBER_TYPE_LOCKSCREEN_KNOWLEDGE_FACTOR);
          },
          [&member](const UnspecifiedAuthenticationFactorType&) {
            member.set_member_type(trusted_vault_pb::SecurityDomainMember::
                                       MEMBER_TYPE_UNSPECIFIED);
            // The type hint field is in the request protobuf, not the
            // security domain member, and so is set in
            // `CreateJoinSecurityDomainsRequest`.
          },
          [&member](const GpmPinMetadata& gpm_pin_metadata) {
            member.set_member_type(trusted_vault_pb::SecurityDomainMember::
                                       MEMBER_TYPE_GOOGLE_PASSWORD_MANAGER_PIN);
            auto* member_metadata = member.mutable_member_metadata();
            auto* pin_metadata =
                member_metadata->mutable_google_password_manager_pin_metadata();
            pin_metadata->set_encrypted_pin_hash(
                gpm_pin_metadata.usable_pin_metadata->wrapped_pin);
          },
          [&member](const ICloudKeychain&) {
            member.set_member_type(trusted_vault_pb::SecurityDomainMember::
                                       MEMBER_TYPE_ICLOUD_KEYCHAIN);
          },
          [&member](const GaiaPassword&) {
            member.set_member_type(trusted_vault_pb::SecurityDomainMember::
                                       MEMBER_TYPE_GAIA_PASSWORD);
          }},
      authentication_factor_type_and_registration_params);
  return member;
}

void AddSharedMemberKeysFromSource(
    trusted_vault_pb::JoinSecurityDomainsRequest* request,
    const SecureBoxPublicKey& public_key,
    const MemberKeysSource& member_keys_source) {
  std::visit(
      absl::Overload{
          [request, &public_key](
              const std::vector<TrustedVaultKeyAndVersion>& key_and_versions) {
            for (const TrustedVaultKeyAndVersion&
                     trusted_vault_key_and_version : key_and_versions) {
              *request->add_shared_member_key() = CreateSharedMemberKey(
                  trusted_vault_key_and_version, public_key);
            }
          },
          [request](const MemberKeys& precomputed) {
            *request->add_shared_member_key() =
                CreateSharedMemberKey(precomputed);
          }},
      member_keys_source);
}

trusted_vault_pb::JoinSecurityDomainsRequest CreateJoinSecurityDomainsRequest(
    SecurityDomainId security_domain,
    const MemberKeysSource& member_keys_source,
    const SecureBoxPublicKey& public_key,
    AuthenticationFactorTypeAndRegistrationParams
        authentication_factor_type_and_registration_params) {
  trusted_vault_pb::JoinSecurityDomainsRequest request;
  request.mutable_security_domain()->set_name(
      GetSecurityDomainPath(security_domain));
  *request.mutable_security_domain_member() = CreateSecurityDomainMember(
      public_key, authentication_factor_type_and_registration_params);
  AddSharedMemberKeysFromSource(&request, public_key, member_keys_source);
  if (auto* unspecified_type = std::get_if<UnspecifiedAuthenticationFactorType>(
          &authentication_factor_type_and_registration_params)) {
    request.set_member_type_hint(unspecified_type->value());
  } else if (auto* gpm_pin_metadata = std::get_if<GpmPinMetadata>(
                 &authentication_factor_type_and_registration_params)) {
    if (gpm_pin_metadata->public_key) {
      request.set_current_public_key_to_replace(*gpm_pin_metadata->public_key);
    }
  }
  return request;
}

void RunRegisterAuthenticationFactorCallback(
    TrustedVaultConnection::RegisterAuthenticationFactorCallback callback,
    TrustedVaultRegistrationStatus status,
    int last_key_version) {
  std::move(callback).Run(status, last_key_version);
}

void ProcessJoinSecurityDomainsResponse(
    TrustedVaultConnectionImpl::JoinSecurityDomainsCallback callback,
    base::expected<SecurityDomainServiceClient::JoinSecurityDomainsResult,
                   TrustedVaultRequest::HttpStatus> result) {
  if (!result.has_value()) {
    switch (result.error()) {
      case TrustedVaultRequest::HttpStatus::kSuccess:
        NOTREACHED();
      case TrustedVaultRequest::HttpStatus::kNetworkError:
        std::move(callback).Run(TrustedVaultRegistrationStatus::kNetworkError,
                                /*last_key_version=*/0);
        return;
      case TrustedVaultRequest::HttpStatus::kOtherError:
      case TrustedVaultRequest::HttpStatus::kConflict:
        std::move(callback).Run(TrustedVaultRegistrationStatus::kOtherError,
                                /*last_key_version=*/0);
        return;
      case TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError:
        std::move(callback).Run(
            TrustedVaultRegistrationStatus::kTransientAccessTokenFetchError,
            /*last_key_version=*/0);
        return;
      case TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError:
        std::move(callback).Run(
            TrustedVaultRegistrationStatus::kPersistentAccessTokenFetchError,
            /*last_key_version=*/0);
        return;
      case TrustedVaultRequest::HttpStatus::
          kPrimaryAccountChangeAccessTokenFetchError:
        std::move(callback).Run(TrustedVaultRegistrationStatus::
                                    kPrimaryAccountChangeAccessTokenFetchError,
                                /*last_key_version=*/0);
        return;
      case TrustedVaultRequest::HttpStatus::kNotFound:
      case TrustedVaultRequest::HttpStatus::kBadRequest:
        // Local trusted vault keys are outdated.
        std::move(callback).Run(
            TrustedVaultRegistrationStatus::kLocalDataObsolete,
            /*last_key_version=*/0);
        return;
    }
    NOTREACHED();
  }

  std::optional<int> last_key_version =
      GetLastKeyVersionFromJoinSecurityDomainsResponse(result->response);
  if (!last_key_version.has_value()) {
    std::move(callback).Run(TrustedVaultRegistrationStatus::kOtherError,
                            /*last_key_version=*/0);
    return;
  }
  std::move(callback).Run(
      result->already_exists
          ? TrustedVaultRegistrationStatus::kAlreadyRegistered
          : TrustedVaultRegistrationStatus::kSuccess,
      *last_key_version);
}

base::Time ToTime(const trusted_vault_pb::Timestamp& proto) {
  return base::Time::UnixEpoch() + base::Seconds(proto.seconds()) +
         base::Nanoseconds(proto.nanos());
}

void ProcessDownloadKeysResponse(
    std::unique_ptr<DownloadKeysResponseHandler> response_handler,
    TrustedVaultConnection::DownloadNewKeysCallback callback,
    base::expected<trusted_vault_pb::SecurityDomainMember,
                   TrustedVaultRequest::HttpStatus> response) {
  DownloadKeysResponseHandler::ProcessedResponse processed_response =
      response_handler->ProcessResponse(response);
  std::move(callback).Run(processed_response.status,
                          processed_response.downloaded_keys,
                          processed_response.last_key_version);
}

void ProcessDownloadSecurityDomainStateResponse(
    TrustedVaultConnection::DownloadSecurityDomainStateCallback callback,
    base::expected<trusted_vault_pb::SecurityDomain,
                   TrustedVaultRequest::HttpStatus> security_domain) {
  // TODO(crbug.com/40178774): consider special handling for recoverability when
  // security domain doesn't exist.
  SecurityDomainState state;
  if (!security_domain.has_value()) {
    if (security_domain.error() == TrustedVaultRequest::HttpStatus::kNotFound) {
      // A non-existent security domain has not been enrolled.
      state.enrollment_status = TrustedVaultEnrollmentStatus::kNotEnrolled;
    }
    std::move(callback).Run(state);
    return;
  }
  if (!security_domain->has_security_domain_details()) {
    std::move(callback).Run(state);
    return;
  }

  const trusted_vault_pb::SecurityDomainDetails& domain_details =
      security_domain->security_domain_details();
  switch (domain_details.domain_status()) {
    case trusted_vault_pb::SecurityDomainDetails::DOMAIN_STATUS_EMPTY:
    case trusted_vault_pb::SecurityDomainDetails::DOMAIN_STATUS_PREENROLLED:
      state.enrollment_status = TrustedVaultEnrollmentStatus::kNotEnrolled;
      break;
    case trusted_vault_pb::SecurityDomainDetails::
        DOMAIN_STATUS_DEGRADED_RECOVERABILITY:
    case trusted_vault_pb::SecurityDomainDetails::
        DOMAIN_STATUS_FULL_RECOVERABILITY:
    case trusted_vault_pb::SecurityDomainDetails::DOMAIN_STATUS_IRRETRIEVABLE:
      state.enrollment_status = TrustedVaultEnrollmentStatus::kEnrolled;
      break;
    case trusted_vault_pb::SecurityDomainDetails::DOMAIN_STATUS_UNKNOWN:
    default:
      // Treat `DOMAIN_STATUS_UNKNOWN` and unrecognized future proto3 enum
      // values as errors rather than guessing enrollment state.
      state.enrollment_status = TrustedVaultEnrollmentStatus::kError;
      break;
  }

  if (domain_details.has_sync_details()) {
    state.recoverability_status =
        domain_details.sync_details().degraded_recoverability()
            ? TrustedVaultRecoverabilityStatus::kDegraded
            : TrustedVaultRecoverabilityStatus::kNotDegraded;
  }
  std::move(callback).Run(state);
}

class DownloadAuthenticationFactorsRegistrationStateRequest
    : public TrustedVaultConnection::Request {
 public:
  DownloadAuthenticationFactorsRegistrationStateRequest(
      const CoreAccountId& account_id,
      SecurityDomainId security_domain,
      std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
          recovery_factor_filter,
      bool force_strong_read,
      SecurityDomainServiceClient& security_domain_service_client,
      TrustedVaultConnection::
          DownloadAuthenticationFactorsRegistrationStateCallback callback,
      base::RepeatingClosure keep_alive_callback)
      : security_domain_(security_domain),
        callback_(std::move(callback)),
        keep_alive_callback_(std::move(keep_alive_callback)) {
    result_.state =
        DownloadAuthenticationFactorsRegistrationStateResult::State::kEmpty;
    // Unretained: this object owns `request_`. When `request_` is deleted, any
    // pending callback is canceled.
    request_ = security_domain_service_client.ListSecurityDomainMembers(
        account_id, security_domain_, std::move(recovery_factor_filter),
        force_strong_read, /*max_retry_duration=*/base::Seconds(0),
        MakeFetchStatusCallback(
            security_domain_,
            TrustedVaultURLFetchReasonForUMA::
                kDownloadAuthenticationFactorsRegistrationState),
        base::BindRepeating(
            &DownloadAuthenticationFactorsRegistrationStateRequest::
                OnPageReceived,
            base::Unretained(this)),
        base::BindOnce(
            &DownloadAuthenticationFactorsRegistrationStateRequest::OnCompleted,
            base::Unretained(this)));
  }

 private:
  bool OnPageReceived(
      const trusted_vault_pb::ListSecurityDomainMembersResponse& response) {
    const std::string security_domain_name =
        GetSecurityDomainPath(security_domain_);
    for (const auto& member : response.security_domain_members()) {
      const trusted_vault_pb::SecurityDomainMember::SecurityDomainMembership*
          membership = FindMembership(member, security_domain_name);
      if (!membership) {
        continue;
      }
      if (const trusted_vault_pb::SharedMemberKey* max_key =
              FindKeyWithHighestEpoch(membership->keys())) {
        if (max_key->epoch() != 0 &&
            (!result_.key_version.has_value() ||
             result_.key_version.value() < max_key->epoch())) {
          result_.key_version = max_key->epoch();
        }
      }

      if (member.has_member_metadata() &&
          member.member_metadata().usable_for_retrieval()) {
        result_.state = DownloadAuthenticationFactorsRegistrationStateResult::
            State::kRecoverable;
      } else if (result_.state ==
                 DownloadAuthenticationFactorsRegistrationStateResult::State::
                     kEmpty) {
        result_.state = DownloadAuthenticationFactorsRegistrationStateResult::
            State::kIrrecoverable;
      }

      if (member.member_type() == trusted_vault_pb::SecurityDomainMember::
                                      MEMBER_TYPE_GOOGLE_PASSWORD_MANAGER_PIN) {
        if (member.member_metadata()
                .has_google_password_manager_pin_metadata()) {
          const auto& pin_metadata =
              member.member_metadata().google_password_manager_pin_metadata();
          result_.gpm_pin_metadata = GpmPinMetadata(
              member.public_key(), UsableRecoveryPinMetadata(
                                       pin_metadata.encrypted_pin_hash(),
                                       ToTime(pin_metadata.expiration_time())));
        } else {
          result_.gpm_pin_metadata = GpmPinMetadata(
              member.public_key(), /*pin_metadata=*/std::nullopt);
        }
      } else if (member.member_type() ==
                 trusted_vault_pb::SecurityDomainMember::
                     MEMBER_TYPE_ICLOUD_KEYCHAIN) {
        std::unique_ptr<SecureBoxPublicKey> public_key =
            SecureBoxPublicKey::CreateByImport(
                ProtoStringToBytes(member.public_key()));
        if (!public_key) {
          continue;
        }
        CHECK(membership)
            << "iCloud member should have been tested for membership above";
        std::vector<MemberKeys> member_keys;
        std::ranges::transform(
            membership->keys(), std::back_inserter(member_keys),
            [](const auto& key) {
              return MemberKeys(key.epoch(),
                                ProtoStringToBytes(key.wrapped_key()),
                                ProtoStringToBytes(key.member_proof()));
            });
        result_.icloud_keys.emplace_back(std::move(public_key),
                                         std::move(member_keys));
      } else if (member.member_type() ==
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_LOCKSCREEN_KNOWLEDGE_FACTOR &&
                 member.member_metadata().has_lskf_metadata()) {
        const auto& metadata = member.member_metadata().lskf_metadata();
        result_.lskf_expiries.push_back(ToTime(metadata.expiration_time()));
      }
    }

    if (!response.next_page_token().empty() && keep_alive_callback_) {
      keep_alive_callback_.Run();
    }
    return true;
  }

  void OnCompleted(TrustedVaultRequest::HttpStatus http_status) {
    if (http_status != TrustedVaultRequest::HttpStatus::kSuccess) {
      result_.state =
          DownloadAuthenticationFactorsRegistrationStateResult::State::kError;
    }
    base::UmaHistogramEnumeration(
        base::StrCat(
            {"TrustedVault.DownloadAuthenticationFactorsRegistrationState.",
             GetSecurityDomainNameForUma(security_domain_)}),
        result_.state);
    std::move(callback_).Run(std::move(result_));
  }

  const SecurityDomainId security_domain_;
  TrustedVaultConnection::DownloadAuthenticationFactorsRegistrationStateCallback
      callback_;
  base::RepeatingClosure keep_alive_callback_;
  DownloadAuthenticationFactorsRegistrationStateResult result_;
  std::unique_ptr<TrustedVaultConnection::Request> request_;
};

TrustedVaultURLFetchReasonForUMA
GetURLFetchReasonForUMAForJoinSecurityDomainsRequest(
    AuthenticationFactorTypeAndRegistrationParams
        authentication_factor_type_and_registration_params) {
  return std::visit(
      absl::Overload{
          [](const LocalPhysicalDevice&) {
            return TrustedVaultURLFetchReasonForUMA::kRegisterDevice;
          },
          [](const LockScreenKnowledgeFactor&) {
            return TrustedVaultURLFetchReasonForUMA::
                kRegisterLockScreenKnowledgeFactor;
          },
          [](const UnspecifiedAuthenticationFactorType&) {
            return TrustedVaultURLFetchReasonForUMA::
                kRegisterUnspecifiedAuthenticationFactor;
          },
          [](const GpmPinMetadata&) {
            return TrustedVaultURLFetchReasonForUMA::kRegisterGpmPin;
          },
          [](const ICloudKeychain&) {
            return TrustedVaultURLFetchReasonForUMA::kRegisterICloudKeychain;
          },
          [](const GaiaPassword&) {
            return TrustedVaultURLFetchReasonForUMA::kRegisterGaiaPassword;
          }},
      authentication_factor_type_and_registration_params);
}

std::vector<TrustedVaultKeyAndVersion> ConstantKeySource() {
  return {{GetConstantTrustedVaultKey(),
           /*version=*/kUnknownConstantKeyVersion}};
}

void ProcessDownloadGaiaPasswordPublicKeyResponse(
    TrustedVaultConnection::DownloadGaiaPasswordPublicKeyCallback callback,
    base::expected<
        trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse,
        TrustedVaultRequest::HttpStatus> response) {
  if (!response.has_value()) {
    switch (response.error()) {
      case TrustedVaultRequest::HttpStatus::kSuccess:
        NOTREACHED();
      case TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError:
        std::move(callback).Run(TrustedVaultDownloadPasswordPublicKeyStatus::
                                    kTransientAccessTokenFetchError,
                                std::vector<uint8_t>());
        return;
      case TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError:
        std::move(callback).Run(TrustedVaultDownloadPasswordPublicKeyStatus::
                                    kPersistentAccessTokenFetchError,
                                std::vector<uint8_t>());
        return;
      case TrustedVaultRequest::HttpStatus::
          kPrimaryAccountChangeAccessTokenFetchError:
        std::move(callback).Run(TrustedVaultDownloadPasswordPublicKeyStatus::
                                    kPrimaryAccountChangeAccessTokenFetchError,
                                std::vector<uint8_t>());
        return;
      case TrustedVaultRequest::HttpStatus::kNetworkError:
        std::move(callback).Run(
            TrustedVaultDownloadPasswordPublicKeyStatus::kNetworkError,
            std::vector<uint8_t>());
        return;
      case TrustedVaultRequest::HttpStatus::kBadRequest:
      case TrustedVaultRequest::HttpStatus::kNotFound:
      case TrustedVaultRequest::HttpStatus::kConflict:
      case TrustedVaultRequest::HttpStatus::kOtherError:
        std::move(callback).Run(
            TrustedVaultDownloadPasswordPublicKeyStatus::kOtherError,
            std::vector<uint8_t>());
        return;
    }
    NOTREACHED();
  }

  const std::string& key_str =
      response->current_gaia_password_encryption_key_data().public_key();
  if (key_str.empty()) {
    std::move(callback).Run(
        TrustedVaultDownloadPasswordPublicKeyStatus::kNoPublicKey,
        std::vector<uint8_t>());
    return;
  }

  std::move(callback).Run(TrustedVaultDownloadPasswordPublicKeyStatus::kSuccess,
                          ProtoStringToBytes(key_str));
}

TrustedVaultDownloadProductKeysStatus HttpStatusToDownloadProductKeysStatus(
    TrustedVaultRequest::HttpStatus http_status) {
  switch (http_status) {
    case TrustedVaultRequest::HttpStatus::kSuccess:
      NOTREACHED();
    case TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError:
      return TrustedVaultDownloadProductKeysStatus::
          kTransientAccessTokenFetchError;
    case TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError:
      return TrustedVaultDownloadProductKeysStatus::
          kPersistentAccessTokenFetchError;
    case TrustedVaultRequest::HttpStatus::
        kPrimaryAccountChangeAccessTokenFetchError:
      return TrustedVaultDownloadProductKeysStatus::
          kPrimaryAccountChangeAccessTokenFetchError;
    case TrustedVaultRequest::HttpStatus::kNetworkError:
      return TrustedVaultDownloadProductKeysStatus::kNetworkError;
    case TrustedVaultRequest::HttpStatus::kBadRequest:
    case TrustedVaultRequest::HttpStatus::kNotFound:
    case TrustedVaultRequest::HttpStatus::kConflict:
    case TrustedVaultRequest::HttpStatus::kOtherError:
      return TrustedVaultDownloadProductKeysStatus::kOtherError;
  }
  NOTREACHED();
}

TrustedVaultUploadProductKeyStatus HttpStatusToUploadProductKeyStatus(
    TrustedVaultRequest::HttpStatus http_status) {
  switch (http_status) {
    case TrustedVaultRequest::HttpStatus::kSuccess:
      NOTREACHED();
    case TrustedVaultRequest::HttpStatus::kBadRequest:
      return TrustedVaultUploadProductKeyStatus::kPreconditionFailed;
    case TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError:
      return TrustedVaultUploadProductKeyStatus::
          kTransientAccessTokenFetchError;
    case TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError:
      return TrustedVaultUploadProductKeyStatus::
          kPersistentAccessTokenFetchError;
    case TrustedVaultRequest::HttpStatus::
        kPrimaryAccountChangeAccessTokenFetchError:
      return TrustedVaultUploadProductKeyStatus::
          kPrimaryAccountChangeAccessTokenFetchError;
    case TrustedVaultRequest::HttpStatus::kNetworkError:
      return TrustedVaultUploadProductKeyStatus::kNetworkError;
    case TrustedVaultRequest::HttpStatus::kNotFound:
    case TrustedVaultRequest::HttpStatus::kConflict:
    case TrustedVaultRequest::HttpStatus::kOtherError:
      return TrustedVaultUploadProductKeyStatus::kOtherError;
  }
  NOTREACHED();
}

void ProcessDownloadProductKeysResponse(
    const std::string& product_name,
    const std::vector<TrustedVaultKeyAndVersion>& domain_keys,
    TrustedVaultConnection::DownloadProductKeysCallback callback,
    base::expected<trusted_vault_pb::ListProductKeysResponse,
                   TrustedVaultRequest::HttpStatus> response) {
  if (!response.has_value()) {
    std::move(callback).Run(
        HttpStatusToDownloadProductKeysStatus(response.error()), {});
    return;
  }

  std::map<int, base::span<const uint8_t>> domain_keys_by_epoch;
  for (const TrustedVaultKeyAndVersion& domain_key : domain_keys) {
    if (domain_key.version <= 0) {
      continue;
    }
    domain_keys_by_epoch.emplace(domain_key.version, domain_key.key);
  }

  bool saw_wrapped_key_for_product = false;
  int max_product_key_epoch = 0;
  std::map<int, std::vector<uint8_t>> unwrapped_by_epoch;
  for (const trusted_vault_pb::WrappedProductKeysByProductName& by_product :
       response->wrapped_product_keys()) {
    if (by_product.product_name() != product_name) {
      continue;
    }
    for (const trusted_vault_pb::WrappedProductKey& wrapped_key :
         by_product.wrapped_product_keys()) {
      saw_wrapped_key_for_product = true;
      if (wrapped_key.product_key_epoch() <= 0) {
        continue;
      }
      max_product_key_epoch =
          std::max(max_product_key_epoch, wrapped_key.product_key_epoch());
      if (wrapped_key.shared_key_epoch() <= 0 ||
          unwrapped_by_epoch.contains(wrapped_key.product_key_epoch())) {
        continue;
      }
      auto domain_key_it =
          domain_keys_by_epoch.find(wrapped_key.shared_key_epoch());
      if (domain_key_it == domain_keys_by_epoch.end()) {
        continue;
      }
      std::optional<std::vector<uint8_t>> unwrapped = UnwrapProductKey(
          domain_key_it->second,
          base::as_byte_span(wrapped_key.wrapped_product_key_material()));
      if (!unwrapped.has_value()) {
        continue;
      }
      unwrapped_by_epoch.emplace(wrapped_key.product_key_epoch(),
                                 std::move(*unwrapped));
    }
  }

  // Every server entry had a non-positive epoch, so the response is malformed
  // rather than a stale-domain-key unwrap failure.
  if (saw_wrapped_key_for_product && max_product_key_epoch == 0) {
    std::move(callback).Run(TrustedVaultDownloadProductKeysStatus::kOtherError,
                            {});
    return;
  }

  // Require the highest epoch to unwrap so callers detect stale local domain
  // keys instead of silently continuing with an older product key.
  if (saw_wrapped_key_for_product &&
      !unwrapped_by_epoch.contains(max_product_key_epoch)) {
    std::move(callback).Run(
        TrustedVaultDownloadProductKeysStatus::kKeyUnwrapFailed, {});
    return;
  }

  std::vector<ProductKeyAndVersion> result;
  result.reserve(unwrapped_by_epoch.size());
  for (auto& [epoch, key] : unwrapped_by_epoch) {
    result.emplace_back(std::move(key), epoch);
  }
  std::move(callback).Run(TrustedVaultDownloadProductKeysStatus::kSuccess,
                          std::move(result));
}

void ProcessUploadProductKeyResponse(
    std::vector<uint8_t> product_key,
    TrustedVaultConnection::UploadProductKeyCallback callback,
    base::expected<trusted_vault_pb::StoreProductKeyResponse,
                   TrustedVaultRequest::HttpStatus> response) {
  if (!response.has_value()) {
    std::move(callback).Run(
        HttpStatusToUploadProductKeyStatus(response.error()), std::nullopt);
    return;
  }

  if (response->new_product_key_epoch() <= 0) {
    std::move(callback).Run(TrustedVaultUploadProductKeyStatus::kOtherError,
                            std::nullopt);
    return;
  }

  std::move(callback).Run(
      TrustedVaultUploadProductKeyStatus::kSuccess,
      ProductKeyAndVersion(std::move(product_key),
                           response->new_product_key_epoch()));
}

// Coordinates rotating a security domain's shared key, which is performed
// through the following stages:
//
// 1. Fetching members: Fetches current security domain members from the server
//    with consistent reads and by iterating through all pages to ensure the
//    returned list is up to date and complete.
// 2. Validating members: Verifies each member's public key, checks that its
//    latest key epoch matches the local key version, and validates its
//    membership proof.
// 3. Rotating the key: Wraps the new shared key for each validated member,
//    computes the rotation proof, and sends a `rotateSharedKey` request.
// 4. Processing response: Parses the new epoch on success, or maps server
//    errors.
class RotateSharedKeyRequest : public TrustedVaultConnection::Request {
 public:
  // `security_domain_service_client` must not be null and must outlive this
  // request.
  RotateSharedKeyRequest(
      const CoreAccountId& account_id,
      SecurityDomainId security_domain,
      SecurityDomainServiceClient* security_domain_service_client,
      const TrustedVaultKeyAndVersion& last_trusted_vault_key_and_version,
      const std::vector<uint8_t>& new_trusted_vault_key,
      TrustedVaultConnection::RotateSharedKeyCallback callback)
      : account_id_(account_id),
        security_domain_(security_domain),
        security_domain_service_client_(
            CHECK_DEREF(security_domain_service_client)),
        last_trusted_vault_key_and_version_(last_trusted_vault_key_and_version),
        new_trusted_vault_key_(new_trusted_vault_key),
        callback_(std::move(callback)) {
    CHECK_GT(last_trusted_vault_key_and_version_.version, 0);
    // Unretained: this object owns `request_`. When `request_` is deleted, any
    // pending callback is canceled.
    std::unique_ptr<TrustedVaultConnection::Request> list_request =
        security_domain_service_client_->ListSecurityDomainMembers(
            account_id_, security_domain_, /*recovery_factor_filter=*/{},
            /*force_strong_read=*/true,
            /*max_retry_duration=*/
            TrustedVaultConnectionImpl::kMaxKeyRotationRetryDuration,
            MakeFetchStatusCallback(security_domain_,
                                    TrustedVaultURLFetchReasonForUMA::
                                        kDownloadRecoveryFactorsForKeyRotation),
            base::BindRepeating(&RotateSharedKeyRequest::OnMembersPageReceived,
                                base::Unretained(this)),
            base::BindOnce(&RotateSharedKeyRequest::OnMembersListingCompleted,
                           base::Unretained(this)));
    // `ListSecurityDomainMembers()` can complete synchronously (e.g. with a
    // mock), in which case `SendRotateSharedKeyRequest()` may have already
    // assigned the stage-2 request to `request_`.
    if (!request_) {
      request_ = std::move(list_request);
    }
  }

 private:
  bool OnMembersPageReceived(
      const trusted_vault_pb::ListSecurityDomainMembersResponse& response) {
    if (std::optional<TrustedVaultKeyRotationStatus> error =
            ValidateAndAddMembers(response)) {
      CHECK_NE(*error, TrustedVaultKeyRotationStatus::kSuccess);
      FinishWithStatus(*error, 0);
      return false;
    }
    return true;
  }

  void OnMembersListingCompleted(TrustedVaultRequest::HttpStatus http_status) {
    switch (http_status) {
      case TrustedVaultRequest::HttpStatus::kSuccess:
        break;
      case TrustedVaultRequest::HttpStatus::kNetworkError:
        FinishWithStatus(TrustedVaultKeyRotationStatus::kNetworkError, 0);
        return;
      case TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError:
        FinishWithStatus(
            TrustedVaultKeyRotationStatus::kTransientAccessTokenFetchError, 0);
        return;
      case TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError:
        FinishWithStatus(
            TrustedVaultKeyRotationStatus::kPersistentAccessTokenFetchError, 0);
        return;
      case TrustedVaultRequest::HttpStatus::
          kPrimaryAccountChangeAccessTokenFetchError:
        FinishWithStatus(TrustedVaultKeyRotationStatus::
                             kPrimaryAccountChangeAccessTokenFetchError,
                         0);
        return;
      case TrustedVaultRequest::HttpStatus::kNotFound:
      case TrustedVaultRequest::HttpStatus::kBadRequest:
      case TrustedVaultRequest::HttpStatus::kConflict:
      case TrustedVaultRequest::HttpStatus::kOtherError:
        FinishWithStatus(TrustedVaultKeyRotationStatus::kOtherError, 0);
        return;
    }

    // If the security domain has no members at all, key rotation cannot
    // proceed (the domain has to be created first).
    if (members_.empty()) {
      FinishWithStatus(TrustedVaultKeyRotationStatus::kEmptySecurityDomain, 0);
      return;
    }

    SendRotateSharedKeyRequest();
  }

  // Validates members belonging to `security_domain_` in `response` (public
  // key format, latest epoch matching `last_trusted_vault_key_and_version_`,
  // and member proof) and adds their public keys to `members_`. Returns
  // `std::nullopt` on success, or the failure status if any member fails
  // validation. Duplicate members across pages are ignored.
  std::optional<TrustedVaultKeyRotationStatus> ValidateAndAddMembers(
      const trusted_vault_pb::ListSecurityDomainMembersResponse& response) {
    const std::string security_domain_name =
        GetSecurityDomainPath(security_domain_);
    for (const auto& member : response.security_domain_members()) {
      const trusted_vault_pb::SecurityDomainMember::SecurityDomainMembership*
          membership = FindMembership(member, security_domain_name);
      if (!membership) {
        continue;
      }

      std::unique_ptr<SecureBoxPublicKey> public_key =
          SecureBoxPublicKey::CreateByImport(
              ProtoStringToBytes(member.public_key()));
      if (!public_key) {
        return TrustedVaultKeyRotationStatus::kKeyProofsVerificationFailed;
      }

      const trusted_vault_pb::SharedMemberKey* max_key =
          FindKeyWithHighestEpoch(membership->keys());
      if (!max_key) {
        return TrustedVaultKeyRotationStatus::kKeyProofsVerificationFailed;
      }

      if (max_key->epoch() > last_trusted_vault_key_and_version_.version) {
        // The server already has a newer key version than the client's current
        // version, which indicates that another client has rotated the shared
        // key. The local client must download the latest keys before rotating.
        return TrustedVaultKeyRotationStatus::kLocalDataObsolete;
      }
      if (max_key->epoch() < last_trusted_vault_key_and_version_.version) {
        // The member does not have a key for the current epoch, so verifying
        // its member proof against the current shared key is impossible.
        // While this state should not occur in practice (i.e. client having a
        // higher epoch than the server), it indicates either server-side
        // inconsistency or that client data is corrupt.
        return TrustedVaultKeyRotationStatus::kKeyProofsVerificationFailed;
      }

      if (!VerifyMemberProof(*public_key,
                             last_trusted_vault_key_and_version_.key,
                             ProtoStringToBytes(max_key->member_proof()))) {
        return TrustedVaultKeyRotationStatus::kKeyProofsVerificationFailed;
      }

      std::string member_name = GetSecurityDomainMemberName(*public_key);
      if (members_.contains(member_name)) {
        // Duplicate member across paginated responses; skip.
        continue;
      }
      members_.emplace(std::move(member_name), std::move(public_key));
    }
    return std::nullopt;
  }

  void SendRotateSharedKeyRequest() {
    trusted_vault_pb::RotateSharedKeyRequest proto_request;
    proto_request.set_security_domain(GetSecurityDomainPath(security_domain_));
    proto_request.set_base_epoch(last_trusted_vault_key_and_version_.version);

    for (const auto& [member_name, member_public_key] : members_) {
      trusted_vault_pb::RotatedSharedMemberKey* rotated_key =
          proto_request.add_rotated_shared_member_keys();
      rotated_key->set_security_domain_member(member_name);
      AssignBytesToProtoString(ComputeTrustedVaultWrappedKey(
                                   *member_public_key, new_trusted_vault_key_),
                               rotated_key->mutable_wrapped_key());
      AssignBytesToProtoString(
          ComputeMemberProof(*member_public_key, new_trusted_vault_key_),
          rotated_key->mutable_member_proof());
    }

    AssignBytesToProtoString(
        ComputeRotationProof(new_trusted_vault_key_,
                             last_trusted_vault_key_and_version_.key),
        proto_request.mutable_rotation_proof());

    base::WeakPtr<RotateSharedKeyRequest> weak_self =
        weak_ptr_factory_.GetWeakPtr();
    // Unretained: this object owns `request_` once assigned below. When
    // `request_` is deleted, any pending callback is canceled.
    std::unique_ptr<TrustedVaultConnection::Request> rotate_request =
        security_domain_service_client_->RotateSharedKey(
            account_id_, security_domain_, proto_request,
            TrustedVaultConnectionImpl::kMaxKeyRotationRetryDuration,
            MakeFetchStatusCallback(
                security_domain_,
                TrustedVaultURLFetchReasonForUMA::kRotateSharedKey),
            base::BindOnce(&RotateSharedKeyRequest::ProcessRotateResponse,
                           base::Unretained(this)));
    if (weak_self) {
      request_ = std::move(rotate_request);
    }
  }

  void ProcessRotateResponse(
      base::expected<trusted_vault_pb::RotateSharedKeyResponse,
                     TrustedVaultRequest::HttpStatus> response) {
    if (!response.has_value()) {
      switch (response.error()) {
        case TrustedVaultRequest::HttpStatus::kSuccess:
          NOTREACHED();
        case TrustedVaultRequest::HttpStatus::kNetworkError:
          FinishWithStatus(TrustedVaultKeyRotationStatus::kNetworkError, 0);
          return;
        case TrustedVaultRequest::HttpStatus::kOtherError:
          FinishWithStatus(TrustedVaultKeyRotationStatus::kOtherError, 0);
          return;
        case TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError:
          FinishWithStatus(
              TrustedVaultKeyRotationStatus::kTransientAccessTokenFetchError,
              0);
          return;
        case TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError:
          FinishWithStatus(
              TrustedVaultKeyRotationStatus::kPersistentAccessTokenFetchError,
              0);
          return;
        case TrustedVaultRequest::HttpStatus::
            kPrimaryAccountChangeAccessTokenFetchError:
          FinishWithStatus(TrustedVaultKeyRotationStatus::
                               kPrimaryAccountChangeAccessTokenFetchError,
                           0);
          return;
        case TrustedVaultRequest::HttpStatus::kNotFound:
          FinishWithStatus(TrustedVaultKeyRotationStatus::kEmptySecurityDomain,
                           0);
          return;
        case TrustedVaultRequest::HttpStatus::kBadRequest:
          FinishWithStatus(TrustedVaultKeyRotationStatus::kMembershipMismatch,
                           0);
          return;
        case TrustedVaultRequest::HttpStatus::kConflict:
          FinishWithStatus(TrustedVaultKeyRotationStatus::kLocalDataObsolete,
                           0);
          return;
      }
      NOTREACHED();
    }

    if (response->new_epoch() <= last_trusted_vault_key_and_version_.version ||
        response->new_epoch() <= 0) {
      FinishWithStatus(TrustedVaultKeyRotationStatus::kOtherError, 0);
      return;
    }
    FinishWithStatus(TrustedVaultKeyRotationStatus::kSuccess,
                     response->new_epoch());
  }

  void FinishWithStatus(TrustedVaultKeyRotationStatus status, int new_epoch) {
    RecordTrustedVaultKeyRotationStatus(security_domain_, status);
    std::move(callback_).Run(status, new_epoch);
  }

  const CoreAccountId account_id_;
  const SecurityDomainId security_domain_;
  // `security_domain_service_client_` must outlive this request (enforced by
  // callers destroying `TrustedVaultConnection::Request` before
  // `TrustedVaultConnection`).
  const raw_ref<SecurityDomainServiceClient> security_domain_service_client_;
  const TrustedVaultKeyAndVersion last_trusted_vault_key_and_version_;
  const std::vector<uint8_t> new_trusted_vault_key_;
  TrustedVaultConnection::RotateSharedKeyCallback callback_;
  std::map<std::string, std::unique_ptr<SecureBoxPublicKey>> members_;
  std::unique_ptr<TrustedVaultConnection::Request> request_;
  base::WeakPtrFactory<RotateSharedKeyRequest> weak_ptr_factory_{this};
};

// Returns whether `member_keys_source` is non-empty and all keys have a known
// positive version (> 0). Joining with version 0 can instruct the server to
// create a new security domain.
bool HasKnownVersion(const MemberKeysSource& member_keys_source) {
  return std::visit(
      absl::Overload{
          [](const std::vector<TrustedVaultKeyAndVersion>& key_and_versions) {
            return !key_and_versions.empty() &&
                   std::ranges::all_of(
                       key_and_versions,
                       [](const TrustedVaultKeyAndVersion& key_and_version) {
                         return key_and_version.version > 0;
                       });
          },
          [](const MemberKeys& precomputed) {
            return precomputed.version > 0;
          }},
      member_keys_source);
}

// A request that posts `closure` asynchronously and cancels it on destruction.
class CancelableRequest : public TrustedVaultConnection::Request {
 public:
  explicit CancelableRequest(base::OnceClosure closure)
      : closure_(std::move(closure)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, closure_.callback());
  }

 private:
  base::CancelableOnceClosure closure_;
};

}  // namespace

TrustedVaultConnectionImpl::TrustedVaultConnectionImpl(
    std::unique_ptr<SecurityDomainServiceClient> security_domain_service_client,
    bool allow_silent_security_domain_creation)
    : security_domain_service_client_(
          std::move(security_domain_service_client)),
      allow_silent_security_domain_creation_(
          allow_silent_security_domain_creation) {
  CHECK(security_domain_service_client_);
}

TrustedVaultConnectionImpl::TrustedVaultConnectionImpl(
    const GURL& trusted_vault_service_url,
    std::unique_ptr<network::PendingSharedURLLoaderFactory>
        pending_url_loader_factory,
    std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher,
    bool allow_silent_security_domain_creation)
    : TrustedVaultConnectionImpl(
          std::make_unique<SecurityDomainServiceClientImpl>(
              trusted_vault_service_url,
              std::move(pending_url_loader_factory),
              std::move(access_token_fetcher)),
          allow_silent_security_domain_creation) {}

TrustedVaultConnectionImpl::~TrustedVaultConnectionImpl() = default;

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::RegisterAuthenticationFactor(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const MemberKeysSource& member_keys_source,
    const SecureBoxPublicKey& authentication_factor_public_key,
    AuthenticationFactorTypeAndRegistrationParams
        authentication_factor_type_and_registration_params,
    RegisterAuthenticationFactorCallback callback) {
  if (!allow_silent_security_domain_creation_ &&
      !HasKnownVersion(member_keys_source) &&
      base::FeatureList::IsEnabled(kTrustedVaultClearLocalStateOnReset)) {
    return std::make_unique<CancelableRequest>(base::BindOnce(
        &RunRegisterAuthenticationFactorCallback, std::move(callback),
        TrustedVaultRegistrationStatus::kSecurityDomainCreationNotAllowed,
        /*key_version=*/0));
  }
  return SendJoinSecurityDomainsRequest(
      account_info, security_domain, member_keys_source,
      authentication_factor_public_key,
      authentication_factor_type_and_registration_params,
      kMaxJoinSecurityDomainRetryDuration,
      GetURLFetchReasonForUMAForJoinSecurityDomainsRequest(
          authentication_factor_type_and_registration_params),
      base::BindOnce(&RunRegisterAuthenticationFactorCallback,
                     std::move(callback)));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::RegisterLocalDeviceWithoutKeys(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const SecureBoxPublicKey& device_public_key,
    RegisterAuthenticationFactorCallback callback) {
  return SendJoinSecurityDomainsRequest(
      account_info, security_domain, ConstantKeySource(), device_public_key,
      LocalPhysicalDevice(), kMaxJoinSecurityDomainRetryDuration,
      TrustedVaultURLFetchReasonForUMA::kRegisterDevice,
      base::BindOnce(&RunRegisterAuthenticationFactorCallback,
                     std::move(callback)));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::ReregisterLocalDevice(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const std::vector<TrustedVaultKeyAndVersion>& trusted_vault_keys,
    const SecureBoxPublicKey& device_public_key,
    RegisterAuthenticationFactorCallback callback) {
  CHECK(!trusted_vault_keys.empty());
  CHECK_GT(trusted_vault_keys.front().version, 0);
  CHECK(std::ranges::adjacent_find(trusted_vault_keys, std::greater_equal<>(),
                                   &TrustedVaultKeyAndVersion::version) ==
        trusted_vault_keys.end());
  return SendJoinSecurityDomainsRequest(
      account_info, security_domain, trusted_vault_keys, device_public_key,
      LocalPhysicalDevice(), /*max_retry_duration=*/base::Seconds(0),
      TrustedVaultURLFetchReasonForUMA::kReregisterDevice,
      base::BindOnce(&RunRegisterAuthenticationFactorCallback,
                     std::move(callback)));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::DownloadNewKeys(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const std::vector<TrustedVaultKeyAndVersion>& known_trusted_vault_keys,
    std::unique_ptr<SecureBoxKeyPair> device_key_pair,
    DownloadNewKeysCallback callback) {
  // TODO(crbug.com/40255601): consider retries for keys downloading after
  // initial failure returned to the upper layers.
  const std::vector<uint8_t> public_key_bytes =
      device_key_pair->public_key().ExportToBytes();
  return security_domain_service_client_->GetSecurityDomainMember(
      account_info.account_id, public_key_bytes,
      MakeFetchStatusCallback(security_domain,
                              TrustedVaultURLFetchReasonForUMA::kDownloadKeys),
      base::BindOnce(&ProcessDownloadKeysResponse,
                     std::make_unique<DownloadKeysResponseHandler>(
                         security_domain, known_trusted_vault_keys,
                         std::move(device_key_pair)),
                     std::move(callback)));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::DownloadSecurityDomainState(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    DownloadSecurityDomainStateCallback callback) {
  return security_domain_service_client_->GetSecurityDomain(
      account_info.account_id, security_domain,
      MakeFetchStatusCallback(
          security_domain,
          TrustedVaultURLFetchReasonForUMA::kDownloadSecurityDomainState),
      base::BindOnce(&ProcessDownloadSecurityDomainStateResponse,
                     std::move(callback)));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::DownloadGaiaPasswordPublicKey(
    const CoreAccountInfo& account_info,
    DownloadGaiaPasswordPublicKeyCallback callback) {
  return security_domain_service_client_
      ->GetCurrentGaiaPasswordEncryptionKeyData(
          account_info.account_id,
          MakeFetchStatusCallback(
              /*security_domain_id=*/std::nullopt,
              TrustedVaultURLFetchReasonForUMA::kDownloadGaiaPasswordPublicKey),
          base::BindOnce(&ProcessDownloadGaiaPasswordPublicKeyResponse,
                         std::move(callback)));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::RotateSharedKey(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const TrustedVaultKeyAndVersion& last_trusted_vault_key_and_version,
    const std::vector<uint8_t>& new_trusted_vault_key,
    RotateSharedKeyCallback callback) {
  return std::make_unique<RotateSharedKeyRequest>(
      account_info.account_id, security_domain,
      security_domain_service_client_.get(), last_trusted_vault_key_and_version,
      new_trusted_vault_key, std::move(callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::DownloadAuthenticationFactorsRegistrationState(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    DownloadAuthenticationFactorsRegistrationStateCallback callback,
    base::RepeatingClosure keep_alive_callback) {
  return DownloadAuthenticationFactorsRegistrationState(
      account_info, security_domain, {}, /*force_strong_read=*/false,
      std::move(callback), std::move(keep_alive_callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::DownloadAuthenticationFactorsRegistrationState(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
        recovery_factor_filter,
    bool force_strong_read,
    DownloadAuthenticationFactorsRegistrationStateCallback callback,
    base::RepeatingClosure keep_alive_callback) {
  return std::make_unique<
      DownloadAuthenticationFactorsRegistrationStateRequest>(
      account_info.account_id, security_domain,
      std::move(recovery_factor_filter), force_strong_read,
      *security_domain_service_client_, std::move(callback),
      std::move(keep_alive_callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::DownloadProductKeys(
    const CoreAccountInfo& account_info,
    std::string_view product_name,
    const std::vector<TrustedVaultKeyAndVersion>& domain_keys,
    DownloadProductKeysCallback callback) {
  CHECK(!product_name.empty());
  return security_domain_service_client_->ListProductKeys(
      account_info.account_id, product_name,
      /*max_retry_duration=*/base::Seconds(0),
      MakeFetchStatusCallback(
          /*security_domain_id=*/std::nullopt,
          TrustedVaultURLFetchReasonForUMA::kListProductKeys),
      base::BindOnce(&ProcessDownloadProductKeysResponse,
                     std::string(product_name), domain_keys,
                     std::move(callback)));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::UploadProductKey(
    const CoreAccountInfo& account_info,
    std::string_view product_name,
    const TrustedVaultKeyAndVersion& wrapping_domain_key,
    base::span<const uint8_t> product_key,
    UploadProductKeyCallback callback) {
  CHECK(!product_name.empty());
  CHECK_GT(wrapping_domain_key.version, 0);
  std::optional<std::vector<uint8_t>> wrapped_key =
      WrapProductKey(wrapping_domain_key.key, product_key);
  if (!wrapped_key.has_value()) {
    return std::make_unique<CancelableRequest>(base::BindOnce(
        std::move(callback), TrustedVaultUploadProductKeyStatus::kOtherError,
        std::nullopt));
  }

  trusted_vault_pb::StoreProductKeyRequest request_proto;
  request_proto.set_product_name(std::string(product_name));
  AssignBytesToProtoString(
      *wrapped_key, request_proto.mutable_wrapped_product_key_material());
  request_proto.set_shared_key_epoch(wrapping_domain_key.version);

  return security_domain_service_client_->StoreProductKey(
      account_info.account_id, request_proto,
      MakeFetchStatusCallback(
          /*security_domain_id=*/std::nullopt,
          TrustedVaultURLFetchReasonForUMA::kStoreProductKey),
      base::BindOnce(
          &ProcessUploadProductKeyResponse,
          std::vector<uint8_t>(product_key.begin(), product_key.end()),
          std::move(callback)));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultConnectionImpl::SendJoinSecurityDomainsRequest(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const MemberKeysSource& member_keys_source,
    const SecureBoxPublicKey& authentication_factor_public_key,
    AuthenticationFactorTypeAndRegistrationParams
        authentication_factor_type_and_registration_params,
    base::TimeDelta max_retry_duration,
    TrustedVaultURLFetchReasonForUMA uma_reason,
    JoinSecurityDomainsCallback callback) {
  return security_domain_service_client_->JoinSecurityDomains(
      account_info.account_id, security_domain,
      CreateJoinSecurityDomainsRequest(
          security_domain, member_keys_source, authentication_factor_public_key,
          authentication_factor_type_and_registration_params),
      max_retry_duration, MakeFetchStatusCallback(security_domain, uma_reason),
      base::BindOnce(&ProcessJoinSecurityDomainsResponse, std::move(callback)));
}

}  // namespace trusted_vault
