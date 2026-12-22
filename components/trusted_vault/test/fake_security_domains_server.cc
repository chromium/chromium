// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/test/fake_security_domains_server.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64url.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/observer_list_threadsafe.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_crypto.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "net/base/url_util.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace trusted_vault {

namespace {

constexpr char kServerPathPrefix[] = "sds/";
constexpr int kSharedKeyLength = 16;
constexpr int kInitialEpoch = 100;

std::string MakeMemberName(std::string_view public_key) {
  return base::StrCat(
      {kSecurityDomainMemberNamePrefix,
       base::Base64UrlEncode(public_key,
                             base::Base64UrlEncodePolicy::OMIT_PADDING)});
}

void PopulateMemberIdentity(
    std::string_view public_key,
    trusted_vault_pb::SecurityDomainMember::MemberType member_type,
    trusted_vault_pb::SecurityDomainMember* member_pb) {
  member_pb->set_name(MakeMemberName(public_key));
  member_pb->set_public_key(public_key);
  member_pb->set_member_type(member_type);
}

void AddMembershipKeys(
    std::string_view security_domain_path,
    base::span<const trusted_vault_pb::SharedMemberKey> shared_keys,
    trusted_vault_pb::SecurityDomainMember::SecurityDomainMembership*
        membership) {
  membership->set_security_domain(security_domain_path);
  for (const trusted_vault_pb::SharedMemberKey& shared_key : shared_keys) {
    *membership->add_keys() = shared_key;
  }
}

std::unique_ptr<net::test_server::HttpResponse> CreateErrorResponse(
    net::HttpStatusCode response_code) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(response_code);
  return response;
}

std::unique_ptr<net::test_server::HttpResponse>
CreateHttpResponseForSuccessfulJoinSecurityDomainsRequest(
    SecurityDomainId security_domain,
    int current_epoch) {
  trusted_vault_pb::JoinSecurityDomainsResponse response_proto;
  trusted_vault_pb::SecurityDomain* security_domain_proto =
      response_proto.mutable_security_domain();
  security_domain_proto->set_name(GetSecurityDomainPath(security_domain));
  security_domain_proto->set_current_epoch(current_epoch);

  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content(response_proto.SerializeAsString());
  return response;
}

std::unique_ptr<net::test_server::HttpResponse>
CreateHttpResponseForAlreadyExistsJoinSecurityDomainsRequest(
    SecurityDomainId security_domain,
    int current_epoch) {
  trusted_vault_pb::JoinSecurityDomainsErrorDetail error_detail;
  trusted_vault_pb::SecurityDomain* security_domain_proto =
      error_detail.mutable_already_exists_response()->mutable_security_domain();
  security_domain_proto->set_name(GetSecurityDomainPath(security_domain));
  security_domain_proto->set_current_epoch(current_epoch);

  trusted_vault_pb::RPCStatus rpc_status;
  trusted_vault_pb::Proto3Any* status_detail = rpc_status.add_details();
  status_detail->set_type_url(kJoinSecurityDomainsErrorDetailTypeURL);
  status_detail->set_value(error_detail.SerializeAsString());

  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_CONFLICT);
  response->set_content(rpc_status.SerializeAsString());
  return response;
}

// Validates that `request` satisfies protocol expectations for
// `security_domain`. Returns the member public key on success, or `nullptr` if
// validation fails.
std::unique_ptr<SecureBoxPublicKey> ValidateJoinSecurityDomainsRequest(
    SecurityDomainId security_domain,
    const trusted_vault_pb::JoinSecurityDomainsRequest& request) {
  const std::string expected_name = GetSecurityDomainPath(security_domain);
  if (request.security_domain().name() != expected_name) {
    DVLOG(1)
        << "JoinSecurityDomains request has unexpected security domain name: "
        << request.security_domain().name();
    return nullptr;
  }

  const trusted_vault_pb::SecurityDomainMember& member =
      request.security_domain_member();
  if (member.public_key().empty()) {
    DVLOG(1) << "JoinSecurityDomains request has empty member public key";
    return nullptr;
  }

  if (member.name() != MakeMemberName(member.public_key())) {
    DVLOG(1) << "JoinSecurityDomains request has inconsistent member name ("
             << member.name() << ") and public key (" << member.public_key()
             << ")";
    return nullptr;
  }

  std::unique_ptr<SecureBoxPublicKey> member_public_key =
      SecureBoxPublicKey::CreateByImport(
          ProtoStringToBytes(member.public_key()));
  if (!member_public_key) {
    DVLOG(1) << "JoinSecurityDomains request has invalid public key: "
             << member.public_key();
    return nullptr;
  }

  if (request.shared_member_key().empty()) {
    DVLOG(1) << "JoinSecurityDomains request has no shared keys";
    return nullptr;
  }
  for (const trusted_vault_pb::SharedMemberKey& shared_key :
       request.shared_member_key()) {
    if (shared_key.wrapped_key().empty()) {
      DVLOG(1) << "JoinSecurityDomains request has shared key with empty "
                  "wrapped key";
      return nullptr;
    }

    if (shared_key.member_proof().empty()) {
      DVLOG(1) << "JoinSecurityDomains request has shared key with empty "
                  "member proof";
      return nullptr;
    }
  }

  if (member.member_type() !=
          trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_UNSPECIFIED &&
      request.member_type_hint() != 0 &&
      static_cast<int>(member.member_type()) != request.member_type_hint()) {
    DVLOG(1) << "JoinSecurityDomains request has inconsistent member type hint";
    return nullptr;
  }

  return member_public_key;
}

// Validates that `request` contains `key_count` shared member keys with
// consecutive epochs starting at `first_epoch`.
bool HasConsecutiveEpochs(
    const trusted_vault_pb::JoinSecurityDomainsRequest& request,
    int first_epoch,
    size_t key_count) {
  if (static_cast<size_t>(request.shared_member_key_size()) != key_count) {
    return false;
  }
  int expected_epoch = first_epoch;
  for (const trusted_vault_pb::SharedMemberKey& shared_key :
       request.shared_member_key()) {
    if (shared_key.epoch() != expected_epoch++) {
      return false;
    }
  }
  return true;
}

std::string_view DomainStatusToString(
    FakeSecurityDomainsServer::DomainStatus status) {
  switch (status) {
    case FakeSecurityDomainsServer::DomainStatus::kEmpty:
      return "kEmpty";
    case FakeSecurityDomainsServer::DomainStatus::kPreEnrolled:
      return "kPreEnrolled";
    case FakeSecurityDomainsServer::DomainStatus::kEnrolled:
      return "kEnrolled";
  }
}

testing::AssertionResult VerifyRotationProofs(
    base::span<const trusted_vault_pb::RotationProof> rotation_proofs,
    base::span<const std::vector<uint8_t>> trusted_vault_keys,
    int first_epoch) {
  const size_t expected_rotation_proof_count = trusted_vault_keys.size() - 1;
  if (rotation_proofs.size() != expected_rotation_proof_count) {
    return testing::AssertionFailure()
           << "Domain rotation proof count (" << rotation_proofs.size()
           << ") does not match expected (" << expected_rotation_proof_count
           << ").";
  }
  int expected_epoch = first_epoch + 1;
  for (size_t i = 1; i < trusted_vault_keys.size(); ++i, ++expected_epoch) {
    const trusted_vault_pb::RotationProof& rotation_proof =
        rotation_proofs[i - 1];
    if (rotation_proof.new_epoch() != expected_epoch) {
      return testing::AssertionFailure()
             << "Rotation proof at index " << (i - 1) << " has new_epoch "
             << rotation_proof.new_epoch() << ", expected " << expected_epoch
             << ".";
    }
    if (!VerifyRotationProof(
            /*trusted_vault_key=*/trusted_vault_keys[i],
            /*prev_trusted_vault_key=*/trusted_vault_keys[i - 1],
            ProtoStringToBytes(rotation_proof.rotation_proof()))) {
      return testing::AssertionFailure()
             << "Invalid rotation proof for epoch " << expected_epoch << ".";
    }
  }
  return testing::AssertionSuccess();
}

testing::AssertionResult VerifyMemberProofs(
    const std::map<std::string, std::vector<trusted_vault_pb::SharedMemberKey>>&
        public_key_to_shared_keys,
    base::span<const std::vector<uint8_t>> trusted_vault_keys,
    int first_epoch) {
  for (const auto& [public_key, shared_keys] : public_key_to_shared_keys) {
    std::unique_ptr<SecureBoxPublicKey> member_public_key =
        SecureBoxPublicKey::CreateByImport(ProtoStringToBytes(public_key));
    CHECK(member_public_key);
    if (shared_keys.size() != trusted_vault_keys.size()) {
      return testing::AssertionFailure()
             << "Member " << MakeMemberName(public_key) << " shared key count ("
             << shared_keys.size() << ") does not match expected ("
             << trusted_vault_keys.size() << ").";
    }
    int expected_epoch = first_epoch;
    for (size_t i = 0; i < trusted_vault_keys.size(); ++i, ++expected_epoch) {
      if (shared_keys[i].epoch() != expected_epoch) {
        return testing::AssertionFailure()
               << "Member " << MakeMemberName(public_key)
               << " shared key at index " << i << " has epoch "
               << shared_keys[i].epoch() << ", expected " << expected_epoch
               << ".";
      }
      if (shared_keys[i].wrapped_key().empty()) {
        return testing::AssertionFailure()
               << "Member " << MakeMemberName(public_key)
               << " shared key at epoch " << expected_epoch
               << " has empty wrapped_key.";
      }
      if (!VerifyMemberProof(
              *member_public_key, trusted_vault_keys[i],
              ProtoStringToBytes(shared_keys[i].member_proof()))) {
        return testing::AssertionFailure()
               << "Invalid member proof for " << MakeMemberName(public_key)
               << " at epoch " << expected_epoch << ".";
      }
    }
  }
  return testing::AssertionSuccess();
}

std::string GetPublicKeyFromMemberName(std::string_view member_name) {
  const std::optional<std::string_view> encoded_public_key =
      base::RemovePrefix(member_name, kSecurityDomainMemberNamePrefix);
  if (!encoded_public_key.has_value()) {
    return std::string();
  }
  std::string decoded_public_key;
  if (!base::Base64UrlDecode(*encoded_public_key,
                             base::Base64UrlDecodePolicy::DISALLOW_PADDING,
                             &decoded_public_key)) {
    return std::string();
  }
  return decoded_public_key;
}

std::string GetPublicKeyFromGetSecurityDomainMemberRequestURL(
    const GURL& request_url,
    const GURL& server_url) {
  const size_t start_pos = server_url.spec().size();
  const size_t query_pos = request_url.spec().find('?');
  const size_t length = query_pos == std::string::npos ? std::string::npos
                                                       : query_pos - start_pos;
  const std::string_view member_name =
      std::string_view(request_url.spec()).substr(start_pos, length);
  return GetPublicKeyFromMemberName(member_name);
}

struct ListMembersFilters {
  std::set<std::string> security_domains;
  std::set<int> member_types;
};

// Parses `include_security_domains` and `include_member_types` query parameters
// from `request_url`. Returns `std::nullopt` if `include_member_types` contains
// a non-integer value.
std::optional<ListMembersFilters> ParseListMembersFilters(
    const GURL& request_url) {
  ListMembersFilters filters;
  for (net::QueryIterator it(request_url); !it.IsAtEnd(); it.Advance()) {
    if (it.GetKey() == "include_security_domains") {
      filters.security_domains.insert(it.GetUnescapedValue());
    } else if (it.GetKey() == "include_member_types") {
      int member_type = 0;
      if (!base::StringToInt(it.GetUnescapedValue(), &member_type)) {
        DVLOG(1) << "ListSecurityDomainMembers request has invalid "
                    "include_member_types value: "
                 << it.GetUnescapedValue();
        return std::nullopt;
      }
      filters.member_types.insert(member_type);
    }
  }
  return filters;
}

}  // namespace

FakeSecurityDomainsServer::DomainState::DomainState() = default;

FakeSecurityDomainsServer::DomainState::DomainState(
    DomainState&& other) noexcept = default;

FakeSecurityDomainsServer::DomainState&
FakeSecurityDomainsServer::DomainState::operator=(DomainState&& other) =
    default;

FakeSecurityDomainsServer::DomainState::~DomainState() = default;

size_t FakeSecurityDomainsServer::DomainState::KeyCount() const {
  return status == DomainStatus::kEmpty ? 0u : rotation_proofs.size() + 1;
}

int FakeSecurityDomainsServer::DomainState::FirstEpoch() const {
  CHECK_NE(status, DomainStatus::kEmpty);
  return current_epoch - static_cast<int>(rotation_proofs.size());
}

FakeSecurityDomainsServer::State::State() = default;

FakeSecurityDomainsServer::State::State(State&& other) noexcept = default;

FakeSecurityDomainsServer::State& FakeSecurityDomainsServer::State::operator=(
    State&& other) = default;

FakeSecurityDomainsServer::State::~State() = default;

GURL FakeSecurityDomainsServer::GetServerURL(GURL base_url) {
  return GURL(base_url.spec() + kServerPathPrefix);
}

FakeSecurityDomainsServer::FakeSecurityDomainsServer(GURL base_url)
    : server_url_(GetServerURL(base_url)),
      observers_(
          base::MakeRefCounted<base::ObserverListThreadSafe<Observer>>()) {}

FakeSecurityDomainsServer::~FakeSecurityDomainsServer() = default;

void FakeSecurityDomainsServer::AddObserver(Observer* observer) {
  observers_->AddObserver(observer);
}

void FakeSecurityDomainsServer::RemoveObserver(Observer* observer) {
  observers_->RemoveObserver(observer);
}

std::unique_ptr<net::test_server::HttpResponse>
FakeSecurityDomainsServer::HandleRequest(
    const net::test_server::HttpRequest& http_request) {
  DVLOG(1) << "Received request";
  const GURL request_url = http_request.GetURL();
  // Strip the trailing slash so root-level custom methods match too.
  const std::string_view server_url_prefix =
      base::TrimString(server_url_.spec(), "/", base::TRIM_TRAILING);
  if (!base::StartsWith(request_url.spec(), server_url_prefix)) {
    // This request shouldn't be handled by security domains server.
    return nullptr;
  }

  std::unique_ptr<net::test_server::HttpResponse> response =
      RouteRequest(request_url, http_request);
  observers_->Notify(FROM_HERE, &Observer::OnRequestHandled);
  return response;
}

std::vector<uint8_t> FakeSecurityDomainsServer::RotateTrustedVaultKey(
    SecurityDomainId security_domain,
    const std::vector<uint8_t>& last_trusted_vault_key) {
  base::AutoLock autolock(lock_);
  DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  if (!domain_state || domain_state->status == DomainStatus::kEmpty) {
    return {};
  }

  std::vector<uint8_t> new_trusted_vault_key(kSharedKeyLength);
  base::RandBytes(new_trusted_vault_key);

  domain_state->current_epoch++;
  domain_state->status = DomainStatus::kEnrolled;

  trusted_vault_pb::RotationProof rotation_proof;
  rotation_proof.set_new_epoch(domain_state->current_epoch);
  AssignBytesToProtoString(
      ComputeRotationProof(
          /*trusted_vault_key=*/new_trusted_vault_key,
          /*prev_trusted_vault_key=*/last_trusted_vault_key),
      rotation_proof.mutable_rotation_proof());
  domain_state->rotation_proofs.push_back(std::move(rotation_proof));

  for (auto& [member, shared_key] : domain_state->public_key_to_shared_keys) {
    std::unique_ptr<SecureBoxPublicKey> member_public_key =
        SecureBoxPublicKey::CreateByImport(ProtoStringToBytes(member));
    CHECK(member_public_key);

    trusted_vault_pb::SharedMemberKey new_shared_key;
    new_shared_key.set_epoch(domain_state->current_epoch);
    AssignBytesToProtoString(ComputeTrustedVaultWrappedKey(
                                 *member_public_key, new_trusted_vault_key),
                             new_shared_key.mutable_wrapped_key());
    AssignBytesToProtoString(
        ComputeMemberProof(*member_public_key, new_trusted_vault_key),
        new_shared_key.mutable_member_proof());
    shared_key.push_back(std::move(new_shared_key));
  }

  return new_trusted_vault_key;
}

void FakeSecurityDomainsServer::ResetData() {
  base::AutoLock autolock(lock_);
  state_ = State();
}

void FakeSecurityDomainsServer::ResetDomainToState(
    SecurityDomainId security_domain,
    const std::vector<std::vector<uint8_t>>& keys,
    int last_key_version) {
  CHECK(!keys.empty());
  CHECK_GE(last_key_version, static_cast<int>(keys.size()));
  base::AutoLock autolock(lock_);
  DomainState& domain_state = state_.domain_states[security_domain];
  domain_state = DomainState();
  domain_state.status =
      (keys.size() == 1 && keys.front() == GetConstantTrustedVaultKey())
          ? DomainStatus::kPreEnrolled
          : DomainStatus::kEnrolled;
  domain_state.current_epoch = last_key_version;

  int epoch = last_key_version - static_cast<int>(keys.size()) + 2;
  for (size_t i = 1; i < keys.size(); ++i, ++epoch) {
    trusted_vault_pb::RotationProof rotation_proof;
    rotation_proof.set_new_epoch(epoch);
    AssignBytesToProtoString(
        ComputeRotationProof(/*trusted_vault_key=*/keys[i],
                             /*prev_trusted_vault_key=*/keys[i - 1]),
        rotation_proof.mutable_rotation_proof());
    domain_state.rotation_proofs.push_back(std::move(rotation_proof));
  }

  // Prune any members that no longer belong to any security domain.
  std::set<std::string_view> active_public_keys;
  for (const DomainState& state : std::views::values(state_.domain_states)) {
    for (const std::string& public_key :
         std::views::keys(state.public_key_to_shared_keys)) {
      active_public_keys.insert(public_key);
    }
  }
  std::erase_if(state_.public_key_to_member_type,
                [&active_public_keys](const auto& entry) {
                  return !active_public_keys.contains(entry.first);
                });
}

void FakeSecurityDomainsServer::SetIsRecoverabilityDegradedCallback(
    SecurityDomainId security_domain,
    IsRecoverabilityDegradedCallback callback) {
  base::AutoLock autolock(lock_);
  state_.domain_states[security_domain].is_recoverability_degraded_callback =
      std::move(callback);
}

void FakeSecurityDomainsServer::SetGaiaPasswordPublicKey(
    std::vector<uint8_t> gaia_password_public_key) {
  base::AutoLock autolock(lock_);
  state_.gaia_password_public_key = std::move(gaia_password_public_key);
}

size_t FakeSecurityDomainsServer::GetMemberCount(
    SecurityDomainId security_domain) const {
  base::AutoLock autolock(lock_);
  const DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  return domain_state ? domain_state->public_key_to_shared_keys.size() : 0u;
}

std::vector<FakeSecurityDomainsServer::Member>
FakeSecurityDomainsServer::GetMembers(SecurityDomainId security_domain) const {
  base::AutoLock autolock(lock_);
  return GetMembersLocked(security_domain);
}

bool FakeSecurityDomainsServer::AllMembersHaveKey(
    SecurityDomainId security_domain,
    const std::vector<uint8_t>& trusted_vault_key) const {
  base::AutoLock autolock(lock_);
  const DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  if (!domain_state) {
    return true;
  }
  for (const auto& [public_key, shared_keys] :
       domain_state->public_key_to_shared_keys) {
    bool member_has_key = false;

    std::unique_ptr<SecureBoxPublicKey> member_public_key =
        SecureBoxPublicKey::CreateByImport(ProtoStringToBytes(public_key));
    CHECK(member_public_key);

    for (const trusted_vault_pb::SharedMemberKey& shared_key : shared_keys) {
      // Member has `trusted_vault_key` if there is a member proof signed by
      // `trusted_vault_key`.
      if (VerifyMemberProof(*member_public_key, trusted_vault_key,
                            ProtoStringToBytes(shared_key.member_proof()))) {
        member_has_key = true;
        break;
      }
    }
    if (!member_has_key) {
      return false;
    }
  }
  return true;
}

testing::AssertionResult FakeSecurityDomainsServer::VerifyCryptographicProofs(
    SecurityDomainId security_domain,
    const std::vector<std::vector<uint8_t>>& trusted_vault_keys) const {
  if (trusted_vault_keys.empty()) {
    return testing::AssertionFailure()
           << "Expected at least one trusted vault key.";
  }

  base::AutoLock autolock(lock_);
  const DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  if (!domain_state || domain_state->status == DomainStatus::kEmpty) {
    return testing::AssertionFailure() << "Security domain is empty.";
  }

  if (domain_state->KeyCount() != trusted_vault_keys.size()) {
    return testing::AssertionFailure()
           << "Domain key count (" << domain_state->KeyCount()
           << ") does not match expected key count ("
           << trusted_vault_keys.size() << ").";
  }

  const DomainStatus expected_status =
      (trusted_vault_keys.size() == 1 &&
       trusted_vault_keys.front() == GetConstantTrustedVaultKey())
          ? DomainStatus::kPreEnrolled
          : DomainStatus::kEnrolled;
  if (domain_state->status != expected_status) {
    return testing::AssertionFailure()
           << "Domain status (" << DomainStatusToString(domain_state->status)
           << ") does not match expected status ("
           << DomainStatusToString(expected_status) << ") for provided keys.";
  }

  const int first_epoch = domain_state->FirstEpoch();
  if (const testing::AssertionResult rotation_result = VerifyRotationProofs(
          domain_state->rotation_proofs, trusted_vault_keys, first_epoch);
      !rotation_result) {
    return rotation_result;
  }

  return VerifyMemberProofs(domain_state->public_key_to_shared_keys,
                            trusted_vault_keys, first_epoch);
}

std::optional<std::vector<std::vector<uint8_t>>>
FakeSecurityDomainsServer::UnwrapKeysForMember(
    SecurityDomainId security_domain,
    const SecureBoxKeyPair& member_key_pair) const {
  base::AutoLock autolock(lock_);
  const DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  if (!domain_state) {
    return std::nullopt;
  }

  std::string member_public_key;
  AssignBytesToProtoString(member_key_pair.public_key().ExportToBytes(),
                           &member_public_key);
  const std::vector<trusted_vault_pb::SharedMemberKey>* shared_keys =
      base::FindOrNull(domain_state->public_key_to_shared_keys,
                       member_public_key);
  if (!shared_keys || shared_keys->empty()) {
    return std::nullopt;
  }

  std::map<int, std::vector<uint8_t>> epoch_to_key;
  for (const trusted_vault_pb::SharedMemberKey& shared_key : *shared_keys) {
    std::optional<std::vector<uint8_t>> decrypted_key =
        DecryptTrustedVaultWrappedKey(
            member_key_pair.private_key(),
            ProtoStringToBytes(shared_key.wrapped_key()));
    if (!decrypted_key.has_value() ||
        !epoch_to_key.emplace(shared_key.epoch(), std::move(*decrypted_key))
             .second) {
      return std::nullopt;
    }
  }

  std::vector<std::vector<uint8_t>> unwrapped_keys;
  unwrapped_keys.reserve(epoch_to_key.size());
  for (std::vector<uint8_t>& key : std::views::values(epoch_to_key)) {
    unwrapped_keys.push_back(std::move(key));
  }
  return unwrapped_keys;
}

int FakeSecurityDomainsServer::GetCurrentEpoch(
    SecurityDomainId security_domain) const {
  base::AutoLock autolock(lock_);
  const DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  return domain_state ? domain_state->current_epoch : 0;
}

bool FakeSecurityDomainsServer::IsRecoverabilityDegraded(
    SecurityDomainId security_domain) const {
  base::AutoLock autolock(lock_);
  return IsRecoverabilityDegradedLocked(security_domain);
}

bool FakeSecurityDomainsServer::IsRecoverabilityDegradedLocked(
    SecurityDomainId security_domain) const {
  const DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  if (!domain_state || !domain_state->is_recoverability_degraded_callback) {
    return false;
  }

  return domain_state->is_recoverability_degraded_callback.Run(
      domain_state->status, GetMembersLocked(security_domain));
}

bool FakeSecurityDomainsServer::ReceivedInvalidRequest() const {
  base::AutoLock autolock(lock_);
  return state_.received_invalid_request;
}

std::vector<FakeSecurityDomainsServer::Member>
FakeSecurityDomainsServer::GetMembersLocked(
    SecurityDomainId security_domain) const {
  const DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  if (!domain_state) {
    return {};
  }
  std::vector<Member> members;
  members.reserve(domain_state->public_key_to_shared_keys.size());
  for (const std::string& public_key :
       std::views::keys(domain_state->public_key_to_shared_keys)) {
    const trusted_vault_pb::SecurityDomainMember::MemberType* stored_type =
        base::FindOrNull(state_.public_key_to_member_type, public_key);
    CHECK(stored_type);
    members.push_back(Member{ProtoStringToBytes(public_key), *stored_type});
  }
  return members;
}

std::unique_ptr<net::test_server::HttpResponse>
FakeSecurityDomainsServer::RouteRequest(
    const GURL& request_url,
    const net::test_server::HttpRequest& http_request) {
  for (SecurityDomainId security_domain : kAllSecurityDomainIdValues) {
    if (request_url ==
        GetFullJoinSecurityDomainsURLForTesting(server_url_, security_domain)) {
      return HandleJoinSecurityDomainsRequest(security_domain, http_request);
    }
    if (request_url ==
        GetFullGetSecurityDomainURLForTesting(server_url_, security_domain)) {
      return HandleGetSecurityDomainRequest(security_domain);
    }
    if (request_url ==
        GetFullRotateSharedKeyURLForTesting(server_url_, security_domain)) {
      return HandleRotateSharedKeyRequest(security_domain, http_request);
    }
  }
  if (request_url ==
      GetFullDownloadGaiaPasswordPublicKeyURLForTesting(server_url_)) {
    return HandleDownloadGaiaPasswordPublicKeyRequest(http_request);
  }
  if (base::StartsWith(request_url.spec(),
                       server_url_.spec() + kSecurityDomainMemberNamePrefix)) {
    const std::string member_public_key =
        GetPublicKeyFromGetSecurityDomainMemberRequestURL(request_url,
                                                          server_url_);
    if (member_public_key.empty()) {
      return HandleListSecurityDomainMembersRequest(http_request);
    }
    return HandleGetSecurityDomainMemberRequest(member_public_key);
  }

  base::AutoLock autolock(lock_);
  DVLOG(1) << "Unknown request url: " << request_url.spec();
  state_.received_invalid_request = true;
  return CreateErrorResponse(net::HTTP_NOT_FOUND);
}

std::unique_ptr<net::test_server::HttpResponse>
FakeSecurityDomainsServer::HandleJoinSecurityDomainsRequest(
    SecurityDomainId security_domain,
    const net::test_server::HttpRequest& http_request) {
  base::AutoLock autolock(lock_);
  if (http_request.method != net::test_server::METHOD_POST) {
    DVLOG(1) << "JoinSecurityDomains request has wrong method: "
             << http_request.method;
    state_.received_invalid_request = true;
    return CreateErrorResponse(net::HTTP_INTERNAL_SERVER_ERROR);
  }
  // TODO(crbug.com/40143545): consider verifying content type and access token
  // headers.

  trusted_vault_pb::JoinSecurityDomainsRequest deserialized_content;
  if (!deserialized_content.ParseFromString(http_request.content)) {
    DVLOG(1) << "Failed to deserialize JoinSecurityDomains request content";
    state_.received_invalid_request = true;
    return CreateErrorResponse(net::HTTP_INTERNAL_SERVER_ERROR);
  }

  std::unique_ptr<SecureBoxPublicKey> member_public_key =
      ValidateJoinSecurityDomainsRequest(security_domain, deserialized_content);
  if (!member_public_key) {
    state_.received_invalid_request = true;
    return CreateErrorResponse(net::HTTP_INTERNAL_SERVER_ERROR);
  }

  const trusted_vault_pb::SecurityDomainMember& member =
      deserialized_content.security_domain_member();
  DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  if (domain_state &&
      domain_state->public_key_to_shared_keys.contains(member.public_key())) {
    // Member already exists.
    return CreateHttpResponseForAlreadyExistsJoinSecurityDomainsRequest(
        security_domain, domain_state->current_epoch);
  }
  if (const trusted_vault_pb::SecurityDomainMember::MemberType* existing_type =
          base::FindOrNull(state_.public_key_to_member_type,
                           member.public_key());
      existing_type && *existing_type != member.member_type()) {
    DVLOG(1) << "JoinSecurityDomains request changes member type for an "
                "already registered member";
    state_.received_invalid_request = true;
    return CreateErrorResponse(net::HTTP_INTERNAL_SERVER_ERROR);
  }

  const DomainStatus current_status =
      domain_state ? domain_state->status : DomainStatus::kEmpty;
  const int last_shared_key_epoch =
      deserialized_content.shared_member_key().rbegin()->epoch();

  switch (current_status) {
    case DomainStatus::kEmpty:
      // Creating a new security domain requires a single key with unknown epoch
      // (0); the server assigns the initial epoch.
      if (last_shared_key_epoch != kUnknownConstantKeyVersion ||
          deserialized_content.shared_member_key_size() != 1) {
        return CreateErrorResponse(net::HTTP_BAD_REQUEST);
      }
      if (!domain_state) {
        domain_state = &state_.domain_states[security_domain];
      }
      CHECK(domain_state->public_key_to_shared_keys.empty());
      // Simulate generation of a random epoch when the security domain is
      // created.
      domain_state->current_epoch = kInitialEpoch;
      domain_state->status =
          VerifyMemberProof(
              *member_public_key, GetConstantTrustedVaultKey(),
              ProtoStringToBytes(
                  deserialized_content.shared_member_key(0).member_proof()))
              ? DomainStatus::kPreEnrolled
              : DomainStatus::kEnrolled;
      break;
    case DomainStatus::kPreEnrolled:
      if ((last_shared_key_epoch != kUnknownConstantKeyVersion &&
           last_shared_key_epoch != domain_state->current_epoch) ||
          deserialized_content.shared_member_key_size() != 1 ||
          !VerifyMemberProof(
              *member_public_key, GetConstantTrustedVaultKey(),
              ProtoStringToBytes(
                  deserialized_content.shared_member_key(0).member_proof()))) {
        return CreateErrorResponse(net::HTTP_BAD_REQUEST);
      }
      break;
    case DomainStatus::kEnrolled:
      if (!HasConsecutiveEpochs(deserialized_content,
                                domain_state->FirstEpoch(),
                                domain_state->KeyCount())) {
        return CreateErrorResponse(net::HTTP_BAD_REQUEST);
      }
      break;
  }

  std::vector<trusted_vault_pb::SharedMemberKey> shared_keys(
      std::from_range, deserialized_content.shared_member_key());

  // Make sure that the shared key epoch is populated with the server-assigned
  // epoch when a client joined with `kUnknownConstantKeyVersion`.
  for (trusted_vault_pb::SharedMemberKey& shared_key : shared_keys) {
    if (shared_key.epoch() == kUnknownConstantKeyVersion) {
      shared_key.set_epoch(domain_state->current_epoch);
    }
  }

  CHECK(domain_state->public_key_to_shared_keys
            .emplace(member.public_key(), std::move(shared_keys))
            .second);
  state_.public_key_to_member_type[member.public_key()] = member.member_type();
  return CreateHttpResponseForSuccessfulJoinSecurityDomainsRequest(
      security_domain, domain_state->current_epoch);
}

std::unique_ptr<net::test_server::HttpResponse>
FakeSecurityDomainsServer::HandleListSecurityDomainMembersRequest(
    const net::test_server::HttpRequest& http_request) {
  base::AutoLock autolock(lock_);
  const std::optional<ListMembersFilters> filters =
      ParseListMembersFilters(http_request.GetURL());
  if (!filters.has_value()) {
    state_.received_invalid_request = true;
    return CreateErrorResponse(net::HTTP_INTERNAL_SERVER_ERROR);
  }

  std::vector<std::pair<std::string, const DomainState*>> matching_domains;
  for (const auto& [security_domain, domain_state] : state_.domain_states) {
    std::string security_domain_path = GetSecurityDomainPath(security_domain);
    if (!filters->security_domains.empty() &&
        !filters->security_domains.contains(security_domain_path)) {
      continue;
    }
    matching_domains.emplace_back(std::move(security_domain_path),
                                  &domain_state);
  }

  trusted_vault_pb::ListSecurityDomainMembersResponse response_pb;

  for (const auto& [public_key, member_type] :
       state_.public_key_to_member_type) {
    if (!filters->member_types.empty() &&
        !filters->member_types.contains(member_type)) {
      continue;
    }

    trusted_vault_pb::SecurityDomainMember member_pb;
    for (const auto& [security_domain_path, domain_state] : matching_domains) {
      const std::vector<trusted_vault_pb::SharedMemberKey>* shared_keys =
          base::FindOrNull(domain_state->public_key_to_shared_keys, public_key);
      if (!shared_keys) {
        continue;
      }
      AddMembershipKeys(security_domain_path, *shared_keys,
                        member_pb.add_memberships());
    }
    if (member_pb.memberships().empty()) {
      continue;
    }

    PopulateMemberIdentity(public_key, member_type, &member_pb);
    *response_pb.add_security_domain_members() = std::move(member_pb);
  }

  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content(response_pb.SerializeAsString());
  return response;
}

std::unique_ptr<net::test_server::HttpResponse>
FakeSecurityDomainsServer::HandleGetSecurityDomainMemberRequest(
    const std::string& member_public_key) {
  CHECK(!member_public_key.empty());
  base::AutoLock autolock(lock_);

  trusted_vault_pb::SecurityDomainMember member;
  for (const auto& [security_domain, domain_state] : state_.domain_states) {
    const std::vector<trusted_vault_pb::SharedMemberKey>* shared_keys =
        base::FindOrNull(domain_state.public_key_to_shared_keys,
                         member_public_key);
    if (!shared_keys) {
      continue;
    }
    trusted_vault_pb::SecurityDomainMember::SecurityDomainMembership*
        membership = member.add_memberships();
    AddMembershipKeys(GetSecurityDomainPath(security_domain), *shared_keys,
                      membership);
    for (const trusted_vault_pb::RotationProof& rotation_proof :
         domain_state.rotation_proofs) {
      *membership->add_rotation_proofs() = rotation_proof;
    }
  }
  if (member.memberships().empty()) {
    DVLOG(1) << "Member requested in GetSecurityDomainMemberRequest not found";
    return CreateErrorResponse(net::HTTP_NOT_FOUND);
  }

  const trusted_vault_pb::SecurityDomainMember::MemberType* stored_type =
      base::FindOrNull(state_.public_key_to_member_type, member_public_key);
  CHECK(stored_type);
  PopulateMemberIdentity(member_public_key, *stored_type, &member);

  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content(member.SerializeAsString());
  return response;
}

std::unique_ptr<net::test_server::HttpResponse>
FakeSecurityDomainsServer::HandleGetSecurityDomainRequest(
    SecurityDomainId security_domain) {
  base::AutoLock autolock(lock_);
  const DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  if (!domain_state) {
    return CreateErrorResponse(net::HTTP_NOT_FOUND);
  }

  trusted_vault_pb::SecurityDomain security_domain_pb;
  security_domain_pb.set_name(GetSecurityDomainPath(security_domain));
  security_domain_pb.set_current_epoch(domain_state->current_epoch);
  trusted_vault_pb::SecurityDomainDetails* details =
      security_domain_pb.mutable_security_domain_details();
  const bool is_degraded = IsRecoverabilityDegradedLocked(security_domain);
  details->mutable_sync_details()->set_degraded_recoverability(is_degraded);
  switch (domain_state->status) {
    case DomainStatus::kEmpty:
      details->set_domain_status(
          trusted_vault_pb::SecurityDomainDetails::DOMAIN_STATUS_EMPTY);
      break;
    case DomainStatus::kPreEnrolled:
      details->set_domain_status(
          trusted_vault_pb::SecurityDomainDetails::DOMAIN_STATUS_PREENROLLED);
      break;
    case DomainStatus::kEnrolled:
      details->set_domain_status(is_degraded
                                     ? trusted_vault_pb::SecurityDomainDetails::
                                           DOMAIN_STATUS_DEGRADED_RECOVERABILITY
                                     : trusted_vault_pb::SecurityDomainDetails::
                                           DOMAIN_STATUS_FULL_RECOVERABILITY);
      break;
  }

  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content(security_domain_pb.SerializeAsString());
  return response;
}

std::unique_ptr<net::test_server::HttpResponse>
FakeSecurityDomainsServer::HandleDownloadGaiaPasswordPublicKeyRequest(
    const net::test_server::HttpRequest& http_request) {
  base::AutoLock autolock(lock_);
  if (http_request.method != net::test_server::METHOD_GET) {
    state_.received_invalid_request = true;
    return CreateErrorResponse(net::HTTP_INTERNAL_SERVER_ERROR);
  }

  trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse response_pb;
  if (!state_.gaia_password_public_key.empty()) {
    AssignBytesToProtoString(
        state_.gaia_password_public_key,
        response_pb.mutable_current_gaia_password_encryption_key_data()
            ->mutable_public_key());
  }

  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content(response_pb.SerializeAsString());
  return response;
}

std::unique_ptr<net::test_server::HttpResponse>
FakeSecurityDomainsServer::HandleRotateSharedKeyRequest(
    SecurityDomainId security_domain,
    const net::test_server::HttpRequest& http_request) {
  base::AutoLock autolock(lock_);
  // Invalid protocol requests use `HTTP_INTERNAL_SERVER_ERROR` rather than
  // `HTTP_BAD_REQUEST`, because the client maps `HTTP_BAD_REQUEST` to
  // `kMembershipMismatch` (and may retry rotation).
  if (http_request.method != net::test_server::METHOD_POST) {
    state_.received_invalid_request = true;
    return CreateErrorResponse(net::HTTP_INTERNAL_SERVER_ERROR);
  }

  trusted_vault_pb::RotateSharedKeyRequest request_pb;
  if (!request_pb.ParseFromString(http_request.content) ||
      request_pb.security_domain() != GetSecurityDomainPath(security_domain) ||
      request_pb.rotation_proof().empty()) {
    state_.received_invalid_request = true;
    return CreateErrorResponse(net::HTTP_INTERNAL_SERVER_ERROR);
  }

  DomainState* domain_state =
      base::FindOrNull(state_.domain_states, security_domain);
  if (!domain_state || domain_state->public_key_to_shared_keys.empty()) {
    return CreateErrorResponse(net::HTTP_NOT_FOUND);
  }
  // Stale base epoch indicates another client rotated the key first.
  if (request_pb.base_epoch() != domain_state->current_epoch) {
    return CreateErrorResponse(net::HTTP_CONFLICT);
  }

  // Decode each target member's public key and reject malformed or duplicate
  // entries.
  std::map<std::string, const trusted_vault_pb::RotatedSharedMemberKey*>
      rotated_keys_by_public_key;
  for (const trusted_vault_pb::RotatedSharedMemberKey& rotated_key :
       request_pb.rotated_shared_member_keys()) {
    const std::string decoded_public_key =
        GetPublicKeyFromMemberName(rotated_key.security_domain_member());
    if (decoded_public_key.empty() || rotated_key.wrapped_key().empty() ||
        rotated_key.member_proof().empty() ||
        !rotated_keys_by_public_key.emplace(decoded_public_key, &rotated_key)
             .second) {
      state_.received_invalid_request = true;
      return CreateErrorResponse(net::HTTP_INTERNAL_SERVER_ERROR);
    }
  }

  // Rotated keys must cover the exact set of existing security domain members.
  if (rotated_keys_by_public_key.size() !=
      domain_state->public_key_to_shared_keys.size()) {
    return CreateErrorResponse(net::HTTP_BAD_REQUEST);
  }
  for (const std::string& public_key :
       std::views::keys(domain_state->public_key_to_shared_keys)) {
    if (!rotated_keys_by_public_key.contains(public_key)) {
      return CreateErrorResponse(net::HTTP_BAD_REQUEST);
    }
  }

  ++domain_state->current_epoch;
  domain_state->status = DomainStatus::kEnrolled;

  trusted_vault_pb::RotationProof rotation_proof;
  rotation_proof.set_new_epoch(domain_state->current_epoch);
  rotation_proof.set_rotation_proof(request_pb.rotation_proof());
  domain_state->rotation_proofs.push_back(std::move(rotation_proof));

  for (const auto& [public_key, rotated_key] : rotated_keys_by_public_key) {
    trusted_vault_pb::SharedMemberKey new_shared_key;
    new_shared_key.set_epoch(domain_state->current_epoch);
    new_shared_key.set_wrapped_key(rotated_key->wrapped_key());
    new_shared_key.set_member_proof(rotated_key->member_proof());
    domain_state->public_key_to_shared_keys[public_key].push_back(
        std::move(new_shared_key));
  }

  trusted_vault_pb::RotateSharedKeyResponse response_pb;
  response_pb.set_new_epoch(domain_state->current_epoch);
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content(response_pb.SerializeAsString());
  return response;
}

}  // namespace trusted_vault
